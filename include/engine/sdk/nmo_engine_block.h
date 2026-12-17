/**
 * @file nmo_engine_block.h
 * @brief Building block functions for the behavior engine.
 */

#ifndef NMO_ENGINE_BLOCK_H
#define NMO_ENGINE_BLOCK_H

#include "core/nmo_math.h"
#include "engine/nmo_engine.h"

#define NMO_ENGINE_BLOCK_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_EXCLUDED
#define NMO_ENGINE_BLOCK_API_TIER NMO_API_TIER_ADVANCED_C

/*
 * A building block function gets the block being executed and does what the
 * block's CK function does with its CKBehavior: it reads which inputs are
 * active, deactivates them, reads its input parameters, writes its output
 * parameters and activates outputs, then returns an NMO_ENGINE_BR_* value.
 * Unless the value has NMO_ENGINE_BR_ACTIVATENEXTFRAME set, the block
 * deactivates after it returns.
 *
 * The functions here correspond to the CKBehavior methods of the same name:
 * nmo_engine_block_get_input_value() is GetInputParameterValue(), and so on.
 * Parameter indexes count the block's parameters of that kind.
 */

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nmo_engine_block nmo_engine_block_t;

/* CKM_BEHAVIOR* messages a block callback receives. */
#define NMO_ENGINE_MSG_PRESAVE 1u
#define NMO_ENGINE_MSG_DELETE 2u
#define NMO_ENGINE_MSG_ATTACH 3u
#define NMO_ENGINE_MSG_DETACH 4u
#define NMO_ENGINE_MSG_PAUSE 5u
#define NMO_ENGINE_MSG_RESUME 6u
#define NMO_ENGINE_MSG_CREATE 7u
#define NMO_ENGINE_MSG_RESET 9u
#define NMO_ENGINE_MSG_POSTSAVE 10u
#define NMO_ENGINE_MSG_LOAD 11u
#define NMO_ENGINE_MSG_EDITED 12u
#define NMO_ENGINE_MSG_SETTINGSEDITED 13u
#define NMO_ENGINE_MSG_READSTATE 14u
#define NMO_ENGINE_MSG_NEWSCENE 15u
#define NMO_ENGINE_MSG_ACTIVATESCRIPT 16u
#define NMO_ENGINE_MSG_DEACTIVATESCRIPT 17u

typedef int (*nmo_engine_block_fn)(nmo_engine_block_t *block);
typedef int (*nmo_engine_block_callback_fn)(nmo_engine_block_t *block, uint32_t message);

typedef struct nmo_engine_block_desc {
    nmo_guid_t guid;                       /* prototype GUID */
    const char *name;
    nmo_engine_block_fn function; /* optional for a block with only an editor callback */
    nmo_engine_block_callback_fn callback; /* optional */
    void *user_data;
} nmo_engine_block_desc_t;

/** All mutable state that affects later frames is stored by the engine. */
#define NMO_ENGINE_BLOCK_CHECKPOINT_SAFE 0x00000001u

/* Declared properties of the final function, independent of checkpoint safety. */
typedef enum nmo_engine_block_intrinsic {
    NMO_ENGINE_INTRINSIC_NONE = 0,

    NMO_ENGINE_INTRINSIC_NOP,
    NMO_ENGINE_INTRINSIC_BINARY_SWITCH,
    NMO_ENGINE_INTRINSIC_PARAMETER_SELECTOR,
    NMO_ENGINE_INTRINSIC_IDENTITY,
    NMO_ENGINE_INTRINSIC_OP,
    NMO_ENGINE_INTRINSIC_TEST,
    NMO_ENGINE_INTRINSIC_SWITCH_ON_PARAMETER,
    NMO_ENGINE_INTRINSIC_SWITCH_ON_MESSAGE,
    NMO_ENGINE_INTRINSIC_GET_DELTA_TIME_F32,
    NMO_ENGINE_INTRINSIC_GET_DELTA_TIME_I32,
    NMO_ENGINE_INTRINSIC_PER_SECOND,
    NMO_ENGINE_INTRINSIC_DELAYER,
    NMO_ENGINE_INTRINSIC_TIMER_F32,
    NMO_ENGINE_INTRINSIC_TIMER_I32,
    NMO_ENGINE_INTRINSIC_COUNTER_V1,
    NMO_ENGINE_INTRINSIC_COUNTER_V2,
    NMO_ENGINE_INTRINSIC_SEQUENCER_V1,
    NMO_ENGINE_INTRINSIC_SEQUENCER_V2,
    NMO_ENGINE_INTRINSIC_KEEP_ACTIVE,
    NMO_ENGINE_INTRINSIC_STATISTICS,
    NMO_ENGINE_INTRINSIC_KEY_EVENT,
    /* With both inputs idle and signed local 1 > 1, decrement the local and
       request the next frame. All other cases execute the registered function. */
    NMO_ENGINE_INTRINSIC_COUNTDOWN,
    /* Get Cell with row/column inputs and success/failure outputs. */
    NMO_ENGINE_INTRINSIC_GET_CELL,
    NMO_ENGINE_INTRINSIC_CALCULATOR,
    NMO_ENGINE_INTRINSIC_SOUND_GAIN,
    NMO_ENGINE_INTRINSIC_SOUND_PITCH,
    NMO_ENGINE_INTRINSIC_SOUND_PAN,
    /* With an allocated word of state and both inputs idle, the only
       effect is to stay active. Pending outputs still require dispatch. */
    NMO_ENGINE_INTRINSIC_LISTENER,
    /* A repeated single input has no effect when its index (v1 output)
       or one-hot bit (v2 local) is already latched. */
    NMO_ENGINE_INTRINSIC_STREAM_V1,
    NMO_ENGINE_INTRINSIC_STREAM_V2,
    NMO_ENGINE_INTRINSIC_GROUP_ITERATOR,
    NMO_ENGINE_INTRINSIC_GROUP_NEAREST,
    /* Idle listener with pre-existing inline storage. No lazy initialization
       on an idle call. Input and pending output pulses still require dispatch. */
    NMO_ENGINE_INTRINSIC_INLINE_LISTENER,

} nmo_engine_block_intrinsic_t;

