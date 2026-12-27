/*
 * The world's own storage (nmo_world_create): IDs in order across windows,
 * class and engine order walks, segment growth, chunk-only objects,
 * registered components with their hooks and alignment, refused and failed
 * calls, and a region checkpoint of the whole world.
 */
#include "test_framework.h"
#include "nmo.h"
#include "engine/nmo_world.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/nmo_object_repository.h"
#include "object/nmo_ref_enumerate.h"
#include "format/nmo_object.h"
#include "document/nmo_object_state_copy.h"
#include "core/nmo_arena.h"
#include "behavior/nmo_script_model.h"
#include "object/nmo_context.h"
#include "type/nmo_type_query.h"
#include "../../src/engine/kernel/world/world.h"
#ifdef NMO_HAS_CHECKPOINTS
#include "region/nmo_memory_region.h"
#include "../../src/region/memory_region_internal.h"
#endif

#include <stdlib.h>
#include <string.h>

/* A class no type describes: its objects keep a record and nothing else */
#define CHUNK_ONLY_CLASS ((nmo_class_id_t)300)

static nmo_allocator_t g_heap;

static nmo_world_t *open_world(nmo_context_t **ctx, nmo_allocator_t *allocator)
{
    *ctx = nmo_context_create(NULL);
    if (*ctx == NULL) return NULL;
    nmo_world_t *world = NULL;
    nmo_world_desc_t desc = {
        .allocator = allocator, .types = nmo_context_get_type_registry(*ctx),
    };
    return nmo_world_create(&desc, &world) == NMO_OK ? world : NULL;
}

static bool class_registered(nmo_context_t *ctx, nmo_class_id_t cid)
{
    const nmo_type_descriptor_t *type =
        nmo_type_query_find_by_class_id(nmo_context_get_type_registry(ctx), cid);
    return type != NULL && type->class_id == cid;
}

/* The IDs a query walks, in order, and how many ranges they came in */
typedef struct walk {
    nmo_object_id_t ids[256];
    size_t count, ranges;
} walk_t;

static walk_t walk(const nmo_world_t *world, nmo_world_query_desc_t desc)
{
    walk_t out = {0};
    nmo_world_iter_t it;
    nmo_world_query_begin(world, &desc, &it);
    while (nmo_world_query_next(&it)) {
        out.ranges++;
        for (uint32_t i = 0; i < it.count && out.count < 256; i++) {
            out.ids[out.count++] = it.ids[i];
        }
    }
    return out;
}

/* How many objects a walk of every class finds */
static size_t live_objects(const nmo_world_t *world)
{
    size_t count = 0;
    nmo_world_iter_t it;
    nmo_world_query_begin(world, &(nmo_world_query_desc_t){0}, &it);
    while (nmo_world_query_next(&it)) count += it.count;
    return count;
}

static bool walked(const walk_t *w, const nmo_object_id_t *ids, size_t n)
{
    return w->count == n && memcmp(w->ids, ids, n * sizeof(*ids)) == 0;
}

#define WALKED(w, ...) \
    walked(&(w), (const nmo_object_id_t[]){__VA_ARGS__}, \
           sizeof((nmo_object_id_t[]){__VA_ARGS__}) / sizeof(nmo_object_id_t))

static nmo_status_t add_all(nmo_world_t *world, nmo_class_id_t cid, const nmo_object_id_t *ids,
                            size_t n)
{
    nmo_status_t status = NMO_OK;
    for (size_t i = 0; i < n && status == NMO_OK; i++) {
        status = nmo_world_add(world, ids[i], cid, NULL);
    }
    return status;
}

#define ADD_ALL(world, cid, ...) \
    add_all((world), (cid), (const nmo_object_id_t[]){__VA_ARGS__}, \
            sizeof((nmo_object_id_t[]){__VA_ARGS__}) / sizeof(nmo_object_id_t))

/* Mark an object's 3D entity state with its ID */
static void mark(nmo_world_t *world, nmo_object_id_t id)
{
    uint32_t *state = nmo_world_get_mut(world, id, NMO_CID_3DENTITY);
    if (state != NULL) *state = id ^ 0xA5A5A5A5u;
}

static uint32_t marked(const nmo_world_t *world, nmo_object_id_t id)
{
    const uint32_t *state = nmo_world_get(world, id, NMO_CID_3DENTITY);
    return state != NULL ? *state ^ 0xA5A5A5A5u : 0u;
}

static nmo_status_t register_sparse(nmo_world_t *world, uint32_t size, uint32_t align,
                                    nmo_component_id_t *out)
{
    nmo_component_desc_t desc = {.kind = NMO_COMPONENT_SPARSE, .size = size, .align = align};
    return nmo_world_register_component(world, &desc, out);
}

TEST(world_storage, ids_stay_in_order_across_windows)
{
    nmo_context_t *ctx = NULL;
    nmo_world_t *world = open_world(&ctx, &g_heap);
    ASSERT_NOT_NULL(world);
    ASSERT_TRUE(class_registered(ctx, NMO_CID_3DENTITY));
    nmo_object_id_t a = 0, b = 0;
    ASSERT_EQ(NMO_OK, nmo_world_reserve(world, 10, &a));
    ASSERT_EQ(NMO_OK, nmo_world_reserve(world, 10, &b));
    ASSERT_EQ(1u, a);
    ASSERT_EQ(11u, b);
    /* The later window fills first */
    ASSERT_EQ(NMO_OK, ADD_ALL(world, NMO_CID_3DENTITY, 15, 12, 20));
    ASSERT_EQ(NMO_OK, ADD_ALL(world, NMO_CID_3DENTITY, 7, 3, 10, 1));
    walk_t w = walk(world, (nmo_world_query_desc_t){.class_id = NMO_CID_3DENTITY});
    ASSERT_TRUE(WALKED(w, 1, 3, 7, 10, 12, 15, 20));
    ASSERT_EQ((size_t)2, w.ranges); /* one run per window */
    w = walk(world, (nmo_world_query_desc_t){.order = NMO_WORLD_ORDER_ENGINE});
    ASSERT_TRUE(WALKED(w, 1, 3, 7, 10, 12, 15, 20));
    /* A window still takes IDs after a later one */
    ASSERT_EQ(NMO_OK, nmo_world_add(world, 5, NMO_CID_3DENTITY, "five"));
    w = walk(world, (nmo_world_query_desc_t){
        .class_id = NMO_CID_3DENTITY, .first_id = 4, .last_id = 12});
    ASSERT_TRUE(WALKED(w, 5, 7, 10, 12));
    ASSERT_STR_EQ("five", nmo_world_name(world, 5));
    nmo_world_destroy(world);
    nmo_context_release(ctx);
}

TEST(world_storage, walks_follow_class_and_engine_order)
{
    nmo_context_t *ctx = NULL;
    nmo_world_t *world = open_world(&ctx, &g_heap);
    ASSERT_NOT_NULL(world);
    ASSERT_TRUE(class_registered(ctx, NMO_CID_3DOBJECT));
    ASSERT_TRUE(class_registered(ctx, NMO_CID_CAMERA));
    nmo_object_id_t first = 0;
    ASSERT_EQ(NMO_OK, nmo_world_reserve(world, 16, &first));
    /* IDs interleave the classes: 3D object 1, 4, 7; camera 2, 5; entity 3, 8; group 6 */
    ASSERT_EQ(NMO_OK, ADD_ALL(world, NMO_CID_3DOBJECT, 7, 1, 4));
    ASSERT_EQ(NMO_OK, ADD_ALL(world, NMO_CID_CAMERA, 5, 2));
    ASSERT_EQ(NMO_OK, ADD_ALL(world, NMO_CID_3DENTITY, 8, 3));
    ASSERT_EQ(NMO_OK, nmo_world_add(world, 6, NMO_CID_GROUP, NULL));

    /* Class order: 3D entity (33), camera (34), 3D object (41), each in ID order */
    nmo_world_query_desc_t entities = {.class_id = NMO_CID_3DENTITY, .derived = true};
    walk_t w = walk(world, entities);
    ASSERT_TRUE(WALKED(w, 3, 8, 2, 5, 1, 4, 7));
    ASSERT_EQ((size_t)3, w.ranges);
    /* Engine order: the same objects by ID */
    entities.order = NMO_WORLD_ORDER_ENGINE;
    w = walk(world, entities);
    ASSERT_TRUE(WALKED(w, 1, 2, 3, 4, 5, 7, 8));
    /* Every class: by ID in either order, with or without `derived` */
    w = walk(world, (nmo_world_query_desc_t){0});
    ASSERT_TRUE(WALKED(w, 1, 2, 3, 4, 5, 6, 7, 8));
    w = walk(world, (nmo_world_query_desc_t){.derived = true});
    ASSERT_TRUE(WALKED(w, 1, 2, 3, 4, 5, 6, 7, 8));
    w = walk(world, (nmo_world_query_desc_t){
        .order = NMO_WORLD_ORDER_ENGINE, .first_id = 3, .last_id = 6});
    ASSERT_TRUE(WALKED(w, 3, 4, 5, 6));
    /* One class, exact, either order */
    w = walk(world, (nmo_world_query_desc_t){
        .class_id = NMO_CID_CAMERA, .order = NMO_WORLD_ORDER_ENGINE});
    ASSERT_TRUE(WALKED(w, 2, 5));
    /* A walk's rows read the objects it names */
    for (nmo_object_id_t id = 1; id <= 8; id++) mark(world, id);
    entities.order = NMO_WORLD_ORDER_CLASS;
    nmo_world_iter_t it;
    nmo_world_query_begin(world, &entities, &it);
    size_t seen = 0;
    while (nmo_world_query_next(&it)) {
        for (uint32_t i = 0; i < it.count; i++, seen++) {
            nmo_world_row_t row = nmo_world_iter_row(&it, i);
            const uint32_t *state = nmo_world_row_get(&row, NMO_CID_3DENTITY);
            ASSERT_NOT_NULL(state);
            ASSERT_EQ(it.ids[i], *state ^ 0xA5A5A5A5u);
            ASSERT_NOT_NULL(nmo_world_row_get(&row, NMO_CID_BEOBJECT));
            ASSERT_EQ(row.class_id == NMO_CID_3DOBJECT,
                      nmo_world_row_get(&row, NMO_CID_3DOBJECT) != NULL);
        }
    }
    ASSERT_EQ((size_t)7, seen);
    ASSERT_NULL(nmo_world_get(world, 6, NMO_CID_3DENTITY));
    ASSERT_NOT_NULL(nmo_world_get(world, 6, NMO_CID_BEOBJECT));
    ASSERT_TRUE(nmo_world_is_a(world, 7, NMO_CID_3DENTITY));
    ASSERT_FALSE(nmo_world_is_a(world, 6, NMO_CID_3DENTITY));
    nmo_world_destroy(world);
    nmo_context_release(ctx);
}

TEST(world_storage, segments_grow_and_keep_rows_in_order)
{
    nmo_context_t *ctx = NULL;
    nmo_world_t *world = open_world(&ctx, &g_heap);
    ASSERT_NOT_NULL(world);
    nmo_object_id_t first = 0;
    ASSERT_EQ(NMO_OK, nmo_world_reserve(world, 200, &first));
    /* Backwards, so every add opens a row at the front of a growing segment */
    for (nmo_object_id_t id = 200; id >= 1; id--) {
        ASSERT_EQ(NMO_OK, nmo_world_add(world, id, NMO_CID_3DENTITY, NULL));
        mark(world, id);
    }
    for (nmo_object_id_t id = 1; id <= 200; id++) ASSERT_EQ(id, marked(world, id));
    walk_t w = walk(world, (nmo_world_query_desc_t){.class_id = NMO_CID_3DENTITY});
    ASSERT_EQ((size_t)200, w.count);
    ASSERT_EQ((size_t)1, w.ranges);
    for (size_t i = 0; i < 200; i++) ASSERT_EQ((nmo_object_id_t)(i + 1), w.ids[i]);
    w = walk(world, (nmo_world_query_desc_t){.order = NMO_WORLD_ORDER_ENGINE});
    ASSERT_EQ((size_t)200, w.count);
    ASSERT_EQ((size_t)1, w.ranges); /* consecutive IDs in consecutive rows */
    /* Removed objects split the run; their IDs stay reserved */
    ASSERT_EQ(NMO_OK, nmo_world_remove(world, 50));
    ASSERT_EQ(NMO_OK, nmo_world_remove(world, 51));
    ASSERT_EQ(NMO_OK, nmo_world_remove(world, 120));
    ASSERT_FALSE(nmo_world_has(world, 50));
    ASSERT_NULL(nmo_world_get(world, 50, NMO_CID_3DENTITY));
    w = walk(world, (nmo_world_query_desc_t){.class_id = NMO_CID_3DENTITY});
    ASSERT_EQ((size_t)197, w.count);
    ASSERT_EQ((size_t)3, w.ranges);
    w = walk(world, (nmo_world_query_desc_t){
        .class_id = NMO_CID_3DENTITY, .first_id = 45, .last_id = 130});
    ASSERT_EQ((size_t)83, w.count);
    ASSERT_EQ((size_t)3, w.ranges);
    ASSERT_EQ(45u, w.ids[0]);
    ASSERT_EQ(130u, w.ids[82]);
    w = walk(world, (nmo_world_query_desc_t){
        .order = NMO_WORLD_ORDER_ENGINE, .first_id = 45, .last_id = 130});
    ASSERT_EQ((size_t)83, w.count);
    ASSERT_EQ((size_t)3, w.ranges);
    /* A removed ID never comes back, in its class or another */
    ASSERT_EQ(NMO_ERR_ALREADY_EXISTS, nmo_world_add(world, 50, NMO_CID_3DENTITY, NULL));
    ASSERT_EQ(NMO_ERR_ALREADY_EXISTS, nmo_world_add(world, 51, NMO_CID_3DOBJECT, NULL));
    ASSERT_FALSE(nmo_world_has(world, 51));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_world_remove(world, 50));
    w = walk(world, (nmo_world_query_desc_t){
        .class_id = NMO_CID_3DENTITY, .derived = true, .order = NMO_WORLD_ORDER_ENGINE});
    ASSERT_EQ((size_t)197, w.count);
    for (size_t i = 1; i < w.count; i++) ASSERT_LT(w.ids[i - 1], w.ids[i]);
    for (nmo_object_id_t id = 1; id <= 200; id++) {
        if (id != 50 && id != 51 && id != 120) ASSERT_EQ(id, marked(world, id));
    }
    nmo_world_destroy(world);
    nmo_context_release(ctx);
}

