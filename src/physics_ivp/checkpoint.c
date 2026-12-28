#include "checkpoint.h"
#include "physics_ivp_internal.h"
#include "geometry_cache.h"

#include "../region/region_patch.h"
#include "engine/nmo_engine_checkpoint_provider.h"
#include "platform/nmo_platform.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>

/* The region contains only the stable pointer to this owner-thread workspace.
 * It holds one complete decode and scratch for this world's packed changed lines. */
struct nmo_ivp_workspace {
    nmo_physics_ivp_geometry_cache_t *geometry;
    uint64_t last_serial, cached_serial, cached_root_serial;
    size_t cached_size, directory_capacity;
    nmo_region_patch_t directory; /* Owns only the previous image's tile directory. */
    nmo_checkpoint_buffer_t decoded, lines, encode_scratch;
    nmo_ivp_shape_t **outgoing;
    size_t outgoing_capacity;
    const nmo_ivp_image_t *staged_image;
    const unsigned char *staged_bytes;
    size_t staged_outgoing_count;
    bool staged_active;
};

#ifdef NMO_IVP_HANDLE_WORLD
#include <stdatomic.h>

/* Match the bindings in creation order, including inert entries left over
 * from an environment close. Never copy an adapter pointer into a peer. */
typedef struct motion_body {
    ivp_body_h_t handle;
    nmo_object_id_t entity;
    float scale[3];
} motion_body_t;

typedef struct motion_map {
    _Atomic size_t refs;
    size_t count;
    motion_body_t bodies[];
} motion_map_t;

static void drop_map(motion_map_t *map)
{
    if (map && atomic_fetch_sub_explicit(&map->refs, 1, memory_order_acq_rel) == 1)
        free(map);
}

static bool retain_map(motion_map_t *map)
{
    size_t refs = atomic_load_explicit(&map->refs, memory_order_relaxed);
    do {
        if (refs == SIZE_MAX) return false;
    } while (!atomic_compare_exchange_weak_explicit(&map->refs, &refs, refs + 1,
                                                     memory_order_relaxed, memory_order_relaxed));
    return true;
}

static motion_map_t *capture_map(const nmo_physics_ivp_t *p)
{
    if (p->body_count > (SIZE_MAX - sizeof(motion_map_t)) / sizeof(motion_body_t))
        return NULL;
    motion_map_t *map = malloc(sizeof(*map) + p->body_count * sizeof(*map->bodies));
    if (!map) return NULL;
    atomic_init(&map->refs, 1);
    map->count = p->body_count;
    for (size_t i = 0; i < map->count; ++i) {
        const ivp_body_t *b = p->bodies[i];
        map->bodies[i].handle = b->handle;
        map->bodies[i].entity = b->entity;
        memcpy(map->bodies[i].scale, b->world_scale, sizeof(b->world_scale));
    }
    return map;
}

typedef struct joint_root {
    ivp_joint_t *local;
    ivp_joint_t value;
} joint_root_t;

#ifdef NMO_COW_ENABLED
/* Local mirrors of disjoint spans within the adapter region. Never exported. */
typedef struct binding_root {
    size_t bodies, slots, shapes;
    ivp_body_t **order;
    uint32_t *indices;
    nmo_ivp_shape_t **cache;
    ivp_body_t bank[NMO_IVP_BODY_SLOTS];
    ivp_body_t *items[NMO_IVP_BODY_SLOTS];
    uint32_t by_slot[NMO_IVP_BODY_SLOTS];
    size_t name_count;
    nmo_ivp_shape_t *names[]; /* the named shapes and the free entries after them */
} binding_root_t;

static binding_root_t *capture_bindings(const nmo_physics_ivp_t *p)
{
    if (p->body_capacity < NMO_IVP_BODY_SLOTS || p->slot_capacity < NMO_IVP_BODY_SLOTS ||
        p->body_count >= NMO_IVP_BODY_SLOTS || p->shape_count > NMO_IVP_SHAPE_LIMIT)
        return NULL;
    const size_t count = p->shape_capacity < NMO_IVP_SHAPE_LIMIT ? p->shape_capacity : NMO_IVP_SHAPE_LIMIT;
    binding_root_t *r = calloc(1, sizeof(*r) + count * sizeof(*r->names));
    if (!r) return NULL;
    r->name_count = count;
    r->bodies = p->body_count;
    r->slots = p->slot_count;
    r->shapes = p->shape_count;
    r->order = p->bodies;
    r->indices = p->by_slot;
    r->cache = p->shapes;
    memcpy(r->bank, p->body_slots, sizeof(r->bank));
    memcpy(r->items, p->bodies, sizeof(r->items));
    memcpy(r->by_slot, p->by_slot, sizeof(r->by_slot));
    if (count) memcpy(r->names, p->shapes, count * sizeof(*r->names));
    return r;
}
#endif
#endif

/* Local relative images may share the ordered pins only when the entire
 * adapter is unchanged outside joint slots. These never cross workers. */
typedef struct shape_pins {
    size_t refs;
    nmo_ivp_shape_t *items[];
} shape_pins_t;

struct nmo_ivp_image {
#if defined(NMO_COW_ENABLED) && defined(NMO_IVP_HANDLE_WORLD)
    motion_map_t *map;
    joint_root_t *bindings; /* only kept by a local full root */
    size_t joint_count, joint_slots;
    binding_root_t *adapter;
    bool remap; /* body order or generation changed */
    bool bindings_only;
#endif
    ivp_memory_image_info_t info;
    size_t size, shape_capacity;
    const struct nmo_ivp_image *root;
    nmo_region_patch_t patch;
    uint64_t serial;
    unsigned char *bytes;
    size_t shape_count;
#ifdef NMO_IVP_HANDLE_WORLD
    ivp_world_snapshot_t *snapshot;
#endif
    shape_pins_t *pins;
    nmo_ivp_shape_t **shapes;
};

/* The physics provider allocator accepts unsized frees. Keep IVP's exact allocation
 * size in its own image; adding a full header preserves native alignment. */
typedef union ivp_adapter_header {
    size_t size;
    unsigned char padding[IVP_STORAGE_ALIGNMENT];
} ivp_adapter_header_t;

