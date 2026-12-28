#include "memory_region_internal.h"
#include "region_patch.h"
#ifdef NMO_COW_ENABLED
#include "../../deps/lz4/lz4.h"
#endif
#include "../platform/checkpoint_pages.h"
#include "platform/nmo_platform.h"

#include <stdlib.h>
#include <string.h>

/* Offset zero is the null free-list link. All block starts and spans are
 * size_t aligned. The word before an aligned payload locates its block. */
typedef struct region_header {
    size_t top, first_free;
} region_header_t;

typedef struct region_block {
    size_t span, next_free;
} region_block_t;

struct nmo_memory_region {
    unsigned char *base;
    size_t capacity, reserved, committed, page, refs;
    uint64_t restore_generation;
    nmo_allocator_t allocator;
    nmo_page_overlay_t *overlay;
    const nmo_region_image_t *prepared;
    nmo_checkpoint_buffer_t engine_buffer, encode_scratch, previous_buffer;
};

struct nmo_region_image {
    nmo_memory_region_t *owner;
    size_t size;
    const nmo_region_image_t *root; /* retained by the engine checkpoint */
    nmo_region_patch_t patch;
    bool projection, tracked;
    size_t mapped;
    unsigned char *bytes;
#ifdef NMO_COW_ENABLED
    const nmo_region_image_t *basis;
    size_t changed_count;
    size_t *changed;
#endif
};

/* A block this large starts on a patch line (see region_allocate). */
#define REGION_LINE_ALIGNED_SIZE 1024u

static size_t round_up(size_t value, size_t unit) {
    if (unit == 0 || value > SIZE_MAX - (unit - 1))
        return 0;
    return (value + unit - 1) / unit * unit;
}

static bool commit_to(nmo_memory_region_t *r, size_t end) {
    if (end > r->capacity)
        return false;
    if (end <= r->committed)
        return true;
    size_t pages = round_up(end, r->page);
    if (!nmo_platform_commit_pages(r->base + r->committed, pages - r->committed))
        return false;
    r->committed = pages;
    return true;
}

static region_block_t *block_at(nmo_memory_region_t *r, size_t offset) {
    return (region_block_t *)(void *)(r->base + offset);
}

static void *region_allocate(void *ctx, size_t size, size_t alignment) {
    nmo_memory_region_t *r = ctx;
    if (alignment == 0)
        alignment = NMO_MAX_ALIGN;
    if (!size || (alignment & (alignment - 1)))
        return NULL;
    /* A checkpoint records the changed lines of the region. A large block, such as an
     * engine's table of runtime objects, starts on a line, so its fixed-size entries
     * cover the same lines wherever earlier allocations left the block, and a frame's
     * writes dirty no more lines than the entries need. Smaller blocks keep their
     * alignment: padding them would cost more memory than it saves. */
    if (size >= REGION_LINE_ALIGNED_SIZE && alignment < NMO_REGION_PATCH_LINE)
        alignment = NMO_REGION_PATCH_LINE;
    region_header_t *h = (region_header_t *)(void *)r->base;
    size_t *link = &h->first_free;
    for (;;) {
        bool extend = *link == 0;
        size_t start = extend ? h->top : *link;
        size_t space = extend ? r->capacity - start : block_at(r, start)->span;
        size_t prefix = sizeof(region_block_t) + sizeof(size_t);
        size_t padding = (0u - ((uintptr_t)(r->base + start) + prefix)) & (alignment - 1);
        size_t overhead = prefix + padding;
        size_t span = 0;
        if (space >= overhead && size <= space - overhead)
            span = round_up(overhead + size, sizeof(size_t));
        if (span && span <= space) {
            if (extend) {
                if (!commit_to(r, start + span))
                    return NULL;
                h->top = start + span;
            } else {
                region_block_t *block = block_at(r, start);
                size_t next = block->next_free;
                if (space - span >= prefix + sizeof(size_t)) {
                    region_block_t *tail = block_at(r, start + span);
                    *tail = (region_block_t){space - span, next};
                    *link = start + span;
                } else {
                    span = space;
                    *link = next;
                }
            }
            memset(r->base + start, 0, span);
            block_at(r, start)->span = span;
            unsigned char *data = r->base + start + overhead;
            memcpy(data - sizeof(start), &start, sizeof(start));
            return data;
        }
        if (extend)
            return NULL;
        link = &block_at(r, start)->next_free;
    }
}