TEST(world_storage, chunk_only_objects_keep_a_record)
{
    nmo_context_t *ctx = NULL;
    nmo_world_t *world = open_world(&ctx, &g_heap);
    ASSERT_NOT_NULL(world);
    ASSERT_NULL(nmo_type_query_find_by_class_id(nmo_context_get_type_registry(ctx),
                                                CHUNK_ONLY_CLASS));
    nmo_object_id_t first = 0;
    ASSERT_EQ(NMO_OK, nmo_world_reserve(world, 4, &first));
    ASSERT_EQ(NMO_OK, nmo_world_add(world, 2, CHUNK_ONLY_CLASS, "opaque"));
    ASSERT_EQ(NMO_OK, nmo_world_add(world, 3, NMO_CID_3DENTITY, NULL));
    ASSERT_TRUE(nmo_world_has(world, 2));
    ASSERT_EQ(CHUNK_ONLY_CLASS, nmo_world_class(world, 2));
    ASSERT_STR_EQ("opaque", nmo_world_name(world, 2));
    ASSERT_NULL(nmo_world_get(world, 2, NMO_CID_OBJECT));
    ASSERT_NULL(nmo_world_get_mut(world, 2, NMO_CID_OBJECT));
    nmo_world_row_t row;
    ASSERT_TRUE(nmo_world_resolve(world, 2, &row));
    ASSERT_EQ(CHUNK_ONLY_CLASS, row.class_id);
    ASSERT_NULL(nmo_world_row_get(&row, NMO_CID_OBJECT));
    ASSERT_EQ(NMO_OK, nmo_world_set_flags(world, 2, 0x40u));
    ASSERT_EQ(0x40u, nmo_world_flags(world, 2));
    walk_t w = walk(world, (nmo_world_query_desc_t){.class_id = CHUNK_ONLY_CLASS});
    ASSERT_TRUE(WALKED(w, 2));
    w = walk(world, (nmo_world_query_desc_t){0});
    ASSERT_TRUE(WALKED(w, 2, 3));
    nmo_world_destroy(world);
    nmo_context_release(ctx);
}

/* Hook calls, by object */
typedef struct hook_log {
    int added, removed;
    nmo_object_id_t last_removed;
    uint8_t last_value;
} hook_log_t;

static void on_add(void *user, nmo_world_t *world, nmo_object_id_t id, void *data)
{
    (void)world;
    (void)id;
    hook_log_t *log = user;
    log->added++;
    log->last_value = *(const uint8_t *)data;
}

static void on_remove(void *user, nmo_world_t *world, nmo_object_id_t id, void *data)
{
    (void)world;
    hook_log_t *log = user;
    log->removed++;
    log->last_removed = id;
    log->last_value = *(const uint8_t *)data;
}

TEST(world_storage, registered_components_run_their_hooks)
{
    nmo_context_t *ctx = NULL;
    nmo_world_t *world = open_world(&ctx, &g_heap);
    ASSERT_NOT_NULL(world);
    hook_log_t column_log = {0}, sparse_log = {0};
    nmo_component_id_t column = 0, sparse = 0;
    nmo_class_id_t carriers[] = {NMO_CID_3DENTITY};
    nmo_component_desc_t velocity_desc = {
        .kind = NMO_COMPONENT_COLUMN, .size = 12, .align = 4,
        .classes = carriers, .class_count = 1,
        .hooks = {.user = &column_log, .add = on_add, .remove = on_remove},
    };
    nmo_component_desc_t tag_desc = {
        .kind = NMO_COMPONENT_SPARSE, .size = 24, .align = 8,
        .hooks = {.user = &sparse_log, .add = on_add, .remove = on_remove},
    };
    ASSERT_EQ(NMO_OK, nmo_world_register_component(world, &velocity_desc, &column));
    ASSERT_EQ(NMO_OK, nmo_world_register_component(world, &tag_desc, &sparse));
    ASSERT_EQ((nmo_component_id_t)(NMO_WORLD_REGISTERED_COMPONENT_BIT | 0u), column);
    ASSERT_EQ((nmo_component_id_t)(NMO_WORLD_REGISTERED_COMPONENT_BIT | 1u), sparse);
    nmo_component_desc_t no_classes = {.kind = NMO_COMPONENT_COLUMN, .size = 4};
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_world_register_component(world, &no_classes, &column));

    nmo_object_id_t first = 0;
    ASSERT_EQ(NMO_OK, nmo_world_reserve(world, 8, &first));
    ASSERT_EQ(NMO_OK, nmo_world_add(world, 1, NMO_CID_3DOBJECT, NULL));
    ASSERT_EQ(NMO_OK, nmo_world_add(world, 2, NMO_CID_GROUP, NULL));
    ASSERT_EQ(NMO_OK, nmo_world_add(world, 3, NMO_CID_3DENTITY, NULL));
    ASSERT_EQ(2, column_log.added); /* subclasses carry it, a group does not */
    ASSERT_EQ(0, column_log.last_value);
    ASSERT_EQ(NMO_ERR_INVALID_STATE, register_sparse(world, 4, 0, &sparse));
    uint8_t *velocity = nmo_world_get_mut(world, 1, column);
    ASSERT_NOT_NULL(velocity);
    ASSERT_EQ((uintptr_t)0, (uintptr_t)velocity % 4u);
    velocity[0] = 9;
    ASSERT_NULL(nmo_world_get(world, 2, column));
    nmo_world_row_t row;
    ASSERT_TRUE(nmo_world_resolve(world, 1, &row));
    ASSERT_TRUE((void *)velocity == nmo_world_row_get(&row, column));
    ASSERT_NOT_NULL(nmo_world_row_get(&row, NMO_CID_3DOBJECT));

    /* Sparse: zeroed once, the same data after, swap-removed without moving the others' */
    ASSERT_NULL(nmo_world_sparse_ensure(world, 7, sparse)); /* no object */
    ASSERT_NULL(nmo_world_sparse_ensure(world, 1, column)); /* not sparse */
    uint8_t *tag1 = nmo_world_sparse_ensure(world, 1, sparse);
    ASSERT_NOT_NULL(tag1);
    ASSERT_EQ((uintptr_t)0, (uintptr_t)tag1 % 8u);
    tag1[0] = 11;
    ASSERT_TRUE((void *)tag1 == nmo_world_sparse_ensure(world, 1, sparse));
    uint8_t *tag2 = nmo_world_sparse_ensure(world, 2, sparse);
    tag2[0] = 22;
    uint8_t *tag3 = nmo_world_sparse_ensure(world, 3, sparse);
    tag3[0] = 33;
    ASSERT_EQ(3, sparse_log.added);
    ASSERT_EQ(NMO_OK, nmo_world_sparse_remove(world, 1, sparse));
    ASSERT_EQ(1, sparse_log.removed);
    ASSERT_EQ(11, sparse_log.last_value);
    ASSERT_NULL(nmo_world_get(world, 1, sparse));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_world_sparse_remove(world, 1, sparse));
    ASSERT_EQ(22, *(const uint8_t *)nmo_world_get(world, 2, sparse));
    ASSERT_EQ(33, *(const uint8_t *)nmo_world_get(world, 3, sparse));

    /* Removing an object removes its components, hooks first */
    ASSERT_EQ(NMO_OK, nmo_world_remove(world, 1));
    ASSERT_EQ(1, column_log.removed);
    ASSERT_EQ(1u, column_log.last_removed);
    ASSERT_EQ(9, column_log.last_value);
    ASSERT_EQ(NMO_OK, nmo_world_remove(world, 3));
    ASSERT_EQ(2, sparse_log.removed);
    ASSERT_EQ(3u, sparse_log.last_removed);
    ASSERT_EQ(22, *(const uint8_t *)nmo_world_get(world, 2, sparse));
    /* And destroying the world removes the rest */
    nmo_world_destroy(world);
    ASSERT_EQ(column_log.added, column_log.removed);
    ASSERT_EQ(sparse_log.added, sparse_log.removed);
    nmo_context_release(ctx);
}

TEST(world_storage, sparse_components_keep_their_alignment)
{
    nmo_context_t *ctx = NULL;
    nmo_world_t *world = open_world(&ctx, &g_heap);
    ASSERT_NOT_NULL(world);
    nmo_component_id_t odd = 0, tiny = 0;
    ASSERT_EQ(NMO_OK, register_sparse(world, 12, 8, &odd));  /* stride 16, not 12 */
    ASSERT_EQ(NMO_OK, register_sparse(world, 3, 0, &tiny));  /* the platform's alignment */
    nmo_object_id_t first = 0;
    ASSERT_EQ(NMO_OK, nmo_world_reserve(world, 16, &first));
    for (nmo_object_id_t id = 1; id <= 10; id++) {
        ASSERT_EQ(NMO_OK, nmo_world_add(world, id, NMO_CID_3DENTITY, NULL));
        uint8_t *a = nmo_world_sparse_ensure(world, id, odd);
        uint8_t *b = nmo_world_sparse_ensure(world, id, tiny);
        ASSERT_NOT_NULL(a);
        ASSERT_NOT_NULL(b);
        memset(a, (int)id, 12);
        memset(b, (int)id, 3);
    }
    ASSERT_EQ(NMO_OK, nmo_world_sparse_remove(world, 3, odd));
    ASSERT_EQ(NMO_OK, nmo_world_sparse_remove(world, 7, tiny));
    for (nmo_object_id_t id = 1; id <= 10; id++) {
        const uint8_t *a = nmo_world_get(world, id, odd);
        const uint8_t *b = nmo_world_get(world, id, tiny);
        if (id == 3) {
            ASSERT_NULL(a);
        } else {
            ASSERT_NOT_NULL(a);
            ASSERT_EQ((uintptr_t)0, (uintptr_t)a % 8u);
            ASSERT_EQ(id, a[0]);
            ASSERT_EQ(id, a[11]);
        }
        if (id == 7) {
            ASSERT_NULL(b);
        } else {
            ASSERT_NOT_NULL(b);
            ASSERT_EQ((uintptr_t)0, (uintptr_t)b % NMO_MAX_ALIGN);
            ASSERT_EQ(id, b[2]);
        }
    }
    nmo_world_destroy(world);
    nmo_context_release(ctx);
}

/* A hook that tries to change the world's structure, and what the world said */
typedef struct meddler {
    nmo_component_id_t sparse;
    int calls;
    nmo_status_t added, removed, sparse_removed, registered, renamed;
    void *ensured;
} meddler_t;

static void meddle(void *user, nmo_world_t *world, nmo_object_id_t id, void *data)
{
    (void)data;
    meddler_t *m = user;
    nmo_component_id_t c = 0;
    m->calls++;
    m->added = nmo_world_add(world, 3, NMO_CID_3DENTITY, NULL);
    m->removed = nmo_world_remove(world, id == 1 ? 2 : 1);
    m->ensured = nmo_world_sparse_ensure(world, id, m->sparse);
    m->sparse_removed = nmo_world_sparse_remove(world, id, m->sparse);
    m->registered = register_sparse(world, 4, 0, &c);
    m->renamed = nmo_world_set_name(world, id, "renamed in a hook");
}

static void assert_refused(const meddler_t *m)
{
    ASSERT_EQ(NMO_ERR_INVALID_STATE, m->added);
    ASSERT_EQ(NMO_ERR_INVALID_STATE, m->removed);
    ASSERT_NULL(m->ensured);
    ASSERT_EQ(NMO_ERR_INVALID_STATE, m->sparse_removed);
    ASSERT_EQ(NMO_ERR_INVALID_STATE, m->registered);
    ASSERT_EQ(NMO_OK, m->renamed);
}

TEST(world_storage, hooks_cannot_change_the_structure)
{
    nmo_context_t *ctx = NULL;
    nmo_world_t *world = open_world(&ctx, &g_heap);
    ASSERT_NOT_NULL(world);
    meddler_t m = {0};
    nmo_class_id_t carriers[] = {NMO_CID_3DENTITY};
    nmo_component_desc_t desc = {
        .kind = NMO_COMPONENT_COLUMN, .size = 8, .classes = carriers, .class_count = 1,
        .hooks = {.user = &m, .add = meddle, .remove = meddle},
    };
    nmo_component_id_t column = 0;
    ASSERT_EQ(NMO_OK, nmo_world_register_component(world, &desc, &column));
    ASSERT_EQ(NMO_OK, register_sparse(world, 4, 0, &m.sparse));
    nmo_object_id_t first = 0;
    ASSERT_EQ(NMO_OK, nmo_world_reserve(world, 8, &first));
    ASSERT_EQ(NMO_OK, nmo_world_add(world, 2, NMO_CID_3DENTITY, NULL));
    ASSERT_EQ(1, m.calls);
    assert_refused(&m);
    ASSERT_EQ(NMO_OK, nmo_world_add(world, 1, NMO_CID_3DENTITY, NULL));
    ASSERT_EQ(2, m.calls);
    assert_refused(&m);
    ASSERT_EQ(NMO_OK, nmo_world_remove(world, 1));
    ASSERT_EQ(3, m.calls);
    assert_refused(&m);
    ASSERT_TRUE(nmo_world_has(world, 2));
    ASSERT_FALSE(nmo_world_has(world, 3));
    ASSERT_STR_EQ("renamed in a hook", nmo_world_name(world, 2));
    walk_t w = walk(world, (nmo_world_query_desc_t){.class_id = NMO_CID_3DENTITY});
    ASSERT_TRUE(WALKED(w, 2));
    nmo_world_destroy(world);
    ASSERT_EQ(4, m.calls);
    nmo_context_release(ctx);
}

/* An allocator that fails once `left` allocations have succeeded (-1: never) */
typedef struct budget {
    nmo_allocator_t heap;
    long left;
} budget_t;

static void *budget_alloc(void *user, size_t size, size_t align)
{
    budget_t *b = user;
    if (b->left == 0) return NULL;
    if (b->left > 0) b->left--;
    return nmo_alloc(&b->heap, size, align);
}

static void budget_free(void *user, void *p)
{
    nmo_free(&((budget_t *)user)->heap, p);
}

/* Add `id` with an allocation budget of 0, 1, 2, ... until it succeeds; after each failure
   the world must look untouched (and, with `may_register`, still take registrations: no
   table was left behind). The number of failures, or -1 when a failure left a trace. */
static int add_until_it_fits(nmo_world_t *world, budget_t *budget, nmo_object_id_t id,
                             size_t live_before, bool may_register)
{
    int failures = 0;
    for (long n = 0; n < 64; n++) {
        budget->left = n;
        nmo_status_t status = nmo_world_add(world, id, NMO_CID_3DENTITY, "fits");
        budget->left = -1;
        if (status == NMO_OK) return failures;
        nmo_component_id_t c = 0;
        if (status != NMO_ERR_NOMEM || nmo_world_has(world, id) ||
            walk(world, (nmo_world_query_desc_t){0}).count != live_before ||
            (may_register && register_sparse(world, 4, 0, &c) != NMO_OK)) {
            return -1;
        }
        failures++;
    }
    return -1;
}

