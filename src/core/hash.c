/**
 * @file nmo_hash.c
 * @brief Optimized hash function implementations (Phase 5)
 * 
 * Based on:
 * - MurmurHash3 by Austin Appleby (public domain)
 * - XXHash by Yann Collet (BSD 2-Clause License)
 */

#include "core/nmo_hash.h"
#include <string.h>

/* ==================== MurmurHash3 Implementation ==================== */

/**
 * Rotl32 - rotate left
 */
static inline uint32_t rotl32(uint32_t x, int8_t r) {
    return (x << r) | (x >> (32 - r));
}

/**
 * MurmurHash3 finalizer
 */
static inline uint32_t fmix32(uint32_t h) {
    h ^= h >> 16;
    h *= 0x85ebca6b;
    h ^= h >> 13;
    h *= 0xc2b2ae35;
    h ^= h >> 16;
    return h;
}

/**
 * MurmurHash3 32-bit
 */
uint32_t nmo_murmur3_32(const void *data, size_t len, uint32_t seed) {
    const uint8_t *bytes = (const uint8_t *)data;
    const size_t nblocks = len / 4;
    
    uint32_t h1 = seed;
    
    const uint32_t c1 = 0xcc9e2d51;
    const uint32_t c2 = 0x1b873593;
    
    /* Body: process 4-byte blocks from the start of the data */
    for (size_t i = 0; i < nblocks; i++) {
        uint32_t k1;
        memcpy(&k1, bytes + i * 4, sizeof(uint32_t));
        
        k1 *= c1;
        k1 = rotl32(k1, 15);
        k1 *= c2;
        
        h1 ^= k1;
        h1 = rotl32(h1, 13);
        h1 = h1 * 5 + 0xe6546b64;
    }
    
    /* Tail: process remaining bytes */
    const uint8_t *tail = bytes + nblocks * 4;
    uint32_t k1 = 0;
    
    switch (len & 3) {
        case 3: k1 ^= (uint32_t)tail[2] << 16; /* fallthrough */
        case 2: k1 ^= (uint32_t)tail[1] << 8;  /* fallthrough */
        case 1: k1 ^= (uint32_t)tail[0];
                k1 *= c1;
                k1 = rotl32(k1, 15);
                k1 *= c2;
                h1 ^= k1;
    }
    
    /* Finalization */
    h1 ^= (uint32_t)len;
    h1 = fmix32(h1);
    
    return h1;
}

/**
 * MurmurHash3 128-bit (x64 version)
 */
