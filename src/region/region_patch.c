#include "region_patch.h"
#include "checkpoint_words.h"
#include "../platform/platform.h"
#include "../../deps/lz4/lz4.h"

#include <stdlib.h>
#include <string.h>

#if defined(__aarch64__) && defined(__ARM_NEON)
#include <arm_neon.h>
#define NMO_PATCH_NEON 1
#endif

enum {
    LINE = NMO_REGION_PATCH_LINE,
    TILE = LINE * 64,
    STACK_TILES = 256,
    FAST_STORAGE_ALLOWANCE = 40 * 1024,
    /* Large, active IVP worlds commonly produce 100-115 KiB blocks.
     * Keep their first pass, but still cap storage for sparse outliers. */
    FAST_PHYSICS_LIMIT = 128 * 1024,
    FAST_ENGINE_LIMIT = 256 * 1024,
    WORD_INPUT_LIMIT = 256 * 1024,
    FAST_ENGINE_ACCELERATION = 12,
    FAST_SIZE_DIVISOR = 3
};

/* IVP exports aligned structures. Search one 8-byte word per probe, then
 * extend into the preceding literal to catch fields starting between words.
 * Emit an ordinary LZ4 block, with no dictionary or state shared by images.
 * Offsets are measured in bytes on the wire and in words in the hash table. */
static inline uint64_t physics_word(const unsigned char *p) {
    uint64_t value;
    memcpy(&value, p, sizeof(value));
    return value;
}

static unsigned char *write_length(unsigned char *dst, size_t extra) {
    while (extra >= 255) {
        *dst++ = 255;
        extra -= 255;
    }
    *dst++ = (unsigned char)extra;
    return dst;
}

static int compress_physics_lines(const unsigned char *src, size_t size,
                                  unsigned char *dst, size_t limit) {
    enum { HASH_BITS = 13, WORD = 8 };
    uint16_t positions[1u << HASH_BITS] = {0};
    unsigned char *out = dst, *end = dst + limit;
    size_t anchor = 0, pos = WORD;
    /* A match starts at least 16 bytes from the end. Leave at least 8
     * trailing literals, including for an unaligned final partial line. */
    while (pos + 2 * WORD <= size) {
        uint64_t word = physics_word(src + pos);
        unsigned hash = (unsigned)((word * UINT64_C(11400714819323198485)) >> (64 - HASH_BITS));
        /* Subtract word positions modulo 65536, then check the actual
         * bytes. A stale entry may alias a nearer word after wrapping, but
         * its distance never exceeds pos and zero is not a valid match. */
        size_t offset = (uint16_t)(pos / WORD - positions[hash]) * WORD;
        positions[hash] = (uint16_t)(pos / WORD);
        size_t ref = pos - offset;
        if (!offset || offset > UINT16_MAX || physics_word(src + ref) != word) {
            pos += WORD;
            continue;
        }
        size_t length = WORD;
        while (pos + length + 2 * WORD <= size &&
               physics_word(src + pos + length) == physics_word(src + ref + length))
            length += WORD;

        size_t back = 0;
        if (pos - anchor >= WORD && ref >= WORD) {
#if (defined(__GNUC__) || defined(__clang__)) && defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
            uint64_t diff = physics_word(src + pos - WORD) ^ physics_word(src + ref - WORD);
            back = diff ? (size_t)__builtin_clzll(diff) / 8 : WORD;
#else
            while (back < WORD && src[pos - back - 1] == src[ref - back - 1])
                ++back;
#endif
        }
        size_t literals = pos - anchor - back;
        size_t match = length + back - 4; /* LZ4 stores match length minus four. */
        /* Token, two offset bytes, and at most one extra byte per
         * extended length in addition to its full runs of 255. */
        if ((size_t)(end - out) < literals + 5 + (literals + match) / 255)
            return 0;
        *out++ = (unsigned char)(((literals < 15 ? literals : 15) << 4) |
                                 (match < 15 ? match : 15));
        if (literals >= 15) out = write_length(out, literals - 15);
        if (literals) {
            memcpy(out, src + anchor, literals);
            out += literals;
        }
        *out++ = (unsigned char)offset;
        *out++ = (unsigned char)(offset >> 8);
        if (match >= 15) out = write_length(out, match - 15);
        pos += length;
        anchor = pos;
    }
    size_t tail = size - anchor;
    if ((size_t)(end - out) < tail + 2 + tail / 255)
        return 0;
    *out++ = (unsigned char)((tail < 15 ? tail : 15) << 4);
    if (tail >= 15) out = write_length(out, tail - 15);
    memcpy(out, src + anchor, tail);
    return (int)(out + tail - dst);
}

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