static void region_free(void *ctx, void *ptr) {
    if (!ptr)
        return;
    nmo_memory_region_t *r = ctx;
    region_header_t *h = (region_header_t *)(void *)r->base;
    size_t start;
    memcpy(&start, (unsigned char *)ptr - sizeof(start), sizeof(start));
    region_block_t *block = block_at(r, start);
    size_t *link = &h->first_free;
    /* 'previous_link' links to the preceding block, for trimming a merged tail. */
    size_t *previous_link = NULL;
    while (*link && *link < start) {
        previous_link = link;
        link = &block_at(r, *link)->next_free;
    }
    if (*link && start + block->span == *link) {
        region_block_t *next = block_at(r, *link);
        block->span += next->span;
        *link = next->next_free;
    }
    block->next_free = *link;
    *link = start;
    if (previous_link) {
        region_block_t *previous = block_at(r, *previous_link);
        if (*previous_link + previous->span == start) {
            previous->span += block->span;
            previous->next_free = block->next_free;
            link = previous_link;
            start = *link;
            block = previous;
        }
    }
    if (start + block->span == h->top) {
        *link = 0;
        h->top = start;
    }
}

nmo_memory_region_t *nmo_memory_region_create(size_t capacity) {
    if (capacity < sizeof(region_header_t))
        return NULL;
    size_t page = nmo_platform_page_size();
    size_t reserved = round_up(capacity, page);
    if (!reserved)
        return NULL;
    nmo_memory_region_t *r = calloc(1, sizeof(*r));
    if (!r)
        return NULL;
    r->base = nmo_platform_reserve_pages(reserved);
    r->reserved = reserved;
    r->capacity = capacity;
    r->page = page;
    r->refs = 1;
    if (!r->base || !commit_to(r, sizeof(region_header_t))) {
        nmo_memory_region_destroy(r);
        return NULL;
    }
    ((region_header_t *)(void *)r->base)->top = sizeof(region_header_t);
    r->allocator = nmo_allocator_custom(region_allocate, region_free, r);
    return r;
}

void nmo_memory_region_destroy(nmo_memory_region_t *r) {
    if (!r)
        return;
    nmo_platform_forget_overlay(&r->overlay, NULL);
    if (r->base)
        nmo_platform_release_pages(r->base, r->reserved);
    free(r->previous_buffer.data);
    free(r->engine_buffer.data);
    free(r->encode_scratch.data);
    r->base = NULL;
    if (--r->refs == 0)
        free(r);
}

nmo_allocator_t *nmo_memory_region_get_allocator(nmo_memory_region_t *r) {
    return r ? &r->allocator : NULL;
}

size_t nmo_memory_region_used(const nmo_memory_region_t *r) {
    return r && r->base ? ((const region_header_t *)(const void *)r->base)->top : 0;
}

nmo_region_image_t *nmo_region_image_create(nmo_memory_region_t *r) {
    return nmo_memory_region_capture_relative(r, NULL);
}

#ifdef NMO_COW_ENABLED
static void *value_buffer(nmo_memory_region_t *region, size_t bytes);

/* Give the schema a contiguous local address space. Unchanged pages can
 * share the immutable encoding root on platforms with copy-on-write maps. */
nmo_region_image_t *nmo_region_derive(nmo_memory_region_t *r, const nmo_region_image_t *root)
{
    if (!root || root->root || root->basis || root->owner != r || r->refs == SIZE_MAX) return NULL;
    size_t size = nmo_memory_region_used(r);
    if (size < root->size) return NULL;
    size_t mapped = round_up(size, r->page);
    if (!mapped) return NULL;
    nmo_region_image_t *image = calloc(1, sizeof(*image));
    if (!image) return NULL;
    image->owner = r;
    ++r->refs;
    image->basis = root;
    image->size = size;
    image->mapped = mapped;
    image->changed = calloc(mapped / r->page, sizeof(size_t));
    image->bytes = nmo_platform_reserve_pages(mapped);
    if (!image->changed || !image->bytes || !nmo_platform_commit_pages(image->bytes, mapped)) {
        nmo_region_image_destroy(image);
        return NULL;
    }
    nmo_platform_copy_pages(image->bytes, root->bytes, root->size, r->page);
    for (size_t at = 0; at < size; at += r->page) {
        size_t n = size - at < r->page ? size - at : r->page;
        if (at + n <= root->size && !memcmp(root->bytes + at, r->base + at, n)) continue;
        image->changed[image->changed_count++] = at;
        memcpy(image->bytes + at, r->base + at, n);
    }
    return image;
}
#endif

