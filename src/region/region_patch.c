#include "region_patch.h"
#include "checkpoint_words.h"
#include "platform/nmo_platform.h"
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

/* Tracked pages include writes that returned to the root value. Test a
 * group of lines for equality without locating the first differing byte. */
static inline size_t first_candidate_line(const unsigned char *a, const unsigned char *b) {
#ifdef NMO_PATCH_NEON
    enum { GROUP_BYTES = 8 * LINE };
    for (size_t i = 0; i < TILE; i += GROUP_BYTES) {
        uint8x16_t d0 = vdupq_n_u8(0), d1 = d0, d2 = d0, d3 = d0;
        for (size_t j = i; j < i + GROUP_BYTES; j += LINE) {
            d0 = vorrq_u8(d0, veorq_u8(vld1q_u8(a + j), vld1q_u8(b + j)));
            d1 = vorrq_u8(d1, veorq_u8(vld1q_u8(a + j + 16), vld1q_u8(b + j + 16)));
            d2 = vorrq_u8(d2, veorq_u8(vld1q_u8(a + j + 32), vld1q_u8(b + j + 32)));
            d3 = vorrq_u8(d3, veorq_u8(vld1q_u8(a + j + 48), vld1q_u8(b + j + 48)));
        }
        uint8x16_t diff = vorrq_u8(vorrq_u8(d0, d1), vorrq_u8(d2, d3));
        if (vmaxvq_u32(vreinterpretq_u32_u8(diff))) return i / LINE;
    }
    return TILE / LINE;
#else
    return memcmp(a, b, TILE) ? 0 : TILE / LINE;
#endif
}

#ifdef NMO_PATCH_NEON
/* Reduce four lines together, starting after known clean groups,
 * then gather payloads in bitmap order for restorable patches. */
static inline uint32x4_t line_diff(const unsigned char *a, const unsigned char *b) {
    uint8x16_t d0 = veorq_u8(vld1q_u8(a), vld1q_u8(b));
    uint8x16_t d1 = veorq_u8(vld1q_u8(a + 16), vld1q_u8(b + 16));
    uint8x16_t d2 = veorq_u8(vld1q_u8(a + 32), vld1q_u8(b + 32));
    uint8x16_t d3 = veorq_u8(vld1q_u8(a + 48), vld1q_u8(b + 48));
    return vreinterpretq_u32_u8(vorrq_u8(vorrq_u8(d0, d1), vorrq_u8(d2, d3)));
}

static inline uint64_t directory_lines(const unsigned char *a, const unsigned char *b,
                                       size_t first) {
    a += first * LINE;
    b += first * LINE;
    const uint32x4_t bits = {1, 2, 4, 8};
    uint64_t lines = 0;
    for (size_t i = first; i < TILE / LINE; i += 4, a += 4 * LINE, b += 4 * LINE) {
        uint32x4_t lo = vpmaxq_u32(line_diff(a, b), line_diff(a + LINE, b + LINE));
        uint32x4_t hi = vpmaxq_u32(line_diff(a + 2 * LINE, b + 2 * LINE),
                                   line_diff(a + 3 * LINE, b + 3 * LINE));
        uint32x4_t clean = vceqzq_u32(vpmaxq_u32(lo, hi));
        lines |= (uint64_t)vaddvq_u32(vbicq_u32(bits, clean)) << i;
    }
    return lines;
}
#endif

