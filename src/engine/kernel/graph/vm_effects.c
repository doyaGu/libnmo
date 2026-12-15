/* Scalar value numbering and graph exit effects for a packed VM program. */
#include "../../engine_internal.h"

/* Every direct slot is canonical after source resolution. A store defines
   a new memory version named by its PC, even when two pins share a slot.
   A dynamic branch, operation, or opaque instruction ends the proof. */
static unsigned effect(uint8_t op)
{
    switch (op) {
    case VM_LD_F32: case VM_LD_U32: case VM_LD_BOOL_BYTE: case VM_LD_V3: case VM_LD_V4:
    case VM_BB_SWITCH_WORD: case VM_BB_TEST_WORDS:
        return VM_READ;
    case VM_ST_U32: case VM_ST_F32: case VM_ST_V3: case VM_ST_V4:
        return VM_WRITE;
    case VM_LD_IMM32: case VM_COPY_SCALAR: case VM_ALU_I32: case VM_ALU_F32: case VM_ALU_V3:
    case VM_CVT_I32_F32: case VM_CVT_F32_I32: case VM_CMP_I32: case VM_CMP_F32: case VM_CMP_BOOL_BYTE:
    case VM_BB_IDENTITY_SCALAR: case VM_BB_GET_DELTA_TIME: case VM_BB_NOP:
    case VM_BB_BINARY_SWITCH: case VM_BB_TEST:
        return 0;
    case VM_JMP: case VM_BR_NZ: case VM_BR_Z: case VM_SWITCH_I32_DENSE:
        return VM_JOIN;
    case VM_CALL_SUBGRAPH:
        return VM_NESTED;
    default:
        return VM_OBSERVE | VM_READ | VM_WRITE;
    }
}

/* The value of a register is the PC that last defined it, or the version
   of a direct slot it loaded. Only scalar words participate. Preserve the
   defining load/store so refresh_sizes can revalidate every folded slot. */
static unsigned analyze_child(nmo_vm_proto_t *p, uint32_t begin, uint32_t end, uint32_t *out)
{
    struct { uint32_t version; uint8_t reg; } live[8];
    unsigned count = 0, effects = 0;
    *out = 0;
    for (uint32_t pc = begin; pc < end; ++pc) {
        uint64_t ins = p->code[pc];
        uint8_t op = (uint8_t)ins, d = (uint8_t)(ins >> 8);
        uint32_t slot = (uint32_t)(ins >> 32);
        effects |= effect(op);
        if (effects & (VM_JOIN | VM_OBSERVE | VM_NESTED)) {
            *out = 0;
            continue;
        }
        if (op == VM_BB_IDENTITY_SCALAR || op == VM_BB_NOP || op == VM_BB_BINARY_SWITCH ||
            op == VM_BB_TEST || op == VM_BB_SWITCH_WORD || op == VM_BB_TEST_WORDS) continue;
        bool store = op == VM_ST_U32 || op == VM_ST_F32;
        bool load = op == VM_LD_U32 || op == VM_LD_F32;
        if (op == VM_ST_V3 || op == VM_ST_V4) {
            count = 0;
            *out = 0;
            continue;
        }
        if (op == VM_BB_GET_DELTA_TIME) d = 0;
        uint32_t version = pc;
        for (unsigned j = 0; j < count;) {
            uint32_t reaching = (uint32_t)(p->code[live[j].version] >> 32);
            if (load && reaching == slot) {
                version = live[j].version;
                p->code[pc] = VM_COPY_SCALAR | ((uint64_t)d << 8) | ((uint64_t)live[j].reg << 16);
            }
            if ((store && reaching == slot) || (!store && live[j].reg == d))
                live[j] = live[--count];
            else ++j;
        }
        if (!store && !d) *out = 0;
        if (store && *out && (uint32_t)(p->code[*out] >> 32) == slot) *out = 0;
        if (store && !d) *out = pc;
        if ((store || load) && count < 8) {
            live[count].version = version;
            live[count++].reg = d;
        }
    }
    return effects;
}

void eng_vm_analyze(nmo_vm_proto_t *p)
{
    /* Every child can be the last ready child. Merge only identical
       slot identities at this join. R0 supplies the version selected by
       actual dispatch. A pending or opaque callee kills the exit value. */
    uint32_t merged = ENG_HANDLE_NULL;
    for (uint32_t i = 0; i < p->child_count; ++i) {
        uint32_t end = i + 1 < p->child_count ? p->children[i + 1].pc : p->exit_pc;
        uint32_t def;
        p->effects |= analyze_child(p, p->children[i].pc, end - 1, &def);
        uint32_t slot = def ? (uint32_t)(p->code[def] >> 32) : ENG_HANDLE_NULL;
        if (!i) merged = slot;
        else if (merged != slot) merged = ENG_HANDLE_NULL;
    }
    p->exit_word = merged;
}

/* A switch arm may have exactly two effects: re-arm its own input next
   frame and pulse one input of a streaming latch. No other consumer,
   including another graph, can be elided. The ordinary branch route stays
   intact for a changed latch or any other observable work in the graph. */