void nmo_murmur3_128(const void *data, size_t len, uint32_t seed, void *out) {
    const uint8_t *bytes = (const uint8_t *)data;
    const size_t nblocks = len / 16;
    
    uint64_t h1 = seed;
    uint64_t h2 = seed;
    
    const uint64_t c1 = 0x87c37b91114253d5ULL;
    const uint64_t c2 = 0x4cf5ad432745937fULL;
    
    /* Body */
    const uint64_t *blocks = (const uint64_t *)bytes;
    
    for (size_t i = 0; i < nblocks; i++) {
        uint64_t k1, k2;
        memcpy(&k1, blocks + i * 2, sizeof(uint64_t));
        memcpy(&k2, blocks + i * 2 + 1, sizeof(uint64_t));
        
        k1 *= c1;
        k1 = (k1 << 31) | (k1 >> 33);
        k1 *= c2;
        h1 ^= k1;
        
        h1 = (h1 << 27) | (h1 >> 37);
        h1 += h2;
        h1 = h1 * 5 + 0x52dce729;
        
        k2 *= c2;
        k2 = (k2 << 33) | (k2 >> 31);
        k2 *= c1;
        h2 ^= k2;
        
        h2 = (h2 << 31) | (h2 >> 33);
        h2 += h1;
        h2 = h2 * 5 + 0x38495ab5;
    }
    
    /* Tail */
    const uint8_t *tail = bytes + nblocks * 16;
    uint64_t k1 = 0;
    uint64_t k2 = 0;
    
    switch (len & 15) {
        case 15: k2 ^= (uint64_t)tail[14] << 48; /* fallthrough */
        case 14: k2 ^= (uint64_t)tail[13] << 40; /* fallthrough */
        case 13: k2 ^= (uint64_t)tail[12] << 32; /* fallthrough */
        case 12: k2 ^= (uint64_t)tail[11] << 24; /* fallthrough */
        case 11: k2 ^= (uint64_t)tail[10] << 16; /* fallthrough */
        case 10: k2 ^= (uint64_t)tail[9] << 8;   /* fallthrough */
        case 9:  k2 ^= (uint64_t)tail[8];
                 k2 *= c2;
                 k2 = (k2 << 33) | (k2 >> 31);
                 k2 *= c1;
                 h2 ^= k2;
                 /* fallthrough */
        case 8:  k1 ^= (uint64_t)tail[7] << 56; /* fallthrough */
        case 7:  k1 ^= (uint64_t)tail[6] << 48; /* fallthrough */
        case 6:  k1 ^= (uint64_t)tail[5] << 40; /* fallthrough */
        case 5:  k1 ^= (uint64_t)tail[4] << 32; /* fallthrough */
        case 4:  k1 ^= (uint64_t)tail[3] << 24; /* fallthrough */
        case 3:  k1 ^= (uint64_t)tail[2] << 16; /* fallthrough */
        case 2:  k1 ^= (uint64_t)tail[1] << 8;  /* fallthrough */
        case 1:  k1 ^= (uint64_t)tail[0];
                 k1 *= c1;
                 k1 = (k1 << 31) | (k1 >> 33);
                 k1 *= c2;
                 h1 ^= k1;
    }
    
    /* Finalization */
    h1 ^= len;
    h2 ^= len;
    
    h1 += h2;
    h2 += h1;
    
    h1 ^= h1 >> 33;
    h1 *= 0xff51afd7ed558ccdULL;
    h1 ^= h1 >> 33;
    h1 *= 0xc4ceb9fe1a85ec53ULL;
    h1 ^= h1 >> 33;
    
    h2 ^= h2 >> 33;
    h2 *= 0xff51afd7ed558ccdULL;
    h2 ^= h2 >> 33;
    h2 *= 0xc4ceb9fe1a85ec53ULL;
    h2 ^= h2 >> 33;
    
    h1 += h2;
    h2 += h1;
    
    ((uint64_t *)out)[0] = h1;
    ((uint64_t *)out)[1] = h2;
}

/* ==================== XXHash32 Implementation ==================== */

#define PRIME32_1  0x9E3779B1U
#define PRIME32_2  0x85EBCA77U
#define PRIME32_3  0xC2B2AE3DU
#define PRIME32_4  0x27D4EB2FU
#define PRIME32_5  0x165667B1U

static inline uint32_t xxh_rotl32(uint32_t x, int r) {
    return (x << r) | (x >> (32 - r));
}

/**
 * XXHash32 implementation
 */
