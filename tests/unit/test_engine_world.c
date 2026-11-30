/*
 * The world over the engine's documents, which an engine runs on under
 * NMO_ENGINE_CHECK_WORLD (without it, on its own storage), answers as the
 * functions it replaces: eng_find_object, eng_object_typed_state and
 * eng_objects_of_class.
 */
#include "test_framework.h"
#include "nmo.h"
#include "engine/nmo_engine.h"
#include "engine/nmo_world.h"
#include "type/nmo_type_query.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "../../src/engine/engine_internal.h"

#include <stdio.h>
#include <stdlib.h>

typedef struct world_fixture {
    nmo_context_t *ctx;
    nmo_document_t *document;
    nmo_engine_t *engine;
    nmo_world_t *world;
} world_fixture_t;

/* An engine that runs on its documents */
static nmo_engine_options_t on_documents(void)
{
    nmo_engine_options_t options = nmo_engine_options_default();
    options.checks = NMO_ENGINE_CHECK_WORLD;
    return options;
}

/* An engine over base.cmo, on its documents (`options` NULL) or as `options` say */
static bool engine_fixture_open_with(world_fixture_t *f, const nmo_engine_options_t *options)
{
    nmo_engine_options_t documents = on_documents();
    f->ctx = nmo_context_create(&(nmo_context_desc_t){.data_dir = NMO_TEST_DATA_DIR});
    if (f->ctx == NULL ||
        nmo_document_load_file(f->ctx, NMO_TEST_DATA_FILE("Ballance/base.cmo"), NULL, NULL,
                               &f->document) != NMO_OK ||
        nmo_engine_create(f->document, options != NULL ? options : &documents, &f->engine) != NMO_OK) {
        return false;
    }
    f->world = nmo_engine_world(f->engine);
    return f->world != NULL;
}

static bool world_fixture_open(world_fixture_t *f)
{
    return engine_fixture_open_with(f, NULL);
}

static void world_fixture_close(world_fixture_t *f)
{
    nmo_engine_destroy(f->engine);
    nmo_document_release(f->document);
    nmo_context_release(f->ctx);
}

static bool class_registered(const nmo_type_registry_t *types, nmo_class_id_t cid)
{
    const nmo_type_descriptor_t *type = nmo_type_query_find_by_class_id(types, cid);
    return type != NULL && type->class_id == cid;
}

/* The IDs a query walks, in order; the caller frees them */
static size_t walk(const nmo_world_t *world, nmo_world_query_desc_t desc, nmo_object_id_t **out)
{
    size_t count = 0, capacity = 0;
    nmo_object_id_t *ids = NULL;
    nmo_world_iter_t it;
    nmo_world_query_begin(world, &desc, &it);
    while (nmo_world_query_next(&it)) {
        for (uint32_t i = 0; i < it.count; i++) {
            if (count == capacity) {
                size_t grown = capacity ? capacity * 2 : 64;
                nmo_object_id_t *bigger = realloc(ids, grown * sizeof(*ids));
                if (bigger == NULL) {
                    free(ids);
                    *out = NULL;
                    return 0;
                }
                ids = bigger;
                capacity = grown;
            }
            ids[count++] = it.ids[i];
        }
    }
    *out = ids;
    return count;
}

TEST(engine_world, exact_class_walks_match_objects_of_class)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    world_fixture_t f = {0};
    ASSERT_TRUE(world_fixture_open(&f));
    size_t total = 0;
    for (nmo_class_id_t cid = 1; cid < NMO_WORLD_COMPONENT_MAX; cid++) {
        nmo_object_id_t *expected = NULL, *walked = NULL;
        size_t n = eng_objects_of_class(f.engine, (uint32_t)cid, &expected);
        size_t m = walk(f.world, (nmo_world_query_desc_t){.class_id = cid}, &walked);
        ASSERT_EQ(n, m);
        for (size_t i = 0; i < n; i++) ASSERT_EQ(expected[i], walked[i]);
        total += n;
        free(expected);
        free(walked);
    }
    ASSERT_GT(total, (size_t)1000);
    world_fixture_close(&f);
}

TEST(engine_world, derived_class_walk_concatenates_classes_in_order)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    world_fixture_t f = {0};
    ASSERT_TRUE(world_fixture_open(&f));
    const nmo_type_registry_t *types = f.engine->types;
    nmo_object_id_t *walked = NULL;
    nmo_world_query_desc_t entities = {.class_id = NMO_CID_3DENTITY, .derived = true};
    size_t m = walk(f.world, entities, &walked);
    size_t at = 0;
    for (nmo_class_id_t cid = 1; cid < NMO_WORLD_COMPONENT_MAX; cid++) {
        if (!class_registered(types, cid) ||
            !nmo_type_registry_is_class_derived_from(types, cid, NMO_CID_3DENTITY)) {
            continue;
        }
        nmo_object_id_t *expected = NULL;
        size_t n = eng_objects_of_class(f.engine, (uint32_t)cid, &expected);
        for (size_t i = 0; i < n; i++) {
            ASSERT_LT(at, m);
            ASSERT_EQ(expected[i], walked[at++]);
        }
        free(expected);
    }
    ASSERT_EQ(at, m);
    ASSERT_GT(m, (size_t)0);
    free(walked);
    world_fixture_close(&f);
}

