/**
 * @file nmo_engine.h
 * @brief Behavior engine: runs the behavior graphs of a document frame by frame.
 */

#ifndef NMO_ENGINE_H
#define NMO_ENGINE_H

#include "nmo_types.h"
#include "core/nmo_allocator.h"
#include "core/nmo_error.h"
#include "core/nmo_guid.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NMO_ENGINE_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_ENGINE_API_TIER NMO_API_TIER_ADVANCED_C

/*
 * The engine executes behavior graphs the way the Virtools behavior manager
 * does (CKBehaviorManager::Execute, CKBehavior::Execute): scripts of the
 * objects in the behavior manager's list run in priority order, a graph pops
 * its active sub-behaviors from an iteration stack ordered by priority,
 * immediate links push their targets onto that stack in the same frame,
 * delayed links count down at the end of each frame of their graph, and a
 * graph stops after the behavior manager's iteration limit.
 *
 * The engine copies what it needs from the document when it is created and
 * never changes the document: behavior flags, IO activations, link delays
 * and parameter values are engine state. Parameter values are the bytes the
 * file holds (an object parameter holds the object id); an input reads its
 * real source, and reading a parameter operation's output runs the
 * operation first.
 *
 * Building blocks run C functions registered by prototype GUID (see
 * engine/sdk/nmo_engine_block.h). The engine registers none itself: a block pack
 * registers the blocks of its DLLs, with the managers they keep, as a DLL
 * would (bb/nmo_bb_virtools.h for the stock ones, bb/nmo_bb_physics.h,
 * bb/nmo_bb_terratools.h). A building block without a function follows
 * nmo_engine_options_t.unknown_block.
 *
 * Messages work as the message manager's do: a message sent during a frame
 * is delivered at the end of that frame (CKMessageManager::PostProcess). A
 * behavior waiting for it gets its output activated, which its graph acts on
 * in the next frame, and the objects waiting for messages hold it as a last
 * frame message until the next delivery. A message type is the index of the
 * message in the file's message list.
 *
 * Data arrays (CKDataArray) are copied too: blocks read and change the
 * engine's copy of each array, never the document's.
 *
 * Times are in milliseconds, as CKBehaviorContext::DeltaTime is.
 * Engine calls belong to the thread that created the engine, including destruction.
 * Lifecycle (nmo_engine_start(), _step(), _reset(), _destroy()), checkpoint
 * (nmo_engine_checkpoint_*()), nmo_engine_set_monotonic_clock(), and
 * nmo_engine_set_trace() enforce owner-thread affinity directly; query and
 * state-mutation helpers require the caller to stay on the owner thread.
 */

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nmo_context nmo_context_t;
typedef struct nmo_document nmo_document_t;
typedef struct nmo_script_model nmo_script_model_t;
typedef struct nmo_script_node nmo_script_node_t;
typedef struct nmo_engine nmo_engine_t;

/* CK_BEHAVIOR_RETURN: what a building block function returns. */
#define NMO_ENGINE_BR_OK 0
#define NMO_ENGINE_BR_ACTIVATENEXTFRAME 1
#define NMO_ENGINE_BR_INFINITELOOP 8
#define NMO_ENGINE_BR_BREAK 10
#define NMO_ENGINE_BR_GENERICERROR 0xA000
#define NMO_ENGINE_BR_BEHAVIORERROR 0xA002
#define NMO_ENGINE_BR_OWNERERROR 0xA004
#define NMO_ENGINE_BR_PARAMETERERROR 0xA008

/* The behavior manager's default iteration limit (CKBEHAVIOR_MAXITERATION). */
#define NMO_ENGINE_DEFAULT_MAX_ITERATIONS 8000

/* What a building block that has no function does when it executes. */
typedef enum nmo_engine_unknown_block {
    /* Deactivate it without activating an output (it is reported). */
    NMO_ENGINE_UNKNOWN_BLOCK_STOP = 0,
    /* Deactivate its inputs and activate its first output, to follow the flow past it. */
    NMO_ENGINE_UNKNOWN_BLOCK_PASS,
} nmo_engine_unknown_block_t;

/* Failures that stop execution; combine them in nmo_engine_options_t.fail_on. */
#define NMO_ENGINE_FAIL_UNKNOWN_BLOCK (1u << 0)
#define NMO_ENGINE_FAIL_BLOCK_ERROR (1u << 1)
#define NMO_ENGINE_FAIL_OPERATION_ERROR (1u << 2)
#define NMO_ENGINE_FAIL_INFINITE_LOOP (1u << 3)
#define NMO_ENGINE_FAIL_ALL (NMO_ENGINE_FAIL_UNKNOWN_BLOCK | NMO_ENGINE_FAIL_BLOCK_ERROR | \
                             NMO_ENGINE_FAIL_OPERATION_ERROR | NMO_ENGINE_FAIL_INFINITE_LOOP)

/* How the engine keeps a file it loads: one nmo_engine_load or Object Load reads, or a module
   cache shares. A zeroed struct gives the defaults. */
typedef struct nmo_engine_file_options {
    /* The size of the document arena's blocks; 0: 16 KiB, so a small file does not take a full
       block of the document default (1 MiB) */
    size_t arena_block_size;
    /* Keep the chunks the file's objects were loaded from. The engine reads only the states
       decoded from them and never saves a file it loads, so by default the load frees them
       (NMO_LOAD_DISCARD_CHUNKS) */
    bool keep_chunks;
} nmo_engine_file_options_t;

typedef struct nmo_engine_options {
    size_t struct_size;
    /* Positive values override the file's BehaviorManager budget. 0 selects
       the saved budget (8000 initially when no record is present). */
    int32_t max_iterations;
    nmo_engine_unknown_block_t unknown_block;
    /* Seed of the engine's random numbers (Random, Random Switch, ...). */
    uint32_t random_seed;
    /* NMO_ENGINE_FAIL_* flags; 0 keeps reporting failures through the trace only.
       A block error is any return except OK, ACTIVATENEXTFRAME or INFINITELOOP
       (which has its own flag). The first selected failure stops subsequent
       behaviors and frame post-processing. The current C block finishes its
       call; changes already made are not rolled back. */
    uint64_t fail_on;
    /* How the engine keeps the files it loads; zeroed: the defaults */
    nmo_engine_file_options_t files;
    uint32_t exec_flags;
} nmo_engine_options_t;

