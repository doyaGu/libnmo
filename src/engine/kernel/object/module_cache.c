/**
 * @file module_cache.c
 * @brief Thread-safe read-only cache of parsed documents and script models shared
 *        across checkpoint-enabled worker engines.
 */

#include "../../engine_internal.h"

#ifdef NMO_HAS_CHECKPOINTS
#include "../../../platform/platform.h"
#include "../../../platform/threads.h"
#include "document/nmo_document_load.h"
#include "document/nmo_load_options.h"
#include "format/nmo_chunk_api.h"
#include "format/nmo_data.h"
#include "format/nmo_file_state.h"
#include "object/nmo_context.h"
#include "object/nmo_manager_guids.h"
#include "object/nmo_object_repository.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { MODULE_CACHE_BUCKETS = 127 };

/* ============================================================================
 * Minimal FIPS 180-4 SHA-256 (self-contained for content-addressed keys)
 * ============================================================================ */

typedef struct sha256_ctx {
    uint32_t state[8];
    uint64_t total_bytes;
    uint8_t buffer[64];
    size_t buffered;
} sha256_ctx_t;

static uint32_t rotr32(uint32_t x, unsigned n)
{
    return (x >> n) | (x << (32u - n));
}

static void sha256_transform(uint32_t state[8], const uint8_t block[64])
{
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
        uint32_t s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
    uint32_t e = state[4], f = state[5], g = state[6], h = state[7];
    for (int i = 0; i < 64; ++i) {
        uint32_t s1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t t1 = h + s1 + ch + k[i] + w[i];
        uint32_t s0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t t2 = s0 + maj;
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    state[0] += a; state[1] += b; state[2] += c; state[3] += d;
    state[4] += e; state[5] += f; state[6] += g; state[7] += h;
}

static void sha256_init(sha256_ctx_t *ctx)
{
    static const uint32_t iv[8] = {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u,
    };
    memcpy(ctx->state, iv, sizeof(iv));
    ctx->total_bytes = 0;
    ctx->buffered = 0;
}

static void sha256_update(sha256_ctx_t *ctx, const uint8_t *data, size_t len)
{
    ctx->total_bytes += len;
    if (ctx->buffered > 0) {
        size_t take = 64u - ctx->buffered;
        if (take > len) take = len;
        memcpy(ctx->buffer + ctx->buffered, data, take);
        ctx->buffered += take;
        data += take;
        len -= take;
        if (ctx->buffered == 64u) {
            sha256_transform(ctx->state, ctx->buffer);
            ctx->buffered = 0;
        }
    }
    while (len >= 64u) {
        sha256_transform(ctx->state, data);
        data += 64u;
        len -= 64u;
    }
    if (len > 0) {
        memcpy(ctx->buffer, data, len);
        ctx->buffered = len;
    }
}

static void sha256_final(sha256_ctx_t *ctx, uint8_t digest[32])
{
    uint64_t bits = ctx->total_bytes * 8u;
    uint8_t pad = 0x80u;
    sha256_update(ctx, &pad, 1u);
    uint8_t zero = 0u;
    while (ctx->buffered != 56u) {
        sha256_update(ctx, &zero, 1u);
    }
    uint8_t len_be[8];
    for (int i = 0; i < 8; ++i) {
        len_be[i] = (uint8_t)(bits >> (56u - (unsigned)i * 8u));
    }
    sha256_update(ctx, len_be, 8u);
    for (int i = 0; i < 8; ++i) {
        digest[i * 4 + 0] = (uint8_t)(ctx->state[i] >> 24);
        digest[i * 4 + 1] = (uint8_t)(ctx->state[i] >> 16);
        digest[i * 4 + 2] = (uint8_t)(ctx->state[i] >> 8);
        digest[i * 4 + 3] = (uint8_t)(ctx->state[i]);
    }
}

static nmo_status_t read_and_hash_file_bytes(const char *path, uint8_t **out_bytes,
                                             size_t *out_size, uint8_t digest[32])
{
    *out_bytes = NULL;
    *out_size = 0;

    FILE *fp = nmo_platform_fopen(path, "rb");
    if (!fp) return NMO_ERR_CANT_READ_FILE;

    size_t cap = 32768u;
    if (fseek(fp, 0, SEEK_END) == 0) {
        long end = ftell(fp);
        if (end > 0 && (uint64_t)end < (uint64_t)(SIZE_MAX - 1u)) {
            cap = (size_t)end + 1u;
        }
        if (fseek(fp, 0, SEEK_SET) != 0) {
            fclose(fp);
            return NMO_ERR_CANT_READ_FILE;
        }
    }

    uint8_t *bytes = malloc(cap);
    if (!bytes) {
        fclose(fp);
        return NMO_ERR_NOMEM;
    }

    sha256_ctx_t ctx;
    sha256_init(&ctx);
    size_t used = 0;
    for (;;) {
        if (used == cap) {
            size_t next_cap = cap <= SIZE_MAX / 2u ? cap * 2u : SIZE_MAX;
            if (next_cap == cap) {
                free(bytes);
                fclose(fp);
                return NMO_ERR_NOMEM;
            }
            uint8_t *grown = realloc(bytes, next_cap);
            if (!grown) {
                free(bytes);
                fclose(fp);
                return NMO_ERR_NOMEM;
            }
            bytes = grown;
            cap = next_cap;
        }
        size_t n = fread(bytes + used, 1u, cap - used, fp);
        if (n > 0) {
            sha256_update(&ctx, bytes + used, n);
            used += n;
        }
        if (n < cap - used) {
            bool err = ferror(fp) != 0;
            fclose(fp);
            if (err) {
                free(bytes);
                return NMO_ERR_CANT_READ_FILE;
            }
            break;
        }
    }

    sha256_final(&ctx, digest);
    if (used == 0) {
        free(bytes);
        bytes = NULL;
    }
    *out_bytes = bytes;
    *out_size = used;
    return NMO_OK;
}

/* ============================================================================
 * Counting allocator (accessed only under cache->mutex or during teardown)
 * ============================================================================ */

typedef struct cache_alloc_header {
    void *raw;
    size_t bytes;
} cache_alloc_header_t;

struct nmo_engine_module_cache {
    nmo_platform_mutex_t mutex;
    nmo_context_t *context;
    nmo_allocator_t allocator;
    nmo_engine_file_options_t files;
    size_t refs;
    size_t bytes;
    eng_shared_module_t *buckets[MODULE_CACHE_BUCKETS];
};

static void *cache_alloc(void *ctx, size_t size, size_t alignment)
{
    nmo_engine_module_cache_t *cache = (nmo_engine_module_cache_t *)ctx;
    if (size == 0) return NULL;
    if (alignment < _Alignof(cache_alloc_header_t)) alignment = _Alignof(cache_alloc_header_t);
    if ((alignment & (alignment - 1u)) != 0) return NULL;
    size_t extra = sizeof(cache_alloc_header_t) + alignment - 1u;
    if (size > SIZE_MAX - extra) return NULL;
    size_t total = size + extra;
    void *raw = malloc(total);
    if (!raw) return NULL;
    uintptr_t start = (uintptr_t)raw + sizeof(cache_alloc_header_t);
    uintptr_t aligned = (start + (alignment - 1u)) & ~(uintptr_t)(alignment - 1u);
    cache_alloc_header_t *hdr = (cache_alloc_header_t *)(aligned - sizeof(cache_alloc_header_t));
    size_t accounted = nmo_platform_heap_bytes(raw, total);
    hdr->raw = raw;
    hdr->bytes = accounted;
    cache->bytes += accounted;
    return (void *)aligned;
}

static void cache_free(void *ctx, void *ptr)
{
    if (!ptr) return;
    nmo_engine_module_cache_t *cache = (nmo_engine_module_cache_t *)ctx;
    cache_alloc_header_t *hdr = (cache_alloc_header_t *)((unsigned char *)ptr - sizeof(cache_alloc_header_t));
    void *raw = hdr->raw;
    size_t accounted = hdr->bytes;
    cache->bytes -= accounted;
    free(raw);
}

/* ============================================================================
 * Cache lifecycle and lookup
 * ============================================================================ */

static void destroy_entry(eng_shared_module_t *entry)
{
    if (!entry) return;
    nmo_script_model_destroy(entry->model);
    if (entry->meta_arena) nmo_arena_destroy(entry->meta_arena);
    if (entry->document) nmo_document_release(entry->document);
    free(entry);
}

nmo_engine_module_cache_t *nmo_engine_module_cache_create(nmo_context_t *context,
                                                          const nmo_engine_file_options_t *files)
{
    if (!context) return NULL;
    nmo_engine_module_cache_t *cache = calloc(1, sizeof(*cache));
    if (!cache) return NULL;
    if (!nmo_platform_mutex_init(&cache->mutex)) {
        free(cache);
        return NULL;
    }
    nmo_context_retain(context);
    cache->context = context;
    cache->allocator = nmo_allocator_custom(cache_alloc, cache_free, cache);
    if (files != NULL) cache->files = *files;
    cache->refs = 1;
    cache->bytes = nmo_platform_heap_bytes(cache, sizeof(*cache));
    return cache;
}

bool eng_module_cache_retain(nmo_engine_module_cache_t *cache)
{
    if (!cache) return true;
    nmo_platform_mutex_lock(&cache->mutex);
    bool ok = cache->refs < SIZE_MAX;
    if (ok) ++cache->refs;
    nmo_platform_mutex_unlock(&cache->mutex);
    return ok;
}

void eng_module_cache_release(nmo_engine_module_cache_t *cache)
{
    if (!cache) return;
    nmo_platform_mutex_lock(&cache->mutex);
    bool last = --cache->refs == 0;
    nmo_platform_mutex_unlock(&cache->mutex);
    if (!last) return;
    for (size_t i = 0; i < MODULE_CACHE_BUCKETS; ++i) {
        eng_shared_module_t *entry = cache->buckets[i];
        while (entry) {
            eng_shared_module_t *next = entry->next;
            destroy_entry(entry);
            entry = next;
        }
    }
    nmo_context_release(cache->context);
    nmo_platform_mutex_destroy(&cache->mutex);
    free(cache);
}

void nmo_engine_module_cache_destroy(nmo_engine_module_cache_t *cache)
{
    eng_module_cache_release(cache);
}

size_t nmo_engine_module_cache_bytes(nmo_engine_module_cache_t *cache)
{
    if (!cache) return 0;
    nmo_platform_mutex_lock(&cache->mutex);
    size_t bytes = cache->bytes;
    nmo_platform_mutex_unlock(&cache->mutex);
    return bytes;
}

nmo_status_t nmo_engine_set_module_cache(nmo_engine_t *engine, nmo_engine_module_cache_t *cache)
{
    if (!engine) return NMO_ERR_INVALID_ARGUMENT;
    if (engine->started) return NMO_ERR_INVALID_STATE;
    if (engine->module_cache == cache) return NMO_OK;
    if (!eng_module_cache_retain(cache)) return NMO_ERR_NOMEM;
    nmo_engine_module_cache_t *previous = engine->module_cache;
    engine->module_cache = cache;
    eng_module_cache_release(previous);
    return NMO_OK;
}

static size_t digest_bucket(const uint8_t digest[32])
{
    uint64_t h = 0;
    memcpy(&h, digest, sizeof(h));
    return (size_t)(h % MODULE_CACHE_BUCKETS);
}

static nmo_status_t parse_behavior_budget(const nmo_document_t *document, bool *out_has, int32_t *out_budget)
{
    *out_has = false;
    *out_budget = NMO_ENGINE_DEFAULT_MAX_ITERATIONS;
    const nmo_file_state_t *file = nmo_document_get_file_state(document);
    if (!file || !file->manager_data_count) return NMO_OK;
    nmo_arena_t *scratch = nmo_arena_create(NULL, 4096u);
    if (!scratch) return NMO_ERR_NOMEM;
    nmo_status_t status = NMO_OK;
    for (uint32_t i = 0; i < file->manager_data_count; ++i) {
        const nmo_manager_data_t *manager = &file->manager_data[i];
        if (!nmo_guid_equals(manager->guid, NMO_MANAGER_GUID_BEHAVIOR)) continue;
        int32_t budget = NMO_ENGINE_DEFAULT_MAX_ITERATIONS;
        if (manager->chunk != NULL) {
            nmo_arena_reset(scratch);
            nmo_chunk_t *chunk = nmo_chunk_clone(manager->chunk, scratch);
            if (!chunk) {
                status = NMO_ERR_NOMEM;
                break;
            }
            if (nmo_chunk_start_read(chunk) != NMO_OK ||
                nmo_chunk_seek_identifier(chunk, 0x58d621aeu) != NMO_OK ||
                nmo_chunk_read_int(chunk, &budget) != NMO_OK) {
                status = NMO_ERR_INVALID_FORMAT;
                break;
            }
        }
        *out_has = true;
        *out_budget = budget;
    }
    nmo_arena_destroy(scratch);
    return status;
}

nmo_status_t eng_module_cache_load(nmo_engine_module_cache_t *cache, const char *path,
                                   eng_shared_module_t **out_entry)
{
    if (!cache || !path || !out_entry) return NMO_ERR_INVALID_ARGUMENT;
    *out_entry = NULL;
    uint8_t digest[32];
    uint8_t *bytes = NULL;
    size_t byte_size = 0;
    nmo_status_t read_status = read_and_hash_file_bytes(path, &bytes, &byte_size, digest);
    if (read_status != NMO_OK) {
        return read_status;
    }
    uint64_t file_size = (uint64_t)byte_size;
    size_t bucket = digest_bucket(digest);
    nmo_platform_mutex_lock(&cache->mutex);
    for (eng_shared_module_t *it = cache->buckets[bucket]; it != NULL; it = it->next) {
        if (it->file_size == file_size && memcmp(it->digest, digest, sizeof(digest)) == 0) {
            *out_entry = it;
            nmo_platform_mutex_unlock(&cache->mutex);
            free(bytes);
            return NMO_OK;
        }
    }

    nmo_document_desc_t desc;
    nmo_load_options_t options;
    eng_file_load_setup(&cache->files, &cache->allocator, &desc, &options);
    nmo_document_t *document = NULL;
    nmo_status_t load_status =
        nmo_document_load_memory_ex(cache->context, bytes, byte_size, &options, &desc, &document);
    free(bytes);
    if (load_status != NMO_OK) {
        nmo_platform_mutex_unlock(&cache->mutex);
        return load_status == NMO_ERR_NOMEM ? NMO_ERR_NOMEM : NMO_ERR_CANT_READ_FILE;
    }

    eng_shared_module_t *entry = calloc(1, sizeof(*entry));
    if (!entry) {
        nmo_document_release(document);
        nmo_platform_mutex_unlock(&cache->mutex);
        return NMO_ERR_NOMEM;
    }
    memcpy(entry->digest, digest, sizeof(digest));
    entry->file_size = file_size;
    entry->document = document;
    entry->repo = (nmo_object_repository_t *)nmo_document_get_repository(document);
    if (!entry->repo) {
        destroy_entry(entry);
        nmo_platform_mutex_unlock(&cache->mutex);
        return NMO_ERR_INVALID_STATE;
    }

    size_t obj_count = nmo_object_repository_get_count(entry->repo);
    nmo_object_id_t highest = 0;
    for (size_t i = 0; i < obj_count; ++i) {
        const nmo_object_t *object = nmo_object_repository_get_by_index(entry->repo, i);
        nmo_object_id_t id = object != NULL ? nmo_object_get_id(object) : 0u;
        if (id > highest) highest = id;
    }
    entry->highest_id = highest;

    nmo_status_t status = nmo_script_model_build(document, &cache->allocator, &entry->model);
    if (status == NMO_OK) {
        entry->meta_arena = nmo_arena_create(&cache->allocator, 4096u);
        if (!entry->meta_arena) status = NMO_ERR_NOMEM;
    }
    if (status == NMO_OK) {
        nmo_status_t msg_st = nmo_document_message_names(document, entry->meta_arena,
                                                         &entry->message_names,
                                                         &entry->message_name_count);
        if (msg_st != NMO_OK && msg_st != NMO_ERR_NOT_FOUND) status = msg_st;
    }
    if (status == NMO_OK) {
        nmo_status_t attr_st = nmo_document_attribute_types(document, entry->meta_arena,
                                                            &entry->attributes);
        if (attr_st != NMO_OK && attr_st != NMO_ERR_NOT_FOUND) status = attr_st;
    }
    if (status == NMO_OK) {
        status = parse_behavior_budget(document, &entry->has_behavior_budget,
                                       &entry->behavior_budget);
    }
    if (status != NMO_OK) {
        destroy_entry(entry);
        nmo_platform_mutex_unlock(&cache->mutex);
        return status;
    }

    cache->bytes += nmo_platform_heap_bytes(entry, sizeof(*entry));
    entry->next = cache->buckets[bucket];
    cache->buckets[bucket] = entry;
    *out_entry = entry;
    nmo_platform_mutex_unlock(&cache->mutex);
    return NMO_OK;
}
#else
typedef int eng_module_cache_unused_t;
#endif
