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
#include "engine/engine_internal.h"

#include <stdio.h>

#define GUID_NOP NMO_GUID(0x302561c4, 0x0d282980)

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
    fixture_commit_nop(&source, NULL);
    ASSERT_EQ(NMO_OK, nmo_document_save_file(source.document, resolve_scratch(NULL, "saved-io.nmo"), NULL));
    fixture_end(&source);

    engine_fixture_t host;
    fixture_begin_document(&host);
    fixture_begin_edit(&host);
    fixture_commit_nop(&host, NULL);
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
        fixture_commit_nop(&f, &options);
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
    nmo_arena_t *arena = nmo_document_internal_arena(f->document);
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
        nmo_script_edit_document_edit(f->tx), name, &options, &type));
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

static int32_t find_attribute_type(const engine_fixture_t *f, const char *name)
{
    for (size_t i = 0; i < f->engine->attributes.types.count; i++) {
        const eng_attribute_type_t *type = &NMO_ARRAY_DATA(eng_attribute_type_t, &f->engine->attributes.types)[i];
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
    fixture_commit_nop(&src, NULL);
    ASSERT_EQ(NMO_OK, nmo_document_save_file(src.document, resolve_scratch(NULL, "legacy-engine.nmo"), NULL));
    fixture_end(&src);

    engine_fixture_t f;
    fixture_begin(&f);
    fixture_commit_nop(&f, NULL);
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
    fixture_commit_nop(&src, NULL);
    ASSERT_EQ(NMO_OK, nmo_document_save_file(src.document, resolve_scratch(NULL, "merge-as-scene.nmo"), NULL));
    fixture_end(&src);

    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t host = 0;
    add_level_scene(&f, &f.owner_id, flags, 1, &host);
    fixture_begin_edit(&f);
    fixture_commit_nop(&f, NULL);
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
    ASSERT_EQ(scene, NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[node].owner);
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
    fixture_commit_nop(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, nops[0]));
    ASSERT_EQ(0u, runs(&f, nops[1]));
    ASSERT_EQ(0u, runs(&f, nops[2]));
    ASSERT_TRUE(nmo_engine_object_is_active(f.engine, owner));
    ASSERT_FALSE(nmo_engine_object_is_active(f.engine, other));
    fixture_end(&f);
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
    fixture_commit_nop(&f, NULL);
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

TEST_MAIN_BEGIN()
REGISTER_TEST(engine_loading, behavior_snapshot_uses_the_custom_saver_and_keeps_a_previous_snapshot_on_failure);
REGISTER_TEST(engine_loading, old_file_attributes_register_types_and_use_saved_parameters);
REGISTER_TEST(engine_loading, merge_as_scene_preserves_scene_membership_and_routes_level_outputs_by_type);
REGISTER_TEST(engine_loading, file_io_activation_and_wait_survive_until_a_reset);
REGISTER_TEST(engine_loading, manager_budget_records_override_in_load_order_and_absence_preserves_it);
REGISTER_TEST(engine_loading, level_scene_says_what_starts_active);
TEST_MAIN_END()
