/** @file nmo_engine_checkpoint_provider.h Native provider callbacks for same-world checkpoint images. */

#ifndef NMO_ENGINE_CHECKPOINT_PROVIDER_H
#define NMO_ENGINE_CHECKPOINT_PROVIDER_H

#include "engine/nmo_engine.h"

#define NMO_ENGINE_CHECKPOINT_PROVIDER_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_ENGINE_CHECKPOINT_PROVIDER_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef NMO_HAS_CHECKPOINTS
/** @brief Provider side of the same-world checkpoint transaction.
 *
 * A provider supplies a static table. All calls are serialized by the world owner.
 * A full image has a NULL root. A relative image may borrow the supplied root through
 * image destruction. Images and their destructors can outlive the provider.
 */
typedef struct nmo_engine_checkpoint_provider {
    /** Check initialization after the manager requests an open world. */
    bool (*ready)(const void *provider);
    /** Create an owned image, or return NULL on capture failure. */
    void *(*capture)(void *provider, const void *root);
    /** Check the full root's ownership and watermark before encoding a child. */
    bool (*belongs)(const void *provider, const void *root);
    /** Compare the image with all current live provider bytes. */
    bool (*matches)(const void *provider, const void *image);
    /** Return exclusive image bytes and fill raw physics and shared geometry sizes. */
    size_t (*bytes)(const void *image, nmo_engine_checkpoint_stats_t *stats);
    /** Return the resident bytes of per-world staging buffers, excluding images. */
    size_t (*workspace_bytes)(const void *provider);
    /** Prepare a restore without mutating live bytes or shared resource ownership. */
    bool (*prepare)(void *provider, const void *image, void **out_token);
    /** Release resources staged by prepare() when another participant rejects restore. */
    void (*abort)(void *provider, void *token);
    /** Infallibly apply a prepared restore to live bytes and release superseded resources. */
    void (*commit)(void *provider, void *token);
    /** Dispose an owned image on the owner thread. Accepts NULL after a partial capture. */
    void (*destroy)(void *image);
} nmo_engine_checkpoint_provider_t;

#ifdef NMO_COW_ENABLED
/* Optional codec for immutable worker transfers. Kept separate from the
 * same-world provider ABI. Import must be transactional on rejection. */
typedef struct nmo_engine_transfer_codec {
    const nmo_engine_checkpoint_provider_t *ops;
    void *(*capture)(void *provider, const void *base, const void *child,
                     uint64_t lineage, size_t *bytes);
    bool (*apply)(void *provider, uint64_t lineage, const void *packet);
    void (*release)(void *packet);
    /* A binding key is meaningful only within this common root. Neither
     * callback mutates the world. Resolve before committing the provider. */
    uint32_t (*constraint_key)(void *provider, const void *handle);
    void *(*constraint_at)(void *provider, const void *packet, uint32_t key);
    /* Optional short-lived capture for publication. The provider's bytes
     * and destroy callbacks apply, but the image is never restored. */
    void *(*project)(void *provider, const void *root);
} nmo_engine_transfer_codec_t;

/* Track local deltas without building the optional worker transfer index. */
NMO_API nmo_status_t nmo_engine_checkpoint_capture_local_root(
    nmo_engine_t *engine, uint32_t flags, nmo_engine_checkpoint_t **out);

typedef struct nmo_engine_transfer nmo_engine_transfer_t;
/* Workers must have established the same immutable logical root. Freeze
 * immediately after capturing a local relative child. Apply only while
 * the receiving world still matches its own full root. */
NMO_API nmo_engine_transfer_t *nmo_engine_transfer_capture(
    nmo_engine_t *engine, const nmo_engine_checkpoint_t *child, uint64_t lineage,
    const nmo_engine_transfer_codec_t *codec, size_t *bytes);
/* Only for an exclusive owner directly after capture, before ANY change
 * to world or provider state. Otherwise use the checked capture above. */
NMO_API nmo_engine_transfer_t *nmo_engine_transfer_capture_saved(
    nmo_engine_t *engine, const nmo_engine_checkpoint_t *child, uint64_t lineage,
    const nmo_engine_transfer_codec_t *codec, size_t *bytes);
/* Diagnostic capture has the same saved-boundary precondition. */
typedef enum nmo_engine_transfer_status {
    NMO_ENGINE_TRANSFER_OK,
    NMO_ENGINE_TRANSFER_BOUNDARY,
    NMO_ENGINE_TRANSFER_TOPOLOGY,
    NMO_ENGINE_TRANSFER_RESOURCES,
    NMO_ENGINE_TRANSFER_REGION_SIZE,
    NMO_ENGINE_TRANSFER_UNMAPPED,
    NMO_ENGINE_TRANSFER_SCHEMA,
    NMO_ENGINE_TRANSFER_STORAGE,
    NMO_ENGINE_TRANSFER_BINDING,
    NMO_ENGINE_TRANSFER_PROVIDER
} nmo_engine_transfer_status_t;
NMO_API nmo_engine_transfer_t *nmo_engine_transfer_capture_saved_ex(
    nmo_engine_t *engine, const nmo_engine_checkpoint_t *child, uint64_t lineage,
    const nmo_engine_transfer_codec_t *codec, size_t *bytes, nmo_engine_transfer_status_t *status);
/* Optional owner-thread hint before executing an advance. First writes
 * allocate transferable pages. Ordinary captures materialize them, and
 * allocation pressure falls back to region-backed writes. */
NMO_API void nmo_engine_transfer_begin(nmo_engine_t *engine);
/* Publish directly at the current frame boundary. On rejection the owner may
 * still take a regular local checkpoint. Optional undo receives an owned
 * directory usable ONLY as restore_timed's source until the next mutation.
 * It cannot be restored as a destination. Release with checkpoint_destroy. */
NMO_API nmo_engine_transfer_t *nmo_engine_transfer_publish(nmo_engine_t *engine,
    nmo_engine_checkpoint_t *root, uint64_t lineage, const nmo_engine_transfer_codec_t *codec,
    size_t *bytes, nmo_engine_transfer_status_t *status, nmo_engine_checkpoint_stats_t *stats,
    nmo_engine_checkpoint_t **undo);
NMO_API bool nmo_engine_transfer_apply(nmo_engine_t *engine,
    const nmo_engine_checkpoint_t *root, uint64_t lineage, const nmo_engine_transfer_t *packet);
/* Same contract as checkpoint_restore_timed's exact source. The exclusive
 * owner must know that all live stores still equal this saved root. Use
 * transfer_apply after any intervening mutation, even without a frame. */
NMO_API bool nmo_engine_transfer_apply_saved_root(nmo_engine_t *engine,
    const nmo_engine_checkpoint_t *root, uint64_t lineage, const nmo_engine_transfer_t *packet);
NMO_API void nmo_engine_transfer_release(nmo_engine_transfer_t *packet);
#endif

#else
typedef struct nmo_engine_checkpoint_provider nmo_engine_checkpoint_provider_t;
#endif
#endif
