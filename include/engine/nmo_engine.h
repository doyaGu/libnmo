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
 * engine/nmo_engine_block.h). The engine registers none itself: a block pack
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
 * Engine calls belong to the thread that creates the engine, including destruction.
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
} nmo_engine_options_t;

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

typedef enum nmo_engine_event_kind {
    NMO_ENGINE_EVENT_FRAME_BEGIN = 0,  /* frame, time */
    NMO_ENGINE_EVENT_FRAME_END,        /* frame, time */
    NMO_ENGINE_EVENT_ACTIVATE,         /* behavior: a script activated (value 1) or not (0) */
    NMO_ENGINE_EVENT_EXECUTE,          /* behavior executed; result is its return value */
    NMO_ENGINE_EVENT_LINK,             /* object: a link that activated its target now */
    NMO_ENGINE_EVENT_LINK_DELAYED,     /* object: a link that entered its graph's delayed list */
    NMO_ENGINE_EVENT_LINK_ARRIVED,     /* object: a delayed link whose delay ran out */
    NMO_ENGINE_EVENT_OPERATION,        /* object: a parameter operation ran; result is its status */
    NMO_ENGINE_EVENT_UNKNOWN_BLOCK,    /* behavior: a building block without a function executed */
    NMO_ENGINE_EVENT_INFINITE_LOOP,    /* behavior: a graph reached the iteration limit */
    NMO_ENGINE_EVENT_MESSAGE_SENT,     /* behavior: the sender block, if any; object: the
                                          recipient (0 for a broadcast); result: the type */
    NMO_ENGINE_EVENT_MESSAGE_RECEIVED, /* behavior: the block whose wait it ended;
                                          object: the object it reached; result: the type */
    NMO_ENGINE_EVENT_EFFECT,           /* behavior: a block whose effect (on the scene, a
                                          sound, ...) the engine does not simulate;
                                          object: its target */
    NMO_ENGINE_EVENT_FILE_LOADED,      /* behavior: the block that loaded it, if any;
                                          result: the loaded file (nmo_engine_load), or -1
                                          when it could not be loaded */
} nmo_engine_event_kind_t;

typedef struct nmo_engine_event {
    nmo_engine_event_kind_t kind;
    uint64_t frame;
    double time;                    /* engine time at the start of the frame, in ms */
    nmo_object_id_t behavior_id;    /* the behavior involved, or the graph of a link */
    nmo_object_id_t object_id;      /* the link or operation */
    int32_t result;
    uint32_t depth;                 /* nesting of the executing behavior, 0 for a script */
} nmo_engine_event_t;

typedef void (*nmo_engine_trace_fn)(const nmo_engine_event_t *event, void *user_data);

/**
 * Create an engine for the document. The engine borrows the document, which
 * must outlive it and its checkpoints and must not change while it runs; the
 * engine never changes it (what a run changes is in the engine's world).
 * Register the block packs before the engine starts.
 */
NMO_API nmo_status_t nmo_engine_create(nmo_document_t *document,
                                       const nmo_engine_options_t *options,
                                       nmo_engine_t **out_engine);
#ifdef NMO_HAS_CHECKPOINTS
/**
 * @brief Create an engine with fixed-address storage for its mutable state.
 * @param document Borrowed document that must outlive the engine and its checkpoints, unchanged.
 * @param options Engine options, or NULL for the defaults.
 * @param capacity Maximum number of bytes in the engine region, including allocator metadata.
 * @param out_engine Receives the owned engine on success.
 * @return NMO_OK on success or the engine creation error.
 *
 * An attached IVP provider owns its own region. The host retains the context allocator.
 */
NMO_API nmo_status_t nmo_engine_create_with_region(nmo_document_t *document,
                                                   const nmo_engine_options_t *options,
                                                   size_t capacity, nmo_engine_t **out_engine);