TEST(engine_world, records_and_layers_match_object_lookups)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    world_fixture_t f = {0};
    ASSERT_TRUE(world_fixture_open(&f));
    const nmo_type_registry_t *types = f.engine->types;
    nmo_object_id_t *ids = NULL;
    size_t n = walk(f.world,
                    (nmo_world_query_desc_t){.class_id = NMO_CID_OBJECT, .derived = true,
                                             .order = NMO_WORLD_ORDER_ENGINE},
                    &ids);
    ASSERT_GT(n, (size_t)1000);
    size_t layers = 0;
    for (size_t i = 0; i < n; i++) {
        nmo_object_id_t id = ids[i];
        const nmo_object_t *object = eng_find_object(f.engine, id);
        ASSERT_NOT_NULL(object);
        ASSERT_TRUE(nmo_world_has(f.world, id));
        ASSERT_EQ(nmo_object_get_class_id(object), nmo_world_class(f.world, id));
        ASSERT_EQ(nmo_object_get_flags(object), nmo_world_flags(f.world, id));
        ASSERT_TRUE(nmo_object_get_name(object) == nmo_world_name(f.world, id));
        nmo_world_row_t row;
        ASSERT_TRUE(nmo_world_resolve(f.world, id, &row));
        for (nmo_class_id_t cid = 1; cid < NMO_WORLD_COMPONENT_MAX; cid++) {
            if (!class_registered(types, cid)) continue;
            nmo_guid_t layer = nmo_type_query_find_by_class_id(types, cid)->guid;
            const void *expected = eng_object_typed_state(f.engine, id, layer);
            ASSERT_TRUE(expected == nmo_world_get(f.world, id, cid));
            ASSERT_TRUE(expected == nmo_world_row_get(&row, cid));
            ASSERT_EQ(expected != NULL, nmo_world_is_a(f.world, id, cid));
            layers += expected != NULL;
        }
    }
    ASSERT_GT(layers, n);
    ASSERT_FALSE(nmo_world_has(f.world, 0));
    ASSERT_NULL(nmo_world_get(f.world, 0, NMO_CID_OBJECT));
    free(ids);
    world_fixture_close(&f);
}

TEST(engine_world, collect_keeps_id_order_after_a_repository_swap)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    world_fixture_t f = {0};
    ASSERT_TRUE(world_fixture_open(&f));
    nmo_object_id_t made[4];
    for (int i = 0; i < 4; i++) {
        made[i] = eng_create_object(f.engine, NMO_CID_DATAARRAY, "world-order");
        ASSERT_NE(0u, made[i]);
    }
    /* Taking an object out of a repository moves its last entry into the gap, so the
       created module's repository order is no longer ID order */
    nmo_object_id_t local = 0;
    const eng_module_t *module = eng_module_of(f.engine, made[1], &local);
    ASSERT_NOT_NULL(module);
    ASSERT_NOT_NULL(module->live);
    ASSERT_EQ(NMO_OK, nmo_document_live_discard_object(module->live, local));
    nmo_object_id_t *walked = NULL;
    size_t n_walk = walk(f.world, (nmo_world_query_desc_t){.class_id = NMO_CID_DATAARRAY}, &walked);
    bool swapped = false;
    for (size_t i = 1; i < n_walk; i++) swapped = swapped || walked[i] < walked[i - 1];
    ASSERT_TRUE(swapped);
    nmo_object_id_t *expected = NULL, *collected = NULL;
    size_t n = eng_objects_of_class(f.engine, NMO_CID_DATAARRAY, &expected);
    size_t m = nmo_world_collect(f.world, &(nmo_world_query_desc_t){.class_id = NMO_CID_DATAARRAY},
                                 &collected);
    ASSERT_EQ(n, m);
    ASSERT_EQ(n_walk, m);
    for (size_t i = 0; i < n; i++) {
        ASSERT_EQ(expected[i], collected[i]);
        if (i > 0) ASSERT_LT(collected[i - 1], collected[i]);
    }
    free(walked);
    free(expected);
    free(collected);
    world_fixture_close(&f);
}

TEST(engine_world, references_match_eng_object_ref)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    world_fixture_t f = {0};
    ASSERT_TRUE(world_fixture_open(&f));
    nmo_object_id_t *ids = NULL;
    nmo_world_query_desc_t entities = {.class_id = NMO_CID_3DENTITY, .derived = true};
    size_t n = walk(f.world, entities, &ids);
    size_t resolved = 0;
    for (size_t i = 0; i < n; i++) {
        const nmo_3dentity_state_t *state = nmo_world_get(f.world, ids[i], NMO_CID_3DENTITY);
        ASSERT_NOT_NULL(state);
        const nmo_ref_t *refs[] = {&state->parent, &state->current_mesh};
        for (size_t r = 0; r < 2; r++) {
            nmo_object_id_t expected = eng_object_ref(f.engine, ids[i], refs[r]);
            ASSERT_EQ(expected, nmo_world_ref(f.world, ids[i], refs[r]));
            resolved += expected != 0;
        }
    }
    ASSERT_GT(resolved, (size_t)0);
    free(ids);
    world_fixture_close(&f);
}

