#include "engine_fixture.h"

#include "document/nmo_document_save.h"
#include "object/builtin/nmo_group_schemas.h"
#include "object/builtin/nmo_level_schemas.h"
#include "object/builtin/nmo_parameterlocal_schemas.h"
#include "object/builtin/nmo_parameteroperation_schemas.h"
#include "object/builtin/nmo_scene_schemas.h"
#include "object/nmo_ref.h"
#include "object/nmo_object_edit.h"
#include "object/nmo_serialize_context.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_operations.h"
#include "type/nmo_type_guids.h"
#include "../../src/engine/engine_internal.h"

#include <stdio.h>

#define GUID_NOP NMO_GUID(0x302561c4, 0x0d282980)
#define GUID_OBJECT_LOAD NMO_GUID(0x7bd977d7, 0x26396c0c)
#define GUID_TEXTURE_LOAD NMO_GUID(0x00e85ab1, 0x312a731c)
#define GUID_OBJECT_CREATE NMO_GUID(0x271538e6, 0x2fae49ac)
#define GUID_ADD_TO_GROUP NMO_GUID(0x00024125, 0x785420ab)
#define GUID_FILL_GROUP_BY_CLASS NMO_GUID(0x4445257b, 0x70016c57)

/* The files the engine loads, from the scratch directory */
static const char *resolve_scratch(void *user_data, const char *name)
{
    static char path[512];
    (void)user_data;
    int length = snprintf(path, sizeof(path), "%s/%s", NMO_TEST_SCRATCH_DIR, name);
    return length > 0 && (size_t)length < sizeof(path) ? path : NULL;
}

TEST(engine_loading, file_io_activation_and_wait_survive_until_a_reset)
{
    engine_fixture_t source;
    fixture_begin(&source);
    nmo_beobject_state_t *owner = fixture_state(&source, source.owner_id);
    ASSERT_NOT_NULL(owner);
    owner->has_single_activity = true;
    owner->single_activity_flags = CK_SCENEOBJECT_START_ACTIVATE;
    nmo_object_id_t waiter = fixture_block(&source, GUID_NOP, "Saved Waiter");
    ASSERT_TRUE(waiter != 0);
    fixture_link(&source, source.script_in, BLOCK_IN(&source, waiter, 0), 0);
    nmo_behaviorio_state_t *input = fixture_state(&source, source.script_in);
    nmo_behavior_state_t *child = fixture_state(&source, waiter);
    ASSERT_NOT_NULL(input);
    ASSERT_NOT_NULL(child);
    input->old_flags |= NMO_BEHAVIORIO_OLD_ACTIVE;
    child->flags |= CKBEHAVIOR_WAITSFORMESSAGE;
    fixture_commit(&source, NULL);
    ASSERT_EQ(NMO_OK, nmo_document_save_file(source.document, resolve_scratch(NULL, "saved-io.nmo"), NULL));
    fixture_end(&source);

    engine_fixture_t host;
    fixture_begin_document(&host);
    fixture_begin_edit(&host);
    fixture_commit(&host, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(host.engine, NMO_ENGINE_START_NONE));
    nmo_engine_set_file_resolver(host.engine, resolve_scratch, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_load(host.engine, "saved-io.nmo", true, NULL));
    nmo_object_id_t script = nmo_engine_object_named(host.engine, "Script", NMO_CID_BEHAVIOR);
    ASSERT_TRUE(script != 0 && script != host.script_id);
    waiter = nmo_engine_object_named(host.engine, "Saved Waiter", NMO_CID_BEHAVIOR);
    nmo_object_id_t port = nmo_engine_object_named(host.engine, "Start", NMO_CID_BEHAVIORIO);
    ASSERT_TRUE(nmo_engine_io_is_active(host.engine, port));
    ASSERT_TRUE((nmo_engine_behavior_flags(host.engine, waiter) & CKBEHAVIOR_WAITSFORMESSAGE) != 0);
    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(host.engine, script, true, false));
    ASSERT_EQ(NMO_OK, nmo_engine_step(host.engine, 16));
    ASSERT_EQ(1u, runs(&host, waiter));
    ASSERT_TRUE(nmo_engine_behavior_is_active(host.engine, script));
    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(host.engine, script, true, true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(host.engine, 16));
    ASSERT_EQ(2u, runs(&host, waiter));
    ASSERT_FALSE(nmo_engine_behavior_is_active(host.engine, script));
    fixture_end(&host);
}

static void save_budget_file(const char *name, int32_t budget, int mode)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    if (mode != 0) fixture_install_behavior_budget(&f, budget, mode == 1);
    ASSERT_EQ(NMO_OK, nmo_session_borrow_document(f.session, &f.document));
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", NMO_TEST_SCRATCH_DIR, name);
    ASSERT_EQ(NMO_OK, nmo_document_save_file(f.document, path, NULL));
    fixture_end(&f);
}

TEST(engine_loading, manager_budget_records_override_in_load_order_and_absence_preserves_it)
{
    const char *names[] = {"budget2.nmo", "budget4.nmo", "budget_absent.nmo", "budget_null.nmo"};
    save_budget_file(names[0], 2, 1);
    save_budget_file(names[1], 4, 1);
    save_budget_file(names[2], 0, 0);
    save_budget_file(names[3], 0, 2);
    for (unsigned override = 0; override < 2; override++) {
        engine_fixture_t f;
        fixture_begin(&f);
        nmo_object_id_t loop = fixture_block(&f, GUID_NOP, "Loop");
        fixture_link(&f, f.script_in, BLOCK_IN(&f, loop, 0), 0);
        fixture_link(&f, BLOCK_OUT(&f, loop, 0), BLOCK_IN(&f, loop, 0), 0);
        nmo_engine_options_t options = nmo_engine_options_default();
        if (override) options.max_iterations = 5;
        fixture_commit(&f, &options);
        nmo_engine_set_file_resolver(f.engine, resolve_scratch, NULL);
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        const uint64_t expected[] = {3, 5, 5, 8001};
        for (unsigned i = 0; i < 4; i++) {
            int32_t module = -1;
            ASSERT_EQ(NMO_OK, nmo_engine_load(f.engine, names[i], false, &module));
            ASSERT_TRUE(module >= 0);
            uint64_t before = runs(&f, loop);
            ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
            ASSERT_EQ(override ? 6u : expected[i], runs(&f, loop) - before);
        }
        fixture_end(&f);
    }
}

/*
 * Save "loaded.nmo": an entity "Loaded" saved to start active, with a
 * script "Loaded Script" saved to start active and reset, and one block.
 */
static void save_loaded_file(void)
{
    engine_fixture_t g;
    fixture_begin_document(&g);
    nmo_object_t *owner = nmo_object_repository_find_by_id(g.repo, g.owner_id);
    ASSERT_NOT_NULL(owner);
    ASSERT_EQ(NMO_OK, nmo_object_set_name(owner, "Loaded"));
    g.script_id = fixture_add_script(&g, "Loaded Script", &g.script_in);
    ASSERT_TRUE(g.script_id != 0);
    nmo_beobject_state_t *be = (nmo_beobject_state_t *)fixture_state(&g, g.owner_id);
    nmo_behavior_state_t *script = (nmo_behavior_state_t *)fixture_state(&g, g.script_id);
    ASSERT_TRUE(be != NULL && script != NULL);
    be->has_single_activity = 1;
    be->single_activity_flags = CK_SCENEOBJECT_START_ACTIVATE;
    script->has_single_activity = true;
    script->single_activity_flags = CK_SCENEOBJECT_START_ACTIVATE | CK_SCENEOBJECT_START_RESET;
    fixture_begin_edit(&g);
    nmo_object_id_t nop = fixture_block(&g, GUID_NOP, "Nop");
    ASSERT_TRUE(nop != 0);
    fixture_link(&g, g.script_in, BLOCK_IN(&g, nop, 0), 0);
    fixture_commit(&g, NULL);
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", NMO_TEST_SCRATCH_DIR, "loaded.nmo");
    ASSERT_EQ(NMO_OK, nmo_document_save_file(g.document, path, NULL));
    fixture_end(&g);
}

/* The engine ID of the script named `name`; 0 when there is none. */
static nmo_object_id_t script_named(engine_fixture_t *f, const char *name)
{
    for (int32_t i = 0; i < nmo_engine_script_count(f->engine); i++) {
        nmo_object_id_t id = nmo_engine_script_id(f->engine, i);
        const char *script_name = nmo_engine_object_name(f->engine, id);
        if (script_name != NULL && strcmp(script_name, name) == 0) {
            return id;
        }
    }
    return 0;
}

