#ifndef NMO_MEMORY_REGION_INTERNAL_H
#define NMO_MEMORY_REGION_INTERNAL_H

#include "region/nmo_memory_region.h"

nmo_region_image_t *nmo_memory_region_capture_relative(nmo_memory_region_t *region,
                                                       const nmo_region_image_t *root);
/* Called only for a newly captured full root, before any live mutation. */
void nmo_region_image_track_root(nmo_region_image_t *root);
bool nmo_region_image_belongs(const nmo_region_image_t *image, const nmo_memory_region_t *region);
size_t nmo_region_image_bytes(const nmo_region_image_t *image);
size_t nmo_region_image_size(const nmo_region_image_t *image);
bool nmo_region_image_matches(nmo_memory_region_t *region, const nmo_region_image_t *image);
/* Owner-thread commit following preparation, with no intervening prepare.
 * source may be supplied only when live bytes still equal that saved image. */
void nmo_memory_region_commit(nmo_memory_region_t *region, const nmo_region_image_t *image,
                              const nmo_region_image_t *source);
size_t nmo_memory_region_buffer_bytes(const nmo_memory_region_t *region);
#endif