/**
 * @brief Create a worker engine over a parsed primary module, with a private runtime region.
 * @param source Parsed document, borrowed: it must outlive the engine and its outstanding
 *        checkpoints, unchanged. Workers may share it; construction reads it alone (hold a lock
 *        around concurrent constructions), runs only read it.
 * @param context Worker-owned context with the same type and operation definitions
 *        as the source. It must outlive the engine and its outstanding checkpoints.
 * @param options Engine options, or NULL for the defaults.
 * @param capacity Maximum number of bytes in the engine region.
 * @param out_engine Receives the owned engine on success.
 * @return NMO_OK on success or the engine creation error.
 */
NMO_API nmo_status_t nmo_engine_create_worker(nmo_document_t *source, nmo_context_t *context,
                                              const nmo_engine_options_t *options,
                                              size_t capacity, nmo_engine_t **out_engine);
/**
 * @brief Thread-safe read-only cache of dynamically loaded modules shared across
 *        worker engines in a pool.
 */
typedef struct nmo_engine_module_cache nmo_engine_module_cache_t;
/**
 * @brief Create a shared read-only module cache backed by `context`.
 * @param context Dedicated loader context (retained by the cache, accessed only
 *        under the cache's lock) with the same type/plugin definitions as workers.
 * @param files How the cache keeps the files it loads, or NULL for the defaults
 *        (nmo_engine_file_options_t); an engine's own options do not apply to them.
 * @return Owned cache handle, or NULL on error.
 */
NMO_API nmo_engine_module_cache_t *nmo_engine_module_cache_create(
    nmo_context_t *context, const nmo_engine_file_options_t *files);
/** @brief Release the caller's reference to `cache`; safe with NULL. */
NMO_API void nmo_engine_module_cache_destroy(nmo_engine_module_cache_t *cache);
/** @brief Approximate bytes currently held by `cache`. */
NMO_API size_t nmo_engine_module_cache_bytes(nmo_engine_module_cache_t *cache);
/**
 * @brief Attach (or clear with NULL) a shared read-only module cache before
 *        starting `engine`. Retained by the engine and its checkpoints.
 */
NMO_API nmo_status_t nmo_engine_set_module_cache(nmo_engine_t *engine,
                                                 nmo_engine_module_cache_t *cache);
/**
 * @brief Query whether an engine owns checkpointable runtime storage.
 * @param engine Engine to inspect, or NULL.
 * @return True for an engine created with a runtime region.
 */
NMO_API bool nmo_engine_has_runtime_region(const nmo_engine_t *engine);

/** @brief Immutable, process-local image of one engine and its physics provider. */
typedef struct nmo_engine_checkpoint nmo_engine_checkpoint_t;
/** The caller isolates external state, including custom blocks, clocks, callbacks,
 * and file effects. Callback contexts and borrowed document resources must remain
 * valid across restores. Keep borrowed documents and registry definitions immutable.
 * Custom type hooks and operation implementations must be pure or participate
 * in the caller's checkpoint. Externally allocated block data shares that contract. */
#define NMO_ENGINE_CHECKPOINT_HOST_MANAGED 1u
/**
 * @brief Check whether this engine can capture a checkpoint at the current frame boundary.
 * @param engine Started engine with a runtime region and an attached checkpoint provider.
 * @param flags Zero, or NMO_ENGINE_CHECKPOINT_HOST_MANAGED for externally managed state.
 * @return NMO_OK if capture is available, NMO_ERR_INVALID_ARGUMENT for an invalid argument,
 *         NMO_ERR_INVALID_STATE outside an owner-thread checkpoint boundary, or
 *         NMO_ERR_NOT_SUPPORTED for missing checkpoint support or unmanaged external state.
 */
NMO_API nmo_status_t nmo_engine_checkpoint_status(const nmo_engine_t *engine, uint32_t flags);
/**
 * @brief Capture a full engine and physics image on the owner thread.
 * @param engine Engine at a quiescent frame boundary.
 * @param flags Capture options accepted by nmo_engine_checkpoint_status().
 * @param out Receives an owned checkpoint, or NULL on failure.
 * @return NMO_OK on success, or an argument, readiness or resource error.
 */