TEST(engine_loading, object_load_adds_the_file_to_the_level)
{
    save_loaded_file();
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t load = fixture_block(&f, GUID_OBJECT_LOAD, "Load");
    nmo_object_id_t missing = fixture_block(&f, GUID_OBJECT_LOAD, "Missing");
    nmo_object_id_t loaded = fixture_block(&f, GUID_NOP, "Loaded");
    nmo_object_id_t failed = fixture_block(&f, GUID_NOP, "Failed");
    ASSERT_TRUE(load != 0 && missing != 0 && loaded != 0 && failed != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, load, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, load, 0), BLOCK_IN(&f, loaded, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, loaded, 0), BLOCK_IN(&f, missing, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, missing, 2), BLOCK_IN(&f, failed, 0), 0);
    fixture_input_value(&f, BLOCK_PIN(&f, load, 0), "loaded.nmo", sizeof("loaded.nmo"));
    fixture_input_int(&f, BLOCK_PIN(&f, load, 2), NMO_CID_3DENTITY);
    fixture_input_value(&f, BLOCK_PIN(&f, missing, 0), "none.nmo", sizeof("none.nmo"));
    fixture_commit(&f, NULL);
    nmo_engine_set_file_resolver(f.engine, resolve_scratch, NULL);
    ASSERT_EQ(0, script_named(&f, "Loaded Script"));

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, loaded));
    ASSERT_EQ(1u, runs(&f, failed));
    ASSERT_STR_EQ("loaded.nmo", nmo_engine_loaded_file_name(f.engine, 1));
    /* The master object: the root entity of the filter class, with an engine ID of its own */
    uint32_t master = 0;
    read_value(&f, BLOCK_POUT(&f, load, 1), &master, sizeof(master));
    ASSERT_TRUE(master != 0 && master != f.owner_id);
    ASSERT_STR_EQ("Loaded", nmo_engine_object_name(f.engine, master));

    /* Added to the level as saved: active now, its script runs from the next frame */
    nmo_object_id_t script = script_named(&f, "Loaded Script");
    ASSERT_TRUE(script != 0);
    ASSERT_EQ(0u, runs(&f, script));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_TRUE(nmo_engine_object_is_active(f.engine, master));
    ASSERT_EQ(1u, runs(&f, script));
    fixture_end(&f);
}

/* The level scene of the document: `count` objects starting with `flags` */
static void add_level_scene(engine_fixture_t *f, const nmo_object_id_t *ids,
                            const uint32_t *flags, size_t count, nmo_object_id_t *out_level)
{
    nmo_object_id_t level_id = fixture_create(f, NMO_CID_LEVEL, "Level");
    nmo_level_state_t *level = (nmo_level_state_t *)fixture_state(f, level_id);
    ASSERT_NOT_NULL(level);
    nmo_scene_state_t scene;
    memset(&scene, 0, sizeof(scene));
    ASSERT_EQ(NMO_OK, nmo_scene_vtable.create(&scene, NULL, NULL));
    scene.level = nmo_ref_from_id(level_id);
    nmo_scene_object_desc_t *descs = NULL;
    ASSERT_EQ(NMO_OK, nmo_array_extend(&scene.object_descs, count, (void **)&descs));
    for (size_t i = 0; i < count; i++) {
        descs[i].ref = nmo_ref_from_id(ids[i] != 0 ? ids[i] : level_id);
        descs[i].flags = flags[i];
    }
    nmo_arena_t *arena = nmo_session_get_arena(f->session);
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = NMO_CID_SCENE;
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_serialize_context_t context =
        nmo_serialize_context_create(arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_scene_serialize(&scene, chunk, NULL, &context));
    nmo_chunk_close(chunk);
    nmo_scene_vtable.destroy(&scene, NULL, NULL);
    level->level_scene_chunk = chunk;
    if (out_level != NULL) *out_level = level_id;
}

TEST(engine_loading, object_load_reset_clears_and_publishes_the_loaded_collection)
{
    save_loaded_file();
    engine_fixture_t f;
    fixture_begin_document(&f);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    const nmo_object_id_t objects[] = {f.owner_id, f.script_id};
    const uint32_t flags[] = {CK_SCENEOBJECT_START_ACTIVATE, CK_SCENEOBJECT_START_ACTIVATE};
    add_level_scene(&f, objects, flags, 2, NULL);
    fixture_begin_edit(&f);
    nmo_object_id_t block = fixture_block(&f, GUID_OBJECT_LOAD, "Load");
    nmo_object_id_t output = BLOCK_POUT(&f, block, 0), copy = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_OBJECTARRAY, "Copy", &copy));
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, output, copy));
    fixture_link(&f, f.script_in, BLOCK_IN(&f, block, 0), 0);
    fixture_input_value(&f, BLOCK_PIN(&f, block, 0), "loaded.nmo", sizeof("loaded.nmo"));
    fixture_commit(&f, NULL);
    nmo_engine_set_file_resolver(f.engine, resolve_scratch, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1));
    const void *data = NULL;
    size_t before = 0, forwarded = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_param_value(f.engine, output, &data, &before, NULL));
    ASSERT_EQ(sizeof(nmo_object_id_t), before);
    nmo_object_id_t loaded = 0;
    memcpy(&loaded, data, sizeof(loaded));
    ASSERT_STR_EQ("Loaded", nmo_engine_object_name(f.engine, loaded));
    ASSERT_TRUE(script_named(&f, "Loaded Script") != 0);
    ASSERT_EQ(NMO_OK, nmo_engine_param_value(f.engine, copy, &data, &forwarded, NULL));
    ASSERT_EQ(before, forwarded);

    ASSERT_EQ(NMO_OK, nmo_engine_reset(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_param_value(f.engine, output, &data, &before, NULL));
    ASSERT_EQ(0u, before);
    ASSERT_EQ(NMO_OK, nmo_engine_param_value(f.engine, copy, &data, &forwarded, NULL));
    ASSERT_EQ(0u, forwarded);
    fixture_end(&f);
}

static void make_secondary(engine_fixture_t *f, nmo_object_id_t level_id, const char *name,
                           const nmo_object_id_t *ids, size_t count, nmo_object_id_t *out_scene)
{
    nmo_object_id_t id = fixture_create(f, NMO_CID_SCENE, name);
    nmo_scene_state_t *scene = fixture_state(f, id);
    nmo_level_state_t *level = fixture_state(f, level_id);
    ASSERT_NOT_NULL(scene);
    ASSERT_NOT_NULL(level);
    scene->level = nmo_ref_from_id(level_id);
    nmo_ref_t *scene_ref = NULL;
    ASSERT_EQ(NMO_OK, nmo_array_extend(&level->scene_ids, 1, (void **)&scene_ref));
    *scene_ref = nmo_ref_from_id(id);
    nmo_scene_object_desc_t *members = NULL;
    ASSERT_EQ(NMO_OK, nmo_array_extend(&scene->object_descs, count, (void **)&members));
    for (size_t i = 0; i < count; i++) {
        members[i].ref = nmo_ref_from_id(ids[i]);
        members[i].flags = CK_SCENEOBJECT_START_ACTIVATE | CK_SCENEOBJECT_START_RESET;
    }
    if (out_scene != NULL) *out_scene = id;
}

static void add_loader(engine_fixture_t *f, const char *name, bool add_to_scene)
{
    nmo_object_id_t load = fixture_block(f, GUID_OBJECT_LOAD, "Load");
    ASSERT_TRUE(load != 0);
    fixture_link(f, f->script_in, BLOCK_IN(f, load, 0), 0);
    fixture_input_value(f, BLOCK_PIN(f, load, 0), name, strlen(name) + 1);
    fixture_input_int(f, BLOCK_PIN(f, load, 3), add_to_scene);
}

static void loader_host(engine_fixture_t *f, const char *name, bool add_to_scene,
                        nmo_object_id_t *out_level)
{
    fixture_begin_document(f);
    f->script_id = fixture_add_script(f, "Loader Script", &f->script_in);
    nmo_object_id_t ids[] = {f->owner_id, f->script_id};
    uint32_t flags[] = {CK_SCENEOBJECT_START_ACTIVATE, CK_SCENEOBJECT_START_ACTIVATE};
    nmo_object_id_t level = 0, scene = 0;
    add_level_scene(f, ids, flags, 2, &level);
    make_secondary(f, level, "Current Secondary", ids, 2, &scene);
    nmo_level_state_t *state = fixture_state(f, level);
    state->current_scene = nmo_ref_from_id(scene);
    fixture_begin_edit(f);
    add_loader(f, name, add_to_scene);
    fixture_commit(f, NULL);
    nmo_engine_set_file_resolver(f->engine, resolve_scratch, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f->engine, NMO_ENGINE_START_SCENE_DEFAULT));
    ASSERT_EQ(scene, eng_current_scene_id(f->engine));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f->engine, 16));
    ASSERT_TRUE(nmo_engine_loaded_file_name(f->engine, 1) != NULL);
    if (out_level != NULL) *out_level = level;
}

TEST(engine_loading, object_load_joins_the_current_secondary_scene_only_when_requested)
{
    save_loaded_file();
    for (unsigned add = 0; add < 2; add++) {
        engine_fixture_t f;
        loader_host(&f, "loaded.nmo", add != 0, NULL);
        nmo_object_id_t object = nmo_engine_object_named(f.engine, "Loaded", NMO_CID_3DENTITY);
        nmo_object_id_t script = script_named(&f, "Loaded Script");
        ASSERT_TRUE(object != 0 && script != 0);
        ASSERT_TRUE(eng_scene_contains(&f.engine->level_scene, object));
        ASSERT_TRUE(eng_scene_contains(&f.engine->level_scene, script));
        ASSERT_EQ(add != 0, eng_in_scene(f.engine, object));
        ASSERT_EQ(add != 0, eng_in_scene(f.engine, script));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
        ASSERT_EQ(add, runs(&f, script));
        fixture_end(&f);
    }
}

/* CKScene::AddObject saves an initial value of any object saved with INTERNAL_IC, so a 2D
   entity (of which the engine keeps no matrix, array or material) joins with one too. */