#define NMO_ENGINE_BLOCK_NO_TOPOLOGY_MUTATION  0x00000002u
#define NMO_ENGINE_BLOCK_NO_GRAPH_STATE_READ   0x00000004u
#define NMO_ENGINE_BLOCK_NO_REENTRY            0x00000008u

NMO_API nmo_status_t nmo_engine_register_block_intrinsic(
    nmo_engine_t *engine,
    const nmo_engine_block_desc_t *desc,
    uint32_t flags,
    nmo_engine_block_intrinsic_t intrinsic);

NMO_API void nmo_engine_block_set_function_intrinsic(
    nmo_engine_block_t *block,
    nmo_engine_block_fn fn,
    uint32_t caps_flags,
    nmo_engine_block_intrinsic_t intrinsic);

/**
 * Register a building block function, replacing a built-in one for the same
 * GUID. Only before nmo_engine_start(). The name is copied.
 */
NMO_API nmo_status_t nmo_engine_register_block(nmo_engine_t *engine,
                                               const nmo_engine_block_desc_t *desc);
/** Register one block with NMO_ENGINE_BLOCK_* flags. Unknown flags are rejected. */
NMO_API nmo_status_t nmo_engine_register_block_ex(nmo_engine_t *engine,
                                                  const nmo_engine_block_desc_t *desc,
                                                  uint32_t flags);

/* NeMo2 CKCB bits; RESET and READSTATE intentionally share 0x1000. */
#define NMO_ENGINE_CB_PRESAVE 0x00000001u
#define NMO_ENGINE_CB_DELETE 0x00000002u
#define NMO_ENGINE_CB_ATTACH 0x00000004u
#define NMO_ENGINE_CB_DETACH 0x00000008u
#define NMO_ENGINE_CB_PAUSE 0x00000010u
#define NMO_ENGINE_CB_RESUME 0x00000020u
#define NMO_ENGINE_CB_CREATE 0x00000040u
#define NMO_ENGINE_CB_POSTSAVE 0x00000100u
#define NMO_ENGINE_CB_LOAD 0x00000200u
#define NMO_ENGINE_CB_EDITED 0x00000400u
#define NMO_ENGINE_CB_SETTINGSEDITED 0x00000800u
#define NMO_ENGINE_CB_RESET 0x00001000u
#define NMO_ENGINE_CB_READSTATE 0x00001000u
#define NMO_ENGINE_CB_ALL UINT32_MAX

/** Configure a registered prototype before start. Registration defaults to all
 * messages and a NULL argument; re-registering resets these options. A zero
 * mask suppresses all callbacks. This does not change descriptor user_data. */
NMO_API nmo_status_t nmo_engine_configure_block_callback(nmo_engine_t *engine,
    nmo_guid_t guid, uint32_t mask, void *callback_arg);
NMO_API void *nmo_engine_block_callback_arg(const nmo_engine_block_t *block);
NMO_API nmo_status_t nmo_engine_notify_behavior_settings_edited(nmo_engine_t *engine,
    nmo_object_id_t behavior_id, int32_t *out_result);

/** True when the engine has registered the prototype, including callback-only blocks. */
NMO_API bool nmo_engine_has_block(const nmo_engine_t *engine, nmo_guid_t guid);
/**
 * Send CKM_BEHAVIOREDITED to one registered building block, before or after
 * start. The caller has already set its runtime parameter values. This does
 * not execute the graph or change the document. `out_result`, when non-NULL,
 * receives the callback's CKBEHAVIOR_RETURN (OK when it has no callback).
 */
NMO_API nmo_status_t nmo_engine_notify_behavior_edited(nmo_engine_t *engine,
    nmo_object_id_t behavior_id, int32_t *out_result);

/** Before start, register a flow-only implementation of a presentation leaf.
 * The original must not write parameters, consume shared randomness, allocate
 * object IDs or affect simulation. The replacement preserves control pulses
 * and activity. Only the exact original function is eligible after loading. */
NMO_API nmo_status_t nmo_engine_register_search_leaf(nmo_engine_t *engine, nmo_guid_t guid,
    nmo_engine_block_fn original, nmo_engine_block_fn flow);

/* ---- The block being executed ---- */

/** Invoke an isolated synchronous native sibling with one pulse input and output
 * and up to two int inputs backed by distinct private locals of the parent.
 * The caller verifies the prototype. The call requires one synchronous
 * completion pulse and consumes it. */
