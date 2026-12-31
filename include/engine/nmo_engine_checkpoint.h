/**
 * @file nmo_engine_checkpoint.h
 * @brief Runtime region checkpoints and shared read-only module caches for the behavior engine.
 */

#ifndef NMO_ENGINE_CHECKPOINT_H
#define NMO_ENGINE_CHECKPOINT_H

#include "engine/nmo_engine.h"

#define NMO_ENGINE_CHECKPOINT_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_ENGINE_CHECKPOINT_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

#ifdef NMO_HAS_CHECKPOINTS
/**
 * @brief Create an engine with fixed-address storage for its mutable state.
 * @param document Source pinned for reading by the engine. Keep it unchanged
 *        and alive while any checkpoint outlives the engine.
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
 * @param source Parsed document, pinned for reading by each worker. Keep it alive
 *        and unchanged through outstanding checkpoints. Serialize worker construction
 *        to protect lazy indices. Runs only read the source.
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
#endif /* NMO_HAS_CHECKPOINTS */

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_CHECKPOINT_H */