/* The first object of the walk with a name */
static nmo_object_id_t named_object(nmo_engine_t *engine, int32_t file)
{
    for (int32_t i = 0; i < nmo_engine_loaded_object_count(engine, file); i++) {
        nmo_object_id_t id = nmo_engine_loaded_object(engine, file, i);
        if (nmo_world_name(nmo_engine_world(engine), id) != NULL) return id;
    }
    return 0;
}

/* A rename in a document the engine owns goes through its repository, whose name index then finds
   the object; the world and the engine read the new name */
TEST(engine_world, a_rename_reaches_the_repository_index)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    world_fixture_t f = {0};
    ASSERT_TRUE(world_fixture_open(&f));
    nmo_object_id_t id = named_object(f.engine, 0);
    ASSERT_TRUE(id != 0);
    ASSERT_EQ(NMO_OK, eng_set_object_name(f.engine, id, "Renamed by the test"));
    ASSERT_STR_EQ("Renamed by the test", nmo_world_name(f.world, id));
    ASSERT_STR_EQ("Renamed by the test", nmo_engine_object_name(f.engine, id));
    ASSERT_EQ(id, nmo_engine_object_named(f.engine, "Renamed by the test", 0));
    nmo_object_id_t local = 0;
    const eng_module_t *module = eng_module_of(f.engine, id, &local);
    const nmo_object_t *found = nmo_object_repository_find_by_name(module->repo, "Renamed by the test");
    ASSERT_NOT_NULL(found);
    ASSERT_EQ(local, nmo_object_get_id(found));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, eng_set_object_name(f.engine, 0, "None"));
    world_fixture_close(&f);
}

/* The first object of the walk going by `name` and of `class_id` (0: any), the slow way */
static nmo_object_id_t walked_named(nmo_engine_t *engine, const char *name, nmo_class_id_t class_id)
{
    nmo_world_t *world = nmo_engine_world(engine);
    nmo_world_iter_t it;
    nmo_world_query_begin(world, &(nmo_world_query_desc_t){.order = NMO_WORLD_ORDER_ENGINE}, &it);
    while (nmo_world_query_next(&it)) {
        for (uint32_t i = 0; i < it.count; i++) {
            const char *own = nmo_engine_object_name(engine, it.ids[i]);
            if (own != NULL && strcmp(own, name) == 0 &&
                (class_id == 0 || nmo_world_is_a(world, it.ids[i], class_id))) {
                return it.ids[i];
            }
        }
    }
    return 0;
}

/* A lookup by name gives what a walk over every object's name gives, the names behaviors give
   parameters included, and a walk reads each name where it is */
TEST(engine_world, a_lookup_by_name_matches_a_walk)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    world_fixture_t f = {0};
    ASSERT_TRUE(world_fixture_open(&f));
    nmo_world_iter_t it;
    size_t checked = 0;
    nmo_world_query_begin(f.world, &(nmo_world_query_desc_t){.order = NMO_WORLD_ORDER_ENGINE}, &it);
    while (nmo_world_query_next(&it) && checked < 200) {
        for (uint32_t i = 0; i < it.count; i++) {
            const char *name = nmo_world_iter_name(&it, i);
            const char *expected = nmo_world_name(f.world, it.ids[i]);
            ASSERT_TRUE(name == expected || (name != NULL && expected != NULL && strcmp(name, expected) == 0));
            if (name == NULL) continue;
            nmo_class_id_t classes[] = {0, nmo_world_class(f.world, it.ids[i]), NMO_CID_BEOBJECT};
            for (size_t c = 0; c < 3; c++) {
                ASSERT_EQ(walked_named(f.engine, name, classes[c]),
                          nmo_engine_object_named(f.engine, name, classes[c]));
            }
            checked++;
        }
    }
    ASSERT_GT(checked, (size_t)50);
    /* A parameter a behavior renamed goes by its new name only */
    eng_param_t *param = NULL;
    for (size_t i = 0; i < f.engine->params.count && param == NULL; i++) {
        const char *name = nmo_world_name(f.world, f.engine->params.data[i].id);
        if (name != NULL && name[0] != '\0' &&
            nmo_engine_object_named(f.engine, name, 0) == f.engine->params.data[i].id) {
            param = &f.engine->params.data[i];
        }
    }
    ASSERT_NOT_NULL(param);
    char saved[256];
    snprintf(saved, sizeof(saved), "%s", nmo_world_name(f.world, param->id));
    param->runtime_name = eng_storage_strdup(f.engine->region_storage, "Renamed by a behavior");
    ASSERT_EQ(param->id, nmo_engine_object_named(f.engine, "Renamed by a behavior", 0));
    ASSERT_EQ(walked_named(f.engine, saved, 0), nmo_engine_object_named(f.engine, saved, 0));
    ASSERT_NE(param->id, nmo_engine_object_named(f.engine, saved, 0));
    world_fixture_close(&f);
}

