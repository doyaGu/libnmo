/* CK2 graph analysis and packing. All relocations are world indices. */
#include "../../engine_internal.h"
#include "type/nmo_type_guids.h"

#include <string.h>

typedef struct eng_ir_inst {
    eng_vm_opcode_t op;
    uint8_t d, a, b, c;
    uint16_t aux;
    uint16_t regs; /* temporary register demand of a child, on its route only */
    uint32_t imm;
} eng_ir_inst_t;

typedef struct eng_vm_ir {
    nmo_engine_t *engine;
    nmo_vm_proto_t *proto;
    nmo_array_t instructions;
    size_t formula_capacity;
    uint32_t formula_count, calc_node;
    uint32_t path[32];
    unsigned child_expressions, graph_expressions;
    bool failed;
} eng_vm_ir_t;

/* Each expression emits a bounded sequence of loads, one operation and
 * its publication. Count visits, including speculative work rolled back
 * on fallback. A depth limit alone does not bound a diamond's expansion. */
enum { MAX_CHILD_EXPRESSIONS = 128, MAX_GRAPH_EXPRESSIONS = 8192 };

static eng_vm_proto_key_t current_key(const nmo_engine_t *e)
{
    return (eng_vm_proto_key_t){e->vm_host->vm_epoch, e->world->visibility_version,
        e->types->registry_version,
        e->operations_registry ? e->operations_registry->registry_version : 0};
}

static void free_plan(nmo_engine_t *e, eng_vm_plan_t *plan)
{
    if (!plan) return;
    nmo_allocator_t *a = e->host_allocator;
    nmo_free(a, plan->proto.formulas);
    nmo_free(a, plan->proto.code);
    nmo_free(a, plan->proto.children);
    nmo_free(a, plan->proto.edges);
    nmo_free(a, plan->stack);
    nmo_free(a, plan->extra_active);
    nmo_free(a, plan->extra_pulses);
    nmo_free(a, plan->sleep.readers);
    nmo_free(a, plan->fired);
    nmo_free(a, plan);
}

void eng_vm_destroy(nmo_engine_t *e)
{
    eng_vm_host_t *h = e->vm_host;
    if (!h) return;
    for (size_t i = 0; i < h->slot_count; ++i) {
        free_plan(e, h->vm_cache[i].plan);
        /* All heads are discarded together. No per-slot unlink is needed. */
        if (h->vm_cache[i].inputs) nmo_free(e->host_allocator, h->vm_cache[i].inputs->decoded);
        nmo_free(e->host_allocator, h->vm_cache[i].inputs);
    }
    nmo_free(e->host_allocator, h->vm_cache);
    nmo_free(e->host_allocator, h->io_watch);
    nmo_free(e->host_allocator, h->watched);
    nmo_free(e->host_allocator, h->vm_regs.data);
    nmo_free(e->host_allocator, h->verification);
}

static uint32_t emit(eng_vm_ir_t *ir, eng_ir_inst_t inst)
{
    eng_ir_inst_t *slot;
    if (ir->failed || ir->instructions.count >= INT32_MAX ||
        !NMO_ARRAY_PUSH(&ir->instructions, ir->engine->host_allocator, slot)) {
        ir->failed = true;
        return UINT32_MAX;
    }
    *slot = inst;
    return (uint32_t)(ir->instructions.count - 1u);
}

static uint64_t pack(eng_ir_inst_t i)
{
    /* R4 uses a fourth register and an extended sub-op. I, S and C use
       the same high word for an immediate, slot index or node index. */
    uint64_t lo = i.op | ((uint64_t)i.d << 8) | ((uint64_t)i.a << 16) | ((uint64_t)i.b << 24);
    uint32_t hi = i.op >= VM_ALU_I32 && i.op <= VM_CMP_BOOL_BYTE ?
        (uint32_t)i.c | ((uint32_t)i.aux << 16) : i.imm;
    return lo | ((uint64_t)hi << 32);
}

static void emit_call(eng_vm_ir_t *ir, eng_vm_opcode_t op, uint16_t slot, uint8_t flags)
{
    emit(ir, (eng_ir_inst_t){.op = op, .d = flags, .a = (uint8_t)slot, .b = (uint8_t)(slot >> 8),
                             .imm = ir->proto->children[slot].node.idx});
}

static eng_param_t *parameter(nmo_engine_t *e, int32_t idx)
{
    return (size_t)idx < e->params.count ? &NMO_ARRAY_DATA(eng_param_t, &e->params)[idx] : NULL;
}

static eng_param_h handle(const eng_param_t *p)
{
    return (eng_param_h){p ? p->slot_plus_one - 1u : ENG_HANDLE_NULL};
}

static bool hot(const eng_param_t *p)
{
    return p && p->slot_plus_one && !p->array_value && !p->deletion_shortcuts.value &&
           !p->value.payload && p->value.size >= 4 && p->value.size <= 16;
}

static bool store(eng_vm_ir_t *ir, eng_param_t *p, uint8_t reg, eng_vm_opcode_t op)
{
    if (!hot(p) || p->myself || p->kind == ENG_PARAM_INPUT) return false;
    const uint32_t size = op == VM_ST_V3 ? 12u : op == VM_ST_V4 ? 16u : 4u;
    eng_publish_plan_t plan;
    if (!eng_param_publish_plan(ir->engine, handle(p), &plan) ||
        (size != p->value.size && plan.count)) {
        if (size != p->value.size) return false;
        emit(ir, (eng_ir_inst_t){.op = VM_ST_PARAM_SLOW, .d = reg, .a = (uint8_t)size, .imm = handle(p).idx});
        return true;
    }
    emit(ir, (eng_ir_inst_t){.op = op, .d = reg, .imm = handle(p).idx});
    /* The complete hook-free closure is already in DFS order. A diamond
       may visit a join twice, but no read separates these identical stores. */
    for (uint32_t i = 0; i < plan.count; ++i) {
        uint32_t j = 0;
        while (j < i && plan.dest[j].idx != plan.dest[i].idx) ++j;
        if (j == i) emit(ir, (eng_ir_inst_t){.op = op, .d = reg, .imm = plan.dest[i].idx});
    }
    return true;
}

static bool sample(eng_vm_ir_t *, eng_param_t *, uint8_t, bool, unsigned);

/* Lower at the use site. Never memoize a source, even across sibling reads. */
static bool expression(eng_vm_ir_t *ir, nmo_guid_t guid, eng_param_t *a, eng_param_t *b,
                       eng_param_t *out, uint8_t reg, unsigned depth)
{
    nmo_engine_t *e = ir->engine;
    eng_op_fast_desc_t d;
    if (ir->failed || ir->child_expressions >= MAX_CHILD_EXPRESSIONS ||
        ir->graph_expressions >= MAX_GRAPH_EXPRESSIONS || !hot(out) || depth >= 32 ||
        !eng_op_classify(e, guid, a, b, out, &d)) return false;
    ++ir->child_expressions;
    ++ir->graph_expressions;
    eng_param_t *left = eng_param_real_source(e, a), *right = eng_param_real_source(e, b);
    if (!hot(left) || !hot(right) || left->value.size != 4 || right->value.size != 4)
        return false;
    uint32_t jump = UINT32_MAX;
    uint8_t r = reg + 1;
    if (d.order == ENG_OP_ORDER_RL_SNAP_R || d.order == ENG_OP_ORDER_RL_RELOAD_R) {
        if (!sample(ir, right, reg, false, depth) || !sample(ir, left, r, false, depth)) return false;
        if (d.order == ENG_OP_ORDER_RL_RELOAD_R)
            emit(ir, (eng_ir_inst_t){.op = VM_LD_F32, .d = reg, .imm = handle(right).idx});
        uint8_t temp = reg;
        reg = r;
        r = temp;
    } else {
        if (!sample(ir, left, reg, d.boolean, depth)) return false;
        if (d.order == ENG_OP_ORDER_BOOL_AND_SC || d.order == ENG_OP_ORDER_BOOL_OR_SC)
            jump = emit(ir, (eng_ir_inst_t){.op = d.order == ENG_OP_ORDER_BOOL_AND_SC ?
                                           VM_BR_Z : VM_BR_NZ, .d = reg});
        if (!sample(ir, right, r, d.boolean, depth)) return false;
        /* DWORD equality receives pointers only after both updates, unlike order tests. */
        if (!d.boolean && (d.op == ENG_SC_EQ_BITS || d.op == ENG_SC_NE_BITS))
            emit(ir, (eng_ir_inst_t){.op = VM_LD_U32, .d = reg, .imm = handle(left).idx});
    }
    bool cmp = d.op >= ENG_SC_EQ_BITS && d.op <= ENG_SC_GE;
    eng_vm_opcode_t code = cmp ? (d.boolean ? VM_CMP_BOOL_BYTE : d.floating ? VM_CMP_F32 : VM_CMP_I32)
                              : (d.floating ? VM_ALU_F32 : VM_ALU_I32);
    uint8_t dst = reg < r ? reg : r;
    emit(ir, (eng_ir_inst_t){.op = code, .d = dst, .a = reg, .b = r, .aux = d.op});
    if (jump != UINT32_MAX)
        NMO_ARRAY_DATA(eng_ir_inst_t, &ir->instructions)[jump].imm =
            (uint32_t)ir->instructions.count - jump - 1u;
    return store(ir, out, dst, d.floating && !cmp ? VM_ST_F32 : VM_ST_U32);
}

