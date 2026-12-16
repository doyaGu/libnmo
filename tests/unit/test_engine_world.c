/*
 * The engine's world, its own storage filled from the engine's documents,
 * holds the documents' objects as they were loaded: what eng_find_object,
 * eng_object_typed_state and eng_objects_of_class read of the documents. The
 * engine writes the world only; the documents stay as they were loaded.
 */
#include "test_framework.h"
#include "nmo.h"
#include "engine/nmo_engine.h"
#include "engine/nmo_world.h"
#include "engine/sdk/nmo_engine_object.h"
#include "engine/sdk/nmo_engine_block.h"
#include "type/nmo_type_query.h"
#include "type/nmo_type_system.h"
#include "behavior/nmo_script_model.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_parameterlocal_schemas.h"
#include "object/builtin/nmo_parameterout_schemas.h"
#include "../../src/engine/engine_internal.h"

#include <stdio.h>
#include <stdlib.h>
#if defined(NMO_ENGINE_GUARD_DOCUMENTS) && !defined(_WIN32)
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#endif
#include <string.h>

typedef struct world_fixture {
    nmo_context_t *ctx;
    nmo_document_t *document;
    nmo_engine_t *engine;
    nmo_world_t *world;
} world_fixture_t;

/* An engine over base.cmo */
static bool world_fixture_open(world_fixture_t *f)
{
    f->ctx = nmo_context_create(&(nmo_context_desc_t){.data_dir = NMO_TEST_DATA_DIR});
    if (f->ctx == NULL ||
        nmo_document_load_file(f->ctx, NMO_TEST_DATA_FILE("Ballance/base.cmo"), NULL,
                               &f->document) != NMO_OK ||
        nmo_engine_create(f->document, NULL, &f->engine) != NMO_OK) {
        return false;
    }
    f->world = nmo_engine_world(f->engine);
    return f->world != NULL;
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

static nmo_class_id_t max_registered_class(const nmo_type_registry_t *types)
{
    nmo_class_id_t max_cid = 0u;
    for (size_t i = 0; i < types->types.count; i++) {
        const nmo_type_descriptor_t *type = nmo_type_registry_get_by_id(types, (nmo_type_id_t)i);
        if (type != NULL && type->class_id < 65536u && type->class_id > max_cid) {
            max_cid = type->class_id;
        }
    }
    return max_cid;
}

TEST(engine_world, exact_class_walks_match_objects_of_class)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    world_fixture_t f = {0};
    ASSERT_TRUE(world_fixture_open(&f));
    size_t total = 0;
    nmo_class_id_t max_cid = max_registered_class(f.engine->types);
    for (nmo_class_id_t cid = 1; cid <= max_cid; cid++) {
        nmo_object_id_t *expected = NULL, *walked = NULL;
        size_t n = eng_objects_of_class(f.engine, (uint32_t)cid, &expected);
        size_t m = walk(f.world, (nmo_world_query_desc_t){.class_id = cid}, &walked);
        ASSERT_EQ(n, m);
        for (size_t i = 0; i < n; i++) ASSERT_EQ(expected[i], walked[i]);
        total += n;
        nmo_free(f.engine->host_allocator, expected);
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
    nmo_class_id_t max_cid = max_registered_class(types);
    for (nmo_class_id_t cid = 1; cid <= max_cid; cid++) {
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
        nmo_free(f.engine->host_allocator, expected);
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
    size_t layers = 0, graph = 0;
    for (size_t i = 0; i < n; i++) {
        nmo_object_id_t id = ids[i];
        const nmo_object_t *object = eng_find_object(f.engine, id);
        ASSERT_NOT_NULL(object);
        ASSERT_TRUE(nmo_world_has(f.world, id));
        ASSERT_EQ(nmo_object_get_class_id(object), nmo_world_class(f.world, id));
        ASSERT_EQ(nmo_object_get_flags(object), nmo_world_flags(f.world, id));
        const char *name = nmo_object_get_name(object), *loaded = nmo_world_name(f.world, id);
        ASSERT_TRUE(name == loaded || (name != NULL && loaded != NULL && strcmp(name, loaded) == 0));
        nmo_world_row_t row;
        ASSERT_TRUE(nmo_world_resolve(f.world, id, &row));
        /* The behavior graph's states stay in the document: the world keeps none of them */
        const eng_module_t *module = NULL;
        bool in_document = eng_graph_state(f.engine, id, row.class_id, &module) != NULL;
        graph += in_document;
        nmo_class_id_t max_cid = max_registered_class(types);
        for (nmo_class_id_t cid = 1; cid <= max_cid; cid++) {
            if (!class_registered(types, cid)) continue;
            nmo_guid_t layer = nmo_type_query_find_by_class_id(types, cid)->guid;
            const void *expected = eng_object_typed_state(f.engine, id, layer);
            const void *state = nmo_world_get(f.world, id, cid);
            if (in_document) {
                ASSERT_NULL(state);
                ASSERT_TRUE(expected == eng_graph_state(f.engine, id, cid, &module));
            } else {
                ASSERT_EQ(expected != NULL, state != NULL);
            }
            ASSERT_TRUE(state == nmo_world_row_get(&row, cid));
            ASSERT_EQ(expected != NULL, nmo_world_is_a(f.world, id, cid));
            layers += expected != NULL;
        }
    }
    ASSERT_GT(layers, n);
    ASSERT_GT(graph, (size_t)1000);
    ASSERT_FALSE(nmo_world_has(f.world, 0));
    ASSERT_NULL(nmo_world_get(f.world, 0, NMO_CID_OBJECT));
    free(ids);
    world_fixture_close(&f);
}

/* A loaded state's references are the world IDs of what the document's state references */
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
        const nmo_3dentity_state_t *document = eng_object_typed_state(
            f.engine, ids[i], nmo_type_query_find_by_class_id(f.engine->types, NMO_CID_3DENTITY)->guid);
        ASSERT_NOT_NULL(document);
        const nmo_ref_t *refs[] = {&state->parent, &state->current_mesh};
        const nmo_ref_t *stored[] = {&document->parent, &document->current_mesh};
        for (size_t r = 0; r < 2; r++) {
            nmo_object_id_t expected = eng_object_ref(f.engine, ids[i], stored[r]);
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

/* A rename is the world's: the world and the engine's lookups go by the new name, and the
   document keeps the name it was loaded with */
TEST(engine_world, a_rename_leaves_the_document_alone)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    world_fixture_t f = {0};
    ASSERT_TRUE(world_fixture_open(&f));
    nmo_object_id_t id = named_object(f.engine, 0);
    ASSERT_TRUE(id != 0);
    char saved[256];
    snprintf(saved, sizeof(saved), "%s", nmo_world_name(f.world, id));
    ASSERT_EQ(NMO_OK, eng_set_object_name(f.engine, id, "Renamed by the test"));
    ASSERT_STR_EQ("Renamed by the test", nmo_world_name(f.world, id));
    ASSERT_STR_EQ("Renamed by the test", nmo_engine_object_name(f.engine, id));
    ASSERT_EQ(id, nmo_engine_object_named(f.engine, "Renamed by the test", 0));
    ASSERT_STR_EQ(saved, nmo_object_get_name(eng_find_object(f.engine, id)));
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
        const char *name = nmo_world_name(f.world, NMO_ARRAY_DATA(eng_param_t, &f.engine->params)[i].id);
        if (name != NULL && name[0] != '\0' &&
            nmo_engine_object_named(f.engine, name, 0) == NMO_ARRAY_DATA(eng_param_t, &f.engine->params)[i].id) {
            param = &NMO_ARRAY_DATA(eng_param_t, &f.engine->params)[i];
        }
    }
    ASSERT_NOT_NULL(param);
    char saved[256];
    snprintf(saved, sizeof(saved), "%s", nmo_world_name(f.world, param->id));
    ASSERT_EQ(NMO_OK, nmo_world_set_name(f.world, param->id, "Renamed by a behavior"));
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

/* A second load of base.cmo sits at an offset: its states hold the world IDs of its own window's
   objects, which a reference to any object the world holds can name */
TEST(engine_world, a_second_load_references_its_own_window)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    world_fixture_t f = {0};
    ASSERT_TRUE(world_fixture_open(&f));
    nmo_engine_set_file_resolver(f.engine, resolve_base, NULL);
    int32_t file = -1;
    ASSERT_EQ(NMO_OK, nmo_engine_load(f.engine, "base.cmo", false, &file));
    ASSERT_TRUE(file > 0);
    const eng_module_t *first = &NMO_ARRAY_DATA(eng_module_t, &f.engine->modules)[0];
    const eng_module_t *second = &NMO_ARRAY_DATA(eng_module_t, &f.engine->modules)[file];
    size_t checked = 0;
    for (int32_t i = 0; i < nmo_engine_loaded_object_count(f.engine, file); i++) {
        nmo_object_id_t id = nmo_engine_loaded_object(f.engine, file, i);
        const nmo_3dentity_state_t *state = nmo_world_get(f.world, id, NMO_CID_3DENTITY);
        nmo_object_id_t mesh = state != NULL ? nmo_ref_runtime_id(&state->current_mesh) : 0u;
        if (mesh == 0) continue;
        nmo_object_id_t local = 0;
        ASSERT_TRUE(eng_module_of(f.engine, mesh, &local) == second);
        ASSERT_EQ(mesh, nmo_world_ref(f.world, id, &state->current_mesh));
        /* The same mesh of the first load is another object, which a reference can name too */
        nmo_object_id_t other = eng_module_id(first, local);
        ASSERT_NE(other, mesh);
        ASSERT_EQ(NMO_CID_MESH, nmo_world_class(f.world, other));
        nmo_ref_t ref = nmo_ref_from_id(0);
        ASSERT_TRUE(nmo_world_ref_to(f.world, id, other, &ref));
        ASSERT_EQ(other, nmo_ref_runtime_id(&ref));
        ASSERT_TRUE(nmo_world_ref_to(f.world, id, 0, &ref));
        ASSERT_EQ(0u, nmo_ref_runtime_id(&ref));
        checked++;
    }
    ASSERT_GT(checked, (size_t)0);
    nmo_ref_t none = nmo_ref_from_id(77);
    ASSERT_FALSE(nmo_world_ref_to(f.world, 0, 0, &none));
    ASSERT_EQ(77u, none.id);
    world_fixture_close(&f);
}

/* A file the engine loads keeps no chunks unless its options say so: only the states decoded
   from them are read, and the run goes on as before */
TEST(engine_world, files_the_engine_loads_keep_no_chunks)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    for (int keep = 0; keep < 2; keep++) {
        world_fixture_t f = {0};
        f.ctx = nmo_context_create(&(nmo_context_desc_t){.data_dir = NMO_TEST_DATA_DIR});
        ASSERT_NOT_NULL(f.ctx);
        ASSERT_EQ(NMO_OK, nmo_document_load_file(f.ctx, NMO_TEST_DATA_FILE("Ballance/base.cmo"),
                                                 NULL, &f.document));
        nmo_engine_options_t options = nmo_engine_options_default();
        options.files.keep_chunks = keep != 0;
        ASSERT_EQ(NMO_OK, nmo_engine_create(f.document, &options, &f.engine));
        f.world = nmo_engine_world(f.engine);
        nmo_engine_set_file_resolver(f.engine, resolve_base, NULL);
        int32_t file = -1;
        ASSERT_EQ(NMO_OK, nmo_engine_load(f.engine, "base.cmo", false, &file));
        const eng_module_t *module = &NMO_ARRAY_DATA(eng_module_t, &f.engine->modules)[file];
        ASSERT_TRUE(module->owns_document);
        ASSERT_EQ(keep != 0, nmo_document_has_source_chunks(module->document) != 0);
        /* The host's document is the host's, loaded as it chose */
        ASSERT_TRUE(nmo_document_has_source_chunks(f.document));
        const nmo_object_repository_t *repo = nmo_document_get_repository(module->document);
        size_t with_chunk = 0;
        for (size_t i = 0; i < nmo_object_repository_get_count(repo); i++) {
            with_chunk += nmo_object_repository_get_by_index(repo, i)->chunk != NULL;
        }
        ASSERT_TRUE(keep ? with_chunk > 0 : with_chunk == 0);
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
        for (int frame = 0; frame < 30; frame++) ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
        world_fixture_close(&f);
    }
}

