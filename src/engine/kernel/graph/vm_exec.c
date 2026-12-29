/* The program and its scratch space are host-owned. The only persistent
 * execution state is the scheduler's canonical state in the world. */
#include "../../engine_internal.h"
#include "type/nmo_parameter_math.h"
#include "engine/sdk/nmo_engine_object.h"
#include "region/nmo_memory_region_checkpoint.h"

#include <math.h>
#include <string.h>

#if defined(__clang__)
#pragma STDC FP_CONTRACT OFF
#endif

#if (defined(__GNUC__) || defined(__clang__)) && !NMO_VM_FORCE_SWITCH
#define ENG_VM_THREADED 1
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
#else
#define ENG_VM_THREADED 0
#endif

static inline eng_node_t *node_at(nmo_engine_t *e, uint32_t id)
{
    return &NMO_ARRAY_DATA(eng_node_t, &e->nodes)[id];
}

/* Parameter traces require every store, including the intermediate ones
 * removed by lowering. A control observer can use the compiled program
 * provided we materialize each observable dispatch and pulse. */
static inline bool needs_interpreter(const nmo_engine_t *e)
{
    const uint64_t stores = (UINT64_C(1) << NMO_ENGINE_EVENT_PARAMETER_WRITE) |
                            (UINT64_C(1) << NMO_ENGINE_EVENT_PARAMETER_COPY);
    return e->profile.enabled || (e->options.exec_flags & NMO_ENGINE_EXEC_DISABLE_VM) ||
           (e->trace && (!(e->options.exec_flags & NMO_ENGINE_EXEC_TRACE_VM) || (e->trace_events & stores)));
}

/* A dispatch-only observer sees physical VM instructions, including
 * fast paths. A control observer also needs the elided logical events. */
static inline bool trace_controls(const nmo_engine_t *e)
{
    return e->trace && e->trace_events != (UINT64_C(1) << NMO_ENGINE_EVENT_VM_DISPATCH);
}

static inline void mark_dispatch(nmo_engine_t *e, uint32_t graph, uint32_t node,
                                 nmo_engine_vm_dispatch_t kind)
{
    if (ENG_UNLIKELY(e->trace && (e->options.exec_flags & NMO_ENGINE_EXEC_TRACE_VM)))
        eng_emit(e, NMO_ENGINE_EVENT_VM_DISPATCH, node, node_at(e, graph)->id, kind);
}

static inline uint32_t low_bit(uint64_t bits)
{
#if defined(__GNUC__) || defined(__clang__)
    return (uint32_t)__builtin_ctzll(bits);
#else
    uint32_t i = 0;
    while (!(bits & 1)) { ++i; bits >>= 1; }
    return i;
#endif
}

/* These mirrors change only after a successful world-bit transition or
 * during initial binding. No mutable pointer into the world survives here. */
void eng_vm_note_extra(eng_vm_plan_t *plan, uint32_t ordinal, bool on, bool waiting)
{
    if (waiting) {
        if (on) ++plan->waiting_count;
        else --plan->waiting_count;
        return;
    }
    uint64_t *word = &plan->extra_active[(ordinal >> 6) - 1];
    uint64_t mask = UINT64_C(1) << (ordinal & 63);
    if (on) {
        *word |= mask;
        ++plan->active_count;
    } else {
        *word &= ~mask;
        --plan->active_count;
    }
}

void eng_vm_note_links(eng_vm_plan_t *plan, uint32_t head, bool on)
{
    while (head) {
        uint32_t i = head - 1;
        head = plan->proto.edges[i].next_source;
        uint64_t *word = i < 64 ? &plan->pulses : &plan->extra_pulses[(i >> 6) - 1];
        uint64_t mask = UINT64_C(1) << (i & 63);
        /* During binding a new head can already have an initialized tail. */
        if (((*word & mask) != 0) == on) break;
        *word ^= mask;
        if (i >= 64) {
            if (on) ++plan->pulse_count;
            else --plan->pulse_count;
        }
    }
}

static void flush(eng_vm_frame_t *f)
{
    eng_node_t *g = node_at(f->e, f->graph);
    const nmo_vm_proto_t *p = &f->plan->proto;
    uint32_t count = f->count;
    if (f->mask) {
        for (uint64_t bits = f->mask; bits; bits &= bits - 1) ++count;
    }
    /* Static order lasts until the first insertion that can reorder ties.
       Pops only shorten the published prefix. */
    if (count && !f->published) {
        int32_t *dst = eng_index(f->e, g->first_stack);
        if (f->mask) {
            uint32_t pos = count;
            for (uint64_t bits = f->mask; bits; bits &= bits - 1) {
                uint32_t id = p->children[low_bit(bits)].node.idx;
                if (f->deferred) eng_set_node_in_stack(f->e, id, true);
                dst[--pos] = (int32_t)id;
            }
        } else {
            for (uint32_t i = 0; i < count; ++i)
                dst[i] = (int32_t)p->children[f->plan->stack[i]].node.idx;
        }
        f->published = true;
    }
    f->deferred = false;
    g->stack_count = count;
}

static inline bool can_tail(const eng_vm_frame_t *f, uint16_t target)
{
    const nmo_vm_proto_t *p = &f->plan->proto;
    if (trace_controls(f->e)) return false;
    if (f->mask || f->count) {
        uint32_t top = f->mask ? low_bit(f->mask) : f->plan->stack[f->count - 1];
        if (p->children[target].priority < p->children[top].priority) return false;
        if (f->deferred && target < 64 && (f->mask & (UINT64_C(1) << target))) return false;
    }
    return !eng_node_in_stack(f->e, p->children[target].node.idx);
}

static inline void enqueue(eng_vm_frame_t *f, uint16_t slot)
{
    const nmo_vm_proto_t *p = &f->plan->proto;
    uint32_t child = p->children[slot].node.idx;
    if (f->deferred && slot < 64 && (f->mask & (UINT64_C(1) << slot))) return;
    if (eng_node_in_stack(f->e, child)) return;
    f->published = false;
    eng_set_node_in_stack(f->e, child, true);
    if (p->distinct) {
        f->mask |= UINT64_C(1) << slot;
    } else {
        uint16_t *stack = f->plan->stack;
        if (f->mask) {
            /* Expand once, in reverse child order, before a dynamic
               insertion. Existing membership must now be observable. */
            for (uint64_t bits = f->mask; bits; bits &= bits - 1) ++f->count;
            uint32_t pos = f->count;
            for (; f->mask; f->mask &= f->mask - 1) {
                uint32_t i = low_bit(f->mask);
                stack[--pos] = (uint16_t)i;
                if (f->deferred) eng_set_node_in_stack(f->e, p->children[i].node.idx, true);
            }
            f->deferred = false;
        }
        uint32_t pos = f->count++;
        while (pos && p->children[stack[pos - 1]].priority > p->children[slot].priority) {
            stack[pos] = stack[pos - 1];
            --pos;
        }
        stack[pos] = slot;
    }
}

static inline void prepare_queue(eng_vm_frame_t *f, uint64_t ready)
{
    nmo_engine_t *e = f->e;
    eng_vm_plan_t *plan = f->plan;
    const nmo_vm_proto_t *p = &plan->proto;
    /* The compiled order is exact for any subset of the first word,
       including equal priorities. Keep that subset in the frame until
       a callback needs the CK stack or an edge changes the order. */
    if (!plan->active_count) {
        f->mask = ready;
        f->deferred = true;
    } else {
        uint64_t bits = ready;
        uint32_t nready = plan->active_count;
        for (uint64_t b = bits; b; b &= b - 1) ++nready;
        f->count = nready;
        for (; bits; bits &= bits - 1) {
            uint32_t i = low_bit(bits);
            eng_set_node_in_stack(e, p->children[i].node.idx, true);
            plan->stack[--nready] = (uint16_t)i;
        }
        for (uint32_t w = 0; nready && w < (p->child_count - 1u) / 64u; ++w) {
            for (bits = plan->extra_active[w]; bits; bits &= bits - 1) {
                uint32_t i = 64u * (w + 1u) + low_bit(bits);
                eng_set_node_in_stack(e, p->children[i].node.idx, true);
                plan->stack[--nready] = (uint16_t)i;
            }
        }
    }
}

/* Snapshot all source pulses before deactivating any of them. This preserves
 * link order for repeated sources, self-loops and mixed immediate/delayed fan-out. */
static void enter(eng_vm_frame_t *f)
{
    nmo_engine_t *e = f->e;
    eng_vm_plan_t *plan = f->plan;
    const nmo_vm_proto_t *p = &plan->proto;
    uint32_t count = 0;
    if (eng_count_executions(e)) e->profile.frame.links_parsed += (int32_t)p->link_count;
    if (plan->scan_links) {
        for (uint32_t i = 0; i < p->link_count; ++i) {
            uint32_t src = p->edges[i].source.idx;
            if (src < e->ios.count && eng_io_active(e, src)) plan->fired[count++] = i;
        }
    } else {
        for (uint64_t bits = plan->pulses; bits; bits &= bits - 1)
            plan->fired[count++] = low_bit(bits);
        uint32_t left = plan->pulse_count;
        for (uint32_t w = 0; left && w < (p->link_count - 1u) / 64u; ++w) {
            for (uint64_t bits = plan->extra_pulses[w]; bits; bits &= bits - 1) {
                plan->fired[count++] = 64u * (w + 1u) + low_bit(bits);
                --left;
            }
        }
    }
    for (uint32_t i = 0; i < count; ++i) {
        const eng_vm_edge_t *edge = &p->edges[plan->fired[i]];
        if (edge->delayed) eng_delay_link(e, f->graph, edge->link.idx);
        else if (ENG_UNLIKELY(e->trace))
            eng_emit(e, NMO_ENGINE_EVENT_LINK, f->graph,
                     NMO_ARRAY_DATA(eng_link_t, &e->links)[edge->link.idx].id, 0);
    }
    for (uint32_t i = 0; i < count; ++i) {
        const eng_vm_edge_t *edge = &p->edges[plan->fired[i]];
        eng_set_io_active(e, edge->source.idx, false);
    }
    for (uint32_t i = 0; i < count; ++i) {
        const eng_vm_edge_t *edge = &p->edges[plan->fired[i]];
        if (edge->delayed || edge->target.idx >= e->ios.count) continue;
        eng_set_io_active(e, edge->target.idx, true);
        const eng_io_t *io = &NMO_ARRAY_DATA(eng_io_t, &e->ios)[edge->target.idx];
        if (!io->is_output && io->node >= 0) eng_set_node_active(e, io->node, true);
    }
    node_at(e, f->graph)->stack_count = 0;
    prepare_queue(f, plan->active);
}