TEST(world_storage, failed_adds_leave_nothing_behind)
{
    budget_t budget = {.heap = nmo_allocator_default(), .left = -1};
    nmo_allocator_t allocator = nmo_allocator_custom(budget_alloc, budget_free, &budget);
    nmo_context_t *ctx = NULL;
    nmo_world_t *world = open_world(&ctx, &allocator);
    ASSERT_NOT_NULL(world);
    nmo_object_id_t first = 0;
    ASSERT_EQ(NMO_OK, nmo_world_reserve(world, 4, &first));
    /* The first add makes the index page, the name, the table, its segment and its rows */
    int failures = add_until_it_fits(world, &budget, 2, 0, true);
    ASSERT_GT(failures, 5);
    ASSERT_STR_EQ("fits", nmo_world_name(world, 2));
    /* A new window: only the segment and its rows are new */
    ASSERT_EQ(NMO_OK, nmo_world_reserve(world, 4, &first));
    failures = add_until_it_fits(world, &budget, 6, 1, false);
    ASSERT_GT(failures, 2);
    walk_t w = walk(world, (nmo_world_query_desc_t){.class_id = NMO_CID_3DENTITY});
    ASSERT_TRUE(WALKED(w, 2, 6));
    ASSERT_EQ((size_t)2, w.ranges);
    nmo_world_destroy(world);
    nmo_context_release(ctx);
}

TEST(world_storage, column_components_grow_past_fifteen)
{
    nmo_context_t *ctx = NULL;
    nmo_world_t *world = open_world(&ctx, &g_heap);
    ASSERT_NOT_NULL(world);
    nmo_class_id_t carriers[] = {NMO_CID_OBJECT};
    nmo_component_desc_t desc = {
        .kind = NMO_COMPONENT_COLUMN, .size = 4, .classes = carriers, .class_count = 1,
    };
    nmo_component_id_t cols[24] = {0};
    for (int i = 0; i < 24; i++) {
        ASSERT_EQ(NMO_OK, nmo_world_register_component(world, &desc, &cols[i]));
    }
    nmo_component_id_t sparse = 0;
    ASSERT_EQ(NMO_OK, register_sparse(world, 4, 0, &sparse));
    nmo_object_id_t first = 0;
    ASSERT_EQ(NMO_OK, nmo_world_reserve(world, 2, &first));
    ASSERT_EQ(NMO_OK, nmo_world_add(world, 1, NMO_CID_3DOBJECT, NULL));
    uint32_t *col23 = nmo_world_get_mut(world, 1, cols[23]);
    ASSERT_NOT_NULL(col23);
    *col23 = 0x12345678u;
    ASSERT_EQ(0x12345678u, *(const uint32_t *)nmo_world_get(world, 1, cols[23]));
    nmo_world_destroy(world);
    nmo_context_release(ctx);
}

TEST(world_storage, records_and_references)
{
    nmo_context_t *ctx = NULL;
    nmo_world_t *world = open_world(&ctx, &g_heap);
    ASSERT_NOT_NULL(world);
    nmo_object_id_t first = 0;
    ASSERT_EQ(NMO_OK, nmo_world_reserve(world, 4, &first));
    char name[] = "ball";
    ASSERT_EQ(NMO_OK, nmo_world_add(world, 1, NMO_CID_3DENTITY, name));
    name[0] = 'w';
    ASSERT_STR_EQ("ball", nmo_world_name(world, 1));
    ASSERT_EQ(NMO_OK, nmo_world_set_name(world, 1, "stone"));
    ASSERT_STR_EQ("stone", nmo_world_name(world, 1));
    ASSERT_EQ(NMO_OK, nmo_world_set_name(world, 1, NULL));
    ASSERT_NULL(nmo_world_name(world, 1));
    ASSERT_EQ(NMO_OK, nmo_world_set_flags(world, 1, 0x1234u));
    ASSERT_EQ(0x1234u, nmo_world_flags(world, 1));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_world_set_flags(world, 2, 1u));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_world_set_name(world, 2, "x"));
    nmo_ref_t to_one = {.raw_id = 9, .id = 1, .state = NMO_REF_RESOLVED};
    nmo_ref_t to_two = {.raw_id = 9, .id = 2, .state = NMO_REF_RESOLVED};
    nmo_ref_t unresolved = {.raw_id = 1, .id = 1, .state = NMO_REF_UNRESOLVED};
    ASSERT_EQ(1u, nmo_world_ref(world, 0, &to_one));
    ASSERT_EQ(0u, nmo_world_ref(world, 0, &to_two));
    ASSERT_EQ(0u, nmo_world_ref(world, 0, &unresolved));
    /* A reference to a removed object stays dead: its ID cannot be added again */
    ASSERT_EQ(NMO_OK, nmo_world_remove(world, 1));
    ASSERT_EQ(0u, nmo_world_ref(world, 0, &to_one));
    ASSERT_EQ(NMO_ERR_ALREADY_EXISTS, nmo_world_add(world, 1, NMO_CID_GROUP, NULL));
    ASSERT_EQ(0u, nmo_world_ref(world, 0, &to_one));
    nmo_world_destroy(world);
    nmo_context_release(ctx);
}

/* States hold world IDs: a stored ID is the object's, read whether or not it is there, and a
   reference made needs both objects */
TEST(world_storage, stored_ids_are_world_ids)
{
    nmo_context_t *ctx = NULL;
    nmo_world_t *world = open_world(&ctx, &g_heap);
    ASSERT_NOT_NULL(world);
    nmo_object_id_t first = 0;
    ASSERT_EQ(NMO_OK, nmo_world_reserve(world, 4, &first));
    ASSERT_EQ(NMO_OK, nmo_world_add(world, 1, NMO_CID_3DENTITY, NULL));
    ASSERT_EQ(NMO_OK, nmo_world_add(world, 2, NMO_CID_MESH, NULL));
    nmo_ref_t ref = nmo_ref_from_id(77);
    ASSERT_TRUE(nmo_world_ref_to(world, 1, 2, &ref));
    ASSERT_EQ(2u, nmo_ref_runtime_id(&ref));
    ASSERT_EQ(2u, nmo_world_ref(world, 1, &ref));
    ASSERT_TRUE(nmo_world_ref_to(world, 1, 0, &ref));
    ASSERT_EQ(0u, nmo_ref_runtime_id(&ref));
    ref = nmo_ref_from_id(77);
    ASSERT_FALSE(nmo_world_ref_to(world, 1, 3, &ref));
    ASSERT_FALSE(nmo_world_ref_to(world, 3, 2, &ref));
    ASSERT_FALSE(nmo_world_ref_to(world, 0, 0, &ref));
    ASSERT_EQ(77u, ref.id);
    ASSERT_EQ(NMO_OK, nmo_world_remove(world, 2));
    ASSERT_FALSE(nmo_world_ref_to(world, 1, 2, &ref));
    nmo_world_destroy(world);
    nmo_context_release(ctx);
}

/* Every object's arrays go in the world's own arena, and every state is written in place */
TEST(world_storage, arrays_go_in_the_worlds_arena)
{
    nmo_context_t *ctx = NULL;
    nmo_world_t *world = open_world(&ctx, &g_heap);
    ASSERT_NOT_NULL(world);
    nmo_object_id_t first = 0;
    ASSERT_EQ(NMO_OK, nmo_world_reserve(world, 4, &first));
    ASSERT_EQ(NMO_OK, nmo_world_add(world, 1, NMO_CID_3DENTITY, NULL));
    ASSERT_EQ(NMO_OK, nmo_world_add(world, 2, NMO_CID_MESH, NULL));
    nmo_arena_t *arena = nmo_world_arena(world, 1);
    ASSERT_NOT_NULL(arena);
    ASSERT_TRUE(arena == nmo_world_arena(world, 2));
    ASSERT_NULL(nmo_world_arena(world, 3));
    ASSERT_NULL(nmo_world_arena(world, 0));
    nmo_3dentity_state_t *entity = nmo_world_get_mut(world, 1, NMO_CID_3DENTITY);
    ASSERT_NOT_NULL(entity);
    ASSERT_TRUE(entity == nmo_world_get_mut(world, 1, NMO_CID_3DENTITY));
    entity->mesh_ids = nmo_arena_alloc(arena, sizeof(nmo_ref_t), _Alignof(nmo_ref_t));
    ASSERT_NOT_NULL(entity->mesh_ids);
    ASSERT_TRUE(nmo_world_ref_to(world, 1, 2, &entity->mesh_ids[0]));
    entity->mesh_count = 1;
    const nmo_3dentity_state_t *read = nmo_world_get(world, 1, NMO_CID_3DENTITY);
    ASSERT_EQ(2u, nmo_world_ref(world, 1, &read->mesh_ids[0]));
    ASSERT_NULL(nmo_world_get_mut(world, 3, NMO_CID_3DENTITY));
    nmo_world_destroy(world);
    nmo_context_release(ctx);
}

static bool keep_odd(void *user, nmo_object_id_t id)
{
    (void)user;
    return (id & 1u) != 0;
}

/* A lookup by name takes the first object in ID order, of the class asked (or one derived) and
   that the filter keeps; a walk reads each object's name where it is */
TEST(world_storage, names_are_found_in_id_order)
{
    nmo_context_t *ctx = NULL;
    nmo_world_t *world = open_world(&ctx, &g_heap);
    ASSERT_NOT_NULL(world);
    nmo_object_id_t first = 0;
    ASSERT_EQ(NMO_OK, nmo_world_reserve(world, 8, &first));
    ASSERT_EQ(NMO_OK, nmo_world_add(world, 5, NMO_CID_3DENTITY, "twin"));
    ASSERT_EQ(NMO_OK, nmo_world_add(world, 2, NMO_CID_MESH, "twin"));
    ASSERT_EQ(NMO_OK, nmo_world_add(world, 3, NMO_CID_GROUP, "single"));
    ASSERT_EQ(NMO_OK, nmo_world_add(world, 4, NMO_CID_GROUP, NULL));
    ASSERT_EQ(2u, nmo_world_named(world, "twin", 0, NULL, NULL));
    ASSERT_EQ(5u, nmo_world_named(world, "twin", NMO_CID_3DENTITY, NULL, NULL));
    ASSERT_EQ(2u, nmo_world_named(world, "twin", NMO_CID_BEOBJECT, NULL, NULL));
    ASSERT_EQ(5u, nmo_world_named(world, "twin", NMO_CID_RENDEROBJECT, NULL, NULL));
    ASSERT_EQ(5u, nmo_world_named(world, "twin", 0, keep_odd, NULL));
    ASSERT_EQ(0u, nmo_world_named(world, "twin", NMO_CID_GROUP, NULL, NULL));
    ASSERT_EQ(0u, nmo_world_named(world, "none", 0, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_world_set_name(world, 2, "renamed"));
    ASSERT_EQ(5u, nmo_world_named(world, "twin", 0, NULL, NULL));
    ASSERT_EQ(2u, nmo_world_named(world, "renamed", 0, NULL, NULL));
    size_t walked = 0;
    nmo_world_iter_t it;
    nmo_world_query_begin(world, &(nmo_world_query_desc_t){.order = NMO_WORLD_ORDER_ENGINE}, &it);
    while (nmo_world_query_next(&it)) {
        for (uint32_t i = 0; i < it.count; i++, walked++) {
            const char *name = nmo_world_iter_name(&it, i), *expected = nmo_world_name(world, it.ids[i]);
            ASSERT_TRUE(name == expected || (name != NULL && expected != NULL && strcmp(name, expected) == 0));
        }
    }
    ASSERT_EQ((size_t)4, walked);
    ASSERT_NULL(nmo_world_iter_name(&it, 0));
    nmo_world_destroy(world);
    nmo_context_release(ctx);
}

/* A hidden object keeps its ID, name and state out of every read and walk until shown again; it
   can still be referenced and removed, and a destroyed world still runs its hooks */
TEST(world_storage, a_hidden_object_is_out_of_sight_until_shown)
{
    nmo_context_t *ctx = NULL;
    nmo_world_t *world = open_world(&ctx, &g_heap);
    ASSERT_NOT_NULL(world);
    hook_log_t log = {0};
    nmo_component_id_t column = 0;
    nmo_class_id_t carriers[] = {NMO_CID_3DENTITY};
    nmo_component_desc_t desc = {
        .kind = NMO_COMPONENT_COLUMN, .size = 4, .align = 4, .classes = carriers, .class_count = 1,
        .hooks = {.user = &log, .remove = on_remove},
    };
    ASSERT_EQ(NMO_OK, nmo_world_register_component(world, &desc, &column));
    nmo_object_id_t first = 0;
    ASSERT_EQ(NMO_OK, nmo_world_reserve(world, 8, &first));
    for (nmo_object_id_t id = 1; id <= 4; id++) {
        ASSERT_EQ(NMO_OK, nmo_world_add(world, id, NMO_CID_3DENTITY, id == 2 ? "hidden" : NULL));
    }
    nmo_3dentity_state_t *state = nmo_world_get_mut(world, 2, NMO_CID_3DENTITY);
    ASSERT_NOT_NULL(state);
    state->world_matrix[12] = 5.0f;
    ASSERT_EQ(NMO_OK, nmo_world_set_hidden(world, 2, true));
    ASSERT_FALSE(nmo_world_has(world, 2));
    ASSERT_NULL(nmo_world_get(world, 2, NMO_CID_3DENTITY));
    ASSERT_NULL(nmo_world_get_mut(world, 2, NMO_CID_3DENTITY));
    ASSERT_NULL(nmo_world_name(world, 2));
    ASSERT_NULL(nmo_world_get(world, 2, column));
    ASSERT_EQ(0u, nmo_world_named(world, "hidden", 0, NULL, NULL));
    nmo_ref_t ref = nmo_ref_from_id(0);
    ASSERT_TRUE(nmo_world_ref_to(world, 1, 2, &ref));
    ASSERT_EQ(0u, nmo_world_ref(world, 1, &ref));
    ASSERT_EQ(NMO_ERR_ALREADY_EXISTS, nmo_world_add(world, 2, NMO_CID_GROUP, NULL));
    nmo_object_id_t seen[4];
    size_t count = 0;
    nmo_world_iter_t it;
    nmo_world_query_begin(world, &(nmo_world_query_desc_t){.order = NMO_WORLD_ORDER_ENGINE}, &it);
    while (nmo_world_query_next(&it)) {
        for (uint32_t i = 0; i < it.count && count < 4; i++) seen[count++] = it.ids[i];
    }
    ASSERT_EQ((size_t)3, count);
    ASSERT_TRUE(seen[0] == 1 && seen[1] == 3 && seen[2] == 4);
    /* Shown again as it was */
    ASSERT_EQ(NMO_OK, nmo_world_set_hidden(world, 2, false));
    ASSERT_STR_EQ("hidden", nmo_world_name(world, 2));
    const nmo_3dentity_state_t *shown = nmo_world_get(world, 2, NMO_CID_3DENTITY);
    ASSERT_NOT_NULL(shown);
    ASSERT_FLOAT_EQ(5.0f, shown->world_matrix[12], 0.0f);
    ASSERT_EQ(2u, nmo_world_ref(world, 1, &ref));
    /* Hidden objects can be removed, and a world destroyed with one runs its hooks */
    ASSERT_EQ(NMO_OK, nmo_world_set_hidden(world, 3, true));
    ASSERT_EQ(NMO_OK, nmo_world_remove(world, 3));
    ASSERT_EQ(1, log.removed);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_world_set_hidden(world, 3, false));
    ASSERT_EQ(NMO_OK, nmo_world_set_hidden(world, 4, true));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_world_set_hidden(world, 0, true));
    nmo_world_destroy(world);
    ASSERT_EQ(4, log.removed);
    nmo_context_release(ctx);
}