/* A local's state stays in its document: a second load's locals hold that window's engine IDs,
   in the objects they name and the behaviors they are "myself" of */
TEST(engine_world, a_second_load_reads_its_locals_with_its_ids)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    world_fixture_t f = {0};
    ASSERT_TRUE(world_fixture_open(&f));
    nmo_engine_set_file_resolver(f.engine, resolve_base, NULL);
    int32_t file = -1;
    ASSERT_EQ(NMO_OK, nmo_engine_load(f.engine, "base.cmo", false, &file));
    const eng_module_t *second = &NMO_ARRAY_DATA(eng_module_t, &f.engine->modules)[file];
    size_t locals = 0, objects = 0, myself = 0;
    for (int32_t i = 0; i < nmo_engine_loaded_object_count(f.engine, file); i++) {
        nmo_object_id_t id = nmo_engine_loaded_object(f.engine, file, i);
        if (nmo_world_class(f.world, id) != NMO_CID_PARAMETERLOCAL) continue;
        ASSERT_NULL(nmo_world_get(f.world, id, NMO_CID_PARAMETER));
        const eng_module_t *module = NULL;
        const nmo_parameterlocal_state_t *local =
            eng_graph_state(f.engine, id, NMO_CID_PARAMETERLOCAL, &module);
        ASSERT_NOT_NULL(local);
        ASSERT_TRUE(module == second);
        locals++;
        int32_t index = eng_map_get(&f.engine->param_map, id);
        if (index < 0) continue;
        const eng_param_t *param = &NMO_ARRAY_DATA(eng_param_t, &f.engine->params)[index];
        const nmo_parameter_state_t *base = (const nmo_parameter_state_t *)local;
        if (base->mode == CKPARAM_MODE_OBJECT && nmo_parameter_object_id(base) != 0 &&
            eng_param_value(f.engine, param)->size >= sizeof(uint32_t)) {
            uint32_t value = 0;
            memcpy(&value, eng_param_value(f.engine, param)->data, sizeof(value));
            ASSERT_EQ(eng_module_id(second, nmo_parameter_object_id(base)), value);
            objects++;
        }
        if (local->is_myself) {
            ASSERT_EQ(eng_module_id(second, nmo_parameterlocal_owner_id(local)), param->myself_of);
            myself++;
        }
    }
    printf("  locals=%zu objects=%zu myself=%zu\n", locals, objects, myself);
    ASSERT_GT(locals, (size_t)100);
    ASSERT_GT(objects, (size_t)0);
    world_fixture_close(&f);
}

/* An output's and a plain parameter's state stay in their document too: a second load's outputs
   write the destinations its window names, and hold its engine IDs in their object values */