/* Only prepared scratch belongs to a known image. Keep it disjoint
 * from the next encode/decode, even on a rejected restore. */
static const nmo_region_patch_t *take_prepared(nmo_memory_region_t *r,
                                               const nmo_region_image_t *root) {
    const nmo_region_image_t *image = r->prepared;
    r->prepared = NULL;
    if (!image || image->root != root || !image->patch.pages)
        return NULL;
    nmo_checkpoint_buffer_t spare = r->previous_buffer;
    r->previous_buffer = r->engine_buffer;
    r->engine_buffer = spare;
    return &image->patch;
}

static nmo_region_image_t *capture_region(nmo_memory_region_t *r,
                                          const nmo_region_image_t *root, bool projection) {
    if (root && (root->owner != r || root->root))
        return NULL;
    size_t size = nmo_memory_region_used(r);
    if (!size || size > SIZE_MAX - sizeof(nmo_region_image_t) || r->refs == SIZE_MAX)
        return NULL;
    nmo_region_image_t *image = calloc(1, sizeof(*image));
    if (!image)
        return NULL;
    image->projection = projection;
    image->owner = r;
    image->size = size;
    image->root = root;
    if (root) {
        if (size < sizeof(region_header_t) || size > r->committed || size > r->capacity ||
            size % sizeof(size_t)) {
            free(image);
            return NULL;
        }
        size_t tracked_bytes;
        const nmo_region_image_t *tracked = root;
#ifdef NMO_COW_ENABLED
        if (projection && root->basis) tracked = root->basis;
#endif
        const size_t *slots =
            nmo_platform_capture_page_set(&r->overlay, r->base, tracked->bytes, &tracked_bytes);
#ifdef NMO_COW_ENABLED
        /* A page clean against the sector can still differ from a copy.
         * The union belongs to directory-only scratch, never the tracker. */
        if (tracked != root && slots && tracked_bytes) {
            size_t bytes = tracked_bytes / r->page * sizeof(*slots);
            size_t *combined = value_buffer(r, bytes);
            if (combined) {
                memcpy(combined, slots, bytes);
                for (size_t i = 0; i < root->changed_count && root->changed[i] < tracked_bytes; ++i)
                    combined[root->changed[i] / r->page] = 1;
            } else tracked_bytes = 0;
            slots = combined;
        }
#endif
        const nmo_region_patch_t *previous = take_prepared(r, root);
        const unsigned char *decoded = previous ? r->previous_buffer.data : NULL;
        nmo_patch_policy_t policy = NMO_PATCH_PREFER_WORDS;
#ifdef NMO_COMPACT_CHECKPOINTS
        policy = NMO_PATCH_SHARE_PAGES;
#endif
        if (!nmo_region_patch_encode_reusing(
                &image->patch, root->bytes, root->size, r->base, size, slots, tracked_bytes,
                r->page, projection ? NMO_PATCH_DIRECTORY : policy,
                &r->engine_buffer, &r->encode_scratch, previous, decoded)) {
            nmo_region_patch_free(&image->patch);
            free(image);
            return NULL;
        }
    } else {
        image->mapped = round_up(size, r->page);
        image->bytes = nmo_platform_reserve_pages(image->mapped);
        if (!image->bytes || !nmo_platform_commit_pages(image->bytes, image->mapped)) {
            if (image->bytes)
                nmo_platform_release_pages(image->bytes, image->mapped);
            free(image);
            return NULL;
        }
        memcpy(image->bytes, r->base, size);
    }
    ++r->refs;
    if (root && !projection)
        r->prepared = image;
    return image;
}

nmo_region_image_t *nmo_memory_region_capture_relative(nmo_memory_region_t *r,
                                                       const nmo_region_image_t *root) {
    return capture_region(r, root, false);
}