TEST(world_storage, refused_calls_change_nothing)
{
    nmo_context_t *ctx = NULL;
    nmo_world_t *world = open_world(&ctx, &g_heap);
    ASSERT_NOT_NULL(world);
    nmo_object_id_t first = 0;
    ASSERT_EQ(NMO_ERR_OUT_OF_BOUNDS, nmo_world_add(world, 1, NMO_CID_3DENTITY, NULL));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_world_reserve(world, 0, &first));
    ASSERT_EQ(NMO_OK, nmo_world_reserve(world, 4, &first));
    ASSERT_EQ(NMO_ERR_LIMIT_EXCEEDED, nmo_world_reserve(world, UINT32_MAX, &first));
    ASSERT_EQ(1u, first);
    ASSERT_EQ(NMO_OK, nmo_world_add(world, 2, NMO_CID_3DENTITY, "two"));
    mark(world, 2);
    ASSERT_EQ(NMO_ERR_ALREADY_EXISTS, nmo_world_add(world, 2, NMO_CID_GROUP, "again"));
    ASSERT_EQ(NMO_ERR_OUT_OF_BOUNDS, nmo_world_add(world, 5, NMO_CID_3DENTITY, NULL));
    ASSERT_EQ(NMO_ERR_OUT_OF_BOUNDS, nmo_world_add(world, UINT32_MAX, NMO_CID_3DENTITY, NULL));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_world_add(world, 3, 0, NULL));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_world_remove(world, 3));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_world_remove(world, 0));
    ASSERT_EQ(NMO_CID_3DENTITY, nmo_world_class(world, 2));
    ASSERT_STR_EQ("two", nmo_world_name(world, 2));
    ASSERT_EQ(2u, marked(world, 2));
    walk_t w = walk(world, (nmo_world_query_desc_t){.order = NMO_WORLD_ORDER_ENGINE});
    ASSERT_TRUE(WALKED(w, 2));
    /* The next window starts where the last good one ended */
    ASSERT_EQ(NMO_OK, nmo_world_reserve(world, 1, &first));
    ASSERT_EQ(5u, first);
    nmo_world_destroy(world);
    nmo_context_release(ctx);
}

TEST(world_storage, create_needs_an_allocator_and_types)
{
    nmo_world_desc_t desc = {0};
    nmo_world_t *world = (nmo_world_t *)(uintptr_t)1; /* not NULL: create must clear it */
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_world_create(&desc, &world));
    ASSERT_NULL(world);
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_world_create(NULL, &world));
    nmo_world_destroy(NULL);
}

/* ---- loads ---- */

/* The references an object's state holds, as libnmo enumerates them */
typedef struct ref_list {
    uint32_t *targets;
    size_t count, capacity;
} ref_list_t;

static bool collect_ref(void *user, uint32_t target, nmo_ref_kind_t kind, const char *field,
                        uint32_t index)
{
    (void)kind;
    (void)field;
    (void)index;
    ref_list_t *list = user;
    if (list->count == list->capacity) {
        size_t capacity = list->capacity ? list->capacity * 2 : 64;
        uint32_t *grown = realloc(list->targets, capacity * sizeof(*grown));
        if (grown == NULL) return false;
        list->targets = grown;
        list->capacity = capacity;
    }
    list->targets[list->count++] = target;
    return true;
}

/* The references of `object`'s class and type over `state` (the document's or a copy) */
static ref_list_t refs_of(const nmo_type_registry_t *types, const nmo_object_t *object,
                          void *state)
{
    nmo_object_t view = {
        .id = object->id, .class_id = object->class_id, .type_guid = object->type_guid,
        .state = state, .state_size = object->state_size,
    };
    ref_list_t list = {0};
    (void)nmo_ref_enumerate_object(types, &view, collect_ref, &list);
    return list;
}

typedef struct loaded_doc {
    nmo_context_t *ctx;
    nmo_document_t *document;
    const nmo_object_repository_t *repo;
    nmo_object_id_t highest;
} loaded_doc_t;

static bool open_doc(loaded_doc_t *d, const char *path)
{
    d->ctx = nmo_context_create(NULL);
    if (d->ctx == NULL ||
        nmo_document_load_file(d->ctx, path, NULL, &d->document) != NMO_OK) {
        return false;
    }
    d->repo = nmo_document_get_repository(d->document);
    size_t n = nmo_object_repository_get_count(d->repo);
    for (size_t i = 0; i < n; i++) {
        nmo_object_id_t id = nmo_object_get_id(nmo_object_repository_get_by_index(d->repo, i));
        if (id > d->highest) d->highest = id;
    }
    return true;
}

static void close_doc(loaded_doc_t *d)
{
    nmo_document_release(d->document);
    nmo_context_release(d->ctx);
}

static nmo_world_t *world_for(const loaded_doc_t *d, nmo_allocator_t *allocator)
{
    nmo_world_t *world = NULL;
    nmo_world_desc_t desc = {.allocator = allocator,
                             .types = nmo_context_get_type_registry(d->ctx)};
    return nmo_world_create(&desc, &world) == NMO_OK ? world : NULL;
}

static bool same_name(const char *a, const char *b)
{
    return (a == NULL || a[0] == '\0') ? (b == NULL || b[0] == '\0')
                                        : (b != NULL && strcmp(a, b) == 0);
}

/* Every object of the document is in the world `offset` IDs later with its record, and every
   reference its state holds points `offset` later too; the document is untouched */
static void assert_loaded(const loaded_doc_t *d, const nmo_world_t *world, nmo_object_id_t offset,
                          const ref_list_t *before)
{
    const nmo_type_registry_t *types = nmo_context_get_type_registry(d->ctx);
    size_t n = nmo_object_repository_get_count(d->repo);
    size_t with_refs = 0;
    for (size_t i = 0; i < n; i++) {
        nmo_object_t *object = nmo_object_repository_get_by_index(d->repo, i);
        nmo_object_id_t id = object->id + offset;
        ASSERT_TRUE(nmo_world_has(world, id));
        ASSERT_EQ(object->class_id, nmo_world_class(world, id));
        ASSERT_EQ(object->flags, nmo_world_flags(world, id));
        ASSERT_TRUE(same_name(object->name, nmo_world_name(world, id)));
        if (object->state == NULL) continue;
        void *copy = (void *)nmo_world_get(world, id, NMO_CID_OBJECT);
        ASSERT_NOT_NULL(copy);
        ref_list_t source = refs_of(types, object, object->state);
        ref_list_t copied = refs_of(types, object, copy);
        size_t at = 0;
        for (size_t r = 0; r < source.count; r++) {
            if (source.targets[r] > d->highest) continue; /* mapped to none */
            ASSERT_LT(at, copied.count);
            ASSERT_EQ(source.targets[r] + offset, copied.targets[at++]);
        }
        ASSERT_EQ(at, copied.count);
        ASSERT_EQ(before[i].count, source.count);
        if (source.count != 0) {
            ASSERT_MEM_EQ(before[i].targets, source.targets, source.count * sizeof(uint32_t));
        }
        with_refs += source.count != 0;
        free(source.targets);
        free(copied.targets);
    }
    ASSERT_GT(with_refs, (size_t)100);
}

TEST(world_storage, a_load_copies_records_states_and_references)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    loaded_doc_t d = {0};
    ASSERT_TRUE(open_doc(&d, NMO_TEST_DATA_FILE("Ballance/base.cmo")));
    nmo_world_t *world = world_for(&d, &g_heap);
    ASSERT_NOT_NULL(world);
    const nmo_type_registry_t *types = nmo_context_get_type_registry(d.ctx);
    size_t n = nmo_object_repository_get_count(d.repo);
    ref_list_t *before = calloc(n, sizeof(*before));
    ASSERT_NOT_NULL(before);
    for (size_t i = 0; i < n; i++) {
        nmo_object_t *object = nmo_object_repository_get_by_index(d.repo, i);
        if (object->state != NULL) before[i] = refs_of(types, object, object->state);
    }
    /* A window first, so world IDs are the document's plus 1000 */
    nmo_object_id_t first = 0;
    ASSERT_EQ(NMO_OK, nmo_world_reserve(world, 1000, &first));
    nmo_world_load_desc_t desc = {.repository = d.repo, .first = 1, .last = d.highest};
    ASSERT_EQ(NMO_OK, nmo_world_load(world, &desc, &first));
    ASSERT_EQ(1001u, first);
    assert_loaded(&d, world, 1000, before);
    /* Arrays without references stay the document's (borrowed) */
    size_t meshes = 0;
    for (size_t i = 0; i < n; i++) {
        const nmo_object_t *object = nmo_object_repository_get_by_index(d.repo, i);
        if (object->class_id != NMO_CID_MESH || object->state == NULL) continue;
        const nmo_mesh_state_t *source = object->state;
        const nmo_mesh_state_t *copy = nmo_world_get(world, object->id + 1000, NMO_CID_MESH);
        ASSERT_NOT_NULL(copy);
        ASSERT_EQ(source->vertex_count, copy->vertex_count);
        if (source->vertex_count == 0) continue;
        ASSERT_TRUE(copy->vertices == source->vertices);
        meshes++;
    }
    ASSERT_GT(meshes, (size_t)0);
    walk_t w = walk(world, (nmo_world_query_desc_t){.class_id = NMO_CID_MESH});
    ASSERT_GT(w.count, (size_t)0);
    for (size_t i = 0; i < n; i++) free(before[i].targets);
    free(before);
    nmo_world_destroy(world);
    close_doc(&d);
}

static nmo_object_id_t shifted(void *user, nmo_object_id_t id)
{
    return id + *(const nmo_object_id_t *)user;
}

/* A state copied from another row of its class: the same values, every reference mapped, and no
   buffer of the original's, so writing the copy never reaches the original */
TEST(world_storage, a_state_copies_from_another_row_with_its_references_mapped)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    loaded_doc_t d = {0};
    ASSERT_TRUE(open_doc(&d, NMO_TEST_DATA_FILE("Ballance/base.cmo")));
    nmo_world_t *world = world_for(&d, &g_heap);
    ASSERT_NOT_NULL(world);
    nmo_object_id_t first = 0;
    nmo_world_load_desc_t desc = {.repository = d.repo, .first = 1, .last = d.highest};
    ASSERT_EQ(NMO_OK, nmo_world_load(world, &desc, &first));
    const nmo_object_t *behaviors[2] = {NULL, NULL}, *other_class = NULL;
    size_t n = nmo_object_repository_get_count(d.repo);
    for (size_t i = 0; i < n; i++) {
        const nmo_object_t *object = nmo_object_repository_get_by_index(d.repo, i);
        const nmo_behavior_state_t *behavior =
            object->class_id == NMO_CID_BEHAVIOR ? object->state : NULL;
        if (behavior != NULL && behavior->in_parameters.count != 0 && behavior->inputs.count != 0) {
            if (behaviors[0] == NULL) behaviors[0] = object;
            else if (behaviors[1] == NULL) behaviors[1] = object;
        }
        if (object->class_id == NMO_CID_PARAMETERIN && other_class == NULL) other_class = object;
    }
    ASSERT_TRUE(behaviors[1] != NULL && other_class != NULL);
    nmo_object_id_t from = behaviors[0]->id + first - 1u, to = behaviors[1]->id + first - 1u, shift = 7;
    const nmo_type_registry_t *types = nmo_context_get_type_registry(d.ctx);
    const nmo_behavior_state_t *original = nmo_world_get(world, from, NMO_CID_BEHAVIOR);
    ref_list_t before = refs_of(types, behaviors[0], (void *)original);
    ASSERT_GT(before.count, (size_t)0);
    ASSERT_EQ(NMO_OK, nmo_world_copy_state(world, to, from, shifted, &shift));
    const nmo_behavior_state_t *copy = nmo_world_get(world, to, NMO_CID_BEHAVIOR);
    ASSERT_EQ(original->flags, copy->flags);
    ASSERT_EQ(original->in_parameters.count, copy->in_parameters.count);
    ASSERT_EQ(original->inputs.count, copy->inputs.count);
    ASSERT_TRUE(copy->in_parameters.data != original->in_parameters.data);
    ASSERT_TRUE(copy->inputs.data != original->inputs.data);
    ref_list_t mapped = refs_of(types, behaviors[0], (void *)copy);
    ref_list_t after = refs_of(types, behaviors[0], (void *)original);
    ASSERT_EQ(before.count, mapped.count);
    ASSERT_EQ(before.count, after.count);
    for (size_t r = 0; r < before.count; r++) {
        ASSERT_EQ(before.targets[r] + shift, mapped.targets[r]);
        ASSERT_EQ(before.targets[r], after.targets[r]);
    }
    free(before.targets);
    free(mapped.targets);
    free(after.targets);
    nmo_object_id_t other = other_class->id + first - 1u;
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_world_copy_state(world, other, from, shifted, &shift));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_world_copy_state(world, d.highest + first, from, shifted, &shift));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_world_copy_state(world, to, from, NULL, NULL));
    nmo_world_destroy(world);
    close_doc(&d);
}

typedef struct counted {
    nmo_allocator_t heap;
    long live;
} counted_t;

static void *counted_alloc(void *user, size_t size, size_t align)
{
    counted_t *c = user;
    void *p = nmo_alloc(&c->heap, size, align);
    if (p != NULL) c->live++;
    return p;
}

static void counted_free(void *user, void *p)
{
    counted_t *c = user;
    if (p != NULL) c->live--;
    nmo_free(&c->heap, p);
}

