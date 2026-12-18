#ifndef ENG_KERNEL_GRAPH_VM_H
#define ENG_KERNEL_GRAPH_VM_H

#include "graph.h"
#include "engine/sdk/nmo_engine_sound.h"

#define ENG_VM_OPS(X) \
    X(ENTER_GRAPH) X(DISPATCH_NEXT) X(TAIL_JMP_CHILD) X(FIRE_OUT_ONE) X(FIRE_OUT_MULTI) \
    X(DELAY_LINK) X(JMP) X(BR_Z) X(EXIT_GRAPH) X(LD_U32) \
    X(LD_F32) X(LD_BOOL_BYTE) X(LD_V3) X(LD_V4) X(LD_IMM32) \
    X(ST_U32) X(ST_F32) X(ST_V3) X(ST_V4) X(ST_PARAM_SLOW) \
    X(LD_PARAM_HOST) X(ALU_I32) X(ALU_F32) X(ALU_V3) X(CVT_I32_F32) \
    X(CVT_F32_I32) X(CMP_I32) X(CMP_F32) X(CMP_BOOL_BYTE) X(SWITCH_I32_DENSE) \
    X(BR_NZ) X(OP_EVAL_HOST) X(COPY_SCALAR) X(BB_NOP) X(BB_BINARY_SWITCH) \
    X(BB_IDENTITY_SCALAR) X(BB_GET_DELTA_TIME) X(BB_DELAYER_STEP) X(BB_TIMER_STEP) X(BB_COUNTER_STEP) \
    X(BB_SWITCH_ON_MSG) X(CALL_SUBGRAPH) X(CALL_BB_HOST) X(BB_TEST) X(BB_KEY_EVENT) X(BB_COUNTDOWN) X(BB_SWITCH_WORD) X(BB_TEST_WORDS) X(BB_GET_CELL) \
    X(BB_CALCULATOR) X(BB_SOUND_CONTROL) X(BB_GROUP_NEXT) X(BB_GROUP_NEAREST) X(BB_PER_SECOND)
#define VM_ENUM(name) VM_##name,
typedef enum eng_vm_opcode { ENG_VM_OPS(VM_ENUM) VM_OPCODE_COUNT } eng_vm_opcode_t;
#undef VM_ENUM
_Static_assert(VM_CALL_BB_HOST + 1 == 43, "v1 core instruction set");

/* KEY_EVENT packs the key slot into D:A:B and the private state in IMM. */
static inline eng_param_h eng_vm_key_slot(uint64_t ins)
{
    return (eng_param_h){(uint32_t)(ins >> 8) & 0xffffffu};
}

#ifdef _MSC_VER
/* The scalar views intentionally share a 16-byte vector register. */
#pragma warning(push)
#pragma warning(disable: 4324)
#endif
typedef union eng_vm_reg {
    uint32_t u32;
    int32_t i32;
    float f32;
    uint64_t u64;
    _Alignas(16) float v4[4];
} eng_vm_reg_t;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
_Static_assert(sizeof(eng_vm_reg_t) == 16 && _Alignof(eng_vm_reg_t) == 16, "VM register layout");

typedef struct eng_vm_reg_stack {
    eng_vm_reg_t *data;
    uint32_t sp, capacity;
} eng_vm_reg_stack_t;

typedef struct eng_vm_proto_key {
    uint64_t vm_epoch, visibility_version;
    uint32_t type_registry_version, op_registry_version;
} eng_vm_proto_key_t;

enum { VM_MOD = ENG_SC_XOR + 1, VM_NEG, VM_ABS, VM_SQRT, VM_SCALE, VM_DOT, VM_CROSS, VM_LEN };
typedef struct eng_vm_child {
    eng_node_h node;
    uint32_t pc;
    union {
        nmo_class_id_t cell_class;
        struct {
            uint16_t first, mask; /* control inputs and all observable outputs */
        } poll;
        uint16_t branch[2]; /* selected links, UINT16_MAX for an open output */
    };
    eng_io_h output;
    int32_t priority;
    bool inlined, tail_target;
    uint16_t consumer; /* direct Test on output zero, or UINT16_MAX */
} eng_vm_child_t;