static const char *resolve_base(void *data, const char *name)
{
    (void)data;
    (void)name;
    return NMO_TEST_DATA_FILE("Ballance/base.cmo");
}

/* A stored ID is read and a reference made through the holder's window: a second load of
   base.cmo sits at an offset, and its states cannot reference the first document's objects */
TEST(engine_world, stored_ids_go_through_the_holders_window)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    world_fixture_t f = {0};
    ASSERT_TRUE(world_fixture_open(&f));
    nmo_engine_set_file_resolver(f.engine, resolve_base, NULL);
    int32_t file = -1;
    ASSERT_EQ(NMO_OK, nmo_engine_load(f.engine, "base.cmo", false, &file));
    ASSERT_TRUE(file > 0);
    const eng_module_t *first = &f.engine->modules.data[0];
    size_t checked = 0;
    for (int32_t i = 0; i < nmo_engine_loaded_object_count(f.engine, file); i++) {
        nmo_object_id_t id = nmo_engine_loaded_object(f.engine, file, i);
        const nmo_3dentity_state_t *state = nmo_world_get(f.world, id, NMO_CID_3DENTITY);
        nmo_object_id_t stored = state != NULL ? nmo_ref_runtime_id(&state->current_mesh) : 0u;
        if (stored == 0) continue;
        nmo_object_id_t mesh = nmo_world_ref_id(f.world, id, stored);
        ASSERT_NE(stored, mesh);
        ASSERT_EQ(mesh, nmo_world_ref(f.world, id, &state->current_mesh));
        nmo_ref_t ref = nmo_ref_from_id(0);
        ASSERT_TRUE(nmo_world_ref_to(f.world, id, mesh, &ref));
        ASSERT_EQ(stored, nmo_ref_runtime_id(&ref));
        /* The same mesh of the first load is another document's */
        nmo_object_id_t other = eng_module_id(first, stored);
        ASSERT_NE(other, mesh);
        ASSERT_EQ(NMO_CID_MESH, nmo_world_class(f.world, other));
        nmo_ref_t untouched = nmo_ref_from_id(77);
        ASSERT_FALSE(nmo_world_ref_to(f.world, id, other, &untouched));
        ASSERT_EQ(77u, untouched.id);
        ASSERT_TRUE(nmo_world_ref_to(f.world, id, 0, &ref));
        ASSERT_EQ(0u, nmo_ref_runtime_id(&ref));
        checked++;
    }
    ASSERT_GT(checked, (size_t)0);
    nmo_ref_t none = nmo_ref_from_id(77);
    ASSERT_EQ(0u, nmo_world_ref_id(f.world, 0, 5));
    ASSERT_FALSE(nmo_world_ref_to(f.world, 0, 0, &none));
    ASSERT_EQ(77u, none.id);
    world_fixture_close(&f);
}

#ifdef NMO_HAS_CHECKPOINTS
/* A file the module cache shares is the engine's to write only once something asks for the
   arena of one of its objects, which makes the engine's own copy; until then an in-place write
   is refused and the document stays shared */
TEST(engine_world, an_arena_makes_a_shared_document_the_engines_own)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    nmo_context_desc_t desc = {.data_dir = NMO_TEST_DATA_DIR};
    nmo_context_t *ctx = nmo_context_create(&desc), *loader = nmo_context_create(&desc);
    ASSERT_TRUE(ctx != NULL && loader != NULL);
    nmo_document_t *document = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, NMO_TEST_DATA_FILE("Ballance/base.cmo"), NULL, NULL,
                                             &document));
    nmo_engine_t *engine = NULL;
    nmo_engine_options_t options = on_documents();
    ASSERT_EQ(NMO_OK, nmo_engine_create_with_region(document, &options, 64u * 1024u * 1024u, &engine));
    nmo_engine_module_cache_t *cache = nmo_engine_module_cache_create(loader);
    ASSERT_NOT_NULL(cache);
    ASSERT_EQ(NMO_OK, nmo_engine_set_module_cache(engine, cache));
    nmo_engine_set_file_resolver(engine, resolve_base, NULL);
    int32_t file = -1;
    ASSERT_EQ(NMO_OK, nmo_engine_load(engine, "base.cmo", false, &file));
    ASSERT_NOT_NULL(engine->modules.data[file].shared);
    int32_t owner = eng_module_owner_index(engine, &engine->modules.data[file]);
    ASSERT_NULL(engine->modules.data[owner].live);
    nmo_world_t *world = nmo_engine_world(engine);
    nmo_object_id_t with_state[2] = {0, 0};
    for (int32_t i = 0, found = 0; i < nmo_engine_loaded_object_count(engine, file) && found < 2; i++) {
        nmo_object_id_t id = nmo_engine_loaded_object(engine, file, i);
        if (nmo_world_get(world, id, NMO_CID_OBJECT) != NULL) with_state[found++] = id;
    }
    ASSERT_TRUE(with_state[1] != 0);
    ASSERT_NULL(nmo_world_get_mut_in_place(world, with_state[0], NMO_CID_OBJECT));
    ASSERT_NULL(engine->modules.data[owner].live);
    nmo_arena_t *arena = nmo_world_arena(world, with_state[0]);
    ASSERT_NOT_NULL(arena);
    ASSERT_NOT_NULL(engine->modules.data[owner].live);
    void *state = nmo_world_get_mut_in_place(world, with_state[0], NMO_CID_OBJECT);
    ASSERT_NOT_NULL(state);
    ASSERT_TRUE(state == nmo_world_get_mut(world, with_state[0], NMO_CID_OBJECT));
    ASSERT_TRUE(arena == nmo_world_arena(world, with_state[1]));
    ASSERT_NULL(nmo_world_arena(world, 0));
    ASSERT_NULL(nmo_world_get_mut_in_place(world, 0, NMO_CID_OBJECT));
    nmo_engine_destroy(engine);
    nmo_engine_module_cache_destroy(cache);
    nmo_document_release(document);
    nmo_context_release(loader);
    nmo_context_release(ctx);
}