NMO_API nmo_status_t nmo_engine_checkpoint_capture(nmo_engine_t *engine, uint32_t flags,
                                                    nmo_engine_checkpoint_t **out);
/**
 * @brief Capture a child image relative to a full root from the same world.
 * @param engine Engine at a quiescent frame boundary on its owner thread.
 * @param root Full checkpoint providing the encoding base and capture options.
 * @param out Receives the owned child, or NULL on failure. The child retains its root.
 * @return NMO_OK on success, or an argument, readiness, root compatibility or resource error.
 */
NMO_API nmo_status_t nmo_engine_checkpoint_capture_relative(
    nmo_engine_t *engine, nmo_engine_checkpoint_t *root, nmo_engine_checkpoint_t **out);

/** @brief Allocation and decoded image sizes in bytes for one checkpoint. */
typedef struct nmo_engine_checkpoint_stats {
    size_t engine_bytes, physics_bytes, handle_bytes;
    size_t engine_raw_bytes, physics_raw_bytes;
    /* Resources beyond those pinned by the root (all resources for a full image).
     * Includes aligned geometry allocations and versioned sound caches. */
    size_t wave_bytes, geometry_bytes;
} nmo_engine_checkpoint_stats_t;
/**
 * @brief Measure the allocations retained by an image and the sizes of its decoded regions.
 * @param image Checkpoint to measure, or NULL.
 * @return Byte counts for this image, or all zeros for NULL. Shared encoding roots and the
 *         world's decode document are accounted separately.
 */
NMO_API nmo_engine_checkpoint_stats_t nmo_engine_checkpoint_stats(
    const nmo_engine_checkpoint_t *image);
/**
 * @brief Measure transient checkpoint storage shared by images of this world.
 * @param engine Engine on its owner thread, or NULL.
 * @return Current engine and provider document bytes, or zero without a region.
 */
NMO_API size_t nmo_engine_checkpoint_workspace_bytes(const nmo_engine_t *engine);
/**
 * @brief Compare the live engine and physics regions with a decoded checkpoint.
 * @param engine Engine at a quiescent frame boundary on its owner thread.
 * @param image Checkpoint to compare.
 * @return True if both regions match byte for byte. A mismatch or failed comparison returns false.
 */
NMO_API bool nmo_engine_checkpoint_matches(nmo_engine_t *engine,
                                          const nmo_engine_checkpoint_t *image);
/**
 * @brief Restore both regions in the engine and provider that created the checkpoint.
 * @param engine Engine at a quiescent frame boundary on its owner thread.
 * @param image Checkpoint to restore. It remains available for subsequent restores.
 * @return NMO_OK on success. Reacquire borrowed runtime views after success.
 *         A rejected restore returns an error and preserves the live frame.
 */
NMO_API nmo_status_t nmo_engine_checkpoint_restore(nmo_engine_t *engine,
                                                    const nmo_engine_checkpoint_t *image);
/** @brief Nanoseconds spent in successive phases of one local restore. */
typedef struct nmo_engine_checkpoint_timings {
    uint64_t prepare_ns, physics_ns, commit_ns;
    bool available;
} nmo_engine_checkpoint_timings_t;

/**
 * @brief Capture a full encoding root and start tracking subsequent writes.
 * @param engine Quiescent engine on its owner thread.
 * @param flags Same capture options as nmo_engine_checkpoint_capture().
 * @param out Receives the owned root, or NULL on failure.
 * @return Capture status.
 */
NMO_API nmo_status_t nmo_engine_checkpoint_capture_sector_root(
    nmo_engine_t *engine, uint32_t flags, nmo_engine_checkpoint_t **out);