#ifdef NMO_COW_ENABLED
nmo_region_image_t *nmo_region_project_changes(nmo_memory_region_t *r,
                                               const nmo_region_image_t *root) {
    return root ? capture_region(r, root, true) : NULL;
}
#endif

/* Zero slots are the platform's proof that this page is still mapped
 * to the root. Check every other byte, including an untracked tail. */
typedef struct root_view {
    const unsigned char *live, *base;
    const size_t *slots;
    size_t tracked, page;
} root_view_t;

static root_view_t root_view(nmo_memory_region_t *r, const unsigned char *base)
{
    root_view_t view = {.live = r->base, .base = base, .page = r->page};
    view.slots = nmo_platform_capture_page_set(&r->overlay, r->base, base, &view.tracked);
    return view;
}

static bool matches_root(const root_view_t *v, size_t pos, size_t end)
{
    while (pos < end && pos < v->tracked) {
        size_t page = pos / v->page;
        size_t next = (page + 1) * v->page;
        if (next > end) next = end;
        if (v->slots[page] && memcmp(v->live + pos, v->base + pos, next - pos)) return false;
        pos = next;
    }
    return pos == end || !memcmp(v->live + pos, v->base + pos, end - pos);
}

#ifdef NMO_COW_ENABLED
static void *value_buffer(nmo_memory_region_t *region, size_t bytes)
{
    nmo_checkpoint_buffer_t *buf = &region->encode_scratch;
    if (buf->capacity < bytes) {
        void *next = realloc(buf->data, bytes);
        if (!next) return NULL;
        buf->data = next;
        buf->capacity = bytes;
    }
    return buf->data;
}

const void *nmo_region_pack_values(nmo_memory_region_t *region, const void *raw,
                                    size_t bytes, size_t *packed)
{
    if (!region || !raw || !packed || bytes < 2 || bytes > LZ4_MAX_INPUT_SIZE) return NULL;
    void *dst = value_buffer(region, bytes);
    if (!dst) return NULL;
    int n = LZ4_compress_fast(raw, dst, (int)bytes, (int)bytes - 1, 6);
    if (n <= 0) return NULL;
    *packed = (size_t)n;
    return dst;
}

const void *nmo_region_unpack_values(nmo_memory_region_t *region, const void *src,
                                      size_t packed, size_t bytes)
{
    if (!region || !src || !packed || packed >= bytes || bytes > LZ4_MAX_INPUT_SIZE) return NULL;
    void *dst = value_buffer(region, bytes);
    if (!dst || LZ4_decompress_safe(src, dst, (int)packed, (int)bytes) != (int)bytes) return NULL;
    return dst;
}

bool nmo_region_visit_saved_changes(const nmo_region_image_t *image,
                                    nmo_region_change_fn visit, void *ctx)
{
    if (!image || !visit || !image->root || !image->root->bytes ||
        image->root->owner != image->owner || image->size != image->root->size ||
        image->size != nmo_memory_region_used(image->owner)) return false;
    for (size_t i = 0; i < image->patch.count; ++i) {
        const nmo_region_tile_t *tile = &image->patch.tiles[i];
        size_t tile_start = (size_t)tile->index * 64 * NMO_REGION_PATCH_LINE;
        uint64_t mask = tile->lines;
        while (mask) {
            /* Remove one run of set bits. Addition carries through the run,
             * including a run ending at bit 63, without a full-width shift. */
            uint64_t low = mask & (0 - mask);
            size_t first = tile_start + nmo_patch_line_index(mask) * NMO_REGION_PATCH_LINE;
            uint64_t after = mask + low;
            size_t at = tile_start + (after ? nmo_patch_line_index(after) : 64u) * NMO_REGION_PATCH_LINE;
            mask &= after;
            if (first >= image->size) return false;
            size_t end = at < image->size ? at : image->size;
            if (!visit(ctx, image->owner->base + first, image->root->bytes + first, end - first))
                return false;
        }
    }
    return true;
}

const void *nmo_region_root_field(const nmo_region_image_t *root, const void *data, size_t size) {
    if (!root || root->root || !root->bytes) return NULL;
    size_t at = (uintptr_t)data - (uintptr_t)root->owner->base;
    if (at > root->size || size > root->size - at) return NULL;
    return root->bytes + at;
}