static void *adapter_allocate(void *ctx, size_t size, size_t alignment) {
    if (!size || alignment > IVP_STORAGE_ALIGNMENT ||
        size > SIZE_MAX - sizeof(ivp_adapter_header_t))
        return NULL;
    size_t total = size + sizeof(ivp_adapter_header_t);
    ivp_adapter_header_t *header = ivp_alloc(ivp_memory_region_allocator(ctx), total);
    if (!header)
        return NULL;
    header->size = total;
    return header + 1;
}

static void adapter_free(void *ctx, void *data) {
    if (!data)
        return;
    ivp_adapter_header_t *header = (ivp_adapter_header_t *)data - 1;
    ivp_free(ivp_memory_region_allocator(ctx), header, header->size);
}

nmo_physics_ivp_t *nmo_ivp_region_adapter_create(void) {
    ivp_memory_region_t *region = ivp_memory_region_create(0, NULL);
    if (!region)
        return NULL;
    nmo_physics_ivp_t *p = ivp_alloc(ivp_memory_region_allocator(region), sizeof(*p));
    if (!p || !(p->workspace = calloc(1, sizeof(*p->workspace)))) {
        ivp_memory_region_destroy(region);
        return NULL;
    }
    p->region = region;
    p->region_allocator = nmo_allocator_custom(adapter_allocate, adapter_free, region);
    return p;
}

nmo_physics_ivp_geometry_cache_t *nmo_ivp_geometry_cache(const nmo_physics_ivp_t *p)
{
    return p->workspace ? p->workspace->geometry : NULL;
}

nmo_status_t nmo_physics_ivp_attach_shared(nmo_engine_t *engine,
        nmo_physics_ivp_geometry_cache_t *cache, nmo_physics_ivp_t **out)
{
    if (!engine || !cache || !out || !nmo_engine_has_runtime_region(engine))
        return NMO_ERR_INVALID_ARGUMENT;
    nmo_status_t status = nmo_physics_ivp_attach(engine, out);
    if (status == NMO_OK) (*out)->workspace->geometry = cache;
    return status;
}

void nmo_ivp_region_adapter_destroy(nmo_physics_ivp_t *p) {
    free(p->workspace->outgoing);
    free(p->workspace->decoded.data);
    free(p->workspace->lines.data);
    free(p->workspace->encode_scratch.data);
    free(p->workspace->directory.tiles);
    free(p->workspace);
    ivp_memory_region_destroy(p->region);
}

static bool pin_shape(nmo_ivp_image_t *image, nmo_ivp_shape_t *shape) {
    if (shape) {
        if (shape->references == SIZE_MAX)
            return false;
        ++shape->references;
        image->shapes[image->shape_count++] = shape;
    }
    return true;
}

/* The decoded bytes survive destruction of their image and its root. Keeping a
 * private directory lets this world undo source-only lines on its next decode. */
static void remember_image(struct nmo_ivp_workspace *w, const nmo_ivp_image_t *image) {
    w->cached_serial = image->serial;
    w->cached_root_serial = 0;
    w->cached_size = image->size;
    size_t count = image->patch.count;
    if (count > w->directory_capacity) {
        nmo_region_tile_t *tiles = realloc(w->directory.tiles, count * sizeof(*tiles));
        if (!tiles)
            return; /* The exact decode remains usable. Rebuild other images from their root. */
        w->directory.tiles = tiles;
        w->directory_capacity = count;
    }
    if (count)
        memcpy(w->directory.tiles, image->patch.tiles, count * sizeof(*image->patch.tiles));
    w->directory.count = count;
    w->cached_root_serial = image->root->serial;
}

#if defined(NMO_COW_ENABLED) && defined(NMO_IVP_HANDLE_WORLD)
static size_t changed_bytes(const void *a, const void *b, size_t size)
{
    const unsigned char *x = a, *y = b;
    size_t count = 0;
    for (size_t i = 0; i < size; ++i) count += x[i] != y[i];
    return count;
}

static size_t body_index(const nmo_physics_ivp_t *p, const ivp_body_t *b)
{
    uintptr_t offset = (uintptr_t)b - (uintptr_t)p->body_slots;
    if (offset >= sizeof(p->body_slots) || offset % sizeof(*b)) return NMO_IVP_BODY_SLOTS;
    return offset / sizeof(*b);
}

/* The ordered arrays, counts and distinct proxies are disjoint subsets
 * of the exported adapter. Exact difference counts exclude unrelated writes. */
static bool only_binding_changes(const nmo_physics_ivp_t *p, const nmo_ivp_image_t *root,
                               const unsigned char *live, const nmo_region_patch_t *patch,
                                 bool *remap)
{
    size_t n = changed_bytes(&p->joint_count, &root->joint_count, sizeof(size_t));
    for (size_t i = 0; i < p->joint_slots; ++i) {
        /* Slot storage is retained until teardown. Retiring a constraint
         * can permute the pointer array without moving any proxy. */
        if (root->bindings[i].local != p->joints[i]) {
            size_t j = 0;
            while (j < p->joint_slots && root->bindings[i].local != p->joints[j]) ++j;
            if (j == p->joint_slots) return false;
        }
        n += changed_bytes(&root->bindings[i].local, &p->joints[i], sizeof(ivp_joint_t *));
        n += changed_bytes(&root->bindings[i].value, root->bindings[i].local, sizeof(ivp_joint_t));
    }
    size_t changed = 0;
    /* The encoder has already proved equality outside the listed lines.
     * Compare only those lines, including a possibly short final line. */
    const size_t line = NMO_REGION_PATCH_LINE;
    for (size_t i = 0; i < patch->count; ++i) {
        const nmo_region_tile_t *tile = &patch->tiles[i];
        size_t offset = (size_t)tile->index * 64u * line;
        for (uint64_t mask = tile->lines; mask; mask >>= 1, offset += line) {
            if (!(mask & 1u)) continue;
            if (offset >= root->size) return false;
            size_t left = root->size - offset;
            size_t diff = changed_bytes(root->bytes + offset, live + offset, left < line ? left : line);
            changed += diff;
        }
    }
    if (changed == n) return true;
    const binding_root_t *r = root->adapter;
    if (!r || !root->map || changed < n || p->body_count > NMO_IVP_BODY_SLOTS ||
        p->slot_count > NMO_IVP_BODY_SLOTS || r->slots > NMO_IVP_BODY_SLOTS ||
        p->shape_count < r->shapes || p->shape_count > r->name_count ||
        p->bodies != r->order || p->by_slot != r->indices || p->shapes != r->cache)
        return false;
    bool used[NMO_IVP_BODY_SLOTS] = {false};
    for (size_t i = 0; i < p->body_count; ++i) {
        const ivp_body_t *b = p->bodies[i];
        size_t id = body_index(p, b);
        if (id == NMO_IVP_BODY_SLOTS || used[id] || b->owner != p ||
            (ivp_body_h_is_valid(b->handle) && nmo_ivp_world_lookup(p, b->handle) != b)) return false;
        used[id] = true;
    }
    for (size_t i = 0; i < NMO_IVP_BODY_SLOTS; ++i)
        if (!used[i] && p->body_slots[i].owner) return false;
    for (size_t i = 0; i < r->bodies; ++i)
        if (body_index(p, r->items[i]) == NMO_IVP_BODY_SLOTS) return false;
    /* Compaction clears the retired tail. No stale pointer is published. */
    for (size_t i = p->body_count; i < r->bodies; ++i)
        if (p->bodies[i]) return false;
    size_t order = p->body_count > r->bodies ? p->body_count : r->bodies;
    n += changed_bytes(&p->body_count, &r->bodies, sizeof(size_t)) +
         changed_bytes(&p->slot_count, &r->slots, sizeof(size_t)) +
         changed_bytes(&p->shape_count, &r->shapes, sizeof(size_t)) +
         changed_bytes(p->body_slots, r->bank, sizeof(r->bank)) +
         changed_bytes(p->bodies, r->items, order * sizeof(*r->items)) +
         changed_bytes(p->by_slot, r->by_slot, p->slot_count * sizeof(*r->by_slot));
    if (p->shape_count > r->shapes)
        n += changed_bytes(p->shapes + r->shapes, r->names + r->shapes,
                           (p->shape_count - r->shapes) * sizeof(*r->names));
    *remap = n == changed;
    return *remap;
}
#endif