/**
 * @brief Restore a local checkpoint, optionally reporting per-phase timings.
 * @param engine Quiescent engine on its owner thread.
 * @param image Target checkpoint of this world.
 * @param source Optional checkpoint known by the exclusive caller to match all live bytes.
 *        Use NULL after any intervening mutation, including writes between frames.
 * @param timings Optional phase timings. available is true when all four clock samples
 *        succeed in nondecreasing order. A rejected restore or unavailable timing clears
 *        all fields. Clock availability does not change the restore result.
 * @return Restore status. Rejection preserves live state.
 */
NMO_API nmo_status_t nmo_engine_checkpoint_restore_timed(
    nmo_engine_t *engine, const nmo_engine_checkpoint_t *image,
    const nmo_engine_checkpoint_t *source, nmo_engine_checkpoint_timings_t *timings);
/**
 * @brief Release a checkpoint on its owner thread.
 * @param image Owned checkpoint, or NULL. Release may follow engine destruction.
 */
NMO_API void nmo_engine_checkpoint_destroy(nmo_engine_checkpoint_t *image);
#endif
/** A destroy request during an engine callback stops execution and ends the
 * managers when the active operation unwinds. The owner retains the engine
 * handle and calls destroy after returning from that operation to free it. */
NMO_API void nmo_engine_destroy(nmo_engine_t *engine);

/** The borrowed allocator of the engine's context, for attached providers. */
NMO_API nmo_allocator_t *nmo_engine_get_allocator(const nmo_engine_t *engine);

/** The script model the engine was built from (labels, names, topology). */
NMO_API const nmo_script_model_t *nmo_engine_script_model(const nmo_engine_t *engine);

/** Report what the engine does to `fn`; NULL stops reporting. */
NMO_API void nmo_engine_set_trace(nmo_engine_t *engine, nmo_engine_trace_fn fn, void *user_data);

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

/** Return a monotonic nanosecond timestamp from any epoch, or false when
 * unavailable. Reads occur on the engine thread. The callback must not
 * reenter the engine. */
typedef bool (*nmo_engine_monotonic_clock_fn)(void *user, uint64_t *out_ns);
/** Install a clock before nmo_engine_start. NULL selects the OS clock. The
 * callback and user data must stay valid for the engine's lifetime. */
NMO_API nmo_status_t nmo_engine_set_monotonic_clock(nmo_engine_t *engine,
                                                     nmo_engine_monotonic_clock_fn clock,
                                                     void *user);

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

/** The path to load for `name`, valid until the next call; NULL to refuse it. */
typedef const char *(*nmo_engine_resolve_file_fn)(void *user_data, const char *name);

NMO_API void nmo_engine_set_file_resolver(nmo_engine_t *engine,
                                          nmo_engine_resolve_file_fn fn,
                                          void *user_data);

/** Write `size` bytes as the file `name` names (as a resolver gets names); NMO_OK when written. */
typedef nmo_status_t (*nmo_engine_write_file_fn)(void *user_data, const char *name,
                                                 const void *data, size_t size);

/**
 * Where the files the blocks save go (TT Save Database). The engine writes
 * nothing itself: without a writer, saving fails as an unwritable file.
 */
NMO_API void nmo_engine_set_file_writer(nmo_engine_t *engine, nmo_engine_write_file_fn fn,
                                        void *user_data);

/**
 * The host's file system, for the TT file blocks (TT_CopyFile, TT_DeleteFile,
 * TT_CreateDirectory, TT_RemoveDirectory, TT_SetCurrentDirectory, TT_ExistFile,
 * TT_ListDir), with names as the documents give them. Each operation returns
 * whether it was done; a NULL operation fails. The engine touches no file
 * itself: without these, the blocks fail, and TT_ExistFile asks the resolver.
 */