TEST(engine_loading, object_load_keeps_an_initial_value_of_a_2d_entity)
{
    engine_fixture_t g;
    fixture_begin_document(&g);
    nmo_object_id_t panel = fixture_create(&g, NMO_CID_2DENTITY, "Loaded Panel");
    ASSERT_TRUE(panel != 0);
    nmo_beobject_state_t *be = (nmo_beobject_state_t *)fixture_state(&g, panel);
    ASSERT_NOT_NULL(be);
    be->has_single_activity = 1;
    be->single_activity_flags = CK_SCENEOBJECT_START_ACTIVATE | CK_SCENEOBJECT_INTERNAL_IC;
    fixture_begin_edit(&g);
    fixture_commit(&g, NULL);
    ASSERT_EQ(NMO_OK, nmo_document_save_file(g.document, resolve_scratch(NULL, "panel.nmo"), NULL));
    fixture_end(&g);

    engine_fixture_t f;
    loader_host(&f, "panel.nmo", true, NULL);
    panel = nmo_engine_object_named(f.engine, "Loaded Panel", NMO_CID_2DENTITY);
    ASSERT_TRUE(panel != 0);
    ASSERT_TRUE(eng_scene_contains(&f.engine->level_scene, panel));
    ASSERT_TRUE(eng_has_scene_ic(&f.engine->level_scene, panel));
    ASSERT_TRUE(eng_in_scene(f.engine, panel));
    ASSERT_TRUE(eng_has_scene_ic(eng_current_scene(f.engine), panel));
    /* Restore IC gives the entity back the visibility it joined with */
    bool visible = nmo_engine_object_is_visible(f.engine, panel);
    eng_set_object_visibility(f.engine, panel, visible ? 0 : CK_OBJECT_VISIBLE);
    ASSERT_EQ(!visible, nmo_engine_object_is_visible(f.engine, panel));
    eng_restore_ic(f.engine, panel);
    ASSERT_EQ(visible, nmo_engine_object_is_visible(f.engine, panel));
    fixture_end(&f);
}

TEST(engine_loading, object_load_merges_a_level_without_flattening_secondary_scene_members)
{
    engine_fixture_t source;
    fixture_begin_document(&source);
    ASSERT_EQ(NMO_OK, nmo_object_set_name(nmo_object_repository_find_by_id(source.repo, source.owner_id), "Global"));
    nmo_object_id_t global = source.owner_id;
    nmo_object_id_t in_secondary = fixture_create(&source, NMO_CID_3DENTITY, "Secondary Only");
    ASSERT_TRUE(fixture_create(&source, NMO_CID_3DENTITY, "Unlisted") != 0);
    uint32_t flags = CK_SCENEOBJECT_START_DEACTIVATE;
    nmo_object_id_t source_level = 0;
    add_level_scene(&source, &global, &flags, 1, &source_level);
    make_secondary(&source, source_level, "Imported Secondary", &in_secondary, 1, NULL);
    source.owner_id = source_level;
    ASSERT_TRUE(fixture_add_script(&source, "Loaded Level Script", NULL) != 0);
    fixture_begin_edit(&source);
    fixture_commit(&source, NULL);
    ASSERT_EQ(NMO_OK, nmo_document_save_file(source.document, resolve_scratch(NULL, "merge-level.nmo"), NULL));
    fixture_end(&source);

    engine_fixture_t f;
    nmo_object_id_t host_level = 0;
    loader_host(&f, "merge-level.nmo", true, &host_level);
    global = nmo_engine_object_named(f.engine, "Global", NMO_CID_3DENTITY);
    in_secondary = nmo_engine_object_named(f.engine, "Secondary Only", NMO_CID_3DENTITY);
    nmo_object_id_t unlisted = nmo_engine_object_named(f.engine, "Unlisted", NMO_CID_3DENTITY);
    nmo_object_id_t scene = nmo_engine_object_named(f.engine, "Imported Secondary", NMO_CID_SCENE);
    nmo_object_id_t script = nmo_engine_object_named(f.engine, "Loaded Level Script", NMO_CID_BEHAVIOR);
    ASSERT_TRUE(global && in_secondary && unlisted && scene && script);
    const eng_scene_member_t *desc = eng_find_scene_member(&f.engine->level_scene, global);
    ASSERT_NOT_NULL(desc);
    ASSERT_EQ(flags, desc->flags);
    ASSERT_FALSE(eng_in_scene(f.engine, global));
    ASSERT_FALSE(eng_scene_contains(&f.engine->level_scene, in_secondary));
    ASSERT_FALSE(eng_scene_contains(&f.engine->level_scene, unlisted));
    eng_scene_t *imported = eng_scene_by_id(f.engine, scene);
    ASSERT_TRUE(eng_scene_contains(imported, in_secondary));
    ASSERT_TRUE(eng_scene_contains(imported, host_level));
    ASSERT_FALSE(eng_in_scene(f.engine, in_secondary));
    int32_t node = eng_map_get(&f.engine->node_map, script);
    ASSERT_TRUE(node >= 0);
    ASSERT_EQ(host_level, f.engine->nodes.data[node].owner);
    fixture_end(&f);
}

static void add_merge_attribute(engine_fixture_t *f, nmo_beobject_state_t *state,
                                 const char *name, int32_t value)
{
    nmo_manager_entry_create_options_t options = {
        .enabled = true, .attribute_type_guid = CKPGUID_INT, .has_flags = true,
        .category = "Merge fixture", .has_compatible_class_id = true,
        .compatible_class_id = NMO_CID_BEOBJECT,
    };
    uint32_t type = 0;
    ASSERT_EQ(NMO_OK, nmo_object_edit_ensure_attribute_manager_entry(
        nmo_script_edit_workspace_edit(f->tx), name, &options, &type));
    nmo_object_id_t parameter = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f->tx, f->script_id, NMO_SCRIPT_EDIT_PARAM_OUT,
                                                   CKPGUID_INT, name, &parameter));
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_bytes(f->tx, parameter, (const uint8_t *)&value, sizeof(value)));
    nmo_beobject_attribute_t *attribute = NULL;
    ASSERT_EQ(NMO_OK, nmo_array_extend(&state->attributes, 1, (void **)&attribute));
    *attribute = (nmo_beobject_attribute_t){.parameter = nmo_ref_from_id(parameter), .type_id = type};
    state->has_attributes_section = true;
}

static void add_merge_ref(engine_fixture_t *f, const char *name, nmo_guid_t type,
                           nmo_script_edit_parameter_kind_t kind, nmo_object_id_t object,
                           nmo_object_id_t *out)
{
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f->tx, f->script_id, kind, type, name, out));
    if (object != 0) ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_object(f->tx, *out, object));
}

static nmo_chunk_t *save_merge_ic(engine_fixture_t *f, nmo_class_id_t class_id,
                                  const nmo_type_vtable_t *vtable, const void *state)
{
    nmo_arena_t *arena = nmo_session_get_arena(f->session);
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    if (chunk == NULL) return NULL;
    chunk->class_id = class_id;
    nmo_serialize_context_t context = nmo_serialize_context_create_nonfile(arena, f->repo, CK_STATESAVE_ALL);
    if (nmo_chunk_start_write(chunk) != NMO_OK || vtable->serialize(state, chunk, NULL, &context) != NMO_OK) {
        return NULL;
    }
    nmo_chunk_close(chunk);
    return chunk;
}

static void set_saved_local(engine_fixture_t *f, nmo_scene_state_t *scene,
                             nmo_object_id_t script, nmo_object_id_t local,
                             const nmo_parameterlocal_state_t *local_state)
{
    nmo_chunk_t *saved_local = save_merge_ic(f, NMO_CID_PARAMETERLOCAL, &nmo_parameterlocal_vtable, local_state);
    ASSERT_NOT_NULL(saved_local);
    nmo_behavior_state_t snapshot = {0};
    ASSERT_EQ(NMO_OK, nmo_behavior_vtable.create(&snapshot, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&snapshot.local_parameters, local, saved_local));
    nmo_chunk_t *saved_script = save_merge_ic(f, NMO_CID_BEHAVIOR, &nmo_behavior_vtable, &snapshot);
    nmo_behavior_vtable.destroy(&snapshot, NULL, NULL);
    ASSERT_NOT_NULL(saved_script);
    nmo_scene_object_desc_t *member = NULL;
    ASSERT_EQ(NMO_OK, nmo_array_extend(&scene->object_descs, 1, (void **)&member));
    *member = (nmo_scene_object_desc_t){.ref = nmo_ref_from_id(script), .initial_value = saved_script,
        .flags = CK_SCENEOBJECT_START_DEACTIVATE | CK_SCENEOBJECT_START_RESET};
}

static void set_saved_scene_local(engine_fixture_t *f, nmo_scene_state_t *scene,
                                    nmo_object_id_t script, nmo_object_id_t local, nmo_object_id_t value)
{
    const nmo_parameterlocal_state_t state = {.base = {.type_guid = CKPGUID_SCENE,
        .mode = CKPARAM_MODE_OBJECT, .has_state = true, .object_ref = nmo_ref_from_id(value)}};
    set_saved_local(f, scene, script, local, &state);
}

static int32_t find_attribute_type(const engine_fixture_t *f, const char *name)
{
    for (size_t i = 0; i < f->engine->attributes.types.count; i++) {
        const eng_attribute_type_t *type = &f->engine->attributes.types.data[i];
        if (type->present && type->name != NULL && strcmp(type->name, name) == 0) return (int32_t)i;
    }
    return -1;
}