TEST(engine_world, a_second_load_reads_its_outputs_with_its_ids)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    world_fixture_t f = {0};
    ASSERT_TRUE(world_fixture_open(&f));
    nmo_engine_set_file_resolver(f.engine, resolve_base, NULL);
    int32_t file = -1;
    ASSERT_EQ(NMO_OK, nmo_engine_load(f.engine, "base.cmo", false, &file));
    const eng_module_t *second = &NMO_ARRAY_DATA(eng_module_t, &f.engine->modules)[file];
    size_t outputs = 0, plain = 0, destinations = 0, objects = 0;
    for (int32_t i = 0; i < nmo_engine_loaded_object_count(f.engine, file); i++) {
        nmo_object_id_t id = nmo_engine_loaded_object(f.engine, file, i);
        nmo_class_id_t class_id = nmo_world_class(f.world, id);
        if (class_id != NMO_CID_PARAMETEROUT && class_id != NMO_CID_PARAMETER) continue;
        ASSERT_NULL(nmo_world_get(f.world, id, NMO_CID_PARAMETER));
        const eng_module_t *module = NULL;
        const nmo_parameter_state_t *base = eng_graph_state(f.engine, id, NMO_CID_PARAMETER, &module);
        ASSERT_NOT_NULL(base);
        ASSERT_TRUE(module == second);
        if (class_id == NMO_CID_PARAMETER) plain++;
        else outputs++;
        int32_t index = eng_map_get(&f.engine->param_map, id);
        if (index < 0) continue;
        const eng_param_t *param = &NMO_ARRAY_DATA(eng_param_t, &f.engine->params)[index];
        if (class_id == NMO_CID_PARAMETEROUT) {
            const nmo_parameterout_state_t *pout = (const nmo_parameterout_state_t *)base;
            for (uint32_t d = 0; d < param->destination_count; d++) {
                int32_t dest = NMO_ARRAY_DATA(int32_t, &f.engine->indexes)[param->first_destination + d];
                bool named = false;
                for (uint32_t k = 0; k < pout->destination_count && !named; k++) {
                    named = NMO_ARRAY_DATA(eng_param_t, &f.engine->params)[dest].id ==
                            eng_module_id(second, nmo_parameterout_destination_id(pout, k));
                }
                ASSERT_TRUE(named);
                destinations++;
            }
        }
        if (base->mode == CKPARAM_MODE_OBJECT && nmo_parameter_object_id(base) != 0 &&
            eng_param_value(f.engine, param)->size >= sizeof(uint32_t)) {
            uint32_t value = 0;
            memcpy(&value, eng_param_value(f.engine, param)->data, sizeof(value));
            ASSERT_EQ(eng_module_id(second, nmo_parameter_object_id(base)), value);
            objects++;
        }
    }
    printf("  outputs=%zu plain=%zu destinations=%zu objects=%zu\n", outputs, plain, destinations, objects);
    ASSERT_GT(outputs, (size_t)100);
    ASSERT_GT(destinations, (size_t)0);
    world_fixture_close(&f);
}

/* A copy's behavior graph keeps its states in the world, with engine IDs, in a world module with
   no document: a copied local that is "myself" names the copied behavior, an object local names
   an object of the world (the copy of an object copied with it), and the originals' rows keep
   none */
TEST(engine_world, a_copy_keeps_its_graph_states_in_the_world)
{
    TEST_REQUIRE_FIXTURE("Ballance/P_Extra_Point.nmo");
    world_fixture_t f = {0};
    f.ctx = nmo_context_create(&(nmo_context_desc_t){.data_dir = NMO_TEST_DATA_DIR});
    ASSERT_NOT_NULL(f.ctx);
    ASSERT_EQ(NMO_OK, nmo_document_load_file(f.ctx, NMO_TEST_DATA_FILE("Ballance/P_Extra_Point.nmo"),
                                             NULL, &f.document));
    ASSERT_EQ(NMO_OK, nmo_engine_create(f.document, NULL, &f.engine));
    f.world = nmo_engine_world(f.engine);
    nmo_object_id_t loaded = eng_next_engine_id(f.engine) - 1u;
    nmo_object_id_t *owners = NULL;
    size_t n = walk(f.world, (nmo_world_query_desc_t){.class_id = NMO_CID_BEOBJECT, .derived = true,
                                                      .order = NMO_WORLD_ORDER_ENGINE},
                    &owners);
    for (size_t i = 0; i < n; i++) {
        if (owners[i] > loaded || nmo_engine_object_script(f.engine, owners[i], 0) == 0) continue;
        nmo_object_id_t copy = 0;
        ASSERT_EQ(NMO_OK, nmo_engine_copy_objects(f.engine, &owners[i], 1, false, &copy));
        ASSERT_TRUE(copy > loaded);
    }
    free(owners);
    nmo_object_id_t *ids = NULL;
    size_t count = walk(f.world, (nmo_world_query_desc_t){.order = NMO_WORLD_ORDER_ENGINE}, &ids);
    size_t graph = 0, myself = 0, objects = 0, copied_objects = 0;
    for (size_t i = 0; i < count; i++) {
        nmo_object_id_t id = ids[i];
        nmo_class_id_t cid = nmo_world_class(f.world, id);
        bool graph_class = cid == NMO_CID_BEHAVIOR || cid == NMO_CID_BEHAVIORIO ||
                           cid == NMO_CID_BEHAVIORLINK || cid == NMO_CID_PARAMETERIN ||
                           cid == NMO_CID_PARAMETEROPERATION || cid == NMO_CID_PARAMETERLOCAL;
        if (!graph_class) continue;
        const eng_module_t *module = NULL;
        const void *state = eng_graph_state(f.engine, id, cid, &module);
        ASSERT_NOT_NULL(state);
        if (id <= loaded) {
            ASSERT_NULL(nmo_world_get(f.world, id, cid));
            ASSERT_NOT_NULL(module);
            continue;
        }
        ASSERT_TRUE(state == nmo_world_get(f.world, id, cid));
        ASSERT_NULL(module);
        graph++;
        if (cid != NMO_CID_PARAMETERLOCAL) continue;
        const nmo_parameterlocal_state_t *local = state;
        const nmo_parameter_state_t *base = state;
        int32_t index = eng_map_get(&f.engine->param_map, id);
        ASSERT_TRUE(index >= 0);
        const eng_param_t *param = &NMO_ARRAY_DATA(eng_param_t, &f.engine->params)[index];
        /* A copy is in a world module: no document, its IDs the world's */
        nmo_object_id_t at = 0;
        const eng_module_t *copies = eng_module_of(f.engine, id, &at);
        ASSERT_NOT_NULL(copies);
        ASSERT_TRUE((copies->flags & ENG_MODULE_WORLD) != 0);
        ASSERT_NULL(copies->repo);
        ASSERT_EQ(id, at);
        if (local->is_myself) {
            /* A saved owner of 0 is the behavior whose locals hold it (the build fills it in) */
            nmo_object_id_t owner = nmo_parameterlocal_owner_id(local);
            ASSERT_TRUE(owner == 0 || owner == param->myself_of);
            ASSERT_TRUE(param->myself_of > loaded);
            ASSERT_EQ(NMO_CID_BEHAVIOR, nmo_world_class(f.world, param->myself_of));
            myself++;
        }
        if (base->mode == CKPARAM_MODE_OBJECT && nmo_parameter_object_id(base) != 0) {
            uint32_t value = 0;
            ASSERT_TRUE(eng_param_value(f.engine, param)->size >= sizeof(value));
            memcpy(&value, eng_param_value(f.engine, param)->data, sizeof(value));
            ASSERT_EQ(nmo_parameter_object_id(base), value);
            ASSERT_TRUE(nmo_world_has(f.world, value));
            copied_objects += value > loaded;
            objects++;
        }
    }
    printf("  graph=%zu myself=%zu objects=%zu copied_objects=%zu\n", graph, myself, objects,
           copied_objects);
    ASSERT_GT(graph, (size_t)100);
    ASSERT_GT(myself, (size_t)0);
    ASSERT_GT(objects, (size_t)0);
    ASSERT_GT(copied_objects, (size_t)0);
    free(ids);
    world_fixture_close(&f);
}

static uint64_t mix(uint64_t hash, uint64_t value)
{
    for (int i = 0; i < 8; i++, value >>= 8) hash = (hash ^ (value & 0xffu)) * 1099511628211ull;
    return hash;
}