NMO_API nmo_status_t nmo_engine_block_call_isolated(nmo_engine_block_t *block, const char *name,
                                                    nmo_guid_t prototype, uint32_t version,
                                                    const int32_t *args, size_t argc);

NMO_API nmo_engine_t *nmo_engine_block_engine(const nmo_engine_block_t *block);
NMO_API nmo_object_id_t nmo_engine_block_id(const nmo_engine_block_t *block);
/** The prototype GUID of this block instance. */
NMO_API nmo_guid_t nmo_engine_block_prototype(const nmo_engine_block_t *block);
/** The object whose script holds the block. */
NMO_API nmo_object_id_t nmo_engine_block_owner(const nmo_engine_block_t *block);
/** The building block version the file records (CKBehavior::GetVersion). */
NMO_API uint32_t nmo_engine_block_version(const nmo_engine_block_t *block);
/** Replace the block's runtime version, typically during its load callback. */
NMO_API void nmo_engine_block_set_version(nmo_engine_block_t *block, uint32_t version);
NMO_API float nmo_engine_block_delta_time(const nmo_engine_block_t *block);
/** Raw elapsed milliseconds before the Time Manager's limits and scale. */
NMO_API float nmo_engine_block_raw_delta_time(const nmo_engine_block_t *block);
/** Return the current engine step's delta in milliseconds during a scheduled
 * frame. Return false when executing outside nmo_engine_step. */
NMO_API bool nmo_engine_block_frame_delta_ms(const nmo_engine_block_t *block, float *out);
/** Read the engine's monotonic wall clock. Failed and regressing readings
 * return false. Engine playback and frame delta do not alter this clock. */
NMO_API bool nmo_engine_block_monotonic_ns(const nmo_engine_block_t *block, uint64_t *out_ns);
NMO_API void *nmo_engine_block_user_data(const nmo_engine_block_t *block);
/** Pick the function this block runs (a load callback choosing by version). */
NMO_API void nmo_engine_block_set_function(nmo_engine_block_t *block, nmo_engine_block_fn fn);
/**
 * `size` bytes of state the block keeps between executions, zeroed when
 * first asked for and kept for the engine's lifetime. A block asks with the
 * same size each time; NULL when out of memory or a larger size is asked.
 * A size of 0 borrows existing state without allocating it.
 */
NMO_API void *nmo_engine_block_state(nmo_engine_block_t *block, size_t size);
/** Like block_state, for an exact-size record containing only scalar values
 * and stable object IDs. No pointers, borrowed buffers or host handles. */
NMO_API void *nmo_engine_block_value_state(nmo_engine_block_t *block, size_t size);
/** Invoke an isolated native Translate or Set Position with world-space Vector and catalog defaults. */
NMO_API nmo_status_t nmo_engine_block_call_transform(nmo_engine_block_t *block, const char *name,
                                                    bool translate, nmo_engine_entity_handle_t target,
                                                    const float vector[3]);

/** Structural reset generation of this behavior instance. Saturates at UINT64_MAX. */
NMO_API uint64_t nmo_engine_block_reset_generation(const nmo_engine_block_t *block);
/** A random number in [0, 1), from the engine's seeded generator. */
NMO_API double nmo_engine_block_random(nmo_engine_block_t *block);
/** Execute the block's bound operation with its authored input and output slots. */
NMO_API nmo_status_t nmo_engine_block_execute_operation(nmo_engine_block_t *block);
/** Evaluate the Calculator expression in input 0 and publish output 0 on successful parsing. */
NMO_API nmo_status_t nmo_engine_block_evaluate_expression(nmo_engine_block_t *block);
/** Add a trace event for this block. The engine supplies its behavior, frame,
 * time and execution depth. */
NMO_API void nmo_engine_block_emit_event(nmo_engine_block_t *block,
                                         nmo_engine_event_kind_t kind,
                                         nmo_object_id_t object_id,
                                         int32_t result);

/** Replacement mesh draw callback. The block is valid for the duration of the call. */
typedef void (*nmo_engine_entity_draw_fn)(nmo_engine_block_t *block, nmo_object_id_t entity);
/** Install a replacement draw for an entity. NULL removes this block's callback.
 * Keep the callback code loaded for the lifetime of the engine and its checkpoints. */
NMO_API bool nmo_engine_block_set_entity_draw(nmo_engine_block_t *block, nmo_object_id_t entity,
    nmo_engine_entity_draw_fn draw);
/** Install or remove a pre-render callback owned by this block. */
NMO_API bool nmo_engine_block_set_entity_pre_draw(nmo_engine_block_t *block, nmo_object_id_t entity,
    nmo_engine_entity_draw_fn draw);
/** Apply normal-based UV mapping the next time the entity is rendered. */
NMO_API bool nmo_engine_block_queue_environment_mapping(nmo_engine_block_t *block,
    nmo_object_id_t entity, int32_t channel, uint32_t options, nmo_object_id_t referential, bool legacy);

/* ---- IOs ---- */