#define NMO_ENGINE_EXEC_SKIP_COUNTERS 0x01u
#define NMO_ENGINE_EXEC_DISABLE_VM    0x02u
#define NMO_ENGINE_EXEC_VERIFY_VM     0x04u
/* Permit control-event tracing inside the VM. The callback must be
 * read-only and non-reentrant. Detailed parameter tracing, profiling
 * and DISABLE_VM still select the ordinary executor. */
#define NMO_ENGINE_EXEC_TRACE_VM      0x08u

NMO_API nmo_engine_options_t nmo_engine_options_default(void);

/* Which scripts nmo_engine_start() activates. */
typedef enum nmo_engine_start_mode {
    /* The scripts whose scene activity flags say "activate at start". */
    NMO_ENGINE_START_SCENE_DEFAULT = 0,
    /* Every script, reset. */
    NMO_ENGINE_START_ALL,
    /* None, though every script is reset; the caller activates scripts with
       nmo_engine_activate_script(). */
    NMO_ENGINE_START_NONE,
} nmo_engine_start_mode_t;

/**
 * Create an engine for the document. The engine borrows the document, which
 * must outlive it and its checkpoints and must not change while it runs; the
 * engine never changes it (what a run changes is in the engine's world).
 * Register the block packs before the engine starts.
 */
NMO_API nmo_status_t nmo_engine_create(nmo_document_t *document,
                                       const nmo_engine_options_t *options,
                                       nmo_engine_t **out_engine);
/** A destroy request during an engine callback stops execution and ends the
 * managers when the active operation unwinds. The owner retains the engine
 * handle and calls destroy after returning from that operation to free it. */
NMO_API void nmo_engine_destroy(nmo_engine_t *engine);

/** The borrowed allocator of the engine's context, for attached providers. */
NMO_API nmo_allocator_t *nmo_engine_get_allocator(const nmo_engine_t *engine);

/** The script model the engine was built from (labels, names, topology). */
NMO_API const nmo_script_model_t *nmo_engine_script_model(const nmo_engine_t *engine);

/**
 * Prepare to run: send the load and reset messages to every building block
 * (CKM_BEHAVIORLOAD picks a block's function by version), then reset every
 * script and activate the ones `mode` says, as a level launch does.
 * Building block functions must be registered before this. A second call is
 * NMO_ERR_INVALID_STATE.
 */
NMO_API nmo_status_t nmo_engine_start(nmo_engine_t *engine, nmo_engine_start_mode_t mode);

typedef nmo_status_t (*nmo_engine_save_stage_fn)(const nmo_engine_t *engine, void *user);

typedef struct nmo_engine_save_callbacks {
    nmo_engine_save_stage_fn prepare; /* Optional. Validate or open the destination. */
    nmo_engine_save_stage_fn capture_objects; /* Capture current values while PRESAVE effects are live. */
    nmo_engine_save_stage_fn write; /* Publish after Behavior POSTSAVE and manager records. */
    void *user;
} nmo_engine_save_callbacks_t;

/** Run the save lifecycle on a started engine using the caller's serializer.
 * The capture stage must make its own copy of any needed state. */
NMO_API nmo_status_t nmo_engine_save(nmo_engine_t *engine, const nmo_engine_save_callbacks_t *callbacks);

/** Pause/resume an already started engine. Transitions notify behavior callbacks;
 * repeated calls do not notify again. Paused step calls leave frame state intact. */
NMO_API nmo_status_t nmo_engine_pause(nmo_engine_t *engine);
NMO_API nmo_status_t nmo_engine_play(nmo_engine_t *engine);
NMO_API bool nmo_engine_is_playing(const nmo_engine_t *engine);
/** Reset a started engine with a loaded level scene and leave it paused.
 * Restores scene initial values and resets the managers and objects modeled
 * by the engine. The next play reactivates that level's scripts.
 * A started engine without a level scene returns NMO_ERR_NOT_SUPPORTED. */
NMO_API nmo_status_t nmo_engine_reset(nmo_engine_t *engine);

/**
 * Activate or deactivate script `script_id` from the next frame on, as
 * CKScene::ActivateScript does; a reset clears its graph and activates its
 * first input. NMO_ERR_NOT_FOUND when it is not a script.
 */
NMO_API nmo_status_t nmo_engine_activate_script(nmo_engine_t *engine,
                                                nmo_object_id_t script_id,
                                                bool active,
                                                bool reset);
/** Activate all of the object's scripts in their current order. */
NMO_API void nmo_engine_activate_object_scripts(nmo_engine_t *engine, nmo_object_id_t object, bool reset);
/** Attach a copied script to an owner, including scene and callback updates. */
NMO_API void nmo_engine_attach_copied_script(nmo_engine_t *engine, nmo_object_id_t copy,
                                            nmo_object_id_t owner);

/**
 * Activate or deactivate a behavioral object in the scene, as
 * CKScene::Activate and DeActivate do for one: an inactive object's scripts
 * do not run (they keep whether they are active), and activating it brings
 * them back from the next frame on. Objects start active unless their
 * activity flags say otherwise.
 */
NMO_API nmo_status_t nmo_engine_activate_object(nmo_engine_t *engine,
                                                nmo_object_id_t object_id,
                                                bool active);
/** As above, additionally restoring the scene initial condition on an inactive
 * to active transition when reset and the descriptor's START_RESET are set. */
NMO_API nmo_status_t nmo_engine_activate_object_ex(nmo_engine_t *engine,
    nmo_object_id_t object_id, bool active, bool reset);
NMO_API bool nmo_engine_object_is_active(const nmo_engine_t *engine, nmo_object_id_t object_id);

/* ---- Loading files ----
 *
 * CKContext::Load into the running engine (Object Load). The engine opens no
 * file by itself: the host's resolver turns the name a document gives
 * ("3D Entities\MenuLevel.nmo") into a path to load, or refuses it. A loaded
 * file's objects get engine IDs of their own, after the IDs in use; its
 * message and attribute types join the engine's by name.
 */

/**
 * Load the file `name` names. With `add_to_level`, its objects are added to
 * the level as Object Load adds them: each behavioral object, and each of its
 * scripts, activates or deactivates as its saved activity flags say (an
 * object without them stays inactive). `out_file` (optional) is the loaded
 * file, for nmo_engine_loaded_object(). NMO_ERR_NOT_SUPPORTED without a
 * resolver, NMO_ERR_FILE_NOT_FOUND when it refuses the name.
 */