/* Every object of `document`: its ID, class, flags, name and its type's hash of its state */
static uint64_t document_fingerprint(const nmo_document_t *document, const nmo_type_registry_t *types)
{
    const nmo_object_repository_t *repo = nmo_document_get_repository(document);
    size_t count = nmo_object_repository_get_count(repo);
    uint64_t hash = mix(14695981039346656037ull, count);
    for (size_t i = 0; i < count; i++) {
        const nmo_object_t *object = nmo_object_repository_get_by_index(repo, i);
        hash = mix(hash, nmo_object_get_id(object));
        hash = mix(hash, nmo_object_get_class_id(object));
        hash = mix(hash, nmo_object_get_flags(object));
        for (const char *name = nmo_object_get_name(object); name != NULL && *name != 0; name++) {
            hash = mix(hash, (unsigned char)*name);
        }
        const nmo_type_descriptor_t *type =
            nmo_type_registry_find_by_class_id_inherited(types, nmo_object_get_class_id(object));
        const void *state = nmo_object_get_state(object);
        if (state != NULL && type != NULL && type->vtable != NULL && type->vtable->hash != NULL) {
            hash = mix(hash, type->vtable->hash(state));
        }
    }
    return hash;
}

#ifdef NMO_HAS_CHECKPOINTS
/* An engine whose second load of base.cmo comes from a module cache, which shares its document */
typedef struct shared_fixture {
    nmo_context_t *ctx, *loader;
    nmo_document_t *document;
    nmo_engine_module_cache_t *cache;
    nmo_engine_t *engine;
    nmo_world_t *world;
    int32_t file, owner;
} shared_fixture_t;

static bool shared_fixture_open(shared_fixture_t *f)
{
    nmo_context_desc_t desc = {.data_dir = NMO_TEST_DATA_DIR};
    f->ctx = nmo_context_create(&desc);
    f->loader = nmo_context_create(&desc);
    if (f->ctx == NULL || f->loader == NULL ||
        nmo_document_load_file(f->ctx, NMO_TEST_DATA_FILE("Ballance/base.cmo"), NULL,
                               &f->document) != NMO_OK ||
        nmo_engine_create_with_region(f->document, NULL, 64u * 1024u * 1024u, &f->engine) != NMO_OK) {
        return false;
    }
    f->cache = nmo_engine_module_cache_create(f->loader, NULL);
    if (f->cache == NULL || nmo_engine_set_module_cache(f->engine, f->cache) != NMO_OK) return false;
    nmo_engine_set_file_resolver(f->engine, resolve_base, NULL);
    f->file = -1;
    if (nmo_engine_load(f->engine, "base.cmo", false, &f->file) != NMO_OK) return false;
    f->owner = eng_module_owner_index(f->engine, &NMO_ARRAY_DATA(eng_module_t, &f->engine->modules)[f->file]);
    f->world = nmo_engine_world(f->engine);
    return NMO_ARRAY_DATA(eng_module_t, &f->engine->modules)[f->file].shared != NULL &&
           !NMO_ARRAY_DATA(eng_module_t, &f->engine->modules)[f->owner].owns_document;
}

static void shared_fixture_close(shared_fixture_t *f)
{
    nmo_engine_destroy(f->engine);
    nmo_engine_module_cache_destroy(f->cache);
    nmo_document_release(f->document);
    nmo_context_release(f->loader);
    nmo_context_release(f->ctx);
}

/* Copies, created objects and related objects are the world's alone: a shared document stays
   shared (no clone to copy in), copies of its objects take a window of world IDs after every
   module's, whose script model the world gives, copies of created objects stay in the created
   objects' window, and a related object of a copy takes a window of its own */
TEST(engine_world, objects_made_at_run_time_take_world_ids)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    shared_fixture_t f = {0};
    ASSERT_TRUE(shared_fixture_open(&f));
    nmo_object_id_t originals[3] = {0};
    int32_t arrays = 0;
    for (int32_t i = 0; i < nmo_engine_loaded_object_count(f.engine, f.file); i++) {
        nmo_object_id_t id = nmo_engine_loaded_object(f.engine, f.file, i);
        if (originals[0] == 0 && nmo_engine_object_script(f.engine, id, 0) != 0) originals[0] = id;
        if (arrays < 2 && nmo_world_class(f.world, id) == NMO_CID_DATAARRAY) originals[1 + arrays++] = id;
    }
    ASSERT_TRUE(originals[0] != 0);
    ASSERT_EQ(2, arrays);

    nmo_object_id_t next = eng_next_engine_id(f.engine), copies[3] = {0};
    ASSERT_EQ(NMO_OK, nmo_engine_copy_objects(f.engine, originals, 3, false, copies));
    const eng_module_t *cached = &NMO_ARRAY_DATA(eng_module_t, &f.engine->modules)[f.file];
    ASSERT_NOT_NULL(cached->shared);
    ASSERT_FALSE(NMO_ARRAY_DATA(eng_module_t, &f.engine->modules)[f.owner].owns_document);
    const eng_module_t *batch = eng_module_of(f.engine, copies[0], NULL);
    ASSERT_NOT_NULL(batch);
    ASSERT_TRUE((batch->flags & ENG_MODULE_WORLD) != 0);
    ASSERT_NULL(batch->document);
    ASSERT_NULL(batch->repo);
    ASSERT_TRUE(eng_module_document(batch) == cached);
    ASSERT_EQ(next, batch->first_local);
    ASSERT_EQ(eng_next_engine_id(f.engine) - 1u, batch->limit);
    for (int i = 0; i < 3; i++) {
        ASSERT_TRUE(eng_module_of(f.engine, copies[i], NULL) == batch);
        ASSERT_EQ(copies[i], eng_module_id(batch, copies[i]));
        ASSERT_EQ(nmo_world_class(f.world, originals[i]), nmo_world_class(f.world, copies[i]));
        ASSERT_NULL(eng_find_object(f.engine, copies[i]));
    }
    nmo_object_id_t script = nmo_engine_object_script(f.engine, copies[0], 0);
    ASSERT_TRUE(script >= batch->first_local && script <= batch->last_local);
    const nmo_script_node_t *node = nmo_engine_script_node(f.engine, script);
    ASSERT_NOT_NULL(node);
    ASSERT_EQ(script, node->id);
    ASSERT_EQ(copies[0], node->owner_object_id);
    char label[256], ending[32];
    ASSERT_TRUE(nmo_engine_label(f.engine, script, label, sizeof(label)) > 0);
    snprintf(ending, sizeof(ending), "#%u", (unsigned)script);
    ASSERT_NOT_NULL(strstr(label, ending));

    nmo_object_id_t made[2] = {eng_create_object(f.engine, NMO_CID_GROUP, "Made"),
                               eng_create_object(f.engine, NMO_CID_GROUP, "Made")};
    ASSERT_EQ(eng_next_engine_id(f.engine) - 0x100000u, made[0]);
    ASSERT_EQ(made[0] + 1u, made[1]);
    const eng_module_t *created = eng_module_of(f.engine, made[0], NULL);
    ASSERT_TRUE(created->created && (created->flags & ENG_MODULE_WORLD) != 0);
    ASSERT_NULL(eng_module_document(created));
    nmo_object_id_t made_copies[2] = {0};
    ASSERT_EQ(NMO_OK, nmo_engine_copy_objects(f.engine, made, 2, false, made_copies));
    ASSERT_EQ(made[1] + 1u, made_copies[0]);
    ASSERT_EQ(made[1] + 2u, made_copies[1]);
    ASSERT_TRUE(eng_module_of(f.engine, made_copies[1], NULL) == eng_module_of(f.engine, made[0], NULL));

    next = eng_next_engine_id(f.engine);
    nmo_object_id_t related = eng_create_related_object(f.engine, copies[0], NMO_CID_CURVEPOINT);
    ASSERT_EQ(next, related);
    const eng_module_t *own = eng_module_of(f.engine, related, NULL);
    ASSERT_TRUE((own->flags & ENG_MODULE_WORLD) != 0 && own->first_local == related && own->limit == related);
    ASSERT_TRUE(eng_module_document(own) == &NMO_ARRAY_DATA(eng_module_t, &f.engine->modules)[f.file]);
    ASSERT_EQ(NMO_CID_CURVEPOINT, nmo_world_class(f.world, related));

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
    for (int frame = 0; frame < 10; frame++) ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_FALSE(NMO_ARRAY_DATA(eng_module_t, &f.engine->modules)[f.owner].owns_document);
    shared_fixture_close(&f);
}