NMO_API int nmo_engine_block_input_count(const nmo_engine_block_t *block);
NMO_API int nmo_engine_block_output_count(const nmo_engine_block_t *block);
/** Borrow an IO's current name, or NULL for a missing or unnamed IO. */
NMO_API const char *nmo_engine_block_io_name(const nmo_engine_block_t *block, bool output, int pos);
/** Rename retained IOs in place and resize both tails without losing retained links. */
NMO_API bool nmo_engine_block_sync_io_names(nmo_engine_block_t *block,
    const char *const *inputs, uint32_t input_count, const char *const *outputs, uint32_t output_count);
NMO_API bool nmo_engine_block_is_input_active(const nmo_engine_block_t *block, int pos);
NMO_API bool nmo_engine_block_is_output_active(const nmo_engine_block_t *block, int pos);
NMO_API void nmo_engine_block_activate_input(nmo_engine_block_t *block, int pos, bool active);
NMO_API void nmo_engine_block_activate_output(nmo_engine_block_t *block, int pos, bool active);

/** Append an input IO to the block. */
NMO_API bool nmo_engine_block_append_input(nmo_engine_block_t *block, const char *name);
NMO_API bool nmo_engine_block_append_output(nmo_engine_block_t *block, const char *name);
/** Remove an output and destroy its IO and associated links. */
NMO_API void nmo_engine_block_remove_output(nmo_engine_block_t *block, uint32_t pos);
/** Detach an input from the block while leaving the IO object alive. */
NMO_API void nmo_engine_block_detach_input(nmo_engine_block_t *block, uint32_t pos);
/** Stage a new set of outputs before removing the old outputs and their links. */
NMO_API bool nmo_engine_block_replace_outputs(nmo_engine_block_t *block, uint32_t count,
    void (*name_at)(uint32_t position, char *name, size_t size));

/* ---- Parameters ---- */

NMO_API int nmo_engine_block_input_parameter_count(const nmo_engine_block_t *block);
NMO_API int nmo_engine_block_output_parameter_count(const nmo_engine_block_t *block);
NMO_API int nmo_engine_block_local_parameter_count(const nmo_engine_block_t *block);
/** A registered CK structure member's type, or the null GUID past the last member. */
NMO_API nmo_guid_t nmo_engine_block_struct_member_type(const nmo_engine_block_t *block,
    nmo_guid_t type, uint32_t member);
/** Copy connected inputs into the corresponding members of a structure output. */
NMO_API nmo_status_t nmo_engine_block_pack_struct(nmo_engine_block_t *block, int output);
/** Copy a structure input's members into the corresponding outputs. */
NMO_API nmo_status_t nmo_engine_block_unpack_struct(nmo_engine_block_t *block, int input);

typedef enum nmo_engine_block_parameter_role {
    NMO_ENGINE_PARAMETER_INPUT,
    NMO_ENGINE_PARAMETER_OUTPUT,
    NMO_ENGINE_PARAMETER_LOCAL,
} nmo_engine_block_parameter_role_t;

NMO_API bool nmo_engine_block_has_parameter(const nmo_engine_block_t *block,
    nmo_engine_block_parameter_role_t role, uint32_t position);
/** Borrow the parameter's name, including names edited at runtime. */
NMO_API const char *nmo_engine_block_parameter_name(const nmo_engine_block_t *block,
    nmo_engine_block_parameter_role_t role, uint32_t position);
/** Insert a runtime parameter, preserving the identities of the other parameters. */
NMO_API bool nmo_engine_block_insert_parameter(nmo_engine_block_t *block,
    nmo_engine_block_parameter_role_t role, uint32_t position, nmo_guid_t type, const char *name, bool setting);
NMO_API void nmo_engine_block_remove_parameter(nmo_engine_block_t *block,
    nmo_engine_block_parameter_role_t role, uint32_t position);
/** Retype an existing parameter and optionally rename it, retaining its connections. */
NMO_API bool nmo_engine_block_retype_parameter(nmo_engine_block_t *block,
    nmo_engine_block_parameter_role_t role, uint32_t position, nmo_guid_t type, const char *name);
/** Retype an input parameter and propagate to owned immediate-parent sources. */
NMO_API bool nmo_engine_block_retype_input_chain(nmo_engine_block_t *block,
    uint32_t position, nmo_guid_t type, const char *name);

/** Type GUID of a parameter; the null GUID when there is none at `pos`. */
NMO_API nmo_guid_t nmo_engine_block_input_parameter_type(const nmo_engine_block_t *block, int pos);
/** Read a Registered Parameter input as a type GUID, or return the ordinary input's declared type. */
NMO_API nmo_guid_t nmo_engine_block_read_parameter_type(nmo_engine_block_t *block, int pos);
NMO_API nmo_guid_t nmo_engine_block_output_parameter_type(const nmo_engine_block_t *block,
                                                          int pos);
/** Retype one input while keeping its source connection. */
NMO_API nmo_status_t nmo_engine_block_set_input_parameter_type(nmo_engine_block_t *block,
                                                               int pos, nmo_guid_t type);
/** Whether an input can be evaluated. A missing slot is treated as enabled. */
NMO_API bool nmo_engine_block_input_parameter_enabled(const nmo_engine_block_t *block, int pos);
/** Enable or disable an input parameter without changing its connection. */
NMO_API void nmo_engine_block_enable_input_parameter(nmo_engine_block_t *block, int pos, bool enabled);