static nmo_ivp_image_t *capture(const nmo_physics_ivp_t *p, const nmo_ivp_image_t *root,
                                bool project) {
    if (!p || !p->region || p->workspace->last_serial == UINT64_MAX)
        return NULL;
    if (root && root->root)
        return NULL;
    size_t limit = (SIZE_MAX - sizeof(shape_pins_t)) / sizeof(nmo_ivp_shape_t *);
    if (p->shape_count > limit || p->body_count > limit - p->shape_count)
        return NULL;
    size_t capacity = p->shape_count + p->body_count;
    nmo_ivp_image_t *image = calloc(1, sizeof(*image));
    if (!image)
        return NULL;
    image->root = root;
    image->size = ivp_memory_region_used(p->region);
    struct nmo_ivp_workspace *workspace = p->workspace;
    unsigned char *export_buf = NULL;
    if (root) {
        size_t needed = image->size ? image->size : 1u;
        if (workspace->decoded.capacity < needed) {
            unsigned char *next = realloc(workspace->decoded.data, needed);
            if (!next) {
                nmo_ivp_image_destroy(image);
                return NULL;
            }
            workspace->decoded.data = next;
            workspace->decoded.capacity = needed;
        }
        workspace->cached_serial = 0;
        workspace->cached_root_serial = 0;
        export_buf = workspace->decoded.data;
    } else {
        image->bytes = malloc(image->size);
        if (!image->bytes) {
            nmo_ivp_image_destroy(image);
            return NULL;
        }
        export_buf = image->bytes;
    }
    if (ivp_memory_region_export(p->region, export_buf, image->size, &image->info) != IVP_OK) {
        nmo_ivp_image_destroy(image);
        return NULL;
    }
    if (root &&
        (root->info.region_id != image->info.region_id ||
         !nmo_region_patch_encode_with_scratch(&image->patch, root->bytes, root->size, export_buf,
                                               image->size, NULL, 0, 0,
                                               project ? NMO_PATCH_DIRECTORY : NMO_PATCH_PREFER_RAW,
                                               &workspace->lines, &workspace->encode_scratch)))
        goto fail;
#ifdef NMO_IVP_HANDLE_WORLD
    if (p->world_failed) goto fail;
#ifdef NMO_COW_ENABLED
    if (!root && p->world_open && p->body_count) image->map = capture_map(p);
    if (image->map) image->adapter = capture_bindings(p);
    if (!root && p->joint_slots) {
        image->bindings = calloc(p->joint_slots, sizeof(*image->bindings));
        if (!image->bindings) goto fail;
        image->joint_count = p->joint_count;
        image->joint_slots = p->joint_slots;
        for (size_t i = 0; i < p->joint_slots; ++i) {
            image->bindings[i].local = p->joints[i];
            memcpy(&image->bindings[i].value, p->joints[i], sizeof(ivp_joint_t));
        }
    } else if (root && image->patch.count &&
               root->joint_slots == p->joint_slots && root->size == image->size) {
        image->bindings_only = only_binding_changes(p, root, export_buf, &image->patch,
                                                     &image->remap) && !image->remap;
    }
#endif
#endif
    bool same = root && root->size == image->size && !image->patch.count;
#if defined(NMO_COW_ENABLED) && defined(NMO_IVP_HANDLE_WORLD)
    same = same || image->bindings_only;
#endif
    /* The publisher retains the live adapter throughout projection. Only
     * the packet pins geometry, so it can outlive this temporary image. */
    if (!project && same && root->pins) {
        if (root->pins->refs == SIZE_MAX) goto fail;
        image->pins = root->pins;
        ++image->pins->refs;
        image->shapes = image->pins->items;
        image->shape_count = root->shape_count;
    } else if (!project && capacity) {
        image->pins = malloc(sizeof(shape_pins_t) + capacity * sizeof(*image->shapes));
        if (!image->pins) goto fail;
        image->pins->refs = 1;
        image->shapes = image->pins->items;
        image->shape_capacity = capacity;
        for (size_t i = 0; i < p->shape_count; ++i)
            if (!pin_shape(image, p->shapes[i])) goto fail;
        for (size_t i = 0; i < p->body_count; ++i)
            if (!pin_shape(image, p->bodies[i]->shape)) goto fail;
    }
#ifdef NMO_IVP_HANDLE_WORLD
    image->snapshot = ivp_world_capture_with_parent(p->world, root ? root->snapshot : NULL, NULL);
    if (!image->snapshot) goto fail;
#endif
    image->serial = ++workspace->last_serial;
    if (root && !project)
        remember_image(workspace, image);
    return image;
fail:
    nmo_ivp_image_destroy(image);
    return NULL;
}

