/**
 * @file nmo_memory_region.h
 * @brief Fixed-address allocation and same-world checkpoint images.
 */
#ifndef NMO_MEMORY_REGION_H
#define NMO_MEMORY_REGION_H

#include "core/nmo_allocator.h"
#include "core/nmo_error.h"

#define NMO_MEMORY_REGION_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_MEMORY_REGION_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

#ifdef NMO_HAS_CHECKPOINTS
/** @brief Fixed-address storage. Serialize operations and image disposal on its owner thread. */
typedef struct nmo_memory_region nmo_memory_region_t;
/** @brief Immutable image of a quiescent region. */
typedef struct nmo_region_image nmo_region_image_t;

/**
 * @brief Reserve a region and initialize its allocator.
 * @param capacity Maximum used bytes including allocator metadata.
 * @return Owned region, or NULL if the capacity is invalid or reservation fails.
 */
NMO_API nmo_memory_region_t *nmo_memory_region_create(size_t capacity);
/**
 * @brief Release the region and invalidate its allocator and all live allocations.
 * @param region Owned region, or NULL. Its images may still be destroyed afterwards.
 */
NMO_API void nmo_memory_region_destroy(nmo_memory_region_t *region);
/**
 * @brief Borrow the allocator that allocates inside the region.
 * @param region Live region.
 * @return Borrow valid through region destruction, or NULL for a NULL region.
 */
NMO_API nmo_allocator_t *nmo_memory_region_get_allocator(nmo_memory_region_t *region);
/**
 * @brief Read the current allocation watermark.
 * @param region Live region.
 * @return Used bytes including metadata, or zero for a NULL region.
 */
NMO_API size_t nmo_memory_region_used(const nmo_memory_region_t *region);
/**
 * @brief Capture all used bytes at a quiescent boundary.
 * @param region Live region. The caller owns the lifetimes of external pointers in the image.
 * @return Owned image to pass to nmo_region_image_destroy(), or NULL on failure.
 */
NMO_API nmo_region_image_t *nmo_region_image_create(nmo_memory_region_t *region);
/**
 * @brief Check an image and prepare the region's transient decode buffer.
 * @param region Destination region. Its live bytes and watermark are preserved.
 * @param image Image captured from this region.
 * @return NMO_OK, NMO_ERR_INVALID_ARGUMENT for NULL, NMO_ERR_INVALID_STATE for a foreign
 *         region, NMO_ERR_VALIDATION_FAILED for invalid data, or NMO_ERR_NOMEM.
 */
NMO_API nmo_status_t nmo_memory_region_prepare(nmo_memory_region_t *region,
                                               const nmo_region_image_t *image);
/**
 * @brief Prepare the image and restore the live region at its original address.
 * @param region Destination region at a quiescent boundary.
 * @param image Image captured from this region.
 * @return The status from nmo_memory_region_prepare(). Failure preserves the live region.
 */
NMO_API nmo_status_t nmo_memory_region_restore(nmo_memory_region_t *region,
                                               const nmo_region_image_t *image);
/**
 * @brief Release the image and all of its private storage.
 * @param image Owned image, or NULL.
 */
NMO_API void nmo_region_image_destroy(nmo_region_image_t *image);
#endif

#ifdef __cplusplus
}
#endif
#endif
