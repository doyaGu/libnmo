/**
 * @file sdk/nmo_engine_manager_sdk.h
 * @brief Pack-level manager registration, lifecycle hooks and allocator ownership SDK.
 */

#ifndef NMO_ENGINE_MANAGER_SDK_H
#define NMO_ENGINE_MANAGER_SDK_H

#include "core/nmo_arena.h"
#include "engine/nmo_engine.h"
#ifdef NMO_HAS_CHECKPOINTS
#include "engine/nmo_engine_checkpoint_provider.h"
#endif

#define NMO_ENGINE_MANAGER_SDK_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_EXCLUDED
#define NMO_ENGINE_MANAGER_SDK_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nmo_chunk nmo_chunk_t;

/** Frame render hook points invoked by nmo_engine_render_frame(). */
typedef enum nmo_engine_render_stage {
    NMO_ENGINE_RENDER_PREPARE = 0,
    NMO_ENGINE_RENDER_BACKGROUND,
    NMO_ENGINE_RENDER_SCENE,
    NMO_ENGINE_RENDER_ENTITY_2D,
    NMO_ENGINE_RENDER_OVERLAY,
    NMO_ENGINE_RENDER_POST,
    NMO_ENGINE_RENDER_PASSES,
    NMO_ENGINE_RENDER_PRE,
} nmo_engine_render_stage_t;

typedef struct nmo_engine_render_args {
    const float *view;
    float width, height;
    nmo_object_id_t entity;
    bool pass;
} nmo_engine_render_args_t;

typedef enum nmo_engine_manager_phase {
    NMO_ENGINE_MANAGER_RESET = 0,
    NMO_ENGINE_MANAGER_POST_RESET,
    NMO_ENGINE_MANAGER_PAUSE,
    NMO_ENGINE_MANAGER_PLAY,
    NMO_ENGINE_MANAGER_PRE_LAUNCH_SCENE,
    NMO_ENGINE_MANAGER_POST_LAUNCH_SCENE,
    NMO_ENGINE_MANAGER_PRE_PROCESS,
    NMO_ENGINE_MANAGER_POST_PROCESS,
    NMO_ENGINE_MANAGER_PRE_SAVE,
    NMO_ENGINE_MANAGER_SAVE_DATA,
    NMO_ENGINE_MANAGER_POST_SAVE,
    NMO_ENGINE_MANAGER_END,
    NMO_ENGINE_MANAGER_PHASE_COUNT,
} nmo_engine_manager_phase_t;

typedef void (*nmo_engine_manager_hook_fn)(nmo_engine_t *engine, void *state);

/** First member of a manager's typed service table returned by nmo_engine_active_manager_service(). */
typedef struct nmo_engine_manager_service {
    nmo_guid_t guid;
} nmo_engine_manager_service_t;

enum { NMO_ENGINE_MANAGER_STAGE_DEFAULT = 10000 };

typedef struct nmo_engine_manager_desc {
    const char *name;
    nmo_guid_t guid;
    size_t state_size;
    int stage_order;
    int lifecycle_priority[NMO_ENGINE_MANAGER_PHASE_COUNT];
    nmo_engine_manager_hook_fn init;
    nmo_engine_manager_hook_fn end;
    nmo_engine_manager_hook_fn destroy;
    nmo_engine_manager_hook_fn pre_process;
    nmo_engine_manager_hook_fn post_process;
    nmo_engine_manager_hook_fn reset;
    nmo_engine_manager_hook_fn post_reset;
    nmo_engine_manager_hook_fn pause;
    nmo_engine_manager_hook_fn play;
    nmo_engine_manager_hook_fn pre_launch_scene;
    nmo_engine_manager_hook_fn post_launch_scene;
    nmo_engine_manager_hook_fn pre_save;
    nmo_engine_manager_hook_fn save_data;
    nmo_engine_manager_hook_fn post_save;
    void (*sequence_to_be_deleted)(nmo_engine_t *engine, void *state,
                                   const nmo_object_id_t *ids, size_t count);
    void (*render)(nmo_engine_t *engine, void *state, nmo_engine_render_stage_t stage,
                   const nmo_engine_render_args_t *args);
    void (*forget_object)(nmo_engine_t *engine, void *state, nmo_object_id_t id);
    nmo_engine_manager_hook_fn begin_frame;
    nmo_engine_manager_hook_fn after_pre_process;
    nmo_engine_manager_hook_fn after_post_process;
    nmo_engine_manager_hook_fn end_frame;
    const nmo_engine_manager_service_t *service;
#ifdef NMO_HAS_CHECKPOINTS
    void *(*checkpoint_shared)(const nmo_engine_t *engine, const void *state);
    bool (*retain_shared)(void *data);
    void (*release_shared)(void *data);
    void (*shared_stats)(const void *data, const void *root,
                         nmo_engine_checkpoint_stats_t *stats);
#endif
#ifdef NMO_COW_ENABLED
    /* Opt in only when the complete state is a pointer-free value. */
    bool transfer_value;
#endif
} nmo_engine_manager_desc_t;