nmo_ivp_image_t *nmo_ivp_capture(const nmo_physics_ivp_t *p) {
    return capture(p, NULL, false);
}

static bool valid_full_image(const nmo_physics_ivp_t *p, const nmo_ivp_image_t *root) {
    return root && !root->root &&
           ivp_memory_region_validate_image(p->region, root->info, root->bytes, root->size) ==
               IVP_OK;
}

static bool decode(const nmo_ivp_image_t *image, nmo_checkpoint_buffer_t *full,
                   nmo_checkpoint_buffer_t *lines, const struct nmo_ivp_workspace *source) {
    const nmo_ivp_image_t *root = image->root;
    if (nmo_region_patch_prepare(&image->patch, root->size, image->size, lines) != NMO_OK)
        return false;
    if (full->capacity < image->size) {
        unsigned char *next = realloc(full->data, image->size);
        if (!next)
            return false;
        full->data = next;
        full->capacity = image->size;
    }
    /* prepare verified coverage of every byte above the root's watermark. */
    if (source) {
        nmo_region_patch_undo(&source->directory, source->cached_size, &image->patch, root->bytes,
                              root->size, full->data, image->size);
    } else {
        size_t shared = root->size < image->size ? root->size : image->size;
        memcpy(full->data, root->bytes, shared);
    }
    nmo_region_patch_apply(&image->patch, lines, full->data, image->size);
    return true;
}

static const unsigned char *prepare(nmo_physics_ivp_t *p, const nmo_ivp_image_t *image) {
    if (!p || !p->region || !image)
        return NULL;
    if (!image->root)
        return valid_full_image(p, image) ? image->bytes : NULL;
    if (image->root->info.region_id != image->info.region_id ||
        image->info.size != image->size || !valid_full_image(p, image->root))
        return NULL;
    struct nmo_ivp_workspace *workspace = p->workspace;
    if (workspace->cached_serial == image->serial) {
        if (ivp_memory_region_validate_image(p->region, image->info, workspace->decoded.data,
                                             image->size) != IVP_OK)
            return NULL;
        return workspace->decoded.data;
    }
    bool same_root =
        workspace->cached_serial && workspace->cached_root_serial == image->root->serial;
    workspace->cached_serial = 0;
    if (!decode(image, &workspace->decoded, &workspace->lines, same_root ? workspace : NULL))
        return NULL;
    if (ivp_memory_region_validate_image(p->region, image->info, workspace->decoded.data,
                                         image->size) != IVP_OK)
        return NULL;
    remember_image(workspace, image);
    return workspace->decoded.data;
}

/* Import overwrites the live shape tables. Keep the references they currently own
 * outside the region until the checked import has committed. */
static bool stage_outgoing(nmo_physics_ivp_t *p, size_t *count) {
    struct nmo_ivp_workspace *workspace = p->workspace;
    size_t limit = SIZE_MAX / sizeof(*workspace->outgoing);
    if (p->shape_count > limit || p->body_count > limit - p->shape_count)
        return false;
    size_t needed = p->shape_count + p->body_count;
    if (needed > workspace->outgoing_capacity) {
        nmo_ivp_shape_t **table = realloc(workspace->outgoing, needed * sizeof(*table));
        if (!table)
            return false;
        workspace->outgoing = table;
        workspace->outgoing_capacity = needed;
    }
    *count = 0;
    for (size_t i = 0; i < p->shape_count; ++i) {
        if (p->shapes[i])
            workspace->outgoing[(*count)++] = p->shapes[i];
    }
    for (size_t i = 0; i < p->body_count; ++i) {
        if (p->bodies[i]->shape)
            workspace->outgoing[(*count)++] = p->bodies[i]->shape;
    }
    return true;
}

static bool prepare_provider(void *provider, const void *handle, void **out_token) {
    nmo_physics_ivp_t *p = provider;
    const nmo_ivp_image_t *image = handle;
    if (!p || !p->workspace || !image || !out_token || p->workspace->staged_active)
        return false;
    *out_token = NULL;
    const unsigned char *bytes = prepare(p, image);
    size_t outgoing_count = 0;
    if (!bytes || !stage_outgoing(p, &outgoing_count))
        return false;
#ifdef NMO_IVP_HANDLE_WORLD
    if (!image->snapshot || ivp_world_prepare_restore(p->world, image->snapshot) != IVP_OK)
        return false;
#endif
    size_t pinned = 0;
    while (pinned < image->shape_count && image->shapes[pinned]->references < SIZE_MAX) {
        ++image->shapes[pinned++]->references;
    }
    if (pinned != image->shape_count) {
#if defined(NMO_IVP_HANDLE_WORLD) && defined(IVP_WORLD_PREPARED_CACHE)
        ivp_world_discard_prepared(p->world);
#endif
        while (pinned)
            nmo_ivp_release_shape(image->shapes[--pinned]);
        return false;
    }
    struct nmo_ivp_workspace *workspace = p->workspace;
    workspace->staged_image = image;
    workspace->staged_bytes = bytes;
    workspace->staged_outgoing_count = outgoing_count;
    workspace->staged_active = true;
    *out_token = workspace;
    return true;
}

static void abort_provider(void *provider, void *token) {
    nmo_physics_ivp_t *p = provider;
    struct nmo_ivp_workspace *workspace = token;
    if (!p || !workspace || workspace != p->workspace || !workspace->staged_active)
        return;
    const nmo_ivp_image_t *image = workspace->staged_image;
#if defined(NMO_IVP_HANDLE_WORLD) && defined(IVP_WORLD_PREPARED_CACHE)
    ivp_world_discard_prepared(p->world);
#endif
    for (size_t i = image->shape_count; i > 0;)
        nmo_ivp_release_shape(image->shapes[--i]);
    workspace->staged_image = NULL;
    workspace->staged_bytes = NULL;
    workspace->staged_outgoing_count = 0;
    workspace->staged_active = false;
}

static void commit_provider(void *provider, void *token) {
    nmo_physics_ivp_t *p = provider;
    struct nmo_ivp_workspace *workspace = token;
    assert(p && workspace && workspace == p->workspace && workspace->staged_active);
    const nmo_ivp_image_t *image = workspace->staged_image;
#ifdef NMO_IVP_HANDLE_WORLD
    /* Both imports have passed preparation before either live store changes. */
    ivp_result_t result = ivp_world_restore(p->world, image->snapshot);
    assert(result == IVP_OK);
    (void)result;
#endif
    ivp_result_t st = ivp_memory_region_import(p->region, image->info,
                                               workspace->staged_bytes, image->size);
    assert(st == IVP_OK);
    (void)st;
    for (size_t i = 0; i < workspace->staged_outgoing_count; ++i)
        nmo_ivp_release_shape(workspace->outgoing[i]);
    workspace->staged_image = NULL;
    workspace->staged_bytes = NULL;
    workspace->staged_outgoing_count = 0;
    workspace->staged_active = false;
}