typedef struct nmo_engine_file_system {
    void *user_data;
    /** GetFileAttributes: whether the file or directory is there */
    bool (*exists)(void *user_data, const char *name);
    /** CopyFile, which fails on an existing destination unless `overwrite` */
    bool (*copy)(void *user_data, const char *source, const char *destination, bool overwrite);
    bool (*remove_file)(void *user_data, const char *name);
    bool (*create_directory)(void *user_data, const char *name);
    bool (*remove_directory)(void *user_data, const char *name);
    /** SetCurrentDirectory; the host reports the new one with nmo_engine_set_current_directory() */
    bool (*set_current_directory)(void *user_data, const char *name);
    /** FindFirstFile and FindNextFile: each entry the pattern finds ("." and ".." too) to
        `found`; false when the search cannot start */
    bool (*list)(void *user_data, const char *pattern,
                 void (*found)(void *context, const char *name), void *context);
} nmo_engine_file_system_t;

/** The host's file system (copied); NULL for none. */
NMO_API void nmo_engine_set_file_system(nmo_engine_t *engine, const nmo_engine_file_system_t *files);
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
 * Supply a default value for registry readers in either root: value
 * `name` of key `section` ("Software\\Ballance\\Settings"), as text ("1",
 * "0.5", "Path"). Keys and names compare as the registry compares them,
 * ignoring case and a key's trailing backslashes. NMO_ERR_NOMEM on failure.
 */
NMO_API nmo_status_t nmo_engine_set_registry_value(nmo_engine_t *engine,
                                                   const char *section,
                                                   const char *name,
                                                   const char *value);

typedef enum nmo_engine_registry_root {
    NMO_ENGINE_REGISTRY_CURRENT_USER = 1,
    NMO_ENGINE_REGISTRY_LOCAL_MACHINE = 2,
} nmo_engine_registry_root_t;

/** Set a text value in an explicit root. Scoped values take precedence over defaults. */
NMO_API nmo_status_t nmo_engine_set_registry_root_value(nmo_engine_t *engine,
                                                        nmo_engine_registry_root_t root,
                                                        const char *section, const char *name,
                                                        const char *value);

/** The value visible in this root, including a host default when the root has no entry. */
NMO_API const char *nmo_engine_registry_root_value(const nmo_engine_t *engine,
                                                    nmo_engine_registry_root_t root,
                                                    const char *section, const char *name);
/** Set the default TT GameInfo registry path for an unconnected Registry Path input. */
NMO_API void nmo_engine_set_default_registry_path(nmo_engine_t *engine, const char *path);

/**
 * Set an environment variable the TT blocks read (TT GetEnvironmentVariable)
 * as text. Names compare as Windows compares them, ignoring case. The engine
 * reads nothing of the process's environment itself.
 */
NMO_API nmo_status_t nmo_engine_set_environment_variable(nmo_engine_t *engine,
                                                         const char *name,
                                                         const char *value);
/** The current directory the TT blocks read (TT_GetCurrentDirectory); NULL for none. */
NMO_API nmo_status_t nmo_engine_set_current_directory(nmo_engine_t *engine, const char *path);

/* The path manager's categories (CKPathManager) */
#define NMO_ENGINE_PATH_BITMAP 0
#define NMO_ENGINE_PATH_DATA 1
#define NMO_ENGINE_PATH_SOUND 2

/**
 * Add a path to a category of the path manager (CKPathManager::AddPath);
 * blocks may rename it (TT_ReplacePath). The engine resolves no file by
 * them: a host's resolver reads them with nmo_engine_path().
 */
NMO_API nmo_status_t nmo_engine_add_path(nmo_engine_t *engine, int32_t category, const char *path);
/** Path `index` of a category, as blocks left it; NULL past the last. */
NMO_API const char *nmo_engine_path(const nmo_engine_t *engine, int32_t category, int32_t index);

/**
 * Whether a block asked the player to quit (TT Exit to System): the frame
 * that asked runs to its end, and the host stops stepping.
 */
NMO_API bool nmo_engine_exit_requested(const nmo_engine_t *engine);

/**
 * A registry value as blocks left it (the host's, or one a TT registry block
 * wrote), as text; NULL when there is none. Prefers the current-user root,
 * the local-machine root, then a host default.
 */