/** Allocator for rollback-owned manager state inside this engine's runtime world. */
NMO_API nmo_allocator_t *nmo_engine_world_allocator(const nmo_engine_t *engine);
/** Allocator for transient / host-side scratch and derived caches of this engine. */
NMO_API nmo_allocator_t *nmo_engine_host_allocator(const nmo_engine_t *engine);

/** Register a pack manager (static `desc`) on `engine` and allocate its zeroed `state_size`
 * inside world storage. Re-registering the same active `desc` returns NMO_OK with its existing
 * slot and state; another manager claiming the same GUID is registered inactive with
 * NMO_ERR_ALREADY_EXISTS. */
NMO_API nmo_status_t nmo_engine_register_manager(nmo_engine_t *engine,
                                                 const nmo_engine_manager_desc_t *desc,
                                                 uint32_t *out_slot,
                                                 void **out_state);

/** Lookup state previously registered for `desc`, or NULL. */
NMO_API void *nmo_engine_manager_state(const nmo_engine_t *engine,
                                       const nmo_engine_manager_desc_t *desc);

/** O(1) lookup by the slot assigned to an engine-local manager registration. */
NMO_API void *nmo_engine_manager_slot_state(const nmo_engine_t *engine, uint32_t slot);

/** Resolve the active manager service and state bound to `guid`, or NULL. */
NMO_API const nmo_engine_manager_service_t *nmo_engine_active_manager_service(
    const nmo_engine_t *engine, nmo_guid_t guid, void **out_state);

/** Abort the active export from a SAVE_DATA hook with the given error.
 * Use this when a manager cannot prepare its data. Builder allocation and
 * serialization errors from the export helpers already abort the session. */
NMO_API nmo_status_t nmo_engine_save_abort(nmo_engine_t *engine, nmo_status_t reason);

/**
 * @brief Map an engine object ID to its exported document ID during SAVE_DATA.
 *
 * Valid only while executing an export/save session's SAVE_DATA lifecycle phase.
 * Returns NMO_OBJECT_ID_NONE outside SAVE_DATA or when `engine_id` is not exported.
 */
NMO_API nmo_object_id_t nmo_engine_save_map_object_id(
    const nmo_engine_t *engine, nmo_object_id_t engine_id);

/**
 * @brief Create a write-started file-mode chunk for custom manager serialization during SAVE_DATA.
 *
 * Equivalent to Virtools @c CreateCKStateChunk(0, SavedFile). Pass document IDs returned by
 * @c nmo_engine_save_map_object_id() (or @c NMO_OBJECT_ID_NONE for NULL / unexported refs) to
 * @c nmo_chunk_write_object_id() and @c nmo_chunk_write_object_id_array(); exported IDs are
 * encoded as 0-based file indices and NULL references as @c 0xFFFFFFFF. Close the chunk and
 * emit it with @c nmo_engine_save_emit_manager_chunk(..., remap_engine_ids = false).
 */
NMO_API nmo_status_t nmo_engine_save_begin_manager_chunk(
    nmo_engine_t *engine,
    nmo_arena_t *arena,
    nmo_chunk_t **out_chunk);

/**
 * @brief Emit a manager data chunk into the active export document during SAVE_DATA.
 *
 * Replaces any previously carried or emitted manager chunk for `guid`. Prefer creating the
 * chunk via @c nmo_engine_save_begin_manager_chunk() and emitting with `remap_engine_ids = false`
 * when writing nullable or array object references. When `remap_engine_ids` is true, `chunk`
 * must be a non-file chunk whose tracked non-zero object IDs are engine IDs; top-level tracked
 * IDs are converted to exported file indices and nested non-file subchunk IDs to exported
 * document IDs (untracked literal zero object IDs are not converted).
 */
NMO_API nmo_status_t nmo_engine_save_emit_manager_chunk(
    nmo_engine_t *engine,
    nmo_guid_t guid,
    const nmo_chunk_t *chunk,
    uint32_t manager_flags,
    bool remap_engine_ids);

/**
 * @brief Serialize and emit a typed manager state during SAVE_DATA.
 *
 * Looks up the registered schema for `guid`, serializes `manager_state`, and replaces
 * any previously carried or emitted manager chunk for `guid`.
 */
NMO_API nmo_status_t nmo_engine_save_emit_manager_state(
    nmo_engine_t *engine,
    nmo_guid_t guid,
    const void *manager_state,
    uint32_t manager_flags);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_MANAGER_SDK_H */
