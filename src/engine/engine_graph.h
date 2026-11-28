/**
 * @file engine_graph.h
 * @brief The behavior graphs as the engine runs them: parameters, IOs,
 *        links, operations, behaviors and their owners, and the functions
 *        that execute them.
 */

#ifndef NMO_ENGINE_GRAPH_H
#define NMO_ENGINE_GRAPH_H

#include "engine_base.h"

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

typedef struct eng_param {
    nmo_object_id_t id;
    eng_param_kind_t kind;
    nmo_guid_t type;
    const nmo_type_descriptor_t *type_desc;
    char *runtime_name;         /* a parameter renamed by a behavior callback */
    uint8_t *data;
    nmo_allocator_t *data_allocator; /* NULL for values stored with malloc */
    struct eng_array_shortcut_copy *deletion_shortcuts;
    uint32_t size;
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
    bool active;
    uint32_t first_link; /* the links leaving it, in engine->indexes */
    uint32_t link_count;
} eng_io_t;

typedef struct eng_link {
    nmo_object_id_t id;
    int32_t graph;
    int32_t source; /* io */
    int32_t target; /* io */
    int32_t delay;
    int32_t initial_delay;
    bool in_delayed_list;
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
    uint32_t registration_flags;
    uint32_t callback_mask;
    void *callback_arg;
} eng_block_entry_t;

void eng_lifecycle_notify(nmo_engine_t *engine, uint32_t message);
nmo_status_t eng_register_builtin_block(nmo_engine_t *engine,
                                        const nmo_engine_block_desc_t *desc);
uint32_t eng_alloc_indexes(nmo_engine_t *engine, size_t count);
bool eng_block_append_io(nmo_engine_block_t *block, bool output, const char *name);
bool eng_block_replace_outputs(nmo_engine_block_t *block, uint32_t count,
                               void (*name_at)(uint32_t, char *, size_t));
void eng_block_remove_io(nmo_engine_block_t *block, bool output, uint32_t pos, bool destroy);
void eng_retire_graph_object(nmo_engine_t *engine, nmo_object_id_t id, uint32_t class_id);
bool eng_block_append_parameter(nmo_engine_block_t *block, eng_param_kind_t kind,
                                nmo_guid_t type, const char *name);
bool eng_block_replace_input_tail(nmo_engine_block_t *block, uint32_t prefix, uint32_t count,
                                 nmo_guid_t (*describe)(uint32_t, char *, size_t, const void *),
                                 const void *data);
bool eng_block_insert_parameter(nmo_engine_block_t *block, eng_param_kind_t kind, uint32_t pos,
                                nmo_guid_t type, const char *name);
void eng_block_remove_parameter(nmo_engine_block_t *block, eng_param_kind_t kind, uint32_t pos);
bool eng_block_retype_parameter(nmo_engine_block_t *block, eng_param_kind_t kind, uint32_t pos,
                                nmo_guid_t type, const char *name);
bool eng_block_retype_input_chain(nmo_engine_block_t *block, uint32_t pos,
                                 nmo_guid_t type, const char *name);
bool eng_block_rename_input_sources(nmo_engine_block_t *block, uint32_t count,
                                    const char *const *names);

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
    nmo_guid_t op_guid;     /* an Op building block's operation */

    /* Ranges of engine->indexes, by position; a missing item is -1. */
    uint32_t first_input, input_count;     /* ios */
    uint32_t first_output, output_count;   /* ios */
    uint32_t first_pin, pin_count;         /* params */
    uint32_t first_pout, pout_count;       /* params */
    uint32_t first_local, local_count;     /* params */
    int32_t target;                        /* the target parameter; -1 when none */
    uint32_t first_child, child_count;     /* nodes, by priority */
    uint32_t first_link, link_count;       /* links of the graph */

    /* Graph run state; the storage is in engine->indexes. */
    uint32_t first_delayed, delayed_count, delayed_capacity; /* BehaviorGraphData::m_Links */
    uint32_t first_stack, stack_count;     /* sub-behaviors to execute this frame */
    bool in_stack;                         /* CKBEHAVIOR_RESERVED0 */

    uint64_t executions, reset_generation;
    void *state;            /* nmo_engine_block_state() */
    size_t state_size;
} eng_node_t;