void eng_vm_bind_feedback(nmo_engine_t *e, nmo_vm_proto_t *p)
{
    const eng_node_t *nodes = e->nodes.data;
    const eng_io_t *ios = e->ios.data;
    const eng_link_t *links = e->links.data;
    for (uint32_t i = 0; i < p->child_count && i < 64; ++i) {
        eng_vm_child_t *c = &p->children[i];
        uint64_t *body = p->code + c->pc;
        if ((uint8_t)*body != VM_BB_SWITCH_WORD || (uint8_t)body[1] != VM_FIRE_OUT_MULTI ||
            (uint8_t)(body[1] >> 8) || !((body[1] >> 16) & 1u)) continue;
        const eng_node_t *n = &nodes[c->node.idx];
        if (n->input_count != 1 || n->output_count != 2) continue;
        int32_t self = *eng_index(e, n->first_input);
        if ((size_t)self >= e->ios.count || ios[self].is_output || (uint32_t)ios[self].node != c->node.idx)
            continue;
        for (unsigned arm = 0; arm < 2; ++arm) {
            int32_t src = *eng_index(e, n->first_output + arm);
            const eng_io_t *out = &ios[src];
            if (out->link_count != 2) continue;
            int32_t delay = -1, target = -1;
            for (unsigned j = 0; j < 2; ++j) {
                uint32_t k = (uint32_t)*eng_index(e, out->first_link + j);
                if (k >= e->links.count || links[k].source != src) break;
                if (!links[k].initial_delay) target = links[k].target;
                else if (links[k].initial_delay == 1 && links[k].target == self && k < UINT16_MAX)
                    delay = (int32_t)k;
            }
            if (delay < 0 || (size_t)target >= e->ios.count || ios[target].is_output) continue;
            uint32_t j = 0;
            while (j < p->child_count && p->children[j].node.idx != (uint32_t)ios[target].node) ++j;
            if (j == p->child_count) continue;
            const eng_vm_child_t *dst = &p->children[j];
            const eng_node_t *latch = &nodes[dst->node.idx];
            if ((uint8_t)p->code[dst->pc] != VM_CALL_BB_HOST || !dst->poll.mask ||
                (latch->intrinsic != NMO_ENGINE_INTRINSIC_STREAM_V1 &&
                 latch->intrinsic != NMO_ENGINE_INTRINSIC_STREAM_V2)) continue;
            uint32_t pin = 0;
            while (pin < latch->input_count && *eng_index(e, latch->first_input + pin) != target) ++pin;
            if (pin == latch->input_count) continue;
            /* A:B names one latch per switch. D holds eligible arms in
               bits 0..1 and the corresponding input ordinals in 2..4 and 5..7. */
            uint16_t bound = (uint16_t)(*body >> 16);
            if (bound && bound != j + 1u) continue;
            *body |= ((uint64_t)(j + 1u) << 16) | (UINT64_C(1) << (8 + arm));
            *body |= (uint64_t)pin << (10 + 3 * arm);
            c->branch[arm] = (uint16_t)delay;
            p->polls |= UINT64_C(1) << i;
        }
    }
}

/* Walk backwards from a demand to its reaching scalar version. Only an
   unconditional suffix of direct stores can define the value. Keep each
   publication: it is observable at frame exit even if this use is folded.
   A:B on the identity terminator is the one-based successor. IMM encodes
   the forwarded register and which operands see it. The original route
   is still needed at priority, observer and iteration-limit boundaries. */
void eng_vm_bind_values(nmo_engine_t *e, nmo_vm_proto_t *p)
{
    const eng_node_t *nodes = e->nodes.data;
    for (uint32_t i = 0; i < p->child_count; ++i) {
        const eng_vm_child_t *c = &p->children[i];
        uint32_t end = i + 1 < p->child_count ? p->children[i + 1].pc : p->exit_pc;
        if (end < c->pc + 3 || (uint8_t)p->code[end - 2] != VM_BB_IDENTITY_SCALAR) continue;
        uint64_t route = p->code[end - 1];
        if ((uint8_t)route != VM_TAIL_JMP_CHILD && (uint8_t)route != VM_FIRE_OUT_ONE) continue;
        uint16_t next = (uint16_t)(route >> 16);
        if (next >= p->child_count) continue;
        const eng_vm_child_t *dst = &p->children[next];
        uint64_t use = p->code[dst->pc];
        bool sound = (uint8_t)use == VM_BB_SOUND_CONTROL;
        if (!sound && (uint8_t)use != VM_BB_TEST_WORDS) continue;
        const eng_node_t *n = &nodes[dst->node.idx];
        const eng_link_t *edge = &NMO_ARRAY_DATA(eng_link_t, &e->links)[route >> 32];
        if (n->input_count != 1 || *eng_index(e, n->first_input) != edge->target) continue;
        for (uint32_t pc = end - 2; pc > c->pc;) {
            uint64_t def = p->code[--pc];
            if ((uint8_t)def != VM_ST_U32 && (uint8_t)def != VM_ST_F32) break;
            uint32_t slot = (uint32_t)(def >> 32);
            unsigned mask = 0;
            if (sound) {
                if (slot == (uint32_t)(use >> 32)) mask = 4;
            } else if (slot < UINT16_MAX) {
                if (slot == (uint16_t)(use >> 32)) mask |= 1;
                if (slot == (uint16_t)(use >> 48)) mask |= 2;
            }
            if (!mask) continue;
            uint32_t value = ((uint32_t)(uint8_t)(def >> 8) << 8) | mask;
            p->code[end - 2] = (p->code[end - 2] & UINT16_MAX) |
                ((uint64_t)(next + 1u) << 16) | ((uint64_t)value << 32);
            break;
        }
    }
}