/* The world's copies keep what they allocate to the world: their arrays come from the world's
   allocator, not the document's, and go with each removed, copied over or destroyed state */
TEST(world_storage, copied_states_allocate_from_the_world_and_free_it)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    counted_t doc_heap = {.heap = nmo_allocator_default()}, world_heap = {.heap = nmo_allocator_default()};
    nmo_allocator_t doc_allocator = nmo_allocator_custom(counted_alloc, counted_free, &doc_heap);
    nmo_allocator_t world_allocator = nmo_allocator_custom(counted_alloc, counted_free, &world_heap);
    loaded_doc_t d = {0};
    d.ctx = nmo_context_create(&(nmo_context_desc_t){.allocator = &doc_allocator});
    ASSERT_NOT_NULL(d.ctx);
    ASSERT_EQ(NMO_OK, nmo_document_load_file(d.ctx, NMO_TEST_DATA_FILE("Ballance/base.cmo"), NULL,
                                             &d.document));
    d.repo = nmo_document_get_repository(d.document);
    size_t n = nmo_object_repository_get_count(d.repo);
    for (size_t i = 0; i < n; i++) {
        nmo_object_id_t id = nmo_object_get_id(nmo_object_repository_get_by_index(d.repo, i));
        if (id > d.highest) d.highest = id;
    }
    long doc_live = doc_heap.live;
    nmo_world_t *world = world_for(&d, &world_allocator);
    ASSERT_NOT_NULL(world);
    nmo_object_id_t first = 0;
    nmo_world_load_desc_t desc = {.repository = d.repo, .first = 1, .last = d.highest};
    ASSERT_EQ(NMO_OK, nmo_world_load(world, &desc, &first));
    ASSERT_EQ(doc_live, doc_heap.live);
    /* Behaviors hold arrays: copy one over another, remove a third */
    nmo_object_id_t behaviors[3] = {0, 0, 0};
    size_t found = 0;
    for (size_t i = 0; i < n && found < 3; i++) {
        const nmo_object_t *object = nmo_object_repository_get_by_index(d.repo, i);
        const nmo_behavior_state_t *state = object->class_id == NMO_CID_BEHAVIOR ? object->state : NULL;
        if (state != NULL && state->in_parameters.count != 0) behaviors[found++] = object->id + first - 1u;
    }
    ASSERT_EQ((size_t)3, found);
    const nmo_behavior_state_t *loaded = nmo_world_get(world, behaviors[0], NMO_CID_BEHAVIOR);
    ASSERT_TRUE(loaded->in_parameters.allocator.user_data == &world_heap);
    nmo_object_id_t none = 0;
    ASSERT_EQ(NMO_OK, nmo_world_copy_state(world, behaviors[1], behaviors[0], shifted, &none));
    long copied = world_heap.live;
    ASSERT_EQ(NMO_OK, nmo_world_remove(world, behaviors[2]));
    ASSERT_LT(world_heap.live, copied); /* its arrays went with it */
    ASSERT_EQ(doc_live, doc_heap.live);
    nmo_world_destroy(world);
    ASSERT_EQ(0, world_heap.live);
    ASSERT_EQ(doc_live, doc_heap.live);
    close_doc(&d);
}

TEST(world_storage, a_load_fills_a_window_reserved_before)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    loaded_doc_t d = {0};
    ASSERT_TRUE(open_doc(&d, NMO_TEST_DATA_FILE("Ballance/base.cmo")));
    nmo_world_t *world = world_for(&d, &g_heap);
    ASSERT_NOT_NULL(world);
    nmo_object_id_t window = 0, out = 0;
    ASSERT_EQ(NMO_OK, nmo_world_reserve(world, d.highest + 100, &window));
    /* Two parts of the document, the later one first, each where the window puts it */
    nmo_object_id_t half = d.highest / 2;
    nmo_world_load_desc_t later = {.repository = d.repo, .first = half + 1, .last = d.highest,
                                   .at = window + half};
    nmo_world_load_desc_t earlier = {.repository = d.repo, .first = 1, .last = half,
                                     .at = window};
    ASSERT_EQ(NMO_OK, nmo_world_load(world, &later, &out));
    ASSERT_EQ(window + half, out);
    ASSERT_EQ(NMO_OK, nmo_world_load(world, &earlier, &out));
    ASSERT_EQ(window, out);
    ASSERT_EQ(nmo_object_repository_get_count(d.repo), live_objects(world));
    /* Inside the window again: the IDs are taken. Past its end: refused, nothing added */
    ASSERT_EQ(NMO_ERR_ALREADY_EXISTS, nmo_world_load(world, &earlier, &out));
    ASSERT_EQ(nmo_object_repository_get_count(d.repo), live_objects(world));
    nmo_world_load_desc_t past = {.repository = d.repo, .first = 1, .last = 200,
                                  .at = window + d.highest};
    ASSERT_EQ(NMO_ERR_OUT_OF_BOUNDS, nmo_world_load(world, &past, &out));
    nmo_world_load_desc_t outside = {.repository = d.repo, .first = 1, .last = 1,
                                     .at = window + d.highest + 1000};
    ASSERT_EQ(NMO_ERR_OUT_OF_BOUNDS, nmo_world_load(world, &outside, &out));
    ASSERT_EQ(nmo_object_repository_get_count(d.repo), live_objects(world));
    nmo_world_destroy(world);
    close_doc(&d);
}

TEST(world_storage, a_failed_load_takes_its_objects_back)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    loaded_doc_t d = {0};
    ASSERT_TRUE(open_doc(&d, NMO_TEST_DATA_FILE("Ballance/base.cmo")));
    budget_t budget = {.heap = nmo_allocator_default(), .left = -1};
    nmo_allocator_t allocator = nmo_allocator_custom(budget_alloc, budget_free, &budget);
    nmo_world_load_desc_t desc = {.repository = d.repo, .first = 1, .last = d.highest};
    /* How many allocations a whole load takes; then a load into a new world fails at points
       through it, the last allocation included, and leaves no object behind */
    nmo_world_t *world = world_for(&d, &allocator);
    ASSERT_NOT_NULL(world);
    budget.left = 1L << 30;
    long before = budget.left;
    nmo_object_id_t first = 0;
    ASSERT_EQ(NMO_OK, nmo_world_load(world, &desc, &first));
    long needed = before - budget.left;
    budget.left = -1;
    ASSERT_TRUE(nmo_world_has(world, first));
    ASSERT_EQ(nmo_object_repository_get_count(d.repo), live_objects(world));
    nmo_world_destroy(world);
    ASSERT_GT(needed, 10L);
    const long budgets[] = {0, 1, 5, needed / 10, needed / 2, needed - 1};
    for (size_t b = 0; b < sizeof(budgets) / sizeof(budgets[0]); b++) {
        world = world_for(&d, &allocator);
        ASSERT_NOT_NULL(world);
        budget.left = budgets[b];
        nmo_status_t status = nmo_world_load(world, &desc, &first);
        budget.left = -1;
        ASSERT_EQ(NMO_ERR_NOMEM, status);
        ASSERT_EQ((size_t)0, live_objects(world));
        nmo_world_destroy(world);
    }
    close_doc(&d);
}

/* Rows of a class the world leaves the states of keep their record and none of their layers;
   a load copies no state for them. Refused once a table of the class exists. */
TEST(world_storage, a_class_can_keep_no_state)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    loaded_doc_t d = {0};
    ASSERT_TRUE(open_doc(&d, NMO_TEST_DATA_FILE("Ballance/base.cmo")));
    nmo_world_t *world = world_for(&d, &g_heap);
    ASSERT_NOT_NULL(world);
    const nmo_class_id_t behavior = NMO_CID_BEHAVIOR;
    ASSERT_EQ(NMO_OK, nmo_world_storage_leave_states(world, &behavior, 1));
    nmo_world_load_desc_t desc = {.repository = d.repo, .first = 1, .last = d.highest};
    nmo_object_id_t first = 0;
    ASSERT_EQ(NMO_OK, nmo_world_load(world, &desc, &first));
    size_t behaviors = 0, entities = 0;
    nmo_class_id_t entity = 0;
    for (size_t i = 0; i < nmo_object_repository_get_count(d.repo); i++) {
        const nmo_object_t *object = nmo_object_repository_get_by_index(d.repo, i);
        nmo_object_id_t id = first + (nmo_object_get_id(object) - 1u);
        ASSERT_TRUE(nmo_world_has(world, id));
        ASSERT_EQ(nmo_object_get_class_id(object), nmo_world_class(world, id));
        ASSERT_TRUE(nmo_world_name(world, id) == nmo_object_get_name(object));
        if (nmo_object_get_class_id(object) == NMO_CID_BEHAVIOR) {
            ASSERT_NULL(nmo_world_get(world, id, NMO_CID_BEHAVIOR));
            ASSERT_NULL(nmo_world_get(world, id, NMO_CID_OBJECT));
            ASSERT_TRUE(nmo_world_is_a(world, id, NMO_CID_BEHAVIOR));
            behaviors++;
        } else if (nmo_world_is_a(world, id, NMO_CID_3DENTITY)) {
            ASSERT_NOT_NULL(nmo_world_get(world, id, NMO_CID_3DENTITY));
            entity = nmo_world_class(world, id);
            entities++;
        }
    }
    ASSERT_GT(behaviors, (size_t)0);
    ASSERT_GT(entities, (size_t)0);
    const nmo_class_id_t zero = 0u, high_cid = 300u;
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_world_storage_leave_states(world, &entity, 1));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_world_storage_leave_states(world, &zero, 1));
    ASSERT_EQ(NMO_OK, nmo_world_storage_leave_states(world, &high_cid, 1));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_world_storage_leave_states(NULL, &behavior, 1));
    nmo_world_destroy(world);
    close_doc(&d);
}

static nmo_object_id_t same_id(void *user, nmo_object_id_t id)
{
    (void)user;
    return id;
}

/* The class leaving states leaves them for loaded rows only: an added row keeps one (a new
   object's, or a document object's copied onto it), a window holds the class's rows one way, and
   a copy from a row with no state leaves the copy's own */
TEST(world_storage, only_loaded_rows_leave_their_states)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    loaded_doc_t d = {0};
    ASSERT_TRUE(open_doc(&d, NMO_TEST_DATA_FILE("Ballance/base.cmo")));
    nmo_world_t *world = world_for(&d, &g_heap);
    ASSERT_NOT_NULL(world);
    const nmo_type_registry_t *types = nmo_context_get_type_registry(d.ctx);
    const nmo_class_id_t behavior = NMO_CID_BEHAVIOR;
    ASSERT_EQ(NMO_OK, nmo_world_storage_leave_states(world, &behavior, 1));
    nmo_world_load_desc_t desc = {.repository = d.repo, .first = 1, .last = d.highest};
    nmo_object_id_t plain = 0;
    ASSERT_EQ(NMO_OK, nmo_world_load(world, &desc, &plain));
    const nmo_object_t *first = NULL;
    nmo_object_id_t loaded = 0;
    size_t behaviors = 0;
    for (size_t i = 0; i < nmo_object_repository_get_count(d.repo); i++) {
        const nmo_object_t *object = nmo_object_repository_get_by_index(d.repo, i);
        if (nmo_object_get_class_id(object) != NMO_CID_BEHAVIOR) continue;
        nmo_object_id_t a = plain + (nmo_object_get_id(object) - 1u);
        ASSERT_NULL(nmo_world_get(world, a, NMO_CID_BEHAVIOR));
        ASSERT_NULL(nmo_world_get(world, a, NMO_CID_OBJECT));
        if (first == NULL || nmo_object_get_id(object) < nmo_object_get_id(first)) first = object;
        loaded = a;
        behaviors++;
    }
    ASSERT_GT(behaviors, (size_t)0);

    /* An added behavior keeps a state: zeroed, then a new behavior's, then the document's */
    nmo_object_id_t window = 0;
    ASSERT_EQ(NMO_OK, nmo_world_reserve(world, 2, &window));
    ASSERT_EQ(NMO_OK, nmo_world_add(world, window, NMO_CID_BEHAVIOR, "added"));
    const nmo_behavior_state_t *added = nmo_world_get(world, window, NMO_CID_BEHAVIOR);
    ASSERT_NOT_NULL(added);
    ASSERT_EQ(0u, added->flags);
    ASSERT_EQ(NMO_OK, nmo_world_storage_create_state(world, window));
    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_class_id_inherited(types, NMO_CID_BEHAVIOR);
    uint32_t size = type->ext != NULL && type->ext->total_state_size > 0 ? type->ext->total_state_size : type->size;
    nmo_arena_t *arena = nmo_object_state_arena_create(NULL, 0);
    void *made = calloc(1, size);
    ASSERT_NOT_NULL(made);
    ASSERT_EQ(NMO_OK, nmo_object_state_create(types, NMO_CID_BEHAVIOR, arena, made, size));
    ASSERT_TRUE(type->vtable->equals(made, nmo_world_get(world, window, NMO_CID_BEHAVIOR)));
    nmo_object_t view = {.class_id = NMO_CID_BEHAVIOR, .state = made, .state_size = size};
    nmo_object_state_release(types, &view);
    free(made);
    nmo_arena_destroy(arena);
    ASSERT_EQ(NMO_OK, nmo_world_storage_copy_state(world, window, first, same_id, NULL));
    const nmo_behavior_state_t *saved = nmo_object_get_state(first);
    added = nmo_world_get(world, window, NMO_CID_BEHAVIOR);
    ASSERT_EQ(saved->flags, added->flags);
    ASSERT_EQ(saved->sub_behaviors.count, added->sub_behaviors.count);
    /* Copied from a loaded row, it keeps its own; from a row with a state, it takes that one */
    ASSERT_EQ(NMO_OK, nmo_world_add(world, window + 1u, NMO_CID_BEHAVIOR, "second"));
    ASSERT_EQ(NMO_OK, nmo_world_copy_state(world, window + 1u, loaded, same_id, NULL));
    ASSERT_EQ(0u, ((const nmo_behavior_state_t *)nmo_world_get(world, window + 1u, NMO_CID_BEHAVIOR))->flags);
    ASSERT_EQ(NMO_OK, nmo_world_copy_state(world, window + 1u, window, same_id, NULL));
    ASSERT_EQ(saved->flags,
              ((const nmo_behavior_state_t *)nmo_world_get(world, window + 1u, NMO_CID_BEHAVIOR))->flags);

    /* Sibling stateless (loaded) + stateful (added) segments coexist in one window and merge in ID order. */
    nmo_object_id_t split = 0, at = 0;
    nmo_object_id_t first_behavior = nmo_object_get_id(first);
    ASSERT_TRUE(first_behavior > 0 && first_behavior < d.highest);
    ASSERT_EQ(NMO_OK, nmo_world_reserve(world, d.highest, &split));
    nmo_object_id_t added_in_split = split + d.highest - 1u;
    ASSERT_EQ(NMO_OK, nmo_world_add(world, added_in_split, NMO_CID_BEHAVIOR, "in the way"));
    size_t before = live_objects(world);
    nmo_world_load_desc_t head = {.repository = d.repo, .first = 1, .last = first_behavior, .at = split};
    ASSERT_EQ(NMO_OK, nmo_world_load(world, &head, &at));
    ASSERT_EQ(split, at);
    ASSERT_GT(live_objects(world), before);
    nmo_object_id_t loaded_in_split = split + first_behavior - 1u;
    ASSERT_NULL(nmo_world_get(world, loaded_in_split, NMO_CID_BEHAVIOR));
    ASSERT_NOT_NULL(nmo_world_get(world, added_in_split, NMO_CID_BEHAVIOR));
    nmo_world_iter_t it;
    nmo_object_id_t prev_id = 0u;
    bool saw_loaded = false, saw_added = false;
    nmo_world_query_begin(world,
                          &(nmo_world_query_desc_t){
                              .class_id = NMO_CID_BEHAVIOR,
                              .first_id = split,
                              .last_id = added_in_split,
                          },
                          &it);
    while (nmo_world_query_next(&it)) {
        for (uint32_t i = 0; i < it.count; i++) {
            ASSERT_GT(it.ids[i], prev_id);
            prev_id = it.ids[i];
            nmo_world_row_t r = nmo_world_iter_row(&it, i);
            if (it.ids[i] == loaded_in_split) {
                saw_loaded = true;
                ASSERT_NULL(nmo_world_row_get(&r, NMO_CID_BEHAVIOR));
            }
            if (it.ids[i] == added_in_split) {
                saw_added = true;
                ASSERT_NOT_NULL(nmo_world_row_get(&r, NMO_CID_BEHAVIOR));
            }
        }
    }
    ASSERT_TRUE(saw_loaded && saw_added);
    nmo_world_destroy(world);
    close_doc(&d);
}