typedef struct eng_vm_edge {
    eng_io_h source, target;
    eng_link_h link;
    uint32_t next_source; /* one-based, links with the same source in wide graphs */
    bool delayed;
} eng_vm_edge_t;

/* The bytecode only owns a copy of the guarded text. Input values stay live. */
typedef struct eng_vm_formula {
    char text[16];
    uint8_t size;
} eng_vm_formula_t;

/* A positive pin loads an operand, zero loads a constant, -1 combines
   registers reg+1 (left) and reg (right) into reg. */
typedef bool (*eng_calc_emit_fn)(void *ctx, uint8_t reg, int pin, float constant, unsigned op);
bool eng_calc_lower(nmo_engine_block_t *b, const eng_vm_formula_t *formula,
                    eng_calc_emit_fn visit, void *ctx);
bool eng_calc_environment(void);

typedef struct nmo_vm_proto {
    eng_vm_formula_t *formulas;
    eng_vm_proto_key_t key;
    uint64_t *code;
    eng_vm_child_t *children;
    eng_vm_edge_t *edges;
    uint32_t child_count, link_count, reg_count, exit_pc;
    uint64_t polls; /* one-word activation sets eligible for joint validation */
    bool distinct, host_leaf;
    uint8_t effects;
    uint32_t exit_word; /* all normal nonempty exits define this word in R0 */
} nmo_vm_proto_t;

enum { VM_READ = 1, VM_WRITE = 2, VM_OBSERVE = 4, VM_NESTED = 8, VM_JOIN = 16 };
void eng_vm_analyze(nmo_vm_proto_t *p);
void eng_vm_bind_values(nmo_engine_t *e, nmo_vm_proto_t *p);
void eng_vm_bind_feedback(nmo_engine_t *e, nmo_vm_proto_t *p);

typedef struct eng_vm_frame {
    nmo_engine_t *e;
    struct eng_vm_plan *plan;
    uint32_t graph, count;
    uint64_t mask;
    bool published, deferred;
    /* Continuation at a CALL_SUBGRAPH boundary. */
    struct eng_vm_frame *caller;
    nmo_object_id_t id;
    uint64_t reset;
    uint32_t slot;
    int32_t iterations;
} eng_vm_frame_t;

/* The mutable dispatch indexes live beside the immutable program. */
typedef struct eng_vm_plan {
    nmo_vm_proto_t proto;
    uint64_t active, waiting, pulses;
    uint64_t sleepers; /* guarded polls or a single integer countdown */
    /* Wide graphs keep the common first 64 bits inline. Counts include only
       the overflow words, so testing an idle graph remains constant-time. */
    uint64_t *extra_active, *extra_pulses;
    uint32_t active_count, waiting_count, pulse_count;
    uint16_t *stack;
    uint32_t *fired;
    bool running, scan_links;
    eng_vm_frame_t frame; /* private while running, never shared with reentry */
    /* Cached ordinal-to-bitmap projection only. No world values. */
    struct {
        uint64_t ready, nodes;
        uint32_t latch, blocks;
    } accounting;
    /* Fused caller-to-countdown edge. No value or borrowed address. */
    struct {
        uint64_t ready, controls;
        uint32_t first;
        eng_param_h slot;
    } tick;
    /* Host-only subscriptions. A successful full poll arms the exact
       ready set until an input, parameter, or control write wakes it. */
    struct {
        uint64_t ready, keyboard;
        struct eng_vm_reader *readers;
        uint32_t count, iterations;
        bool dirty, keys, messages;
    } sleep;
} eng_vm_plan_t;

enum { ENG_VM_MIN_BOUND_INPUTS = 2, ENG_VM_MAX_BOUND_INPUTS = 64 };
typedef struct eng_vm_inputs {
    struct eng_vm_decoded *decoded;
    uint64_t topology, widths_epoch;
    uint64_t words, vectors, contiguous;
    uint32_t count;
    eng_param_h target;
    uint32_t registry_version;
    nmo_class_id_t accepted, required;
    eng_param_h source[];
} eng_vm_inputs_t;