static bool sample(eng_vm_ir_t *ir, eng_param_t *p, uint8_t reg, bool boolean, unsigned depth)
{
    if (ir->failed || !hot(p) || depth >= 32) return false;
    if (ir->proto->reg_count <= reg) ir->proto->reg_count = (uint32_t)reg + 1u;
    if (p->operation >= 0) {
        nmo_engine_t *e = ir->engine;
        if ((size_t)p->operation >= e->operations.count) return false;
        eng_operation_t *op = &NMO_ARRAY_DATA(eng_operation_t, &e->operations)[p->operation];
        if (op->running || (uint32_t)op->out != handle(p).idx) return false;
        for (unsigned i = 0; i < depth; ++i)
            if (ir->path[i] == (uint32_t)p->operation) return false;
        ir->path[depth] = (uint32_t)p->operation;
        if (!expression(ir, op->guid, parameter(e, op->in1), parameter(e, op->in2), p, reg, depth + 1))
            return false;
        /* A publication can write through the source. Read its final word. */
    }
    emit(ir, (eng_ir_inst_t){.op = boolean ? VM_LD_BOOL_BYTE : VM_LD_U32,
                             .d = reg, .imm = handle(p).idx});
    return true;
}

static bool emit_calc(void *ctx, uint8_t reg, int pin, float constant, unsigned op)
{
    eng_vm_ir_t *ir = ctx;
    nmo_engine_t *e = ir->engine;
    if (ir->proto->reg_count <= reg) ir->proto->reg_count = reg + 1u;
    if (pin < 0) {
        emit(ir, (eng_ir_inst_t){.op = VM_ALU_F32, .d = reg, .a = reg + 1, .b = reg, .aux = (uint16_t)op});
    } else if (pin) {
        const eng_node_t *n = &NMO_ARRAY_DATA(eng_node_t, &e->nodes)[ir->calc_node];
        eng_param_t *arg = parameter(e, *eng_index(e, n->first_pin + (uint32_t)pin));
        eng_param_t *src = eng_param_real_source(e, arg);
        if (!hot(src) || src->value.size != 4 || src->operation >= 0) return false;
        emit(ir, (eng_ir_inst_t){.op = VM_LD_F32, .d = reg, .imm = handle(src).idx});
    } else {
        uint32_t bits;
        memcpy(&bits, &constant, sizeof(bits));
        emit(ir, (eng_ir_inst_t){.op = VM_LD_IMM32, .d = reg, .imm = bits});
    }
    return !ir->failed;
}

/* Group queries snapshot all operands before either publication. Keep the
   two ordered closures in bytecode, even for aliased output destinations.
   The intermediate null object in Nearest is killed by the second write
   to the same closure: no hook, operation, probe or group read can see it. */
static bool lower_group(eng_vm_ir_t *ir, const eng_node_t *n, eng_param_t *src, eng_param_t *out)
{
    nmo_engine_t *e = ir->engine;
    if (!hot(src) || src->operation >= 0 || src->value.size != 4 || handle(src).idx >= UINT16_MAX ||
        !hot(out) || out->value.size != 4 || out->kind != ENG_PARAM_OUTPUT || n->pout_count != 2)
        return false;
    eng_param_t *second = parameter(e, *eng_index(e, n->first_pout + 1));
    if (!hot(second) || second->value.size != 4 || second->kind != ENG_PARAM_OUTPUT ||
        nmo_guid_is_null(second->type)) return false;
    uint32_t arg = handle(src).idx;
    eng_ir_inst_t query = {.op = VM_BB_GROUP_NEXT};
    if (n->intrinsic == NMO_ENGINE_INTRINSIC_GROUP_ITERATOR) {
        /* The older local-index variant stays with its registered function. */
        if (n->input_count != 2 || n->output_count != 2 || n->pin_count != 1 ||
            handle(second).idx >= UINT16_MAX) return false;
        arg |= handle(second).idx << 16;
    } else {
        if (n->input_count != 1 || n->output_count != 1 || n->pin_count != 3) return false;
        eng_param_t *point = eng_param_real_source(e, parameter(e, *eng_index(e, n->first_pin + 1)));
        eng_param_t *ref = eng_param_real_source(e, parameter(e, *eng_index(e, n->first_pin + 2)));
        if (!hot(point) || !hot(ref) || point->operation >= 0 || ref->operation >= 0 ||
            point->value.size != 12 || ref->value.size != 4 || handle(point).idx >= UINT16_MAX ||
            handle(ref).idx >= UINT16_MAX) return false;
        query.op = VM_BB_GROUP_NEAREST;
        query.a = (uint8_t)handle(point).idx;
        query.b = (uint8_t)(handle(point).idx >> 8);
        arg |= handle(ref).idx << 16;
    }
    query.imm = arg;
    uint32_t pc = emit(ir, query);
    if (ir->failed || !store(ir, out, 0, VM_ST_U32) || !store(ir, second, 1, VM_ST_U32) ||
        ir->failed) return false;
    eng_ir_inst_t *body = NMO_ARRAY_DATA(eng_ir_inst_t, &ir->instructions);
    for (uint32_t k = pc + 1; k < ir->instructions.count; ++k)
        if (body[k].op != VM_ST_U32) return false;
    body[pc].d = (uint8_t)(ir->instructions.count - pc - 1);
    ir->proto->reg_count = 2;
    return true;
}