static void expect_attribute(engine_fixture_t *f, nmo_object_id_t object, const char *name, int32_t expected)
{
    int32_t type = find_attribute_type(f, name);
    ASSERT_TRUE(type >= 0);
    const void *bytes = NULL;
    size_t size = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_object_attribute_value(f->engine, object, type, &bytes, &size, NULL));
    ASSERT_EQ(sizeof(expected), size);
    int32_t value;
    memcpy(&value, bytes, sizeof(value));
    ASSERT_EQ(expected, value);
}

TEST(engine_loading, merged_level_and_default_scene_transfer_attributes_and_object_outputs)
{
    engine_fixture_t src;
    fixture_begin_document(&src);
    nmo_object_id_t level = 0;
    add_level_scene(&src, NULL, NULL, 0, &level);
    ASSERT_EQ(NMO_OK, nmo_object_set_name(nmo_object_repository_find_by_id(src.repo, level), "Imported Level"));
    nmo_object_id_t scene = fixture_create(&src, NMO_CID_SCENE, "Imported Default");
    ASSERT_TRUE(scene != 0);
    nmo_level_state_t *level_state = fixture_state(&src, level);
    level_state->level_scene = nmo_ref_from_id(scene);
    nmo_object_id_t group = fixture_create(&src, NMO_CID_GROUP, "Reference Owner");
    ASSERT_TRUE(group != 0);
    src.owner_id = group;
    nmo_object_id_t group_script = fixture_add_script(&src, "Group Script", NULL);
    src.owner_id = level;
    src.script_id = fixture_add_script(&src, "Level Script", &src.script_in);
    ASSERT_TRUE(src.script_id != 0 && group_script != 0);
    fixture_begin_edit(&src);
    add_merge_attribute(&src, &level_state->base, "Copied Before Conflict", 17);
    add_merge_attribute(&src, &level_state->base, "Conflict", 22);
    add_merge_attribute(&src, &level_state->base, "Skipped After Conflict", 33);
    nmo_scene_state_t embedded = {0};
    ASSERT_EQ(NMO_OK, nmo_scene_vtable.create(&embedded, NULL, NULL));
    embedded.level = nmo_ref_from_id(level);
    nmo_scene_object_desc_t *owners = NULL;
    ASSERT_EQ(NMO_OK, nmo_array_extend(&embedded.object_descs, 2, (void **)&owners));
    owners[0].ref = nmo_ref_from_id(level);
    owners[1].ref = nmo_ref_from_id(group);
    add_merge_attribute(&src, &embedded.base, "Embedded Only", 44);
    nmo_object_id_t level_out = 0, scene_out = 0, forwarded = 0, plain = 0, saved = 0, integer = 0;
    add_merge_ref(&src, "Level Out", CKPGUID_LEVEL, NMO_SCRIPT_EDIT_PARAM_OUT, level, &level_out);
    add_merge_ref(&src, "Scene Out", CKPGUID_SCENE, NMO_SCRIPT_EDIT_PARAM_OUT, scene, &scene_out);
    add_merge_ref(&src, "Forwarded Scene", CKPGUID_SCENE, NMO_SCRIPT_EDIT_PARAM_LOCAL, 0, &forwarded);
    add_merge_ref(&src, "Local Level", CKPGUID_LEVEL, NMO_SCRIPT_EDIT_PARAM_LOCAL, level, &plain);
    add_merge_ref(&src, "Integer Out", CKPGUID_INT, NMO_SCRIPT_EDIT_PARAM_OUT, 0, &integer);
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_bytes(src.tx, integer, (const uint8_t *)&scene, sizeof(scene)));
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(src.tx, scene_out, forwarded));

    add_merge_ref(&src, "Level Script Scene", CKPGUID_SCENE, NMO_SCRIPT_EDIT_PARAM_LOCAL, 0, &saved);
    set_saved_scene_local(&src, &embedded, src.script_id, saved, scene);
    src.script_id = group_script;
    add_merge_ref(&src, "Group Script Scene", CKPGUID_SCENE, NMO_SCRIPT_EDIT_PARAM_LOCAL, 0, &saved);
    set_saved_scene_local(&src, &embedded, group_script, saved, scene);
    ASSERT_EQ(NMO_OK, nmo_level_scene_set(level_state, nmo_session_get_arena(src.session), &embedded));
    nmo_scene_vtable.destroy(&embedded, NULL, NULL);
    fixture_commit(&src, NULL);
    ASSERT_EQ(NMO_OK, nmo_document_save_file(src.document, resolve_scratch(NULL, "merge-refs.nmo"), NULL));
    fixture_end(&src);

    engine_fixture_t f;
    fixture_begin_document(&f);
    f.script_id = fixture_add_script(&f, "Loader", &f.script_in);
    nmo_object_id_t host_level = 0;
    /* A zero member in the fixture denotes the Level itself. */
    nmo_object_id_t ids[] = {f.owner_id, f.script_id, 0};
    uint32_t flags[] = {CK_SCENEOBJECT_START_ACTIVATE, CK_SCENEOBJECT_START_ACTIVATE, CK_SCENEOBJECT_START_ACTIVATE};
    add_level_scene(&f, ids, flags, 3, &host_level);
    fixture_begin_edit(&f);
    nmo_level_state_t *host = fixture_state(&f, host_level);
    add_merge_attribute(&f, &host->base, "Conflict", 91);
    add_loader(&f, "merge-refs.nmo", true);
    fixture_commit(&f, NULL);
    nmo_engine_set_file_resolver(f.engine, resolve_scratch, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));

    expect_attribute(&f, host_level, "Conflict", 91);
    expect_attribute(&f, host_level, "Copied Before Conflict", 17);
    int32_t skipped = find_attribute_type(&f, "Skipped After Conflict");
    ASSERT_TRUE(skipped >= 0);
    ASSERT_FALSE(nmo_engine_object_has_attribute(f.engine, host_level, skipped));
    nmo_object_id_t host_scene = f.engine->level_scene.id;
    ASSERT_TRUE(host_scene != 0);
    expect_attribute(&f, host_scene, "Embedded Only", 44);
    nmo_object_id_t value = 0;
    read_value(&f, nmo_engine_object_named(f.engine, "Level Out", NMO_CID_PARAMETEROUT), &value, sizeof(value));
    ASSERT_EQ(host_level, value);
    read_value(&f, nmo_engine_object_named(f.engine, "Scene Out", NMO_CID_PARAMETEROUT), &value, sizeof(value));
    ASSERT_EQ(host_scene, value);
    read_value(&f, nmo_engine_object_named(f.engine, "Forwarded Scene", NMO_CID_PARAMETERLOCAL), &value, sizeof(value));
    ASSERT_EQ(host_scene, value);
    read_value(&f, nmo_engine_object_named(f.engine, "Local Level", NMO_CID_PARAMETERLOCAL), &value, sizeof(value));
    ASSERT_EQ(nmo_engine_object_named(f.engine, "Imported Level", NMO_CID_LEVEL), value);
    read_value(&f, nmo_engine_object_named(f.engine, "Integer Out", NMO_CID_PARAMETEROUT), &value, sizeof(value));
    ASSERT_EQ(scene, value);

    nmo_object_id_t imported_script = nmo_engine_object_named(f.engine, "Group Script", NMO_CID_BEHAVIOR);
    saved = nmo_engine_object_named(f.engine, "Group Script Scene", NMO_CID_PARAMETERLOCAL);
    ASSERT_TRUE(imported_script != 0 && saved != 0);
    ASSERT_TRUE(eng_has_scene_ic(&f.engine->level_scene, imported_script));
    read_value(&f, saved, &value, sizeof(value));
    ASSERT_EQ(0u, value);
    eng_restore_ic(f.engine, imported_script);
    read_value(&f, saved, &value, sizeof(value));
    ASSERT_EQ(host_scene, value);

    imported_script = nmo_engine_object_named(f.engine, "Level Script", NMO_CID_BEHAVIOR);
    saved = nmo_engine_object_named(f.engine, "Level Script Scene", NMO_CID_PARAMETERLOCAL);
    ASSERT_TRUE(imported_script != 0 && saved != 0);
    ASSERT_TRUE(eng_has_scene_ic(&f.engine->level_scene, imported_script));
    eng_restore_ic(f.engine, imported_script);
    read_value(&f, saved, &value, sizeof(value));
    /* CKMoveScript copies the descriptor without the Scene merge's remapping. */
    nmo_object_id_t imported_level = nmo_engine_object_named(f.engine, "Imported Level", NMO_CID_LEVEL);
    const nmo_level_state_t *imported = nmo_object_get_state(eng_find_object(f.engine, imported_level));
    ASSERT_NOT_NULL(imported);
    nmo_object_id_t old_scene = eng_module_id(eng_module_of(f.engine, imported_level, NULL),
                                               nmo_ref_runtime_id(&imported->level_scene));
    ASSERT_TRUE(old_scene != 0 && old_scene != host_scene);
    ASSERT_EQ(old_scene, value);
    fixture_end(&f);
}

static void append_legacy_attribute(nmo_beobject_state_t *owner, const char *name,
                                     nmo_class_id_t compatible, nmo_object_id_t parameter)
{
    nmo_beobject_legacy_attribute_t *attr = NULL;
    ASSERT_EQ(NMO_OK, nmo_array_extend(&owner->legacy_attributes, 1, (void **)&attr));
    *attr = (nmo_beobject_legacy_attribute_t){.name = (char *)name, .category = "Old Attributes",
        .compatible_class_id = compatible, .parameter_guid = CKPGUID_INT,
        .parameter = nmo_ref_from_id(parameter)};
    owner->has_legacy_attributes = true;
}