typedef struct eng_vm_slot {
    eng_vm_plan_t *plan;
    eng_vm_inputs_t *inputs;
    uint32_t parent;
    uint16_t ordinal;
    bool bound;
} eng_vm_slot_t;

typedef struct eng_vm_watch {
    uint64_t links; /* bit mask, or one-based head of a wide graph's edge chain */
    uint32_t graph;
    unsigned bound : 1;
    unsigned wake : 31; /* one-based graph, independent of the link source */
} eng_vm_watch_t;

/* Host-owned links refer only to decoder storage, never to world pages. */
typedef struct eng_vm_reader {
    struct eng_vm_reader *next;
    bool *dirty;
    uint32_t slot;
} eng_vm_reader_t;

typedef struct eng_vm_host {
#ifdef NMO_COW_ENABLED
    struct eng_page_view *page_view;
    uint64_t page_materializations; /* host-only validity of source directories */
#endif
    uint64_t vm_epoch, reentries, region_generation;
    /* Epoch of the last change that invalidated graph bindings, including restore. */
    uint64_t binding_epoch, topology_epoch, keyboard_epoch;
    uint64_t restored_topology; /* checked checkpoint identity, never a VM cache key */
    size_t watched_count;
    eng_vm_reader_t **watched;
    eng_vm_slot_t *vm_cache;
    eng_vm_watch_t *io_watch;
    size_t slot_count, io_count;
    eng_vm_reg_stack_t vm_regs;
    uint64_t graphs, compiled, osr_exits, inline_calls, tails;
    uint64_t forwarded; /* scalar loads eliminated across graph exits */
    uint64_t rebound; /* Dispatch indexes rebuilt without compiling bytecode. */
    bool (*set_sound_control)(nmo_engine_t *, nmo_object_id_t, nmo_engine_sound_control_t, float);
    bool (*key_down)(const nmo_engine_t *engine, uint32_t key);
    /* Derived, versioned registry lookups contain local function and type pointers. */
    nmo_array_t /* eng_op_lookup_t */ op_lookups;
    uint32_t lookup_type_version, lookup_op_version;
    void *verification;
    size_t verification_size, verification_capacity;
} eng_vm_host_t;

#define ENG_VM_CAPS (NMO_ENGINE_BLOCK_NO_TOPOLOGY_MUTATION | NMO_ENGINE_BLOCK_NO_GRAPH_STATE_READ | NMO_ENGINE_BLOCK_NO_REENTRY)

eng_vm_plan_t *eng_vm_compile(nmo_engine_t *engine, uint32_t graph);
void eng_vm_prepare_scripts(nmo_engine_t *engine);
nmo_status_t eng_vm_capture(nmo_engine_t *engine);
void eng_vm_arm_sleep(nmo_engine_t *e, uint32_t graph, eng_vm_plan_t *plan);
bool eng_vm_reserve_readers(nmo_engine_t *engine);
void eng_vm_unwatch(nmo_engine_t *engine, eng_vm_reader_t *readers, uint32_t count);
void eng_vm_release_decoder(nmo_engine_t *engine, eng_vm_inputs_t *map);
void eng_vm_destroy(nmo_engine_t *engine);
bool eng_vm_execute(nmo_engine_t *engine, int32_t index, int *result);
int eng_execute(nmo_engine_t *engine, int32_t index);
int eng_execute_graph_resume(nmo_engine_t *engine, int32_t index, int32_t iterations, bool io_checked);
void eng_vm_note_links(eng_vm_plan_t *plan, uint32_t head, bool on);
void eng_vm_note_extra(eng_vm_plan_t *plan, uint32_t ordinal, bool on, bool waiting);
void eng_tick_links(nmo_engine_t *engine, int32_t index);
void eng_check_activity(nmo_engine_t *engine, int32_t index);
void eng_find_next(nmo_engine_t *engine, int32_t index, int32_t sub_index);
void eng_delay_link(nmo_engine_t *engine, int32_t graph_index, int32_t link_index);

#endif