/* Verify every gap against the sender's own root. This proof deliberately
 * includes allocator metadata, unused capacity and bytes after the last
 * field. An unmodelled mutation must never turn into a portable patch. */
bool nmo_region_project_fields(const nmo_memory_region_t *r, const nmo_region_image_t *child,
                               nmo_region_field_t *fields, size_t count) {
    if (!r || !child || !child->root || !fields || child->owner != r ||
        child->root->owner != r || !child->root->bytes || child->size != child->root->size ||
        nmo_memory_region_used(r) != child->size)
        return false;
    const unsigned char *root = child->root->bytes;
    root_view_t view = root_view(child->owner, root);
    size_t pos = 0;
    for (size_t i = 0; i < count; ++i) {
        size_t at = (uintptr_t)fields[i].data - (uintptr_t)r->base;
        size_t n = fields[i].size;
        if (at < pos || at > child->size || n > child->size - at ||
            !matches_root(&view, pos, at)) return false;
        fields[i].before = root + at;
        pos = at + n;
    }
    return matches_root(&view, pos, child->size);
}
#endif

void nmo_region_image_track_root(nmo_region_image_t *root) {
    nmo_memory_region_t *r = root->owner;
    nmo_platform_track_root_pages(&r->overlay, r->base, root->bytes, root->size, r->page);
    root->tracked = r->overlay != NULL;
}

bool nmo_region_image_belongs(const nmo_region_image_t *image, const nmo_memory_region_t *region) {
    return image && region && image->owner == region;
}

size_t nmo_region_image_bytes(const nmo_region_image_t *image) {
    size_t bytes = image->mapped + nmo_platform_heap_bytes(image, sizeof(*image)) +
                   nmo_region_patch_bytes(&image->patch);
#ifdef NMO_COW_ENABLED
    if (image->changed)
        bytes += nmo_platform_heap_bytes(image->changed,
                                         image->mapped / image->owner->page * sizeof(size_t));
#endif
    return bytes;
}

size_t nmo_region_image_size(const nmo_region_image_t *image) {
    return image->size;
}

size_t nmo_memory_region_buffer_bytes(const nmo_memory_region_t *r) {
    return nmo_platform_overlay_bytes(r->overlay) +
           nmo_platform_heap_bytes(r->previous_buffer.data, r->previous_buffer.capacity) +
           nmo_platform_heap_bytes(r->engine_buffer.data, r->engine_buffer.capacity) +
           nmo_platform_heap_bytes(r->encode_scratch.data, r->encode_scratch.capacity);
}

nmo_status_t nmo_memory_region_prepare(nmo_memory_region_t *r, const nmo_region_image_t *image) {
    if (!r || !image)
        return NMO_ERR_INVALID_ARGUMENT;
    if (image->projection || !r->base || !nmo_region_image_belongs(image, r))
        return NMO_ERR_INVALID_STATE;
    if (image->size < sizeof(region_header_t) || image->size > r->committed ||
        image->size > r->capacity)
        return NMO_ERR_VALIDATION_FAILED;
    if (r->prepared == image)
        return NMO_OK;

    const unsigned char *bytes = image->bytes;
    if (image->root) {
        const nmo_region_patch_t *patch = &image->patch;
        const nmo_region_patch_t *previous = take_prepared(r, image->root);
        nmo_status_t status = nmo_region_patch_prepare_reusing(
            patch, image->root->size, image->size, &r->engine_buffer, previous,
            previous ? r->previous_buffer.data : NULL);
        if (status != NMO_OK)
            return status;
        bytes = image->root->bytes;
        if (patch->count && patch->tiles[0].index == 0 && (patch->tiles[0].lines & 1)) {
            bytes = patch->encoding == NMO_REGION_PATCH_RAW ? patch->data : r->engine_buffer.data;
        }
    }
    region_header_t h;
    memcpy(&h, bytes, sizeof(h));
    if (h.top != image->size || h.top % sizeof(size_t))
        return NMO_ERR_VALIDATION_FAILED;
    if (image->root)
        r->prepared = image;
    return NMO_OK;
}