uint32_t nmo_xxhash32(const void *data, size_t len, uint32_t seed) {
    const uint8_t *p = (const uint8_t *)data;
    const uint8_t *end = p + len;
    uint32_t h32;
    
    if (len >= 16) {
        const uint8_t *limit = end - 16;
        uint32_t v1 = seed + PRIME32_1 + PRIME32_2;
        uint32_t v2 = seed + PRIME32_2;
        uint32_t v3 = seed;
        uint32_t v4 = seed - PRIME32_1;
        
        do {
            uint32_t k1, k2, k3, k4;
            memcpy(&k1, p, sizeof(uint32_t)); p += 4;
            memcpy(&k2, p, sizeof(uint32_t)); p += 4;
            memcpy(&k3, p, sizeof(uint32_t)); p += 4;
            memcpy(&k4, p, sizeof(uint32_t)); p += 4;
            
            v1 += k1 * PRIME32_2;
            v1 = xxh_rotl32(v1, 13);
            v1 *= PRIME32_1;
            
            v2 += k2 * PRIME32_2;
            v2 = xxh_rotl32(v2, 13);
            v2 *= PRIME32_1;
            
            v3 += k3 * PRIME32_2;
            v3 = xxh_rotl32(v3, 13);
            v3 *= PRIME32_1;
            
            v4 += k4 * PRIME32_2;
            v4 = xxh_rotl32(v4, 13);
            v4 *= PRIME32_1;
        } while (p <= limit);
        
        h32 = xxh_rotl32(v1, 1) + xxh_rotl32(v2, 7) + xxh_rotl32(v3, 12) + xxh_rotl32(v4, 18);
    } else {
        h32 = seed + PRIME32_5;
    }
    
    h32 += (uint32_t)len;
    
    /* Process remaining bytes */
    while (p + 4 <= end) {
        uint32_t k1;
        memcpy(&k1, p, sizeof(uint32_t));
        h32 += k1 * PRIME32_3;
        h32 = xxh_rotl32(h32, 17) * PRIME32_4;
        p += 4;
    }
    
    while (p < end) {
        h32 += (*p) * PRIME32_5;
        h32 = xxh_rotl32(h32, 11) * PRIME32_1;
        p++;
    }
    
    /* Final mix */
    h32 ^= h32 >> 15;
    h32 *= PRIME32_2;
    h32 ^= h32 >> 13;
    h32 *= PRIME32_3;
    h32 ^= h32 >> 16;
    
    return h32;
}

size_t nmo_hash_fnv1a(const void *data, size_t size) {
    const unsigned char *bytes = (const unsigned char *)data;
    /* FNV-1a as wide as size_t: the 64-bit basis and prime, or the 32-bit ones */
#if SIZE_MAX > UINT32_MAX
    size_t hash = (size_t)14695981039346656037ULL;
    const size_t prime = (size_t)1099511628211ULL;
#else
    size_t hash = (size_t)2166136261u;
    const size_t prime = (size_t)16777619u;
#endif

    for (size_t i = 0; i < size; i++) {
        hash ^= bytes[i];
        hash *= prime;
    }

    return hash;
}

uint32_t nmo_hash_fnv1a32_update(uint32_t hash, const void *data, size_t size) {
    const unsigned char *bytes = (const unsigned char *)data;
    if (bytes == NULL) {
        return hash;
    }
    for (size_t i = 0; i < size; i++) {
        hash ^= bytes[i];
        hash *= 16777619u;
    }
    return hash;
}

uint64_t nmo_hash_fnv1a64_update(uint64_t hash, const void *data, size_t size) {
    const unsigned char *bytes = (const unsigned char *)data;
    if (bytes == NULL) {
        return hash;
    }
    for (size_t i = 0; i < size; i++) {
        hash ^= bytes[i];
        hash *= NMO_FNV1A64_PRIME;
    }
    return hash;
}

size_t nmo_hash_uint32(const void *key, size_t key_size) {
    (void)key_size;
    uint32_t value = *(const uint32_t *)key;
    return (size_t)nmo_hash_int32(value);
}

size_t nmo_hash_string(const void *key, size_t key_size) {
    (void)key_size;
    const char *str = *(const char * const *)key;
    size_t hash = 5381;
    int c;

    while ((c = *str++)) {
        hash = ((hash << 5) + hash) + (size_t)c;
    }

    return hash;
}

static uint32_t sha256_rotr32(uint32_t x, unsigned n) {
    return (x >> n) | (x << (32u - n));
}

