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

#else
typedef struct nmo_engine_checkpoint_provider nmo_engine_checkpoint_provider_t;
#endif
#endif