bool nmo_region_image_matches(nmo_memory_region_t *r, const nmo_region_image_t *image) {
    if (nmo_memory_region_prepare(r, image) != NMO_OK || image->size != nmo_memory_region_used(r))
        return false;
    const nmo_region_image_t *base = image->root ? image->root : image;
    root_view_t view = root_view(r, base->bytes);
    const nmo_region_patch_t *patch = &image->patch;
    const unsigned char *lines = patch->encoding == NMO_REGION_PATCH_RAW ?
                                 patch->data : r->engine_buffer.data;
    size_t pos = 0;
    /* Compare the prepared replacement lines directly, without allocating
     * and reconstructing an entire engine for every relative child. */
    for (size_t i = 0; i < patch->count; ++i) {
        const nmo_region_tile_t *tile = &patch->tiles[i];
        size_t at = (size_t)tile->index * 64 * NMO_REGION_PATCH_LINE;
        for (uint64_t mask = tile->lines; mask; mask >>= 1, at += NMO_REGION_PATCH_LINE) {
            if (!(mask & 1)) continue;
            if (at > image->size || (pos < at && (at > base->size || !matches_root(&view, pos, at))))
                return false;
            size_t length = image->size - at;
            if (length > NMO_REGION_PATCH_LINE) length = NMO_REGION_PATCH_LINE;
            if (memcmp(r->base + at, lines, length)) return false;
            lines += length;
            pos = at + length;
        }
    }
    return pos == image->size ||
           (image->size <= base->size && matches_root(&view, pos, image->size));
}

uint64_t nmo_memory_region_restore_generation(const nmo_memory_region_t *r) {
    return r ? r->restore_generation : 0;
}

void nmo_memory_region_commit(nmo_memory_region_t *r, const nmo_region_image_t *image,
                              const nmo_region_image_t *source) {
#ifdef NMO_COW_ENABLED
    if (source && image->basis == source) {
        for (size_t i = 0; i < image->changed_count; ++i) {
            size_t at = image->changed[i], n = image->size - at;
            memcpy(r->base + at, image->bytes + at, n < r->page ? n : r->page);
        }
        ++r->restore_generation;
        return;
    }
#endif
    const nmo_region_image_t *base = image->root ? image->root : image;
    size_t shared = image->size < base->size ? image->size : base->size;
    /* After compaction the current state can be an exact saved child
     * while the overlay still belonged to its retired original image.
     * Re-arm before taking the mask-only path, even at a saved boundary. */
    if (!r->overlay && base->tracked) {
        nmo_platform_copy_pages(r->base, base->bytes, base->size, r->page);
        nmo_platform_track_root_pages(&r->overlay, r->base, base->bytes, base->size, r->page);
    } else if (source && (source == base || source->root == base)) {
        /* Directory-only projections are sources, never destinations. */
        nmo_region_patch_undo(&source->patch, source->size, &image->patch, base->bytes,
                              base->size, r->base, image->size);
    } else {
        /* A shorter child must not resize the tracked overlay. Root bytes
         * are committed for this region's lifetime. The restored header
         * sets the watermark and any later extension is zero-initialized. */
        size_t length = base->tracked ? base->size : shared;
        nmo_platform_restore_pages(&r->overlay, r->base, base->bytes, length, r->page);
    }
    /* prepare verified that the patch covers every byte above the root. */
    nmo_region_patch_apply(&image->patch, &r->engine_buffer, r->base, image->size);
    ++r->restore_generation;
}

nmo_status_t nmo_memory_region_restore(nmo_memory_region_t *r, const nmo_region_image_t *image) {
    nmo_status_t status = nmo_memory_region_prepare(r, image);
    if (status != NMO_OK)
        return status;
    nmo_memory_region_commit(r, image, NULL);
    return NMO_OK;
}

void nmo_region_image_destroy(nmo_region_image_t *image) {
    if (!image)
        return;
    if (image->owner->prepared == image)
        image->owner->prepared = NULL;
    if (image->bytes)
        nmo_platform_forget_overlay(&image->owner->overlay, image->bytes);
    if (--image->owner->refs == 0)
        free(image->owner);
    if (image->bytes)
        nmo_platform_release_pages(image->bytes, image->mapped);
    nmo_region_patch_free(&image->patch);
#ifdef NMO_COW_ENABLED
    free(image->changed);
#endif
    free(image);
}