/* A rename in a shared document is the engine's own until the engine copies the document; the
   rename after that is the copy's, and the engine's earlier name follows it */
TEST(engine_world, a_rename_leaves_a_shared_document_alone)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    nmo_context_desc_t desc = {.data_dir = NMO_TEST_DATA_DIR};
    nmo_context_t *ctx = nmo_context_create(&desc), *loader = nmo_context_create(&desc);
    ASSERT_TRUE(ctx != NULL && loader != NULL);
    nmo_document_t *document = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, NMO_TEST_DATA_FILE("Ballance/base.cmo"), NULL, NULL,
                                             &document));
    nmo_engine_t *engine = NULL;
    nmo_engine_options_t options = on_documents();
    ASSERT_EQ(NMO_OK, nmo_engine_create_with_region(document, &options, 64u * 1024u * 1024u, &engine));
    nmo_engine_module_cache_t *cache = nmo_engine_module_cache_create(loader);
    ASSERT_NOT_NULL(cache);
    ASSERT_EQ(NMO_OK, nmo_engine_set_module_cache(engine, cache));
    nmo_engine_set_file_resolver(engine, resolve_base, NULL);
    int32_t file = -1;
    ASSERT_EQ(NMO_OK, nmo_engine_load(engine, "base.cmo", false, &file));
    nmo_world_t *world = nmo_engine_world(engine);
    nmo_object_id_t id = named_object(engine, file);
    ASSERT_TRUE(id != 0);
    char saved[256];
    snprintf(saved, sizeof(saved), "%s", nmo_world_name(world, id));
    int32_t owner = eng_module_owner_index(engine, &engine->modules.data[file]);
    ASSERT_EQ(NMO_OK, eng_set_object_name(engine, id, "Shared rename"));
    ASSERT_NULL(engine->modules.data[owner].live);
    ASSERT_STR_EQ("Shared rename", nmo_world_name(world, id));
    ASSERT_STR_EQ("Shared rename", nmo_engine_object_name(engine, id));
    ASSERT_EQ(id, nmo_engine_object_named(engine, "Shared rename", 0));
    ASSERT_EQ(walked_named(engine, saved, 0), nmo_engine_object_named(engine, saved, 0));
    nmo_object_id_t local = 0;
    const eng_module_t *module = eng_module_of(engine, id, &local);
    ASSERT_STR_EQ(saved, nmo_object_get_name(nmo_object_repository_find_by_id(module->repo, local)));
    /* The engine copies the document; a rename now is the copy's */
    ASSERT_NOT_NULL(nmo_world_arena(world, id));
    ASSERT_NOT_NULL(engine->modules.data[owner].live);
    ASSERT_STR_EQ("Shared rename", nmo_world_name(world, id));
    ASSERT_EQ(NMO_OK, eng_set_object_name(engine, id, "Owned rename"));
    ASSERT_STR_EQ("Owned rename", nmo_world_name(world, id));
    module = eng_module_of(engine, id, &local);
    const nmo_object_t *found = nmo_object_repository_find_by_name(module->repo, "Owned rename");
    ASSERT_NOT_NULL(found);
    ASSERT_EQ(local, nmo_object_get_id(found));
    nmo_engine_destroy(engine);
    nmo_engine_module_cache_destroy(cache);
    nmo_document_release(document);
    nmo_context_release(loader);
    nmo_context_release(ctx);
}
#endif