typedef struct eng_object {
    nmo_object_id_t id;
    int32_t priority;
    uint32_t order;                    /* position in the document, for a stable sort */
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

/* An operation function the engine runs itself (core/operations.c). */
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

/* core/param.c */
/* The parameter holding the value an input reads (GetRealSource); NULL when none. */
eng_param_t *eng_param_real_source(nmo_engine_t *engine, eng_param_t *param);
/* The BOOL parameter operations test the low byte of the stored word. */
static inline bool eng_param_bool_byte(const eng_param_t *param)
{
    return param != NULL && param->size > 0 && param->data[0] != 0;
}

/* Run the operation `param` is the output of, if any (CKParameterOut::Update). */
void eng_param_update(nmo_engine_t *engine, eng_param_t *param);
/* CKRemapObjectParameterValue for CKParameterOut and attribute parameters. */
void eng_remap_object_outputs(nmo_engine_t *engine, nmo_object_id_t from, nmo_object_id_t to,
                               nmo_class_id_t class_id);
void eng_prune_deleted_parameter_refs(nmo_engine_t *engine);
void eng_notify_parameter_delete(nmo_engine_t *engine, nmo_object_id_t id);
nmo_status_t eng_load_parameter_object(nmo_engine_t *engine, nmo_object_id_t id);
eng_param_t *eng_live_value_parameter(const nmo_engine_t *engine, nmo_object_id_t id);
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

/* core/operations.c */
/*
 * The function the engine runs `operation` with itself (strings, objects);
 * NULL when the operation registry has to.
 */
eng_builtin_op_fn eng_operation_builtin(nmo_guid_t operation, nmo_guid_t result,
                                        nmo_guid_t input1, nmo_guid_t input2);
eng_builtin_op_fn eng_operation_builtin_text(nmo_guid_t operation, nmo_guid_t result,
                                             nmo_guid_t input1, nmo_guid_t input2);
/* core/operations_query.c: the operations that read objects' state (the getters) */
eng_builtin_op_fn eng_operation_builtin_query(nmo_guid_t operation, nmo_guid_t result,
                                              nmo_guid_t input1, nmo_guid_t input2);
/* Whether the engine has a function registered for exactly these types (none: a null GUID) */
bool eng_operation_available(nmo_engine_t *engine, nmo_guid_t operation, nmo_guid_t result,
                             nmo_guid_t input1, nmo_guid_t input2);
/* The plugin's operations on values the registry lacks (operations_values.c) */
eng_builtin_op_fn eng_operation_builtin_values(nmo_guid_t operation, nmo_guid_t result,
                                               nmo_guid_t input1, nmo_guid_t input2);
typedef bool (*eng_numeric_comparison_fn)(double left, double right);
eng_numeric_comparison_fn eng_mixed_comparison_binding(eng_builtin_op_fn fn, bool *float_first);
nmo_status_t eng_publish_word(nmo_engine_t *engine, eng_param_t *out, uint32_t word);
typedef union eng_scalar_word {
    float real;
    int32_t integer;
    uint32_t bits;
} eng_scalar_word_t;
/* Resolve and sample anew at each active getter, after its nested publications. */
bool eng_demand_word(nmo_engine_t *engine, eng_param_t *pin, eng_scalar_word_t *sample);
typedef enum eng_scalar_reads {
    ENG_READ_DEFAULT, ENG_READ_INT_MODULO, ENG_READ_LEFT_RIGHT, ENG_READ_RIGHT_LEFT, ENG_READ_INT_DIVISOR, ENG_READ_FLOAT_DIVISOR,
    ENG_READ_RANDOM_INT, ENG_READ_RANDOM_FLOAT
} eng_scalar_reads_t;
eng_scalar_reads_t eng_random_reads(eng_builtin_op_fn fn);
eng_scalar_reads_t eng_scalar_reads(const eng_op_lookup_t *binding);
nmo_status_t eng_eval_sampled(nmo_engine_t *engine, const eng_op_lookup_t *binding, eng_scalar_reads_t order,
                              eng_param_t *left_pin, eng_param_t *right_pin, eng_param_t *out);
bool eng_per_second_binding(eng_builtin_op_fn fn);
nmo_status_t eng_per_second_active(nmo_engine_t *engine, eng_builtin_op_fn fn, eng_param_t *src, eng_param_t *out);
bool eng_mixed_extremum_binding(eng_builtin_op_fn fn, bool *float_result, bool *minimum);
nmo_status_t eng_mixed_extremum(nmo_engine_t *engine, eng_param_t *first, eng_param_t *second,
                                eng_param_t *out, bool float_result, bool minimum, bool active);
bool eng_param_resize(eng_param_t *param, size_t size);
void eng_param_release_data(eng_param_t *param);
void eng_param_copy_bytes(nmo_engine_t *engine, nmo_object_id_t destination,
                          void *destination_value, size_t destination_size,
                          nmo_object_id_t source, const void *source_value,
                          size_t source_size, nmo_guid_t type);
/* ParameterOperation and the Op BB have different missing-function and operand rules. */
nmo_status_t eng_operation_execute(nmo_engine_t *engine, nmo_guid_t guid, eng_param_t *in1,
                                   eng_param_t *in2, eng_param_t *out, bool parameter_operation);

/* core/param_text.c */
/* CKParameter::GetStringValue: a new heap string, NULL when the type has no text. */
char *eng_param_text(nmo_engine_t *engine, const eng_param_t *param);
/* CKParameter::SetStringValue: the value read from text, written as an output writes it. */
nmo_status_t eng_param_set_text(nmo_engine_t *engine, eng_param_t *param, const char *text);
/* The first `count` floats of a parameter's value, 0 past its end */
void eng_param_read_floats(const eng_param_t *param, float *out, size_t count);
/* A parameter's value as a 32-bit integer, 0 when it is shorter */
int32_t eng_param_read_int(const eng_param_t *param);

/* core/curve.c */
typedef struct nmo_parameter_state nmo_parameter_state_t;
/* A 2D curve parameter's value (CK2dCurve::Read): a sorted curve, or (0,0)-(1,1) when none is saved. */
bool eng_curve_value(nmo_allocator_t *storage, const nmo_parameter_state_t *state, uint8_t **out_data, uint32_t *out_size);

/* core/schedule.c */
void eng_behavior_activate(nmo_engine_t *engine, int32_t node, bool active, bool reset);
void eng_behavior_reset(nmo_engine_t *engine, int32_t node);
bool eng_append_delayed_link(nmo_engine_t *engine, eng_node_t *graph, int32_t link);
nmo_status_t eng_manager_execute(nmo_engine_t *engine);
void eng_object_next_frame(nmo_engine_t *engine, int32_t object, int32_t delta);
/* CKBehavior::Execute, outside the behavior manager (Call Script) */
int eng_execute_behavior(nmo_engine_t *engine, int32_t node);
void eng_sort_listed(nmo_engine_t *engine);
int eng_block_call(nmo_engine_t *engine, int32_t node, nmo_engine_block_fn fn);
int eng_block_callback(nmo_engine_t *engine, int32_t node, uint32_t message);
/* CKBehavior::CallSubBehaviorsCallbackFunction: every block of the graph, depth first */
void eng_graph_callback(nmo_engine_t *engine, int32_t node, uint32_t message);

/* core/block.c */
/* Find the function of every building block from node `first_node` on */
void eng_bind_blocks(nmo_engine_t *engine, size_t first_node);
nmo_guid_t eng_block_operation_guid(const nmo_engine_block_t *block);
/* Run `guid` over the block's first two inputs into its first output (the Op block). */
nmo_status_t eng_block_run_operation(nmo_engine_block_t *block, nmo_guid_t guid);

#endif /* NMO_ENGINE_GRAPH_H */
