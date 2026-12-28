/**
 * @file kernel/graph/graph.h
 * @brief The behavior graphs as the engine runs them: parameters, IOs,
 *        links, operations, behaviors and their owners, and the functions
 *        that execute them.
 */

#ifndef ENG_KERNEL_GRAPH_GRAPH_H
#define ENG_KERNEL_GRAPH_GRAPH_H

#include "../base/base.h"
#include "../world/store_abi.h"

#include "type/nmo_operation_system.h"
#include "type/nmo_type_system.h"

/* The script flags asking for a change at the next frame (CKScene::ActivateScript) */
#define ENG_NEXT_FRAME_FLAGS                                                                \
    (CKBEHAVIOR_ACTIVATENEXTFRAME | CKBEHAVIOR_DEACTIVATENEXTFRAME | CKBEHAVIOR_RESETNEXTFRAME)

typedef enum eng_param_kind {
    ENG_PARAM_INPUT = 0, /* CKParameterIn: reads its source */
    ENG_PARAM_OUTPUT,    /* CKParameterOut */
    ENG_PARAM_LOCAL,     /* CKParameterLocal */
    ENG_PARAM_PLAIN,     /* CKParameter */
} eng_param_kind_t;

/* A parameter's value as CK keeps it in memory (CKParameter's m_Buffer), owned
   by engine->world_allocator */
typedef struct eng_owned_value {
    union {
        uint8_t *data;     /* standalone values only, including borrowed operands */
        size_t payload;    /* bound: region offset or one-based heap slot, zero if inline */
    };
    uint32_t size;
#ifdef NMO_COW_ENABLED
    uint32_t reserved_bytes; /* fixed local allocation, zero for ordinary values */
#endif
} eng_owned_value_t;

typedef struct eng_value {
    const uint8_t *data;
    uint32_t size;
} eng_value_t;

typedef struct eng_param {
    nmo_object_id_t id;
    eng_param_kind_t kind;
    nmo_guid_t type;
    const nmo_type_descriptor_t *type_desc;
    eng_owned_value_t value;    /* overflow storage and size, also used by standalone values */
    uint32_t slot_plus_one;      /* zero for standalone values */
    eng_blob_h deletion_shortcuts;
    int32_t source;             /* input: the parameter it reads, an input when shared */
    int32_t owner_node;         /* behavior that owns this input or local */
    bool shared;
    bool disabled;              /* CKParameterIn/CKParameter editor enable flag */
    int32_t operation;          /* the operation whose output this is */
    nmo_object_id_t myself_of;  /* a "myself" local: the behavior whose owner it holds */
    bool myself;
    bool setting;              /* CK_PARAMETEROUT_SETTINGS on a local */
    bool array_value;          /* owned by a DataArray cell */
    bool delete_notified;
    bool message_delete_after_use;
    uint32_t first_destination; /* output: the parameters it writes, in engine->indexes */
    uint32_t destination_count;
} eng_param_t;

typedef struct eng_io {
    nmo_object_id_t id;
    int32_t node;
    bool is_output;
    uint32_t first_link; /* the links leaving it, in engine->indexes */
    uint32_t link_count;
    int32_t first_out_link; /* intrusive list head in engine->links (-1 = none) */
    int32_t first_in_link;  /* intrusive list head in engine->links (-1 = none) */
    int32_t next_owned_io;  /* intrusive list in node->first_owned_io (-1 = none) */
} eng_io_t;

typedef struct eng_link {
    nmo_object_id_t id;
    int32_t graph;
    int32_t source; /* io */
    int32_t target; /* io */
    int32_t initial_delay;
    bool in_delayed_list;
    int32_t delayed_graph; /* graph whose delayed list holds this link (-1 = none) */
    int32_t next_out_link; /* intrusive list in source IO's first_out_link (-1 = none) */
    int32_t next_in_link;  /* intrusive list in target IO's first_in_link (-1 = none) */
} eng_link_t;

typedef struct eng_operation {
    nmo_object_id_t id;
    nmo_guid_t guid;
    int32_t in1, in2, out; /* params */
    bool running;          /* guards an operation that reads its own output */
} eng_operation_t;