NMO_API nmo_status_t nmo_engine_load(nmo_engine_t *engine,
                                     const char *name,
                                     bool add_to_level,
                                     int32_t *out_file);
/** Load a file's Level into the active Level as an additional Scene (CKLevel::Merge asScene). */
NMO_API nmo_status_t nmo_engine_load_level_as_scene(nmo_engine_t *engine,
                                                    const char *name, int32_t *out_file);
/** The name a loaded file was loaded by; NULL for the engine's own document. */
NMO_API const char *nmo_engine_loaded_file_name(const nmo_engine_t *engine, int32_t file);
/** The objects of a loaded file, in the file's order, by engine ID: those it loaded, including
    any destroyed or discarded since (nmo_world_has() says which are still there). */
NMO_API int32_t nmo_engine_loaded_object_count(const nmo_engine_t *engine, int32_t file);
NMO_API nmo_object_id_t nmo_engine_loaded_object(const nmo_engine_t *engine,
                                                 int32_t file,
                                                 int32_t index);
/** The name of an object of any file the engine runs; NULL when it has none. */
NMO_API const char *nmo_engine_object_name(const nmo_engine_t *engine, nmo_object_id_t id);
/**
 * The first object named `name` of class `class_id` (or a subclass; 0 for
 * any) that is not destroyed, in the order the files were loaded
 * (CKContext::GetObjectByNameAndClass); 0 when there is none.
 */
NMO_API nmo_object_id_t nmo_engine_object_named(const nmo_engine_t *engine, const char *name,
                                                nmo_class_id_t class_id);
/**
 * The script model node of behavior `id` in whichever file the engine runs
 * it from (the node's own `id` is the file's); NULL when it is none.
 */
NMO_API const nmo_script_node_t *nmo_engine_script_node(const nmo_engine_t *engine,
                                                        nmo_object_id_t id);
/**
 * A label for `id` as nmo_script_model_label() makes one ("Name#id"), with
 * the engine ID; returns its length, writing at most `buffer_size` bytes.
 */
NMO_API size_t nmo_engine_label(const nmo_engine_t *engine,
                                nmo_object_id_t id,
                                char *buffer,
                                size_t buffer_size);
/** The scripts of every file the engine runs, in engine order. */
NMO_API int32_t nmo_engine_script_count(const nmo_engine_t *engine);
NMO_API nmo_object_id_t nmo_engine_script_id(const nmo_engine_t *engine, int32_t index);
/** CK_CLASSID of an object of any file the engine runs; 0 when there is none. */
NMO_API int32_t nmo_engine_object_class(const nmo_engine_t *engine, nmo_object_id_t id);
/** True only when `id` is live and its class is `base` or derives from it. */
NMO_API bool nmo_engine_object_is_derived_from(const nmo_engine_t *engine,
                                               nmo_object_id_t id,
                                               nmo_class_id_t base);
/** True when `type` is `base` or derives from it in this engine's type registry. */
NMO_API bool nmo_engine_parameter_type_is_derived_from(const nmo_engine_t *engine,
                                                       nmo_guid_t type,
                                                       nmo_guid_t base);
/**
 * CKContext::DestroyObjects for the engine: a destroyed behavioral object
 * leaves the behavior manager for good and its scripts stop; a destroyed
 * script stops.
 */
NMO_API void nmo_engine_destroy_object(nmo_engine_t *engine, nmo_object_id_t id);

/**
 * Run one frame of finite, nonnegative `delta_ms` milliseconds. A failure
 * selected by `fail_on` returns NMO_ERR_VALIDATION_FAILED and is available through nmo_engine_failure().
 * The failed frame counts toward frame/time; later steps return the same error
 * without advancing. Create another engine to run again after a failure.
 */
NMO_API nmo_status_t nmo_engine_step(nmo_engine_t *engine, float delta_ms);

/** Step from raw elapsed milliseconds, applying the Time Manager's limits and scale to Behavior time. */
NMO_API nmo_status_t nmo_engine_step_elapsed(nmo_engine_t *engine, float elapsed_ms);

NMO_API uint64_t nmo_engine_frame(const nmo_engine_t *engine);

/** CKTimeManager's settings, as Time Settings leaves them (CK's defaults before). */
typedef struct nmo_engine_time_settings {
    uint32_t limit_options;    /* CK_FRAMERATE_LIMITS: frames 0x10 synchronized to the screen,
                                  0x20 free, 0x40 limited; behaviors 0x1 with the frames,
                                  0x4 limited */
    float frame_rate_limit;    /* frames a second, when limited */
    float behavior_rate_limit; /* behavior frames a second, when limited */
    float time_scale;
    float min_delta, max_delta; /* ms */
} nmo_engine_time_settings_t;

NMO_API void nmo_engine_time_settings(const nmo_engine_t *engine,
                                      nmo_engine_time_settings_t *out_settings);
/**
 * CKTimeManager::PreProcess: the frame time a host steps by after
 * `elapsed_ms` of real time: kept within the minimum and maximum, then scaled.
 */
NMO_API float nmo_engine_frame_delta(const nmo_engine_t *engine, float elapsed_ms);
/** Absolute Behavior time in milliseconds, advanced at Time Manager PreProcess. */
NMO_API double nmo_engine_time(const nmo_engine_t *engine);

/** CKBEHAVIOR_* flags of a behavior now; 0 when the engine does not hold it. */
NMO_API uint32_t nmo_engine_behavior_flags(const nmo_engine_t *engine, nmo_object_id_t behavior_id);
/** Check whether the behavior has a runtime node. */
NMO_API bool nmo_engine_behavior_exists(const nmo_engine_t *engine, nmo_object_id_t behavior);
/** Return the enclosing graph, or 0 for a root behavior or missing node. */
NMO_API nmo_object_id_t nmo_engine_behavior_parent(const nmo_engine_t *engine, nmo_object_id_t behavior);
/** Find one direct child by name and port counts (-1 ignores a count). Ambiguous matches return 0. */
NMO_API nmo_object_id_t nmo_engine_behavior_child(const nmo_engine_t *engine, nmo_object_id_t graph,
                                                  const char *name, int32_t inputs, int32_t outputs);
/** Activate a runtime input and its behavior between frames. */
NMO_API bool nmo_engine_behavior_activate_input(nmo_engine_t *engine, nmo_object_id_t behavior,
                                               uint32_t input);
