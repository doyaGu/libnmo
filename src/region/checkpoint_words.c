#include "checkpoint_words.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#if defined(__aarch64__) && defined(__ARM_NEON)
#include <arm_neon.h>
#define NMO_WORDS_NEON 1
#endif

/* A control byte gives the lengths of four consecutive four-byte words, from
 * low bits to high. Each word stores its leading 0, 1, 2 or 4 bytes and omits
 * trailing zero bytes. No native integer representation enters the encoding.
 * All controls precede the word data. The final 0–15 bytes remain literal. */
static const unsigned char lengths[] = {0, 1, 2, 4};

bool nmo_checkpoint_words_accelerated(void) {
#ifdef NMO_WORDS_NEON
    return true;
#else
    return false;
#endif
}

static inline uint32_t word_code(const unsigned char *p) {
    if (p[3] | p[2])
        return 3;
    if (p[1])
        return 2;
    return p[0] != 0;
}

bool nmo_checkpoint_words_encode_into(const unsigned char *raw, size_t raw_size, size_t limit,
                                      unsigned char *scratch, size_t scratch_capacity,
                                      size_t *stored_size) {
    size_t groups = raw_size / 16, tail = raw_size % 16;
    size_t fixed = groups + tail;
    if (!groups || fixed > limit || !scratch)
        return false;
    if (limit >= raw_size)
        limit = raw_size - 1;
    if (fixed > limit)
        return false;
    /* Each 4-byte word writes unconditionally with 4 bytes before advancing by
     * its encoded length (0, 1, 2 or 4), so require 4 bytes of slack past the
     * maximum accepted payload plus tail. */
    size_t max_payload = limit - fixed;
    if (scratch_capacity < limit + 4)
        return false;
    unsigned char *payload_start = scratch + groups;
    unsigned char *data = payload_start;
    unsigned char *payload_end = payload_start + max_payload;
    const unsigned char *src = raw;
    for (size_t g = 0; g < groups; ++g, src += 16) {
        uint32_t c0 = word_code(src);
        uint32_t c1 = word_code(src + 4);
        uint32_t c2 = word_code(src + 8);
        uint32_t c3 = word_code(src + 12);
        size_t n0 = lengths[c0], n1 = lengths[c1], n2 = lengths[c2], n3 = lengths[c3];
        if ((size_t)(payload_end - data) < n0 + n1 + n2 + n3)
            return false;
        scratch[g] = (unsigned char)(c0 | (c1 << 2) | (c2 << 4) | (c3 << 6));
        memcpy(data, src, 4);
        data += n0;
        memcpy(data, src + 4, 4);
        data += n1;
        memcpy(data, src + 8, 4);
        data += n2;
        memcpy(data, src + 12, 4);
        data += n3;
    }
    if (tail)
        memcpy(data, raw + groups * 16, tail);
    *stored_size = (size_t)(data - scratch) + tail;
    return true;
}

unsigned char *nmo_checkpoint_words_encode(const unsigned char *raw, size_t raw_size,
                                           size_t limit, size_t *stored_size) {
    size_t groups = raw_size / 16, tail = raw_size % 16;
    size_t size = groups + tail;
    if (!groups || size > limit)
        return NULL;
    if (limit >= raw_size)
        limit = raw_size - 1;
    if (size > limit)
        return NULL;
    size_t scratch_cap = limit + 4;
    unsigned char *scratch = malloc(scratch_cap);
    if (!scratch)
        return NULL;
    size_t used = 0;
    if (!nmo_checkpoint_words_encode_into(raw, raw_size, limit, scratch, scratch_cap, &used)) {
        free(scratch);
        return NULL;
    }
    unsigned char *exact = realloc(scratch, used);
    if (!exact) {
        free(scratch);
        return NULL;
    }
    *stored_size = used;
    return exact;
}

#ifdef NMO_WORDS_NEON
/* Each nibble describes two words. Out-of-range lookup indices synthesize zero. */
typedef struct word_pair {
    unsigned char bytes, shuffle[8];
} word_pair_t;

#define Z 255
static const word_pair_t pairs[16] = {
    {0, {Z,Z,Z,Z, Z,Z,Z,Z}}, {1, {0,Z,Z,Z, Z,Z,Z,Z}},
    {2, {0,1,Z,Z, Z,Z,Z,Z}}, {4, {0,1,2,3, Z,Z,Z,Z}},
    {1, {Z,Z,Z,Z, 0,Z,Z,Z}}, {2, {0,Z,Z,Z, 1,Z,Z,Z}},
    {3, {0,1,Z,Z, 2,Z,Z,Z}}, {5, {0,1,2,3, 4,Z,Z,Z}},
    {2, {Z,Z,Z,Z, 0,1,Z,Z}}, {3, {0,Z,Z,Z, 1,2,Z,Z}},
    {4, {0,1,Z,Z, 2,3,Z,Z}}, {6, {0,1,2,3, 4,5,Z,Z}},
    {4, {Z,Z,Z,Z, 0,1,2,3}}, {5, {0,Z,Z,Z, 1,2,3,4}},
    {6, {0,1,Z,Z, 2,3,4,5}}, {8, {0,1,2,3, 4,5,6,7}},
};
#undef Z

/* The caller guarantees 16 readable input bytes regardless of the controls. */
static size_t decode_group(unsigned char *out, const unsigned char *data, unsigned char control) {
    const word_pair_t *lo = &pairs[control & 15], *hi = &pairs[control >> 4];
    uint8x8_t a = vtbl1_u8(vld1_u8(data), vld1_u8(lo->shuffle));
    uint8x8_t b = vtbl1_u8(vld1_u8(data + lo->bytes), vld1_u8(hi->shuffle));
    vst1q_u8(out, vcombine_u8(a, b));
    return lo->bytes + hi->bytes;
}
#endif

bool nmo_checkpoint_words_decode(const unsigned char *encoded, size_t size,
                                 unsigned char *raw, size_t raw_size) {
    size_t groups = raw_size / 16, tail = raw_size % 16;
    if (!groups || size < groups + tail)
        return false;
    const unsigned char *data = encoded + groups;
    const unsigned char *end = encoded + (size - tail);
    size_t g = 0;
#ifdef NMO_WORDS_NEON
    /* Bound four vector loads with one check. Even malformed controls consume at most 64 bytes. */
    while (groups - g >= 4 && (size_t)(end - data) >= 64) {
        for (size_t j = 0; j < 4; ++j, ++g)
            data += decode_group(raw + g * 16, data, encoded[g]);
    }
#endif
    for (; g < groups; ++g) {
        uint32_t control = encoded[g];
        memset(raw + g * 16, 0, 16);
        for (uint32_t j = 0; j < 4; ++j, control >>= 2) {
            size_t n = lengths[control & 3];
            if ((size_t)(end - data) < n)
                return false;
            memcpy(raw + g * 16 + j * 4, data, n);
            data += n;
        }
    }
    if (data != end)
        return false;
    memcpy(raw + groups * 16, end, tail);
    return true;
}