/* A loaded object's name is its document's until a rename gives the world a copy of its own;
   a removal leaves the document's name as it was */
TEST(world_storage, a_loaded_name_is_borrowed_until_a_rename)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    loaded_doc_t d = {0};
    ASSERT_TRUE(open_doc(&d, NMO_TEST_DATA_FILE("Ballance/base.cmo")));
    nmo_world_t *world = world_for(&d, &g_heap);
    ASSERT_NOT_NULL(world);
    nmo_world_load_desc_t desc = {.repository = d.repo, .first = 1, .last = d.highest};
    nmo_object_id_t first = 0;
    ASSERT_EQ(NMO_OK, nmo_world_load(world, &desc, &first));
    const nmo_object_t *named[2] = {NULL, NULL};
    for (size_t i = 0, found = 0; found < 2 && i < nmo_object_repository_get_count(d.repo); i++) {
        const nmo_object_t *object = nmo_object_repository_get_by_index(d.repo, i);
        if (nmo_object_get_name(object) != NULL) named[found++] = object;
    }
    ASSERT_NOT_NULL(named[1]);
    nmo_object_id_t ids[2];
    char saved[2][256];
    for (int k = 0; k < 2; k++) {
        ids[k] = first + (nmo_object_get_id(named[k]) - 1u);
        ASSERT_TRUE(nmo_world_name(world, ids[k]) == nmo_object_get_name(named[k]));
        snprintf(saved[k], sizeof(saved[k]), "%s", nmo_object_get_name(named[k]));
    }
    ASSERT_EQ(NMO_OK, nmo_world_set_name(world, ids[0], "Renamed"));
    ASSERT_STR_EQ("Renamed", nmo_world_name(world, ids[0]));
    ASSERT_STR_EQ(saved[0], nmo_object_get_name(named[0]));
    ASSERT_EQ(NMO_OK, nmo_world_set_name(world, ids[0], NULL));
    ASSERT_NULL(nmo_world_name(world, ids[0]));
    ASSERT_EQ(NMO_OK, nmo_world_remove(world, ids[1]));
    ASSERT_STR_EQ(saved[1], nmo_object_get_name(named[1]));
    nmo_world_destroy(world);
    ASSERT_STR_EQ(saved[1], nmo_object_get_name(named[1]));
    close_doc(&d);
}

/* The index of a layer type's reflected field */
static uint16_t field_index(const nmo_type_registry_t *types, nmo_class_id_t cid, const char *name)
{
    const nmo_type_descriptor_t *type = nmo_type_query_find_by_class_id(types, cid);
    for (size_t i = 0; type != NULL && i < type->field_count; i++) {
        if (strcmp(type->fields[i].name, name) == 0) return (uint16_t)i;
    }
    return UINT16_MAX;
}

/* The first mesh of the document with vertices, and its world copy */
static const nmo_object_t *first_mesh(const loaded_doc_t *d)
{
    size_t n = nmo_object_repository_get_count(d->repo);
    for (size_t i = 0; i < n; i++) {
        const nmo_object_t *object = nmo_object_repository_get_by_index(d->repo, i);
        if (object->class_id == NMO_CID_MESH && object->state != NULL &&
            ((const nmo_mesh_state_t *)object->state)->vertex_count != 0) {
            return object;
        }
    }
    return NULL;
}

TEST(world_storage, a_borrowed_array_is_copied_before_its_first_write)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    loaded_doc_t d = {0};
    ASSERT_TRUE(open_doc(&d, NMO_TEST_DATA_FILE("Ballance/base.cmo")));
    const nmo_type_registry_t *types = nmo_context_get_type_registry(d.ctx);
    nmo_world_t *world = world_for(&d, &g_heap);
    ASSERT_NOT_NULL(world);
    nmo_world_load_desc_t desc = {.repository = d.repo, .first = 1, .last = d.highest};
    nmo_object_id_t first = 0;
    ASSERT_EQ(NMO_OK, nmo_world_load(world, &desc, &first));
    const nmo_object_t *mesh = first_mesh(&d);
    ASSERT_NOT_NULL(mesh);
    const nmo_mesh_state_t *source = mesh->state;
    size_t bytes = source->vertex_count * sizeof(*source->vertices);
    uint8_t *before = malloc(bytes);
    ASSERT_NOT_NULL(before);
    memcpy(before, source->vertices, bytes);
    uint16_t vertices = field_index(types, NMO_CID_MESH, "vertices");
    ASSERT_NE(UINT16_MAX, vertices);
    const nmo_mesh_state_t *copy = nmo_world_get(world, mesh->id, NMO_CID_MESH);
    ASSERT_TRUE(copy->vertices == source->vertices);
    uint8_t *written = nmo_world_buffer_mut(world, mesh->id, NMO_CID_MESH, vertices);
    ASSERT_NOT_NULL(written);
    ASSERT_TRUE((void *)written != (void *)source->vertices);
    ASSERT_TRUE((void *)written == (void *)copy->vertices);
    ASSERT_MEM_EQ(before, written, bytes);
    written[0] ^= 0xFFu;
    ASSERT_MEM_EQ(before, source->vertices, bytes); /* the document is untouched */
    ASSERT_TRUE(nmo_world_buffer_mut(world, mesh->id, NMO_CID_MESH, vertices) == written);
    /* Not an array field; no such field; no object */
    ASSERT_NULL(nmo_world_buffer_mut(world, mesh->id, NMO_CID_MESH,
                                     field_index(types, NMO_CID_MESH, "vertex_count")));
    ASSERT_NULL(nmo_world_buffer_mut(world, mesh->id, NMO_CID_MESH, UINT16_MAX));
    ASSERT_NULL(nmo_world_buffer_mut(world, d.highest + 50, NMO_CID_MESH, vertices));
    /* An array a function counts is never borrowed: its reflected count may not size it */
    const nmo_mesh_state_t *source_faces = mesh->state;
    if (source_faces->face_count != 0) {
        const nmo_mesh_state_t *copied = nmo_world_get(world, mesh->id, NMO_CID_MESH);
        ASSERT_TRUE(copied->face_vertex_indices != source_faces->face_vertex_indices);
        uint16_t indices = field_index(types, NMO_CID_MESH, "face_vertex_indices");
        ASSERT_TRUE(nmo_world_buffer_mut(world, mesh->id, NMO_CID_MESH, indices) ==
                    (void *)copied->face_vertex_indices);
    }
    free(before);
    nmo_world_destroy(world);
    close_doc(&d);
}

/* ---- script models from the world ---- */

static bool same_text(const char *a, const char *b)
{
    return (a == NULL || b == NULL) ? a == b : strcmp(a, b) == 0;
}

#define SHIFTED(id, offset) ((id) != 0 ? (id) + (offset) : 0u)

/* `world` was built from `doc` with every ID `offset` later: the same graphs */
static void assert_shifted_model(const nmo_script_model_t *doc, const nmo_script_model_t *world,
                                 nmo_object_id_t offset)
{
    size_t n = 0, m = 0;
    const nmo_script_node_t *a = nmo_script_model_nodes(doc, &n);
    const nmo_script_node_t *b = nmo_script_model_nodes(world, &m);
    ASSERT_EQ(n, m);
    ASSERT_GT(n, (size_t)100);
    for (size_t i = 0; i < n; i++) {
        ASSERT_EQ(SHIFTED(a[i].id, offset), b[i].id);
        ASSERT_EQ(a[i].kind, b[i].kind);
        ASSERT_TRUE(same_text(a[i].name, b[i].name));
        ASSERT_EQ(SHIFTED(a[i].parent_id, offset), b[i].parent_id);
        ASSERT_EQ(SHIFTED(a[i].owner_object_id, offset), b[i].owner_object_id);
        ASSERT_EQ(a[i].depth, b[i].depth);
        ASSERT_EQ(a[i].flags, b[i].flags);
        ASSERT_TRUE(nmo_guid_equals(a[i].prototype_guid, b[i].prototype_guid));
        ASSERT_TRUE(same_text(a[i].prototype_name, b[i].prototype_name));
        ASSERT_TRUE(nmo_guid_equals(a[i].operation_guid, b[i].operation_guid));
        ASSERT_EQ(a[i].child_count, b[i].child_count);
        ASSERT_EQ(a[i].input_count + a[i].output_count, b[i].input_count + b[i].output_count);
        ASSERT_EQ(a[i].param_count, b[i].param_count);
        ASSERT_EQ(a[i].link_count, b[i].link_count);
        ASSERT_EQ(a[i].data_edge_count, b[i].data_edge_count);
    }
    const nmo_object_id_t *ra = nmo_script_model_roots(doc, &n);
    const nmo_object_id_t *rb = nmo_script_model_roots(world, &m);
    ASSERT_EQ(n, m);
    for (size_t i = 0; i < n; i++) ASSERT_EQ(SHIFTED(ra[i], offset), rb[i]);
    const nmo_script_param_t *pa = nmo_script_model_params(doc, &n);
    const nmo_script_param_t *pb = nmo_script_model_params(world, &m);
    ASSERT_EQ(n, m);
    for (size_t i = 0; i < n; i++) {
        ASSERT_EQ(SHIFTED(pa[i].id, offset), pb[i].id);
        ASSERT_EQ(SHIFTED(pa[i].owner_id, offset), pb[i].owner_id);
        ASSERT_EQ(pa[i].role, pb[i].role);
        ASSERT_EQ(pa[i].class_id, pb[i].class_id);
        ASSERT_TRUE(same_text(pa[i].name, pb[i].name));
        ASSERT_TRUE(nmo_guid_equals(pa[i].type_guid, pb[i].type_guid));
        ASSERT_EQ(SHIFTED(pa[i].source_id, offset), pb[i].source_id);
    }
    const nmo_script_link_t *la = nmo_script_model_links(doc, &n);
    const nmo_script_link_t *lb = nmo_script_model_links(world, &m);
    ASSERT_EQ(n, m);
    for (size_t i = 0; i < n; i++) {
        ASSERT_EQ(SHIFTED(la[i].source_io_id, offset), lb[i].source_io_id);
        ASSERT_EQ(SHIFTED(la[i].target_io_id, offset), lb[i].target_io_id);
        ASSERT_EQ(SHIFTED(la[i].target_node_id, offset), lb[i].target_node_id);
        ASSERT_EQ(la[i].activation_delay, lb[i].activation_delay);
    }
    const nmo_script_data_edge_t *ea = nmo_script_model_data_edges(doc, &n);
    const nmo_script_data_edge_t *eb = nmo_script_model_data_edges(world, &m);
    ASSERT_EQ(n, m);
    for (size_t i = 0; i < n; i++) {
        ASSERT_EQ(ea[i].kind, eb[i].kind);
        ASSERT_EQ(SHIFTED(ea[i].source_id, offset), eb[i].source_id);
        ASSERT_EQ(SHIFTED(ea[i].target_id, offset), eb[i].target_id);
    }
}

TEST(world_storage, a_script_model_from_the_world_is_the_documents)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    loaded_doc_t d = {0};
    ASSERT_TRUE(open_doc(&d, NMO_TEST_DATA_FILE("Ballance/base.cmo")));
    nmo_script_model_t *expected = NULL;
    ASSERT_EQ(NMO_OK, nmo_script_model_build(d.document, NULL, &expected));
    static const nmo_object_id_t offsets[] = {0, 1000};
    for (size_t k = 0; k < 2; k++) {
        nmo_object_id_t offset = offsets[k];
        nmo_world_t *world = world_for(&d, &g_heap);
        ASSERT_NOT_NULL(world);
        nmo_object_id_t first = 0;
        if (offset != 0) ASSERT_EQ(NMO_OK, nmo_world_reserve(world, offset, &first));
        nmo_world_load_desc_t desc = {.repository = d.repo, .first = 1, .last = d.highest};
        ASSERT_EQ(NMO_OK, nmo_world_load(world, &desc, &first));
        ASSERT_EQ(offset + 1u, first);
        nmo_world_source_t source;
        ASSERT_EQ(NMO_OK, nmo_world_object_source(world, 0, 0, &source));
        source.source.behaviors = nmo_context_get_bb_registry(d.ctx);
        nmo_script_model_t *model = NULL;
        ASSERT_EQ(NMO_OK, nmo_script_model_build_from(&source.source, NULL, &model));
        assert_shifted_model(expected, model, offset);
        nmo_script_model_destroy(model);
        /* The window alone walks the same objects; a range that misses them walks none */
        ASSERT_EQ(NMO_OK, nmo_world_object_source(world, first, first + d.highest - 1u, &source));
        source.source.behaviors = nmo_context_get_bb_registry(d.ctx);
        ASSERT_EQ(NMO_OK, nmo_script_model_build_from(&source.source, NULL, &model));
        assert_shifted_model(expected, model, offset);
        nmo_script_model_destroy(model);
        ASSERT_EQ(NMO_OK, nmo_world_object_source(world, first + d.highest, UINT32_MAX, &source));
        ASSERT_EQ(NMO_OK, nmo_script_model_build_from(&source.source, NULL, &model));
        size_t roots = 0;
        (void)nmo_script_model_roots(model, &roots);
        ASSERT_EQ((size_t)0, roots);
        nmo_script_model_destroy(model);
        ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_world_object_source(world, 10, 5, &source));
        nmo_world_destroy(world);
    }
    nmo_script_model_destroy(expected);
    close_doc(&d);
}