static bool ensure_buffer(nmo_checkpoint_buffer_t *buf, size_t needed) {
    if (buf->capacity >= needed)
        return true;
    size_t next = buf->capacity ? buf->capacity * 2u : 4096u;
    if (next < buf->capacity || next < needed)
        next = needed;
    unsigned char *grown = realloc(buf->data, next);
    if (!grown) {
        if (next == needed)
            return false;
        grown = realloc(buf->data, needed);
        if (!grown)
            return false;
        next = needed;
    }
    buf->data = grown;
    buf->capacity = next;
    return true;
}

static bool push_tile(nmo_region_tile_t **tiles, size_t *count, size_t *capacity,
                      nmo_region_tile_t *stack_buf, size_t index, uint64_t lines) {
    if (*count == *capacity) {
        size_t next = *capacity * 2u;
        if (next <= *capacity || next > SIZE_MAX / sizeof(**tiles))
            return false;
        nmo_region_tile_t *grown;
        if (*tiles == stack_buf) {
            grown = malloc(next * sizeof(*grown));
            if (!grown)
                return false;
            memcpy(grown, stack_buf, *count * sizeof(*grown));
        } else {
            grown = realloc(*tiles, next * sizeof(*grown));
            if (!grown)
                return false;
        }
        *tiles = grown;
        *capacity = next;
    }
    (*tiles)[(*count)++] = (nmo_region_tile_t){lines, (uint32_t)index};
    return true;
}