bool nmo_ivp_restore(nmo_physics_ivp_t *p, const nmo_ivp_image_t *image) {
    void *token = NULL;
    if (!prepare_provider(p, image, &token))
        return false;
    commit_provider(p, token);
    return true;
}

void nmo_ivp_image_destroy(nmo_ivp_image_t *image) {
    if (!image)
        return;
    if (image->pins && !--image->pins->refs) {
        for (size_t i = 0; i < image->shape_count; ++i)
            nmo_ivp_release_shape(image->shapes[i]);
        free(image->pins);
    }
#ifdef NMO_IVP_HANDLE_WORLD
#ifdef NMO_COW_ENABLED
    drop_map(image->map);
    free(image->adapter);
    free(image->bindings);
#endif
    if (image->snapshot) ivp_world_snapshot_release(image->snapshot);
#endif
    nmo_region_patch_free(&image->patch);
    free(image->bytes);
    free(image);
}

#ifdef NMO_IVP_HANDLE_WORLD
ivp_world_snapshot_t *nmo_ivp_image_share_dynamics(const nmo_ivp_image_t *image) {
    if (!image || !image->snapshot || !ivp_world_snapshot_is_portable(image->snapshot)) return NULL;
    return ivp_world_snapshot_retain(image->snapshot);
}

#ifdef NMO_COW_ENABLED
/* The packet holds immutable geometry, never a publisher's local surface
 * manager. The last entries describe additions to the named cache. */
typedef struct shape_ref {
    struct nmo_ivp_geometry_entry *geometry;
    size_t index;
    const char *name;
} shape_ref_t;

typedef struct topology {
    size_t slots, old_count, old_slots, old_shapes, shapes, bytes;
    uint8_t bank[NMO_IVP_BODY_SLOTS], prior[NMO_IVP_BODY_SLOTS];
    motion_map_t *before;
    shape_ref_t refs[];
} topology_t;

static void release_topology(topology_t *t, size_t count)
{
    if (!t) return;
    for (size_t i = 0; i < count + t->shapes - t->old_shapes; ++i)
        if (t->refs[i].geometry) nmo_ivp_geometry_release(t->refs[i].geometry);
    drop_map(t->before);
    free(t);
}

static topology_t *capture_topology(const nmo_physics_ivp_t *p, const nmo_ivp_image_t *image)
{
    const binding_root_t *r = image->root->adapter;
    if (p->shape_count < r->shapes) return NULL;
    const size_t extra = p->shape_count - r->shapes;
    if (extra > (SIZE_MAX - sizeof(topology_t)) / (sizeof(shape_ref_t) + 64) - p->body_count)
        return NULL;
    const size_t count = p->body_count + extra;
    size_t bytes = sizeof(topology_t) + count * sizeof(shape_ref_t);
    /* Store only occupied names in the packet tail. A native sphere has none. */
    for (size_t i = 0; i < count; ++i) {
        const nmo_ivp_shape_t *s = i < p->body_count ? p->bodies[i]->shape :
            p->shapes[r->shapes + i - p->body_count];
        if (!s) continue;
        if (!s->name || strlen(s->name) >= 64) return NULL;
        bytes += strlen(s->name) + 1;
    }
    topology_t *t = calloc(1, bytes);
    if (!t) return NULL;
    /* Root bindings are immutable and the packet may outlive the root. */
    if (!image->root->map || image->root->map->count != r->bodies ||
        !retain_map(image->root->map)) {
        free(t);
        return NULL;
    }
    t->before = image->root->map;
    t->bytes = nmo_platform_heap_bytes(t, bytes);
    t->slots = p->slot_count;
    for (size_t i = 0; i < r->bodies; ++i) t->prior[i] = (uint8_t)body_index(p, r->items[i]);
    for (size_t i = 0; i < p->body_count; ++i) t->bank[i] = (uint8_t)body_index(p, p->bodies[i]);
    t->old_count = r->bodies;
    t->old_slots = r->slots;
    t->old_shapes = r->shapes;
    t->shapes = p->shape_count;
    char *names = (char *)(t->refs + count);
    for (size_t i = 0; i < count; ++i) {
        shape_ref_t *ref = &t->refs[i];
        nmo_ivp_shape_t *s = i < p->body_count ? p->bodies[i]->shape :
            p->shapes[t->old_shapes + i - p->body_count];
        if (!s) continue; /* native sphere */
        while (ref->index < t->shapes && p->shapes[ref->index] != s) ++ref->index;
        if (ref->index == t->shapes || !nmo_ivp_geometry_pin(s->shared)) {
            release_topology(t, p->body_count);
            return NULL;
        }
        ref->geometry = s->shared;
        size_t length = strlen(s->name) + 1;
        ref->name = names;
        memcpy(names, s->name, length);
        names += length;
    }
    return t;
}

static bool prepare_topology(nmo_physics_ivp_t *p, const topology_t *t, size_t count,
                             nmo_ivp_shape_t **pending)
{
    if (p->slot_count != t->old_slots || p->body_capacity < count || p->slot_capacity < t->slots ||
        p->shape_count != t->old_shapes || p->shape_capacity < t->shapes) return false;
    for (size_t j = t->old_shapes; j < t->shapes; ++j) {
        const shape_ref_t *r = &t->refs[count + j - t->old_shapes];
        pending[j] = nmo_ivp_geometry_local(p, r->geometry, r->name);
        if (!pending[j]) return false;
    }
    for (size_t i = 0; i < t->old_count; ++i)
        if (p->bodies[i] != &p->body_slots[t->prior[i]]) return false;
    for (size_t i = 0; i < count; ++i) {
        const shape_ref_t *r = &t->refs[i];
        if (!r->geometry) continue;
        nmo_ivp_shape_t *s = r->index < t->old_shapes ? p->shapes[r->index] : pending[r->index];
        if (s->shared != r->geometry || strcmp(s->name, r->name) ||
            s->references > SIZE_MAX - count) return false;
    }
    return true;
}

