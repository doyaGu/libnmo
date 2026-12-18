/** @file nmo_memory_region_checkpoint.h Two-phase and relative checkpoint image operations. */

#ifndef NMO_MEMORY_REGION_CHECKPOINT_H
#define NMO_MEMORY_REGION_CHECKPOINT_H

#include "region/nmo_memory_region.h"

#define NMO_MEMORY_REGION_CHECKPOINT_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_EXCLUDED
#define NMO_MEMORY_REGION_CHECKPOINT_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

#ifdef NMO_HAS_CHECKPOINTS
NMO_API nmo_region_image_t *nmo_memory_region_capture_relative(nmo_memory_region_t *region,
                                                               const nmo_region_image_t *root);
#ifdef NMO_COW_ENABLED
/* Create a worker-local full view of the current layout, sharing unchanged
 * pages where supported. The caller must keep the original full root alive
 * until the view and all its projections are released. No nested views. */
NMO_API nmo_region_image_t *nmo_region_derive(nmo_memory_region_t *region,
                                               const nmo_region_image_t *root);
/* Transient change directory for visit_saved_changes. Cannot be restored. */
NMO_API nmo_region_image_t *nmo_region_project_changes(nmo_memory_region_t *region,
                                                       const nmo_region_image_t *root);
/* A source-local view for proving coverage. Never send either address. */
typedef struct nmo_region_field {
    void *data;
    size_t size;
    const void *before; /* borrowed until the local root is released */
} nmo_region_field_t;
/* Walk only changed cache-line runs of a saved, equal-size relative image.
 * The owner guarantees that the live world still equals the image. */
typedef bool (*nmo_region_change_fn)(void *ctx, const unsigned char *live,
                                     const unsigned char *before, size_t length);
NMO_API bool nmo_region_visit_saved_changes(const nmo_region_image_t *image,
                                             nmo_region_change_fn visit, void *ctx);
/* Borrowed codec workspace, invalidated by the next capture or codec call
 * on this region. Pack only returns a block when it saves space. */
NMO_API const void *nmo_region_pack_values(nmo_memory_region_t *region, const void *raw,
                                            size_t bytes, size_t *packed);
NMO_API const void *nmo_region_unpack_values(nmo_memory_region_t *region, const void *src,
                                              size_t packed, size_t bytes);
/* Borrow a field of the owner's full image for comparison only. */
NMO_API const void *nmo_region_root_field(const nmo_region_image_t *root, const void *data, size_t size);
NMO_API bool nmo_region_project_fields(const nmo_memory_region_t *region,
    const nmo_region_image_t *child, nmo_region_field_t *fields, size_t count);
#endif
NMO_API void nmo_region_image_track_root(nmo_region_image_t *root);
NMO_API bool nmo_region_image_belongs(const nmo_region_image_t *image, const nmo_memory_region_t *region);
NMO_API size_t nmo_region_image_bytes(const nmo_region_image_t *image);
NMO_API size_t nmo_region_image_size(const nmo_region_image_t *image);
NMO_API bool nmo_region_image_matches(nmo_memory_region_t *region, const nmo_region_image_t *image);
/** Host generation advanced only by successful image commits. */
NMO_API uint64_t nmo_memory_region_restore_generation(const nmo_memory_region_t *region);
NMO_API void nmo_memory_region_commit(nmo_memory_region_t *region, const nmo_region_image_t *image,
                                      const nmo_region_image_t *source);
NMO_API size_t nmo_memory_region_buffer_bytes(const nmo_memory_region_t *region);
#endif

#ifdef __cplusplus
}
#endif

#endif /* NMO_MEMORY_REGION_CHECKPOINT_H */