/** Disconnect the behavior and deactivate it without editing the document. */
NMO_API bool nmo_engine_behavior_disconnect(nmo_engine_t *engine, nmo_object_id_t behavior);
/** Find the first direct link between named children. A NULL source matches any source. */
NMO_API nmo_object_id_t nmo_engine_behavior_link(const nmo_engine_t *engine, nmo_object_id_t graph,
                                                 const char *source, const char *target);
/** Point a link at the same input as another link within the same graph. */
NMO_API bool nmo_engine_behavior_redirect_link(nmo_engine_t *engine, nmo_object_id_t link,
                                              nmo_object_id_t destination);
/** Sort active owners by decreasing priority, breaking ties by increasing runtime ID. */
NMO_API void nmo_engine_order_owners_by_id(nmo_engine_t *engine);
/** Return the runtime owner of a behavior, or 0 when absent. */
NMO_API nmo_object_id_t nmo_engine_behavior_owner(const nmo_engine_t *engine, nmo_object_id_t behavior);
/** Reset a behavior for immediate execution, leaving it inactive. */
NMO_API void nmo_engine_reset_behavior_for_call(nmo_engine_t *engine, nmo_object_id_t behavior);
/** Execute a behavior once or until inactive, bounded by the engine's iteration limit. */
NMO_API void nmo_engine_call_behavior(nmo_engine_t *engine, nmo_object_id_t behavior, bool wait);
/**
 * The behavior's path of names from its script: "Script/Graph/Block", a name
 * earlier siblings have too followed by its place among them ("Get Cell(2)").
 * Copies of a script share their paths. Into `buffer` as snprintf() does;
 * returns the length the full path needs, 0 for no such behavior.
 */
NMO_API size_t nmo_engine_behavior_path(const nmo_engine_t *engine, nmo_object_id_t behavior_id,
                                        char *buffer, size_t size);
/** The behavior's input parameter at `index` (from 0); 0 when it has none there. */
NMO_API nmo_object_id_t nmo_engine_behavior_input_parameter(const nmo_engine_t *engine,
                                                            nmo_object_id_t behavior_id,
                                                            uint32_t index);
/** The behavior's output parameter at `index` (from 0), or 0 if absent. */
NMO_API nmo_object_id_t nmo_engine_behavior_output_parameter(const nmo_engine_t *engine,
                                                             nmo_object_id_t behavior_id,
                                                             uint32_t index);
/** The unique other block with this prototype in the same live graph, or 0 if absent or ambiguous. */
NMO_API nmo_object_id_t nmo_engine_behavior_find_sibling(const nmo_engine_t *engine,
                                                         nmo_object_id_t behavior_id,
                                                         nmo_guid_t prototype);
/** The behavior's target parameter (read it with nmo_engine_param_value()); 0 for none. */
NMO_API nmo_object_id_t nmo_engine_behavior_target(const nmo_engine_t *engine,
                                                   nmo_object_id_t behavior_id);
NMO_API bool nmo_engine_behavior_is_active(const nmo_engine_t *engine,
                                           nmo_object_id_t behavior_id);
/**
 * CKBehavior::IsParentScriptActiveInScene: whether the script holding the
 * behavior is active in the level scene (always, for the level's scripts).
 */
NMO_API bool nmo_engine_parent_script_is_active(const nmo_engine_t *engine,
                                                nmo_object_id_t behavior_id);
NMO_API bool nmo_engine_io_is_active(const nmo_engine_t *engine, nmo_object_id_t io_id);
/** Stage or clear a pulse on an existing IO between calls. This does not run
 * the owner, change links or schedule scripts. For a graph call, set a graph
 * input or a child output before nmo_engine_call_behavior(). */
NMO_API nmo_status_t nmo_engine_set_io_active(nmo_engine_t *engine, nmo_object_id_t io_id, bool active);
/** Move one outgoing link within an IO. The graph's own link order is unchanged. */
NMO_API nmo_status_t nmo_engine_move_io_link(nmo_engine_t *engine, nmo_object_id_t io_id,
                                            uint32_t from, uint32_t to);
/** Executions of a behavior since start. */
NMO_API uint64_t nmo_engine_behavior_execution_count(const nmo_engine_t *engine,
                                                     nmo_object_id_t behavior_id);

/**
 * The value parameter `param_id` holds now: its bytes (valid until the next
 * call into the engine) and type. An input returns its real source's value,
 * without running an operation. NMO_ERR_NOT_FOUND when the engine does not
 * hold the parameter or an input reads nothing.
 */
NMO_API nmo_status_t nmo_engine_param_value(const nmo_engine_t *engine,
                                            nmo_object_id_t param_id,
                                            const void **out_data,
                                            size_t *out_size,
                                            nmo_guid_t *out_type);

/**
 * Set the value of a parameter that holds one (not an input), as an output
 * writes it: the parameters it is connected to receive the value too.
 */
NMO_API nmo_status_t nmo_engine_set_param_value(nmo_engine_t *engine,
                                                nmo_object_id_t param_id,
                                                const void *data,
                                                size_t size);

typedef void (*nmo_engine_param_delete_fn)(const nmo_engine_t *engine, nmo_object_id_t parameter,
                                            void *value, size_t size, void *user_data);
typedef void (*nmo_engine_param_copy_fn)(const nmo_engine_t *engine,
                                         nmo_object_id_t destination,
                                         void *destination_value,
                                         size_t destination_size,
                                         nmo_object_id_t source,
                                         const void *source_value,
                                         size_t source_size,
                                         void *user_data);

typedef struct nmo_engine_param_delete_hooks {
    nmo_guid_t type;
    nmo_engine_param_copy_fn copy_value;
    nmo_engine_param_delete_fn delete_value;
    nmo_engine_param_delete_fn check_references;
    void *user_data;
} nmo_engine_param_delete_hooks_t;

/* Register CKParameterTypeDesc-style hooks before starting the engine. The
 * descriptor is copied. Keep the functions and user data available until the
 * engine is destroyed or the parameter type is unregistered. Callbacks borrow
 * the value buffer for the call and can edit it in place. Extension unload is
 * rejected while a parameter callback is running. Copy receives a destination
 * already sized to the source and runs before an output publishes the copied
 * value. Delete runs once before retiring a value. Check runs on survivors
 * after the deletion batch is retired. For an attribute or DataArray cell
 * whose value has no engine parameter object, parameter is 0. */
NMO_API nmo_status_t nmo_engine_register_param_delete_hooks(nmo_engine_t *engine,
                                                            const nmo_engine_param_delete_hooks_t *hooks);

/* ---- Messages ---- */