/** Move the first parameter to the opposite direction as a new unconnected parameter. */
NMO_API bool nmo_engine_block_replace_parameter_direction(nmo_engine_block_t *block, bool as_output,
    nmo_guid_t type, const char *name);
/** Set the enabled flag on an output parameter without changing its destinations. */
NMO_API void nmo_engine_block_enable_output_parameter(nmo_engine_block_t *block, int pos, bool enabled);

typedef struct nmo_engine_block_output_parameter {
    nmo_guid_t type;
    const char *name;
} nmo_engine_block_output_parameter_t;

/**
 * Append the new ports before removing the requested leading ports.
 * If an append fails, discard the new ports and keep the old links.
 */
NMO_API bool nmo_engine_block_replace_ports(nmo_engine_block_t *block,
    const char *const *inputs, uint32_t new_inputs, uint32_t old_inputs,
    const char *const *outputs, uint32_t new_outputs, uint32_t old_outputs,
    const nmo_engine_block_output_parameter_t *parameters, uint32_t new_parameters,
    uint32_t old_parameters);
/** Append an input and output together. Discard the new input if the output cannot be appended. */
NMO_API bool nmo_engine_block_append_io_pair(nmo_engine_block_t *block, const char *input,
    const char *output);
/** Remove and destroy the ports at the given input and output positions, when present. */
NMO_API void nmo_engine_block_remove_io_pair(nmo_engine_block_t *block, uint32_t input,
    uint32_t output);
/** If the input exists, adapt the output's type and name when its type differs.
 * Append a matching output when the slot is absent. */
NMO_API bool nmo_engine_block_match_output_parameter(nmo_engine_block_t *block, int output, int input);
/** Keep the leading inputs and stage a new unbound parameter tail before removing the old tail. */
NMO_API bool nmo_engine_block_replace_input_tail(nmo_engine_block_t *block, uint32_t prefix, uint32_t count,
    nmo_guid_t (*describe)(uint32_t position, char *name, size_t size, const void *data), const void *data);
/** Rename leading inputs and their real sources together. Intermediate shared inputs keep their names. */
NMO_API bool nmo_engine_block_rename_input_sources(nmo_engine_block_t *block, uint32_t count,
    const char *const *names);
/** Bytes output parameter `pos` holds now (CKParameter::GetDataSize); 0 when there is none. */
NMO_API size_t nmo_engine_block_output_parameter_size(const nmo_engine_block_t *block, int pos);

/**
 * Copy the value input `pos` reads into `buffer`, at most `size` bytes,
 * running the operation its source is the output of. NMO_ERR_NOT_FOUND
 * when the input does not exist or reads nothing; `buffer` is unchanged then.
 */
NMO_API nmo_status_t nmo_engine_block_get_input_value(nmo_engine_block_t *block,
                                                      int pos,
                                                      void *buffer,
                                                      size_t size);
/** Copy a run of directly bound input values into caller-owned scratch space.
 * No operations or callbacks run. On false discard the scratch contents and
 * read the inputs individually in their original order. Width is 4 or 16. */
NMO_API bool nmo_engine_block_try_read_inputs(const nmo_engine_block_t *block, uint32_t first,
                                              uint32_t count, size_t width, void *scratch);
/** Decode a value from the indicated input and local positions (bit 0 is
 * position zero). The decoder must initialize all result bytes and depend
 * only on those parameter values. It must have no other effects or retain
 * pointers. When all sources are plain storage the VM may reuse a previous
 * result. Computed inputs always run through the decoder in demand order. */
typedef void (*nmo_engine_block_decode_fn)(nmo_engine_block_t *block, void *result);
NMO_API void nmo_engine_block_decode_parameters(nmo_engine_block_t *block, uint64_t inputs,
    uint64_t locals, nmo_engine_block_decode_fn decode, void *result, size_t size);
/** As above, but require plain sources and a non-computed target. On
 * failure no decoder runs and the caller must preserve demand order. */
NMO_API bool nmo_engine_block_try_decode_parameters(nmo_engine_block_t *block, uint64_t inputs,
    uint64_t locals, nmo_engine_block_decode_fn decode, void *result, size_t size);
/** Copy a still-valid plain parameter decode only when all control inputs
 * are idle. Never runs the decoder, an operation or a target callback. */
NMO_API bool nmo_engine_block_resume_parameters(const nmo_engine_block_t *block, uint64_t inputs,
    uint64_t locals, nmo_engine_block_decode_fn decode, void *result, size_t size);
/** The bytes input `pos` reads (GetInputParameterReadDataPtr); NULL if none. */
NMO_API const void *nmo_engine_block_input_data(nmo_engine_block_t *block,
                                                int pos,
                                                size_t *out_size);
/** Resolve an input's real source without running its operation. */
NMO_API nmo_object_id_t nmo_engine_block_input_source(nmo_engine_block_t *block, int pos);
/** Write to an input's real source and publish its value without evaluating the source first. */
NMO_API nmo_status_t nmo_engine_block_set_input_source_value(nmo_engine_block_t *block, int pos,
    const void *value, size_t size);