TEST(engine_world, writes_reach_the_same_object)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    world_fixture_t f = {0};
    ASSERT_TRUE(world_fixture_open(&f));
    nmo_object_id_t id = eng_create_object(f.engine, NMO_CID_3DENTITY, "world-write");
    ASSERT_NE(0u, id);
    nmo_3dentity_state_t *state = nmo_world_get_mut(f.world, id, NMO_CID_3DENTITY);
    ASSERT_NOT_NULL(state);
    ASSERT_TRUE((const void *)state == nmo_world_get(f.world, id, NMO_CID_3DENTITY));
    uint32_t flags = nmo_world_flags(f.world, id);
    ASSERT_EQ(NMO_OK, nmo_world_set_flags(f.world, id, flags | CK_OBJECT_NOTTOBELISTEDANDSAVED));
    ASSERT_EQ(flags | CK_OBJECT_NOTTOBELISTEDANDSAVED, nmo_world_flags(f.world, id));
    ASSERT_EQ(NMO_OK, nmo_world_set_name(f.world, id, "world-renamed"));
    ASSERT_STR_EQ("world-renamed", nmo_world_name(f.world, id));
    ASSERT_TRUE(nmo_engine_object_name(f.engine, id) == nmo_world_name(f.world, id));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_world_set_flags(f.world, 0, 0));
    ASSERT_NULL(nmo_world_get_mut(f.world, 0, NMO_CID_3DENTITY));
    world_fixture_close(&f);
}

TEST(engine_world, ranged_walk_keeps_only_its_ids)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    world_fixture_t f = {0};
    ASSERT_TRUE(world_fixture_open(&f));
    nmo_object_id_t *all = NULL, *ranged = NULL;
    size_t n = walk(f.world, (nmo_world_query_desc_t){.order = NMO_WORLD_ORDER_ENGINE}, &all);
    ASSERT_GT(n, (size_t)100);
    nmo_object_id_t first = all[n / 4], last = all[n / 2];
    size_t m = walk(f.world, (nmo_world_query_desc_t){.first_id = first, .last_id = last}, &ranged);
    size_t at = 0;
    for (size_t i = 0; i < n; i++) {
        if (all[i] < first || all[i] > last) continue;
        ASSERT_LT(at, m);
        ASSERT_EQ(all[i], ranged[at++]);
    }
    ASSERT_EQ(at, m);
    free(all);
    free(ranged);
    world_fixture_close(&f);
}

/* Every class goes in engine order, `derived` or not, as the world's own storage walks it */
TEST(engine_world, every_class_walks_in_engine_order)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    world_fixture_t f = {0};
    ASSERT_TRUE(world_fixture_open(&f));
    nmo_object_id_t *plain = NULL, *derived = NULL, *engine_order = NULL;
    size_t n = walk(f.world, (nmo_world_query_desc_t){0}, &plain);
    size_t d = walk(f.world, (nmo_world_query_desc_t){.derived = true}, &derived);
    size_t e = walk(f.world, (nmo_world_query_desc_t){.order = NMO_WORLD_ORDER_ENGINE},
                    &engine_order);
    ASSERT_GT(n, (size_t)1000);
    ASSERT_EQ(n, d);
    ASSERT_EQ(n, e);
    ASSERT_MEM_EQ(plain, derived, n * sizeof(*plain));
    ASSERT_MEM_EQ(plain, engine_order, n * sizeof(*plain));
    free(plain);
    free(derived);
    free(engine_order);
    world_fixture_close(&f);
}

/* An engine made with NMO_ENGINE_CHECK_WORLD over base.cmo */
static bool checked_fixture_open(world_fixture_t *f)
{
    f->ctx = nmo_context_create(&(nmo_context_desc_t){.data_dir = NMO_TEST_DATA_DIR});
    nmo_engine_options_t options = nmo_engine_options_default();
    options.checks = NMO_ENGINE_CHECK_WORLD;
    if (f->ctx == NULL ||
        nmo_document_load_file(f->ctx, NMO_TEST_DATA_FILE("Ballance/base.cmo"), NULL, NULL,
                               &f->document) != NMO_OK ||
        nmo_engine_create(f->document, &options, &f->engine) != NMO_OK) {
        return false;
    }
    f->world = nmo_engine_world(f->engine);
    return f->world != NULL;
}

TEST(engine_world, the_storage_world_answers_alike_under_the_check)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    world_fixture_t f = {0};
    ASSERT_TRUE(checked_fixture_open(&f));
    nmo_object_id_t *ids = NULL;
    size_t n = walk(f.world, (nmo_world_query_desc_t){0}, &ids);
    ASSERT_GT(n, (size_t)1000);
    for (size_t i = 0; i < n; i++) {
        nmo_world_row_t row;
        ASSERT_TRUE(nmo_world_resolve(f.world, ids[i], &row));
        (void)nmo_world_name(f.world, ids[i]);
        (void)nmo_world_flags(f.world, ids[i]);
        (void)nmo_world_get(f.world, ids[i], NMO_CID_3DENTITY);
    }
    free(ids);
    nmo_object_id_t *entities = NULL;
    size_t m = walk(f.world, (nmo_world_query_desc_t){.class_id = NMO_CID_3DENTITY,
                                                      .derived = true}, &entities);
    for (size_t i = 0; i < m; i++) {
        const nmo_3dentity_state_t *state = nmo_world_get(f.world, entities[i], NMO_CID_3DENTITY);
        (void)nmo_world_ref(f.world, entities[i], &state->parent);
    }
    free(entities);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
    for (int frame = 0; frame < 60; frame++) ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.667f));
    uint64_t compared = 0;
    ASSERT_EQ((uint64_t)0, nmo_engine_world_check_differences(f.engine, &compared));
    ASSERT_GT(compared, (uint64_t)(4 * n));
    world_fixture_close(&f);
}

