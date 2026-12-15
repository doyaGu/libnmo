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