static bool inline_child(eng_vm_ir_t *ir, const eng_node_t *n, uint16_t slot)
{
    nmo_engine_t *e = ir->engine;
    if (!n->fn || !n->uses_function || n->intrinsic == NMO_ENGINE_INTRINSIC_NONE ||
        e->param_delete_hooks.count || (n->block && n->block->search_flow)) return false;
    eng_param_t *in = n->pin_count ? parameter(e, *eng_index(e, n->first_pin)) : NULL;
    eng_param_t *out = n->pout_count ? parameter(e, *eng_index(e, n->first_pout)) : NULL;
    eng_param_t *src = eng_param_real_source(e, in);
    if (!n->input_count || !n->output_count) return false;
    switch (n->intrinsic) {
    case NMO_ENGINE_INTRINSIC_SOUND_GAIN:
    case NMO_ENGINE_INTRINSIC_SOUND_PITCH:
    case NMO_ENGINE_INTRINSIC_SOUND_PAN: {
        /* The legacy LOAD handler replaces the function and clears the
           intrinsic. Neither the target nor the value may demand an op. */
        if (!e->vm_host->set_sound_control || n->pin_count != 1 || n->input_count != 1 ||
            n->output_count != 1 || !hot(src) || src->operation >= 0 || src->value.size != 4)
            return false;
        if (n->target >= 0) {
            eng_param_t *target = eng_param_real_source(e, parameter(e, n->target));
            if (!hot(target) || target->operation >= 0) return false;
        }
        uint8_t control = n->intrinsic == NMO_ENGINE_INTRINSIC_SOUND_GAIN ? NMO_ENGINE_SOUND_GAIN :
            n->intrinsic == NMO_ENGINE_INTRINSIC_SOUND_PITCH ? NMO_ENGINE_SOUND_PITCH : NMO_ENGINE_SOUND_PAN;
        emit(ir, (eng_ir_inst_t){.op = VM_BB_SOUND_CONTROL, .d = control, .imm = handle(src).idx});
        return true;
    }
    case NMO_ENGINE_INTRINSIC_CALCULATOR: {
        eng_vm_formula_t formula = {0};
        if (!src || src->array_value || src->operation >= 0 || !src->slot_plus_one ||
            !nmo_guid_equals(src->type, CKPGUID_STRING) || !src->value.size ||
            src->value.size > sizeof(formula.text) || !hot(out) || out->value.size != 4 ||
            !nmo_guid_equals(out->type, CKPGUID_FLOAT)) return false;
        formula.size = (uint8_t)src->value.size;
        memcpy(formula.text, eng_param_view(e, src).data, formula.size);
        uint32_t index = ir->formula_count;
        uint32_t guard = emit(ir, (eng_ir_inst_t){.op = VM_BB_CALCULATOR, .imm = handle(src).idx,
                                                  .a = (uint8_t)index, .b = (uint8_t)(index >> 8)});
        ir->calc_node = ir->proto->children[slot].node.idx;
        nmo_engine_block_t block = {.engine = e, .node = (int32_t)ir->calc_node};
        if (!eng_calc_lower(&block, &formula, emit_calc, ir) || !store(ir, out, 0, VM_ST_F32) ||
            ir->failed || ir->instructions.count - guard - 1u > UINT8_MAX) return false;
        if (!nmo_reserve_items(e->host_allocator, (void **)&ir->proto->formulas, index,
                               &ir->formula_capacity, index + 1u, sizeof(formula))) return false;
        ir->proto->formulas[ir->formula_count++] = formula;
        NMO_ARRAY_DATA(eng_ir_inst_t, &ir->instructions)[guard].d =
            (uint8_t)(ir->instructions.count - guard - 1u);
        return true;
    }
    case NMO_ENGINE_INTRINSIC_PER_SECOND: {
        /* Multi-output blocks can feed their next input through DataChanged.
           Only a single unobserved publication is a direct vector kernel. */
        if (n->input_count != 1 || n->output_count != 1 || n->pin_count != 1 || n->pout_count != 1 ||
            !hot(src) || src->operation >= 0 || !hot(out) || out->kind != ENG_PARAM_OUTPUT ||
            out->myself || out->destination_count || src->value.size != out->value.size ||
            (out->value.size & 3u) || handle(out).idx >= UINT16_MAX) return false;
        uint32_t dst = handle(out).idx;
        emit(ir, (eng_ir_inst_t){.op = VM_BB_PER_SECOND, .d = (uint8_t)out->value.size,
                                 .a = (uint8_t)dst, .b = (uint8_t)(dst >> 8), .imm = handle(src).idx});
        return true;
    }
    case NMO_ENGINE_INTRINSIC_GROUP_ITERATOR:
    case NMO_ENGINE_INTRINSIC_GROUP_NEAREST:
        return lower_group(ir, n, src, out);
    case NMO_ENGINE_INTRINSIC_GET_CELL: {
        if (n->input_count != 1 || n->output_count != 2 || n->pin_count != 2 || n->pout_count != 1)
            return false;
        eng_param_t *col = eng_param_real_source(e, parameter(e, *eng_index(e, n->first_pin + 1)));
        eng_param_t *target = eng_param_real_source(e, parameter(e, n->target));
        if (n->target >= 0 && (!hot(target) || target->operation >= 0)) return false;
        if (!hot(src) || !hot(col) || !hot(out) || src->operation >= 0 || col->operation >= 0 ||
            src->value.size != 4 || col->value.size != 4 || out->value.size != 4 ||
            out->kind != ENG_PARAM_OUTPUT || out->destination_count || out->myself) return false;
        uint32_t row = handle(src).idx, column = handle(col).idx, dst = handle(out).idx;
        if (row >= UINT16_MAX || column >= UINT16_MAX || dst >= UINT16_MAX) return false;
        uint8_t type = nmo_guid_equals(out->type, CKPGUID_INT) ? CKARRAYTYPE_INT :
                       nmo_guid_equals(out->type, CKPGUID_FLOAT) ? CKARRAYTYPE_FLOAT : 0;
        if (!type) {
            const nmo_type_descriptor_t *desc = nmo_type_registry_find_by_guid(e->types, out->type);
            if (!desc || !desc->object_class_id) return false;
            ir->proto->children[slot].cell_class = desc->object_class_id;
            type = CKARRAYTYPE_OBJECT;
        }
        emit(ir, (eng_ir_inst_t){.op = VM_BB_GET_CELL, .d = type, .a = (uint8_t)dst,
                                 .b = (uint8_t)(dst >> 8), .imm = row | (column << 16)});
        return true;
    }
    case NMO_ENGINE_INTRINSIC_COUNTDOWN: {
        if (n->input_count != 2 || n->local_count < 2) return false;
        eng_param_t *delay = parameter(e, *eng_index(e, n->first_local + 1));
        if (!hot(delay) || delay->kind != ENG_PARAM_LOCAL || delay->myself ||
            delay->value.size != 4 || delay->operation >= 0) return false;
        emit(ir, (eng_ir_inst_t){.op = VM_BB_COUNTDOWN, .imm = handle(delay).idx});
        return true;
    }
    case NMO_ENGINE_INTRINSIC_KEY_EVENT: {
        /* Only a single plain key and a private state word. Otherwise even
           the initial reset can publish changes before the key is read. */
        if (!e->vm_host->key_down || n->pin_count != 1 || n->pout_count != 1 ||
            n->input_count != 2 || n->output_count != 2 ||
            !hot(src) || !hot(out) || src == out || src->operation >= 0 || src->value.size != 4 ||
            out->kind != ENG_PARAM_OUTPUT || out->myself || out->destination_count || out->value.size != 4)
            return false;
        uint32_t key = handle(src).idx;
        if (key > 0xffffffu) return false;
        emit(ir, (eng_ir_inst_t){.op = VM_BB_KEY_EVENT, .d = (uint8_t)key, .a = (uint8_t)(key >> 8),
                                 .b = (uint8_t)(key >> 16), .imm = handle(out).idx});
        return true;
    }
    case NMO_ENGINE_INTRINSIC_TEST: {
        if (n->pin_count != 3 || n->output_count != 2) return false;
        /* Test consumes the operator first, then both arguments even for
           an invalid operator. A BOOL here tests the entire word. */
        emit_call(ir, VM_BB_BINARY_SWITCH, slot, 0);
        if (!hot(src) || src->value.size != 4 || !sample(ir, src, 0, false, 0)) return false;
        uint8_t bools = 0;
        for (uint8_t j = 1; j <= 2; ++j) {
            eng_param_t *pin = parameter(e, *eng_index(e, n->first_pin + j));
            if (!pin) return false;
            bool floating = nmo_engine_parameter_type_is_derived_from(e, pin->type, CKPGUID_FLOAT);
            if (!floating && nmo_guid_equals(pin->type, CKPGUID_STRING)) return false;
            /* A disconnected argument defaults to zero. Array cells and
               shared chains with missing sources still need live resolution. */
            if (pin->kind == ENG_PARAM_INPUT && pin->source < 0) {
                emit(ir, (eng_ir_inst_t){.op = VM_LD_IMM32, .d = j});
                if (ir->proto->reg_count <= j) ir->proto->reg_count = j + 1u;
                continue;
            }
            eng_param_t *arg = eng_param_real_source(e, pin);
            if (!hot(arg) || arg->value.size != 4 || !sample(ir, arg, j, false, 0)) return false;
            if (floating) continue;
            if (nmo_guid_equals(pin->type, CKPGUID_BOOL)) bools |= (uint8_t)(1u << j);
            else emit(ir, (eng_ir_inst_t){.op = VM_CVT_I32_F32, .d = j, .a = j});
        }
        emit_call(ir, VM_BB_TEST, slot, bools);
        return true;
    }
    case NMO_ENGINE_INTRINSIC_NOP:
        emit_call(ir, VM_BB_NOP, slot, 0);
        return true;
    case NMO_ENGINE_INTRINSIC_BINARY_SWITCH: {
        if (n->output_count < 2) return false;
        if (hot(src) && src->value.size == 4 && src->operation < 0) {
            emit(ir, (eng_ir_inst_t){.op = VM_BB_SWITCH_WORD, .imm = handle(src).idx});
            return true;
        }
        emit_call(ir, VM_BB_BINARY_SWITCH, slot, 0);
        uint32_t start = (uint32_t)ir->instructions.count;
        if (!sample(ir, src, 0, false, 0)) {
            ir->instructions.count = start;
            if (src && src->operation >= 0)
                emit(ir, (eng_ir_inst_t){.op = VM_OP_EVAL_HOST, .imm = (uint32_t)src->operation});
            emit(ir, (eng_ir_inst_t){.op = VM_LD_IMM32, .imm = 1});
            emit(ir, (eng_ir_inst_t){.op = VM_LD_PARAM_HOST, .imm = handle(in).idx});
        }
        emit_call(ir, VM_BB_BINARY_SWITCH, slot, 1);
        return true;
    }
    case NMO_ENGINE_INTRINSIC_IDENTITY:
        if (n->pin_count != 1 || n->pout_count != 1 || !hot(src) || !hot(out) ||
            src->value.size != out->value.size || !eng_types_compatible(e, out, src)) return false;
        if (src->value.size == 4) {
            if (!sample(ir, src, 0, false, 0) || !store(ir, out, 0, VM_ST_U32)) return false;
        } else {
            if (src->operation >= 0 || (src->value.size != 12 && src->value.size != 16)) return false;
            emit(ir, (eng_ir_inst_t){.op = src->value.size == 12 ? VM_LD_V3 : VM_LD_V4, .imm = handle(src).idx});
            if (!store(ir, out, 0, src->value.size == 12 ? VM_ST_V3 : VM_ST_V4)) return false;
        }
        emit(ir, (eng_ir_inst_t){.op = VM_BB_IDENTITY_SCALAR});
        return true;
    case NMO_ENGINE_INTRINSIC_OP:
        if (n->pin_count != 2 || n->pout_count != 1 || !hot(out)) return false;
        ir->path[0] = UINT32_MAX;
        if (!expression(ir, n->op_guid, in, parameter(e, *eng_index(e, n->first_pin + 1u)), out, 0, 1))
            return false;
        emit(ir, (eng_ir_inst_t){.op = VM_BB_IDENTITY_SCALAR, .d = 1});
        return true;
    case NMO_ENGINE_INTRINSIC_GET_DELTA_TIME_F32:
    case NMO_ENGINE_INTRINSIC_GET_DELTA_TIME_I32:
        if (!hot(out) || out->value.size != 4) return false;
        emit_call(ir, VM_BB_GET_DELTA_TIME, slot, n->intrinsic == NMO_ENGINE_INTRINSIC_GET_DELTA_TIME_I32);
        return store(ir, out, 0, VM_ST_U32);
    case NMO_ENGINE_INTRINSIC_DELAYER:
        emit_call(ir, VM_BB_DELAYER_STEP, slot, 0);
        return true;
    case NMO_ENGINE_INTRINSIC_TIMER_F32:
    case NMO_ENGINE_INTRINSIC_TIMER_I32:
        emit_call(ir, VM_BB_TIMER_STEP, slot, n->intrinsic == NMO_ENGINE_INTRINSIC_TIMER_I32);
        return true;
    case NMO_ENGINE_INTRINSIC_COUNTER_V1:
    case NMO_ENGINE_INTRINSIC_COUNTER_V2:
    case NMO_ENGINE_INTRINSIC_SEQUENCER_V1:
    case NMO_ENGINE_INTRINSIC_SEQUENCER_V2:
        emit_call(ir, VM_BB_COUNTER_STEP, slot, (uint8_t)n->intrinsic);
        return true;
    case NMO_ENGINE_INTRINSIC_SWITCH_ON_MESSAGE:
        if (n->input_count < 2) return false;
        emit_call(ir, VM_BB_SWITCH_ON_MSG, slot, 0);
        return true;
    default:
        return false;
    }
}