typedef struct eng_block_entry {
    nmo_engine_block_desc_t desc;
    char *name;
    nmo_engine_block_fn search_flow; /* registered only by opted-in presentation packs */
    uint32_t registration_flags;
    nmo_engine_block_intrinsic_t intrinsic;
    uint32_t callback_mask;
    void *callback_arg;
} eng_block_entry_t;

void eng_lifecycle_notify(nmo_engine_t *engine, uint32_t message);
nmo_status_t eng_register_builtin_block(nmo_engine_t *engine,
                                        const nmo_engine_block_desc_t *desc);
uint32_t eng_alloc_indexes(nmo_engine_t *engine, size_t count);
void eng_free_indexes(nmo_engine_t *engine, uint32_t first);
bool eng_block_append_io(nmo_engine_block_t *block, bool output, const char *name);
void eng_block_remove_io(nmo_engine_block_t *block, bool output, uint32_t pos, bool destroy);
void eng_retire_graph_object(nmo_engine_t *engine, nmo_object_id_t id, uint32_t class_id);
void eng_retire_io_links(nmo_engine_t *engine, int32_t io_index);
bool eng_block_append_parameter(nmo_engine_block_t *block, eng_param_kind_t kind,
                                nmo_guid_t type, const char *name);
bool eng_block_insert_parameter(nmo_engine_block_t *block, eng_param_kind_t kind, uint32_t pos,
                                nmo_guid_t type, const char *name);
void eng_block_remove_parameter(nmo_engine_block_t *block, eng_param_kind_t kind, uint32_t pos);
bool eng_block_retype_parameter(nmo_engine_block_t *block, eng_param_kind_t kind, uint32_t pos,
                                nmo_guid_t type, const char *name);
bool eng_block_retype_input_chain(nmo_engine_block_t *block, uint32_t pos,
                                 nmo_guid_t type, const char *name);

typedef struct eng_node {
    nmo_object_id_t id;
    int32_t parent;
    uint32_t depth;
    uint32_t flags;         /* CKBEHAVIOR_* */
    int32_t priority;
    uint32_t compatible_class_id;
    uint32_t version;
    nmo_guid_t prototype;
    nmo_object_id_t owner;  /* the object whose script holds it */
    bool uses_function;
    bool unknown_reported;
    bool scene_active;      /* a script: CK_SCENEOBJECT_ACTIVE in the level scene */
    bool changing_owner;    /* the root of a tree receiving ownership callbacks */
    const eng_block_entry_t *block;
    nmo_engine_block_fn fn;
    nmo_engine_block_intrinsic_t intrinsic;
    uint32_t caps;
    nmo_guid_t op_guid;     /* an Op building block's operation */

    /* Ranges of engine->indexes, by position; a missing item is -1. */
    uint32_t first_input, input_count;     /* ios */
    uint32_t first_output, output_count;   /* ios */
    int32_t first_owned_io;                /* intrusive list head in engine->ios (-1 = none) */
    nmo_object_id_t script_host;           /* BEObject holding this script (0 = none, UINT32_MAX = multi) */
    uint32_t model_module;                 /* index in engine->modules (UINT32_MAX = unset) */
    uint32_t model_node_index;             /* index in module->model nodes array */
    uint32_t first_pin, pin_count;         /* params */
    uint32_t first_pout, pout_count;       /* params */
    uint32_t first_local, local_count;     /* params */
    int32_t target;                        /* the target parameter; -1 when none */
    uint32_t first_child, child_count;     /* nodes, by priority */
    uint32_t first_link, link_count;       /* links of the graph */

    /* Graph run state; the storage is in engine->indexes. */
    uint32_t first_delayed, delayed_count, delayed_capacity; /* BehaviorGraphData::m_Links */
    uint32_t first_stack, stack_count;     /* sub-behaviors to execute this frame */

#ifdef NMO_COW_ENABLED
    bool state_portable;
#endif
    uint64_t reset_generation;
    eng_blob_h state;       /* nmo_engine_block_state() */
    int32_t physics_binding; /* one-based index, independent of opaque block storage */
    size_t state_size;
} eng_node_t;

