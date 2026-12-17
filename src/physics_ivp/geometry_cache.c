#include "geometry_cache.h"
#include "../platform/platform.h"
#include "../platform/threads.h"

#include <stdlib.h>
#include <string.h>

typedef struct nmo_ivp_geometry_entry {
    struct nmo_ivp_geometry_entry *next;
    nmo_physics_ivp_geometry_cache_t *owner;
    nmo_allocator_t allocator;
    ivp_compact_surface_t *surface;
#ifdef NMO_IVP_QBVH
    ivp_qbvh_t *qbvh;
#endif
    uint64_t hash;
    size_t size, allocated, references;
} geometry_entry_t;

struct nmo_physics_ivp_geometry_cache {
    nmo_platform_mutex_t mutex;
    geometry_entry_t *entries[257];
    size_t bytes;
};

nmo_physics_ivp_geometry_cache_t *nmo_physics_ivp_geometry_cache_create(void)
{
    nmo_physics_ivp_geometry_cache_t *cache = calloc(1, sizeof(*cache));
    if (cache && !nmo_platform_mutex_init(&cache->mutex)) {
        free(cache);
        return NULL;
    }
    if (cache) cache->bytes = nmo_platform_heap_bytes(cache, sizeof(*cache));
    return cache;
}

void nmo_physics_ivp_geometry_cache_destroy(nmo_physics_ivp_geometry_cache_t *cache)
{
    if (!cache) return;
    nmo_platform_mutex_destroy(&cache->mutex);
    free(cache);
}

size_t nmo_physics_ivp_geometry_cache_bytes(nmo_physics_ivp_geometry_cache_t *cache)
{
    if (!cache) return 0;
    nmo_platform_mutex_lock(&cache->mutex);
    size_t bytes = cache->bytes;
    nmo_platform_mutex_unlock(&cache->mutex);
    return bytes;
}

static void release_bytes(void *ptr, size_t size, void *ctx)
{
    (void)size;
    nmo_free(ctx, ptr);
}

static void free_surface(nmo_allocator_t allocator, ivp_compact_surface_t *surface)
{
    const ivp_allocator_t release = {.free = release_bytes, .ctx = &allocator};
    ivp_compact_surface_free(&release, surface);
}

#ifdef NMO_IVP_QBVH
/* The immutable index borrows the canonical surface. Keep both outside the
 * rewind region and fall back to the original traversal on allocation failure. */
static ivp_qbvh_t *build_qbvh(const ivp_compact_surface_t *surface)
{
    return ivp_surface_get_single_convex(surface) ? NULL : ivp_qbvh_build(surface, NULL);
}

void nmo_ivp_geometry_bind_qbvh(nmo_ivp_shape_t *shape)
{
    ivp_qbvh_t *tree;
    if (shape->shared) {
        tree = shape->shared->qbvh;
    } else {
        tree = build_qbvh(shape->surman.compact_surface);
        shape->surface_bytes += ivp_qbvh_memory_bytes(tree);
    }
    ivp_surman_polygon_set_qbvh(&shape->surman, tree);
}
#endif

geometry_entry_t *nmo_ivp_geometry_retain(nmo_physics_ivp_geometry_cache_t *cache,
        ivp_compact_surface_t **surface, const nmo_allocator_t *allocator, size_t allocated)
{
    int blob_size = ivp_surface_get_byte_size(*surface);
    if (blob_size < (int)sizeof(**surface)) return NULL;
    size_t size = (size_t)blob_size;
    const unsigned char *bytes = (const unsigned char *)*surface;
    uint64_t hash = UINT64_C(14695981039346656037);
    for (size_t i = 0; i < size; ++i) hash = (hash ^ bytes[i]) * UINT64_C(1099511628211);
    nmo_platform_mutex_lock(&cache->mutex);
    geometry_entry_t **bucket = &cache->entries[hash % 257];
    for (geometry_entry_t *entry = *bucket; entry; entry = entry->next) {
        if (entry->hash != hash || entry->size != size || memcmp(entry->surface, bytes, size))
            continue;
        if (entry->references == SIZE_MAX) {
            nmo_platform_mutex_unlock(&cache->mutex);
            return NULL;
        }
        ++entry->references;
        nmo_platform_mutex_unlock(&cache->mutex);
        free_surface(*allocator, *surface);
        *surface = entry->surface;
        return entry;
    }
    geometry_entry_t *entry = malloc(sizeof(*entry));
    if (entry) {
        allocated += nmo_platform_heap_bytes(entry, sizeof(*entry));
        *entry = (geometry_entry_t){.owner = cache, .surface = *surface, .allocator = *allocator,
            .references = 1, .hash = hash, .size = size, .allocated = allocated, .next = *bucket};
#ifdef NMO_IVP_QBVH
        entry->qbvh = build_qbvh(entry->surface);
        entry->allocated += ivp_qbvh_memory_bytes(entry->qbvh);
#endif
        *bucket = entry;
        cache->bytes += entry->allocated;
    }
    nmo_platform_mutex_unlock(&cache->mutex);
    return entry;
}

void nmo_ivp_geometry_release(geometry_entry_t *entry)
{
    nmo_physics_ivp_geometry_cache_t *cache = entry->owner;
    nmo_platform_mutex_lock(&cache->mutex);
    if (--entry->references) {
        nmo_platform_mutex_unlock(&cache->mutex);
        return;
    }
    geometry_entry_t **link = &cache->entries[entry->hash % 257];
    while (*link != entry) link = &(*link)->next;
    *link = entry->next;
    cache->bytes -= entry->allocated;
    nmo_platform_mutex_unlock(&cache->mutex);
#ifdef NMO_IVP_QBVH
    ivp_qbvh_destroy(entry->qbvh, NULL);
#endif
    free_surface(entry->allocator, entry->surface);
    free(entry);
}