static uint16_t ordinal(const nmo_vm_proto_t *p, int32_t node)
{
    for (uint32_t j = 0; j < p->child_count; ++j)
        if (p->children[j].node.idx == (uint32_t)node) return (uint16_t)j;
    return UINT16_MAX;
}

/* FIRE_OUT_MULTI carries a cheap negative test for outputs that fit
   within one bitmap word. The normal path still processes every live pulse
   in port order, including unconnected outputs and repeated links. */
static uint16_t output_mask(nmo_engine_t *e, const eng_node_t *n, uint32_t *first)
{
    if (!n->output_count || n->output_count > 16) return 0;
    uint32_t start = (uint32_t)*eng_index(e, n->first_output);
    if (start >= e->ios.count) return 0;
    *first = start;
    uint16_t bits = 1;
    for (uint32_t i = 1; i < n->output_count; ++i) {
        uint32_t io = (uint32_t)*eng_index(e, n->first_output + i);
        if (io >= e->ios.count || io - start >= 16 || (io >> 6) != (start >> 6)) return 0;
        bits |= (uint16_t)(1u << (io - start));
    }
    return bits;
}

/* Recognize a complete Test body after demand lowering. Only direct
   loads, zero defaults and the original INT conversions qualify. Even one
   nested operation, publication or control transfer defeats the fold. */
static bool fold_test(eng_ir_inst_t *body, uint32_t count)
{
    if (count < 5 || count > 7 || body[count - 1].op != VM_BB_TEST ||
        body[0].op != VM_BB_BINARY_SWITCH || body[0].d ||
        body[1].op != VM_LD_U32 || body[1].d || body[1].imm >= UINT16_MAX) return false;
    uint32_t op = body[1].imm, args = 0, pc = 2;
    uint8_t flags = body[count - 1].d;
    for (unsigned reg = 1; reg <= 2; ++reg) {
        if (pc >= count - 1 || body[pc].d != reg) return false;
        const eng_ir_inst_t *load = &body[pc++];
        uint32_t slot;
        if (load->op == VM_LD_U32 && load->imm < UINT16_MAX) slot = load->imm;
        else if (load->op == VM_LD_IMM32 && !load->imm) slot = UINT16_MAX;
        else return false;
        args |= slot << (16 * (reg - 1));
        if (body[pc].op == VM_CVT_I32_F32) {
            if (body[pc].a != reg || body[pc].d != reg) return false;
            flags |= (uint8_t)(16u << reg);
            ++pc;
        }
    }
    if (pc != count - 1) return false;
    body[0] = (eng_ir_inst_t){.op = VM_BB_TEST_WORDS, .d = flags,
                              .a = (uint8_t)op, .b = (uint8_t)(op >> 8), .imm = args};
    return true;
}

/* Compact whole children only. Relative branches inside untouched bodies
   keep their displacement. Recompute entry PCs and register pressure before
   any pass binds a successor to a particular entry instruction. */