typedef struct eng_listed {
    nmo_object_id_t id;
    uint32_t row, generation;
} eng_listed_t;

typedef struct eng_object {
    nmo_object_id_t id;
    int32_t priority;
    uint32_t order;                    /* creation order among behavior owners */
    uint32_t first_script, script_count; /* nodes, in engine->indexes */
    bool listed;                       /* in the behavior manager's list */
    bool active;                       /* active in the scene (CK_SCENEOBJECT_ACTIVE) */
    bool destroyed;                    /* nmo_engine_destroy_object() */
    int32_t next_frame;                /* adds less removes asked for the next frame */
    bool next_frame_asked;             /* asked at all: added unless next_frame < 0 */
} eng_object_t;

struct nmo_engine_block {
    nmo_engine_t *engine;
    int32_t node;
};

/* An operation function the engine runs itself (src/engine/operations/). */
typedef nmo_status_t (*eng_builtin_op_fn)(nmo_engine_t *engine, eng_param_t *src1,
                                          eng_param_t *src2, eng_param_t *out);

/* The function an operation found for these types, kept (neither for none). */
typedef struct eng_op_lookup {
    nmo_guid_t guid;
    const nmo_type_descriptor_t *t1, *t2, *tr;
    const nmo_operation_tree_cell_t *cell;
    eng_builtin_op_fn builtin;
    bool swap;
} eng_op_lookup_t;

typedef enum eng_op_eval_order {
    ENG_OP_ORDER_SLOW, ENG_OP_ORDER_LR, ENG_OP_ORDER_RL_SNAP_R, ENG_OP_ORDER_RL_RELOAD_R,
    ENG_OP_ORDER_BOOL_AND_SC, ENG_OP_ORDER_BOOL_OR_SC
} eng_op_eval_order_t;

typedef enum eng_scalar_op {
    ENG_SC_ADD, ENG_SC_SUB, ENG_SC_MUL, ENG_SC_MIN, ENG_SC_MAX,
    ENG_SC_EQ_BITS, ENG_SC_NE_BITS, ENG_SC_LT, ENG_SC_LE, ENG_SC_GT, ENG_SC_GE,
    ENG_SC_AND, ENG_SC_OR, ENG_SC_XOR
} eng_scalar_op_t;

typedef struct eng_op_fast_desc {
    eng_op_eval_order_t order;
    eng_scalar_op_t op;
    bool floating, boolean;
} eng_op_fast_desc_t;

typedef struct eng_publish_plan {
    eng_param_h dest[4];
    uint32_t count;
} eng_publish_plan_t;
bool eng_param_publish_plan(nmo_engine_t *engine, eng_param_h src, eng_publish_plan_t *plan);

bool eng_op_classify(nmo_engine_t *engine, nmo_guid_t guid, const eng_param_t *a,
                     const eng_param_t *b, const eng_param_t *out, eng_op_fast_desc_t *desc);

/* CKStats: what a frame executed (counted as CK2 counts it), and its length */
typedef struct eng_stats {
    float frame_time; /* ms */
    int32_t active_objects_executed; /* only while profiling, as CKBeObject counts them */
    int32_t behaviors_executed;
    int32_t building_blocks_executed;
    int32_t links_parsed;
    int32_t links_delayed;
} eng_stats_t;

/* The context's profiling */
typedef struct eng_profile {
    eng_stats_t frame; /* the frame running */
    eng_stats_t last;  /* the last frame's (CKContext::GetProfileStats) */
    bool enabled;      /* CKContext::EnableProfiling */
} eng_profile_t;

void eng_emit(nmo_engine_t *engine, nmo_engine_event_kind_t kind, int32_t node,
              nmo_object_id_t object_id, int32_t result);

