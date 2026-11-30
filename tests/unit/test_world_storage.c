/*
 * The world's own storage (nmo_world_create): IDs in order across windows,
 * class and engine order walks, segment growth, chunk-only objects,
 * registered components with their hooks, refused calls, and a region
 * checkpoint of the whole world.
 */
#include "test_framework.h"
#include "nmo.h"
#include "engine/nmo_world.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "type/nmo_type_query.h"
#ifdef NMO_HAS_CHECKPOINTS
#include "region/nmo_memory_region.h"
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
        for (uint32_t i = 0; i < it.count && out.count < 256; i++) out.ids[out.count++] = it.ids[i];
    }
    return out;
}

static void add_all(nmo_world_t *world, nmo_class_id_t cid, const nmo_object_id_t *ids, size_t n,
                    nmo_status_t *status)
{
    *status = NMO_OK;
    for (size_t i = 0; i < n && *status == NMO_OK; i++) *status = nmo_world_add(world, ids[i], cid, NULL);
}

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
    nmo_status_t status;
    add_all(world, NMO_CID_3DENTITY, (nmo_object_id_t[]){15, 12, 20}, 3, &status);
    ASSERT_EQ(NMO_OK, status);
    add_all(world, NMO_CID_3DENTITY, (nmo_object_id_t[]){7, 3, 10, 1}, 4, &status);
    ASSERT_EQ(NMO_OK, status);
    static const nmo_object_id_t expected[] = {1, 3, 7, 10, 12, 15, 20};
    walk_t w = walk(world, (nmo_world_query_desc_t){.class_id = NMO_CID_3DENTITY});
    ASSERT_EQ((size_t)7, w.count);
    ASSERT_EQ((size_t)2, w.ranges); /* one run per window */
    ASSERT_MEM_EQ(expected, w.ids, sizeof(expected));
    w = walk(world, (nmo_world_query_desc_t){.order = NMO_WORLD_ORDER_ENGINE});
    ASSERT_EQ((size_t)7, w.count);
    ASSERT_MEM_EQ(expected, w.ids, sizeof(expected));
    /* A window still takes IDs after a later one */
    ASSERT_EQ(NMO_OK, nmo_world_add(world, 5, NMO_CID_3DENTITY, "five"));
    w = walk(world, (nmo_world_query_desc_t){.class_id = NMO_CID_3DENTITY, .first_id = 4, .last_id = 12});
    ASSERT_EQ((size_t)4, w.count);
    ASSERT_MEM_EQ(((nmo_object_id_t[]){5, 7, 10, 12}), w.ids, 4 * sizeof(nmo_object_id_t));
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
    nmo_status_t status;
    add_all(world, NMO_CID_3DOBJECT, (nmo_object_id_t[]){7, 1, 4}, 3, &status);
    ASSERT_EQ(NMO_OK, status);
    add_all(world, NMO_CID_CAMERA, (nmo_object_id_t[]){5, 2}, 2, &status);
    ASSERT_EQ(NMO_OK, status);
    add_all(world, NMO_CID_3DENTITY, (nmo_object_id_t[]){8, 3}, 2, &status);
    ASSERT_EQ(NMO_OK, status);
    ASSERT_EQ(NMO_OK, nmo_world_add(world, 6, NMO_CID_GROUP, NULL));

    /* Class order: 3D entity (33), camera (34), 3D object (41), each in ID order */
    walk_t w = walk(world, (nmo_world_query_desc_t){.class_id = NMO_CID_3DENTITY, .derived = true});
    ASSERT_EQ((size_t)7, w.count);
    ASSERT_MEM_EQ(((nmo_object_id_t[]){3, 8, 2, 5, 1, 4, 7}), w.ids, 7 * sizeof(nmo_object_id_t));
    ASSERT_EQ((size_t)3, w.ranges);
    /* Engine order: the same objects by ID */
    w = walk(world, (nmo_world_query_desc_t){
        .class_id = NMO_CID_3DENTITY, .derived = true, .order = NMO_WORLD_ORDER_ENGINE});
    ASSERT_EQ((size_t)7, w.count);
    ASSERT_MEM_EQ(((nmo_object_id_t[]){1, 2, 3, 4, 5, 7, 8}), w.ids, 7 * sizeof(nmo_object_id_t));
    /* Every class: group (23) first in class order; all by ID in engine order */
    w = walk(world, (nmo_world_query_desc_t){0});
    ASSERT_EQ((size_t)8, w.count);
    ASSERT_EQ(6u, w.ids[0]);
    w = walk(world, (nmo_world_query_desc_t){.order = NMO_WORLD_ORDER_ENGINE, .first_id = 3, .last_id = 6});
    ASSERT_MEM_EQ(((nmo_object_id_t[]){3, 4, 5, 6}), w.ids, 4 * sizeof(nmo_object_id_t));
    ASSERT_EQ((size_t)4, w.count);
    /* One class, exact, either order */
    w = walk(world, (nmo_world_query_desc_t){.class_id = NMO_CID_CAMERA, .order = NMO_WORLD_ORDER_ENGINE});
    ASSERT_MEM_EQ(((nmo_object_id_t[]){2, 5}), w.ids, 2 * sizeof(nmo_object_id_t));
    ASSERT_EQ((size_t)2, w.count);
    /* A walk's rows read the objects it names */
    nmo_world_iter_t it;
    nmo_world_query_begin(world, &(nmo_world_query_desc_t){.class_id = NMO_CID_3DENTITY, .derived = true}, &it);
    for (nmo_object_id_t id = 1; id <= 8; id++) mark(world, id);
    size_t seen = 0;
    while (nmo_world_query_next(&it)) {
        for (uint32_t i = 0; i < it.count; i++, seen++) {
            nmo_world_row_t row = nmo_world_iter_row(&it, i);
            const uint32_t *state = nmo_world_row_get(&row, NMO_CID_3DENTITY);
            ASSERT_NOT_NULL(state);
            ASSERT_EQ(it.ids[i], *state ^ 0xA5A5A5A5u);
            ASSERT_NOT_NULL(nmo_world_row_get(&row, NMO_CID_BEOBJECT));
            ASSERT_EQ(row.class_id == NMO_CID_3DOBJECT, nmo_world_row_get(&row, NMO_CID_3DOBJECT) != NULL);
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
    w = walk(world, (nmo_world_query_desc_t){.class_id = NMO_CID_3DENTITY, .first_id = 45, .last_id = 130});
    ASSERT_EQ((size_t)83, w.count);
    ASSERT_EQ((size_t)3, w.ranges);
    ASSERT_EQ(45u, w.ids[0]);
    ASSERT_EQ(130u, w.ids[82]);
    w = walk(world, (nmo_world_query_desc_t){.order = NMO_WORLD_ORDER_ENGINE, .first_id = 45, .last_id = 130});
    ASSERT_EQ((size_t)83, w.count);
    ASSERT_EQ((size_t)3, w.ranges);
    /* Back again, in its old row and zeroed; a removed ID may change class */
    ASSERT_EQ(NMO_OK, nmo_world_add(world, 50, NMO_CID_3DENTITY, NULL));
    ASSERT_EQ(0u, *(const uint32_t *)nmo_world_get(world, 50, NMO_CID_3DENTITY));
    ASSERT_EQ(NMO_OK, nmo_world_add(world, 51, NMO_CID_3DOBJECT, NULL));
    ASSERT_EQ(NMO_CID_3DOBJECT, nmo_world_class(world, 51));
    w = walk(world, (nmo_world_query_desc_t){.class_id = NMO_CID_3DENTITY});
    ASSERT_EQ((size_t)198, w.count);
    w = walk(world, (nmo_world_query_desc_t){.class_id = NMO_CID_3DENTITY, .derived = true,
                                             .order = NMO_WORLD_ORDER_ENGINE});
    ASSERT_EQ((size_t)199, w.count);
    for (size_t i = 1; i < w.count; i++) ASSERT_LT(w.ids[i - 1], w.ids[i]);
    for (nmo_object_id_t id = 52; id <= 200; id++) {
        if (id != 120) ASSERT_EQ(id, marked(world, id));
    }
    nmo_world_destroy(world);
    nmo_context_release(ctx);
}

TEST(world_storage, chunk_only_objects_keep_a_record)
{
    nmo_context_t *ctx = NULL;
    nmo_world_t *world = open_world(&ctx, &g_heap);
    ASSERT_NOT_NULL(world);
    ASSERT_NULL(nmo_type_query_find_by_class_id(nmo_context_get_type_registry(ctx), CHUNK_ONLY_CLASS));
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
    ASSERT_EQ((size_t)1, w.count);
    ASSERT_EQ(2u, w.ids[0]);
    w = walk(world, (nmo_world_query_desc_t){.order = NMO_WORLD_ORDER_ENGINE});
    ASSERT_EQ((size_t)2, w.count);
    ASSERT_EQ(2u, w.ids[0]);
    w = walk(world, (nmo_world_query_desc_t){0});
    ASSERT_EQ((size_t)2, w.count);
    ASSERT_EQ(3u, w.ids[0]); /* classes in ascending ID: 33 before 300 */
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
    ASSERT_EQ(NMO_OK, nmo_world_register_component(world, &(nmo_component_desc_t){
        .name = "velocity", .kind = NMO_COMPONENT_COLUMN, .size = 12, .align = 4,
        .classes = carriers, .class_count = 1,
        .hooks = {.user = &column_log, .add = on_add, .remove = on_remove}}, &column));
    ASSERT_EQ(NMO_OK, nmo_world_register_component(world, &(nmo_component_desc_t){
        .name = "tag", .kind = NMO_COMPONENT_SPARSE, .size = 24, .align = 8,
        .hooks = {.user = &sparse_log, .add = on_add, .remove = on_remove}}, &sparse));
    ASSERT_EQ((nmo_component_id_t)NMO_WORLD_CLASS_LIMIT, column);
    ASSERT_EQ((nmo_component_id_t)(NMO_WORLD_CLASS_LIMIT + 1), sparse);
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_world_register_component(world, &(nmo_component_desc_t){
        .kind = NMO_COMPONENT_COLUMN, .size = 4}, &column));

    nmo_object_id_t first = 0;
    ASSERT_EQ(NMO_OK, nmo_world_reserve(world, 8, &first));
    ASSERT_EQ(NMO_OK, nmo_world_add(world, 1, NMO_CID_3DOBJECT, NULL));
    ASSERT_EQ(NMO_OK, nmo_world_add(world, 2, NMO_CID_GROUP, NULL));
    ASSERT_EQ(NMO_OK, nmo_world_add(world, 3, NMO_CID_3DENTITY, NULL));
    ASSERT_EQ(2, column_log.added); /* subclasses carry it, a group does not */
    ASSERT_EQ(0, column_log.last_value);
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_world_register_component(world, &(nmo_component_desc_t){
        .kind = NMO_COMPONENT_SPARSE, .size = 4}, &sparse));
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
    ASSERT_EQ(NMO_OK, nmo_world_remove(world, 1));
    ASSERT_EQ(0u, nmo_world_ref(world, 0, &to_one));
    nmo_world_destroy(world);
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
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_world_add(world, 3, 0, NULL));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_world_remove(world, 3));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_world_remove(world, 0));
    ASSERT_EQ(NMO_CID_3DENTITY, nmo_world_class(world, 2));
    ASSERT_STR_EQ("two", nmo_world_name(world, 2));
    ASSERT_EQ(2u, marked(world, 2));
    walk_t w = walk(world, (nmo_world_query_desc_t){.order = NMO_WORLD_ORDER_ENGINE});
    ASSERT_EQ((size_t)1, w.count);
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
    nmo_world_query_begin(world, &(nmo_world_query_desc_t){.order = NMO_WORLD_ORDER_ENGINE}, &it);
    while (nmo_world_query_next(&it)) {
        nmo_object_id_t id = it.ids[0];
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
    return d;
}