TEST(engine_world, the_check_sees_a_write_past_the_world)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    world_fixture_t f = {0};
    ASSERT_TRUE(checked_fixture_open(&f));
    nmo_object_id_t *ids = NULL;
    ASSERT_GT(walk(f.world, (nmo_world_query_desc_t){.class_id = NMO_CID_3DENTITY,
                                                     .derived = true}, &ids), (size_t)0);
    nmo_object_id_t id = ids[0];
    free(ids);
    /* Flags written in the document itself, not through the world */
    ASSERT_TRUE(eng_own_object_module(f.engine, id));
    nmo_object_t *object = eng_find_object(f.engine, id);
    ASSERT_NOT_NULL(object);
    object->flags ^= 0x8000u;
    (void)nmo_world_flags(f.world, id);
    ASSERT_EQ((uint64_t)1, nmo_engine_world_check_differences(f.engine, NULL));
    /* Through the world, both see it */
    ASSERT_EQ(NMO_OK, nmo_world_set_flags(f.world, id, object->flags ^ 0x4000u));
    (void)nmo_world_flags(f.world, id);
    ASSERT_EQ((uint64_t)1, nmo_engine_world_check_differences(f.engine, NULL));
    world_fixture_close(&f);
}

/* A pointer get_mut gave is written after another read of its object: the state is not
   compared until the frame ends and copies it again */
TEST(engine_world, a_state_written_after_a_read_waits_for_the_frame_end)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    world_fixture_t f = {0};
    ASSERT_TRUE(checked_fixture_open(&f));
    nmo_object_id_t *ids = NULL;
    ASSERT_GT(walk(f.world, (nmo_world_query_desc_t){.class_id = NMO_CID_3DENTITY,
                                                     .derived = true}, &ids), (size_t)0);
    nmo_object_id_t id = ids[0];
    free(ids);
    ASSERT_GT(walk(f.world, (nmo_world_query_desc_t){0}, &ids), (size_t)1);
    nmo_object_id_t other = ids[0] != id ? ids[0] : ids[1];
    free(ids);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
    nmo_3dentity_state_t *state = nmo_world_get_mut(f.world, id, NMO_CID_3DENTITY);
    ASSERT_NOT_NULL(state);
    (void)nmo_world_get(f.world, id, NMO_CID_3DENTITY);
    state->parent = nmo_ref_from_id(other); /* module 0: its IDs are the engine's */
    ASSERT_EQ(other, nmo_world_ref(f.world, id, &state->parent));
    ASSERT_EQ((uint64_t)0, nmo_engine_world_check_differences(f.engine, NULL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.667f));
    state = nmo_world_get_mut(f.world, id, NMO_CID_3DENTITY);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.667f));
    uint64_t before = 0, after = 0;
    (void)nmo_engine_world_check_differences(f.engine, &before);
    ASSERT_EQ(other, nmo_world_ref(f.world, id, &state->parent));
    ASSERT_EQ((uint64_t)0, nmo_engine_world_check_differences(f.engine, &after));
    ASSERT_EQ(before + 1, after); /* compared, now that the copy is fresh */
    world_fixture_close(&f);
}

/* An engine over an empty document opens no window; the check goes on */
TEST(engine_world, an_empty_document_takes_no_window)
{
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    nmo_engine_options_t options = nmo_engine_options_default();
    options.checks = NMO_ENGINE_CHECK_WORLD;
    nmo_engine_t *engine = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_create(document, &options, &engine));
    nmo_world_t *world = nmo_engine_world(engine);
    uint64_t before = 0, after = 0;
    ASSERT_EQ((uint64_t)0, nmo_engine_world_check_differences(engine, &before));
    ASSERT_FALSE(nmo_world_has(world, 1));
    ASSERT_EQ((uint64_t)0, nmo_engine_world_check_differences(engine, &after));
    ASSERT_EQ(before + 1, after); /* still compared */
    nmo_engine_destroy(engine);
    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(engine_world, nothing_is_checked_without_the_option)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    world_fixture_t f = {0};
    nmo_engine_options_t options = nmo_engine_options_default();
    ASSERT_TRUE(engine_fixture_open_with(&f, &options));
    (void)nmo_world_flags(f.world, 1);
    uint64_t compared = 7;
    ASSERT_EQ((uint64_t)0, nmo_engine_world_check_differences(f.engine, &compared));
    ASSERT_EQ((uint64_t)0, compared);
    world_fixture_close(&f);
}

