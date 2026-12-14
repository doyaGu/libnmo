#ifndef NMO_RUN_DIGEST_H
#define NMO_RUN_DIGEST_H

#include <stdint.h>
#include <string.h>

/* MurmurHash3 x64 128 over a stream of little-endian 64-bit words. Feed
 * numeric values, never struct storage (padding, pointers, native byte order).
 * Strings are length-prefixed. IEEE signed zero and NaN payloads survive. */
typedef struct run_pool_observation {
    uint64_t lo, hi;
} run_pool_observation_t;

typedef struct run_digest {
    uint64_t lo, hi, pending, words;
} run_digest_t;

static inline uint64_t run_rotl(uint64_t v, unsigned n) {
    return (v << n) | (v >> (64 - n));
}

static inline uint64_t run_mix_lo(uint64_t x) {
    return run_rotl(x * UINT64_C(0x87c37b91114253d5), 31) * UINT64_C(0x4cf5ad432745937f);
}

/* Feed an aligned block. The caller accounts for the two words. */
static inline void run_digest_block(run_digest_t *h, uint64_t lo, uint64_t hi) {
    h->lo ^= run_mix_lo(lo);
    h->lo = (run_rotl(h->lo, 27) + h->hi) * 5 + 0x52dce729u;
    h->hi ^= run_rotl(hi * UINT64_C(0x4cf5ad432745937f), 33) * UINT64_C(0x87c37b91114253d5);
    h->hi = (run_rotl(h->hi, 31) + h->lo) * 5 + 0x38495ab5u;
}

static inline void run_digest_word(run_digest_t *h, uint64_t x) {
    if (h->words++ & 1)
        run_digest_block(h, h->pending, x);
    else
        h->pending = x;
}

static inline void run_digest_f32(run_digest_t *h, float x) {
    uint32_t bits;
    memcpy(&bits, &x, sizeof(bits));
    run_digest_word(h, bits);
}

static inline uint64_t run_double_bits(double x) {
    uint64_t bits;
    memcpy(&bits, &x, sizeof(bits));
    return bits;
}

static inline void run_digest_f64(run_digest_t *h, double x) {
    run_digest_word(h, run_double_bits(x));
}

static inline void run_digest_name(run_digest_t *h, const char *name) {
    size_t len = name ? strlen(name) : 0;
    run_digest_word(h, len);
    for (size_t i = 0; i < len;) {
        uint64_t x = 0;
        for (unsigned shift = 0; shift < 64 && i < len; shift += 8)
            x |= (uint64_t)(unsigned char)name[i++] << shift;
        run_digest_word(h, x);
    }
}

static inline uint64_t run_mix_final(uint64_t x) {
    x = (x ^ (x >> 33)) * UINT64_C(0xff51afd7ed558ccd);
    x = (x ^ (x >> 33)) * UINT64_C(0xc4ceb9fe1a85ec53);
    return x ^ (x >> 33);
}

static inline run_pool_observation_t run_digest_finish(run_digest_t h) {
    if (h.words & 1)
        h.lo ^= run_mix_lo(h.pending);
    h.lo ^= h.words * 8;
    h.hi ^= h.words * 8;
    h.lo += h.hi;
    h.hi += h.lo;
    h.lo = run_mix_final(h.lo);
    h.hi = run_mix_final(h.hi);
    h.lo += h.hi;
    h.hi += h.lo;
    return (run_pool_observation_t){h.lo, h.hi};
}
#endif