/* The objects of a document the module cache shares are written in the world, in place and
   with the world's arena; the document stays shared */
TEST(engine_world, writes_leave_a_shared_document_shared)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    shared_fixture_t f = {0};
    ASSERT_TRUE(shared_fixture_open(&f));
    nmo_object_id_t with_state[2] = {0, 0};
    for (int32_t i = 0, found = 0; i < nmo_engine_loaded_object_count(f.engine, f.file) && found < 2;
         i++) {
        nmo_object_id_t id = nmo_engine_loaded_object(f.engine, f.file, i);
        if (nmo_world_get(f.world, id, NMO_CID_OBJECT) != NULL) with_state[found++] = id;
    }
    ASSERT_TRUE(with_state[1] != 0);
    void *state = nmo_world_get_mut(f.world, with_state[0], NMO_CID_OBJECT);
    ASSERT_NOT_NULL(state);
    ASSERT_TRUE(state == nmo_world_get_mut(f.world, with_state[0], NMO_CID_OBJECT));
    nmo_arena_t *arena = nmo_world_arena(f.world, with_state[0]);
    ASSERT_NOT_NULL(arena);
    ASSERT_TRUE(arena == nmo_world_arena(f.world, with_state[1]));
    ASSERT_FALSE(NMO_ARRAY_DATA(eng_module_t, &f.engine->modules)[f.owner].owns_document);
    ASSERT_NULL(nmo_world_arena(f.world, 0));
    ASSERT_NULL(nmo_world_get_mut(f.world, 0, NMO_CID_OBJECT));
    shared_fixture_close(&f);
}

/* A rename of a shared document's object is the world's; the document keeps its name */
TEST(engine_world, a_rename_leaves_a_shared_document_alone)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    shared_fixture_t f = {0};
    ASSERT_TRUE(shared_fixture_open(&f));
    nmo_object_id_t id = named_object(f.engine, f.file);
    ASSERT_TRUE(id != 0);
    char saved[256];
    snprintf(saved, sizeof(saved), "%s", nmo_world_name(f.world, id));
    ASSERT_EQ(NMO_OK, eng_set_object_name(f.engine, id, "Shared rename"));
    ASSERT_FALSE(NMO_ARRAY_DATA(eng_module_t, &f.engine->modules)[f.owner].owns_document);
    ASSERT_STR_EQ("Shared rename", nmo_world_name(f.world, id));
    ASSERT_STR_EQ("Shared rename", nmo_engine_object_name(f.engine, id));
    ASSERT_EQ(id, nmo_engine_object_named(f.engine, "Shared rename", 0));
    ASSERT_EQ(walked_named(f.engine, saved, 0), nmo_engine_object_named(f.engine, saved, 0));
    nmo_object_id_t local = 0;
    const eng_module_t *module = eng_module_of(f.engine, id, &local);
    ASSERT_STR_EQ(saved, nmo_object_get_name(nmo_object_repository_find_by_id(module->repo, local)));
    shared_fixture_close(&f);
}

/* The module cache's document is read only: the frames, renames, writes, copies, creations and
   discards of its objects in an engine leave it as it was loaded */
TEST(engine_world, a_run_leaves_the_cached_document_as_it_was)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    shared_fixture_t f = {0};
    ASSERT_TRUE(shared_fixture_open(&f));
    nmo_document_t *cached = NMO_ARRAY_DATA(eng_module_t, &f.engine->modules)[f.file].shared->document;
    const nmo_type_registry_t *types = nmo_context_get_type_registry(f.loader);
    uint64_t before = document_fingerprint(cached, types);

    nmo_object_id_t entity = 0, arrays[4] = {0};
    int32_t found = 0;
    for (int32_t i = 0; i < nmo_engine_loaded_object_count(f.engine, f.file); i++) {
        nmo_object_id_t id = nmo_engine_loaded_object(f.engine, f.file, i);
        if (entity == 0 && nmo_world_get(f.world, id, NMO_CID_3DENTITY) != NULL) entity = id;
        if (found < 4 && nmo_world_class(f.world, id) == NMO_CID_DATAARRAY) arrays[found++] = id;
    }
    ASSERT_TRUE(entity != 0);
    ASSERT_EQ(4, found);
    nmo_3dentity_state_t *placed = nmo_world_get_mut(f.world, entity, NMO_CID_3DENTITY);
    ASSERT_NOT_NULL(placed);
    placed->world_matrix[12] += 10.0f;
    ASSERT_EQ(NMO_OK, eng_set_object_name(f.engine, arrays[0], "Cached rename"));
    ASSERT_EQ(NMO_OK, nmo_world_set_flags(f.world, arrays[0],
                                          nmo_world_flags(f.world, arrays[0]) |
                                              CK_OBJECT_NOTTOBELISTEDANDSAVED));
    nmo_object_id_t copies[2] = {0};
    ASSERT_EQ(NMO_OK, nmo_engine_copy_objects(f.engine, &arrays[1], 2, true, copies));
    ASSERT_TRUE(copies[0] != 0 && copies[1] != 0);
    ASSERT_NE(0u, eng_create_object(f.engine, NMO_CID_3DENTITY, "Cached creation"));
    ASSERT_TRUE(eng_discard_object(f.engine, arrays[3]));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
    for (int frame = 0; frame < 30; frame++) ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));

    ASSERT_TRUE(before == document_fingerprint(cached, types));
    shared_fixture_close(&f);
}

/* A module cache's files keep no chunks unless its options say so */
TEST(engine_world, a_module_cache_keeps_its_files_without_chunks)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    shared_fixture_t f = {0};
    ASSERT_TRUE(shared_fixture_open(&f));
    ASSERT_FALSE(nmo_document_has_source_chunks(NMO_ARRAY_DATA(eng_module_t, &f.engine->modules)[f.file].shared->document));
    shared_fixture_close(&f);

    nmo_context_t *loader = nmo_context_create(&(nmo_context_desc_t){.data_dir = NMO_TEST_DATA_DIR});
    ASSERT_NOT_NULL(loader);
    nmo_engine_module_cache_t *cache =
        nmo_engine_module_cache_create(loader, &(nmo_engine_file_options_t){.keep_chunks = true});
    ASSERT_NOT_NULL(cache);
    eng_shared_module_t *entry = NULL;
    ASSERT_EQ(NMO_OK, eng_module_cache_load(cache, NMO_TEST_DATA_FILE("Ballance/base.cmo"), &entry));
    ASSERT_TRUE(nmo_document_has_source_chunks(entry->document));
    nmo_engine_module_cache_destroy(cache);
    nmo_context_release(loader);
}

static bool copy_test_file_bytes(const char *src_path, const char *dst_path)
{
    FILE *in = fopen(src_path, "rb");
    if (!in) return false;
    FILE *out = fopen(dst_path, "wb");
    if (!out) {
        fclose(in);
        return false;
    }
    uint8_t buf[8192];
    bool ok = true;
    for (;;) {
        size_t n = fread(buf, 1, sizeof(buf), in);
        if (n > 0 && fwrite(buf, 1, n, out) != n) {
            ok = false;
            break;
        }
        if (n < sizeof(buf)) {
            if (ferror(in)) ok = false;
            break;
        }
    }
    fclose(in);
    if (fclose(out) != 0) ok = false;
    return ok;
}