static void fire(eng_vm_frame_t *f, uint32_t link_index)
{
    nmo_engine_t *e = f->e;
    const eng_link_t *link = &NMO_ARRAY_DATA(eng_link_t, &e->links)[link_index];
    if (link->source < 0 || link->target < 0) return;
    if (link->initial_delay) {
        eng_delay_link(e, f->graph, link_index);
        return;
    }
    const eng_io_t *io = &NMO_ARRAY_DATA(eng_io_t, &e->ios)[link->target];
    eng_set_io_active(e, link->target, true);
    if (ENG_UNLIKELY(e->trace)) eng_emit(e, NMO_ENGINE_EVENT_LINK, f->graph, link->id, 0);
    if (io->is_output || io->node < 0 || (uint32_t)io->node == f->graph) return;
    eng_set_node_active(e, io->node, true);
    const eng_vm_slot_t *slot = &e->vm_host->vm_cache[io->node];
    if (slot->bound && slot->parent == f->graph) enqueue(f, slot->ordinal);
}

/* The last edge of the last ready child has no intervening observer
   before TickLinks. Only bypass the queue when a previous identical tick
   has already established its backing storage, residual index and owner.
   Never use this inside fan_out: another edge can still create work. */
static inline void fire_last(eng_vm_frame_t *f, uint32_t index)
{
    nmo_engine_t *e = f->e;
    const eng_link_t *link = &NMO_ARRAY_DATA(eng_link_t, &e->links)[index];
    if (!trace_controls(e) && link->initial_delay == 1 && !f->mask && !f->count && !e->options.fail_on &&
        !e->failed && link->source >= 0 && link->target >= 0 && !link->in_delayed_list &&
        (uint32_t)link->delayed_graph == f->graph) {
        const eng_node_t *g = node_at(e, f->graph);
        if (!g->delayed_count && g->delayed_capacity && !eng_link_delay(e, index) &&
            (uint32_t)*eng_index(e, g->first_delayed) == index) {
            if (eng_count_executions(e)) ++e->profile.frame.links_delayed;
            const eng_io_t *target = &NMO_ARRAY_DATA(eng_io_t, &e->ios)[link->target];
            if (target->node >= 0) eng_set_node_active(e, target->node, true);
            eng_set_io_active(e, link->target, true);
            return;
        }
    }
    fire(f, index);
}

static void fan_out(eng_vm_frame_t *f, uint32_t child)
{
    nmo_engine_t *e = f->e;
    const eng_node_t *n = node_at(e, child);
    for (uint32_t i = 0; i < n->output_count; ++i) {
        int32_t out = *eng_index(e, n->first_output + i);
        if (out < 0 || !eng_io_active(e, out)) continue;
        eng_set_io_active(e, out, false);
        const eng_io_t *io = &NMO_ARRAY_DATA(eng_io_t, &e->ios)[out];
        for (uint32_t j = 0; j < io->link_count; ++j)
            fire(f, (uint32_t)*eng_index(e, io->first_link + j));
    }
}

static inline bool counts_as_block(const eng_node_t *node)
{
    return (node->flags & (CKBEHAVIOR_SCRIPT | CKBEHAVIOR_BUILDINGBLOCK)) == CKBEHAVIOR_BUILDINGBLOCK;
}

static inline void count_node(nmo_engine_t *e, uint32_t child, bool block)
{
    eng_set_node_exec_last(e, child, true);
    if (eng_count_executions(e)) {
        uint64_t *count = eng_paged_mut(e, &e->hot.node_executions_hot, child);
        if (count) ++*count;
        ++e->profile.frame.behaviors_executed;
        if (block) ++e->profile.frame.building_blocks_executed;
    }
    if (counts_as_block(node_at(e, child))) ++e->block_executions;
}

/* The compiler checks the arity of fixed ports. Missing links still use
   the SDK's negative index sentinel. Keep all writes on the watched path. */
static inline bool input_pulse(nmo_engine_t *e, uint32_t child, uint32_t pos)
{
    int32_t io = *eng_index(e, node_at(e, child)->first_input + pos);
    return io >= 0 && eng_io_active(e, (uint32_t)io);
}

static inline void set_pulse(nmo_engine_t *e, uint32_t first, uint32_t pos, bool on)
{
    int32_t io = *eng_index(e, first + pos);
    if (io >= 0) eng_set_io_active(e, (uint32_t)io, on);
}

static int32_t input(nmo_engine_block_t *b, int index, int32_t fallback)
{
    nmo_engine_block_get_input_value(b, index, &fallback, sizeof(fallback));
    return fallback;
}

static uint32_t output(nmo_engine_block_t *b)
{
    uint32_t value = 0;
    nmo_engine_block_get_output_value(b, 0, &value, 4);
    return value;
}

static int timer(nmo_engine_block_t *b, bool integer, bool delayer)
{
    bool start = nmo_engine_block_is_input_active(b, 0);
    if (start || !delayer) nmo_engine_block_activate_input(b, start ? 0 : 1, false);
    eng_vm_reg_t old = {.u32 = start || delayer ? 0 : output(b)};
    if (start) nmo_engine_block_set_output_value(b, 0, &old, 4);
    eng_vm_reg_t duration = {.i32 = input(b, 0, 0)};
    if (delayer) old.u32 = output(b);
    float dt = b->engine->delta;
    eng_vm_reg_t delta, elapsed;
    if (integer) {
        delta.i32 = (int32_t)dt;
        elapsed.u32 = old.u32 + delta.u32;
    } else {
        delta.f32 = dt;
        elapsed.f32 = old.f32 + dt;
    }
    nmo_engine_block_set_output_value(b, 0, &elapsed, 4);
    if (!delayer) nmo_engine_block_set_output_value(b, 1, &delta, 4);
    bool done = integer ? elapsed.i32 >= duration.i32 : elapsed.f32 >= duration.f32;
    if (delayer && !done) return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    nmo_engine_block_activate_output(b, done ? 0 : 1, true);
    return NMO_ENGINE_BR_OK;
}

static void sequence(nmo_engine_block_t *b, bool v1)
{
    if (nmo_engine_block_is_input_active(b, v1 ? 0 : 1)) {
        nmo_engine_block_activate_input(b, v1 ? 0 : 1, false);
        int32_t current = 0;
        if (v1) {
            nmo_engine_block_get_local_value(b, 0, &current, 4);
            nmo_engine_block_activate_output(b, current, true);
        } else current = (int32_t)output(b);
        current = (int32_t)((uint32_t)current + 1u);
        if (current >= nmo_engine_block_output_count(b) - (v1 ? 0 : 1)) current = 0;
        if (v1) nmo_engine_block_set_local_value(b, 0, &current, 4);
        else {
            nmo_engine_block_set_output_value(b, 0, &current, 4);
            nmo_engine_block_activate_output(b, current + 1, true);
        }
    }
    if (nmo_engine_block_is_input_active(b, v1 ? 1 : 0)) {
        nmo_engine_block_activate_input(b, v1 ? 1 : 0, false);
        int32_t reset = v1 ? 1 : -1;
        if (v1) nmo_engine_block_set_local_value(b, 0, &reset, 4);
        else nmo_engine_block_set_output_value(b, 0, &reset, 4);
        nmo_engine_block_activate_output(b, 0, true);
    }
}

static void counter(nmo_engine_block_t *b, unsigned kind)
{
    if (kind == NMO_ENGINE_INTRINSIC_SEQUENCER_V1 || kind == NMO_ENGINE_INTRINSIC_SEQUENCER_V2) {
        sequence(b, kind == NMO_ENGINE_INTRINSIC_SEQUENCER_V1);
        return;
    }
    bool v1 = kind == NMO_ENGINE_INTRINSIC_COUNTER_V1;
    int32_t limit = v1 ? 0 : input(b, 0, 10);
    int32_t step = v1 ? input(b, 2, 1) : 1;
    int32_t start = input(b, 1, 1);
    if (!v1) {
        step = input(b, 2, 1);
        if (!step) step = 1;
    }
    int32_t current = v1 ? 0 : (int32_t)output(b);
    bool reset = nmo_engine_block_is_input_active(b, 0);
    nmo_engine_block_activate_input(b, reset ? 0 : 1, false);
    if (v1 && !reset) current = (int32_t)output(b);
    current = reset ? start : (int32_t)((uint32_t)current + (uint32_t)step);
    bool done;
    if (v1) {
        limit = input(b, 0, 10);
        done = step > 0 ? current > (int32_t)((uint32_t)limit + (uint32_t)start - 1u)
                        : (int32_t)((uint32_t)start - (uint32_t)current) >=
                          (int32_t)((uint32_t)limit * (0u - (uint32_t)step));
    } else {
        nmo_engine_block_set_output_value(b, 0, &current, 4);
        done = (int64_t)(int32_t)((uint32_t)current - (uint32_t)start) / step >= limit;
    }
    nmo_engine_block_activate_output(b, done ? 0 : 1, true);
    if (v1 && !done) nmo_engine_block_set_output_value(b, 0, &current, 4);
}