static void install_topology(nmo_physics_ivp_t *p, const topology_t *t, const motion_map_t *map,
                             nmo_ivp_shape_t **pending)
{
    while (p->shape_count < t->shapes) {
        size_t j = p->shape_count++;
        p->shapes[j] = pending[j];
    }
    /* Shapes in the old and new order are pinned by the local cache.
     * Rebuild both indexes from the ordered handles, including holes. */
    for (size_t i = 0; i < p->body_count; ++i) {
        nmo_ivp_release_shape(p->bodies[i]->shape);
        memset(p->bodies[i], 0, sizeof(*p->bodies[i]));
        p->bodies[i] = NULL;
    }
    p->slot_count = t->slots;
    for (size_t i = 0; i < p->slot_count; ++i) p->by_slot[i] = UINT32_MAX;
    for (size_t i = 0; i < map->count; ++i) {
        const shape_ref_t *r = &t->refs[i];
        const motion_body_t *saved = &map->bodies[i];
        ivp_body_t *b = &p->body_slots[t->bank[i]];
        nmo_ivp_shape_t *s = r->geometry ? p->shapes[r->index] : NULL;
        if (s) ++s->references;
        b->shape = s;
        b->owner = p;
        b->entity = saved->entity;
        b->handle = saved->handle;
        memcpy(b->world_scale, saved->scale, sizeof(b->world_scale));
        p->bodies[i] = b;
    }
    p->body_count = map->count;
    nmo_ivp_world_reindex(p, 0);
}
#endif

struct nmo_ivp_motion {
#ifdef NMO_COW_ENABLED
    topology_t *topology;
#endif
    ivp_world_snapshot_t *snapshot;
    uint64_t root;
    unsigned char gravity[sizeof(ivp_vec3r_t)];
    size_t body_count, joint_count;
    ivp_joint_t *joints;
    size_t root_count, slots;
    ivp_joint_t *expected;
    size_t *order; /* destination index -> ordinal at the common root */
    motion_map_t *map;
};

static bool motion_ready(const nmo_physics_ivp_t *p)
{
    return p && p->world && p->workspace && !p->workspace->staged_active &&
           p->world_open && !p->world_failed && !p->in_event &&
           !ivp_world_pending_event_count(p->world) && !ivp_world_dropped_event_count(p->world);
}

void nmo_ivp_motion_destroy(nmo_ivp_motion_t *motion)
{
    if (!motion) return;
    if (motion->snapshot) ivp_world_snapshot_release(motion->snapshot);
#ifdef NMO_COW_ENABLED
    release_topology(motion->topology, motion->body_count);
#endif
    drop_map(motion->map);
    free(motion->order);
    free(motion->expected);
    free(motion->joints);
    free(motion);
}

static nmo_ivp_motion_t *capture_motion(nmo_physics_ivp_t *p, uint64_t root,
                                        const nmo_ivp_image_t *image)
{
    if (!root || !motion_ready(p)) return NULL;
    nmo_ivp_motion_t *m = calloc(1, sizeof(*m));
    if (!m) return NULL;
    /* Adapter equality covers the handle, scale and entity. Validate the
     * independently restored IVP client ids below even on a cache hit. */
    motion_map_t *shared = NULL;
#ifdef NMO_COW_ENABLED
    shared = image && image->root && image->size == image->root->size &&
        (!image->patch.count || image->bindings_only) ? image->root->map : NULL;
#endif
    if (shared) {
        if (shared->count != p->body_count) goto fail;
        if (!retain_map(shared)) goto fail;
        m->map = shared;
    } else {
        m->map = capture_map(p);
        if (!m->map) goto fail;
    }
    m->body_count = p->body_count;
    m->joint_count = p->joint_count;
    m->root = root;
    memcpy(m->gravity, &p->gravity, sizeof(m->gravity));
    if (m->joint_count) {
        m->joints = calloc(m->joint_count, sizeof(*m->joints));
        if (!m->joints) goto fail;
    }
    for (size_t i = 0; i < m->body_count; ++i) {
        const ivp_body_t *b = p->bodies[i];
        if (ivp_body_h_is_valid(b->handle)) {
            uint64_t client;
            if (nmo_ivp_world_lookup(p, b->handle) != b ||
                ivp_world_body_client_id(p->world, b->handle, &client) != IVP_OK ||
                client != b->entity) goto fail;
        }
    }
    for (size_t i = 0; i < m->joint_count; ++i) m->joints[i] = *p->joints[i];
    m->snapshot = image ? nmo_ivp_image_share_dynamics(image) : ivp_world_capture(p->world, NULL);
    if (m->snapshot && ivp_world_snapshot_is_portable(m->snapshot)) return m;
fail:
    nmo_ivp_motion_destroy(m);
    return NULL;
}

nmo_ivp_motion_t *nmo_ivp_motion_capture(nmo_physics_ivp_t *p, uint64_t root)
{
    return capture_motion(p, root, NULL);
}

nmo_ivp_image_t *nmo_ivp_capture_with_motion(nmo_physics_ivp_t *p, uint64_t root,
                                             const nmo_ivp_image_t *base,
                                             nmo_ivp_motion_t **out)
{
    if (!out) return NULL;
    *out = NULL;
    if (!root || !motion_ready(p) || (base && !valid_full_image(p, base))) return NULL;
    nmo_ivp_image_t *image = capture(p, base, false);
    if (!image) return NULL;
    /* No callback or simulation step between freezing the dynamics and
     * copying the owner-local bindings. Both outputs own a reference. */
    *out = capture_motion(p, root, image);
    if (!*out) {
        nmo_ivp_image_destroy(image);
        return NULL;
    }
    return image;
}