/* kernel/object/param.c */
/* A read view is a block-scoped value. It never lends a writable pointer. */
const void *eng_param_value_ro(const nmo_engine_t *engine, eng_param_h h, uint32_t *out_size);
void *eng_param_value_mut(nmo_engine_t *engine, eng_param_h h, uint32_t *out_size);
/* The parameter holding the value an input reads (GetRealSource); NULL when none. */
eng_param_t *eng_param_real_source(nmo_engine_t *engine, eng_param_t *param);
/* Run the operation `param` is the output of, if any (CKParameterOut::Update). */
void eng_param_update(nmo_engine_t *engine, eng_param_t *param);
/* CKRemapObjectParameterValue for CKParameterOut and attribute parameters. */
void eng_remap_object_outputs(nmo_engine_t *engine, nmo_object_id_t from, nmo_object_id_t to,
                               nmo_class_id_t class_id);
void eng_prune_deleted_parameter_refs(nmo_engine_t *engine);
void eng_notify_parameter_delete(nmo_engine_t *engine, nmo_object_id_t id);
nmo_status_t eng_load_parameter_object(nmo_engine_t *engine, nmo_object_id_t id);
eng_param_t *eng_live_value_parameter(const nmo_engine_t *engine, nmo_object_id_t id);
struct nmo_chunk;
nmo_guid_t eng_type_value_guid(const nmo_engine_t *engine, const void *data, size_t size);
nmo_status_t eng_struct_snapshot(const nmo_engine_t *engine, nmo_object_id_t owner,
                                 const nmo_type_descriptor_t *type, const uint8_t *data,
                                 uint32_t size, nmo_arena_t *arena, struct nmo_chunk **chunk);
bool eng_is_packed_struct(const nmo_type_descriptor_t *type, const uint8_t *data, uint32_t size);
nmo_status_t eng_read_struct_words(nmo_engine_t *engine, const eng_param_t *source,
                                   int32_t *fields, uint32_t count, bool *handled);
void eng_retire_parameter_type(const nmo_type_descriptor_t *type, void *user_data);
void eng_check_parameter_value(nmo_engine_t *engine, nmo_object_id_t id, nmo_guid_t type,
                                const nmo_type_descriptor_t *desc, uint8_t *data, size_t size);
void eng_notify_value_delete(nmo_engine_t *engine, nmo_guid_t type, uint8_t *data, size_t size);
bool eng_defer_parameter_retirement(nmo_engine_t *engine, nmo_guid_t type, bool temporary);
bool eng_reserve_parameter_retirements(nmo_engine_t *engine, size_t additional);
void eng_retire_parameter_storage(nmo_engine_t *engine, nmo_guid_t type, uint8_t *data, size_t size,
                                  bool temporary);
void eng_finish_parameter_storage_deletions(nmo_engine_t *engine);
/* Store `size` bytes as `param`'s value, then copy it to its destinations (DataChanged). */
nmo_status_t eng_param_write(nmo_engine_t *engine, eng_param_t *param, const void *data,
                             size_t size);
/* Report a completed store that did not go through the functions above. */
void eng_trace_param_write(nmo_engine_t *engine, nmo_object_id_t id);
/* Resize a variable-width output to zero and publish the empty value. */
nmo_status_t eng_param_clear(nmo_engine_t *engine, eng_param_t *param);
bool eng_set_myself(nmo_engine_t *engine, eng_param_t *param, nmo_object_id_t owner);
void eng_update_myself(nmo_engine_t *engine, int32_t node);
/* CKParameter::IsCompatibleWith: the same type, or ones the registry finds compatible */
bool eng_types_compatible(nmo_engine_t *engine, const eng_param_t *a, const eng_param_t *b);
/* CKParameter::CopyValue: `dest` takes `source`'s value when the types are compatible. */
nmo_status_t eng_param_copy(nmo_engine_t *engine, eng_param_t *dest, eng_param_t *source,
                            bool update_source);
nmo_status_t eng_param_copy_value(nmo_engine_t *engine, eng_param_t *dest, eng_param_t *source,
                                  bool update_source);
/* Run operation `op` (CKParameterOperation::DoOperation). */
nmo_status_t eng_operation_run(nmo_engine_t *engine, eng_operation_t *op);