static void specialize_children(eng_vm_ir_t *ir)
{
    nmo_vm_proto_t *p = ir->proto;
    eng_ir_inst_t *code = ir->instructions.data;
    uint32_t dst = p->children[0].pc;
    p->reg_count = 1;
    for (uint32_t j = 0; j < p->child_count; ++j) {
        uint32_t start = p->children[j].pc;
        uint32_t end = j + 1 < p->child_count ? p->children[j + 1].pc : p->exit_pc;
        uint32_t count = end - start - 1;
        eng_ir_inst_t route = code[end - 1];
        if (fold_test(code + start, count)) {
            count = 1;
            route.regs = 1;
        }
        if (p->reg_count < route.regs) p->reg_count = route.regs;
        p->children[j].pc = dst;
        if (dst != start) memmove(code + dst, code + start, count * sizeof(*code));
        dst += count;
        code[dst++] = route;
    }
    code[dst] = code[p->exit_pc];
    p->exit_pc = dst;
    ir->instructions.count = dst + 1u;
}

/* Link direct controls reading the same canonical slot. Their only
   data write is a wave setting, never a parameter. A:B encodes a
   one-based successor. Every child remains a normal entry point. */
static void thread_controls(eng_vm_ir_t *ir)
{
    nmo_engine_t *e = ir->engine;
    const nmo_vm_proto_t *p = ir->proto;
    eng_ir_inst_t *code = ir->instructions.data;
    for (uint32_t i = 0; i < p->child_count; ++i) {
        eng_ir_inst_t *body = &code[p->children[i].pc];
        if (body->op != VM_BB_SOUND_CONTROL || body[1].op != VM_FIRE_OUT_ONE) continue;
        uint32_t target = body[1].a | (body[1].b << 8);
        if (target >= p->child_count) continue;
        const eng_vm_child_t *next = &p->children[target];
        const eng_ir_inst_t *use = &code[next->pc];
        if (use->op != VM_BB_SOUND_CONTROL || body->imm != use->imm) continue;
        const eng_node_t *n = &NMO_ARRAY_DATA(eng_node_t, &e->nodes)[next->node.idx];
        const eng_link_t *link = &NMO_ARRAY_DATA(eng_link_t, &e->links)[body[1].imm];
        if (*eng_index(e, n->first_input) != link->target) continue;
        body->a = (uint8_t)(target + 1u);
        body->b = (uint8_t)((target + 1u) >> 8);
    }
}

/* Match a publication followed by a direct numeric consumer. Keep the
   publication itself and its full write barrier. The route may elide only
   the transient input and queue entry, after the producer's epoch check. */
static void bind_consumers(eng_vm_ir_t *ir)
{
    nmo_engine_t *e = ir->engine;
    nmo_vm_proto_t *p = ir->proto;
    eng_ir_inst_t *code = ir->instructions.data;
    for (uint32_t j = 0; j < p->child_count; ++j) {
        eng_vm_child_t *c = &p->children[j];
        c->consumer = UINT16_MAX;
        const eng_node_t *n = &NMO_ARRAY_DATA(eng_node_t, &e->nodes)[c->node.idx];
        if (!n->pout_count || !n->output_count) continue;
        uint32_t end = j + 1 < p->child_count ? p->children[j + 1].pc : p->exit_pc;
        eng_ir_inst_t *route = &code[end - 1];
        if (route->op != VM_FIRE_OUT_ONE &&
            (route->op != VM_FIRE_OUT_MULTI || !(route->a & 1u))) continue;
        uint32_t output = (uint32_t)*eng_index(e, n->first_output);
        if (output >= e->ios.count) continue;
        const eng_io_t *io = &NMO_ARRAY_DATA(eng_io_t, &e->ios)[output];
        if (io->link_count != 1) continue;
        uint32_t link = (uint32_t)*eng_index(e, io->first_link);
        if (link >= e->links.count) continue;
        const eng_link_t *l = &NMO_ARRAY_DATA(eng_link_t, &e->links)[link];
        if ((uint32_t)l->source != output || l->initial_delay || (size_t)l->target >= e->ios.count) continue;
        const eng_io_t *to = &NMO_ARRAY_DATA(eng_io_t, &e->ios)[l->target];
        if (to->is_output || to->node < 0) continue;
        uint16_t target = ordinal(p, to->node);
        if (target == UINT16_MAX) continue;
        const eng_ir_inst_t *test = &code[p->children[target].pc];
        if (test->op != VM_BB_TEST_WORDS) continue;
        const eng_node_t *dst = &NMO_ARRAY_DATA(eng_node_t, &e->nodes)[to->node];
        if (dst->input_count != 1 || *eng_index(e, dst->first_input) != l->target) continue;
        for (uint32_t k = 0; k < n->pout_count; ++k) {
            eng_param_h out = handle(parameter(e, *eng_index(e, n->first_pout + k)));
            if (out.idx >= UINT16_MAX ||
                (out.idx != (uint16_t)test->imm && out.idx != (test->imm >> 16))) continue;
            c->consumer = target;
            if (route->op == VM_FIRE_OUT_ONE) {
                route->op = VM_TAIL_JMP_CHILD;
                route->a = (uint8_t)target;
                route->b = (uint8_t)(target >> 8);
            }
            break;
        }
    }
}

/* A pure branch and its routing instruction form a basic block. Keep
   ordinary fan-out for duplicated, wide or unrepresentable edges. The
   selected link still goes through the scheduler, including its delay. */
static void fuse_branches(eng_vm_ir_t *ir)
{
    nmo_engine_t *e = ir->engine;
    nmo_vm_proto_t *p = ir->proto;
    eng_ir_inst_t *code = ir->instructions.data;
    for (uint32_t j = 0; j < p->child_count; ++j) {
        eng_vm_child_t *c = &p->children[j];
        eng_ir_inst_t *body = &code[c->pc];
        if (body->op != VM_BB_SWITCH_WORD && body->op != VM_BB_TEST_WORDS) continue;
        eng_ir_inst_t *route = body + 1;
        if (route->op != VM_FIRE_OUT_MULTI || !(route->a & 1u)) continue;
        const eng_node_t *n = &NMO_ARRAY_DATA(eng_node_t, &e->nodes)[c->node.idx];
        if (n->output_count != 2) continue;
        unsigned k;
        for (k = 0; k < 2; ++k) {
            uint32_t id = (uint32_t)*eng_index(e, n->first_output + k);
            const eng_io_t *io = &NMO_ARRAY_DATA(eng_io_t, &e->ios)[id];
            if (io->link_count > 1) break;
            c->branch[k] = UINT16_MAX;
            if (!io->link_count) continue;
            uint32_t index = (uint32_t)*eng_index(e, io->first_link);
            if (index >= e->links.count || index >= UINT16_MAX) break;
            const eng_link_t *link = &NMO_ARRAY_DATA(eng_link_t, &e->links)[index];
            if (link->source != (int32_t)id || (size_t)link->target >= e->ios.count) break;
            c->branch[k] = (uint16_t)index;
        }
        if (k != 2) continue;
        route->d = 1;
        /* Direct switches can become fixed points. D marks the arms
           returning to this exact input at the end of the invocation. */
        if (j >= 64 || body->op != VM_BB_SWITCH_WORD || n->input_count != 1) continue;
        for (k = 0; k < 2; ++k) {
            if (c->branch[k] == UINT16_MAX) continue;
            const eng_link_t *link = &NMO_ARRAY_DATA(eng_link_t, &e->links)[c->branch[k]];
            if (link->initial_delay != 1 || link->target != *eng_index(e, n->first_input)) continue;
            const eng_io_t *io = &NMO_ARRAY_DATA(eng_io_t, &e->ios)[link->target];
            if (!io->is_output && (uint32_t)io->node == c->node.idx) {
                body->d |= (uint8_t)(1u << k);
                p->polls |= UINT64_C(1) << j;
            }
        }
    }
}

/* Prove which effects of a complete, lowered poll can be observed.
   Key and message polls and initialized listeners may reduce to
   execution accounting alone before any parameter demand. Any control
   input or pending output (even unlinked) requires the ordinary body and
   route. A zero mask means there is no proof. Never cache a live value. */