TEST(engine_world, module_cache_hashes_and_parses_consistent_bytes)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    TEST_REQUIRE_FIXTURE("Nop.cmo");

    const char *scratch_path = NMO_TEST_SCRATCH_FILE("module_cache_toctou_check.cmo");
    ASSERT_TRUE(copy_test_file_bytes(NMO_TEST_DATA_FILE("Ballance/base.cmo"), scratch_path));

    nmo_context_t *loader = nmo_context_create(&(nmo_context_desc_t){.data_dir = NMO_TEST_DATA_DIR});
    ASSERT_NOT_NULL(loader);
    nmo_engine_module_cache_t *cache = nmo_engine_module_cache_create(loader, NULL);
    ASSERT_NOT_NULL(cache);

    eng_shared_module_t *entry_a = NULL;
    eng_shared_module_t *entry_a_again = NULL;
    eng_shared_module_t *entry_b = NULL;
    ASSERT_EQ(NMO_OK, eng_module_cache_load(cache, scratch_path, &entry_a));
    ASSERT_EQ(NMO_OK, eng_module_cache_load(cache, scratch_path, &entry_a_again));
    ASSERT_TRUE(entry_a == entry_a_again);

    size_t base_count = nmo_object_repository_get_count(entry_a->repo);
    ASSERT_TRUE(copy_test_file_bytes(NMO_TEST_DATA_FILE("Nop.cmo"), scratch_path));
    ASSERT_EQ(NMO_OK, eng_module_cache_load(cache, scratch_path, &entry_b));
    ASSERT_TRUE(entry_b != entry_a);
    ASSERT_EQ(base_count, nmo_object_repository_get_count(entry_a->repo));
    ASSERT_TRUE(nmo_object_repository_get_count(entry_b->repo) != base_count);

    nmo_engine_module_cache_destroy(cache);
    nmo_context_release(loader);
    remove(scratch_path);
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

/* An engine over an empty document opens no window */
TEST(engine_world, an_empty_document_takes_no_window)
{
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    nmo_engine_t *engine = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_create(document, NULL, &engine));
    nmo_world_t *world = nmo_engine_world(engine);
    ASSERT_NOT_NULL(world);
    ASSERT_FALSE(nmo_world_has(world, 1));
    nmo_object_id_t *ids = NULL;
    ASSERT_EQ((size_t)0, walk(world, (nmo_world_query_desc_t){0}, &ids));
    free(ids);
    nmo_engine_destroy(engine);
    nmo_document_release(document);
    nmo_context_release(ctx);
}

/* An object the engine discards leaves the world, not its document; its ID stays taken, and
   what reads documents takes the world's answer on whether it is there */
TEST(engine_world, a_discard_leaves_the_world_only)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    world_fixture_t f = {0};
    ASSERT_TRUE(world_fixture_open(&f));
    const eng_module_t *module = &NMO_ARRAY_DATA(eng_module_t, &f.engine->modules)[0];
    nmo_object_id_t id = named_object(f.engine, 0), local = 0;
    ASSERT_TRUE(id != 0);
    ASSERT_TRUE(eng_module_of(f.engine, id, &local) == module);
    nmo_class_id_t cid = nmo_world_class(f.world, id);
    int32_t listed = nmo_engine_loaded_object_count(f.engine, 0);
    ASSERT_NOT_NULL(eng_find_object(f.engine, id));
    ASSERT_TRUE(eng_discard_object(f.engine, id));
    ASSERT_FALSE(nmo_world_has(f.world, id));
    /* The document keeps it, and no reader takes that for presence */
    ASSERT_NOT_NULL(nmo_object_repository_find_by_id(module->repo, local));
    ASSERT_NULL(eng_find_object(f.engine, id));
    nmo_object_id_t *ids = NULL;
    size_t n = eng_objects_of_class(f.engine, (uint32_t)cid, &ids);
    for (size_t i = 0; i < n; i++) ASSERT_TRUE(ids[i] != id);
    nmo_free(f.engine->host_allocator, ids);
    ASSERT_EQ(listed, nmo_engine_loaded_object_count(f.engine, 0));
    ASSERT_FALSE(eng_discard_object(f.engine, id));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_world_remove(f.world, 0));
    world_fixture_close(&f);
}

#if defined(NMO_ENGINE_GUARD_DOCUMENTS) && !defined(_WIN32)
/* NMO_ENGINE_GUARD_DOCUMENTS: a document that changed while an engine borrowed it stops the
   process at nmo_engine_destroy */
TEST(engine_world, the_guard_stops_at_a_changed_document)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    fflush(NULL);
    pid_t child = fork();
    ASSERT_TRUE(child >= 0);
    if (child == 0) {
        world_fixture_t f = {0};
        if (!world_fixture_open(&f)) _exit(2);
        nmo_object_id_t id = named_object(f.engine, 0), local = 0;
        const eng_module_t *host = eng_module_of(f.engine, id, &local);
        nmo_object_t *object = host != NULL ? nmo_object_repository_find_by_id(host->repo, local) : NULL;
        if (object == NULL || nmo_object_set_name(object, "Changed under the engine") != NMO_OK) _exit(3);
        nmo_engine_destroy(f.engine); /* aborts */
        _exit(0);
    }
    int status = 0;
    ASSERT_EQ(child, waitpid(child, &status, 0));
    ASSERT_TRUE(WIFSIGNALED(status));
    ASSERT_EQ(SIGABRT, WTERMSIG(status));
}
#endif

/* The engine borrows the host's document as it is: no clone, the world's names are the
   document's, and a run leaves it as it was */
TEST(engine_world, the_host_document_is_borrowed)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    world_fixture_t f = {0};
    ASSERT_TRUE(world_fixture_open(&f));
    const nmo_type_registry_t *types = nmo_context_get_type_registry(f.ctx);
    uint64_t before = document_fingerprint(f.document, types);
    const eng_module_t *host = &NMO_ARRAY_DATA(eng_module_t, &f.engine->modules)[0];
    ASSERT_TRUE(host->document == f.document);
    ASSERT_FALSE(host->owns_document);
    ASSERT_TRUE(host->repo == nmo_document_get_repository(f.document));
    nmo_object_id_t id = named_object(f.engine, 0), local = 0;
    ASSERT_TRUE(id != 0 && eng_module_of(f.engine, id, &local) == host);
    const nmo_object_t *object = nmo_object_repository_find_by_id(host->repo, local);
    ASSERT_NOT_NULL(object);
    ASSERT_TRUE(nmo_world_name(f.world, id) == nmo_object_get_name(object));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
    for (int frame = 0; frame < 30; frame++) ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(NMO_OK, eng_set_object_name(f.engine, id, "Renamed in the world"));
    ASSERT_TRUE(before == document_fingerprint(f.document, types));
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

TEST(engine_world, effective_name_index_covers_inheritance_hide_renames_deletion_and_checkpoints)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    world_fixture_t f = {0};
#ifdef NMO_HAS_CHECKPOINTS
    f.ctx = nmo_context_create(&(nmo_context_desc_t){.data_dir = NMO_TEST_DATA_DIR});
    ASSERT_NOT_NULL(f.ctx);
    ASSERT_EQ(NMO_OK, nmo_document_load_file(f.ctx, NMO_TEST_DATA_FILE("Ballance/base.cmo"), NULL, &f.document));
    ASSERT_EQ(NMO_OK, nmo_engine_create_with_region(f.document, NULL, 64u * 1024u * 1024u, &f.engine));
    f.world = nmo_engine_world(f.engine);
    ASSERT_NOT_NULL(f.world);
#else
    ASSERT_TRUE(world_fixture_open(&f));