NMO_API const char *nmo_engine_registry_value(const nmo_engine_t *engine, const char *section,
                                              const char *name);

/*
 * The messages the TT Interface Manager blocks post to the player's window
 * (TT_InterfaceManager_RT's TT_MSG_*): what the player does with them is the
 * host's.
 */
#define NMO_ENGINE_PLAYER_NO_GAMEINFO 0x5F7u /* param: the block's number, param2: 1 for arrays */
#define NMO_ENGINE_PLAYER_CMO_RESTART 0x5F8u
#define NMO_ENGINE_PLAYER_CMO_LOAD 0x5F9u    /* text: the CMO's name */
#define NMO_ENGINE_PLAYER_EXIT_TO_SYSTEM 0x5FAu
#define NMO_ENGINE_PLAYER_LIMIT_FPS 0x5FCu   /* param: the frame rate */
#define NMO_ENGINE_PLAYER_SCREEN_MODE_CHANGE 0x5FDu /* param: mode, param2: driver */

typedef struct nmo_engine_player_message {
    uint32_t message;
    int32_t param;  /* WPARAM */
    int32_t param2; /* LPARAM */
    const char *text; /* NULL for none */
} nmo_engine_player_message_t;

/** Up to 31 unpolled messages, in order across frames. */
NMO_API int32_t nmo_engine_player_message_count(const nmo_engine_t *engine);
NMO_API bool nmo_engine_player_message(const nmo_engine_t *engine, int32_t index,
                                       nmo_engine_player_message_t *out);
/** Dequeue the oldest message. Text remains valid until the next successful poll or destruction. */
NMO_API bool nmo_engine_poll_player_message(nmo_engine_t *engine, nmo_engine_player_message_t *out);
/** Append a player message, copying any text into the queue. A full queue keeps its older messages. */
NMO_API void nmo_engine_post_player_message(nmo_engine_t *engine, uint32_t message,
                                            int32_t param, int32_t param2, const char *text);
/** Return true to accept a synchronous player command. The host owns the resulting state change. */
typedef bool (*nmo_engine_player_command_fn)(void *user_data, const nmo_engine_player_message_t *command);
NMO_API void nmo_engine_set_player_command_handler(nmo_engine_t *engine,
                                                   nmo_engine_player_command_fn handler, void *user_data);

/*
 * The lines blocks wrote to the console during the last frame
 * (CKContext::OutputToConsole), in order; `beep` for OutputToConsoleExBeep.
 */
typedef struct nmo_engine_console_line {
    const char *text;
    bool beep;
} nmo_engine_console_line_t;

/** Append a line to the engine console, with an optional beep. */
NMO_API void nmo_engine_console_write(nmo_engine_t *engine, const char *text, bool beep);
NMO_API int32_t nmo_engine_console_line_count(const nmo_engine_t *engine);
NMO_API bool nmo_engine_console_line(const nmo_engine_t *engine, int32_t index,
                                     nmo_engine_console_line_t *out);

/**
 * Tell the engine the player's window was activated (WM_ACTIVATE): TT Window
 * Activate? reports it once.
 */
NMO_API void nmo_engine_set_window_activated(nmo_engine_t *engine);
/** Return and clear the pending window activation. */
NMO_API bool nmo_engine_take_window_activation(nmo_engine_t *engine);

/** Set the context's interface mode, as read by TT Player Active. Defaults to false. */
NMO_API void nmo_engine_set_interface_mode(nmo_engine_t *engine, bool enabled);
NMO_API bool nmo_engine_in_interface_mode(const nmo_engine_t *engine);

/**
 * Run one frame of finite, nonnegative `delta_ms` milliseconds. A failure
 * selected by `fail_on` returns NMO_ERR_VALIDATION_FAILED and is available through nmo_engine_failure().
 * The failed frame counts toward frame/time; later steps return the same error
 * without advancing. Create another engine to run again after a failure.
 */