static void analyze_polls(eng_vm_ir_t *ir)
{
    nmo_engine_t *e = ir->engine;
    nmo_vm_proto_t *p = ir->proto;
    const eng_ir_inst_t *code = ir->instructions.data;
    for (uint32_t j = 0; j < p->child_count; ++j) {
        eng_vm_child_t *c = &p->children[j];
        uint32_t end = j + 1 < p->child_count ? p->children[j + 1].pc : p->exit_pc;
        if (end != c->pc + 2) continue;
        const eng_node_t *n = &NMO_ARRAY_DATA(eng_node_t, &e->nodes)[c->node.idx];
        eng_vm_opcode_t op = code[c->pc].op;
        bool listener = op == VM_CALL_BB_HOST && n->fn &&
                        (n->intrinsic == NMO_ENGINE_INTRINSIC_LISTENER ||
                         n->intrinsic == NMO_ENGINE_INTRINSIC_INLINE_LISTENER) &&
                        !(n->block && n->block->search_flow);
        bool stream = op == VM_CALL_BB_HOST && n->fn &&
                      (n->intrinsic == NMO_ENGINE_INTRINSIC_STREAM_V1 ||
                       n->intrinsic == NMO_ENGINE_INTRINSIC_STREAM_V2) &&
                      !(n->block && n->block->search_flow);
        if (op != VM_BB_KEY_EVENT && op != VM_BB_SWITCH_ON_MSG &&
            op != VM_BB_COUNTDOWN && !listener && !stream) continue;
        uint32_t inputs = n->input_count;
        if (stream ? (inputs < 1 || inputs > 8) : inputs != 2) continue;
        if (n->output_count > 16 - inputs) continue;
        uint32_t first = (uint32_t)*eng_index(e, n->first_input);
        if (first > UINT16_MAX) continue;
        uint16_t mask = 0;
        for (uint32_t i = 0; i < inputs + n->output_count; ++i) {
            uint32_t io = (uint32_t)*eng_index(e, i < inputs ? n->first_input + i : n->first_output + (i - inputs));
            if (io >= e->ios.count || io - first >= 16 || (!stream && (io >> 6) != (first >> 6))) {
                mask = 0;
                break;
            }
            uint16_t bit = (uint16_t)(1u << (io - first));
            if (stream && (mask & bit)) {
                mask = 0;
                break;
            }
            mask |= bit;
        }
        c->poll.first = (uint16_t)first;
        c->poll.mask = mask;
        if (mask && !stream && op != VM_BB_COUNTDOWN && j < 64) p->polls |= UINT64_C(1) << j;
    }
}

static bool vm_ir_build(eng_vm_ir_t *ir, uint32_t graph)
{
    nmo_engine_t *e = ir->engine;
    nmo_vm_proto_t *p = ir->proto;
    const eng_node_t *nodes = e->nodes.data;
    const eng_node_t *g = &nodes[graph];
    const eng_link_t *links = e->links.data;
    const eng_io_t *ios = e->ios.data;
    p->reg_count = 1;
    p->distinct = p->child_count <= 64;
    for (uint32_t j = 0; j < p->child_count; ++j) {
        uint32_t index = (uint32_t)*eng_index(e, g->first_child + j);
        if (index >= e->nodes.count || index == graph || nodes[index].parent != (int32_t)graph ||
            eng_destroyed(e, nodes[index].id)) return false;
        const eng_node_t *n = &nodes[index];
        eng_vm_child_t *c = &p->children[j];
        c->node.idx = index;
        c->priority = n->priority;
        if (j && p->children[j-1].priority <= n->priority) p->distinct = false;
        c->tail_target = n->intrinsic == NMO_ENGINE_INTRINSIC_NOP && n->fn && n->uses_function &&
                         n->input_count == 1 && n->output_count && !e->param_delete_hooks.count &&
                         (!n->block || !n->block->search_flow);
    }
    for (uint32_t j = 0; j < p->link_count; ++j) {
        eng_vm_edge_t *edge = &p->edges[j];
        edge->link.idx = g->first_link + j;
        const eng_link_t *link = &links[edge->link.idx];
        edge->source.idx = (uint32_t)link->source;
        edge->target.idx = (uint32_t)link->target;
        edge->delayed = link->initial_delay != 0;
        edge->next_source = 0;
    }
    emit(ir, (eng_ir_inst_t){.op = VM_ENTER_GRAPH});
    emit(ir, (eng_ir_inst_t){.op = VM_DISPATCH_NEXT});
    for (uint32_t j = 0; j < p->child_count; ++j) {
        eng_vm_child_t *c = &p->children[j];
        const eng_node_t *n = &nodes[c->node.idx];
        c->pc = (uint32_t)ir->instructions.count;
        p->reg_count = 1;
        ir->child_expressions = 0;
        c->inlined = inline_child(ir, n, (uint16_t)j);
        if (ir->failed) return false;
        if (!c->inlined) {
            p->reg_count = 1;
            ir->instructions.count = c->pc;
            emit_call(ir, n->uses_function ? VM_CALL_BB_HOST : VM_CALL_SUBGRAPH, (uint16_t)j, (uint8_t)n->caps);
        }
        eng_vm_opcode_t op = VM_FIRE_OUT_MULTI;
        uint16_t target = UINT16_MAX;
        uint32_t single = ENG_HANDLE_NULL;
        if (n->output_count == 1) {
            c->output.idx = (uint32_t)*eng_index(e, n->first_output);
            if (c->output.idx < e->ios.count && ios[c->output.idx].link_count == 1) {
                uint32_t link = (uint32_t)*eng_index(e, ios[c->output.idx].first_link);
                if (link < e->links.count && links[link].source == (int32_t)c->output.idx &&
                    (size_t)links[link].target < e->ios.count) single = link;
            }
        }
        if (single != ENG_HANDLE_NULL) {
            const eng_link_t *link = &links[single];
            const eng_io_t *io = &ios[link->target];
            op = link->initial_delay ? VM_DELAY_LINK : VM_FIRE_OUT_ONE;
            if (!link->initial_delay && !io->is_output && io->node != (int32_t)graph)
                target = ordinal(p, io->node);
            if (p->distinct && target != UINT16_MAX && p->children[target].tail_target &&
                *eng_index(e, nodes[io->node].first_input) == link->target)
                op = VM_TAIL_JMP_CHILD;
        }
        uint32_t index = single;
        if (op == VM_FIRE_OUT_MULTI) target = output_mask(e, n, &index);
        emit(ir, (eng_ir_inst_t){.op = op, .a = (uint8_t)target, .b = (uint8_t)(target >> 8),
                                 .imm = index, .regs = (uint16_t)p->reg_count});
    }
    p->exit_pc = emit(ir, (eng_ir_inst_t){.op = VM_EXIT_GRAPH});
    return !ir->failed;
}

/* Bind only direct input sources for host blocks with multiple pins, never
   values or borrowed page pointers. Operations remain at their use site. */
/* A shared input names another input. Collapse the chain to its storage
   identity, never its contents. An operation must run at every demand and
   an array parameter needs a live-object check, even if its width matches. */
static eng_param_h plain_source(nmo_engine_t *e, int32_t index)
{
    eng_param_t *src = eng_param_real_source(e, parameter(e, index));
    return handle(hot(src) && src->operation < 0 ? src : NULL);
}