#endif

    nmo_object_id_t param_id = f.engine->params.count > 0 ? NMO_ARRAY_DATA(eng_param_t, &f.engine->params)[0].id : 0u;
    int32_t target_node = -1;
    for (size_t i = 0; i < f.engine->nodes.count; i++) {
        if (NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[i].pin_count > 0) {
            target_node = (int32_t)i;
            break;
        }
    }
    ASSERT_TRUE(param_id != 0 && target_node >= 0);
    const eng_param_t *pin = eng_node_param(f.engine, NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[target_node].first_pin,
                                            NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[target_node].pin_count, 0);
    ASSERT_NOT_NULL(pin);
    nmo_object_id_t pin_id = pin->id;

    const char *shared = "EffectiveShared";
    nmo_object_id_t g0 = eng_create_runtime_object(f.engine, NMO_CID_GROUP, shared);
    nmo_object_id_t e0 = eng_create_runtime_object(f.engine, NMO_CID_3DENTITY, shared);
    nmo_object_id_t o0 = eng_create_runtime_object(f.engine, NMO_CID_3DOBJECT, shared);
    ASSERT_TRUE(g0 != 0 && e0 != 0 && o0 != 0);

    ASSERT_EQ(g0, nmo_engine_object_named(f.engine, shared, 0));
    ASSERT_EQ(g0, nmo_engine_object_named(f.engine, shared, NMO_CID_BEOBJECT));
    ASSERT_EQ(e0, nmo_engine_object_named(f.engine, shared, NMO_CID_3DENTITY));
    ASSERT_EQ(o0, nmo_engine_object_named(f.engine, shared, NMO_CID_3DOBJECT));

    ASSERT_EQ(NMO_OK, nmo_world_set_hidden(f.world, g0, true));
    ASSERT_EQ(e0, nmo_engine_object_named(f.engine, shared, 0));
    ASSERT_EQ(e0, nmo_engine_object_named(f.engine, shared, NMO_CID_BEOBJECT));
    ASSERT_EQ(NMO_OK, nmo_world_set_hidden(f.world, g0, false));
    ASSERT_EQ(g0, nmo_engine_object_named(f.engine, shared, 0));

    const eng_param_t *pin_source = eng_param_real_source(f.engine, (eng_param_t *)pin);
    nmo_engine_block_t blk = {f.engine, target_node};
    const char *pin_renamed = "BlockRenamedPin";
    ASSERT_TRUE(nmo_engine_block_rename_input_sources(&blk, 1u, &pin_renamed));
    if (pin_source != NULL && pin_source->id < pin_id && nmo_world_has(f.world, pin_source->id)) {
        ASSERT_EQ(pin_source->id, nmo_engine_object_named(f.engine, pin_renamed, 0));
    } else {
        ASSERT_EQ(pin_id, nmo_engine_object_named(f.engine, pin_renamed, 0));
    }
    ASSERT_EQ(pin_id, nmo_engine_object_named(f.engine, pin_renamed, NMO_CID_PARAMETERIN));

    ASSERT_EQ(NMO_OK, nmo_world_set_name(f.world, g0, "GroupMoved"));
    ASSERT_EQ(e0, nmo_engine_object_named(f.engine, shared, 0));
    ASSERT_EQ(g0, nmo_engine_object_named(f.engine, "GroupMoved", NMO_CID_GROUP));
    ASSERT_EQ(NMO_OK, nmo_world_set_name(f.world, g0, shared));

    ASSERT_EQ(NMO_OK, nmo_world_set_hidden(f.world, g0, true));
    ASSERT_EQ(NMO_OK, nmo_world_remove(f.world, g0));
    ASSERT_EQ(e0, nmo_engine_object_named(f.engine, shared, 0));
    ASSERT_EQ(0u, nmo_engine_object_named(f.engine, shared, NMO_CID_GROUP));

#ifdef NMO_HAS_CHECKPOINTS
    nmo_region_image_t *snap = nmo_region_image_create(f.engine->runtime_region);
    ASSERT_NOT_NULL(snap);
    nmo_object_id_t o1 = eng_create_runtime_object(f.engine, NMO_CID_GROUP, "TempBranchGroup");
    ASSERT_TRUE(o1 != 0);
    ASSERT_EQ(o1, nmo_engine_object_named(f.engine, "TempBranchGroup", NMO_CID_GROUP));
    ASSERT_EQ(NMO_OK, nmo_world_set_name(f.world, e0, "EntityTemp"));
    ASSERT_EQ(o0, nmo_engine_object_named(f.engine, shared, 0));
    ASSERT_EQ(NMO_OK, nmo_world_remove(f.world, o0));
    ASSERT_EQ(0u, nmo_engine_object_named(f.engine, shared, 0));

    ASSERT_EQ(NMO_OK, nmo_memory_region_restore(f.engine->runtime_region, snap));
    ASSERT_EQ(e0, nmo_engine_object_named(f.engine, shared, 0));
    ASSERT_EQ(o0, nmo_engine_object_named(f.engine, shared, NMO_CID_3DOBJECT));
    ASSERT_EQ(0u, nmo_engine_object_named(f.engine, "TempBranchGroup", 0));
    ASSERT_EQ(0u, nmo_engine_object_named(f.engine, "EntityTemp", 0));
    ASSERT_EQ(pin_id, nmo_engine_object_named(f.engine, pin_renamed, NMO_CID_PARAMETERIN));
    nmo_region_image_destroy(snap);
#endif

    world_fixture_close(&f);
}

typedef struct custom_kind_counter {
    int count;
} custom_kind_counter_t;

static uint32_t g_kind_hits[40];

static bool custom_kind_prepare_create(nmo_engine_t *engine)
{
    (void)engine;
    return true;
}

static bool custom_kind_auto(nmo_engine_t *engine, nmo_object_id_t id)
{
    (void)engine;
    (void)id;
    return false;
}

static void custom_kind_created_35(nmo_engine_t *engine, nmo_object_id_t id)
{
    (void)engine;
    (void)id;
    g_kind_hits[35]++;
}

TEST(engine_world, object_kinds_scale_past_thirty)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    world_fixture_t f = {0};
    ASSERT_TRUE(world_fixture_open(&f));
    eng_object_kind_t extra[36];
    memset(extra, 0, sizeof(extra));
    memset(g_kind_hits, 0, sizeof(g_kind_hits));
    for (int i = 0; i < 36; i++) {
        extra[i].class_id = NMO_CID_3DENTITY;
        extra[i].prepare_create = custom_kind_prepare_create;
        extra[i].automatic = custom_kind_auto;
        if (i == 35) extra[i].created = custom_kind_created_35;
        ASSERT_EQ(NMO_OK, eng_add_object_kind(f.engine, &extra[i]));
    }
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    nmo_object_id_t e = nmo_engine_object_create(f.engine, NMO_CID_3DENTITY, "Kind36Entity", false);
    ASSERT_NE(0u, e);
    ASSERT_EQ(1u, g_kind_hits[35]);
    world_fixture_close(&f);
}

#ifdef NMO_HAS_CHECKPOINTS
static void count_region_removal(void *user, nmo_world_t *world, nmo_object_id_t id, void *data)
{
    unsigned *seen = user;
    if (nmo_world_has(world, id) && *(unsigned *)data == id) ++*seen;
}