TEST(world_storage, region_restore_brings_back_the_world_and_its_future)
{
    nmo_memory_region_t *region = nmo_memory_region_create(8u * 1024u * 1024u);
    ASSERT_NOT_NULL(region);
    nmo_context_t *ctx = NULL;
    nmo_world_t *world = open_world(&ctx, nmo_memory_region_get_allocator(region));
    ASSERT_NOT_NULL(world);
    nmo_component_id_t sparse = 0;
    ASSERT_EQ(NMO_OK, nmo_world_register_component(world, &(nmo_component_desc_t){
        .name = "tag", .kind = NMO_COMPONENT_SPARSE, .size = 16, .align = 8}, &sparse));
    nmo_object_id_t first = 0;
    ASSERT_EQ(NMO_OK, nmo_world_reserve(world, 64, &first));
    for (nmo_object_id_t id = 1; id <= 40; id += 3) {
        ASSERT_EQ(NMO_OK, nmo_world_add(world, id, id % 2 ? NMO_CID_3DENTITY : NMO_CID_3DOBJECT, "obj"));
        mark(world, id);
    }
    ASSERT_EQ(NMO_OK, nmo_world_add(world, 2, CHUNK_ONLY_CLASS, "chunk"));
    memset(nmo_world_sparse_ensure(world, 4, sparse), 0x44, 16);
    dump_t before = dump_world(world, sparse);
    size_t used = nmo_memory_region_used(region);
    nmo_region_image_t *image = nmo_region_image_create(region);
    ASSERT_NOT_NULL(image);

    /* A branch: new windows and tables, growth, removals, renames and writes */
    nmo_object_id_t branch = 0;
    ASSERT_EQ(NMO_OK, nmo_world_reserve(world, 500, &branch));
    ASSERT_EQ(65u, branch);
    for (nmo_object_id_t id = branch + 499; id >= branch; id--) {
        ASSERT_EQ(NMO_OK, nmo_world_add(world, id, id % 3 ? NMO_CID_CAMERA : NMO_CID_GROUP, "branch"));
    }
    for (nmo_object_id_t id = 3; id <= 40; id += 3) ASSERT_EQ(NMO_OK, nmo_world_add(world, id, NMO_CID_3DENTITY, NULL));
    ASSERT_EQ(NMO_OK, nmo_world_remove(world, 4));
    ASSERT_EQ(NMO_OK, nmo_world_set_name(world, 1, "renamed in the branch"));
    ASSERT_EQ(NMO_OK, nmo_world_set_flags(world, 2, 7u));
    mark(world, 3);
    *(uint32_t *)nmo_world_get_mut(world, 7, NMO_CID_3DENTITY) = 0;
    memset(nmo_world_sparse_ensure(world, 10, sparse), 0x10, 16);
    dump_t branched = dump_world(world, sparse);
    ASSERT_TRUE(branched.size != before.size || memcmp(branched.bytes, before.bytes, before.size) != 0);

    ASSERT_EQ(NMO_OK, nmo_memory_region_restore(region, image));
    ASSERT_EQ(used, nmo_memory_region_used(region));
    dump_t after = dump_world(world, sparse);
    ASSERT_EQ(before.size, after.size);
    ASSERT_MEM_EQ(before.bytes, after.bytes, before.size);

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
#endif

TEST_MAIN_BEGIN()
    g_heap = nmo_allocator_default();
    REGISTER_TEST(world_storage, ids_stay_in_order_across_windows);
    REGISTER_TEST(world_storage, walks_follow_class_and_engine_order);
    REGISTER_TEST(world_storage, segments_grow_and_keep_rows_in_order);
    REGISTER_TEST(world_storage, chunk_only_objects_keep_a_record);
    REGISTER_TEST(world_storage, registered_components_run_their_hooks);
    REGISTER_TEST(world_storage, records_and_references);
    REGISTER_TEST(world_storage, refused_calls_change_nothing);
    REGISTER_TEST(world_storage, create_needs_an_allocator_and_types);
#ifdef NMO_HAS_CHECKPOINTS
    REGISTER_TEST(world_storage, region_restore_brings_back_the_world_and_its_future);
#endif
TEST_MAIN_END()