/** Evaluate an input and return the ID of its real source, or 0 if unconnected. */
NMO_API nmo_object_id_t nmo_engine_block_read_input_source(nmo_engine_block_t *block, int pos);
/**
 * CK2dCurve::GetY: the y of a 2D curve parameter value (the bytes
 * nmo_engine_block_input_data() gives for one) at `x`, both in [0, 1].
 * 0 when the bytes hold no curve.
 */
NMO_API float nmo_engine_curve_y(const void *curve, size_t size, float x);
/** Sample the stored curve without reevaluation. With no live value, return x. */
NMO_API float nmo_engine_parameter_curve_y(const nmo_engine_t *engine,
                                            nmo_object_id_t parameter, float x);
/**
 * GetStringValue of the parameter input `pos` reads: its value as text, as
 * CK2's string function for its type writes it ("%d", "%g", "0:20" angles,
 * "x,y,z" vectors, enum names, object names...). Copies at most `size` bytes
 * with the terminator; returns the size the whole text needs, 0 for none.
 */
NMO_API size_t nmo_engine_block_input_text(nmo_engine_block_t *block,
                                           int pos,
                                           char *buffer,
                                           size_t size);
/** Evaluate an input once and format its value. Free the result with the same allocator. */
NMO_API char *nmo_engine_block_format_input(nmo_engine_block_t *block, int pos,
    nmo_allocator_t *allocator);
/** Demand the input, then format it using the given local. Free with nmo_free(nmo_engine_host_allocator(...), ...). */
NMO_API char *nmo_engine_block_format_input_local(nmo_engine_block_t *block, int pos, int format_local);
/** Replace the prefix of an output's string storage and publish it without shrinking the buffer. */
NMO_API nmo_status_t nmo_engine_block_write_string_slice(nmo_engine_block_t *block, int output,
    const char *text, size_t length);
/** Reverse the input's real string source in place after updating it, without publication. */
NMO_API void nmo_engine_block_reverse_input_string(nmo_engine_block_t *block, int input);
/** SetStringValue of output `pos`: its value read from text, as CK2 reads it. */
NMO_API nmo_status_t nmo_engine_block_set_output_text(nmo_engine_block_t *block,
                                                      int pos,
                                                      const char *text);

NMO_API nmo_status_t nmo_engine_block_get_output_value(const nmo_engine_block_t *block,
                                                       int pos,
                                                       void *buffer,
                                                       size_t size);
/** Borrow the bytes currently stored in an output, up to its next write. */
NMO_API const void *nmo_engine_block_output_data(const nmo_engine_block_t *block, int pos, size_t *size);
/** Clear an output's stored data and notify its destinations. */
NMO_API nmo_status_t nmo_engine_block_clear_output(nmo_engine_block_t *block, int pos);
/** Write output `pos`; the parameters it is connected to receive the value. */
NMO_API nmo_status_t nmo_engine_block_set_output_value(nmo_engine_block_t *block,
                                                       int pos,
                                                       const void *data,
                                                       size_t size);
/** Copy what input `in_pos` reads into output `out_pos` (CKParameter::CopyValue). */
NMO_API nmo_status_t nmo_engine_block_copy_input_to_output(nmo_engine_block_t *block,
                                                           int in_pos,
                                                           int out_pos);

/** Whether a local is exposed as a behavior setting (CK_PARAMETEROUT_SETTINGS). */
NMO_API bool nmo_engine_block_local_is_setting(const nmo_engine_block_t *block, int pos);
NMO_API void nmo_engine_block_set_local_setting(nmo_engine_block_t *block, int pos, bool setting);
NMO_API nmo_status_t nmo_engine_block_get_local_value(const nmo_engine_block_t *block,
                                                      int pos,
                                                      void *buffer,
                                                      size_t size);
/** The object ID of a local parameter, or zero if it does not exist. */
NMO_API nmo_object_id_t nmo_engine_block_local_parameter_id(const nmo_engine_block_t *block, int pos);
/** Evaluate the source once, then read its structure fields in index order.
 * A null type accepts any source type. Missing fields leave their output words unchanged. */
NMO_API void nmo_engine_block_read_input_fields(nmo_engine_block_t *block, int pos, nmo_guid_t type,
                                              int32_t *fields, uint32_t count);
/** Checked variant. A missing input or value returns NMO_ERR_NOT_FOUND.
 * A mismatched type or invalid serialized tuple returns an error. */
NMO_API nmo_status_t nmo_engine_block_read_input_fields_checked(
    nmo_engine_block_t *block, int pos, nmo_guid_t type, int32_t *fields, uint32_t count);
/** Read the stored Local without triggering a source operation or publication.
 * The returned bytes are borrowed until the block next writes that Local. */
NMO_API const void *nmo_engine_block_local_data(const nmo_engine_block_t *block, int pos,
                                               size_t *size, nmo_guid_t *type);
/** Replace bytes in the stored Local without source evaluation or publication. The source may overlap it.
 * This is for a block's opaque cached state, not observable output data. */
NMO_API nmo_status_t nmo_engine_block_set_local_bytes(nmo_engine_block_t *block, int pos,
                                                      size_t offset, const void *data,
                                                      size_t size);
/** Clear the stored local value at the given index. */
NMO_API nmo_status_t nmo_engine_block_clear_local(nmo_engine_block_t *block, int pos);
NMO_API nmo_status_t nmo_engine_block_set_local_value(nmo_engine_block_t *block,
                                                      int pos,
                                                      const void *data,
                                                      size_t size);