static void sha256_transform(uint32_t state[8], const uint8_t block[64]) {
    static const uint32_t k[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
    };
    uint32_t w[64];
    for (int i = 0; i < 16; ++i) {
        w[i] = ((uint32_t)block[i * 4 + 0] << 24) | ((uint32_t)block[i * 4 + 1] << 16) |
               ((uint32_t)block[i * 4 + 2] << 8) | (uint32_t)block[i * 4 + 3];
    }
    for (int i = 16; i < 64; ++i) {
        uint32_t s0 = sha256_rotr32(w[i - 15], 7) ^ sha256_rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = sha256_rotr32(w[i - 2], 17) ^ sha256_rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
    uint32_t e = state[4], f = state[5], g = state[6], h = state[7];
    for (int i = 0; i < 64; ++i) {
        uint32_t s1 = sha256_rotr32(e, 6) ^ sha256_rotr32(e, 11) ^ sha256_rotr32(e, 25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t t1 = h + s1 + ch + k[i] + w[i];
        uint32_t s0 = sha256_rotr32(a, 2) ^ sha256_rotr32(a, 13) ^ sha256_rotr32(a, 22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t t2 = s0 + maj;
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    state[0] += a; state[1] += b; state[2] += c; state[3] += d;
    state[4] += e; state[5] += f; state[6] += g; state[7] += h;
}

void nmo_sha256_init(nmo_sha256_ctx_t *ctx) {
    if (ctx == NULL) return;
    static const uint32_t iv[8] = {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u,
    };
    memcpy(ctx->state, iv, sizeof(iv));
    ctx->total_bytes = 0;
    ctx->buffered = 0;
}

void nmo_sha256_update(nmo_sha256_ctx_t *ctx, const void *data, size_t len) {
    if (ctx == NULL || data == NULL || len == 0) return;
    const uint8_t *bytes = (const uint8_t *)data;
    ctx->total_bytes += len;
    if (ctx->buffered > 0) {
        size_t take = 64u - ctx->buffered;
        if (take > len) take = len;
        memcpy(ctx->buffer + ctx->buffered, bytes, take);
        ctx->buffered += take;
        bytes += take;
        len -= take;
        if (ctx->buffered == 64u) {
            sha256_transform(ctx->state, ctx->buffer);
            ctx->buffered = 0;
        }
    }
    while (len >= 64u) {
        sha256_transform(ctx->state, bytes);
        bytes += 64u;
        len -= 64u;
    }
    if (len > 0) {
        memcpy(ctx->buffer, bytes, len);
        ctx->buffered = len;
    }
}

void nmo_sha256_final(nmo_sha256_ctx_t *ctx, uint8_t digest[32]) {
    if (ctx == NULL || digest == NULL) return;
    uint64_t bits = ctx->total_bytes * 8u;
    uint8_t pad = 0x80u;
    nmo_sha256_update(ctx, &pad, 1u);
    uint8_t zero = 0u;
    while (ctx->buffered != 56u) {
        nmo_sha256_update(ctx, &zero, 1u);
    }
    uint8_t len_be[8];
    for (int i = 0; i < 8; ++i) {
        len_be[i] = (uint8_t)(bits >> (56u - (unsigned)i * 8u));
    }
    nmo_sha256_update(ctx, len_be, 8u);
    for (int i = 0; i < 8; ++i) {
        digest[i * 4 + 0] = (uint8_t)(ctx->state[i] >> 24);
        digest[i * 4 + 1] = (uint8_t)(ctx->state[i] >> 16);
        digest[i * 4 + 2] = (uint8_t)(ctx->state[i] >> 8);
        digest[i * 4 + 3] = (uint8_t)(ctx->state[i]);
    }
}

void nmo_sha256(const void *data, size_t len, uint8_t digest[32]) {
    nmo_sha256_ctx_t ctx;
    nmo_sha256_init(&ctx);
    nmo_sha256_update(&ctx, data, len);
    nmo_sha256_final(&ctx, digest);
}

int nmo_compare_string(const void *key1, const void *key2, size_t key_size) {
    (void)key_size;
    const char *str1 = *(const char * const *)key1;
    const char *str2 = *(const char * const *)key2;
    return strcmp(str1, str2);
}