TEST(engine_loading, old_file_attributes_register_types_and_use_saved_parameters)
{
    engine_fixture_t src;
    fixture_begin(&src);
    nmo_object_id_t group = fixture_create(&src, NMO_CID_GROUP, "Old Group");
    nmo_object_id_t older = fixture_create(&src, NMO_CID_GROUP, "Older Group");
    ASSERT_TRUE(group != 0 && older != 0);
    nmo_object_id_t first = 0, second = 0, very_old = 0;
    add_merge_ref(&src, "First", CKPGUID_INT, NMO_SCRIPT_EDIT_PARAM_OUT, 0, &first);
    add_merge_ref(&src, "Second", CKPGUID_INT, NMO_SCRIPT_EDIT_PARAM_OUT, 0, &second);
    add_merge_ref(&src, "Very Old Value", CKPGUID_INT, NMO_SCRIPT_EDIT_PARAM_OUT, 0, &very_old);
    const int32_t first_value = 17, second_value = 29;
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_bytes(src.tx, first, (const uint8_t *)&first_value, sizeof(first_value)));
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_bytes(src.tx, second, (const uint8_t *)&second_value, sizeof(second_value)));
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_bytes(src.tx, very_old, (const uint8_t *)&first_value, sizeof(first_value)));
    nmo_group_state_t *state = fixture_state(&src, group);
    append_legacy_attribute(&state->base, "Shared Old", NMO_CID_GROUP, first);
    append_legacy_attribute(&state->base, "Shared Old", NMO_CID_GROUP, second);
    append_legacy_attribute(&state->base, "Default Old", NMO_CID_BEOBJECT, 0);
    append_legacy_attribute(&state->base, "Restricted Old", NMO_CID_LEVEL, first);
    state = fixture_state(&src, older);
    state->base.legacy_attr_old_version = true;
    append_legacy_attribute(&state->base, "Very Old", 0, very_old);
    fixture_commit(&src, NULL);
    ASSERT_EQ(NMO_OK, nmo_document_save_file(src.document, resolve_scratch(NULL, "legacy-engine.nmo"), NULL));
    fixture_end(&src);

    engine_fixture_t f;
    fixture_begin(&f);
    fixture_commit(&f, NULL);
    nmo_engine_set_file_resolver(f.engine, resolve_scratch, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_load(f.engine, "legacy-engine.nmo", false, NULL));
    group = nmo_engine_object_named(f.engine, "Old Group", NMO_CID_GROUP);
    older = nmo_engine_object_named(f.engine, "Older Group", NMO_CID_GROUP);
    ASSERT_TRUE(group != 0 && older != 0);
    expect_attribute(&f, group, "Shared Old", 29);
    ASSERT_EQ(0u, nmo_engine_object_named(f.engine, "First", NMO_CID_PARAMETEROUT));
    expect_attribute(&f, group, "Default Old", 0);
    expect_attribute(&f, older, "Very Old", 17);
    ASSERT_FALSE(nmo_engine_object_has_attribute(f.engine, group, find_attribute_type(&f, "Restricted Old")));
    fixture_end(&f);
}

TEST(engine_loading, merge_as_scene_preserves_scene_membership_and_routes_level_outputs_by_type)
{
    engine_fixture_t src;
    fixture_begin_document(&src);
    nmo_object_id_t level = 0;
    const nmo_object_id_t group = fixture_create(&src, NMO_CID_GROUP, "Imported Group");
    const nmo_object_id_t secondary_member = fixture_create(&src, NMO_CID_GROUP, "Secondary Group");
    const nmo_object_id_t ids[] = {group, 0};
    const uint32_t flags[] = {CK_SCENEOBJECT_START_DEACTIVATE, CK_SCENEOBJECT_START_ACTIVATE};
    add_level_scene(&src, ids, flags, 2, &level);
    nmo_object_id_t scene = fixture_create(&src, NMO_CID_SCENE, "Promoted Scene");
    ASSERT_TRUE(level != 0 && scene != 0);
    nmo_level_state_t *state = fixture_state(&src, level);
    state->level_scene = nmo_ref_from_id(scene);
    make_secondary(&src, level, "Imported Secondary", &secondary_member, 1, NULL);
    src.owner_id = level;
    src.script_id = fixture_add_script(&src, "Promoted Script", &src.script_in);
    ASSERT_TRUE(src.script_id != 0);
    fixture_begin_edit(&src);
    add_merge_attribute(&src, &state->base, "Promoted Flag", 41);
    nmo_object_id_t marker = fixture_block(&src, GUID_NOP, "Promoted Marker");
    ASSERT_TRUE(marker != 0);
    fixture_link(&src, src.script_in, BLOCK_IN(&src, marker, 0), 0);
    nmo_object_id_t level_out = 0, object_out = 0, scene_out = 0;
    add_merge_ref(&src, "Promoted Level Out", CKPGUID_LEVEL, NMO_SCRIPT_EDIT_PARAM_OUT, level, &level_out);
    add_merge_ref(&src, "Promoted Object Out", CKPGUID_OBJECT, NMO_SCRIPT_EDIT_PARAM_OUT, level, &object_out);
    add_merge_ref(&src, "Promoted Scene Out", CKPGUID_SCENE, NMO_SCRIPT_EDIT_PARAM_OUT, scene, &scene_out);
    fixture_commit(&src, NULL);
    ASSERT_EQ(NMO_OK, nmo_document_save_file(src.document, resolve_scratch(NULL, "merge-as-scene.nmo"), NULL));
    fixture_end(&src);

    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t host = 0;
    add_level_scene(&f, &f.owner_id, flags, 1, &host);
    fixture_begin_edit(&f);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
    nmo_engine_set_file_resolver(f.engine, resolve_scratch, NULL);
    int32_t file = -1;
    ASSERT_EQ(NMO_OK, nmo_engine_load_level_as_scene(f.engine, "merge-as-scene.nmo", &file));
    ASSERT_TRUE(file > 0);
    scene = nmo_engine_object_named(f.engine, "Promoted Scene", NMO_CID_SCENE);
    nmo_object_id_t member = nmo_engine_object_named(f.engine, "Imported Group", NMO_CID_GROUP);
    nmo_object_id_t secondary = nmo_engine_object_named(f.engine, "Imported Secondary", NMO_CID_SCENE);
    nmo_object_id_t script = nmo_engine_object_named(f.engine, "Promoted Script", NMO_CID_BEHAVIOR);
    ASSERT_TRUE(scene != 0 && member != 0 && secondary != 0 && script != 0);
    ASSERT_FALSE(eng_in_scene(f.engine, member));
    eng_scene_t *promoted = eng_scene_by_id(f.engine, scene);
    ASSERT_TRUE(eng_scene_contains(promoted, member));
    ASSERT_TRUE(eng_scene_contains(promoted, script));
    ASSERT_TRUE(eng_scene_contains(promoted, host));
    ASSERT_TRUE(eng_scene_contains(eng_scene_by_id(f.engine, secondary), host));
    int32_t node = eng_map_get(&f.engine->node_map, script);
    ASSERT_TRUE(node >= 0);
    ASSERT_EQ(scene, f.engine->nodes.data[node].owner);
    expect_attribute(&f, scene, "Promoted Flag", 41);
    ASSERT_FALSE(nmo_engine_object_has_attribute(f.engine, host, find_attribute_type(&f, "Promoted Flag")));
    nmo_object_id_t result = 0;
    read_value(&f, nmo_engine_object_named(f.engine, "Promoted Level Out", NMO_CID_PARAMETEROUT), &result, sizeof(result));
    ASSERT_EQ(host, result);
    read_value(&f, nmo_engine_object_named(f.engine, "Promoted Object Out", NMO_CID_PARAMETEROUT), &result, sizeof(result));
    ASSERT_EQ(scene, result);
    read_value(&f, nmo_engine_object_named(f.engine, "Promoted Scene Out", NMO_CID_PARAMETEROUT), &result, sizeof(result));
    ASSERT_EQ(scene, result);

    marker = nmo_engine_object_named(f.engine, "Promoted Marker", NMO_CID_BEHAVIOR);
    ASSERT_TRUE(marker != 0);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(0u, runs(&f, marker));
    eng_request_scene(f.engine, scene, CK_SCENEOBJECTACTIVITY_SCENEDEFAULT, CK_SCENEOBJECTRESET_SCENEDEFAULT);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(scene, eng_current_scene_id(f.engine));
    ASSERT_EQ(1u, runs(&f, marker));
    fixture_end(&f);
}

static const nmo_guid_t custom_ic_type = NMO_GUID_INIT(0x4719282d, 0x91fe8210);
static const nmo_guid_t custom_ic_manager = NMO_GUID_INIT(0x479f4e7b, 0x240158be);

typedef struct custom_ic_value {
    nmo_object_id_t scene, group, nested_scene;
    uint32_t integer;
} custom_ic_value_t;