/** The object input `pos` holds (GetInputParameterObject); 0 when none. */
NMO_API nmo_object_id_t nmo_engine_block_get_input_object(nmo_engine_block_t *block, int pos);
/**
 * The object the block acts on (CKBehavior::GetTarget): what its target
 * parameter holds, or the owner when it has none.
 */
NMO_API nmo_object_id_t nmo_engine_block_target(nmo_engine_block_t *block);
/** Read a live entity's position; `reference_id` 0 means world space. */
NMO_API nmo_status_t nmo_engine_block_entity_position(nmo_engine_block_t *block,
                                                      nmo_object_id_t entity_id,
                                                      nmo_object_id_t reference_id,
                                                      float out_position[3]);
/** Convert a point from a live entity's space to world space. */
NMO_API nmo_status_t nmo_engine_block_entity_point_to_world(nmo_engine_block_t *block,
                                                            nmo_object_id_t entity_id,
                                                            const float point[3],
                                                            float out_position[3]);
/** Read a live entity's quaternion; `reference_id` 0 means world space. */
NMO_API nmo_status_t nmo_engine_block_entity_quaternion(nmo_engine_block_t *block,
                                                        nmo_object_id_t entity_id,
                                                        nmo_object_id_t reference_id,
                                                        nmo_quaternion_t *out_quaternion);
/** Read a live entity's local or world axis lengths. */
NMO_API nmo_status_t nmo_engine_block_entity_scale(nmo_engine_block_t *block,
                                                   nmo_object_id_t entity_id,
                                                   bool local_space,
                                                   float out_scale[3]);
/** Move a live entity in `reference_id` space; 0 means world space. */
NMO_API nmo_status_t nmo_engine_block_set_entity_position(nmo_engine_block_t *block,
                                                          nmo_object_id_t entity_id,
                                                          nmo_object_id_t reference_id,
                                                          const float position[3],
                                                          bool keep_children);
/** Translate a live entity by a vector in `reference_id` space; 0 means world space. */
NMO_API nmo_status_t nmo_engine_block_translate_entity(nmo_engine_block_t *block,
                                                       nmo_object_id_t entity_id,
                                                       nmo_object_id_t reference_id,
                                                       const float vector[3],
                                                       bool keep_children);
/** Apply a quaternion in `reference_id` space, optionally preserving local scale. */
NMO_API nmo_status_t nmo_engine_block_set_entity_quaternion(nmo_engine_block_t *block,
                                                            nmo_object_id_t entity_id,
                                                            nmo_object_id_t reference_id,
                                                            const nmo_quaternion_t *quaternion,
                                                            bool keep_children,
                                                            bool keep_scale);
/** Set a live entity's local or world axis lengths. */
NMO_API nmo_status_t nmo_engine_block_set_entity_scale(nmo_engine_block_t *block,
                                                       nmo_object_id_t entity_id,
                                                       const float scale[3],
                                                       bool keep_children,
                                                       bool local_space);
/**
 * Set a live entity's matrix from a block. When `local_space` is true the
 * matrix is relative to its parent. When `keep_children` is true the
 * descendants keep their world poses. This write does not notify the
 * observer for direct host writes.
 */
NMO_API nmo_status_t nmo_engine_block_set_entity_matrix(nmo_engine_block_t *block,
                                                        nmo_object_id_t entity_id,
                                                        const float matrix[16],
                                                        bool keep_children,
                                                        bool local_space);
/** Reparent a live entity without moving it in world space. A missing parent detaches it. */
NMO_API nmo_status_t nmo_engine_block_set_entity_parent(nmo_engine_block_t *block,
    nmo_object_id_t entity, nmo_object_id_t parent);
/** Multiply an entity's local scale by the three factors. */
NMO_API nmo_status_t nmo_engine_block_scale_entity(nmo_engine_block_t *block,
    nmo_object_id_t entity, const nmo_vector_t *factors, bool keep_children);
/** Rotate an entity about an axis in the reference entity's space. */
NMO_API nmo_status_t nmo_engine_block_rotate_entity(nmo_engine_block_t *block,
    nmo_object_id_t entity, nmo_object_id_t reference, const nmo_vector_t *axis,
    float angle, bool keep_children);
/** Read the normalized world axes, in right, up, direction order. */
NMO_API nmo_status_t nmo_engine_block_entity_orientation(nmo_engine_block_t *block,
    nmo_object_id_t entity, nmo_vector_t axes[3]);
/** Set the axes in reference space, in right, up, direction order, preserving world scale. */
NMO_API nmo_status_t nmo_engine_block_set_entity_orientation(nmo_engine_block_t *block,
    nmo_object_id_t entity, nmo_object_id_t reference, const nmo_vector_t axes[3],
    bool keep_children);
/** Set direction and up in reference space. Derive the right axis in world space. */
NMO_API nmo_status_t nmo_engine_block_set_entity_direction_up(nmo_engine_block_t *block,
    nmo_object_id_t entity, nmo_object_id_t reference, const nmo_vector_t *direction,
    const nmo_vector_t *up, bool keep_children);