bool nmo_region_patch_encode_with_scratch(nmo_region_patch_t *patch, const unsigned char *base,
                                          size_t base_size, const unsigned char *target,
                                          size_t size, const size_t *slots, size_t tracked_bytes,
                                          size_t page_size, nmo_patch_policy_t policy,
                                          nmo_checkpoint_buffer_t *raw_scratch,
                                          nmo_checkpoint_buffer_t *comp_scratch) {
    if (size && (size - 1) / TILE > UINT32_MAX)
        return false;
    if (tracked_bytes && (!slots || !page_size || page_size % TILE || tracked_bytes % page_size ||
                          tracked_bytes > base_size))
        return false;

    nmo_region_tile_t stack_tiles[STACK_TILES];
    nmo_region_tile_t *tiles = stack_tiles;
    size_t tile_count = 0, tile_cap = STACK_TILES;
    nmo_checkpoint_buffer_t local_raw = {0}, local_comp = {0};
    nmo_checkpoint_buffer_t *raw_buf = raw_scratch ? raw_scratch : &local_raw;
    nmo_checkpoint_buffer_t *comp_buf = comp_scratch ? comp_scratch : &local_comp;
    size_t used = 0;
    bool ok = false;

    for (size_t pos = 0; pos < size;) {
        if (pos < tracked_bytes && !slots[pos / page_size]) {
            pos += span_at(size, pos, page_size - pos % page_size);
            continue;
        }
        size_t n = span_at(size, pos, TILE);
        bool full_shared = pos + TILE <= base_size && n == TILE;
        if (!full_shared || memcmp(base + pos, target + pos, TILE)) {
            if (!ensure_buffer(raw_buf, used + n))
                goto done;
            unsigned char *dst = raw_buf->data + used;
            uint64_t lines = 0;
            if (full_shared) {
                const unsigned char *b = base + pos;
                const unsigned char *t = target + pos;
                for (size_t line = 0; line < 64; ++line, b += LINE, t += LINE) {
#ifdef NMO_PATCH_NEON
                    uint8x16_t t0 = vld1q_u8(t);
                    uint8x16_t t1 = vld1q_u8(t + 16);
                    uint8x16_t t2 = vld1q_u8(t + 32);
                    uint8x16_t t3 = vld1q_u8(t + 48);
                    uint8x16_t d0 = veorq_u8(vld1q_u8(b), t0);
                    uint8x16_t d1 = veorq_u8(vld1q_u8(b + 16), t1);
                    uint8x16_t d2 = veorq_u8(vld1q_u8(b + 32), t2);
                    uint8x16_t d3 = veorq_u8(vld1q_u8(b + 48), t3);
                    uint8x16_t diff = vorrq_u8(vorrq_u8(d0, d1), vorrq_u8(d2, d3));
                    if (vmaxvq_u32(vreinterpretq_u32_u8(diff)) != 0) {
                        lines |= UINT64_C(1) << line;
                        vst1q_u8(dst, t0);
                        vst1q_u8(dst + 16, t1);
                        vst1q_u8(dst + 32, t2);
                        vst1q_u8(dst + 48, t3);
                        dst += LINE;
                    }
#else
                    if (memcmp(b, t, LINE)) {
                        lines |= UINT64_C(1) << line;
                        memcpy(dst, t, LINE);
                        dst += LINE;
                    }
#endif
                }
            } else {
                for (size_t off = 0; off < n; off += LINE) {
                    size_t length = span_at(n, off, LINE);
                    if (span_at(base_size, pos + off, length) < length ||
                        memcmp(base + pos + off, target + pos + off, length)) {
                        lines |= UINT64_C(1) << (off / LINE);
                        memcpy(dst, target + pos + off, length);
                        dst += length;
                    }
                }
            }
            if (lines) {
                used = (size_t)(dst - raw_buf->data);
                if (!push_tile(&tiles, &tile_count, &tile_cap, stack_tiles, pos / TILE, lines))
                    goto done;
            }
        }
        pos += n;
    }

    patch->raw_size = used;
    if (!tile_count) {
        ok = true;
        goto done;
    }
    patch->tiles = malloc(tile_count * sizeof(*patch->tiles));
    if (!patch->tiles)
        goto done;
    memcpy(patch->tiles, tiles, tile_count * sizeof(*patch->tiles));
    patch->count = tile_count;

    const unsigned char *raw = raw_buf->data;
    /* Short physics branches spend more time compressing their changed lines
     * than copying them. Keep the packed lines directly up to 40 KiB. Larger
     * images retain compact storage for wide, long-lived search trees. */
    bool keep_raw = policy == NMO_PATCH_PREFER_RAW && used <= FAST_STORAGE_ALLOWANCE;
    if (!keep_raw && used <= LZ4_MAX_INPUT_SIZE) {
        size_t word_size = 0;
        bool have_words = false;
        /* Word packing rarely wins on large engine deltas. Cap its input
         * before allocating scratch or encoding a second representation. */
        if (policy == NMO_PATCH_PREFER_WORDS && used <= WORD_INPUT_LIMIT &&
            nmo_checkpoint_words_accelerated() && used >= 16) {
            size_t word_scratch_need = used + 4;
            if (!ensure_buffer(comp_buf, word_scratch_need))
                goto done;
            have_words = nmo_checkpoint_words_encode_into(raw, used, used - 1, comp_buf->data,
                                                          comp_buf->capacity, &word_size);
            /* If word coding is already <= 40 KiB, it is guaranteed <= lz4 + 40 KiB
             * without paying for LZ4 compression at all. */
            if (have_words && word_size <= FAST_STORAGE_ALLOWANCE) {
                unsigned char *words = malloc(word_size);
                if (!words)
                    goto done;
                memcpy(words, comp_buf->data, word_size);
                patch->data = words;
                patch->stored_size = word_size;
                patch->encoding = NMO_REGION_PATCH_WORDS;
                ok = true;
                goto done;
            }
        }
        int bound = LZ4_compressBound((int)used);
        size_t lz4_offset = have_words ? word_size : 0;
        if (!ensure_buffer(comp_buf, lz4_offset + (size_t)bound))
            goto done;
        char *compressed = (char *)(comp_buf->data + lz4_offset);
        /* Physics snapshots are taken at every retained search branch. Bound
         * the fast encoder's output so a large or sparse image falls back to
         * the normal search instead of inflating the retained frontier. Both
         * encoders produce the same LZ4 block format. */
        int bytes = 0;
        if (policy != NMO_PATCH_COMPACT) {
            /* On large branches the fixed budget alone would almost
             * always discard the first pass. Accept a larger block only
             * if it still removes at least two thirds of the input. */
            int budget = policy == NMO_PATCH_PREFER_RAW ? FAST_PHYSICS_LIMIT : FAST_ENGINE_LIMIT;
            int scaled = (int)used / FAST_SIZE_DIVISOR;
            if (budget < scaled) budget = scaled;
            int limit = bound < budget ? bound : budget;
            if (policy == NMO_PATCH_PREFER_RAW)
                bytes = compress_physics_lines(raw, used, (unsigned char *)compressed, (size_t)limit);
            else
                bytes = LZ4_compress_fast((const char *)raw, compressed, (int)used, limit,
                                          FAST_ENGINE_ACCELERATION);
        }
        if (!bytes)
            bytes = LZ4_compress_default((const char *)raw, compressed, (int)used, bound);
        if (have_words && bytes > 0 && (size_t)bytes < used &&
            word_size <= (size_t)bytes + FAST_STORAGE_ALLOWANCE) {
            unsigned char *words = malloc(word_size);
            if (!words)
                goto done;
            memcpy(words, comp_buf->data, word_size);
            patch->data = words;
            patch->stored_size = word_size;
            patch->encoding = NMO_REGION_PATCH_WORDS;
            ok = true;
            goto done;
        }
        if (bytes > 0 && (size_t)bytes < used) {
            unsigned char *data = malloc((size_t)bytes);
            if (!data)
                goto done;
            memcpy(data, compressed, (size_t)bytes);
            patch->data = data;
            patch->encoding = NMO_REGION_PATCH_LZ4;
            patch->stored_size = (size_t)bytes;
            ok = true;
            goto done;
        }
    }

    unsigned char *raw_copy = malloc(used);
    if (!raw_copy)
        goto done;
    memcpy(raw_copy, raw, used);
    patch->data = raw_copy;
    patch->stored_size = used;
    patch->encoding = NMO_REGION_PATCH_RAW;
    ok = true;

done:
    if (tiles != stack_tiles)
        free(tiles);
    free(local_raw.data);
    free(local_comp.data);
    return ok;
}

bool nmo_region_patch_encode(nmo_region_patch_t *patch, const unsigned char *base, size_t base_size,
                             const unsigned char *target, size_t size, const size_t *slots,
                             size_t tracked_bytes, size_t page_size) {
    return nmo_region_patch_encode_with_scratch(patch, base, base_size, target, size, slots,
                                                tracked_bytes, page_size, NMO_PATCH_COMPACT,
                                                NULL, NULL);
}

bool nmo_region_patch_encode_fast(nmo_region_patch_t *patch, const unsigned char *base,
                                  size_t base_size, const unsigned char *target, size_t size,
                                  const size_t *slots, size_t tracked_bytes, size_t page_size) {
    return nmo_region_patch_encode_with_scratch(patch, base, base_size, target, size, slots,
                                                tracked_bytes, page_size, NMO_PATCH_PREFER_WORDS,
                                                NULL, NULL);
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