#ifdef NMO_HAS_CHECKPOINTS
/* Everything a walk can see, as bytes */
typedef struct dump {
    uint8_t *bytes;
    size_t size;
} dump_t;

static void dump_append(dump_t *d, const void *data, size_t n)
{
    uint8_t *grown = realloc(d->bytes, d->size + n);
    if (grown == NULL) return;
    memcpy(grown + d->size, data, n);
    d->bytes = grown;
    d->size += n;
}

static dump_t dump_world(const nmo_world_t *world, nmo_component_id_t sparse)
{
    dump_t d = {0};
    nmo_world_iter_t it;
    nmo_world_query_begin(world, &(nmo_world_query_desc_t){0}, &it);
    while (nmo_world_query_next(&it)) {
        for (uint32_t i = 0; i < it.count; i++) {
            nmo_object_id_t id = it.ids[i];
            nmo_class_id_t cid = nmo_world_class(world, id);
            uint32_t flags = nmo_world_flags(world, id);
            const char *name = nmo_world_name(world, id);
            dump_append(&d, &id, sizeof(id));
            dump_append(&d, &cid, sizeof(cid));
            dump_append(&d, &flags, sizeof(flags));
            dump_append(&d, name != NULL ? name : "", name != NULL ? strlen(name) + 1 : 1);
            const void *state = nmo_world_get(world, id, NMO_CID_3DENTITY);
            if (state != NULL) dump_append(&d, state, sizeof(nmo_3dentity_state_t));
            const void *tag = nmo_world_get(world, id, sparse);
            if (tag != NULL) dump_append(&d, tag, 16);
        }
    }
    return d;
}

static bool same_dump(const dump_t *a, const dump_t *b)
{
    return a->size == b->size && memcmp(a->bytes, b->bytes, a->size) == 0;
}

TEST(world_storage, region_restore_brings_back_the_world_and_its_future)
{
    nmo_memory_region_t *region = nmo_memory_region_create(8u * 1024u * 1024u);
    ASSERT_NOT_NULL(region);
    nmo_context_t *ctx = NULL;
    nmo_world_t *world = open_world(&ctx, nmo_memory_region_get_allocator(region));
    ASSERT_NOT_NULL(world);
    nmo_component_id_t sparse = 0;
    ASSERT_EQ(NMO_OK, register_sparse(world, 16, 8, &sparse));
    nmo_object_id_t first = 0;
    ASSERT_EQ(NMO_OK, nmo_world_reserve(world, 64, &first));
    for (nmo_object_id_t id = 1; id <= 40; id += 3) {
        nmo_class_id_t cid = id % 2 ? NMO_CID_3DENTITY : NMO_CID_3DOBJECT;
        ASSERT_EQ(NMO_OK, nmo_world_add(world, id, cid, "obj"));
        mark(world, id);
    }
    ASSERT_EQ(NMO_OK, nmo_world_add(world, 2, CHUNK_ONLY_CLASS, "chunk"));
    memset(nmo_world_sparse_ensure(world, 4, sparse), 0x44, 16);
    dump_t before = dump_world(world, sparse);
    size_t used = nmo_memory_region_used(region);
    nmo_region_image_t *image = nmo_region_image_create(region);
    ASSERT_NOT_NULL(image);
    ASSERT_TRUE(nmo_region_image_matches(region, image));

    /* A branch: new windows and tables, growth, removals, renames and writes */
    nmo_object_id_t branch = 0;
    ASSERT_EQ(NMO_OK, nmo_world_reserve(world, 500, &branch));
    ASSERT_EQ(65u, branch);
    for (nmo_object_id_t id = branch + 499; id >= branch; id--) {
        nmo_class_id_t cid = id % 3 ? NMO_CID_CAMERA : NMO_CID_GROUP;
        ASSERT_EQ(NMO_OK, nmo_world_add(world, id, cid, "branch"));
    }
    for (nmo_object_id_t id = 3; id <= 40; id += 3) {
        ASSERT_EQ(NMO_OK, nmo_world_add(world, id, NMO_CID_3DENTITY, NULL));
    }
    ASSERT_EQ(NMO_OK, nmo_world_remove(world, 4));
    ASSERT_EQ(NMO_OK, nmo_world_set_name(world, 1, "renamed in the branch"));
    ASSERT_EQ(NMO_OK, nmo_world_set_flags(world, 2, 7u));
    mark(world, 3);
    *(uint32_t *)nmo_world_get_mut(world, 7, NMO_CID_3DENTITY) = 0;
    memset(nmo_world_sparse_ensure(world, 10, sparse), 0x10, 16);
    dump_t branched = dump_world(world, sparse);
    ASSERT_FALSE(same_dump(&before, &branched));
    ASSERT_FALSE(nmo_region_image_matches(region, image));

    /* Back: the same bytes, so the same world */
    ASSERT_EQ(NMO_OK, nmo_memory_region_restore(region, image));
    ASSERT_EQ(used, nmo_memory_region_used(region));
    ASSERT_TRUE(nmo_region_image_matches(region, image));
    dump_t after = dump_world(world, sparse);
    ASSERT_TRUE(same_dump(&before, &after));

    /* Its future is the original's: the same next window, the branch's IDs free again, the
       removed object back with its component */
    ASSERT_EQ(NMO_OK, nmo_world_reserve(world, 500, &branch));
    ASSERT_EQ(65u, branch);
    ASSERT_EQ(NMO_OK, nmo_world_add(world, 3, NMO_CID_GROUP, NULL));
    ASSERT_EQ(NMO_CID_GROUP, nmo_world_class(world, 3));
    ASSERT_TRUE(nmo_world_has(world, 4));
    ASSERT_EQ(0x44, *(const uint8_t *)nmo_world_get(world, 4, sparse));
    ASSERT_NULL(nmo_world_get(world, 10, sparse));
    ASSERT_EQ(NMO_OK, nmo_world_remove(world, 4));
    ASSERT_NULL(nmo_world_get(world, 4, sparse));
    ASSERT_STR_EQ("obj", nmo_world_name(world, 1));
    walk_t w = walk(world, (nmo_world_query_desc_t){.class_id = NMO_CID_CAMERA});
    ASSERT_EQ((size_t)0, w.count);

    free(before.bytes);
    free(branched.bytes);
    free(after.bytes);
    nmo_region_image_destroy(image);
    nmo_world_destroy(world);
    nmo_context_release(ctx);
    nmo_memory_region_destroy(region);
}

TEST(world_storage, a_loaded_world_restores_with_its_region)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    loaded_doc_t d = {0};
    ASSERT_TRUE(open_doc(&d, NMO_TEST_DATA_FILE("Ballance/base.cmo")));
    nmo_memory_region_t *region = nmo_memory_region_create(256u * 1024u * 1024u);
    ASSERT_NOT_NULL(region);
    nmo_world_t *world = world_for(&d, nmo_memory_region_get_allocator(region));
    ASSERT_NOT_NULL(world);
    nmo_world_load_desc_t desc = {.repository = d.repo, .first = 1, .last = d.highest};
    nmo_object_id_t first = 0;
    ASSERT_EQ(NMO_OK, nmo_world_load(world, &desc, &first));
    size_t live = live_objects(world);
    nmo_region_image_t *image = nmo_region_image_create(region);
    ASSERT_NOT_NULL(image);
    /* A branch: a second load, removals, writes into copied states */
    ASSERT_EQ(NMO_OK, nmo_world_load(world, &desc, &first));
    nmo_world_iter_t it;
    nmo_world_query_begin(world, &(nmo_world_query_desc_t){.class_id = NMO_CID_MESH}, &it);
    ASSERT_TRUE(nmo_world_query_next(&it));
    nmo_object_id_t mesh = it.ids[0];
    nmo_mesh_state_t *state = nmo_world_get_mut(world, mesh, NMO_CID_MESH);
    ASSERT_NOT_NULL(state);
    uint32_t vertex_count = state->vertex_count;
    state->vertex_count = 0;
    ASSERT_EQ(NMO_OK, nmo_world_remove(world, 1));
    ASSERT_FALSE(nmo_region_image_matches(region, image));
    ASSERT_EQ(NMO_OK, nmo_memory_region_restore(region, image));
    ASSERT_TRUE(nmo_region_image_matches(region, image));
    ASSERT_EQ(live, live_objects(world));
    ASSERT_TRUE(nmo_world_has(world, 1));
    state = nmo_world_get_mut(world, mesh, NMO_CID_MESH);
    ASSERT_EQ(vertex_count, state->vertex_count);
    /* And the restored world goes on: the next load takes the same window again */
    nmo_object_id_t again = 0;
    ASSERT_EQ(NMO_OK, nmo_world_load(world, &desc, &again));
    ASSERT_EQ(first, again);
    nmo_region_image_destroy(image);
    nmo_world_destroy(world);
    nmo_memory_region_destroy(region);
    close_doc(&d);
}

TEST(world_storage, a_borrowed_array_written_after_a_checkpoint_comes_back)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    loaded_doc_t d = {0};
    ASSERT_TRUE(open_doc(&d, NMO_TEST_DATA_FILE("Ballance/base.cmo")));
    const nmo_type_registry_t *types = nmo_context_get_type_registry(d.ctx);
    nmo_memory_region_t *region = nmo_memory_region_create(256u * 1024u * 1024u);
    ASSERT_NOT_NULL(region);
    nmo_world_t *world = world_for(&d, nmo_memory_region_get_allocator(region));
    ASSERT_NOT_NULL(world);
    nmo_world_load_desc_t desc = {.repository = d.repo, .first = 1, .last = d.highest};
    nmo_object_id_t first = 0;
    ASSERT_EQ(NMO_OK, nmo_world_load(world, &desc, &first));
    const nmo_object_t *mesh = first_mesh(&d);
    ASSERT_NOT_NULL(mesh);
    const nmo_mesh_state_t *source = mesh->state;
    uint16_t vertices = field_index(types, NMO_CID_MESH, "vertices");
    uint8_t first_byte = *(const uint8_t *)source->vertices;
    nmo_region_image_t *image = nmo_region_image_create(region);
    ASSERT_NOT_NULL(image);
    uint8_t *written = nmo_world_buffer_mut(world, mesh->id, NMO_CID_MESH, vertices);
    ASSERT_TRUE((void *)written != (void *)source->vertices);
    written[0] = (uint8_t)(first_byte ^ 0xFFu);
    ASSERT_EQ(NMO_OK, nmo_memory_region_restore(region, image));
    ASSERT_TRUE(nmo_region_image_matches(region, image));
    /* Borrowed again, the document's bytes; and the next write copies again */
    const nmo_mesh_state_t *copy = nmo_world_get(world, mesh->id, NMO_CID_MESH);
    ASSERT_TRUE(copy->vertices == source->vertices);
    ASSERT_EQ(first_byte, *(const uint8_t *)copy->vertices);
    written = nmo_world_buffer_mut(world, mesh->id, NMO_CID_MESH, vertices);
    ASSERT_TRUE((void *)written != (void *)source->vertices);
    ASSERT_EQ(first_byte, written[0]);
    nmo_region_image_destroy(image);
    nmo_world_destroy(world);
    nmo_memory_region_destroy(region);
    close_doc(&d);
}
#endif

