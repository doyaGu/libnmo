#include "region_patch.h"
#include "checkpoint_words.h"
#include "../platform/platform.h"
#include "../../deps/lz4/lz4.h"

#include <stdlib.h>
#include <string.h>

enum { LINE = NMO_REGION_PATCH_LINE, TILE = LINE * 64 };

static size_t span_at(size_t size, size_t offset, size_t limit) {
    if (offset >= size)
        return 0;
    return size - offset < limit ? size - offset : limit;
}

static uint32_t line_index(uint64_t mask) {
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

static size_t lines_in(uint64_t mask) {
#if defined(__GNUC__) || defined(__clang__)
    return (size_t)__builtin_popcountll(mask);
#else
    size_t n = 0;
    while (mask) {
        mask &= mask - 1;
        ++n;
    }
    return n;
#endif
}

static bool save_tile(nmo_region_patch_t *patch, size_t *capacity, size_t index, uint64_t lines) {
    if (patch->count == *capacity) {
        size_t next = *capacity ? *capacity * 2 : 16;
        if (next <= *capacity || next > SIZE_MAX / sizeof(*patch->tiles))
            return false;
        nmo_region_tile_t *tiles = realloc(patch->tiles, next * sizeof(*tiles));
        if (!tiles)
            return false;
        patch->tiles = tiles;
        *capacity = next;
    }
    patch->tiles[patch->count++] = (nmo_region_tile_t){lines, (uint32_t)index};
    return true;
}

static bool encode(nmo_region_patch_t *patch, const unsigned char *base, size_t base_size,
                             const unsigned char *target, size_t size, const size_t *slots,
                             size_t tracked_bytes, size_t page_size, bool fast) {
    size_t capacity = 0;
    if (size && (size - 1) / TILE > UINT32_MAX)
        return false;
    if (tracked_bytes && (!slots || !page_size || page_size % TILE || tracked_bytes % page_size ||
                          tracked_bytes > base_size))
        return false;
    for (size_t pos = 0; pos < size;) {
        if (pos < tracked_bytes && !slots[pos / page_size]) {
            pos += span_at(size, pos, page_size - pos % page_size);
            continue;
        }
        size_t n = span_at(size, pos, TILE);
        if (span_at(base_size, pos, n) < n || memcmp(base + pos, target + pos, n)) {
            uint64_t lines = 0;
            for (size_t off = 0; off < n; off += LINE) {
                size_t length = span_at(n, off, LINE);
                if (span_at(base_size, pos + off, length) < length ||
                    memcmp(base + pos + off, target + pos + off, length)) {
                    lines |= UINT64_C(1) << (off / LINE);
                    patch->raw_size += length;
                }
            }
            if (!save_tile(patch, &capacity, pos / TILE, lines))
                return false;
        }
        pos += n;
    }
    if (!patch->count)
        return true;
    nmo_region_tile_t *exact = realloc(patch->tiles, patch->count * sizeof(*exact));
    if (!exact)
        return false;
    patch->tiles = exact;
    unsigned char *raw = malloc(patch->raw_size);
    if (!raw)
        return false;
    size_t used = 0;
    for (size_t i = 0; i < patch->count; ++i) {
        const nmo_region_tile_t *tile = &patch->tiles[i];
        for (uint64_t m = tile->lines; m; m &= m - 1) {
            size_t pos = (size_t)tile->index * TILE + line_index(m) * LINE;
            size_t n = span_at(size, pos, LINE);
            memcpy(raw + used, target + pos, n);
            used += n;
        }
    }
    patch->data = raw;
    patch->stored_size = patch->raw_size;
    if (used <= LZ4_MAX_INPUT_SIZE) {
        int bound = LZ4_compressBound((int)used);
        char *compressed = malloc((size_t)bound);
        if (!compressed)
            return false;
        int bytes = LZ4_compress_default((const char *)raw, compressed, (int)used, bound);
        if (fast && nmo_checkpoint_words_accelerated() && bytes > 0 && (size_t)bytes < used) {
            size_t word_size;
            /* Keep the LZ4 block whenever word coding would add more than 40 KiB. */
            size_t limit = (size_t)bytes + 40 * 1024;
            unsigned char *words = nmo_checkpoint_words_encode(raw, used, limit, &word_size);
            if (words) {
                free(raw);
                free(compressed);
                patch->data = words;
                patch->stored_size = word_size;
                patch->encoding = NMO_REGION_PATCH_WORDS;
                return true;
            }
        }
        if (bytes > 0 && (size_t)bytes < used) {
            unsigned char *data = realloc(compressed, (size_t)bytes);
            if (!data) {
                free(compressed);
                return false;
            }
            free(raw);
            patch->data = data;
            patch->encoding = NMO_REGION_PATCH_LZ4;
            patch->stored_size = (size_t)bytes;
        } else {
            free(compressed);
        }
    }
    return true;
}

bool nmo_region_patch_encode(nmo_region_patch_t *patch, const unsigned char *base, size_t base_size,
                             const unsigned char *target, size_t size, const size_t *slots,
                             size_t tracked_bytes, size_t page_size) {
    return encode(patch, base, base_size, target, size, slots, tracked_bytes, page_size, false);
}

bool nmo_region_patch_encode_fast(nmo_region_patch_t *patch, const unsigned char *base,
                                  size_t base_size, const unsigned char *target, size_t size,
                                  const size_t *slots, size_t tracked_bytes, size_t page_size) {
    return encode(patch, base, base_size, target, size, slots, tracked_bytes, page_size, true);
}

nmo_status_t nmo_region_patch_prepare(const nmo_region_patch_t *patch, size_t base_size,
                                      size_t size, nmo_checkpoint_buffer_t *buffer) {
    if (patch->count && !patch->tiles)
        return NMO_ERR_VALIDATION_FAILED;
    size_t raw = 0, extension = 0;
    for (size_t i = 0; i < patch->count; ++i) {
        const nmo_region_tile_t *tile = &patch->tiles[i];
        if (!size || tile->index > (size - 1) / TILE || !tile->lines ||
            (i && tile->index <= patch->tiles[i - 1].index))
            return NMO_ERR_VALIDATION_FAILED;
        size_t start = (size_t)tile->index * TILE;
        size_t n = span_at(size, start, TILE);
        if (start + n > base_size) {
            size_t shared = span_at(base_size, start, n);
            uint32_t first = (uint32_t)(shared / LINE);
            uint64_t required = UINT64_MAX >> (63 - (n - 1) / LINE);
            required &= UINT64_MAX << first;
            if ((tile->lines & required) != required)
                return NMO_ERR_VALIDATION_FAILED;
            extension += n - shared;
        }
        uint32_t last = (uint32_t)((n - 1) / LINE);
        if (last < 63 && tile->lines >> (last + 1))
            return NMO_ERR_VALIDATION_FAILED;
        size_t bytes = lines_in(tile->lines) * LINE;
        if (n % LINE && (tile->lines & (UINT64_C(1) << last)))
            bytes -= LINE - n % LINE;
        if (bytes > size - raw)
            return NMO_ERR_VALIDATION_FAILED;
        raw += bytes;
    }
    if (size > base_size && extension != size - base_size)
        return NMO_ERR_VALIDATION_FAILED;
    if (raw != patch->raw_size || patch->stored_size > raw || (raw && !patch->data))
        return NMO_ERR_VALIDATION_FAILED;
    if (patch->encoding == NMO_REGION_PATCH_RAW)
        return patch->stored_size == raw ? NMO_OK : NMO_ERR_VALIDATION_FAILED;
    if ((patch->encoding != NMO_REGION_PATCH_WORDS && patch->encoding != NMO_REGION_PATCH_LZ4) ||
        (patch->encoding == NMO_REGION_PATCH_LZ4 && raw > LZ4_MAX_INPUT_SIZE) ||
        !patch->stored_size || patch->stored_size == raw)
        return NMO_ERR_VALIDATION_FAILED;
    if (buffer->capacity < raw) {
        unsigned char *data = realloc(buffer->data, raw);
        if (!data)
            return NMO_ERR_NOMEM;
        buffer->data = data;
        buffer->capacity = raw;
    }
    if (patch->encoding == NMO_REGION_PATCH_WORDS)
        return nmo_checkpoint_words_decode(patch->data, patch->stored_size, buffer->data, raw)
                   ? NMO_OK
                   : NMO_ERR_VALIDATION_FAILED;
    return LZ4_decompress_safe((const char *)patch->data, (char *)buffer->data,
                               (int)patch->stored_size, (int)raw) == (int)raw
               ? NMO_OK
               : NMO_ERR_VALIDATION_FAILED;
}

void nmo_region_patch_apply(const nmo_region_patch_t *patch, const nmo_checkpoint_buffer_t *buffer,
                            unsigned char *destination, size_t size) {
    const unsigned char *data =
        patch->encoding == NMO_REGION_PATCH_RAW ? patch->data : buffer->data;
    for (size_t i = 0; i < patch->count; ++i) {
        const nmo_region_tile_t *tile = &patch->tiles[i];
        if (tile->lines == UINT64_MAX) {
            size_t pos = (size_t)tile->index * TILE;
            size_t n = span_at(size, pos, TILE);
            memcpy(destination + pos, data, n);
            data += n;
            continue;
        }
        for (uint64_t m = tile->lines; m; m &= m - 1) {
            size_t pos = (size_t)tile->index * TILE + line_index(m) * LINE;
            size_t n = span_at(size, pos, LINE);
            if (n == LINE)
                memcpy(destination + pos, data, LINE);
            else
                memcpy(destination + pos, data, n);
            data += n;
        }
    }
}

void nmo_region_patch_undo(const nmo_region_patch_t *source, size_t source_size,
                           const nmo_region_patch_t *target, const unsigned char *base,
                           size_t base_size, unsigned char *destination, size_t size) {
    size_t shared = size < base_size ? size : base_size;
    size_t next = 0;
    for (size_t i = 0; i < source->count; ++i) {
        const nmo_region_tile_t *tile = &source->tiles[i];
        size_t start = (size_t)tile->index * TILE;
        if (start >= shared)
            break;
        while (next < target->count && target->tiles[next].index < tile->index)
            ++next;
        uint64_t lines = tile->lines;
        if (next < target->count && target->tiles[next].index == tile->index)
            lines &= ~target->tiles[next].lines;
        for (; lines; lines &= lines - 1) {
            size_t pos = start + line_index(lines) * LINE;
            size_t n = span_at(shared, pos, LINE);
            if (n)
                memcpy(destination + pos, base + pos, n);
        }
    }
    /* Bytes above the source watermark may belong to an earlier, larger sibling. */
    if (source_size < shared)
        memcpy(destination + source_size, base + source_size, shared - source_size);
}

void nmo_region_patch_free(nmo_region_patch_t *patch) {
    free(patch->tiles);
    free(patch->data);
}

size_t nmo_region_patch_bytes(const nmo_region_patch_t *patch) {
    return nmo_platform_heap_bytes(patch->tiles, patch->count * sizeof(*patch->tiles)) +
           nmo_platform_heap_bytes(patch->data, patch->stored_size);
}
