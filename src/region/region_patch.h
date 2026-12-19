#ifndef NMO_REGION_PATCH_H
#define NMO_REGION_PATCH_H

#include "core/nmo_error.h"
#include <stdint.h>

/* An owner-thread scratch buffer shared across immutable images. */
typedef struct nmo_checkpoint_buffer {
    size_t capacity;
    unsigned char *data;
} nmo_checkpoint_buffer_t;

/* The unit a patch records: one changed line of a region. */
#define NMO_REGION_PATCH_LINE 64u

/* Index of the first set bit in a nonempty line mask. */
static inline uint32_t nmo_patch_line_index(uint64_t mask) {
#if defined(__GNUC__) || defined(__clang__)
    return (uint32_t)__builtin_ctzll(mask);
#else
    uint32_t i = 0;
    while (!(mask & 1)) {
        ++i;
        mask >>= 1;
    }
    return i;
#endif
}

/* One bit per 64-byte line of a 4 KiB tile. The immutable directory also
 * identifies bytes to undo when moving directly between two saved images. */
typedef struct nmo_region_tile {
    uint64_t lines;
    uint32_t index;
} nmo_region_tile_t;

typedef enum nmo_region_patch_encoding {
    NMO_REGION_PATCH_RAW,
    NMO_REGION_PATCH_LZ4,
    NMO_REGION_PATCH_PAGES,
    NMO_REGION_PATCH_WORDS
} nmo_region_patch_encoding_t;

typedef struct nmo_region_patch {
    nmo_region_tile_t *tiles;
    size_t count, raw_size, stored_size;
    struct nmo_patch_page **pages;
    unsigned char *data;
    nmo_region_patch_encoding_t encoding;
} nmo_region_patch_t;

typedef enum nmo_patch_policy {
    NMO_PATCH_COMPACT,
    NMO_PATCH_PREFER_WORDS,
    NMO_PATCH_PREFER_RAW,
    NMO_PATCH_SHARE_PAGES,
    NMO_PATCH_DIRECTORY /* changed lines only, not a restorable patch */
} nmo_patch_policy_t;

/* Zero slots below tracked_bytes certify equality to the immutable base.
 * A zero tracked length requests a full scan. */
bool nmo_region_patch_encode(nmo_region_patch_t *patch, const unsigned char *base, size_t base_size,
                             const unsigned char *target, size_t size, const size_t *slots,
                             size_t tracked_bytes, size_t page_size);
/* Engine snapshots may trade a bounded amount of storage for faster preparation. */
bool nmo_region_patch_encode_fast(nmo_region_patch_t *patch, const unsigned char *base,
                                  size_t base_size, const unsigned char *target, size_t size,
                                  const size_t *slots, size_t tracked_bytes, size_t page_size);
/* Encode using owner-thread scratch buffers. On success raw_scratch (if non-NULL)
 * holds the unpacked changed lines ready for nmo_region_patch_apply. */
bool nmo_region_patch_encode_with_scratch(nmo_region_patch_t *patch, const unsigned char *base,
                                          size_t base_size, const unsigned char *target,
                                          size_t size, const size_t *slots, size_t tracked_bytes,
                                          size_t page_size, nmo_patch_policy_t policy,
                                          nmo_checkpoint_buffer_t *raw_scratch,
                                          nmo_checkpoint_buffer_t *comp_scratch);
/* The previous image and its decoded bytes are an optional owner-thread
 * hint. Shared blocks retain their own storage independently of that image. */
bool nmo_region_patch_encode_reusing(nmo_region_patch_t *patch, const unsigned char *base,
                                      size_t base_size, const unsigned char *target, size_t size,
                                      const size_t *slots, size_t tracked_bytes, size_t page_size,
                                      nmo_patch_policy_t policy, nmo_checkpoint_buffer_t *raw_scratch,
                                      nmo_checkpoint_buffer_t *comp_scratch,
                                      const nmo_region_patch_t *previous, const unsigned char *decoded);
nmo_status_t nmo_region_patch_prepare(const nmo_region_patch_t *patch, size_t base_size,
                                      size_t size, nmo_checkpoint_buffer_t *buffer);
nmo_status_t nmo_region_patch_prepare_reusing(
    const nmo_region_patch_t *patch, size_t base_size, size_t size, nmo_checkpoint_buffer_t *buffer,
    const nmo_region_patch_t *previous, const unsigned char *decoded);
void nmo_region_patch_apply(const nmo_region_patch_t *patch, const nmo_checkpoint_buffer_t *buffer,
                            unsigned char *destination, size_t size);
/* Restore root bytes omitted by the target when destination still contains source.
 * Only the source directory and watermark are needed. Apply the prepared target next. */
void nmo_region_patch_undo(const nmo_region_patch_t *source, size_t source_size,
                           const nmo_region_patch_t *target, const unsigned char *base,
                           size_t base_size, unsigned char *destination, size_t size);
void nmo_region_patch_free(nmo_region_patch_t *patch);
size_t nmo_region_patch_bytes(const nmo_region_patch_t *patch);
#endif