NMO_API nmo_status_t nmo_engine_step(nmo_engine_t *engine, float delta_ms);

/** Step from raw elapsed milliseconds, applying the Time Manager's limits and scale to Behavior time. */
NMO_API nmo_status_t nmo_engine_step_elapsed(nmo_engine_t *engine, float elapsed_ms);

/** Copy the first selected failure event; false when none (out_event may be NULL). */
NMO_API bool nmo_engine_failure(const nmo_engine_t *engine, nmo_engine_event_t *out_event);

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

/* ---- Input ----
 *
 * The keyboard, mouse and joysticks the input manager reports. The host sets what is
 * down and where the mouse is; the state takes effect at the start of the
 * next frame, when the keys that changed since the previous frame form the
 * frame's key buffer and the mouse movement is the difference of positions.
 * Keys are DirectInput scan codes (Keyboard Key values); mouse buttons are
 * CK_MOUSEBUTTON values: 0 left, 1 right, 2 middle.
 */

NMO_API void nmo_engine_set_key(nmo_engine_t *engine, uint32_t key, bool down);
/** Queue a host repeat event for a held key when keyboard repetition is enabled. */
NMO_API void nmo_engine_repeat_key(nmo_engine_t *engine, uint32_t key);
NMO_API void nmo_engine_set_keyboard_repetition(nmo_engine_t *engine, bool enabled);
NMO_API void nmo_engine_set_mouse_position(nmo_engine_t *engine, float x, float y);
NMO_API void nmo_engine_set_mouse_button(nmo_engine_t *engine, int32_t button, bool down);
/** Add wheel movement to the next frame. */
NMO_API void nmo_engine_add_mouse_wheel(nmo_engine_t *engine, float delta);

/* CKMAX_JOY: the four native joystick slots, indexed 0 through 3. */
#define NMO_ENGINE_JOYSTICK_COUNT 4

typedef struct nmo_engine_joystick_state {
    bool attached;
    float position[3];
    float rotation[3];
    float sliders[2];
    float point_of_view; /* a negative value means centered */
    uint32_t buttons; /* bit 0 is button 1; all 32 native buttons are retained */
} nmo_engine_joystick_state_t;

/** Copy a host joystick state for the next frame. NULL or !attached disconnects
 * it and clears its axes/buttons. Invalid slot indices are ignored. */
NMO_API void nmo_engine_set_joystick(nmo_engine_t *engine, int32_t slot,
                                      const nmo_engine_joystick_state_t *state);
/** True when the slot is attached in the current frame. Optional `out` receives
 * that frame's state, or zero axes/buttons and a centered POV when unavailable. */
NMO_API bool nmo_engine_joystick_state(const nmo_engine_t *engine, int32_t slot,
                                        nmo_engine_joystick_state_t *out);
/**
 * The 2D entity under the mouse from the next frame on, as the renderer picks
 * it (Pick2D) for the font manager; 0 for none. There is no renderer, so the
 * host says which.
 */
NMO_API void nmo_engine_set_entity_under_mouse(nmo_engine_t *engine, nmo_object_id_t entity);

/** What the renderer picks at a point of the window (CKPICKRESULT). */
typedef struct nmo_engine_pick {
    nmo_object_id_t object; /* the 3D entity hit; 0 for none */
    float point[3];         /* where, in the object's space */
    float normal[3];        /* the surface normal there, in the object's space */
    float uv[2];            /* the texture coordinates there */
    float distance;         /* from the viewpoint */
    int32_t face;           /* the face index */
    nmo_object_id_t sprite; /* the sprite hit; 0 for none */
} nmo_engine_pick_t;

/** The host's picking at window coordinates `x, y`; false when nothing is there. */
typedef bool (*nmo_engine_pick_fn)(void *user_data, int32_t x, int32_t y, nmo_engine_pick_t *out);

/**
 * CKRenderContext::Pick (2D Picking). There is no renderer, so the host
 * picks; without a picker nothing is ever under a point.
 */