bool nmo_ivp_motion_restore(nmo_physics_ivp_t *p, uint64_t root, const nmo_ivp_motion_t *m)
{
    if (!m || !motion_ready(p) || root != m->root) return false;
    size_t prior = m->body_count;
    const motion_body_t *bindings = m->map->bodies;
#ifdef NMO_COW_ENABLED
    const topology_t *t = m->topology;
    if (t) {
        prior = t->old_count;
        bindings = t->before->bodies;
    }
#endif
    if (prior != p->body_count ||
        (m->expected ? (p->joint_count != m->root_count || p->joint_slots != m->slots ||
                        m->joint_count > m->slots) : m->joint_count != p->joint_count))
        return false;
    for (size_t i = 0; i < prior; ++i) {
        const ivp_body_t *b = p->bodies[i];
        const motion_body_t *saved = &bindings[i];
        if (!ivp_body_h_eq(saved->handle, b->handle) || saved->entity != b->entity ||
            memcmp(saved->scale, b->world_scale, sizeof(b->world_scale)) ||
            (ivp_body_h_is_valid(b->handle) && nmo_ivp_world_lookup(p, b->handle) != b))
            return false;
    }
    const ivp_joint_t *expected = m->expected ? m->expected : m->joints;
    for (size_t i = 0; i < p->joint_count; ++i) {
        const ivp_joint_t *j = p->joints[i];
        if (j->kind != expected[i].kind || j->alive != expected[i].alive ||
            !ivp_joint_h_eq(j->handle, expected[i].handle)) return false;
    }
    /* Preparation and commit run on this world's owner. All CK proxy
     * addresses, immutable geometry caches and scratch remain local. */
    ivp_joint_t **local = NULL;
    if (m->order) {
        local = calloc(m->slots, sizeof(*local));
        if (!local) return false;
        for (size_t i = 0; i < m->slots; ++i) local[i] = p->joints[m->order[i]];
    }
#ifdef NMO_COW_ENABLED
    nmo_ivp_shape_t *pending[NMO_IVP_SHAPE_LIMIT];
    if (t) memset(pending, 0, sizeof(pending));
#endif
    if (
#ifdef NMO_COW_ENABLED
        (t && !prepare_topology(p, t, m->body_count, pending)) ||
#endif
        ivp_world_restore(p->world, m->snapshot) != IVP_OK) {
#ifdef NMO_COW_ENABLED
        if (t)
            for (size_t j = t->old_shapes; j < t->shapes; ++j) nmo_ivp_release_shape(pending[j]);
#endif
        free(local);
        return false;
    }
#ifdef NMO_COW_ENABLED
    if (t) install_topology(p, t, m->map, pending);
#endif
    if (local) {
        memcpy(p->joints, local, m->slots * sizeof(*local));
        free(local);
    }
    if (m->expected) {
        for (size_t i = 0; i < m->joint_count; ++i) *p->joints[i] = m->joints[i];
        for (size_t i = m->joint_count; i < p->joint_count; ++i)
            memset(p->joints[i], 0, sizeof(ivp_joint_t));
        p->joint_count = m->joint_count;
    }
    memcpy(&p->gravity, m->gravity, sizeof(p->gravity));
    return true;
}

#endif
static void *capture_provider(void *provider, const void *root) {
    return capture(provider, root, false);
}

static bool provider_ready(const void *provider) {
    const nmo_physics_ivp_t *p = provider;
#ifdef NMO_IVP_HANDLE_WORLD
    if (p->world) return p->world_open && !p->world_failed;
#endif
    return p->env != NULL;
}

static bool belongs_provider(const void *provider, const void *root) {
    return valid_full_image(provider, root);
}

static bool contains_shape(const nmo_ivp_image_t *image, size_t count, const nmo_ivp_shape_t *shape) {
    for (size_t i = 0; i < count; ++i)
        if (image->shapes[i] == shape)
            return true;
    return false;
}

static size_t image_bytes(const void *handle, nmo_engine_checkpoint_stats_t *stats) {
    const nmo_ivp_image_t *image = handle;
    size_t dynamics_bytes = 0;
    stats->physics_raw_bytes += image->size;
#ifdef NMO_IVP_HANDLE_WORLD
    ivp_world_snapshot_stats_t dynamics;
    ivp_world_snapshot_get_stats(image->snapshot, &dynamics);
    stats->physics_raw_bytes += dynamics.used_bytes;
    dynamics_bytes = dynamics.snapshot_own_bytes;
#endif
    for (size_t i = 0; image->shape_capacity && i < image->shape_count; ++i) {
        const nmo_ivp_shape_t *shape = image->shapes[i];
        if ((image->root &&
             ((i < image->root->shape_count && image->root->shapes[i] == shape) ||
              contains_shape(image->root, image->root->shape_count, shape))) ||
            contains_shape(image, i, shape))
            continue;
        stats->geometry_bytes +=
            nmo_platform_aligned_heap_bytes(shape, sizeof(*shape), IVP_STORAGE_ALIGNMENT) +
            shape->surface_bytes;
        if (shape->name)
            stats->geometry_bytes +=
                nmo_platform_aligned_heap_bytes(shape->name, strlen(shape->name) + 1, 1);
    }
    return dynamics_bytes + nmo_platform_heap_bytes(image, sizeof(*image)) +
           (image->shape_capacity ? nmo_platform_heap_bytes(image->pins, sizeof(shape_pins_t) +
                                             image->shape_capacity * sizeof(*image->shapes)) : 0) +
#if defined(NMO_COW_ENABLED) && defined(NMO_IVP_HANDLE_WORLD)
           (image->map ? nmo_platform_heap_bytes(image->map, sizeof(*image->map) +
                                          image->map->count * sizeof(motion_body_t)) : 0) +
           nmo_platform_heap_bytes(image->adapter, image->adapter ? sizeof(binding_root_t) +
                                   image->adapter->name_count * sizeof(nmo_ivp_shape_t *) : 0) +
           nmo_platform_heap_bytes(image->bindings, image->joint_slots * sizeof(*image->bindings)) +
#endif
           nmo_platform_heap_bytes(image->bytes, image->size) +
           nmo_region_patch_bytes(&image->patch);
}

static bool matches_provider(const void *provider, const void *handle) {
    const nmo_physics_ivp_t *p = provider;
    const nmo_ivp_image_t *image = handle;
#ifdef NMO_IVP_HANDLE_WORLD
    if (!ivp_world_matches_snapshot(p->world, image->snapshot)) return false;
#endif
    if (ivp_memory_region_used(p->region) != image->size)
        return false;
    nmo_checkpoint_buffer_t check = {0}, lines = {0};
    const unsigned char *decoded = image->bytes;
    if (image->root) {
        bool valid = decode(image, &check, &lines, NULL);
        free(lines.data);
        if (!valid) {
            free(check.data);
            return false;
        }
        decoded = check.data;
    }
    unsigned char *live = malloc(image->size);
    ivp_memory_image_info_t info;
    bool equal =
        live &&
        ivp_memory_region_validate_image(p->region, image->info, decoded, image->size) == IVP_OK &&
        ivp_memory_region_export(p->region, live, image->size, &info) == IVP_OK &&
        !memcmp(live, decoded, image->size);
    free(check.data);
    free(live);
    return equal;
}