TEST(engine_world, structure_calls_are_refused)
{
    world_fixture_t f = {0};
    ASSERT_TRUE(world_fixture_open(&f));
    nmo_object_id_t first = 0;
    nmo_component_id_t c = 0;
    ASSERT_EQ(NMO_ERR_NOT_SUPPORTED, nmo_world_reserve(f.world, 4, &first));
    ASSERT_EQ(NMO_ERR_NOT_SUPPORTED, nmo_world_add(f.world, 1, NMO_CID_GROUP, NULL));
    ASSERT_EQ(NMO_ERR_NOT_SUPPORTED, nmo_world_register_component(f.world, &(nmo_component_desc_t){
        .kind = NMO_COMPONENT_SPARSE, .size = 4}, &c));
    ASSERT_NULL(nmo_world_sparse_ensure(f.world, 1, NMO_WORLD_CLASS_LIMIT));
    nmo_world_source_t source; /* its references hold document IDs: no source */
    ASSERT_EQ(NMO_ERR_NOT_SUPPORTED, nmo_world_object_source(f.world, 0, 0, &source));
    ASSERT_EQ(NMO_ERR_NOT_SUPPORTED, nmo_world_sparse_remove(f.world, 1, NMO_WORLD_CLASS_LIMIT));
    world_fixture_close(&f);
}

/* Over the documents a load finds the objects where the engine put them, and a removal takes an
   object out of its document */
TEST(engine_world, loads_and_removals_reach_the_documents)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    world_fixture_t f = {0};
    ASSERT_TRUE(world_fixture_open(&f));
    const eng_module_t *module = &f.engine->modules.data[0];
    nmo_object_id_t first = 0;
    nmo_world_load_desc_t window = {.repository = module->repo, .first = module->first_local,
                                    .last = module->last_local};
    ASSERT_EQ(NMO_OK, nmo_world_load(f.world, &window, &first));
    ASSERT_EQ(eng_module_id(module, module->first_local), first);
    window.at = 77;
    ASSERT_EQ(NMO_OK, nmo_world_load(f.world, &window, &first));
    ASSERT_EQ(77u, first);
    nmo_object_id_t id = named_object(f.engine, 0), local = 0;
    ASSERT_TRUE(id != 0);
    ASSERT_TRUE(eng_module_of(f.engine, id, &local) == module);
    ASSERT_EQ(NMO_OK, nmo_world_remove(f.world, id));
    ASSERT_FALSE(nmo_world_has(f.world, id));
    ASSERT_NULL(nmo_object_repository_find_by_id(module->repo, local));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_world_remove(f.world, id));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_world_remove(f.world, 0));
    world_fixture_close(&f);
}

TEST(engine_world, no_world_answers_nothing)
{
    nmo_world_row_t row;
    ASSERT_FALSE(nmo_world_resolve(NULL, 1, &row));
    ASSERT_NULL(nmo_world_row_get(&row, NMO_CID_OBJECT));
    ASSERT_EQ(0u, row.class_id);
    ASSERT_FALSE(nmo_world_has(NULL, 1));
    ASSERT_EQ(0u, nmo_world_class(NULL, 1));
    ASSERT_NULL(nmo_world_get(NULL, 1, NMO_CID_OBJECT));
    ASSERT_NULL(nmo_world_name(NULL, 1));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_world_set_flags(NULL, 1, 0));
    nmo_world_iter_t it;
    nmo_world_query_begin(NULL, &(nmo_world_query_desc_t){0}, &it);
    ASSERT_FALSE(nmo_world_query_next(&it));
    nmo_object_id_t *ids = (nmo_object_id_t *)&row;
    ASSERT_EQ((size_t)0, nmo_world_collect(NULL, &(nmo_world_query_desc_t){0}, &ids));
    ASSERT_NULL(ids);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(engine_world, exact_class_walks_match_objects_of_class);
    REGISTER_TEST(engine_world, derived_class_walk_concatenates_classes_in_order);
    REGISTER_TEST(engine_world, records_and_layers_match_object_lookups);
    REGISTER_TEST(engine_world, collect_keeps_id_order_after_a_repository_swap);
    REGISTER_TEST(engine_world, references_match_eng_object_ref);
    REGISTER_TEST(engine_world, stored_ids_go_through_the_holders_window);
    REGISTER_TEST(engine_world, a_rename_reaches_the_repository_index);
    REGISTER_TEST(engine_world, a_lookup_by_name_matches_a_walk);
#ifdef NMO_HAS_CHECKPOINTS
    REGISTER_TEST(engine_world, an_arena_makes_a_shared_document_the_engines_own);
    REGISTER_TEST(engine_world, a_rename_leaves_a_shared_document_alone);
#endif
    REGISTER_TEST(engine_world, writes_reach_the_same_object);
    REGISTER_TEST(engine_world, ranged_walk_keeps_only_its_ids);
    REGISTER_TEST(engine_world, every_class_walks_in_engine_order);
    REGISTER_TEST(engine_world, the_storage_world_answers_alike_under_the_check);
    REGISTER_TEST(engine_world, the_check_sees_a_write_past_the_world);
    REGISTER_TEST(engine_world, a_state_written_after_a_read_waits_for_the_frame_end);
    REGISTER_TEST(engine_world, an_empty_document_takes_no_window);
    REGISTER_TEST(engine_world, nothing_is_checked_without_the_option);
    REGISTER_TEST(engine_world, structure_calls_are_refused);
    REGISTER_TEST(engine_world, loads_and_removals_reach_the_documents);
    REGISTER_TEST(engine_world, no_world_answers_nothing);
TEST_MAIN_END()