static void bind_inputs(nmo_engine_t *e, eng_vm_slot_t *slot, const eng_node_t *n)
{
    if (!n->uses_function || (n->target < 0 && n->pin_count < ENG_VM_MIN_BOUND_INPUTS) ||
        n->pin_count > ENG_VM_MAX_BOUND_INPUTS) return;
    if (slot->inputs && slot->inputs->topology == e->vm_host->topology_epoch) return;
    if (slot->inputs) eng_vm_release_decoder(e, slot->inputs);
    if (!slot->inputs || slot->inputs->count != n->pin_count) {
        nmo_free(e->host_allocator, slot->inputs);
        size_t bytes = sizeof(*slot->inputs) + n->pin_count * sizeof(eng_param_h);
        slot->inputs = nmo_alloc(e->host_allocator, bytes, _Alignof(eng_vm_inputs_t));
    }
    eng_vm_inputs_t *map = slot->inputs;
    if (!map) return;
    map->decoded = NULL;
    map->topology = e->vm_host->topology_epoch;
    map->widths_epoch = ~e->vm_host->vm_epoch;
    map->count = n->pin_count;
    map->target = plain_source(e, n->target);
    map->accepted = 0;
    map->contiguous = 0;
    for (uint32_t i = 0; i < map->count; ++i) {
        map->source[i] = plain_source(e, *eng_index(e, n->first_pin + i));
        if (i && map->source[i].idx == map->source[i - 1].idx + 1u)
            map->contiguous |= UINT64_C(1) << i;
    }
}

static void bind_plan(nmo_engine_t *e, uint32_t graph, eng_vm_plan_t *plan)
{
    eng_vm_host_t *h = e->vm_host;
    const nmo_vm_proto_t *p = &plan->proto;
    plan->sleep.ready = 0;
    plan->accounting.ready = 0;
    plan->tick.ready = 0;
    plan->sleepers = p->polls;
    for (uint32_t i = 0; i < p->child_count; ++i) {
        uint32_t node = p->children[i].node.idx;
        if (i < 64 && (uint8_t)p->code[p->children[i].pc] == VM_BB_COUNTDOWN) {
            const eng_node_t *n = &NMO_ARRAY_DATA(eng_node_t, &e->nodes)[node];
            bool plain = true;
            for (uint32_t k = 0; k < n->pin_count; ++k) {
                eng_param_t *pin = parameter(e, *eng_index(e, n->first_pin + k));
                eng_param_t *src = eng_param_real_source(e, pin);
                if (!hot(src) || src->operation >= 0) {
                    plain = false;
                    break;
                }
            }
            if (plain) {
                plan->sleepers |= UINT64_C(1) << i;
                const eng_vm_child_t *c = &p->children[i];
                if (c->poll.mask && (node >> 6) == (graph >> 6)) {
                    plan->tick.ready = UINT64_C(1) << i;
                    plan->tick.first = c->poll.first;
                    plan->tick.controls = (uint64_t)c->poll.mask << (c->poll.first & 63);
                    plan->tick.slot.idx = (uint32_t)(p->code[c->pc] >> 32);
                }
            }
        }
        eng_vm_slot_t *s = &h->vm_cache[node];
        s->bound = true;
        s->parent = graph;
        s->ordinal = (uint16_t)i;
        uint8_t op = (uint8_t)p->code[p->children[i].pc];
        if (!p->children[i].inlined || op == VM_BB_GET_CELL || op == VM_BB_SOUND_CONTROL)
            bind_inputs(e, s, &NMO_ARRAY_DATA(eng_node_t, &e->nodes)[node]);
        if (eng_node_active(e, node)) eng_vm_note_child(e, node, true, false);
        if (eng_node_wait_msg(e, node)) eng_vm_note_child(e, node, true, true);
    }
    for (uint32_t i = 0; i < p->link_count; ++i) {
        uint32_t src = p->edges[i].source.idx;
        if (src >= e->ios.count) continue;
        eng_vm_watch_t *watch = &h->io_watch[src];
        if (watch->bound && watch->graph != graph) {
            eng_vm_plan_t *other = h->vm_cache[watch->graph].plan;
            if (other && other->proto.key.vm_epoch >= h->binding_epoch) {
                plan->scan_links = true;
                return;
            }
            watch->links = 0;
        }
        watch->bound = true;
        watch->graph = graph;
        if (plan->extra_pulses) {
            p->edges[i].next_source = (uint32_t)watch->links;
            watch->links = i + 1u;
            if (eng_io_active(e, src)) eng_vm_note_links(plan, i + 1u, true);
        } else {
            watch->links |= UINT64_C(1) << i;
            if (eng_io_active(e, src)) plan->pulses |= UINT64_C(1) << i;
        }
    }
}

static void unbind_plan(nmo_engine_t *e, uint32_t graph, eng_vm_plan_t *plan)
{
    eng_vm_host_t *h = e->vm_host;
    eng_vm_unwatch(e, plan->sleep.readers, plan->sleep.count);
    plan->sleep.count = 0;
    for (uint32_t i = 0; i < plan->proto.child_count; ++i) {
        eng_vm_slot_t *s = &h->vm_cache[plan->proto.children[i].node.idx];
        if (s->parent == graph) s->bound = false;
    }
    for (uint32_t i = 0; i < plan->proto.link_count; ++i) {
        uint32_t src = plan->proto.edges[i].source.idx;
        if (src < h->io_count && h->io_watch[src].graph == graph)
            h->io_watch[src] = (eng_vm_watch_t){.wake = h->io_watch[src].wake};
    }
}

static bool grow(nmo_engine_t *e, void **ptr, size_t *capacity, size_t count, size_t size)
{
    if (*capacity >= count) return true;
    size_t old = *capacity;
    if (!nmo_reserve_items(e->host_allocator, ptr, old, capacity, count, size)) return false;
    memset((uint8_t *)*ptr + old * size, 0, (*capacity - old) * size);
    return true;
}

/* A size-only epoch can reuse code if every direct load and store still
   addresses the expected inline slot. This includes expanded publications. */
static bool refresh_sizes(nmo_engine_t *e, nmo_vm_proto_t *p)
{
    eng_vm_proto_key_t key = current_key(e);
    if (p->key.vm_epoch < e->vm_host->topology_epoch ||
        p->key.visibility_version != key.visibility_version ||
        p->key.type_registry_version != key.type_registry_version ||
        p->key.op_registry_version != key.op_registry_version) return false;
    for (uint32_t pc = 0; pc < p->exit_pc; ++pc) {
        uint64_t ins = p->code[pc];
        uint8_t size;
        switch ((uint8_t)ins) {
        case VM_LD_U32: case VM_LD_F32: case VM_LD_BOOL_BYTE:
        case VM_BB_SOUND_CONTROL:
        case VM_BB_COUNTDOWN: case VM_BB_SWITCH_WORD: case VM_ST_U32: case VM_ST_F32: size = 4; break;
        case VM_BB_PER_SECOND:
            size = (uint8_t)(ins >> 8);
            if (eng_param_size_tag(e, (eng_param_h){(uint16_t)(ins >> 16)}) != size) return false;
            break;
        case VM_BB_GROUP_NEXT: case VM_BB_GROUP_NEAREST:
            if (eng_param_size_tag(e, (eng_param_h){(uint16_t)(ins >> 32)}) != 4 ||
                eng_param_size_tag(e, (eng_param_h){(uint16_t)(ins >> 48)}) != 4 ||
                ((uint8_t)ins == VM_BB_GROUP_NEAREST &&
                 eng_param_size_tag(e, (eng_param_h){(uint16_t)(ins >> 16)}) != 12)) return false;
            continue;
        case VM_BB_GET_CELL:
        case VM_BB_TEST_WORDS:
            for (unsigned shift = 16; shift <= 48; shift += 16) {
                eng_param_h arg = {(uint16_t)(ins >> shift)};
                if (arg.idx != UINT16_MAX && eng_param_size_tag(e, arg) != 4) return false;
            }
            continue;
        case VM_BB_KEY_EVENT:
            if (eng_param_size_tag(e, eng_vm_key_slot(ins)) != 4) return false;
            size = 4;
            break;
        case VM_LD_V3: case VM_ST_V3: size = 12; break;
        case VM_LD_V4: case VM_ST_V4: size = 16; break;
        case VM_ST_PARAM_SLOW: size = (uint8_t)(ins >> 16); break;
        default: continue;
        }
        eng_param_h h = {(uint32_t)(ins >> 32)};
        if (eng_param_size_tag(e, h) != size) return false;
    }
    p->key = key;
    return true;
}