/* Whether the engine has a function registered for exactly these types (none: a null GUID) */
bool eng_operation_available(nmo_engine_t *engine, nmo_guid_t operation, nmo_guid_t result,
                             nmo_guid_t input1, nmo_guid_t input2);
nmo_status_t eng_publish_word(nmo_engine_t *engine, eng_param_t *out, uint32_t word);
typedef union eng_scalar_word {
    float real;
    int32_t integer;
    uint32_t bits;
} eng_scalar_word_t;
/* Resolve and sample anew at each active getter, after its nested publications. */
bool eng_demand_word(nmo_engine_t *engine, eng_param_t *pin, eng_scalar_word_t *sample);
bool eng_param_resize(nmo_engine_t *engine, eng_param_t *param, size_t size);
void eng_param_release_data(nmo_engine_t *engine, eng_param_t *param);
void eng_param_copy_bytes(nmo_engine_t *engine, nmo_object_id_t destination,
                          void *destination_value, size_t destination_size,
                          nmo_object_id_t source, const void *source_value,
                          size_t source_size, nmo_guid_t type);
/* ParameterOperation and the Op BB have different missing-function and operand rules. */
nmo_status_t eng_operation_execute(nmo_engine_t *engine, nmo_guid_t guid, eng_param_t *in1,
                                   eng_param_t *in2, eng_param_t *out, bool parameter_operation);

/* kernel/object/param_text.c */
/* CKParameter::GetStringValue: a new heap string, NULL when the type has no text. */
char *eng_param_text(nmo_engine_t *engine, const eng_param_t *param);
/* CKParameter::SetStringValue: the value read from text, written as an output writes it. */
nmo_status_t eng_param_set_text(nmo_engine_t *engine, eng_param_t *param, const char *text);
/* The first `count` floats of a parameter's value, 0 past its end */
void eng_param_read_floats(const nmo_engine_t *engine, const eng_param_t *param, float *out, size_t count);
/* A parameter's value as a 32-bit integer, 0 when it is shorter */
int32_t eng_param_read_int(const nmo_engine_t *engine, const eng_param_t *param);

/* kernel/object/curve2d.c */
typedef struct nmo_parameter_state nmo_parameter_state_t;
typedef struct nmo_curve2d_point nmo_curve2d_point_t;
/* A 2D curve parameter's value (CK2dCurve::Read): a sorted curve, or (0,0)-(1,1) when none is saved. */
bool eng_curve_value(nmo_allocator_t *storage, const nmo_parameter_state_t *state, uint8_t **out_data, uint32_t *out_size);
/* Read-only view of the control points and fitting coefficient inside flat engine curve bytes. */
bool eng_curve2d_points(const void *curve, size_t size,
                        const nmo_curve2d_point_t **out_points, uint32_t *out_count,
                        float *out_fitting_coeff);

/* kernel/graph/schedule.c */
void eng_behavior_activate(nmo_engine_t *engine, int32_t node, bool active, bool reset);
void eng_behavior_reset(nmo_engine_t *engine, int32_t node);
bool eng_append_delayed_link(nmo_engine_t *engine, eng_node_t *graph, int32_t link);
nmo_status_t eng_manager_execute(nmo_engine_t *engine);
void eng_object_next_frame(nmo_engine_t *engine, nmo_object_id_t id, int32_t delta);
/* CKBehavior::Execute, outside the behavior manager (Call Script) */
int eng_execute_behavior(nmo_engine_t *engine, int32_t node);
void eng_sort_listed(nmo_engine_t *engine);
int eng_block_call(nmo_engine_t *engine, int32_t node, nmo_engine_block_fn fn);
int eng_block_callback(nmo_engine_t *engine, int32_t node, uint32_t message);
/* CKBehavior::CallSubBehaviorsCallbackFunction: every block of the graph, depth first */
void eng_graph_callback(nmo_engine_t *engine, int32_t node, uint32_t message);

/* kernel/graph/block.c */
/* Find the function of every building block from node `first_node` on */
void eng_bind_blocks(nmo_engine_t *engine, size_t first_node);

#endif /* ENG_KERNEL_GRAPH_GRAPH_H */