static void destroy_provider_image(void *image) {
    nmo_ivp_image_destroy(image);
}

static size_t workspace_bytes(const void *provider) {
    const nmo_physics_ivp_t *p = provider;
    const struct nmo_ivp_workspace *workspace = p->workspace;
    size_t dynamics = 0;
#if defined(NMO_IVP_HANDLE_WORLD) && defined(IVP_WORLD_PREPARED_CACHE)
    dynamics = ivp_world_restore_workspace_bytes(p->world);
#endif
    return dynamics + nmo_platform_heap_bytes(workspace, sizeof(*workspace)) +
           nmo_platform_heap_bytes(workspace->decoded.data, workspace->decoded.capacity) +
           nmo_platform_heap_bytes(workspace->lines.data, workspace->lines.capacity) +
           nmo_platform_heap_bytes(workspace->encode_scratch.data,
                                   workspace->encode_scratch.capacity) +
           nmo_platform_heap_bytes(workspace->directory.tiles,
                                   workspace->directory_capacity * sizeof(nmo_region_tile_t)) +
           nmo_platform_heap_bytes(workspace->outgoing,
                                   workspace->outgoing_capacity * sizeof(*workspace->outgoing));
}

const nmo_engine_checkpoint_provider_t nmo_ivp_checkpoint_ops = {
    .ready = provider_ready,
    .capture = capture_provider,
    .belongs = belongs_provider,
    .matches = matches_provider,
    .bytes = image_bytes,
    .workspace_bytes = workspace_bytes,
    .prepare = prepare_provider,
    .abort = abort_provider,
    .commit = commit_provider,
    .destroy = destroy_provider_image,
};

#ifdef NMO_COW_ENABLED
#ifdef NMO_IVP_HANDLE_WORLD
static void *project_adapter(void *provider, const void *root)
{
    return root ? capture(provider, root, true) : NULL;
}

static void *capture_transfer(void *provider, const void *base, const void *child,
                              uint64_t lineage, size_t *bytes) {
    const nmo_ivp_image_t *root = base, *image = child;
    /* Only previously reserved proxy slots can be rebound. */
    if (!root || !image || image->root != root || image->size != root->size ||
        (image->patch.count && !image->bindings_only && !image->remap)) return NULL;
    nmo_ivp_motion_t *m = capture_motion(provider, lineage, image);
    if (!m) return NULL;
    if (image->remap) {
        m->topology = capture_topology(provider, image);
        if (!m->topology) {
            nmo_ivp_motion_destroy(m);
            return NULL;
        }
    }
    if ((image->bindings_only || image->remap) && root->joint_slots) {
        m->slots = root->joint_slots;
        m->root_count = root->joint_count;
        m->expected = calloc(m->slots, sizeof(*m->expected));
        if (!m->expected) {
            nmo_ivp_motion_destroy(m);
            return NULL;
        }
        const nmo_physics_ivp_t *p = provider;
        for (size_t i = 0; i < m->slots; ++i) {
            m->expected[i] = root->bindings[i].value;
            if (p->joints[i] == root->bindings[i].local) continue;
            if (!m->order) {
                m->order = calloc(m->slots, sizeof(*m->order));
                if (!m->order) {
                    nmo_ivp_motion_destroy(m);
                    return NULL;
                }
                for (size_t j = 0; j < m->slots; ++j) m->order[j] = j;
            }
            size_t j = 0;
            while (j < m->slots && p->joints[i] != root->bindings[j].local) ++j;
            if (j == m->slots) {
                nmo_ivp_motion_destroy(m);
                return NULL;
            }
            m->order[i] = j;
        }
    }
    /* The local image already accounts for snapshot_own_bytes (including
     * unique_bytes). The packet retains that exact snapshot, with no copy. */
    *bytes = sizeof(*m) + (m->topology ? m->topology->bytes : 0) +
             (m->order ? m->slots * sizeof(*m->order) : 0) +
             (m->map == root->map ? 0 : sizeof(*m->map) + m->body_count * sizeof(motion_body_t)) +
             (m->joint_count + m->slots) * sizeof(*m->joints);
    return m;
}

#define BODY_BINDING UINT32_C(0x80000000)

static uint32_t constraint_key(void *provider, const void *handle)
{
    nmo_physics_ivp_t *p = provider;
    uintptr_t offset = (uintptr_t)handle - (uintptr_t)p->body_slots;
    if (offset < sizeof(p->body_slots) && !(offset % sizeof(ivp_body_t))) {
        size_t i = offset / sizeof(ivp_body_t);
        if (p->body_slots[i].owner == p) return BODY_BINDING | (uint32_t)i;
    }
    for (size_t i = 0; i < p->joint_count && i < BODY_BINDING - 1; ++i)
        if (p->joints[i] == handle) return (uint32_t)i + 1;
    return 0;
}

static void *constraint_at(void *provider, const void *packet, uint32_t key)
{
    nmo_physics_ivp_t *p = provider;
    const nmo_ivp_motion_t *m = packet;
    if (key & BODY_BINDING) {
        size_t i = key & ~BODY_BINDING;
        if (i >= NMO_IVP_BODY_SLOTS) return NULL;
        if (!m->topology) return p->body_slots[i].owner == p ? &p->body_slots[i] : NULL;
        for (size_t j = 0; j < m->body_count; ++j)
            if (m->topology->bank[j] == i) return &p->body_slots[i];
        return NULL;
    }
    if (!key || key > m->joint_count || key > p->joint_slots) return NULL;
    if (m->order && m->slots != p->joint_slots) return NULL;
    return p->joints[m->order ? m->order[key - 1] : key - 1];
}

static bool apply_transfer(void *provider, uint64_t lineage, const void *packet) {
    return nmo_ivp_motion_restore(provider, lineage, packet);
}

static void release_transfer(void *packet) {
    nmo_ivp_motion_destroy(packet);
}
#endif

const nmo_engine_transfer_codec_t *nmo_physics_ivp_transfer_codec(void) {
#ifdef NMO_IVP_HANDLE_WORLD
    static const nmo_engine_transfer_codec_t codec = {
        &nmo_ivp_checkpoint_ops, capture_transfer, apply_transfer, release_transfer,
        constraint_key, constraint_at, project_adapter
    };
    return &codec;
#else
    return NULL;
#endif
}
#endif