eng_vm_plan_t *eng_vm_compile(nmo_engine_t *e, uint32_t graph)
{
    eng_vm_host_t *h = e->vm_host;
    const eng_node_t *g = &NMO_ARRAY_DATA(eng_node_t, &e->nodes)[graph];
    /* The program key guards the graph itself and every child checked
       by vm_ir_build. Any loss of visibility invalidates the whole proof. */
    if (g->child_count > UINT16_MAX || !g->child_count || eng_destroyed(e, g->id)) return NULL;
    if (!grow(e, (void **)&h->vm_cache, &h->slot_count, e->nodes.count, sizeof(*h->vm_cache)) ||
        !grow(e, (void **)&h->io_watch, &h->io_count, e->ios.count, sizeof(*h->io_watch)))
        return NULL;
    eng_vm_slot_t *slot = &h->vm_cache[graph];
    if (slot->plan) {
        if (slot->plan->running) {
            ++h->reentries;
            return NULL;
        }
        eng_vm_plan_t *cached = slot->plan;
        if (eng_vm_valid(e, &cached->proto)) return cached;
        bool rebind = cached->proto.key.vm_epoch < h->binding_epoch;
        if (refresh_sizes(e, &cached->proto)) {
            cached->sleep.dirty = true;
            if (rebind) {
                unbind_plan(e, graph, cached);
                cached->active = cached->waiting = cached->pulses = 0;
                cached->active_count = cached->waiting_count = cached->pulse_count = 0;
                cached->scan_links = false;
                if (cached->extra_active)
                    memset(cached->extra_active, 0, (g->child_count - 1u) / 64u * sizeof(uint64_t));
                if (cached->extra_pulses)
                    memset(cached->extra_pulses, 0, (g->link_count - 1u) / 64u * sizeof(uint64_t));
                bind_plan(e, graph, cached);
                ++h->rebound;
            }
            return cached;
        }
        unbind_plan(e, graph, cached);
        free_plan(e, cached);
        slot->plan = NULL;
    }
    nmo_allocator_t *a = e->host_allocator;
    eng_vm_plan_t *plan = nmo_alloc_zeroed_array(a, 1, sizeof(*plan), _Alignof(eng_vm_plan_t));
    if (!plan) return NULL;
    nmo_vm_proto_t *p = &plan->proto;
    p->key = current_key(e);
    p->child_count = g->child_count;
    p->link_count = g->link_count;
    p->children = nmo_alloc_zeroed_array(a, p->child_count, sizeof(*p->children), _Alignof(eng_vm_child_t));
    if (p->link_count)
        p->edges = nmo_alloc_zeroed_array(a, p->link_count, sizeof(*p->edges), _Alignof(eng_vm_edge_t));
    eng_vm_ir_t ir = {.engine = e, .proto = p};
    if (!p->children || (p->link_count && !p->edges) || !vm_ir_build(&ir, graph)) goto fail;
    specialize_children(&ir);
    bind_consumers(&ir);
    thread_controls(&ir);
    fuse_branches(&ir);
    analyze_polls(&ir);
    p->code = nmo_alloc_zeroed_array(a, ir.instructions.count, sizeof(uint64_t), _Alignof(uint64_t));
    if (!p->code) goto fail;
    if (p->child_count > 64) {
        plan->extra_active = nmo_alloc_zeroed_array(a, (p->child_count - 1u) / 64u,
                                                    sizeof(uint64_t), _Alignof(uint64_t));
        if (!plan->extra_active) goto fail;
    }
    if (p->link_count > 64) {
        plan->extra_pulses = nmo_alloc_zeroed_array(a, (p->link_count - 1u) / 64u,
                                                    sizeof(uint64_t), _Alignof(uint64_t));
        if (!plan->extra_pulses) goto fail;
    }
    if (p->link_count) {
        plan->fired = nmo_alloc_zeroed_array(a, p->link_count, sizeof(uint32_t), _Alignof(uint32_t));
        if (!plan->fired) goto fail;
    }
    if (!p->distinct) {
        plan->stack = nmo_alloc_zeroed_array(a, p->child_count, sizeof(uint16_t), _Alignof(uint16_t));
        if (!plan->stack) goto fail;
    }
    for (size_t i = 0; i < ir.instructions.count; ++i)
        p->code[i] = pack(NMO_ARRAY_DATA(eng_ir_inst_t, &ir.instructions)[i]);
    nmo_array_dispose(&ir.instructions);
    eng_vm_bind_feedback(e, p);
    eng_vm_bind_values(e, p);
    if (p->child_count == 1 && (uint8_t)p->code[p->children[0].pc] == VM_CALL_BB_HOST) {
        const eng_node_t *leaf = &NMO_ARRAY_DATA(eng_node_t, &e->nodes)[p->children[0].node.idx];
        p->host_leaf = leaf->fn && !(leaf->block && leaf->block->search_flow);
    }
#ifdef NMO_VM_GRAPH_SSA
    eng_vm_analyze(p);
#endif
    slot->plan = plan;
    bind_plan(e, graph, plan);
    ++h->compiled;
    return plan;
fail:
    nmo_array_dispose(&ir.instructions);
    free_plan(e, plan);
    return NULL;
}

/* Subscribe only after a successful, side-effect-free pass. Link watches
   alone miss unlinked outputs and external control writes. Wake indices
   never borrow plan memory. An obsolete index can only cause a false wake. */
void eng_vm_arm_sleep(nmo_engine_t *e, uint32_t graph, eng_vm_plan_t *plan)
{
    eng_vm_host_t *h = e->vm_host;
    if (graph >= INT32_MAX) return;
    if (plan->sleep.ready != plan->active) {
        plan->sleep.ready = 0;
        uint32_t slots[128], count = 0;
        bool messages = false;
        for (uint32_t i = 0; i < 64 && (plan->active >> i); ++i) {
            if (!(plan->active & (UINT64_C(1) << i))) continue;
            const eng_vm_child_t *c = &plan->proto.children[i];
            uint64_t ins = plan->proto.code[c->pc];
            switch ((uint8_t)ins) {
            case VM_BB_KEY_EVENT:
                slots[count++] = eng_vm_key_slot(ins).idx;
                slots[count++] = (uint32_t)(ins >> 32);
                break;
            case VM_BB_SWITCH_ON_MSG: messages = true; break;
            case VM_CALL_BB_HOST: break; /* initialized listener */
            default: return; /* feedback and countdown retain world effects */
            }
            for (unsigned j = 0; j < 16; ++j) {
                if (!(c->poll.mask & (1u << j))) continue;
                eng_vm_watch_t *w = &h->io_watch[c->poll.first + j];
                if (w->wake && w->wake != graph + 1) {
                    eng_vm_plan_t *old = h->vm_cache[w->wake - 1].plan;
                    if (old && old->proto.key.vm_epoch >= h->binding_epoch) return;
                }
                w->wake = graph + 1;
            }
        }
        for (uint32_t i = 0; i < count; ++i)
            if (slots[i] >= e->params.count) return;
        if (count && !eng_vm_reserve_readers(e)) return;
        eng_vm_unwatch(e, plan->sleep.readers, plan->sleep.count);
        plan->sleep.count = 0;
        if (count) {
            eng_vm_reader_t *readers = nmo_alloc(e->host_allocator, count * sizeof(*readers),
                                                 _Alignof(eng_vm_reader_t));
            if (!readers) return;
            nmo_free(e->host_allocator, plan->sleep.readers);
            plan->sleep.readers = readers;
            for (uint32_t i = 0; i < count; ++i) {
                eng_vm_reader_t **head = &h->watched[slots[i]];
                readers[i] = (eng_vm_reader_t){*head, &plan->sleep.dirty, slots[i]};
                *head = &readers[i];
            }
            plan->sleep.count = count;
        }
        plan->sleep.keys = count != 0;
        plan->sleep.messages = messages;
        plan->sleep.ready = plan->active;
    }
    plan->sleep.keyboard = h->keyboard_epoch;
    plan->sleep.dirty = false;
}