/** Number of registered message types. */
NMO_API int32_t nmo_engine_message_type_count(const nmo_engine_t *engine);
/** Name of message type `type`; NULL when there is none. */
NMO_API const char *nmo_engine_message_type_name(const nmo_engine_t *engine, int32_t type);
/** The message type named `name`, or -1. */
NMO_API int32_t nmo_engine_message_type(const nmo_engine_t *engine, const char *name);
/** Register a nonempty name, or return its existing type. Returns -1 on failure. */
NMO_API int32_t nmo_engine_register_message_type(nmo_engine_t *engine, const char *name);
/** Change the name of a registered type without changing its ID. NULL clears the name. */
NMO_API nmo_status_t nmo_engine_rename_message_type(nmo_engine_t *engine, int32_t type,
                                                   const char *name);

typedef struct nmo_engine_message nmo_engine_message_t;

typedef enum nmo_engine_message_route {
    NMO_ENGINE_MESSAGE_SINGLE,
    NMO_ENGINE_MESSAGE_GROUP,
    NMO_ENGINE_MESSAGE_BROADCAST,
} nmo_engine_message_route_t;

/** Create an engine-local message with one caller reference. For a broadcast,
 * recipient is the class ID. Message handles expire when the engine is destroyed. */
NMO_API nmo_status_t nmo_engine_message_create(nmo_engine_t *engine, int32_t type,
    nmo_engine_message_route_t route, uint32_t recipient, nmo_object_id_t sender,
    nmo_engine_message_t **out);
NMO_API void nmo_engine_message_retain(nmo_engine_message_t *message);
NMO_API void nmo_engine_message_release(nmo_engine_message_t *message);
/** Sending retains the same message and leaves the caller's reference intact. */
NMO_API nmo_status_t nmo_engine_message_send(nmo_engine_message_t *message);
/** The delete policy belongs to the live parameter and is read on final release. */
NMO_API nmo_status_t nmo_engine_message_add_parameter(nmo_engine_message_t *message,
    nmo_object_id_t parameter, bool delete_after_use);
NMO_API nmo_status_t nmo_engine_message_remove_parameter(nmo_engine_message_t *message,
    nmo_object_id_t parameter);
NMO_API size_t nmo_engine_message_parameter_count(const nmo_engine_message_t *message);
/** A deleted parameter reads as 0 without removing its slot. */
NMO_API nmo_object_id_t nmo_engine_message_parameter(const nmo_engine_message_t *message,
    size_t position);
/** Borrow a delivered message until its receiver or its frame's messages are cleared. */
NMO_API nmo_engine_message_t *nmo_engine_last_frame_message(const nmo_engine_t *engine,
    nmo_object_id_t object, int position);

/** Send message `type` to object `recipient` (CKMessageManager::SendMessageSingle). */
NMO_API nmo_status_t nmo_engine_send_message(nmo_engine_t *engine,
                                             int32_t type,
                                             nmo_object_id_t recipient,
                                             nmo_object_id_t sender);
/** Send message `type` to every object of class `class_id` and its subclasses. */
NMO_API nmo_status_t nmo_engine_broadcast_message(nmo_engine_t *engine,
                                                  int32_t type,
                                                  nmo_class_id_t class_id,
                                                  nmo_object_id_t sender);

/* ---- Data arrays and groups ---- */

/*
 * A data array cell. `type` is the column's CK_ARRAYTYPE: INT, FLOAT and
 * OBJECT cells hold `value` (an int32, a float's bits, an object id), STRING
 * cells `text` (NULL for no string) and PARAMETER cells `data` and `size`, a
 * value of type `parameter_type`.
 */
typedef struct nmo_engine_cell {
    int32_t type;
    uint32_t value;
    const char *text;
    const void *data;
    size_t size;
    nmo_guid_t parameter_type;
} nmo_engine_cell_t;

/** Rows of data array `array_id`; -1 when it is not a data array. */
NMO_API int32_t nmo_engine_array_row_count(const nmo_engine_t *engine, nmo_object_id_t array_id);
NMO_API int32_t nmo_engine_array_column_count(const nmo_engine_t *engine,
                                              nmo_object_id_t array_id);
/** The column holding the array's keys, or -1. */
NMO_API int32_t nmo_engine_array_key_column(const nmo_engine_t *engine, nmo_object_id_t array_id);
/** Select a key column, or clear the key with -1. An invalid column leaves the key unchanged. */
NMO_API nmo_status_t nmo_engine_array_set_key_column(nmo_engine_t *engine, nmo_object_id_t array_id,
                                                    int32_t column);
/** CK_ARRAYTYPE of a column; 0 when there is none. */
/** The column's name; NULL for none (or no such column). */
NMO_API const char *nmo_engine_array_column_name(const nmo_engine_t *engine,
                                                 nmo_object_id_t array_id, int32_t column);
/** Name the column (CKDataArray::SetColumnName); NULL for none. */
NMO_API nmo_status_t nmo_engine_array_set_column_name(nmo_engine_t *engine,
                                                      nmo_object_id_t array_id, int32_t column,
                                                      const char *name);
NMO_API int32_t nmo_engine_array_column_type(const nmo_engine_t *engine,
                                             nmo_object_id_t array_id,
                                             int32_t column);
/** Return the column's parameter type, or the null GUID for other columns. */
NMO_API nmo_guid_t nmo_engine_array_column_parameter_type(const nmo_engine_t *engine,
    nmo_object_id_t array, int32_t column);
/** Check whether the ID resolves to a runtime data array. */
NMO_API bool nmo_engine_array_exists(const nmo_engine_t *engine, nmo_object_id_t array);
/** Convert the existing cells in place using CKDataArray::SetColumnType. */
NMO_API nmo_status_t nmo_engine_array_set_column_type(nmo_engine_t *engine, nmo_object_id_t array,
    int32_t column, int32_t type, nmo_guid_t parameter_type);

/**
 * The cell at `row`, `column`. Its text and data stay valid until the cell
 * or the array changes, or until its referenced parameter changes.
 * NMO_ERR_NOT_FOUND outside the array.
 */
NMO_API nmo_status_t nmo_engine_array_get_cell(const nmo_engine_t *engine,
                                               nmo_object_id_t array_id,
                                               int32_t row,
                                               int32_t column,
                                               nmo_engine_cell_t *out_cell);