TEST(engine_world, region_teardown_runs_remaining_component_hooks_once)
{
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    nmo_engine_t *engine = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_create_with_region(document, NULL, 4u * 1024u * 1024u, &engine));
    nmo_world_t *world = nmo_engine_world(engine);
    unsigned seen = 0;
    nmo_component_id_t component;
    const nmo_component_desc_t desc = {
        .kind = NMO_COMPONENT_SPARSE, .size = sizeof(unsigned), .align = _Alignof(unsigned),
        .hooks = {.user = &seen, .remove = count_region_removal},
    };
    ASSERT_EQ(NMO_OK, nmo_world_register_component(world, &desc, &component));
    nmo_object_id_t first;
    ASSERT_EQ(NMO_OK, nmo_world_reserve(world, 128, &first));
    for (nmo_object_id_t id = first; id < first + 128; ++id) {
        ASSERT_EQ(NMO_OK, nmo_world_add(world, id, NMO_CID_3DENTITY, "Repeated"));
        unsigned *data = nmo_world_sparse_ensure(world, id, component);
        ASSERT_NOT_NULL(data);
        *data = id;
    }
    ASSERT_EQ(NMO_OK, nmo_world_remove(world, first + 63));
    ASSERT_EQ(1u, seen);
    nmo_engine_destroy(engine);
    ASSERT_EQ(128u, seen);
    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(engine_world, ten_thousand_cycle_churn_holds_steady_watermark)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    world_fixture_t f = {0};
    f.ctx = nmo_context_create(&(nmo_context_desc_t){.data_dir = NMO_TEST_DATA_DIR});
    ASSERT_NOT_NULL(f.ctx);
    ASSERT_EQ(NMO_OK, nmo_document_load_file(f.ctx, NMO_TEST_DATA_FILE("Ballance/base.cmo"),
                                             NULL, &f.document));
    ASSERT_EQ(NMO_OK, nmo_engine_create_with_region(f.document, NULL, 64u * 1024u * 1024u, &f.engine));
    f.world = nmo_engine_world(f.engine);
    ASSERT_NOT_NULL(f.world);
    ASSERT_NOT_NULL(f.engine->runtime_region);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));

    /* Find an existing mesh object for CoW mutation checks and create a host block for port slices. */
    nmo_object_id_t mesh_id = 0u;
    nmo_world_iter_t it;
    nmo_world_query_begin(f.world, &(nmo_world_query_desc_t){.class_id = NMO_CID_MESH}, &it);
    if (nmo_world_query_next(&it) && it.count > 0) mesh_id = it.ids[0];
    ASSERT_NE(0u, mesh_id);
    const nmo_type_descriptor_t *mesh_type =
        nmo_type_query_find_by_class_id(f.engine->types, NMO_CID_MESH);
    uint16_t vertices_field = UINT16_MAX;
    if (mesh_type != NULL) {
        for (size_t i = 0; i < mesh_type->field_count; i++) {
            if (strcmp(mesh_type->fields[i].name, "vertices") == 0) {
                vertices_field = (uint16_t)i;
                break;
            }
        }
    }
    ASSERT_NE(UINT16_MAX, vertices_field);

    size_t warmup_used = 0u, warmup_ckpt_bytes = 0u, final_ckpt_bytes = 0u;
    for (int cycle = 0; cycle < 10000; cycle++) {
        nmo_object_id_t parent = nmo_engine_object_create(f.engine, NMO_CID_3DENTITY, "ChurnP", false);
        nmo_object_id_t child = nmo_engine_object_create(f.engine, NMO_CID_3DENTITY, "ChurnC", false);
        nmo_object_id_t group = nmo_engine_object_create(f.engine, NMO_CID_GROUP, "ChurnG", false);
        ASSERT_TRUE(parent != 0 && child != 0 && group != 0);
        ASSERT_TRUE(eng_entity_set_parent(f.engine, eng_entity_index(f.engine, child),
                                          eng_entity_index(f.engine, parent), false));
        ASSERT_EQ(NMO_OK, nmo_engine_object_rename(f.engine, parent, "ChurnRenamed"));
        ASSERT_EQ(parent, nmo_engine_object_named(f.engine, "ChurnRenamed", NMO_CID_3DENTITY));

        uint32_t idx_slice = eng_alloc_indexes(f.engine, (uint32_t)(1u << (cycle % 5)));
        ASSERT_NE(UINT32_MAX, idx_slice);
        eng_free_indexes(f.engine, idx_slice);

        nmo_engine_destroy_object(f.engine, child);
        nmo_engine_destroy_object(f.engine, parent);
        nmo_engine_destroy_object(f.engine, group);

        if (cycle == 1500 || cycle == 5000 || cycle == 9999) {
            uint8_t *verts = nmo_world_buffer_mut(f.world, mesh_id, NMO_CID_MESH, vertices_field);
            if (verts != NULL) verts[0] ^= 1u;
            nmo_engine_checkpoint_t *ckpt = NULL;
            ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, 0u, &ckpt));
            ASSERT_NOT_NULL(ckpt);
            nmo_engine_checkpoint_stats_t stats = nmo_engine_checkpoint_stats(ckpt);
            ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, ckpt));
            nmo_engine_checkpoint_destroy(ckpt);

            size_t used = nmo_memory_region_used(f.engine->runtime_region);
            if (cycle == 1500) {
                warmup_used = used;
                warmup_ckpt_bytes = stats.engine_bytes;
            } else if (cycle == 9999) {
                final_ckpt_bytes = stats.engine_bytes;
                /* 10k churn cycles must hold flat page/segment/slot watermarks (<= 1 extra index page slack). */
                ASSERT_LE(used, warmup_used + 64u * 1024u);
                ASSERT_LE(final_ckpt_bytes, warmup_ckpt_bytes + 64u * 1024u);
            }
        }
    }
    world_fixture_close(&f);
}
#endif

TEST_MAIN_BEGIN()
    REGISTER_TEST(engine_world, object_kinds_scale_past_thirty);
#ifdef NMO_HAS_CHECKPOINTS
    REGISTER_TEST(engine_world, region_teardown_runs_remaining_component_hooks_once);
    REGISTER_TEST(engine_world, ten_thousand_cycle_churn_holds_steady_watermark);
#endif
    REGISTER_TEST(engine_world, effective_name_index_covers_inheritance_hide_renames_deletion_and_checkpoints);
    REGISTER_TEST(engine_world, exact_class_walks_match_objects_of_class);
    REGISTER_TEST(engine_world, derived_class_walk_concatenates_classes_in_order);
    REGISTER_TEST(engine_world, records_and_layers_match_object_lookups);
    REGISTER_TEST(engine_world, references_match_eng_object_ref);
    REGISTER_TEST(engine_world, a_second_load_references_its_own_window);
    REGISTER_TEST(engine_world, files_the_engine_loads_keep_no_chunks);
    REGISTER_TEST(engine_world, a_second_load_reads_its_locals_with_its_ids);
REGISTER_TEST(engine_world, a_second_load_reads_its_outputs_with_its_ids);
    REGISTER_TEST(engine_world, a_copy_keeps_its_graph_states_in_the_world);
    REGISTER_TEST(engine_world, a_rename_leaves_the_document_alone);
    REGISTER_TEST(engine_world, a_lookup_by_name_matches_a_walk);
#ifdef NMO_HAS_CHECKPOINTS
    REGISTER_TEST(engine_world, writes_leave_a_shared_document_shared);
    REGISTER_TEST(engine_world, a_rename_leaves_a_shared_document_alone);
    REGISTER_TEST(engine_world, a_run_leaves_the_cached_document_as_it_was);
    REGISTER_TEST(engine_world, a_module_cache_keeps_its_files_without_chunks);
    REGISTER_TEST(engine_world, module_cache_hashes_and_parses_consistent_bytes);
    REGISTER_TEST(engine_world, objects_made_at_run_time_take_world_ids);
#endif
    REGISTER_TEST(engine_world, writes_reach_the_same_object);
    REGISTER_TEST(engine_world, ranged_walk_keeps_only_its_ids);
    REGISTER_TEST(engine_world, every_class_walks_in_engine_order);
    REGISTER_TEST(engine_world, an_empty_document_takes_no_window);
    REGISTER_TEST(engine_world, a_discard_leaves_the_world_only);
    REGISTER_TEST(engine_world, the_host_document_is_borrowed);
#if defined(NMO_ENGINE_GUARD_DOCUMENTS) && !defined(_WIN32)
    REGISTER_TEST(engine_world, the_guard_stops_at_a_changed_document);
#endif
    REGISTER_TEST(engine_world, no_world_answers_nothing);
TEST_MAIN_END()