static nmo_status_t read_custom_ic(void *instance, nmo_chunk_t *chunk, void *user_data)
{
    unsigned *reads = user_data;
    (*reads)++;
    custom_ic_value_t *value = instance;
    NMO_RETURN_IF_ERROR(nmo_chunk_seek_identifier(chunk, 0x51));
    NMO_RETURN_IF_ERROR(nmo_chunk_read_object_id(chunk, &value->scene));
    NMO_RETURN_IF_ERROR(nmo_chunk_read_dword(chunk, &value->integer));
    if (chunk->chunk_version < NMO_CHUNK_VERSION1) {
        size_t count = 0;
        NMO_RETURN_IF_ERROR(nmo_chunk_read_object_sequence_start(chunk, &count));
        if (count != 2) return NMO_ERR_INVALID_FORMAT;
        NMO_RETURN_IF_ERROR(nmo_chunk_read_object_sequence_item(chunk, &value->group));
        return nmo_chunk_read_object_sequence_item(chunk, &value->nested_scene);
    }
    nmo_chunk_t *child = NULL;
    NMO_RETURN_IF_ERROR(nmo_chunk_read_sub_chunk(chunk, &child));
    nmo_status_t status = nmo_chunk_seek_identifier(child, 0x52);
    if (status == NMO_OK) status = nmo_chunk_read_object_id(child, &value->group);
    if (status == NMO_OK) status = nmo_chunk_read_object_id(child, &value->nested_scene);
    nmo_chunk_destroy(child);
    return status;
}

static nmo_status_t write_custom_ic(const void *instance, nmo_chunk_t *chunk, void *user_data)
{
    (void)instance;
    (void)chunk;
    (void)user_data;
    return NMO_ERR_NOT_SUPPORTED; /* The fixture authors the legacy initial chunk directly. */
}

static void register_custom_ic(engine_fixture_t *f, unsigned *reads)
{
    nmo_type_registry_t *types = nmo_context_get_type_registry(f->ctx);
    const nmo_type_descriptor_t descriptor = {.guid = custom_ic_type, .name = "Test Plugin Value",
        .size = sizeof(custom_ic_value_t), .alignment = _Alignof(custom_ic_value_t),
        .category = NMO_TYPE_CATEGORY_SCALAR, .valid = true};
    ASSERT_EQ(NMO_OK, nmo_type_registry_begin_update(types));
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(types, &descriptor));
    ASSERT_EQ(NMO_OK, nmo_type_registry_register_saver_manager(
        types, custom_ic_manager, "Test Plugin Saver", write_custom_ic, read_custom_ic, reads));
    ASSERT_EQ(NMO_OK, nmo_type_registry_set_type_manager(types, custom_ic_type, custom_ic_manager));
    ASSERT_EQ(NMO_OK, nmo_type_registry_finalize(types));
}

typedef enum custom_chunk_encoding {
    CUSTOM_TRACKED,
    CUSTOM_LEGACY_ROOT,
    CUSTOM_LEGACY_CHILD,
    CUSTOM_COMPACT_CHILD,
    CUSTOM_UNMARKED,
} custom_chunk_encoding_t;

static nmo_status_t write_custom_id(nmo_chunk_t *chunk, nmo_object_id_t id, bool marked)
{
    if (!marked) return nmo_chunk_write_dword(chunk, id);
    if (chunk->chunk_version >= NMO_CHUNK_VERSION1) return nmo_chunk_write_object_id(chunk, id);
    NMO_RETURN_IF_ERROR(nmo_chunk_write_dword(chunk, 0xE32BC4C9u));
    NMO_RETURN_IF_ERROR(nmo_chunk_write_dword(chunk, 0x134212E3u));
    NMO_RETURN_IF_ERROR(nmo_chunk_write_dword(chunk, 0xFCBAE9DCu));
    return nmo_chunk_write_dword(chunk, id);
}

static void check_merged_custom_initial_value(custom_chunk_encoding_t encoding)
{
    engine_fixture_t src;
    fixture_begin_document(&src);
    unsigned reads = 0;
    register_custom_ic(&src, &reads);
    nmo_object_id_t level = fixture_create(&src, NMO_CID_LEVEL, "Collection Level");
    nmo_object_id_t scene = fixture_create(&src, NMO_CID_SCENE, "Collection Scene");
    src.owner_id = fixture_create(&src, NMO_CID_GROUP, "Collection Owner");
    ASSERT_TRUE(level != 0 && scene != 0 && src.owner_id != 0);
    src.script_id = fixture_add_script(&src, "Saved Collection Script", &src.script_in);
    nmo_object_id_t plugin_script = fixture_add_script(&src, "Saved Plugin Script", NULL);
    ASSERT_TRUE(src.script_id != 0 && plugin_script != 0);
    fixture_begin_edit(&src);
    nmo_object_id_t local = 0;
    add_merge_ref(&src, "Saved Collection", CKPGUID_OBJECTARRAY, NMO_SCRIPT_EDIT_PARAM_LOCAL, 0, &local);
    nmo_arena_t *arena = nmo_session_get_arena(src.session);
    nmo_chunk_t *custom = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(custom);
    custom->class_id = NMO_CID_OBJECTARRAY;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(custom));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(custom, 0x50));
    const nmo_object_id_t ids[] = {scene, src.owner_id, 0, scene};
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id_array(custom, ids, sizeof(ids) / sizeof(ids[0])));
    nmo_chunk_close(custom);
    const nmo_parameterlocal_state_t saved = {.base = {.type_guid = CKPGUID_OBJECTARRAY,
        .has_state = true, .mode = CKPARAM_MODE_SUBCHUNK, .subchunk = custom}};
    nmo_scene_state_t embedded = {0};
    ASSERT_EQ(NMO_OK, nmo_scene_vtable.create(&embedded, NULL, NULL));
    embedded.level = nmo_ref_from_id(level);
    nmo_scene_object_desc_t *owner = NULL;
    ASSERT_EQ(NMO_OK, nmo_array_extend(&embedded.object_descs, 1, (void **)&owner));
    owner->ref = nmo_ref_from_id(src.owner_id);
    set_saved_local(&src, &embedded, src.script_id, local, &saved);

    nmo_chunk_t *child = nmo_chunk_create(arena);
    nmo_chunk_t *payload = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(child);
    ASSERT_NOT_NULL(payload);
    bool marked = encoding != CUSTOM_UNMARKED;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(payload));
    if (encoding == CUSTOM_LEGACY_ROOT) payload->chunk_version = 3;
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(payload, 0x51));
    ASSERT_EQ(NMO_OK, write_custom_id(payload, scene, marked));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(payload, scene)); /* Same number, no reference marker. */
    if (encoding == CUSTOM_LEGACY_ROOT) {
        const uint32_t sequence[] = {0xE192BD47u, 0x13246628u, 0x13EAB3CEu, 0x7891AEFCu, 0x13984562u,
                                     2, src.owner_id, scene};
        for (size_t i = 0; i < sizeof(sequence) / sizeof(sequence[0]); i++) {
            ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(payload, sequence[i]));
        }
    } else {
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(child));
        if (encoding == CUSTOM_LEGACY_CHILD || encoding == CUSTOM_COMPACT_CHILD) child->chunk_version = 3;
        ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(child, 0x52));
        ASSERT_EQ(NMO_OK, write_custom_id(child, src.owner_id, marked));
        ASSERT_EQ(NMO_OK, write_custom_id(child, scene, marked));
        nmo_chunk_close(child);
        if (encoding == CUSTOM_COMPACT_CHILD) {
            uint32_t offset = (uint32_t)nmo_chunk_get_position(payload);
            ASSERT_EQ(NMO_OK, nmo_chunk_array_append(&payload->chunk_refs, arena, sizeof(offset), &offset));
            ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(payload, (uint32_t)child->data.count + 4));
            ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(payload, child->class_id));
            ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(payload, (uint32_t)child->data.count));
            ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(payload, 0));
            const uint32_t *words = child->data.data;
            for (size_t i = 0; i < child->data.count; i++) {
                ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(payload, words[i]));
            }
            ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(payload, 0));
        } else {
            ASSERT_EQ(NMO_OK, nmo_chunk_write_sub_chunk(payload, child));
        }
    }
    nmo_chunk_close(payload);
    const nmo_parameterlocal_state_t plugin_saved = {.base = {.type_guid = custom_ic_type,
        .has_state = true, .mode = CKPARAM_MODE_SUBCHUNK, .subchunk = payload}};
    src.script_id = plugin_script;
    add_merge_ref(&src, "Saved Plugin Value", custom_ic_type, NMO_SCRIPT_EDIT_PARAM_LOCAL, 0, &local);
    set_saved_local(&src, &embedded, plugin_script, local, &plugin_saved);
    const uint32_t raw_scene = scene, raw_group = src.owner_id;
    nmo_level_state_t *state = fixture_state(&src, level);
    state->level_scene = nmo_ref_from_id(scene);
    ASSERT_EQ(NMO_OK, nmo_level_scene_set(state, arena, &embedded));
    nmo_scene_vtable.destroy(&embedded, NULL, NULL);
    fixture_commit(&src, NULL);
    ASSERT_EQ(NMO_OK, nmo_document_save_file(src.document, resolve_scratch(NULL, "merge-saved-collection.nmo"), NULL));
    fixture_end(&src);

    engine_fixture_t f;
    fixture_begin_document(&f);
    register_custom_ic(&f, &reads);
    const nmo_object_id_t host_members[] = {f.owner_id, 0};
    const uint32_t host_flags[] = {CK_SCENEOBJECT_START_ACTIVATE, CK_SCENEOBJECT_START_ACTIVATE};
    add_level_scene(&f, host_members, host_flags, 2, NULL);
    fixture_begin_edit(&f);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
    nmo_engine_set_file_resolver(f.engine, resolve_scratch, NULL);
    ASSERT_EQ(NMO_OK, eng_load_object_file(f.engine, "merge-saved-collection.nmo", true, false, NULL));
    scene = f.engine->level_scene.id;
    nmo_object_id_t group = nmo_engine_object_named(f.engine, "Collection Owner", NMO_CID_GROUP);
    nmo_object_id_t script = nmo_engine_object_named(f.engine, "Saved Collection Script", NMO_CID_BEHAVIOR);
    local = nmo_engine_object_named(f.engine, "Saved Collection", NMO_CID_PARAMETERLOCAL);
    ASSERT_TRUE(scene != 0);
    ASSERT_TRUE(group != 0 && script != 0 && local != 0);
    ASSERT_TRUE(eng_has_scene_ic(&f.engine->level_scene, script));
    eng_restore_ic(f.engine, script);
    nmo_object_id_t actual[4];
    read_value(&f, local, actual, sizeof(actual));
    const nmo_object_id_t expected[] = {scene, group, 0, scene};
    ASSERT_EQ(0, memcmp(expected, actual, sizeof(actual)));

    plugin_script = nmo_engine_object_named(f.engine, "Saved Plugin Script", NMO_CID_BEHAVIOR);
    local = nmo_engine_object_named(f.engine, "Saved Plugin Value", NMO_CID_PARAMETERLOCAL);
    ASSERT_TRUE(plugin_script != 0 && local != 0);
    ASSERT_EQ(0u, reads);
    const custom_ic_value_t empty = {0};
    for (unsigned restore = 1; restore <= 2; restore++) {
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, local, &empty, sizeof(empty)));
        eng_restore_ic(f.engine, plugin_script);
        custom_ic_value_t value = {0};
        read_value(&f, local, &value, sizeof(value));
        ASSERT_EQ(marked ? scene : raw_scene, value.scene);
        bool remap_child = marked && encoding != CUSTOM_COMPACT_CHILD;
        ASSERT_EQ(remap_child ? group : raw_group, value.group);
        ASSERT_EQ(remap_child ? scene : raw_scene, value.nested_scene);
        ASSERT_EQ(raw_scene, value.integer);
        ASSERT_EQ(restore, reads);
    }
    fixture_end(&f);
}