/** The live parameter object a cell references, or 0 for a cell without an object. */
NMO_API nmo_object_id_t nmo_engine_array_cell_parameter(const nmo_engine_t *engine,
                                                        nmo_object_id_t array_id,
                                                        int32_t row, int32_t column);
/** Store the part of `cell` the column's type uses (value, text or data). */
NMO_API nmo_status_t nmo_engine_array_set_cell(nmo_engine_t *engine,
                                               nmo_object_id_t array_id,
                                               int32_t row,
                                               int32_t column,
                                               const nmo_engine_cell_t *cell);
/** Copy the cell's display text and return the required size including its
 * terminator. Zero means no text and leaves the buffer untouched. */
NMO_API size_t nmo_engine_array_cell_text(nmo_engine_t *engine, nmo_object_id_t array,
    int32_t row, int32_t column, char *buffer, size_t size);
/** Parse the cell's type and preserve key uniqueness. Object and Parameter
 * columns may change their value even when this function returns false. */
NMO_API bool nmo_engine_array_set_cell_text(nmo_engine_t *engine, nmo_object_id_t array,
    int32_t row, int32_t column, const char *text);
/**
 * Insert an empty row before `row`, or at the end for -1 (CKDataArray::InsertRow);
 * its position goes to `out_row`.
 */
NMO_API nmo_status_t nmo_engine_array_insert_row(nmo_engine_t *engine,
                                                 nmo_object_id_t array_id,
                                                 int32_t row,
                                                 int32_t *out_row);
/**
 * The first row from `start` whose cell in `column` equals `key` (FindRowIndex
 * with CKEQUAL), or -1.
 */
NMO_API int32_t nmo_engine_array_find_row(const nmo_engine_t *engine,
                                          nmo_object_id_t array_id,
                                          int32_t column,
                                          const nmo_engine_cell_t *key,
                                          int32_t start);
/**
 * The first row from `start` whose cell in `column` compares with `key` as
 * `op` (a CK_COMPOPERATOR) says, or -1. Strings compare as strcmp() does, a
 * missing string as ""; parameter values compare byte by byte over the
 * shorter of the two.
 */
NMO_API int32_t nmo_engine_array_find_row_op(const nmo_engine_t *engine,
                                             nmo_object_id_t array_id,
                                             int32_t column,
                                             int32_t op,
                                             const nmo_engine_cell_t *key,
                                             int32_t start);
/** CKDataArray::GetCount: the rows whose cell compares true, as find_row_op compares. */
NMO_API int32_t nmo_engine_array_count(const nmo_engine_t *engine,
                                       nmo_object_id_t array_id,
                                       int32_t column,
                                       int32_t op,
                                       const nmo_engine_cell_t *key);
/** CKDataArray::TestRow: whether the row's cell compares true. */
NMO_API bool nmo_engine_array_test_row(const nmo_engine_t *engine,
                                       nmo_object_id_t array_id,
                                       int32_t row,
                                       int32_t column,
                                       int32_t op,
                                       const nmo_engine_cell_t *key);
/**
 * CKDataArray::Sort: the rows by the column, ascending or not. An array
 * already sorted ascending on that column, and not changed since, is left
 * as it is, as CK leaves it. Equal cells keep their order.
 */
NMO_API void nmo_engine_array_sort(nmo_engine_t *engine,
                                   nmo_object_id_t array_id,
                                   int32_t column,
                                   bool ascending);
/**
 * The row whose cell in `column` is the highest (CKDataArray::GetHighest,
 * the first of equal ones), or -1 for an empty array.
 */
NMO_API int32_t nmo_engine_array_highest_row(const nmo_engine_t *engine,
                                             nmo_object_id_t array_id,
                                             int32_t column);
/** Remove row `row` (CKDataArray::RemoveRow). */
NMO_API nmo_status_t nmo_engine_array_remove_row(nmo_engine_t *engine,
                                                 nmo_object_id_t array_id,
                                                 int32_t row);
/** Remove every row (CKDataArray::Clear). */
NMO_API nmo_status_t nmo_engine_array_clear(nmo_engine_t *engine, nmo_object_id_t array_id);
/** Exchange rows `a` and `b` (CKDataArray::SwapRows). */
NMO_API nmo_status_t nmo_engine_array_swap_rows(nmo_engine_t *engine,
                                                nmo_object_id_t array_id,
                                                int32_t a,
                                                int32_t b);
/**
 * CKDataArray::Sum: the sum of an Integer column, or the bits of the sum of
 * a Float column; 0 for other columns.
 */
NMO_API uint32_t nmo_engine_array_sum(const nmo_engine_t *engine,
                                      nmo_object_id_t array_id,
                                      int32_t column);
/**
 * Insert an empty column of `type` (a CK_ARRAYTYPE; `param_type` for a
 * parameter column) before `column`, or after the last for -1
 * (CKDataArray::InsertColumn). Columns do not keep their names here.
 */
NMO_API nmo_status_t nmo_engine_array_insert_column(nmo_engine_t *engine,
                                                    nmo_object_id_t array_id,
                                                    int32_t column,
                                                    int32_t type,
                                                    nmo_guid_t param_type);
/** Remove column `column` and its cells (CKDataArray::RemoveColumn). */
NMO_API nmo_status_t nmo_engine_array_remove_column(nmo_engine_t *engine,
                                                    nmo_object_id_t array_id,
                                                    int32_t column);

/** Objects in group `group_id`; -1 when it is not a group. */
NMO_API int32_t nmo_engine_group_count(const nmo_engine_t *engine, nmo_object_id_t group_id);
/** Whether the closest common class of a group's members derives from `base`. */
NMO_API bool nmo_engine_group_is_derived_from(nmo_engine_t *engine, nmo_object_id_t group,
    nmo_class_id_t base);
/** The object at `index` in the group; 0 when there is none. */
NMO_API nmo_object_id_t nmo_engine_group_object(const nmo_engine_t *engine,
                                                nmo_object_id_t group_id,
                                                int32_t index);
/** Find the nearest live entity to a world-space point within `max_distance`.
 * The limit is exclusive and equal distances keep the first entity in group order. */
NMO_API nmo_object_id_t nmo_engine_group_nearest_entity(nmo_engine_t *engine,
                                                        nmo_object_id_t group_id,
                                                        const float origin[3],
                                                        float max_distance);

/* ---- Input queries ---- */