TEST(world_storage, name_index_handles_rehash_duplicates_hide_remove_and_restore)
{
    nmo_context_t *ctx = NULL;
#ifdef NMO_HAS_CHECKPOINTS
    nmo_memory_region_t *region = nmo_memory_region_create(16u * 1024u * 1024u);
    ASSERT_NOT_NULL(region);
    nmo_allocator_t *alloc = nmo_memory_region_get_allocator(region);
#else
    nmo_allocator_t *alloc = &g_heap;
#endif
    nmo_world_t *world = open_world(&ctx, alloc);
    ASSERT_NOT_NULL(world);

    nmo_object_id_t first = 0;
    ASSERT_EQ(NMO_OK, nmo_world_reserve(world, 200u, &first));
    char buf[32];
    for (nmo_object_id_t i = 0; i < 120u; i++) {
        snprintf(buf, sizeof(buf), "Obj_%u", i);
        ASSERT_EQ(NMO_OK, nmo_world_add(world, first + i, (i & 1u) ? NMO_CID_3DENTITY : NMO_CID_GROUP, buf));
    }
    /* Out-of-ID-order duplicate insertion must still match lowest ascending ID */
    ASSERT_EQ(NMO_OK, nmo_world_add(world, first + 150u, NMO_CID_3DENTITY, "DupKey"));
    ASSERT_EQ(NMO_OK, nmo_world_add(world, first + 140u, NMO_CID_GROUP, "DupKey"));
    ASSERT_EQ(first + 140u, nmo_world_named(world, "DupKey", 0, NULL, NULL));
    ASSERT_EQ(first + 150u, nmo_world_named(world, "DupKey", NMO_CID_3DENTITY, NULL, NULL));
    ASSERT_EQ(first + 77u, nmo_world_named(world, "Obj_77", 0, NULL, NULL));

#ifdef NMO_HAS_CHECKPOINTS
    nmo_region_image_t *snap = nmo_region_image_create(region);
    ASSERT_NOT_NULL(snap);
#endif
    ASSERT_EQ(NMO_OK, nmo_world_set_hidden(world, first + 140u, true));
    ASSERT_EQ(first + 150u, nmo_world_named(world, "DupKey", 0, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_world_remove(world, first + 140u));
    ASSERT_EQ(NMO_OK, nmo_world_set_name(world, first + 150u, "DupMoved"));
    ASSERT_EQ(0u, nmo_world_named(world, "DupKey", 0, NULL, NULL));
    ASSERT_EQ(first + 150u, nmo_world_named(world, "DupMoved", 0, NULL, NULL));

#ifdef NMO_HAS_CHECKPOINTS
    ASSERT_EQ(NMO_OK, nmo_memory_region_restore(region, snap));
    ASSERT_EQ(first + 140u, nmo_world_named(world, "DupKey", 0, NULL, NULL));
    ASSERT_EQ(0u, nmo_world_named(world, "DupMoved", 0, NULL, NULL));
    nmo_region_image_destroy(snap);
#endif

    nmo_world_destroy(world);
#ifdef NMO_HAS_CHECKPOINTS
    nmo_memory_region_destroy(region);
#endif
    nmo_context_release(ctx);
}

TEST(world_storage, reclaims_runtime_rows_index_pages_and_sparse_pages)
{
    nmo_context_t *ctx = NULL;
    counted_t heap = {.heap = nmo_allocator_default()};
    nmo_allocator_t alloc = nmo_allocator_custom(counted_alloc, counted_free, &heap);
    nmo_world_t *world = open_world(&ctx, &alloc);
    ASSERT_NOT_NULL(world);

    nmo_component_id_t tag_cid = 0;
    const nmo_component_desc_t tag_desc = {
        .kind = NMO_COMPONENT_SPARSE,
        .size = sizeof(uint64_t),
        .align = _Alignof(uint64_t),
    };
    ASSERT_EQ(NMO_OK, nmo_world_register_component(world, &tag_desc, &tag_cid));

    /* Reserve IDs spanning multiple 4096-ID index pages. */
    nmo_object_id_t first = 0;
    ASSERT_EQ(NMO_OK, nmo_world_reserve(world, 9000u, &first));
    ASSERT_LE(first, 100u);
    for (nmo_object_id_t id = first; id < 8500u; id++) {
        ASSERT_EQ(NMO_OK, nmo_world_add(world, id, NMO_CID_3DENTITY, NULL));
        if (id >= 4096u && id < 8192u) {
            uint64_t *tag = nmo_world_sparse_ensure(world, id, tag_cid);
            ASSERT_NOT_NULL(tag);
            *tag = (uint64_t)id * 3u;
        }
    }
    uint64_t *keep_low = nmo_world_sparse_ensure(world, first, tag_cid);
    uint64_t *keep_high = nmo_world_sparse_ensure(world, 8499u, tag_cid);
    ASSERT_NOT_NULL(keep_low);
    ASSERT_NOT_NULL(keep_high);
    *keep_low = 111u;
    *keep_high = 222u;

    long peak_live = heap.live;
    uint32_t v0 = nmo_world_layout_version(world);

    nmo_world_row_t row;
    ASSERT_TRUE(nmo_world_resolve(world, 8499u, &row));
    nmo_3dentity_state_t *state = nmo_world_row_get(&row, NMO_CID_3DENTITY);
    ASSERT_NOT_NULL(state);

    /* Page 1 can be freed immediately. Even below half occupancy the remaining
       rows and their columns must stay put until the next addition. */
    for (nmo_object_id_t id = 4096u; id < 8192u; id++) {
        ASSERT_EQ(NMO_OK, nmo_world_remove(world, id));
    }
    for (nmo_object_id_t id = first + 100u; id < first + 600u; id++) {
        ASSERT_EQ(NMO_OK, nmo_world_remove(world, id));
    }
    ASSERT_LT(heap.live, peak_live);
    ASSERT_EQ(v0, nmo_world_layout_version(world));
    ASSERT_TRUE(state == nmo_world_get(world, 8499u, NMO_CID_3DENTITY));
    ASSERT_TRUE(state == nmo_world_row_get(&row, NMO_CID_3DENTITY));
    state->world_matrix[12] = 42.0f;
    ASSERT_EQ(NMO_ERR_ALREADY_EXISTS, nmo_world_add(world, 4096u, NMO_CID_3DENTITY, NULL));
    ASSERT_EQ(NMO_ERR_ALREADY_EXISTS, nmo_world_add(world, 8191u, NMO_CID_3DENTITY, NULL));

    /* Surviving rows before and after page 1 keep intact sparse values and queries. */
    ASSERT_EQ(111u, *(const uint64_t *)nmo_world_get(world, first, tag_cid));
    ASSERT_EQ(222u, *(const uint64_t *)nmo_world_get(world, 8499u, tag_cid));
    nmo_world_iter_t it;
    uint32_t seen = 0;
    nmo_world_query_begin(world, &(nmo_world_query_desc_t){.class_id = NMO_CID_3DENTITY}, &it);
    while (nmo_world_query_next(&it)) seen += it.count;
    ASSERT_EQ((4096u - first - 500u) + (8500u - 8192u), seen);
    ASSERT_EQ(NMO_OK, nmo_world_add(world, 8500u, NMO_CID_3DENTITY, NULL));
    ASSERT_GT(nmo_world_layout_version(world), v0);
    state = nmo_world_get_mut(world, 8499u, NMO_CID_3DENTITY);
    ASSERT_NOT_NULL(state);
    ASSERT_EQ(42.0f, state->world_matrix[12]);

    nmo_world_destroy(world);
    ASSERT_EQ(0, heap.live);
    nmo_context_release(ctx);
}

TEST(world_storage, reclaims_detached_cow_buffers_on_remove)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    loaded_doc_t d = {0};
    ASSERT_TRUE(open_doc(&d, NMO_TEST_DATA_FILE("Ballance/base.cmo")));
    counted_t heap = {.heap = nmo_allocator_default()};
    nmo_allocator_t alloc = nmo_allocator_custom(counted_alloc, counted_free, &heap);
    nmo_world_t *world = world_for(&d, &alloc);
    ASSERT_NOT_NULL(world);

    nmo_world_load_desc_t desc = {.repository = d.repo, .first = 1, .last = d.highest};
    nmo_object_id_t first = 0;
    ASSERT_EQ(NMO_OK, nmo_world_load(world, &desc, &first));

    const nmo_object_t *mesh = first_mesh(&d);
    ASSERT_NOT_NULL(mesh);
    nmo_object_id_t mesh_id = mesh->id + first - 1u;
    const nmo_type_registry_t *types = nmo_context_get_type_registry(d.ctx);
    uint16_t vertices = field_index(types, NMO_CID_MESH, "vertices");
    ASSERT_NE(UINT16_MAX, vertices);

    long before_cow = heap.live;
    uint8_t *written = nmo_world_buffer_mut(world, mesh_id, NMO_CID_MESH, vertices);
    ASSERT_NOT_NULL(written);
    written[0] ^= 0x55u;
    long after_cow = heap.live;
    ASSERT_GT(after_cow, before_cow);

    ASSERT_EQ(NMO_OK, nmo_world_remove(world, mesh_id));
    ASSERT_LE(heap.live, before_cow + 1);

    nmo_world_destroy(world);
    ASSERT_EQ(0, heap.live);
    close_doc(&d);
}

static nmo_status_t dummy_serialize(const void *obj, struct nmo_chunk *chunk,
                                    const nmo_type_descriptor_t *desc, void *ctx)
{
    (void)obj; (void)chunk; (void)desc; (void)ctx;
    return NMO_OK;
}

static nmo_status_t dummy_deserialize(void *obj, struct nmo_chunk *chunk,
                                      const nmo_type_descriptor_t *desc, void *ctx)
{
    (void)obj; (void)chunk; (void)desc; (void)ctx;
    return NMO_OK;
}

TEST(world_storage, widened_abi_supports_high_classes_512plus_components_and_many_columns)
{
    static const nmo_type_vtable_t noop_vtable = {
        .serialize = dummy_serialize,
        .deserialize = dummy_deserialize,
    };
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){.data_dir = NMO_TEST_DATA_DIR});
    ASSERT_NOT_NULL(ctx);
    nmo_type_registry_t *types = (nmo_type_registry_t *)nmo_context_get_type_registry(ctx);
    const nmo_type_descriptor_t *entity_type = nmo_type_query_find_by_class_id(types, NMO_CID_3DENTITY);
    ASSERT_NOT_NULL(entity_type);

    nmo_type_descriptor_t custom_low = {
        .guid = NMO_GUID(0x70010001u, 0x00010001u),
        .id = NMO_TYPE_ID_INVALID,
        .class_id = 210u,
        .category = entity_type->category,
        .name = "CustomLow210",
        .base_type = entity_type->guid,
        .base_type_id = NMO_TYPE_ID_INVALID,
        .size = entity_type->size,
        .alignment = entity_type->alignment,
        .vtable = &noop_vtable,
        .specialized_index = NMO_SPECIALIZED_INDEX_INVALID,
        .valid = true,
    };
    nmo_type_descriptor_t custom_high = {
        .guid = NMO_GUID(0x70010002u, 0x00010002u),
        .id = NMO_TYPE_ID_INVALID,
        .class_id = 300u,
        .category = entity_type->category,
        .name = "CustomHigh300",
        .base_type = entity_type->guid,
        .base_type_id = NMO_TYPE_ID_INVALID,
        .size = entity_type->size,
        .alignment = entity_type->alignment,
        .vtable = &noop_vtable,
        .specialized_index = NMO_SPECIALIZED_INDEX_INVALID,
        .valid = true,
    };
    ASSERT_EQ(NMO_OK, nmo_type_registry_begin_update(types));
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(types, &custom_low));
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(types, &custom_high));
    ASSERT_EQ(NMO_OK, nmo_type_registry_finalize(types));

    nmo_world_t *world = NULL;
    ASSERT_EQ(NMO_OK, nmo_world_create(&(nmo_world_desc_t){.allocator = &g_heap, .types = types},
                                       &world));
    ASSERT_NOT_NULL(world);

    nmo_class_id_t carriers[] = {NMO_CID_3DENTITY};
    nmo_component_desc_t col_desc = {
        .kind = NMO_COMPONENT_COLUMN, .size = 8u, .align = 8u,
        .classes = carriers, .class_count = 1u,
    };
    nmo_component_desc_t sparse_desc = {.kind = NMO_COMPONENT_SPARSE, .size = 8u, .align = 8u};
    nmo_component_id_t dense_cols[20] = {0};
    for (int i = 0; i < 20; i++) {
        ASSERT_EQ(NMO_OK, nmo_world_register_component(world, &col_desc, &dense_cols[i]));
    }
    nmo_component_id_t sparse_last = 0;
    for (int i = 0; i < 505; i++) {
        ASSERT_EQ(NMO_OK, nmo_world_register_component(world, &sparse_desc, &sparse_last));
    }
    ASSERT_EQ(NMO_WORLD_REGISTERED_COMPONENT_BIT | 524u, sparse_last);

    nmo_object_id_t first = 0;
    ASSERT_EQ(NMO_OK, nmo_world_reserve(world, 4u, &first));
    ASSERT_EQ(NMO_OK, nmo_world_add(world, first, 210u, "LowObj"));
    ASSERT_EQ(NMO_OK, nmo_world_add(world, first + 1u, 300u, "HighObj"));

    nmo_world_row_t row;
    ASSERT_TRUE(nmo_world_resolve(world, first + 1u, &row));
    ASSERT_EQ(300u, row.class_id);
    ASSERT_NOT_NULL(nmo_world_row_get(&row, NMO_CID_3DENTITY));
    ASSERT_NOT_NULL(nmo_world_row_get(&row, 300u));
    ASSERT_NULL(nmo_world_row_get(&row, 210u));

    uint64_t *d0 = nmo_world_row_get(&row, dense_cols[0]);
    uint64_t *d19 = nmo_world_row_get(&row, dense_cols[19]);
    ASSERT_TRUE(d0 != NULL && d19 != NULL && d0 != d19);
    *d19 = 999u;
    ASSERT_EQ(999u, *(const uint64_t *)nmo_world_get(world, first + 1u, dense_cols[19]));

    uint64_t *sp = nmo_world_sparse_ensure(world, first + 1u, sparse_last);
    ASSERT_NOT_NULL(sp);
    *sp = 777u;
    ASSERT_EQ(777u, *(const uint64_t *)nmo_world_get(world, first + 1u, sparse_last));

    nmo_world_destroy(world);
    nmo_context_release(ctx);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(world_storage, widened_abi_supports_high_classes_512plus_components_and_many_columns);
    REGISTER_TEST(world_storage, reclaims_runtime_rows_index_pages_and_sparse_pages);
    REGISTER_TEST(world_storage, reclaims_detached_cow_buffers_on_remove);
    REGISTER_TEST(world_storage, name_index_handles_rehash_duplicates_hide_remove_and_restore);
    g_heap = nmo_allocator_default();
    REGISTER_TEST(world_storage, ids_stay_in_order_across_windows);
    REGISTER_TEST(world_storage, walks_follow_class_and_engine_order);
    REGISTER_TEST(world_storage, segments_grow_and_keep_rows_in_order);
    REGISTER_TEST(world_storage, chunk_only_objects_keep_a_record);
    REGISTER_TEST(world_storage, registered_components_run_their_hooks);
    REGISTER_TEST(world_storage, sparse_components_keep_their_alignment);
    REGISTER_TEST(world_storage, hooks_cannot_change_the_structure);
    REGISTER_TEST(world_storage, failed_adds_leave_nothing_behind);
    REGISTER_TEST(world_storage, column_components_grow_past_fifteen);
    REGISTER_TEST(world_storage, records_and_references);
    REGISTER_TEST(world_storage, stored_ids_are_world_ids);
    REGISTER_TEST(world_storage, arrays_go_in_the_worlds_arena);
    REGISTER_TEST(world_storage, names_are_found_in_id_order);
    REGISTER_TEST(world_storage, a_hidden_object_is_out_of_sight_until_shown);
    REGISTER_TEST(world_storage, refused_calls_change_nothing);
    REGISTER_TEST(world_storage, create_needs_an_allocator_and_types);
    REGISTER_TEST(world_storage, a_load_copies_records_states_and_references);
    REGISTER_TEST(world_storage, a_state_copies_from_another_row_with_its_references_mapped);
    REGISTER_TEST(world_storage, copied_states_allocate_from_the_world_and_free_it);
    REGISTER_TEST(world_storage, a_load_fills_a_window_reserved_before);
    REGISTER_TEST(world_storage, a_failed_load_takes_its_objects_back);
    REGISTER_TEST(world_storage, a_loaded_name_is_borrowed_until_a_rename);
    REGISTER_TEST(world_storage, a_class_can_keep_no_state);
    REGISTER_TEST(world_storage, only_loaded_rows_leave_their_states);
    REGISTER_TEST(world_storage, a_borrowed_array_is_copied_before_its_first_write);
    REGISTER_TEST(world_storage, a_script_model_from_the_world_is_the_documents);
#ifdef NMO_HAS_CHECKPOINTS
    REGISTER_TEST(world_storage, region_restore_brings_back_the_world_and_its_future);
    REGISTER_TEST(world_storage, a_loaded_world_restores_with_its_region);
    REGISTER_TEST(world_storage, a_borrowed_array_written_after_a_checkpoint_comes_back);
#endif
TEST_MAIN_END()