TEST(engine_loading, merging_scene_remaps_object_array_references_in_a_custom_initial_value)
{
    check_merged_custom_initial_value(CUSTOM_TRACKED);
}

TEST(engine_loading, custom_initial_values_remap_legacy_markers_and_keep_unmarked_data)
{
    check_merged_custom_initial_value(CUSTOM_LEGACY_ROOT);
    check_merged_custom_initial_value(CUSTOM_LEGACY_CHILD);
    check_merged_custom_initial_value(CUSTOM_COMPACT_CHILD);
    check_merged_custom_initial_value(CUSTOM_UNMARKED);
}

TEST(engine_loading, level_scene_says_what_starts_active)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t other = fixture_create(&f, NMO_CID_3DENTITY, "Other");
    nmo_object_id_t starts_in = 0, waits_in = 0, elsewhere_in = 0;
    nmo_object_id_t starts = fixture_add_script(&f, "Starts", &starts_in);
    nmo_object_id_t waits = fixture_add_script(&f, "Waits", &waits_in);
    nmo_object_id_t owner = f.owner_id;
    f.owner_id = other;
    nmo_object_id_t elsewhere = fixture_add_script(&f, "Elsewhere", &elsewhere_in);
    f.owner_id = owner;
    ASSERT_TRUE(starts != 0 && waits != 0 && elsewhere != 0);
    /* Other and its script are not in the scene */
    const nmo_object_id_t ids[3] = {owner, starts, waits};
    const uint32_t flags[3] = {
        CK_SCENEOBJECT_START_ACTIVATE,
        CK_SCENEOBJECT_START_ACTIVATE | CK_SCENEOBJECT_START_RESET,
        CK_SCENEOBJECT_START_DEACTIVATE | CK_SCENEOBJECT_START_RESET,
    };
    add_level_scene(&f, ids, flags, 3, NULL);
    fixture_begin_edit(&f);
    nmo_object_id_t scripts[3] = {starts, waits, elsewhere};
    nmo_object_id_t inputs[3] = {starts_in, waits_in, elsewhere_in};
    nmo_object_id_t nops[3];
    for (int i = 0; i < 3; i++) {
        nops[i] = fixture_block_in(&f, scripts[i], GUID_NOP, "Nop");
        ASSERT_TRUE(nops[i] != 0);
        fixture_link_in(&f, scripts[i], inputs[i], BLOCK_IN(&f, nops[i], 0), 0);
    }
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, nops[0]));
    ASSERT_EQ(0u, runs(&f, nops[1]));
    ASSERT_EQ(0u, runs(&f, nops[2]));
    ASSERT_TRUE(nmo_engine_object_is_active(f.engine, owner));
    ASSERT_FALSE(nmo_engine_object_is_active(f.engine, other));
    fixture_end(&f);
}

TEST(engine_loading, object_create_and_add_to_group)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t other = fixture_create(&f, NMO_CID_3DENTITY, "Other");
    nmo_object_id_t group = fixture_create(&f, NMO_CID_GROUP, "Group");
    nmo_group_state_t *state = (nmo_group_state_t *)fixture_state(&f, group);
    ASSERT_TRUE(other != 0 && state != NULL);
    nmo_ref_t *members = NULL;
    ASSERT_EQ(NMO_OK, nmo_array_extend(&state->object_ids, 1u, (void **)&members));
    members[0] = nmo_ref_from_id(other);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t create = fixture_block(&f, GUID_OBJECT_CREATE, "Create");
    nmo_object_id_t add = fixture_block(&f, GUID_ADD_TO_GROUP, "Add");
    nmo_object_id_t again = fixture_block(&f, GUID_ADD_TO_GROUP, "Again");
    ASSERT_TRUE(create != 0 && add != 0 && again != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, create, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, create, 0), BLOCK_IN(&f, add, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, add, 0), BLOCK_IN(&f, again, 0), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, create, 0), NMO_CID_DATAARRAY);
    fixture_input_value(&f, BLOCK_PIN(&f, create, 1), "Made", sizeof("Made"));
    nmo_object_id_t adds[2] = {add, again};
    for (int i = 0; i < 2; i++) {
        ASSERT_TRUE(fixture_target(&f, adds[i]) != 0);
        fixture_input_int(&f, fixture_target(&f, adds[i]), (int32_t)f.owner_id);
        fixture_input_int(&f, BLOCK_PIN(&f, adds[i], 0), (int32_t)group);
    }
    fixture_commit(&f, NULL);

    ASSERT_EQ(1, nmo_engine_group_count(f.engine, group));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    /* A new object with an ID of its own; a new data array is empty */
    uint32_t created = 0;
    read_value(&f, BLOCK_POUT(&f, create, 0), &created, sizeof(created));
    ASSERT_TRUE(created != 0 && created != f.owner_id && created != other);
    ASSERT_STR_EQ("Made", nmo_engine_object_name(f.engine, created));
    ASSERT_EQ(NMO_CID_DATAARRAY, nmo_engine_object_class(f.engine, created));
    ASSERT_EQ(0, nmo_engine_array_column_count(f.engine, created));
    ASSERT_EQ(0, nmo_engine_array_row_count(f.engine, created));
    /* Added once: CKGroup::AddObject refuses an object already in the group */
    ASSERT_EQ(2, nmo_engine_group_count(f.engine, group));
    ASSERT_EQ(other, nmo_engine_group_object(f.engine, group, 0));
    ASSERT_EQ(f.owner_id, nmo_engine_group_object(f.engine, group, 1));
    fixture_end(&f);
}

TEST(engine_loading, fill_group_by_class)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t first = fixture_create(&f, NMO_CID_3DOBJECT, "First");
    nmo_object_id_t part = fixture_create(&f, NMO_CID_BODYPART, "Part");
    nmo_object_id_t second = fixture_create(&f, NMO_CID_3DOBJECT, "Second");
    nmo_object_id_t camera = fixture_create(&f, NMO_CID_CAMERA, "Camera");
    nmo_object_id_t objects = fixture_create(&f, NMO_CID_GROUP, "Objects");
    nmo_object_id_t entities = fixture_create(&f, NMO_CID_GROUP, "Entities");
    ASSERT_TRUE(first != 0 && part != 0 && second != 0 && camera != 0 && objects != 0 &&
                entities != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t fills[2] = {fixture_block(&f, GUID_FILL_GROUP_BY_CLASS, "Objects"),
                                fixture_block(&f, GUID_FILL_GROUP_BY_CLASS, "Entities")};
    nmo_object_id_t groups[2] = {objects, entities};
    const int32_t classes[2] = {NMO_CID_3DOBJECT, NMO_CID_3DENTITY};
    for (int i = 0; i < 2; i++) {
        ASSERT_TRUE(fills[i] != 0 && fixture_target(&f, fills[i]) != 0);
        fixture_link(&f, f.script_in, BLOCK_IN(&f, fills[i], 0), 0);
        fixture_input_int(&f, fixture_target(&f, fills[i]), (int32_t)groups[i]);
        fixture_input_int(&f, BLOCK_PIN(&f, fills[i], 0), classes[i]);
        fixture_input_int(&f, BLOCK_PIN(&f, fills[i], 1), i); /* Derived Classes for the second */
    }
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    /* The class and the one after it when it derives from it (body parts), in creation order */
    ASSERT_EQ(3, nmo_engine_group_count(f.engine, objects));
    ASSERT_EQ(first, nmo_engine_group_object(f.engine, objects, 0));
    ASSERT_EQ(second, nmo_engine_group_object(f.engine, objects, 1));
    ASSERT_EQ(part, nmo_engine_group_object(f.engine, objects, 2));
    /* Every class deriving from 3D entities: the owner, the camera, the objects, the part */
    ASSERT_EQ(5, nmo_engine_group_count(f.engine, entities));
    ASSERT_EQ(f.owner_id, nmo_engine_group_object(f.engine, entities, 0));
    ASSERT_EQ(camera, nmo_engine_group_object(f.engine, entities, 1));
    fixture_end(&f);
}