/** CKInputManager::IsKeyDown during the current frame. */
NMO_API bool nmo_engine_is_key_down(const nmo_engine_t *engine, uint32_t key);
/** Keys that changed since the previous frame. */
NMO_API int32_t nmo_engine_key_buffer_count(const nmo_engine_t *engine);
/** The `index`th of them (GetKeyFromBuffer): its key, and whether it went down. */
NMO_API bool nmo_engine_key_buffer_get(const nmo_engine_t *engine,
                                       int32_t index,
                                       uint32_t *out_key,
                                       bool *out_pressed);
NMO_API void nmo_engine_mouse_position(const nmo_engine_t *engine, float *out_x, float *out_y);
/** Movement since the previous frame, and the wheel (GetMouseRelativePosition). */
NMO_API void nmo_engine_mouse_relative(const nmo_engine_t *engine,
                                       float *out_x,
                                       float *out_y,
                                       float *out_wheel);
NMO_API bool nmo_engine_is_mouse_button_down(const nmo_engine_t *engine, int32_t button);
/** CKFontManager::GetEntityUnderMouse during the current frame. */
NMO_API nmo_object_id_t nmo_engine_entity_under_mouse(const nmo_engine_t *engine);
/** CKInputManager::GetSystemCursor as the blocks set it (VXCURSOR_POINTER: 1 normal select,
 * 2 busy, 3 move, 4 link select); 0 until Mouse Cursor System sets one. */
NMO_API int32_t nmo_engine_system_cursor(const nmo_engine_t *engine);
/** Select the system cursor shape. */
NMO_API void nmo_engine_set_system_cursor(nmo_engine_t *engine, int32_t cursor);
/** Set whether the host should hide the cursor. */
NMO_API void nmo_engine_set_cursor_hidden(nmo_engine_t *engine, bool hidden);
/** Read the button's click state for the current frame. */
NMO_API bool nmo_engine_mouse_clicked(const nmo_engine_t *engine, int32_t button);
/** CKInputManager::GetCursorVisibility: shown until Show Mouse Cursor hides it. */
NMO_API bool nmo_engine_cursor_is_visible(const nmo_engine_t *engine);

/**
 * CKContext::CopyObjects with the default copy dependencies: copies of the
 * objects and of what their classes copy with them (a behavioral object's
 * scripts and attributes, a 3D entity's children), sharing the rest (a
 * mesh), each in the state its original has. `out_copies[i]` is the copy
 * of `ids[i]`, 0 for one not copied (an unknown object ID). A copy of an
 * object of the initial document leaves the host's document unchanged.
 * Copies join the level scene with their originals, active with
 * `activate` or when their originals are.
 */
NMO_API nmo_status_t nmo_engine_copy_objects(nmo_engine_t *engine,
                                             const nmo_object_id_t *ids,
                                             int32_t count,
                                             bool activate,
                                             nmo_object_id_t *out_copies);

/* ---- 3D entities ----
 *
 * The engine keeps each CK3dEntity's world and local matrices and its
 * parent, as CK does: the transform blocks change them. A matrix is 16
 * floats, VxMatrix's rows: the X, Y and Z axes, then the position.
 */

/** Entity slots include loaded and copied objects; deleted slots return ID 0. */
NMO_API size_t nmo_engine_entity_count(const nmo_engine_t *engine);
NMO_API nmo_object_id_t nmo_engine_entity_id(const nmo_engine_t *engine, size_t index);
/** Look up a live entity by exact name. Returns 0 for no match or ambiguous names. */
NMO_API nmo_object_id_t nmo_engine_unique_entity_named(const nmo_engine_t *engine, const char *name);
/** Weak identity of a 3D entity in one engine. A copied handle does not keep it alive. */
typedef struct nmo_engine_entity_handle {
    nmo_object_id_t id;
    size_t instance;
} nmo_engine_entity_handle_t;

NMO_API bool nmo_engine_entity_handle(const nmo_engine_t *engine, nmo_object_id_t id,
                                     nmo_engine_entity_handle_t *out);
NMO_API nmo_object_id_t nmo_engine_entity_resolve(const nmo_engine_t *engine,
                                                nmo_engine_entity_handle_t handle);

/** Check whether a live entity has a 3D transform. */
NMO_API bool nmo_engine_entity_exists(const nmo_engine_t *engine, nmo_object_id_t entity_id);

/** The entity's world matrix; false when `entity_id` is no 3D entity. */
NMO_API bool nmo_engine_entity_world_matrix(const nmo_engine_t *engine,
                                            nmo_object_id_t entity_id,
                                            float out_matrix[16]);
/** The entity's matrix relative to its parent (its world matrix without one). */
NMO_API bool nmo_engine_entity_local_matrix(const nmo_engine_t *engine,
                                            nmo_object_id_t entity_id,
                                            float out_matrix[16]);
/** The entity's parent; 0 for none. */
NMO_API nmo_object_id_t nmo_engine_entity_parent(const nmo_engine_t *engine,
                                                 nmo_object_id_t entity_id);
/** The entity's first child in CK3dEntity order; 0 for none. */
NMO_API nmo_object_id_t nmo_engine_entity_first_child(const nmo_engine_t *engine,
                                                      nmo_object_id_t entity_id);
/** The entity's next sibling in CK3dEntity order; 0 for none. */
NMO_API nmo_object_id_t nmo_engine_entity_next_sibling(const nmo_engine_t *engine,
                                                       nmo_object_id_t entity_id);
/** The character's live root body part; 0 for no character or no live root. */
NMO_API nmo_object_id_t nmo_engine_character_root(nmo_engine_t *engine,
                                                  nmo_object_id_t character_id);
/**
 * CK3dEntity::SetWorldMatrix from the host: the children move along, or
 * keep their place with `keep_children`.
 */
NMO_API nmo_status_t nmo_engine_set_entity_world_matrix(nmo_engine_t *engine,
                                                        nmo_object_id_t entity_id,
                                                        const float matrix[16],
                                                        bool keep_children);
/** Sample a curve's world-space position at `step`; false for no live curve. */
NMO_API bool nmo_engine_curve_position(nmo_engine_t *engine, nmo_object_id_t curve_id,
                                       float step, float out_position[3]);

/* ---- Attributes ----
 *
 * The attributes of behavioral objects, copied from the document when the
 * engine is made. An attribute type is an index into the file's attribute
 * types, as an Attribute parameter holds it.
 */

NMO_API bool nmo_engine_object_has_attribute(const nmo_engine_t *engine,
                                             nmo_object_id_t object,
                                             int32_t type);