/** Point the entity's forward axis toward a point in reference space. */
NMO_API nmo_status_t nmo_engine_block_look_at(nmo_engine_block_t *block,
    nmo_object_id_t entity, nmo_object_id_t reference, const nmo_vector_t *point,
    bool keep_children);
/** Apply a quaternion using native conversion, including zero and nonfinite inputs. */
NMO_API nmo_status_t nmo_engine_block_set_entity_quaternion_unchecked(nmo_engine_block_t *block,
    nmo_object_id_t entity, nmo_object_id_t reference, const nmo_quaternion_t *quaternion,
    bool keep_children, bool keep_scale);

/* ---- Messages ---- */

/**
 * Wait for message `type` to reach `object`; on arrival output `output_pos`
 * activates (CKMessageManager::RegisterWait). The block waits for messages
 * (CKBEHAVIOR_WAITSFORMESSAGE), which keeps its graph active.
 */
NMO_API nmo_status_t nmo_engine_block_register_wait(nmo_engine_block_t *block,
                                                    int32_t type,
                                                    int output_pos,
                                                    nmo_object_id_t object);
/** Stop waiting for `type` on `output_pos`, or on every output for -1. */
NMO_API void nmo_engine_block_unregister_wait(nmo_engine_block_t *block,
                                              int32_t type,
                                              int output_pos);
/** Arm one message wait with a nonzero ticket unique to this block.
 * The first match consumes the wait at manager PostProcess. A ready ticket
 * wakes the block and is taken in delivery order, without an output pulse. */
NMO_API nmo_status_t nmo_engine_block_arm_message(nmo_engine_block_t *block, int32_t type,
                                                   nmo_object_id_t object, uint64_t ticket);
NMO_API uint64_t nmo_engine_block_take_message(nmo_engine_block_t *block);
/** Drop one ticket, even if the manager has already delivered it. */
NMO_API void nmo_engine_block_cancel_message(nmo_engine_block_t *block, uint64_t ticket);
/** Drop this block's ticketed waits, including delivered tickets. */
NMO_API void nmo_engine_block_clear_messages(nmo_engine_block_t *block);
NMO_API nmo_status_t nmo_engine_block_send_message(nmo_engine_block_t *block,
                                                   int32_t type,
                                                   nmo_object_id_t recipient,
                                                   nmo_object_id_t sender);
NMO_API nmo_status_t nmo_engine_block_broadcast_message(nmo_engine_block_t *block,
                                                        int32_t type,
                                                        nmo_class_id_t class_id,
                                                        nmo_object_id_t sender);
/** Send a message and attach the real source of each input without evaluating it. */
NMO_API nmo_status_t nmo_engine_block_send_message_inputs(nmo_engine_block_t *block, int32_t type,
    nmo_engine_message_route_t route, uint32_t recipient, nmo_object_id_t sender, int first_input);
/** Retain a matching received message across output writes. The caller releases it. */
NMO_API nmo_engine_message_t *nmo_engine_block_retain_received_message(const nmo_engine_block_t *block,
    nmo_object_id_t receiver, int position, int32_t type, nmo_object_id_t *sender);
NMO_API void nmo_engine_block_copy_message_parameter(nmo_engine_block_t *block, int output,
    nmo_engine_message_t *message, size_t position);
/** Count `object` as waiting for messages, or stop (CKBeObject::SetAsWaitingForMessages). */
NMO_API void nmo_engine_block_set_waiting_for_messages(nmo_engine_block_t *block,
                                                       nmo_object_id_t object,
                                                       bool waiting);
/** Messages `object` received in the last delivery. */
NMO_API int nmo_engine_block_last_frame_message_count(const nmo_engine_block_t *block,
                                                      nmo_object_id_t object);
/** Type of the `pos`th of them; -1 when there is none. */
NMO_API int32_t nmo_engine_block_last_frame_message_type(const nmo_engine_block_t *block,
                                                         nmo_object_id_t object,
                                                         int pos);

/** Publish the arrival count, then check in the target at the rendezvous. */
NMO_API nmo_status_t nmo_engine_block_rendezvous(nmo_engine_block_t *block, nmo_object_id_t rendezvous,
    nmo_object_id_t target, int count_output, bool *passed);

/** Copy an input's real source to another input's direct source of the same compatible type. */
NMO_API void nmo_engine_block_write_back(nmo_engine_block_t *block, int destination, int source);
NMO_API bool nmo_engine_replace_named_input_sources(nmo_engine_t *engine, nmo_object_id_t from_graph,
    const char *from_name, nmo_object_id_t to_graph, const char *to_name);

/** Interpolate the orientation of the chosen signed axis, preserving the entity's scale. */
NMO_API nmo_vector_t nmo_engine_block_orient_entity(nmo_engine_block_t *block, nmo_object_id_t entity,
    nmo_vector_t direction, int32_t axis, float roll, nmo_vector_t up, float speed, bool keep_children);
/** Transform a point from an entity's space to world space, or the inverse. */
NMO_API void nmo_engine_entity_transform_point(nmo_engine_t *engine, nmo_object_id_t entity,
    const nmo_vector_t *point, bool inverse, nmo_vector_t *out);
NMO_API float nmo_engine_entity_radius(nmo_engine_t *engine, nmo_object_id_t entity);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_BLOCK_H */