TEST(engine_loading, objects_created_after_a_load_get_later_ids)
{
    save_loaded_file();
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t before = fixture_block(&f, GUID_OBJECT_CREATE, "Before");
    nmo_object_id_t load = fixture_block(&f, GUID_OBJECT_LOAD, "Load");
    nmo_object_id_t after = fixture_block(&f, GUID_OBJECT_CREATE, "After");
    ASSERT_TRUE(before != 0 && load != 0 && after != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, before, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, before, 0), BLOCK_IN(&f, load, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, load, 0), BLOCK_IN(&f, after, 0), 0);
    nmo_object_id_t creates[2] = {before, after};
    for (int i = 0; i < 2; i++) {
        fixture_input_int(&f, BLOCK_PIN(&f, creates[i], 0), NMO_CID_DATAARRAY);
        fixture_input_value(&f, BLOCK_PIN(&f, creates[i], 1), "Made", sizeof("Made"));
    }
    fixture_input_value(&f, BLOCK_PIN(&f, load, 0), "loaded.nmo", sizeof("loaded.nmo"));
    fixture_input_int(&f, BLOCK_PIN(&f, load, 2), NMO_CID_3DENTITY);
    fixture_commit(&f, NULL);
    nmo_engine_set_file_resolver(f.engine, resolve_scratch, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    uint32_t first = 0, master = 0, second = 0;
    read_value(&f, BLOCK_POUT(&f, before, 0), &first, sizeof(first));
    read_value(&f, BLOCK_POUT(&f, load, 1), &master, sizeof(master));
    read_value(&f, BLOCK_POUT(&f, after, 0), &second, sizeof(second));
    /* As CK's one ID counter: creation order is ID order across the load */
    ASSERT_TRUE(first != 0 && master != 0 && second != 0);
    ASSERT_TRUE(first < master);
    ASSERT_TRUE(master < second);
    fixture_end(&f);
}

static void count_slot_reads(const nmo_engine_event_t *event, void *user)
{
    if (event->kind == NMO_ENGINE_EVENT_OPERATION) {
        ++*(size_t *)user;
    }
}

typedef struct runtime_saver_log {
    unsigned saves, reads;
    bool reject;
} runtime_saver_log_t;

static nmo_status_t save_running_local(const void *instance, nmo_chunk_t *chunk, void *user)
{
    runtime_saver_log_t *log = user;
    const custom_ic_value_t *value = instance;
    ++log->saves;
    if (log->reject) return NMO_ERR_NOMEM;
    NMO_RETURN_IF_ERROR(nmo_chunk_write_identifier(chunk, 0x51));
    return nmo_chunk_write_dword(chunk, value->integer + 1);
}

static nmo_status_t read_running_local(void *instance, nmo_chunk_t *chunk, void *user)
{
    runtime_saver_log_t *log = user;
    custom_ic_value_t *value = instance;
    ++log->reads;
    NMO_RETURN_IF_ERROR(nmo_chunk_seek_identifier(chunk, 0x51));
    return nmo_chunk_read_dword(chunk, &value->integer);
}

TEST(engine_loading, behavior_snapshot_uses_the_custom_saver_and_keeps_a_previous_snapshot_on_failure)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    runtime_saver_log_t log = {0};
    nmo_type_registry_t *types = nmo_context_get_type_registry(f.ctx);
    const nmo_type_descriptor_t descriptor = {.guid = custom_ic_type, .name = "Runtime Saver Value",
        .size = sizeof(custom_ic_value_t), .alignment = _Alignof(custom_ic_value_t),
        .category = NMO_TYPE_CATEGORY_SCALAR, .valid = true};
    ASSERT_EQ(NMO_OK, nmo_type_registry_begin_update(types));
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(types, &descriptor));
    ASSERT_EQ(NMO_OK, nmo_type_registry_register_saver_manager(
        types, custom_ic_manager, "Runtime Saver", save_running_local, read_running_local, &log));
    ASSERT_EQ(NMO_OK, nmo_type_registry_set_type_manager(types, custom_ic_type, custom_ic_manager));
    ASSERT_EQ(NMO_OK, nmo_type_registry_finalize(types));
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t local = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                   custom_ic_type, "Saved", &local));
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));

    custom_ic_value_t value = {.integer = 21};
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, local, &value, sizeof(value)));
    uint32_t saved = eng_save_state(f.engine, f.script_id, 0);
    ASSERT_TRUE(saved != 0);
    ASSERT_EQ(1u, log.saves);
    value.integer = 99;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, local, &value, sizeof(value)));
    log.reject = true;
    ASSERT_EQ(0u, eng_save_state(f.engine, f.script_id, saved));
    ASSERT_EQ(2u, log.saves);
    ASSERT_TRUE(eng_read_state(f.engine, f.script_id, saved));
    ASSERT_EQ(1u, log.reads);
    read_value(&f, local, &value, sizeof(value));
    ASSERT_EQ(22u, value.integer);
    fixture_end(&f);
}

TEST(engine_loading, texture_load_without_input_stays_active_and_empty_name_skips_slot)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t texture = fixture_create(&f, NMO_CID_TEXTURE, "Texture");
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t load = fixture_block(&f, GUID_TEXTURE_LOAD, "Load");
    nmo_object_id_t failed = fixture_block(&f, GUID_NOP, "Failed");
    fixture_input_int(&f, fixture_target(&f, load), (int32_t)texture);
    fixture_input_value(&f, BLOCK_PIN(&f, load, 0), "", 1);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, load, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, load, 1), BLOCK_IN(&f, failed, 0), 0);
    nmo_object_id_t operand = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_INT, "Slot Operand", &operand));
    nmo_object_id_t operation = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_operation(f.tx, f.script_id, NMO_OP_GUID_ADD,
                                                    operand, operand, 0, &operation));
    const nmo_parameteroperation_state_t *state = fixture_state(&f, operation);
    ASSERT_NOT_NULL(state);
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, nmo_parameteroperation_out_id(state),
                                                        BLOCK_PIN(&f, load, 1)));
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    int32_t node = eng_map_get(&f.engine->node_map, load);
    ASSERT_TRUE(node >= 0);
    ASSERT_EQ(NMO_ENGINE_BR_ACTIVATENEXTFRAME, eng_execute_behavior(f.engine, node));
    ASSERT_FALSE(nmo_engine_io_is_active(f.engine, BLOCK_OUT(&f, load, 1)));
    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, true, true));
    size_t slot_reads = 0;
    nmo_engine_set_trace(f.engine, count_slot_reads, &slot_reads);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, failed));
    ASSERT_EQ(0u, slot_reads);
    fixture_end(&f);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(engine_loading, behavior_snapshot_uses_the_custom_saver_and_keeps_a_previous_snapshot_on_failure);
REGISTER_TEST(engine_loading, texture_load_without_input_stays_active_and_empty_name_skips_slot);
REGISTER_TEST(engine_loading, merging_scene_remaps_object_array_references_in_a_custom_initial_value);
REGISTER_TEST(engine_loading, custom_initial_values_remap_legacy_markers_and_keep_unmarked_data);
REGISTER_TEST(engine_loading, old_file_attributes_register_types_and_use_saved_parameters);
REGISTER_TEST(engine_loading, merge_as_scene_preserves_scene_membership_and_routes_level_outputs_by_type);
REGISTER_TEST(engine_loading, file_io_activation_and_wait_survive_until_a_reset);
REGISTER_TEST(engine_loading, manager_budget_records_override_in_load_order_and_absence_preserves_it);
REGISTER_TEST(engine_loading, object_load_adds_the_file_to_the_level);
REGISTER_TEST(engine_loading, object_load_reset_clears_and_publishes_the_loaded_collection);
REGISTER_TEST(engine_loading, object_load_joins_the_current_secondary_scene_only_when_requested);
REGISTER_TEST(engine_loading, object_load_keeps_an_initial_value_of_a_2d_entity);
REGISTER_TEST(engine_loading, object_load_merges_a_level_without_flattening_secondary_scene_members);
REGISTER_TEST(engine_loading, merged_level_and_default_scene_transfer_attributes_and_object_outputs);
REGISTER_TEST(engine_loading, level_scene_says_what_starts_active);
REGISTER_TEST(engine_loading, object_create_and_add_to_group);
REGISTER_TEST(engine_loading, fill_group_by_class);
REGISTER_TEST(engine_loading, objects_created_after_a_load_get_later_ids);
TEST_MAIN_END()