/** The value of an attribute's parameter; NMO_ERR_NOT_FOUND without one. */
NMO_API nmo_status_t nmo_engine_object_attribute_value(const nmo_engine_t *engine,
                                                       nmo_object_id_t object,
                                                       int32_t type,
                                                       const void **out_data,
                                                       size_t *out_size,
                                                       nmo_guid_t *out_type);
/**
 * CKBeObject::SetAttribute: give the object the attribute, with a zeroed
 * parameter of the attribute's type when it has one. False when it has the
 * attribute already, the type is unknown, or its class may not have it.
 */
NMO_API bool nmo_engine_object_set_attribute(nmo_engine_t *engine,
                                             nmo_object_id_t object,
                                             int32_t type);
NMO_API bool nmo_engine_object_remove_attribute(nmo_engine_t *engine,
                                                nmo_object_id_t object,
                                                int32_t type);

/* ---- Sounds ---- */

/**
 * True while sound `sound_id` plays, as the engine follows it: Wave Player
 * starts and stops it, and it ends after the length the file records.
 */
NMO_API bool nmo_engine_sound_is_playing(const nmo_engine_t *engine, nmo_object_id_t sound_id);

/** Decoded PCM and current position of one wave sound. */
typedef struct nmo_engine_sound_pcm_view {
    const uint8_t *data;
    size_t size;
    uint32_t sample_rate;
    uint32_t bytes_per_second;
    uint16_t channels;
    uint16_t bits_per_sample;
    uint16_t block_align;
    float position_ms;
} nmo_engine_sound_pcm_view_t;

/**
 * Read a wave sound's current PCM view. A live sound with no decodable wave
 * returns true with an empty view; false means `sound_id` is not a wave sound.
 * The borrowed data remains valid until another sound query, a step, or a
 * checkpoint restore.
 */
NMO_API bool nmo_engine_sound_pcm(nmo_engine_t *engine, nmo_object_id_t sound_id,
                                  nmo_engine_sound_pcm_view_t *out_view);

/**
 * A sound to hear now: a wave sound that plays, or one of its instances
 * (Play Sound Instance). The engine plays no audio; a host mixes these.
 */
typedef struct nmo_engine_voice {
    uint32_t key;          /* the same while it plays: the sound's ID, or its instance's number */
    nmo_object_id_t sound;
    const char *file;      /* the wave file as the sound names it; NULL for none */
    uint32_t start;        /* changes when it starts again: the host plays it from `position` */
    float position;        /* ms into the file */
    float gain;            /* the sound's gain, times its fade in or out; an instance's own;
                              times the sound manager's global gain */
    float pitch;           /* the playback rate: 1 for the file's */
    float pan;             /* -1 left to 1 right */
    bool loop;
    bool paused;
    /* CKWaveSound's 3D settings, for a host that places its voices: a point or cone sound
       (CK_WAVESOUND_TYPE: 1 background, 2 point, 3 cone) is heard from world_position */
    uint32_t type;
    float priority;
    float cone[3];          /* inside and outside angles in degrees, the outside gain */
    float min_distance, max_distance;
    bool mute_after_max;
    float world_position[3], world_direction[3];
} nmo_engine_voice_t;

/**
 * The sound manager's listener (Set Listener's entity, else the render
 * context's camera) and settings: the distance and Doppler factors and the
 * global gain (Fade In, Fade Out, Sound Manager Setup), which the voices'
 * gains already include. Each output may be NULL.
 */
NMO_API bool nmo_engine_sound_listener(const nmo_engine_t *engine, nmo_object_id_t *out_listener,
                                       float *out_distance_factor, float *out_doppler_factor,
                                       float *out_global_gain);
/** The voices to hear this frame. The engine owns the array until the next voice query or step. */
NMO_API const nmo_engine_voice_t *nmo_engine_voices(nmo_engine_t *engine, size_t *out_count);
/** Also return each voice's Global Tone from Sound Manager Setup. When out_tones is
 * supplied, (*out_tones)[i] belongs to voice i and has the same lifetime as the
 * voices array. An empty result sets *out_tones to NULL. */
NMO_API const nmo_engine_voice_t *nmo_engine_voices_with_tones(nmo_engine_t *engine, size_t *out_count,
                                                              const float **out_tones);
/* ---- MIDI ---- */

/**
 * A midi sound to hear now (Midi Player): the host plays its file from
 * `position`, again from the start when `start` changes. As MidiSound, it
 * stays playing after the file's end until it is stopped.
 */
typedef struct nmo_engine_midi_voice {
    nmo_object_id_t sound;
    const char *file;  /* the MIDI file as the sound names it */
    uint32_t start;
    float position;    /* ms since it started */
    bool paused;
} nmo_engine_midi_voice_t;

/** The midi sounds playing or paused, `*out_count` of them; valid until the next step. */
NMO_API const nmo_engine_midi_voice_t *nmo_engine_midi_voices(nmo_engine_t *engine, size_t *out_count);

/** The whole file a sound names, through the path manager's sound paths; free with nmo_free(nmo_engine_get_allocator(engine), ...). */
NMO_API unsigned char *nmo_engine_read_sound_file(nmo_engine_t *engine, const char *name,
                                                  size_t *out_size);
/**
 * The slot texture `texture_id` shows: the frame of the movie Movie Load
 * gave it as Movie Player advances it, else the slot the file records.
 */
NMO_API int32_t nmo_engine_texture_current_slot(const nmo_engine_t *engine,
                                                nmo_object_id_t texture_id);

/* ---- Meshes ---- */

/** A mesh's vertices and faces, as loaded (for a provider's shapes); counts are -1 for no mesh. */
NMO_API int32_t nmo_engine_mesh_vertex_count(const nmo_engine_t *engine, nmo_object_id_t mesh);
NMO_API bool nmo_engine_mesh_vertex(const nmo_engine_t *engine, nmo_object_id_t mesh,
                                    int32_t index, float out_position[3]);
NMO_API int32_t nmo_engine_mesh_face_count(const nmo_engine_t *engine, nmo_object_id_t mesh);
NMO_API bool nmo_engine_mesh_face(const nmo_engine_t *engine, nmo_object_id_t mesh, int32_t index,
                                  int32_t out_vertices[3]);

#ifdef __cplusplus
}
#endif

#include "engine/nmo_engine_checkpoint.h"
#include "engine/nmo_engine_diagnostics.h"
#include "engine/nmo_engine_export.h"
#include "engine/nmo_engine_host.h"

#endif /* NMO_ENGINE_H */