static int switch_message(nmo_engine_block_t *b, eng_vm_frame_t *f, bool *flushed)
{
    nmo_engine_t *e = b->engine;
    const eng_node_t *n = node_at(e, (uint32_t)b->node);
    if (input_pulse(e, b->node, 1)) {
        set_pulse(e, n->first_input, 1, false);
        return NMO_ENGINE_BR_OK;
    }
    if (input_pulse(e, b->node, 0)) set_pulse(e, n->first_input, 0, false);
    if (!e->messages.received.count) return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    nmo_object_id_t owner = n->owner;
    int count = nmo_engine_block_last_frame_message_count(b, owner);
    if (!count) return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    flush(f);
    *flushed = true;
    for (int i = 0; i < nmo_engine_block_input_parameter_count(b); ++i) {
        int32_t type = input(b, i, -1);
        for (int j = 0; j < count; ++j)
            if (nmo_engine_block_last_frame_message_type(b, owner, j) == type)
                nmo_engine_block_activate_output(b, i, true);
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

static uint32_t integer_op(unsigned op, eng_vm_reg_t a, eng_vm_reg_t b)
{
    switch (op) {
    case ENG_SC_ADD: return a.u32 + b.u32;
    case ENG_SC_SUB: return a.u32 - b.u32;
    case ENG_SC_MUL: return a.u32 * b.u32;
    case ENG_SC_MIN: return a.i32 < b.i32 ? a.u32 : b.u32;
    case ENG_SC_MAX: return a.i32 > b.i32 ? a.u32 : b.u32;
    case ENG_SC_AND: return a.u32 & b.u32;
    case ENG_SC_OR: return a.u32 | b.u32;
    case ENG_SC_XOR: return a.u32 ^ b.u32;
    case VM_MOD: return b.i32 ? (uint32_t)((int64_t)a.i32 % b.i32) : 0;
    default: return 0;
    }
}

static float float_op(unsigned op, float a, float b)
{
    switch (op) {
#if NMO_ENABLE_X87_EMULATION
    case ENG_SC_ADD: return nmo_param_add(a, b);
    case ENG_SC_SUB: return nmo_param_subtract(a, b);
    case ENG_SC_MUL: return nmo_param_multiply(a, b);
    case VM_NEG: return nmo_param_negate(a);
    case VM_ABS: return nmo_param_absolute(a);
    case VM_SQRT: return nmo_param_sqrt(a);
#else
    case ENG_SC_ADD: return a + b;
    case ENG_SC_SUB: return a - b;
    case ENG_SC_MUL: return a * b;
    case VM_NEG: return -a;
    case VM_ABS: return fabsf(a);
    case VM_SQRT: return sqrtf(a);
#endif
    case ENG_SC_MIN: return a < b ? a : b;
    case ENG_SC_MAX: return a > b ? a : b;
    default: return 0;
    }
}

static eng_vm_reg_t vector_op(unsigned op, eng_vm_reg_t a, eng_vm_reg_t b)
{
    eng_vm_reg_t r = {0};
    if (op == VM_DOT || op == VM_LEN) {
        if (op == VM_LEN) b = a;
        for (unsigned i = 0; i < 3; ++i)
            r.f32 = float_op(ENG_SC_ADD, r.f32, float_op(ENG_SC_MUL, a.v4[i], b.v4[i]));
        if (op == VM_LEN) r.f32 = float_op(VM_SQRT, r.f32, 0);
    } else for (unsigned i = 0; i < 3; ++i) {
        unsigned j = (i + 1) % 3, k = (i + 2) % 3;
        if (op == VM_CROSS)
            r.v4[i] = float_op(ENG_SC_SUB, float_op(ENG_SC_MUL, a.v4[j], b.v4[k]),
                               float_op(ENG_SC_MUL, a.v4[k], b.v4[j]));
        else if (op == VM_SCALE) r.v4[i] = float_op(ENG_SC_MUL, a.v4[i], b.f32);
        else r.v4[i] = float_op(op, a.v4[i], b.v4[i]);
    }
    return r;
}

static bool compare(unsigned kind, unsigned op, eng_vm_reg_t a, eng_vm_reg_t b)
{
    if (kind == VM_CMP_BOOL_BYTE) {
        a.u32 = (uint8_t)a.u32 != 0;
        b.u32 = (uint8_t)b.u32 != 0;
    }
    if (op == ENG_SC_EQ_BITS) return a.u32 == b.u32;
    if (op == ENG_SC_NE_BITS) return a.u32 != b.u32;
    bool fp = kind == VM_CMP_F32;
    switch (op) {
    case ENG_SC_LT: return fp ? a.f32 < b.f32 : a.i32 < b.i32;
    case ENG_SC_LE: return fp ? a.f32 <= b.f32 : a.i32 <= b.i32;
    case ENG_SC_GT: return fp ? a.f32 > b.f32 : a.i32 > b.i32;
    case ENG_SC_GE: return fp ? a.f32 >= b.f32 : a.i32 >= b.i32;
    default: return false;
    }
}

static bool reserve_regs(nmo_engine_t *e, eng_vm_reg_stack_t *r, uint32_t n)
{
    if (r->sp > UINT32_MAX - n) return false;
    if (r->sp + n <= r->capacity) return true;
    uint32_t cap = r->capacity ? r->capacity : 16;
    while (cap < r->sp + n) {
        if (cap > UINT32_MAX / 2u) return false;
        cap *= 2;
    }
    eng_vm_reg_t *data = nmo_alloc_zeroed_array(e->host_allocator, cap, sizeof(*data), 16);
    if (!data) return false;
    if (r->sp) memcpy(data, r->data, r->sp * sizeof(*data));
    nmo_free(e->host_allocator, r->data);
    r->data = data;
    r->capacity = cap;
    return true;
}

static inline bool poll_idle(nmo_engine_t *e, const eng_vm_child_t *c)
{
    uint32_t first = c->poll.first;
    return c->poll.mask && !e->options.fail_on &&
           !((eng_bitmap_word(&e->hot.io_active_bits, first) >> (first & 63)) & c->poll.mask);
}

static inline float test_value(eng_vm_reg_t word, unsigned flags)
{
    if (flags & 1u) return (float)(word.u32 != 0);
    return flags & 16u ? (float)word.i32 : word.f32;
}

static inline float test_operand(nmo_engine_t *e, uint16_t slot, unsigned flags)
{
    if (slot == UINT16_MAX) return 0.0f;
    eng_vm_reg_t word = {.u32 = eng_param_load_u32_fast(e, (eng_param_h){slot})};
    return test_value(word, flags);
}

static inline unsigned test_branch(int32_t op, float a, float b)
{
    if (op <= 0) return 2;
    bool match = op == 1 ? a == b : op == 2 ? a != b : op == 3 ? a < b :
                 op == 4 ? a <= b : op == 5 ? a > b : op == 6 && a >= b;
    return match ? 0u : 1u;
}

static inline bool defer_graph(nmo_engine_t *e, uint32_t graph, eng_vm_plan_t *plan);

static inline void account_word(nmo_engine_t *e, uint32_t graph, const eng_vm_plan_t *sub)
{
    uint64_t nodes = sub->accounting.nodes;
    eng_bit_set_mask(e, &e->hot.node_in_stack_bits, graph, nodes, false);
    eng_bit_set_mask(e, &e->hot.node_exec_last_bits, graph, nodes | (UINT64_C(1) << (graph & 63)), true);
    e->block_executions += sub->accounting.blocks;
}

static int run(eng_vm_frame_t *f, uint32_t base)
{
    nmo_engine_t *e = f->e;
    eng_vm_host_t *host = e->vm_host;
    const nmo_vm_proto_t *p = &f->plan->proto;
    uint32_t graph = f->graph;
    nmo_object_id_t parent_id = node_at(e, graph)->id;
    uint64_t reset = node_at(e, graph)->reset_generation;
    const uint64_t reentries = host->reentries;
    int32_t iterations = 0;
    uint32_t pc, slot = 0, child = 0;
    unsigned arm;
    eng_vm_reg_t carried;
    int result = NMO_ENGINE_BR_OK;
    bool flushed = false;
    nmo_engine_block_t block = {.engine = e};
    uint64_t ins;
#define OP ((uint8_t)ins)
#define D ((uint8_t)(ins >> 8))
#define A ((uint8_t)(ins >> 16))
#define B ((uint8_t)(ins >> 24))
#define IMM ((uint32_t)(ins >> 32))
#define AUX ((uint16_t)(ins >> 48))
#define R (host->vm_regs.data + base)
#define PARAM ((eng_param_h){IMM})
#define NEXT() goto fetch
#if ENG_VM_THREADED
#define ADDRESS(name) &&op_##name,
    static void *const dispatch[] = { ENG_VM_OPS(ADDRESS) };
#undef ADDRESS
#define CASE(name) op_##name:
#else
#define CASE(name) case VM_##name:
#endif
    /* Fuse entry with the first pop when no pulses can change the
       ready set. The remaining children are still visible in CK order. */
    eng_vm_plan_t *plan = f->plan;
    if (!(plan->pulses | plan->pulse_count) && !plan->scan_links && !plan->active_count &&
        !e->shutdown_requested && !e->failed &&
        e->options.max_iterations >= 0) {
first_ready:
        if (eng_count_executions(e)) e->profile.frame.links_parsed += (int32_t)p->link_count;
        node_at(e, graph)->stack_count = 0;
        if (!plan->active) goto leave;
        slot = low_bit(plan->active);
        mark_dispatch(e, graph, p->children[slot].node.idx, NMO_ENGINE_VM_MASK_POP);
        uint64_t rest = plan->active & (plan->active - 1);
        if (rest) prepare_queue(f, rest);
        goto pop_child;
    }
    goto enter_graph;
fetch:
    ins = p->code[pc++];
#if ENG_VM_THREADED
    goto *dispatch[OP];
#else
    switch (OP) {
#endif
    CASE(ENTER_GRAPH)
enter_graph:
        enter(f);
        goto dispatch_next;
    CASE(DISPATCH_NEXT)
dispatch_next:
        if (ENG_UNLIKELY(e->failed || e->shutdown_requested)) goto failed;
        if (!f->mask && !f->count) goto leave;
        if (ENG_UNLIKELY(iterations > e->options.max_iterations)) {
            flush(f);
            eng_emit(e, NMO_ENGINE_EVENT_INFINITE_LOOP, graph, 0, iterations);
            result = NMO_ENGINE_BR_INFINITELOOP;
            goto leave;
        }
        if (f->mask) {
            slot = low_bit(f->mask);
            f->mask &= f->mask - 1;
            mark_dispatch(e, graph, p->children[slot].node.idx, NMO_ENGINE_VM_MASK_POP);
        } else {
            slot = f->plan->stack[--f->count];
            mark_dispatch(e, graph, p->children[slot].node.idx, NMO_ENGINE_VM_STACK_POP);
        }
pop_child:
        eng_set_node_in_stack(e, p->children[slot].node.idx, false);
begin_child:
        ++iterations;
        child = p->children[slot].node.idx;
        pc = p->children[slot].pc;
        block.node = (int32_t)child;
        flushed = false;
        result = NMO_ENGINE_BR_OK;
        if (!p->children[slot].inlined) {
            /* vm_ir_build emits each non-inlined child as CALL followed by one routing instruction. */
            ins = p->code[pc++];
            goto call_child;
        }
        /* Keep the queue local until an instruction can invoke a callback. */
        ++e->vm_host->inline_calls;
        count_node(e, child, true);
        NEXT();
    CASE(LD_IMM32)
        R[D].u32 = IMM;
        NEXT();
    CASE(LD_F32)
    CASE(LD_U32)
        R[D].u32 = eng_param_load_u32_fast(e, PARAM);
        NEXT();
    CASE(LD_BOOL_BYTE)
        R[D].u32 = *(const uint8_t *)eng_param_slot_ro(e, IMM) != 0;
        NEXT();
    CASE(LD_V3)
    CASE(LD_V4)
        memcpy(&R[D], eng_param_slot_ro(e, IMM), OP == VM_LD_V3 ? 12 : 16);
        NEXT();
    CASE(ST_F32)
    CASE(ST_U32)
        eng_param_store_u32_fast(e, PARAM, R[D].u32);
        NEXT();
    CASE(ST_V3)
    CASE(ST_V4) {
        void *dst = eng_param_slot_mut(e, IMM);
        if (dst) memcpy(dst, &R[D], OP == VM_ST_V3 ? 12 : 16);
        NEXT();
    }
    CASE(ST_PARAM_SLOW) {
        if (!flushed) flush(f);
        flushed = true;
        eng_vm_reg_t value = R[D];
        eng_param_write(e, &NMO_ARRAY_DATA(eng_param_t, &e->params)[IMM], &value, A);
        NEXT();
    }
    CASE(OP_EVAL_HOST)
        if (!flushed) flush(f);
        flushed = true;
        eng_operation_run(e, &NMO_ARRAY_DATA(eng_operation_t, &e->operations)[IMM]);
        NEXT();
    CASE(LD_PARAM_HOST) {
        eng_param_t *pin = IMM < e->params.count ? &NMO_ARRAY_DATA(eng_param_t, &e->params)[IMM] : NULL;
        const eng_param_t *src = eng_param_real_source(e, pin);
        if (src && src->value.size) {
            uint32_t len = src->value.size;
            memcpy(&R[D], eng_param_value(e, src)->data, len < 4 ? len : 4);
        }
        NEXT();
    }
    CASE(ALU_I32)
        R[D].u32 = integer_op(AUX, R[A], R[B]);
        NEXT();
    CASE(ALU_F32)
        R[D].f32 = float_op(AUX, R[A].f32, R[B].f32);
        NEXT();
    CASE(ALU_V3)
        R[D] = vector_op(AUX, R[A], R[B]);
        NEXT();
    CASE(CVT_I32_F32)
        R[D].f32 = (float)R[A].i32;
        NEXT();
    CASE(CVT_F32_I32)
        R[D].i32 = R[A].f32 >= -2147483648.0f && R[A].f32 < 2147483648.0f ?
                   (int32_t)R[A].f32 : INT32_MIN;
        NEXT();
    CASE(CMP_I32)
    CASE(CMP_F32)
    CASE(CMP_BOOL_BYTE)
        R[D].u32 = compare(OP, AUX, R[A], R[B]);
        NEXT();
    CASE(COPY_SCALAR)
        R[D].u32 = R[A].u32;
        NEXT();
    CASE(JMP)
        pc += IMM;
        NEXT();
    CASE(BR_Z)
    CASE(BR_NZ)
        if ((R[D].u32 != 0) == (OP == VM_BR_NZ)) pc += IMM;
        NEXT();
    CASE(SWITCH_I32_DENSE)
        /* Inline table of relative JMP instructions followed by the default. */
        pc += R[D].u32 < IMM ? R[D].u32 : IMM;
        NEXT();
    CASE(BB_CALCULATOR) {
        /* A same-width string edit does not change the epoch. Guard before
           consuming any pulse or operand, and skip the entire lowered body
           on a miss, including every expanded DataChanged destination. */
        const eng_vm_formula_t *formula = &p->formulas[A | (B << 8)];
        eng_value_t text = eng_param_view(e, &NMO_ARRAY_DATA(eng_param_t, &e->params)[IMM]);
        if (text.size != formula->size || memcmp(text.data, formula->text, text.size) ||
            !eng_calc_environment()) {
            flush(f);
            flushed = true;
            result = eng_block_call(e, child, node_at(e, child)->fn);
            pc += D;
        } else {
            set_pulse(e, node_at(e, child)->first_input, 0, false);
            set_pulse(e, node_at(e, child)->first_output, 0, true);
        }
        NEXT();
    }
    CASE(BB_SOUND_CONTROL)
        carried.u32 = eng_param_load_u32_fast(e, PARAM);
sound_control: {
        for (;;) {
            set_pulse(e, node_at(e, child)->first_input, 0, false);
            uint16_t next = (uint16_t)(ins >> 16);
            bool chain = next && !e->options.fail_on && iterations <= e->options.max_iterations &&
                         can_tail(f, next - 1u);
            if (!chain) set_pulse(e, node_at(e, child)->first_output, 0, true);
            nmo_object_id_t sound = nmo_engine_block_target(&block);
            if (host->set_sound_control(e, sound, (nmo_engine_sound_control_t)D, carried.f32) &&
                ENG_UNLIKELY(e->trace || e->options.fail_on))
                eng_emit(e, NMO_ENGINE_EVENT_EFFECT, child, sound, 0);
            if (!chain) break;
            /* Only the callback-free service separates these direct reads.
               On failure materialize the pulse for the ordinary exit. */
            if (ENG_UNLIKELY(e->failed || e->shutdown_requested || !eng_vm_valid(e, p))) {
                set_pulse(e, node_at(e, child)->first_output, 0, true);
                eng_set_node_active(e, child, false);
                ins = p->code[pc];
                goto check_region;
            }
            eng_set_node_active(e, child, false);
            if (eng_io_active(e, p->children[slot].output.idx))
                eng_set_io_active(e, p->children[slot].output.idx, false);
            if (ENG_UNLIKELY(e->failed)) goto failed;
            slot = next - 1u;
            ++iterations;
            child = p->children[slot].node.idx;
            mark_dispatch(e, graph, child, NMO_ENGINE_VM_JUMP);
            block.node = (int32_t)child;
            ++host->inline_calls;
            count_node(e, child, true);
            pc = p->children[slot].pc;
            ins = p->code[pc++];
        }
        NEXT();
    }
    CASE(BB_PER_SECOND) {
        const eng_node_t *n = node_at(e, child);
        set_pulse(e, n->first_input, 0, false);
        set_pulse(e, n->first_output, 0, true);
        uint32_t dst = (uint16_t)(ins >> 16);
        float value[4];
        memcpy(value, eng_param_slot_ro(e, IMM), D);
        const float seconds = e->delta * 0.001f;
        for (unsigned j = 0; j < D / sizeof(float); ++j) value[j] *= seconds;
        if (memcmp(value, eng_param_slot_ro(e, dst), D)) {
            void *data = eng_param_slot_mut(e, dst);
            if (data) memcpy(data, value, D);
        }
        NEXT();
    }
    CASE(BB_GROUP_NEXT)
    CASE(BB_GROUP_NEAREST) {
        const eng_node_t *n = node_at(e, child);
        nmo_object_id_t id = eng_param_load_u32_fast(e, (eng_param_h){(uint16_t)IMM});
        const eng_group_t *group = eng_find_group(e, id);
        bool nearest = OP == VM_BB_GROUP_NEAREST;
        if (nearest) {
            set_pulse(e, n->first_input, 0, false);
            set_pulse(e, n->first_output, 0, true);
        }
        if (!group || group->count > INT32_MAX) {
            /* Iterator leaves both inputs untouched on an invalid group. */
            if (!nearest) set_pulse(e, n->first_output, 0, true);
            result = NMO_ENGINE_BR_PARAMETERERROR;
            pc += D;
            NEXT();
        }
        uint32_t word = eng_param_load_u32_fast(e, (eng_param_h){AUX});
        if (nearest) {
            nmo_vector_t point;
            memcpy(&point, eng_param_slot_ro(e, (uint16_t)(ins >> 16)), sizeof(point));
            nmo_engine_entity_transform_point(e, word, &point, false, &point);
            R[0].u32 = nmo_engine_group_nearest_except(e, id, (int32_t)group->count, point, word, &R[1].f32);
        } else {
            bool start = input_pulse(e, child, 0);
            set_pulse(e, n->first_input, start ? 0 : 1, false);
            int32_t index = start ? 0 : (int32_t)(word + 1u);
            if (index >= (int32_t)group->count) {
                set_pulse(e, n->first_output, 0, true);
                pc += D;
                NEXT();
            }
            R[0].u32 = index < 0 ? 0 : group->objects[index];
            R[1].i32 = index;
            set_pulse(e, n->first_output, 1, true);
        }
        NEXT();
    }
    CASE(BB_GET_CELL) {
        /* No live cell pointer crosses a callback. On a schema change or
           invalid target, the original function still sees both inputs. */
        const eng_array_t *array = eng_find_array(e, nmo_engine_block_target(&block));
        uint32_t row = eng_param_load_u32_fast(e, (eng_param_h){(uint16_t)IMM});
        uint32_t column = eng_param_load_u32_fast(e, (eng_param_h){AUX});
        if (!array || array->row_count > INT32_MAX || row >= array->row_count || column > INT32_MAX ||
            column >= array->column_count || array->columns[column].type != D) {
            flush(f);
            flushed = true;
            result = eng_block_call(e, child, node_at(e, child)->fn);
            NEXT();
        }
        uint32_t value = eng_array_cell(array, row, column)->value;
        /* The output type is guarded by the program key. The cell and the
           referenced object's class are both live on every execution. */
        if (D == CKARRAYTYPE_OBJECT &&
            !eng_is_child_class(e, eng_object_class(e, value), p->children[slot].cell_class))
            value = 0;
        set_pulse(e, node_at(e, child)->first_input, 0, false);
        eng_param_h out = {(uint16_t)(ins >> 16)};
        if (eng_param_load_u32_fast(e, out) != value) eng_param_store_u32_fast(e, out, value);
        /* The success pulse dies at the immediately selected Test. No
           host, hook or other ready node can see it. The cell output stays
           public, and an already pending error pulse forces normal fan-out. */
        uint16_t test = p->children[slot].consumer;
        if (test != UINT16_MAX && !e->options.fail_on && !e->failed &&
            iterations <= e->options.max_iterations && can_tail(f, test)) {
            uint64_t route = p->code[pc];
            uint32_t first = (uint32_t)(route >> 32);
            if (!((eng_bitmap_word(&e->hot.io_active_bits, first) >> (first & 63)) &
                  (uint16_t)(route >> 16))) {
                eng_set_node_active(e, child, false);
                if (ENG_UNLIKELY(e->failed)) goto failed;
                ++host->tails;
                ++host->inline_calls;
                ++iterations;
                slot = test;
                child = p->children[slot].node.idx;
                mark_dispatch(e, graph, child, NMO_ENGINE_VM_JUMP);
                count_node(e, child, true);
                pc = p->children[slot].pc;
                ins = p->code[pc++];
                goto compare_words;
            }
        }
        set_pulse(e, node_at(e, child)->first_output, 0, true);
        NEXT();
    }
    CASE(BB_COUNTDOWN) {
        /* The child prelude has already counted this execution. On expiry or
           either input pulse invoke the live function with the canonical queue. */
        if (!input_pulse(e, child, 1) && !input_pulse(e, child, 0)) {
            uint32_t delay = eng_param_load_u32_fast(e, PARAM);
            if (delay > 1 && delay <= INT32_MAX) {
                eng_param_store_u32_fast(e, PARAM, delay - 1);
                result = NMO_ENGINE_BR_ACTIVATENEXTFRAME;
                NEXT();
            }
        }
        flush(f);
        flushed = true;
        result = eng_block_call(e, child, node_at(e, child)->fn);
        NEXT();
    }
    CASE(BB_KEY_EVENT) {
        mark_dispatch(e, graph, child, NMO_ENGINE_VM_KEY_EVENT);
        bool idle = poll_idle(e, &p->children[slot]);
        if (!idle && input_pulse(e, child, 1)) {
            set_pulse(e, node_at(e, child)->first_input, 1, false);
            NEXT();
        }
        bool reset_key = !idle && input_pulse(e, child, 0);
        if (reset_key) set_pulse(e, node_at(e, child)->first_input, 0, false);
        uint32_t previous = reset_key ? 0 : eng_param_load_u32_fast(e, PARAM);
        bool down = host->key_down(e, eng_param_load_u32_fast(e, eng_vm_key_slot(ins)));
        /* A noncanonical true word must still be normalized. */
        if (idle && previous == (uint32_t)down && !trace_controls(e)) {
            mark_dispatch(e, graph, child, NMO_ENGINE_VM_KEY_IDLE);
            goto dispatch_next;
        }
        if ((previous != 0) != down) {
            set_pulse(e, node_at(e, child)->first_output, down ? 0 : 1, true);
            if (!trace_controls(e))
                mark_dispatch(e, graph, child, down ? NMO_ENGINE_VM_KEY_PRESS : NMO_ENGINE_VM_KEY_RELEASE);
        }
        eng_param_store_u32_fast(e, PARAM, down);
        result = NMO_ENGINE_BR_ACTIVATENEXTFRAME;
        NEXT();
    }
    CASE(BB_TEST_WORDS)
compare_words:
    CASE(BB_TEST) {
        int32_t op;
        float a, b;
        if (OP == VM_BB_TEST_WORDS) {
            set_pulse(e, node_at(e, child)->first_input, 0, false);
            op = (int32_t)eng_param_load_u32_fast(e, (eng_param_h){(uint16_t)(ins >> 16)});
            a = test_operand(e, (uint16_t)IMM, D >> 1);
            b = test_operand(e, AUX, D >> 2);
        } else {
            op = R[0].i32;
            a = D & 2u ? (float)(R[1].u32 != 0) : R[1].f32;
            b = D & 4u ? (float)(R[2].u32 != 0) : R[2].f32;
        }
        arm = test_branch(op, a, b);
        if (OP == VM_BB_TEST_WORDS) goto conditional;
        if (arm < 2) set_pulse(e, node_at(e, child)->first_output, arm, true);
        NEXT();
    }
    CASE(BB_NOP) {
        const eng_node_t *n = node_at(e, child);
        for (uint32_t j = 0; j < n->input_count; ++j) {
            int32_t io = *eng_index(e, n->first_input + j);
            if (io >= 0) eng_set_io_active(e, io, false);
        }
        for (uint32_t j = 0; j < n->output_count; ++j) {
            int32_t io = *eng_index(e, n->first_output + j);
            if (io >= 0) eng_set_io_active(e, io, true);
        }
        NEXT();
    }
    CASE(BB_SWITCH_WORD)
        set_pulse(e, node_at(e, child)->first_input, 0, false);
        arm = eng_param_load_u32_fast(e, PARAM) ? 0 : 1;
conditional:
        /* Only direct loads reach this label. No callback can observe a
           transient pulse or invalidate the plan. Pending pulses need both
           outputs processed in canonical order, even with a disabled Test. */
        ins = p->code[pc];
        if (D && !trace_controls(e) && !e->options.fail_on && !e->failed &&
            !((eng_bitmap_word(&e->hot.io_active_bits, IMM) >> (IMM & 63)) & (uint16_t)(ins >> 16))) {
            eng_set_node_active(e, child, false);
            if (arm < 2 && p->children[slot].branch[arm] != UINT16_MAX)
                fire_last(f, p->children[slot].branch[arm]);
            goto dispatch_next;
        }
        if (arm < 2) set_pulse(e, node_at(e, child)->first_output, arm, true);
        goto route_child;
    CASE(BB_BINARY_SWITCH)
        if (D) set_pulse(e, node_at(e, child)->first_output, R[0].u32 ? 0 : 1, true);
        else set_pulse(e, node_at(e, child)->first_input, 0, false);
        NEXT();
    CASE(BB_IDENTITY_SCALAR)
    CASE(BB_GET_DELTA_TIME)
        if (OP == VM_BB_GET_DELTA_TIME) {
            if (D) R[0].i32 = (int32_t)e->delta;
            else R[0].f32 = e->delta;
        } else {
            if (D) eng_emit(e, NMO_ENGINE_EVENT_OPERATION, child, 0, NMO_OK);
            uint16_t forward = (uint16_t)(ins >> 16);
            if (forward && !flushed && !e->options.fail_on && !e->failed &&
                iterations <= e->options.max_iterations && can_tail(f, forward - 1u)) {
                /* No other ready child or observer can see the transient
                   output or activation. Consume any pre-existing pulse. */
                set_pulse(e, node_at(e, child)->first_input, 0, false);
                eng_set_io_active(e, p->children[slot].output.idx, false);
                eng_set_node_active(e, child, false);
                if (ENG_UNLIKELY(e->failed)) goto failed;
                unsigned mask = IMM & 7u;
                carried.u32 = R[IMM >> 8].u32;
                slot = forward - 1u;
                child = p->children[slot].node.idx;
                mark_dispatch(e, graph, child, NMO_ENGINE_VM_JUMP);
                block.node = (int32_t)child;
                ++iterations;
                ++host->tails;
                ++host->forwarded;
                ++host->inline_calls;
                count_node(e, child, true);
                pc = p->children[slot].pc;
                ins = p->code[pc++];
                if (mask == 4) goto sound_control;
                set_pulse(e, node_at(e, child)->first_input, 0, false);
                int32_t op = (int32_t)eng_param_load_u32_fast(e, (eng_param_h){(uint16_t)(ins >> 16)});
                float a = mask & 1 ? test_value(carried, D >> 1) : test_operand(e, (uint16_t)IMM, D >> 1);
                float b = mask & 2 ? test_value(carried, D >> 2) : test_operand(e, AUX, D >> 2);
                arm = test_branch(op, a, b);
                goto conditional;
            }
        }
        set_pulse(e, node_at(e, child)->first_input, 0, false);
        set_pulse(e, node_at(e, child)->first_output, 0, true);
        NEXT();
    CASE(BB_DELAYER_STEP)
    CASE(BB_TIMER_STEP)
        flush(f);
        flushed = true;
        result = timer(&block, D != 0, OP == VM_BB_DELAYER_STEP);
        NEXT();
    CASE(BB_COUNTER_STEP)
        flush(f);
        flushed = true;
        counter(&block, D);
        NEXT();
    CASE(BB_SWITCH_ON_MSG)
        if (!trace_controls(e) && !e->messages.received.count && poll_idle(e, &p->children[slot])) goto dispatch_next;
        result = switch_message(&block, f, &flushed);
        NEXT();
    CASE(CALL_SUBGRAPH)
    CASE(CALL_BB_HOST)
call_child:
        if (OP == VM_CALL_SUBGRAPH) {
            eng_vm_plan_t *sub = host->vm_cache[child].plan;
            if (sub && !sub->running && eng_vm_valid(e, &sub->proto)) {
                /* Both shortcuts require every active child to be eligible.
                   Keep the subscription record cold for runnable graphs. */
                if (!(sub->active & ~sub->sleepers) &&
                    defer_graph(e, child, sub)) {
                    ++host->graphs;
                    if (ENG_UNLIKELY(e->failed || e->shutdown_requested)) goto failed;
                    if (!node_at(e, child)->output_count) goto dispatch_next;
                    ins = p->code[pc];
                    goto route_links;
                }
                /* Fuse the statically ordered entry with this call. The
                   first pop has no incoming work to reorder it. Keep the
                   caller published across any nested host or OSR exit. */
                if (sub->active && !sub->active_count && !sub->pulses && !sub->pulse_count &&
                    !sub->scan_links && !e->options.fail_on && !e->failed && !e->shutdown_requested &&
                    e->options.max_iterations >= 0 &&
                    sub->proto.reg_count <= host->vm_regs.capacity - host->vm_regs.sp) {
                    /* A closed leaf cannot observe its caller's queue.
                       Other calls retain publication for fallback and OSR. */
#ifdef NMO_VM_GRAPH_SSA
                    if (sub->proto.effects & (VM_OBSERVE | VM_NESTED))
#endif
                        flush(f);
                    f->slot = slot;
                    f->iterations = iterations;
                    f->reset = reset;
                    f->id = parent_id;
                    sub->frame = (eng_vm_frame_t){.e = e, .graph = child, .plan = sub, .caller = f};
                    f = &sub->frame;
                    graph = child;
                    plan = sub;
                    p = &sub->proto;
                    base = host->vm_regs.sp;
                    host->vm_regs.sp += p->reg_count;
                    sub->running = true;
                    ++host->graphs;
                    count_node(e, graph, false);
                    parent_id = node_at(e, graph)->id;
                    reset = node_at(e, graph)->reset_generation;
                    iterations = 0;
                    mark_dispatch(e, graph, graph, NMO_ENGINE_VM_FUSED_ENTER);
                    goto first_ready;
                }
            }
        }
        if (OP == VM_CALL_SUBGRAPH || (D & ENG_VM_CAPS) != ENG_VM_CAPS) {
            flush(f);
            flushed = true;
        }
        /* A live BB can use the current frame's block context. Keep the
           scheduler for subgraphs, unbound blocks and presentation policy.
           Resolve the function on each call. No world pointer survives it. */
        if (OP == VM_CALL_BB_HOST && node_at(e, child)->fn &&
            !(node_at(e, child)->block && node_at(e, child)->block->search_flow)) {
            if (!e->failed) {
                count_node(e, child, true);
                int rc = node_at(e, child)->fn(&block);
                if (!(rc & NMO_ENGINE_BR_ACTIVATENEXTFRAME)) eng_set_node_active(e, child, false);
                if (ENG_UNLIKELY(e->trace || e->options.fail_on))
                    eng_emit(e, NMO_ENGINE_EVENT_EXECUTE, child, 0, rc);
            }
        } else (void)eng_execute(e, (int32_t)IMM);
        ins = p->code[pc];
        goto check_region;
    CASE(TAIL_JMP_CHILD)
    CASE(FIRE_OUT_MULTI)
    CASE(DELAY_LINK)
    CASE(FIRE_OUT_ONE)
route_child: {
        if (p->children[slot].inlined) {
            if (!(result & NMO_ENGINE_BR_ACTIVATENEXTFRAME)) eng_set_node_active(e, child, false);
            if (ENG_UNLIKELY(e->trace || e->options.fail_on)) eng_emit(e, NMO_ENGINE_EVENT_EXECUTE, child, 0, result);
            result = NMO_ENGINE_BR_OK;
            /* Keep callback-free instructions in the region across the
               routing boundary. Every slow store, operation or BB fallback
               publishes the queue before entering external code. Host calls
               always take check_region, including all-capability calls. */
            if (!flushed) {
                if (ENG_UNLIKELY(e->failed || e->shutdown_requested)) goto failed;
                goto route_links;
            }
        }
check_region:
        if (ENG_UNLIKELY(e->failed || e->shutdown_requested)) goto failed;
        if (ENG_UNLIKELY(!eng_vm_valid(e, p) || host->reentries != reentries ||
                         node_at(e, graph)->reset_generation != reset || needs_interpreter(e))) {
            ++host->osr_exits;
            if (eng_destroyed(e, parent_id)) {
                result = NMO_ENGINE_BR_GENERICERROR;
                goto finish;
            }
            if (!flushed) {
                f->published = false;
                flush(f);
            }
            mark_dispatch(e, graph, child, NMO_ENGINE_VM_RESUME);
            eng_find_next(e, graph, child);
            result = eng_execute_graph_resume(e, graph, iterations, true);
            goto finish;
        }
route_links:
        if (OP == VM_FIRE_OUT_MULTI) {
            const eng_vm_child_t *c = &p->children[slot];
            uint16_t mask = (uint16_t)(ins >> 16);
            uint16_t live = mask ? (uint16_t)((eng_bitmap_word(&e->hot.io_active_bits, IMM) >>
                                               (IMM & 63)) & mask) : 0;
            if (live == 1 && c->consumer != UINT16_MAX && iterations <= e->options.max_iterations &&
                can_tail(f, c->consumer)) {
                eng_set_io_active(e, IMM, false);
                ++host->tails;
                slot = c->consumer;
                mark_dispatch(e, graph, p->children[slot].node.idx, NMO_ENGINE_VM_JUMP);
                goto begin_child;
            }
            if (!mask || live) fan_out(f, child);
        } else if (eng_io_active(e, p->children[slot].output.idx)) {
            eng_set_io_active(e, p->children[slot].output.idx, false);
            /* A single immediate edge already names its successor. Continue
               the region only if enqueue + pop would select it. Ordinary
               edges still publish both pulses before any observer can run.
               Only a proven tail may omit those writes. */
            uint16_t next = (uint16_t)(ins >> 16);
            if (next != UINT16_MAX && iterations <= e->options.max_iterations && can_tail(f, next)) {
                if (OP == VM_TAIL_JMP_CHILD) {
                    ++host->tails;
                } else {
                    const eng_link_t *link = &NMO_ARRAY_DATA(eng_link_t, &e->links)[IMM];
                    eng_set_io_active(e, link->target, true);
                    eng_set_node_active(e, p->children[next].node.idx, true);
                    if (ENG_UNLIKELY(e->failed)) goto failed;
                }
                slot = next;
                mark_dispatch(e, graph, p->children[slot].node.idx, NMO_ENGINE_VM_JUMP);
                goto begin_child;
            }
            fire_last(f, IMM);
        }
        goto dispatch_next;
    }
    CASE(EXIT_GRAPH)
leave:
        if (!e->failed && !e->shutdown_requested) {
            eng_node_t *g = node_at(e, graph);
            if (g->delayed_count) eng_tick_links(e, graph);
            bool active = g->delayed_count || (f->plan->active | f->plan->waiting) ||
                          f->plan->active_count || f->plan->waiting_count;
            eng_set_node_active(e, graph, active);
            if (!active && (g->flags & CKBEHAVIOR_SCRIPT)) eng_scene_script_stopped(e, graph);
            if (result == NMO_ENGINE_BR_OK) node_at(e, graph)->stack_count = 0;
        }
        goto finish;
#if !ENG_VM_THREADED
    }
#endif
failed:
    if (!flushed && !eng_destroyed(e, parent_id)) {
        f->published = false;
        flush(f);
    }
    result = NMO_ENGINE_BR_BEHAVIORERROR;
finish:
    if (!f->caller) return result;
#ifdef NMO_VM_GRAPH_SSA
    /* Fused entries always start with a nonempty ready set. Suppress
       exports on interruption, including an iteration-limit exit. */
    /* Keep no borrowed register or plan across a possible event callback. */
    bool observed = (p->effects & (VM_OBSERVE | VM_NESTED)) != 0;
    uint32_t exported = ENG_HANDLE_NULL, word = 0;
    if (p->exit_word != ENG_HANDLE_NULL && iterations && result == NMO_ENGINE_BR_OK &&
        !e->failed && !e->shutdown_requested && !trace_controls(e) && !e->options.fail_on &&
        eng_vm_valid(e, p) && !(node_at(e, graph)->flags & CKBEHAVIOR_SCRIPT)) {
        exported = p->exit_word;
        word = R[0].u32;
    }
#endif
    plan->running = false;
    host->vm_regs.sp = base;
    child = graph;
    f = f->caller;
    plan->frame.caller = NULL;
    plan = f->plan;
    p = &plan->proto;
    base -= p->reg_count;
    graph = f->graph;
    parent_id = f->id;
    reset = f->reset;
    slot = f->slot;
    iterations = f->iterations;
    if (ENG_UNLIKELY(e->trace || e->options.fail_on))
        eng_emit(e, NMO_ENGINE_EVENT_EXECUTE, child, 0, result);
    result = NMO_ENGINE_BR_OK;
    ins = p->code[p->children[slot].pc + 1];
#ifdef NMO_VM_GRAPH_SSA
    flushed = observed;
    /* Link the callee's exit version to the caller's first scalar use.
       This is a guarded edge, never a replacement of the shared entry PC.
       Every scheduler guard must succeed before consuming the pulse. */
    if (exported != ENG_HANDLE_NULL && OP == VM_FIRE_OUT_ONE && !trace_controls(e) &&
        !e->profile.enabled && !e->options.fail_on && host->reentries == reentries &&
        eng_vm_valid(e, p) && node_at(e, graph)->reset_generation == reset &&
        iterations <= e->options.max_iterations && eng_io_active(e, p->children[slot].output.idx)) {
        uint16_t next = (uint16_t)(ins >> 16);
        if (next < p->child_count && can_tail(f, next)) {
            uint32_t entry = p->children[next].pc;
            uint64_t use = p->code[entry];
            if (((uint8_t)use == VM_LD_U32 || (uint8_t)use == VM_LD_F32) &&
                (uint32_t)(use >> 32) == exported) {
                eng_set_io_active(e, p->children[slot].output.idx, false);
                eng_set_io_active(e, NMO_ARRAY_DATA(eng_link_t, &e->links)[IMM].target, true);
                slot = next;
                child = p->children[slot].node.idx;
                mark_dispatch(e, graph, child, NMO_ENGINE_VM_JUMP);
                eng_set_node_active(e, child, true);
                if (ENG_UNLIKELY(e->failed)) goto failed;
                ++iterations;
                block.node = (int32_t)child;
                flushed = false;
                ++host->forwarded;
                ++host->inline_calls;
                count_node(e, child, true);
                R[(uint8_t)(use >> 8)].u32 = word;
                pc = entry + 1;
                goto fetch;
            }
        }
    }
#else
    flushed = true;
#endif
    goto check_region;
}

#if ENG_VM_THREADED
#pragma GCC diagnostic pop
#endif

/* Prepare active roots after LOAD and scene notifications. Compiling them
 * during the first frame would consume the host allocator's first failure
 * before a block has a chance to handle it. Nested programs remain lazy. */
void eng_vm_prepare_scripts(nmo_engine_t *e)
{
    if (needs_interpreter(e)) return;
    for (uint32_t i = 0; i < e->nodes.count; ++i) {
        const eng_node_t *n = node_at(e, i);
        if (n->uses_function || !(n->flags & CKBEHAVIOR_SCRIPT) || !eng_node_active(e, i)) continue;
        eng_vm_plan_t *plan = eng_vm_compile(e, i);
        if (plan) (void)reserve_regs(e, &e->vm_host->vm_regs, plan->proto.reg_count);
    }
}

/* A group of unchanged polls needs no queue or register frame. Validate
   the entire group before touching any counters or stack flags: even the
   last key can wake an earlier block. A countdown writes a possibly aliased
   word, so it still has to be the sole active child.

   Count graph invocations, never elapsed time. The world word remains the
   authoritative distance to wakeup, even after a restore or a local edit.
   Pending pulses, expiry and observable callbacks always use normal dispatch. */
static bool latch_unchanged(nmo_engine_t *e, const eng_vm_child_t *c, unsigned pin)
{
    uint32_t child = c->node.idx;
    if (eng_node_active(e, child) || eng_node_in_stack(e, child)) return false;
    uint32_t first = c->poll.first, shift = first & 63;
    uint64_t live = eng_bitmap_word(&e->hot.io_active_bits, first) >> shift;
    if (shift > 48 && (c->poll.mask >> (64 - shift)))
        live |= eng_bitmap_word(&e->hot.io_active_bits, first + 64 - shift) << (64 - shift);
    if (live & c->poll.mask) return false;
    const eng_node_t *n = node_at(e, child);
    bool legacy = n->intrinsic == NMO_ENGINE_INTRINSIC_STREAM_V1;
    if (!(legacy ? n->pout_count : n->local_count)) return false;
    eng_param_h slot = {(uint32_t)*eng_index(e, legacy ? n->first_pout : n->first_local)};
    if (slot.idx >= e->params.count || eng_param_size_tag(e, slot) != 4) return false;
    const eng_param_t *state = &NMO_ARRAY_DATA(eng_param_t, &e->params)[slot.idx];
    if (state->kind != (legacy ? ENG_PARAM_OUTPUT : ENG_PARAM_LOCAL) || state->myself) return false;
    return eng_param_load_u32_fast(e, slot) == (legacy ? pin : 1u << pin);
}

/* Project a proven idle set to a single world word. Reuse only the
   mapping, never the previous wake decision or the bitmap contents.
   A synthetic latch was checked outside the stack by latch_unchanged. */
static uint64_t project_polls(nmo_engine_t *e, uint32_t graph, eng_vm_plan_t *plan, uint32_t latch)
{
    uint64_t ready = plan->active;
    if (plan->accounting.ready == ready && plan->accounting.latch == latch)
        return plan->accounting.nodes;
    plan->accounting.latch = latch;
    uint64_t nodes = 0;
    uint32_t blocks = counts_as_block(node_at(e, graph));
    for (uint64_t bits = ready;;) {
        uint32_t id;
        if (bits) {
            id = plan->proto.children[low_bit(bits)].node.idx;
            bits &= bits - 1;
        } else if (latch) {
            id = plan->proto.children[latch - 1].node.idx;
            latch = 0;
        } else break;
        if ((id >> 6) != (graph >> 6)) {
            nodes = 0;
            break;
        }
        nodes |= UINT64_C(1) << (id & 63);
        blocks += counts_as_block(node_at(e, id));
    }
    plan->accounting.nodes = nodes;
    plan->accounting.blocks = blocks;
    plan->accounting.ready = ready;
    return nodes;
}

static inline void account_polls(nmo_engine_t *e, uint32_t graph, eng_vm_plan_t *plan, uint32_t latch)
{
    const nmo_vm_proto_t *p = &plan->proto;
    if (!eng_count_executions(e)) {
        uint64_t nodes = project_polls(e, graph, plan, latch);
        if (nodes) {
            account_word(e, graph, plan);
            return;
        }
    }
    if (latch) count_node(e, p->children[latch - 1].node.idx, true);
    for (uint64_t bits = plan->active; bits; bits &= bits - 1) {
        uint32_t child = p->children[low_bit(bits)].node.idx;
        eng_set_node_in_stack(e, child, false);
        count_node(e, child, true);
    }
    count_node(e, graph, false);
}

static inline bool defer_graph(nmo_engine_t *e, uint32_t graph, eng_vm_plan_t *plan)
{
    uint64_t ready = plan->active;
    if (trace_controls(e) || plan->active_count || plan->scan_links ||
        plan->pulses || plan->pulse_count || e->options.max_iterations < 0 ||
        e->shutdown_requested || e->failed || e->options.fail_on) return false;
    eng_node_t *g = node_at(e, graph);
    if (g->delayed_count || !eng_node_active(e, graph)) return false;
    const nmo_vm_proto_t *p = &plan->proto;
    bool cached = false;
    if (ready && plan->sleep.ready == ready && !plan->sleep.dirty &&
        plan->sleep.iterations - 1 <= (uint32_t)e->options.max_iterations &&
        (!plan->sleep.keys || plan->sleep.keyboard == e->vm_host->keyboard_epoch) &&
        (!plan->sleep.messages || !e->messages.received.count)) {
        /* No child dispatch or reads of sleeping ports, keys or state.
           Execution statistics and CK stack bits are still observable. */
        cached = true;
        e->vm_host->inline_calls += plan->sleep.iterations;
        account_polls(e, graph, plan, 0);
    } else if (ready && ready == plan->tick.ready) {
        /* bind_plan proved this single countdown's input and output pins
           fit one bitmap word. Use that projection at both call sites;
           after restore the binding is rebuilt before entering here.
           Never cache the counter itself: another script may alias it. */
        if (eng_bitmap_word(&e->hot.io_active_bits, plan->tick.first) & plan->tick.controls)
            return false;
        uint32_t left = eng_param_load_u32_fast(e, plan->tick.slot);
        if (left <= 1 || left > INT32_MAX) return false;
        ++e->vm_host->inline_calls;
        account_polls(e, graph, plan, 0);
        eng_param_store_u32_fast(e, plan->tick.slot, left - 1);
    } else if (ready & ~p->polls) {
        if (ready & (ready - 1)) return false;
        const eng_vm_child_t *c = &p->children[low_bit(ready)];
        uint64_t inst = p->code[c->pc];
        uint32_t child = c->node.idx;
        /* A countdown can write through an alias, so it never joins
           the read-only polls. Its control and route still share one
           dependency word when all ports fit. */
        if (c->poll.mask) {
            if (!poll_idle(e, c)) return false;
        } else {
            if (input_pulse(e, child, 1) || input_pulse(e, child, 0)) return false;
            uint64_t route = p->code[c->pc + 1];
            uint16_t mask = (uint16_t)(route >> 16);
            uint32_t first = (uint32_t)(route >> 32);
            if ((uint8_t)route != VM_FIRE_OUT_MULTI || !mask ||
                ((eng_bitmap_word(&e->hot.io_active_bits, first) >> (first & 63)) & mask)) return false;
        }
        eng_param_h word = {(uint32_t)(inst >> 32)};
        uint32_t delay = eng_param_load_u32_fast(e, word);
        if (delay <= 1 || delay > INT32_MAX) return false;
        ++e->vm_host->inline_calls;
        account_polls(e, graph, plan, 0);
        eng_param_store_u32_fast(e, word, delay - 1);
    } else if (ready) {
        int32_t iterations = 0;
        uint32_t delayed = 0, latch = 0;
        for (uint64_t bits = ready; bits; bits &= bits - 1) {
            const eng_vm_child_t *c = &p->children[low_bit(bits)];
            uint64_t ins = p->code[c->pc];
            if (iterations++ > e->options.max_iterations) return false;
            if ((uint8_t)ins == VM_BB_SWITCH_WORD) {
                /* Re-read the live dependency, including alias writes. A
                   one-tick self edge consumes and restores the same pulse.
                   Validate even the residual queue bytes in dispatch order
                   so a skipped round needs no allocation or world edits. */
                eng_param_h source = {(uint32_t)(ins >> 32)};
                unsigned arm = eng_param_load_u32_fast(e, source) ? 0 : 1;
                if (!((ins >> 8) & (UINT64_C(1) << arm)) || delayed >= g->delayed_capacity) return false;
                uint32_t index = c->branch[arm];
                const eng_link_t *link = &NMO_ARRAY_DATA(eng_link_t, &e->links)[index];
                if (*eng_index(e, g->first_delayed + delayed) != (int32_t)index ||
                    link->in_delayed_list || eng_link_delay(e, index) || !eng_io_active(e, link->target))
                    return false;
                uint64_t route = p->code[c->pc + 1];
                uint32_t first = (uint32_t)(route >> 32);
                if ((eng_bitmap_word(&e->hot.io_active_bits, first) >> (first & 63)) &
                    (uint16_t)(route >> 16)) return false;
                uint16_t event = (uint16_t)(ins >> 16);
                if (event) {
                    /* At most one synthetic activation. Another pulse could
                       coalesce with it or change the latch before its turn. */
                    unsigned pin = (unsigned)(ins >> (10 + 3 * arm)) & 7u;
                    if (latch || iterations++ > e->options.max_iterations ||
                        !latch_unchanged(e, &p->children[event - 1u], pin)) return false;
                    latch = event;
                }
                ++delayed;
                continue;
            }
            if (!poll_idle(e, c)) return false;
            if ((uint8_t)ins == VM_BB_SWITCH_ON_MSG) {
                if (e->messages.received.count) return false;
            } else if ((uint8_t)ins == VM_CALL_BB_HOST) {
                /* The group proof covers control and output pulses. State
                   allocation on the first call must remain observable. */
                const eng_node_t *n = node_at(e, c->node.idx);
                if (n->intrinsic != NMO_ENGINE_INTRINSIC_INLINE_LISTENER &&
                    (!n->state.value || n->state_size < sizeof(int32_t))) return false;
            } else {
                eng_param_h state = {(uint32_t)(ins >> 32)};
                bool down = e->vm_host->key_down(e, eng_param_load_u32_fast(e, eng_vm_key_slot(ins)));
                if (eng_param_load_u32_fast(e, state) != (uint32_t)down) return false;
            }
        }
        if (!delayed) {
            eng_vm_arm_sleep(e, graph, plan);
            plan->sleep.iterations = (uint32_t)iterations;
        }
        if (eng_count_executions(e)) e->profile.frame.links_delayed += (int32_t)delayed;
        e->vm_host->inline_calls += (uint32_t)iterations;
        account_polls(e, graph, plan, latch);
    } else {
        if (!(plan->waiting || plan->waiting_count)) return false;
        count_node(e, graph, false);
    }
    if (eng_count_executions(e)) e->profile.frame.links_parsed += (int32_t)plan->proto.link_count;
    g->stack_count = 0;
    mark_dispatch(e, graph, graph, NMO_ENGINE_VM_DEFER);
    if (ENG_UNLIKELY(e->trace && (e->options.exec_flags & NMO_ENGINE_EXEC_VERIFY_VM))) {
        for (uint64_t bits = ready; bits; bits &= bits - 1) {
            const eng_vm_child_t *c = &p->children[low_bit(bits)];
            if ((uint8_t)p->code[c->pc] == VM_BB_KEY_EVENT)
                mark_dispatch(e, graph, c->node.idx, cached ? NMO_ENGINE_VM_KEY_SLEEP : NMO_ENGINE_VM_KEY_POLL);
        }
    }
    return true;
}

/* Fuse graph entry, a single host invocation and a quiet return. The
   caller owns the register frame exactly as for run(). Publish the empty
   stack before calling out, then reacquire world state. Any emitted edge
   or invalidation resumes after the call, never re-executing the block. */
static int run_host_leaf(nmo_engine_t *e, uint32_t graph, const eng_vm_plan_t *plan)
{
    eng_vm_host_t *h = e->vm_host;
    const nmo_vm_proto_t *p = &plan->proto;
    uint32_t child = p->children[0].node.idx;
    mark_dispatch(e, graph, child, NMO_ENGINE_VM_MASK_POP);
    nmo_object_id_t parent = node_at(e, graph)->id;
    uint64_t reset = node_at(e, graph)->reset_generation, reentries = h->reentries;
    if (eng_count_executions(e)) e->profile.frame.links_parsed += (int32_t)p->link_count;
    node_at(e, graph)->stack_count = 0;
    eng_set_node_in_stack(e, child, false);
    if (e->failed) return NMO_ENGINE_BR_BEHAVIORERROR;
    count_node(e, child, true);
    nmo_engine_block_t b = {.engine = e, .node = (int32_t)child};
    int rc = node_at(e, child)->fn(&b);
    if (!(rc & NMO_ENGINE_BR_ACTIVATENEXTFRAME)) eng_set_node_active(e, child, false);
    if (ENG_UNLIKELY(e->trace || e->options.fail_on)) eng_emit(e, NMO_ENGINE_EVENT_EXECUTE, child, 0, rc);
    if (ENG_UNLIKELY(e->failed || e->shutdown_requested)) return NMO_ENGINE_BR_BEHAVIORERROR;
    if (ENG_UNLIKELY(!eng_vm_valid(e, p) || h->reentries != reentries ||
                     node_at(e, graph)->reset_generation != reset || needs_interpreter(e))) {
        ++h->osr_exits;
        if (eng_destroyed(e, parent)) return NMO_ENGINE_BR_GENERICERROR;
    } else {
        uint64_t route = p->code[p->children[0].pc + 1];
        uint32_t first = (uint32_t)(route >> 32);
        uint16_t mask = (uint16_t)(route >> 16);
        if (plan->active && !node_at(e, graph)->delayed_count &&
            (!node_at(e, child)->output_count || ((uint8_t)route == VM_FIRE_OUT_MULTI && mask &&
             !((eng_bitmap_word(&e->hot.io_active_bits, first) >> (first & 63)) & mask)))) {
            eng_set_node_active(e, graph, true);
            node_at(e, graph)->stack_count = 0;
            return NMO_ENGINE_BR_OK;
        }
    }
    mark_dispatch(e, graph, child, NMO_ENGINE_VM_RESUME);
    eng_find_next(e, graph, child);
    return eng_execute_graph_resume(e, graph, 1, true);
}

bool eng_vm_execute(nmo_engine_t *e, int32_t index, int *result)
{
    if (!e->vm_host || needs_interpreter(e)) return false;
    eng_vm_host_t *h = e->vm_host;
#ifdef NMO_HAS_CHECKPOINTS
    /* Direct region users do not pass through nmo_engine_checkpoint_restore. */
    if (!h->vm_regs.sp && e->runtime_region) {
        uint64_t generation = nmo_memory_region_restore_generation(e->runtime_region);
        if (h->region_generation != generation) {
            h->region_generation = generation;
            eng_bump_vm_epoch(e);
        }
    }
#endif
    eng_vm_plan_t *plan = (size_t)index < h->slot_count ? h->vm_cache[index].plan : NULL;
    if (ENG_UNLIKELY(!plan || plan->running || !eng_vm_valid(e, &plan->proto)))
        plan = eng_vm_compile(e, (uint32_t)index);
    if (!plan) return false;
    if (!(plan->active & ~plan->sleepers) && defer_graph(e, (uint32_t)index, plan)) {
        ++h->graphs;
        *result = e->failed ? NMO_ENGINE_BR_BEHAVIORERROR : NMO_ENGINE_BR_OK;
        return true;
    }
    if (!reserve_regs(e, &h->vm_regs, plan->proto.reg_count)) return false;
    count_node(e, (uint32_t)index, false);
    eng_vm_frame_t frame = {.e = e, .graph = (uint32_t)index, .plan = plan};
    uint32_t base = h->vm_regs.sp;
    h->vm_regs.sp += plan->proto.reg_count;
    plan->running = true;
    ++h->graphs;
    mark_dispatch(e, index, index, NMO_ENGINE_VM_ENTER);
    if (plan->proto.host_leaf && plan->active == 1 && !plan->pulses && !plan->pulse_count &&
        !plan->scan_links && !e->failed && !e->shutdown_requested && !e->options.fail_on &&
        e->options.max_iterations >= 0)
        *result = run_host_leaf(e, (uint32_t)index, plan);
    else
        *result = run(&frame, base);
    plan->running = false;
    h->vm_regs.sp = base;
    return true;
}