NMO_API void nmo_engine_set_picker(nmo_engine_t *engine, nmo_engine_pick_fn pick, void *user_data);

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
/** Invoke the configured picker. Read the result only if the call returns true. */
NMO_API bool nmo_engine_pick(nmo_engine_t *engine, int32_t x, int32_t y, nmo_engine_pick_t *out);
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
/**
 * The MIDI input devices the host has (midiInGetNumDevs); none until it
 * says. The Midi Manager opens its port at the start when a MIDI block is
 * loaded, if the port is one of them.
 */
NMO_API void nmo_engine_set_midi_input_devices(nmo_engine_t *engine, int32_t count);
/** The MIDI input port open now; -1 for none. */
NMO_API int32_t nmo_engine_midi_input_port(const nmo_engine_t *engine);
/**
 * A short message the open port received (MIDIINPROC's dwParam1: status in
 * the low byte, then the note and the velocity) and its time; the blocks
 * see it at the next frame. NMO_ERR_INVALID_STATE while no port is open.
 */
NMO_API nmo_status_t nmo_engine_midi_input(nmo_engine_t *engine, uint32_t message, uint32_t time);

/** The whole file a sound names, through the path manager's sound paths; free() it. */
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

/* ---- Operations without a function ---- */

/**
 * A parameter operation the engine was asked to run for types it has no
 * function for (none of the plugins' registrations matches them or their
 * parents): its output stays as it was, as CK's does. Names are the type
 * registry's ("?" when it has none); the inputs' are NULL for none.
 */
typedef struct nmo_engine_missing_operation {
    nmo_guid_t operation, result, input1, input2;
    const char *operation_name, *result_name, *input1_name, *input2_name;
    uint32_t count; /* the times it was asked for */
} nmo_engine_missing_operation_t;

/** Each signature asked for without a function since the engine was made, once. */
NMO_API const nmo_engine_missing_operation_t *nmo_engine_missing_operations(const nmo_engine_t *engine,
                                                                           size_t *out_count);

/** "execute", "link", ... */
NMO_API const char *nmo_engine_event_kind_name(nmo_engine_event_kind_t kind);

/**
 * Address-independent diagnostic summary of cross-frame engine state for
 * dual-live divergence checks (clock, RNG, object/ID counters, pending and
 * delayed scheduling queues, active scripts and physics joints).
 */
typedef struct nmo_engine_diagnostic_summary {
    uint64_t time_bits;              /* IEEE-754 binary64 bit pattern of engine->time */
    uint32_t random_state;           /* engine->random_state */
    nmo_object_id_t next_engine_id;  /* next runtime object ID */
    uint32_t live_object_count;      /* non-destroyed objects across loaded modules */
    uint32_t pending_message_count;  /* messages queued for end-of-frame dispatch */
    uint64_t pending_message_hash;   /* FNV-1a order hash of queued messages */
    uint32_t received_message_count; /* messages delivered in the last dispatch */
    uint64_t received_message_hash;  /* FNV-1a order hash of received messages */
    uint32_t delayed_link_count;     /* active delayed links across behavior graphs */
    uint64_t delayed_link_hash;      /* FNV-1a order hash of (graph_id, link_id, delay) */
    uint32_t wait_count;             /* active message waits */
    uint64_t wait_hash;              /* FNV-1a order hash of active waits */
    uint32_t active_script_count;    /* active scripts (CKBEHAVIOR_SCRIPT | CKBEHAVIOR_ACTIVE) */
    uint32_t active_behavior_count;  /* active behavior nodes */
    uint32_t joint_count;            /* live physics constraints / springs / forces */
} nmo_engine_diagnostic_summary_t;

/** Populate an address-independent diagnostic summary of the engine's live state. */
NMO_API bool nmo_engine_diagnostic_summary(const nmo_engine_t *engine,
                                           nmo_engine_diagnostic_summary_t *out);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_H */