static size_t span_at(size_t size, size_t offset, size_t limit) {
    if (offset >= size)
        return 0;
    return size - offset < limit ? size - offset : limit;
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

static bool store_lines(nmo_region_patch_t *patch, nmo_region_patch_encoding_t encoding,
                        const unsigned char *data, size_t size) {
    unsigned char *copy = malloc(size);
    if (!copy)
        return false;
    memcpy(copy, data, size);
    patch->data = copy;
    patch->stored_size = size;
    patch->encoding = encoding;
    return true;
}

static int compress_lines(const unsigned char *raw, int size, nmo_patch_policy_t policy,
                          unsigned char *dst, int bound) {
#ifdef NMO_COMPACT_CHECKPOINTS
    /* Keep the denser search while word packing can still compete.
     * Above its input limit the entire delta goes through LZ4. */
    if (policy == NMO_PATCH_PREFER_WORDS && size > FAST_STORAGE_ALLOWANCE) {
        int acceleration = size > WORD_INPUT_LIMIT ? FAST_ENGINE_ACCELERATION : 5;
        return LZ4_compress_fast((const char *)raw, (char *)dst, size, bound, acceleration);
    }
#endif
    if (policy != NMO_PATCH_COMPACT) {
        /* Allow a larger first pass only when it saves at least two thirds
         * of the input. Retry with normal LZ4 if the block exceeds budget. */
        int budget = policy == NMO_PATCH_PREFER_RAW ? FAST_PHYSICS_LIMIT : FAST_ENGINE_LIMIT;
        if (budget < size / FAST_SIZE_DIVISOR)
            budget = size / FAST_SIZE_DIVISOR;
        int limit = bound < budget ? bound : budget;
        int bytes = policy == NMO_PATCH_PREFER_RAW
                        ? compress_physics_lines(raw, (size_t)size, dst, (size_t)limit)
                        : LZ4_compress_fast((const char *)raw, (char *)dst, size, limit,
                                            FAST_ENGINE_ACCELERATION);
        if (bytes)
            return bytes;
    }
    return LZ4_compress_default((const char *)raw, (char *)dst, size, bound);
}

static bool encode_lines(nmo_region_patch_t *patch, const unsigned char *raw,
                         nmo_patch_policy_t policy, nmo_checkpoint_buffer_t *scratch) {
    const size_t size = patch->raw_size;
    if (size > LZ4_MAX_INPUT_SIZE ||
        (policy == NMO_PATCH_PREFER_RAW && size <= FAST_STORAGE_ALLOWANCE))
        return store_lines(patch, NMO_REGION_PATCH_RAW, raw, size);

    /* Word packing rarely wins on large engine deltas. Only try it for
     * bounded inputs, and keep the candidate at the front of scratch. */
    size_t word_size = 0;
    if (policy == NMO_PATCH_PREFER_WORDS && size >= 16 && size <= WORD_INPUT_LIMIT &&
        nmo_checkpoint_words_accelerated()) {
        if (!ensure_buffer(scratch, size + 4))
            return false;
        if (!nmo_checkpoint_words_encode_into(raw, size, size - 1, scratch->data,
                                              scratch->capacity, &word_size))
            word_size = 0;
        /* A block within the allowance wins even against a zero-byte LZ4 block. */
        if (word_size && word_size <= FAST_STORAGE_ALLOWANCE)
            return store_lines(patch, NMO_REGION_PATCH_WORDS, scratch->data, word_size);
    }

    int bound = LZ4_compressBound((int)size);
    if (!ensure_buffer(scratch, word_size + (size_t)bound))
        return false;
    unsigned char *compressed = scratch->data + word_size;
    int bytes = compress_lines(raw, (int)size, policy, compressed, bound);
    if (bytes <= 0 || (size_t)bytes >= size)
        return store_lines(patch, NMO_REGION_PATCH_RAW, raw, size);
#ifdef NMO_COMPACT_CHECKPOINTS
    if (word_size && word_size <= (size_t)bytes)
#else
    if (word_size && word_size <= (size_t)bytes + FAST_STORAGE_ALLOWANCE)
#endif
        return store_lines(patch, NMO_REGION_PATCH_WORDS, scratch->data, word_size);
    return store_lines(patch, NMO_REGION_PATCH_LZ4, compressed, (size_t)bytes);
}

/* Each tile stores only its changed lines. Equal tiles can outlive the
 * image that first encoded them, with no dependency on a chain of parents.
 * Engine regions and their local checkpoint images have a single owner. */
typedef struct nmo_patch_page {
    struct nmo_patch_page *base;
    uint32_t refs;
    uint16_t size, stored;
    unsigned char data[];
} nmo_patch_page_t;

static bool read_page(const nmo_patch_page_t *page, unsigned char *out) {
    if (!page || !page->stored || page->stored > page->size)
        return false;
    if (page->stored == page->size)
        memcpy(out, page->data, page->size);
    else if (LZ4_decompress_safe((const char *)page->data, (char *)out, page->stored,
                                page->size) != page->size)
        return false;
    return true;
}

static size_t tile_bytes(const nmo_region_tile_t *tile, size_t size) {
    size_t n = span_at(size, (size_t)tile->index * TILE, TILE);
    size_t bytes = lines_in(tile->lines) * LINE;
    if (n % LINE && (tile->lines & (UINT64_C(1) << ((n - 1) / LINE))))
        bytes -= LINE - n % LINE;
    return bytes;
}

/* Walk two ordered directories together. The packed input for each tile
 * can move even when the tile itself is shared. */
typedef struct page_cursor {
    const nmo_region_patch_t *patch;
    const unsigned char *bytes;
    size_t next;
} page_cursor_t;

static nmo_patch_page_t *find_page(page_cursor_t *cursor, const nmo_region_tile_t *tile,
                                   size_t n) {
    const nmo_region_patch_t *p = cursor->patch;
    if (!p || !p->pages || !cursor->bytes)
        return NULL;
    while (cursor->next < p->count && p->tiles[cursor->next].index < tile->index) {
        cursor->bytes += p->pages[cursor->next]->size;
        ++cursor->next;
    }
    size_t i = cursor->next;
    if (i == p->count || p->tiles[i].index != tile->index || p->tiles[i].lines != tile->lines ||
        p->pages[i]->size != n || p->pages[i]->refs == UINT32_MAX)
        return NULL;
    return p->pages[i];
}

static nmo_patch_page_t *make_page(const unsigned char *raw, size_t n,
                                   nmo_patch_page_t *prior, const unsigned char *decoded) {
    unsigned char compressed[TILE], delta[TILE], packed[TILE], ref[TILE];
    int len = n >= LINE ? LZ4_compress_default((const char *)raw, (char *)compressed,
                                                (int)n, (int)n - 1) : 0;
    const unsigned char *data = len ? compressed : raw;
    size_t stored = len ? (size_t)len : n;
    nmo_patch_page_t *anchor = NULL;
    /* A delta always names an independent anchor. Repeated branch captures
     * never lengthen the decode path or pin a chain of discarded images. */
    if (prior && stored > 32) {
        if (prior->base) {
            prior = prior->base;
            if (!read_page(prior, ref))
                return NULL;
            decoded = ref;
        }
        for (size_t k = 0; k < n; ++k)
            delta[k] = raw[k] ^ decoded[k];
        int small = LZ4_compress_default((const char *)delta, (char *)packed,
                                         (int)n, (int)stored - 1);
        if (small && prior->refs < UINT32_MAX) {
            data = packed;
            stored = (size_t)small;
            anchor = prior;
        }
    }
    nmo_patch_page_t *page = malloc(sizeof(*page) + stored);
    if (!page)
        return NULL;
    page->refs = 1;
    page->base = anchor;
    if (anchor)
        ++anchor->refs;
    page->size = (uint16_t)n;
    page->stored = (uint16_t)stored;
    memcpy(page->data, data, stored);
    return page;
}

static bool encode_pages(nmo_region_patch_t *patch, size_t size, const unsigned char *raw,
                         const nmo_region_patch_t *previous, const unsigned char *decoded) {
    patch->pages = calloc(patch->count, sizeof(*patch->pages));
    if (!patch->pages)
        return false;
    page_cursor_t cursor = {previous, decoded, 0};
    size_t offset = 0, changed = 0;
    for (size_t i = 0; i < patch->count; ++i) {
        const nmo_region_tile_t *tile = &patch->tiles[i];
        size_t n = tile_bytes(tile, size);
        nmo_patch_page_t *prior = find_page(&cursor, tile, n);
        if (prior && !memcmp(raw + offset, cursor.bytes, n)) {
            patch->pages[i] = prior;
            ++prior->refs;
        } else {
            changed += n;
        }
        offset += n;
    }
    /* Small changes already fit the fast storage allowance. Avoid a
     * second compression pass and the extra anchor decode on restore. */
    cursor = (page_cursor_t){previous, decoded, 0};
    for (size_t i = 0; i < patch->count; ++i) {
        const nmo_region_tile_t *tile = &patch->tiles[i];
        size_t n = tile_bytes(tile, size);
        if (!patch->pages[i]) {
            nmo_patch_page_t *prior =
                changed > FAST_STORAGE_ALLOWANCE ? find_page(&cursor, tile, n) : NULL;
            nmo_patch_page_t *page = make_page(raw, n, prior, cursor.bytes);
            if (!page)
                return false;
            patch->pages[i] = page;
            patch->stored_size += nmo_platform_heap_bytes(page, sizeof(*page) + page->stored);
        }
        raw += n;
    }
    patch->encoding = NMO_REGION_PATCH_PAGES;
    return true;
}

bool nmo_region_patch_encode_with_scratch(nmo_region_patch_t *patch, const unsigned char *base,
                                          size_t base_size, const unsigned char *target,
                                          size_t size, const size_t *slots, size_t tracked_bytes,
                                          size_t page_size, nmo_patch_policy_t policy,
                                          nmo_checkpoint_buffer_t *raw_scratch,
                                          nmo_checkpoint_buffer_t *comp_scratch) {
    return nmo_region_patch_encode_reusing(patch, base, base_size, target, size, slots,
                                            tracked_bytes, page_size, policy, raw_scratch,
                                            comp_scratch, NULL, NULL);
}

bool nmo_region_patch_encode_reusing(nmo_region_patch_t *patch, const unsigned char *base,
                                      size_t base_size, const unsigned char *target, size_t size,
                                      const size_t *slots, size_t tracked_bytes, size_t page_size,
                                      nmo_patch_policy_t policy, nmo_checkpoint_buffer_t *raw_scratch,
                                      nmo_checkpoint_buffer_t *comp_scratch,
                                      const nmo_region_patch_t *previous, const unsigned char *decoded) {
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
#ifdef NMO_PATCH_NEON
        if (full_shared && policy == NMO_PATCH_DIRECTORY) {
            uint64_t lines = directory_lines(base + pos, target + pos, 0);
            if (lines && !push_tile(&tiles, &tile_count, &tile_cap, stack_tiles, pos / TILE, lines))
                goto done;
            pos += TILE;
            continue;
        }
#endif
        size_t first = full_shared ? first_candidate_line(base + pos, target + pos) : 0;
        if (first < TILE / LINE) {
            bool directory = policy == NMO_PATCH_DIRECTORY;
            if (!directory && !ensure_buffer(raw_buf, used + n))
                goto done;
            unsigned char *dst = directory ? NULL : raw_buf->data + used;
            uint64_t lines = 0;
            if (full_shared) {
#ifdef NMO_PATCH_NEON
                lines = directory_lines(base + pos, target + pos, first);
                for (uint64_t bits = lines; bits; bits &= bits - 1u) {
                    size_t line = nmo_patch_line_index(bits);
                    memcpy(dst, target + pos + line * LINE, LINE);
                    dst += LINE;
                }
#else
                const unsigned char *b = base + pos + first * LINE;
                const unsigned char *t = target + pos + first * LINE;
                for (size_t line = first; line < TILE / LINE; ++line, b += LINE, t += LINE) {
                    if (memcmp(b, t, LINE)) {
                        lines |= UINT64_C(1) << line;
                        if (directory) continue;
                        memcpy(dst, t, LINE);
                        dst += LINE;
                    }
                }
#endif
            } else {
                for (size_t off = 0; off < n; off += LINE) {
                    size_t length = span_at(n, off, LINE);
                    if (span_at(base_size, pos + off, length) < length ||
                        memcmp(base + pos + off, target + pos + off, length)) {
                        lines |= UINT64_C(1) << (off / LINE);
                        if (directory) continue;
                        memcpy(dst, target + pos + off, length);
                        dst += length;
                    }
                }
            }
            if (lines) {
                if (!directory) used = (size_t)(dst - raw_buf->data);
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

    if (policy == NMO_PATCH_SHARE_PAGES && used >= 128 * 1024)
        ok = encode_pages(patch, size, raw_buf->data, previous, decoded);
    else
        ok = policy == NMO_PATCH_DIRECTORY ||
             encode_lines(patch, raw_buf->data,
                          policy == NMO_PATCH_SHARE_PAGES ? NMO_PATCH_PREFER_WORDS : policy, comp_buf);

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
    return nmo_region_patch_prepare_reusing(patch, base_size, size, buffer, NULL, NULL);
}

nmo_status_t nmo_region_patch_prepare_reusing(
    const nmo_region_patch_t *patch, size_t base_size, size_t size, nmo_checkpoint_buffer_t *buffer,
    const nmo_region_patch_t *previous, const unsigned char *decoded) {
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
    if (raw != patch->raw_size)
        return NMO_ERR_VALIDATION_FAILED;
    if (patch->encoding == NMO_REGION_PATCH_PAGES) {
        if (!patch->pages || !raw)
            return NMO_ERR_VALIDATION_FAILED;
        if (!ensure_buffer(buffer, raw))
            return NMO_ERR_NOMEM;
        page_cursor_t cursor = {previous, decoded, 0};
        unsigned char *out = buffer->data;
        for (size_t i = 0; i < patch->count; ++i) {
            const nmo_patch_page_t *page = patch->pages[i];
            const nmo_region_tile_t *tile = &patch->tiles[i];
            if (!page || page->size != tile_bytes(tile, size))
                return NMO_ERR_VALIDATION_FAILED;
            if (find_page(&cursor, tile, page->size) == page) {
                memcpy(out, cursor.bytes, page->size);
                out += page->size;
                continue;
            }
            if (!read_page(page, out))
                return NMO_ERR_VALIDATION_FAILED;
            if (page->base) {
                unsigned char base[TILE];
                if (page->base->size != page->size || page->base->base || !read_page(page->base, base))
                    return NMO_ERR_VALIDATION_FAILED;
                const size_t bytes = page->size;
                for (size_t k = 0; k < bytes; ++k) out[k] ^= base[k];
            }
            out += page->size;
        }
        return NMO_OK;
    }
    if (patch->stored_size > raw || (raw && !patch->data))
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
        size_t start = (size_t)tile->index * TILE;
        /* Prepared tiles are in range. Full tiles have a fixed source stride,
         * so both copies can issue without waiting for a clipped length. */
        if (size - start >= TILE) {
            uint64_t m = tile->lines;
            while (m & (m - 1)) {
                uint64_t next = m & (m - 1);
                memcpy(destination + start + nmo_patch_line_index(m) * LINE, data, LINE);
                memcpy(destination + start + nmo_patch_line_index(next) * LINE, data + LINE, LINE);
                data += 2 * LINE;
                m = next & (next - 1);
            }
            if (m) {
                memcpy(destination + start + nmo_patch_line_index(m) * LINE, data, LINE);
                data += LINE;
            }
        } else {
            for (uint64_t m = tile->lines; m; m &= m - 1) {
                size_t pos = start + nmo_patch_line_index(m) * LINE;
                size_t n = span_at(size, pos, LINE);
                memcpy(destination + pos, data, n);
                data += n;
            }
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
            size_t pos = start + nmo_patch_line_index(lines) * LINE;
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
    if (patch->pages) {
        for (size_t i = 0; i < patch->count; ++i) {
            nmo_patch_page_t *page = patch->pages[i];
            if (page && !--page->refs) {
                if (page->base && !--page->base->refs) free(page->base);
                free(page);
            }
        }
        free(patch->pages);
    }
    free(patch->tiles);
    free(patch->data);
}

size_t nmo_region_patch_bytes(const nmo_region_patch_t *patch) {
    return nmo_platform_heap_bytes(patch->tiles, patch->count * sizeof(*patch->tiles)) +
           (patch->pages ? nmo_platform_heap_bytes(patch->pages, patch->count * sizeof(*patch->pages)) +
                               patch->stored_size
                         : nmo_platform_heap_bytes(patch->data, patch->stored_size));
}
