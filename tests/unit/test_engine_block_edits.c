/** Runtime edits must preserve retained IOs and the authored graph. */
#include "engine_fixture.h"
#include "format/nmo_chunk.h"
#include "../../src/engine/engine_internal.h"
#include "engine/nmo_engine_export.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_type_guids.h"

static nmo_engine_block_t runtime_block(engine_fixture_t *f, nmo_object_id_t id)
{
    return (nmo_engine_block_t){f->engine, eng_map_get(&f->engine->node_map, id)};
}

static nmo_object_id_t io_id(nmo_engine_block_t *block, bool output, int pos)
{
    const eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &block->engine->nodes)[block->node];
    const eng_io_t *io = eng_node_io(block->engine, node, output, pos);
    return io ? io->id : 0;
}

static void notify_edit(nmo_engine_block_t *block, bool settings)
{
    int32_t result = -1;
    nmo_object_id_t id = nmo_engine_block_id(block);
    nmo_status_t rc = settings ? nmo_engine_notify_behavior_settings_edited(block->engine, id, &result)
                               : nmo_engine_notify_behavior_edited(block->engine, id, &result);
    ASSERT_EQ(NMO_OK, rc);
    ASSERT_EQ(NMO_ENGINE_BR_OK, result);
}

static void local_int(nmo_engine_block_t *block, int pos, int32_t value)
{
    ASSERT_EQ(NMO_OK, nmo_engine_block_set_local_value(block, pos, &value, sizeof(value)));
}

TEST(block_edits, key_and_mouse_ports)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t keys = fixture_block(&f, NMO_GUID(0x1f49612e, 0x6cd63de0), "Keys");
    nmo_object_id_t mouse = fixture_block(&f, NMO_GUID(0x014d010b, 0x015d010b), "Mouse");
    ASSERT_TRUE(keys && mouse);
    fixture_input_int(&f, BLOCK_PIN(&f, keys, 0), 42);
    nmo_object_id_t listener = fixture_block(&f, NMO_GUID(0x302561c4, 0x0d282980), "Listener");
    fixture_link(&f, BLOCK_OUT(&f, mouse, 0), BLOCK_IN(&f, listener, 0), 0);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    nmo_engine_block_t key = runtime_block(&f, keys);
    ASSERT_TRUE(nmo_engine_block_append_output(&key, "Extra"));
    notify_edit(&key, false);
    ASSERT_EQ(3, nmo_engine_block_input_parameter_count(&key));
    ASSERT_STR_EQ("Key 2", nmo_engine_block_parameter_name(&key, NMO_ENGINE_PARAMETER_INPUT, 2));
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_KEY, nmo_engine_block_input_parameter_type(&key, 2)));
    nmo_engine_block_remove_output(&key, 2);
    nmo_engine_block_remove_output(&key, 1);
    notify_edit(&key, false);
    ASSERT_EQ(1, nmo_engine_block_input_parameter_count(&key));
    int32_t value = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_block_get_input_value(&key, 0, &value, sizeof(value)));
    ASSERT_EQ(42, value);

    nmo_engine_block_t m = runtime_block(&f, mouse);
    nmo_object_id_t first = io_id(&m, true, 0);
    local_int(&m, 0, 0);
    local_int(&m, 1, 2 | 16 | 128);
    notify_edit(&m, true);
    ASSERT_EQ(1, nmo_engine_block_input_count(&m));
    ASSERT_STR_EQ("In", nmo_engine_block_io_name(&m, false, 0));
    ASSERT_EQ(3, nmo_engine_block_output_count(&m));
    ASSERT_EQ(first, io_id(&m, true, 0));
    ASSERT_STR_EQ("Left Button Down Received", nmo_engine_block_io_name(&m, true, 0));
    ASSERT_STR_EQ("Right Button Up Received", nmo_engine_block_io_name(&m, true, 1));
    ASSERT_STR_EQ("Roll Received", nmo_engine_block_io_name(&m, true, 2));
    int32_t idx = eng_map_get(&f.engine->io_map, first);
    ASSERT_TRUE(idx >= 0 && NMO_ARRAY_DATA(eng_io_t, &f.engine->ios)[idx].first_out_link >= 0);

    local_int(&m, 0, 1);
    local_int(&m, 1, 255);
    const uint32_t reset[] = {NMO_ENGINE_MSG_RESET, NMO_ENGINE_MSG_RESUME};
    for (int k = 0; k < 2; ++k) {
        value = 1;
        for (int i = 2; i <= 4; ++i)
            ASSERT_EQ(NMO_OK, nmo_engine_block_set_output_value(&m, i, &value, sizeof(value)));
        ASSERT_EQ(NMO_ENGINE_BR_OK, eng_block_callback(f.engine, m.node, reset[k]));
        for (int i = 2; i <= 4; ++i) {
            ASSERT_EQ(NMO_OK, nmo_engine_block_get_output_value(&m, i, &value, sizeof(value)));
            ASSERT_EQ(0, value);
        }
        ASSERT_EQ(8, nmo_engine_block_output_count(&m));
        ASSERT_STR_EQ("On", nmo_engine_block_io_name(&m, false, 0));
        ASSERT_STR_EQ("Off", nmo_engine_block_io_name(&m, false, 1));
        ASSERT_EQ(first, io_id(&m, true, 0));
    }
    fixture_end(&f);
}

TEST(block_edits, proximity_replaces_only_changed_outputs)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t id = fixture_block(&f, NMO_GUID(0x5321cacb, 0xdcdc5213), "Proximity");
    ASSERT_TRUE(id != 0);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    nmo_engine_block_t b = runtime_block(&f, id);
    nmo_object_id_t original = io_id(&b, true, 0);
    local_int(&b, 1, 1 | 8);
    notify_edit(&b, true);
    ASSERT_EQ(3, nmo_engine_block_output_count(&b));
    ASSERT_STR_EQ("Else", nmo_engine_block_io_name(&b, true, 2));
    ASSERT_STR_EQ("In Range", nmo_engine_block_io_name(&b, true, 0));
    ASSERT_STR_EQ("Exit Range", nmo_engine_block_io_name(&b, true, 1));
    nmo_object_id_t replaced = io_id(&b, true, 0);
    ASSERT_TRUE(original != replaced);
    notify_edit(&b, true);
    ASSERT_EQ(replaced, io_id(&b, true, 0));
    for (int mask = 0; mask < 16; ++mask) {
        local_int(&b, 1, mask);
        notify_edit(&b, true);
        int count = 0;
        for (int bits = mask; bits; bits >>= 1) count += bits & 1;
        if ((mask & 3) != 3) {
            ASSERT_STR_EQ("Else", nmo_engine_block_io_name(&b, true, count));
            ++count;
        }
        ASSERT_EQ(count, nmo_engine_block_output_count(&b));
    }
    fixture_end(&f);
}

TEST(block_edits, streaming_callbacks)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t ids[] = {
        fixture_block(&f, NMO_GUID(0x7242794c, 0x98c2b340), "FIFO"),
        fixture_block(&f, NMO_GUID(0x7d037385, 0x12d62259), "LIFO"),
        fixture_block(&f, NMO_GUID(0x7160133a, 0x1f2532fe), "Keep Active"),
    };
    ASSERT_TRUE(ids[0] && ids[1] && ids[2]);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    for (int i = 0; i < 3; ++i) {
        nmo_engine_block_t b = runtime_block(&f, ids[i]);
        int initial = nmo_engine_block_output_count(&b);
        nmo_object_id_t first = io_id(&b, true, 0);
        if (i < 2) local_int(&b, 1, 1);
        ASSERT_TRUE(nmo_engine_block_append_input(&b, "Extra"));
        notify_edit(&b, false);
        ASSERT_EQ(initial + 1, nmo_engine_block_output_count(&b));
        ASSERT_STR_EQ(i < 2 ? "Out 3" : "Out 2", nmo_engine_block_io_name(&b, true, initial));
        eng_block_remove_io(&b, false, (uint32_t)initial, true);
        notify_edit(&b, false);
        ASSERT_EQ(initial, nmo_engine_block_output_count(&b));
        ASSERT_EQ(first, io_id(&b, true, 0));
        if (i == 2) continue;
        int32_t sp = -1;
        ASSERT_EQ(NMO_OK, nmo_engine_block_get_local_value(&b, 1, &sp, sizeof(sp)));
        ASSERT_EQ(1, sp);
        const uint32_t reset[] = {NMO_ENGINE_MSG_CREATE, NMO_ENGINE_MSG_LOAD, NMO_ENGINE_MSG_SETTINGSEDITED};
        for (int k = 0; k < 3; ++k) {
            local_int(&b, 1, 1);
            local_int(&b, 2, 2 - k);
            ASSERT_EQ(NMO_ENGINE_BR_OK, eng_block_callback(f.engine, b.node, reset[k]));
            size_t size;
            nmo_engine_block_local_data(&b, 0, &size, NULL);
            ASSERT_EQ((size_t)(2 - k) * sizeof(int32_t), size);
            ASSERT_EQ(NMO_OK, nmo_engine_block_get_local_value(&b, 1, &sp, sizeof(sp)));
            ASSERT_EQ(0, sp);
        }
    }
    fixture_end(&f);
}

TEST(block_edits, per_second_uses_original_output_guid)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t id = fixture_block(&f, NMO_GUID(0x448e54ce, 0x75a655c5), "Per Second");
    ASSERT_TRUE(id != 0);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    nmo_engine_block_t b = runtime_block(&f, id);
    ASSERT_TRUE(nmo_engine_block_retype_parameter(&b, NMO_ENGINE_PARAMETER_OUTPUT, 0, CKPGUID_INT, NULL));
    ASSERT_TRUE(nmo_engine_block_insert_parameter(&b, NMO_ENGINE_PARAMETER_OUTPUT, 1, CKPGUID_VECTOR, "Vector", false));
    notify_edit(&b, false);
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_FLOAT, nmo_engine_block_output_parameter_type(&b, 0)));
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_INT, nmo_engine_block_input_parameter_type(&b, 0)));
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_VECTOR, nmo_engine_block_input_parameter_type(&b, 1)));
    ASSERT_STR_EQ("pIn 1", nmo_engine_block_parameter_name(&b, NMO_ENGINE_PARAMETER_INPUT, 1));
    nmo_engine_block_remove_parameter(&b, NMO_ENGINE_PARAMETER_OUTPUT, 1);
    notify_edit(&b, false);
    ASSERT_EQ(1, nmo_engine_block_input_parameter_count(&b));
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_FLOAT, nmo_engine_block_input_parameter_type(&b, 0)));
    fixture_end(&f);
}

TEST(block_edits, component_layout_and_legacy_setting)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t id = fixture_block(&f, NMO_GUID(0x6e800755, 0x57b64acb), "Set");
    ASSERT_TRUE(id != 0);
    fixture_input_int(&f, BLOCK_PIN(&f, id, 0), 0);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    nmo_engine_block_t b = runtime_block(&f, id);
    nmo_engine_block_remove_parameter(&b, NMO_ENGINE_PARAMETER_LOCAL, 0);
    nmo_engine_block_set_version(&b, 0x10000);
    ASSERT_EQ(NMO_ENGINE_BR_OK, eng_block_callback(f.engine, b.node, NMO_ENGINE_MSG_LOAD));
    ASSERT_EQ(1, nmo_engine_block_local_parameter_count(&b));
    int32_t mode = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_block_get_local_value(&b, 0, &mode, sizeof(mode)));
    ASSERT_EQ(1, mode);
    ASSERT_TRUE(nmo_engine_block_insert_parameter(&b, NMO_ENGINE_PARAMETER_LOCAL, 1, CKPGUID_INT, "Obsolete", false));
    ASSERT_EQ(NMO_ENGINE_BR_OK, eng_block_callback(f.engine, b.node, NMO_ENGINE_MSG_LOAD));
    ASSERT_EQ(1, nmo_engine_block_local_parameter_count(&b));
    nmo_object_id_t source = nmo_engine_block_input_source(&b, 0);
    ASSERT_TRUE(nmo_engine_block_retype_parameter(&b, NMO_ENGINE_PARAMETER_OUTPUT, 0, CKPGUID_BOX, NULL));
    notify_edit(&b, false);
    ASSERT_EQ(2, nmo_engine_block_input_parameter_count(&b));
    ASSERT_EQ(source, nmo_engine_block_input_source(&b, 0));
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_VECTOR, nmo_engine_block_input_parameter_type(&b, 0)));
    ASSERT_TRUE(nmo_engine_block_retype_parameter(&b, NMO_ENGINE_PARAMETER_OUTPUT, 0, CKPGUID_COLOR, NULL));
    notify_edit(&b, false);
    ASSERT_EQ(4, nmo_engine_block_input_parameter_count(&b));
    ASSERT_STR_EQ("Component 4", nmo_engine_block_parameter_name(&b, NMO_ENGINE_PARAMETER_INPUT, 3));
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_FLOAT, nmo_engine_block_input_parameter_type(&b, 3)));
    fixture_end(&f);
}

enum struct_storage { MEMBER_IDS, EMPTY_TUPLE, SAVED_TUPLE, TYPE_MEMBER };

static void exercise_struct(enum struct_storage storage)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 4u * 1024u * 1024u;
#endif
    const nmo_guid_t type = NMO_GUID(0x6dd07027, 0x1f223344);
    const nmo_type_engine_member_t members[] = {
        {"Distance", 0, CKPGUID_FLOAT}, {"Index", 0, storage == TYPE_MEMBER ? CKPGUID_PARAMETERTYPE : CKPGUID_INT}
    };
    nmo_type_registry_t *types = nmo_context_get_type_registry(f.ctx);
    const nmo_type_descriptor_t desc = {
        .guid = type, .name = "Test Pair", .size = 8, .alignment = 4,
        .category = NMO_TYPE_CATEGORY_STRUCT, .valid = true,
        .engine = {.known = true, .default_size = 8, .parameter_flags = CKPARAMETERTYPE_STRUCT,
                   .members = members, .member_count = 2}
    };
    ASSERT_EQ(NMO_OK, nmo_type_registry_begin_update(types));
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(types, &desc));
    ASSERT_EQ(NMO_OK, nmo_type_registry_finalize(types));
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t set = fixture_block(&f, NMO_GUID(0x6e800755, 0x57b64acb), "Set");
    nmo_object_id_t get = fixture_block(&f, NMO_GUID(0x2689057b, 0x1a1a446a), "Get");
    ASSERT_TRUE(set && get);
    nmo_object_id_t out = BLOCK_POUT(&f, set, 0);
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_type(f.tx, out, type));
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_type(f.tx, BLOCK_PIN(&f, get, 0), type));
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, out, BLOCK_PIN(&f, get, 0)));
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_type(f.tx, BLOCK_PIN(&f, set, 1), members[1].type));
    const int32_t expected = storage == TYPE_MEMBER
        ? (int32_t)nmo_type_registry_find_by_guid(types, CKPGUID_FLOAT)->id : 27;
    float distance = 3.25f;
    fixture_input_value(&f, BLOCK_PIN(&f, set, 0), &distance, sizeof(distance));
    if (storage == SAVED_TUPLE) {
        /* With no source the second field must keep its authored value. */
        ASSERT_EQ(NMO_OK, nmo_script_edit_disconnect_parameter(f.tx, BLOCK_PIN(&f, set, 1)));
        const int32_t initial = 27;
        const nmo_parameter_struct_member_t saved[] = {
            {.type_guid = CKPGUID_FLOAT, .mode = CKPARAM_MODE_NONE},
            {.type_guid = CKPGUID_INT, .mode = CKPARAM_MODE_BUFFER,
             .buffer_data = &initial, .buffer_size = sizeof(initial)}
        };
        nmo_parameter_state_t *state = nmo_parameter_get_mutable_state(
            nmo_object_repository_find_by_id(f.repo, out));
        ASSERT_EQ(NMO_OK, nmo_parameter_set_struct(state, nmo_document_internal_arena(f.document), type, saved, 2));
    } else {
        fixture_input_int(&f, BLOCK_PIN(&f, set, 1), expected);
    }
    nmo_object_id_t ids[2];
    if (storage == MEMBER_IDS) {
        for (int i = 0; i < 2; ++i)
            ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                members[i].type, members[i].name, &ids[i]));
    }
    fixture_link(&f, f.script_in, BLOCK_IN(&f, set, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, set, 0), BLOCK_IN(&f, get, 0), 0);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    nmo_engine_block_t writer = runtime_block(&f, set), reader = runtime_block(&f, get);
    notify_edit(&writer, false);
    notify_edit(&reader, false);
    ASSERT_EQ(2, nmo_engine_block_input_parameter_count(&writer));
    ASSERT_EQ(2, nmo_engine_block_output_parameter_count(&reader));
    ASSERT_TRUE(nmo_guid_equals(members[1].type, nmo_engine_block_output_parameter_type(&reader, 1)));
    if (storage == MEMBER_IDS) ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, out, ids, sizeof(ids)));
    if (storage == SAVED_TUPLE) ASSERT_EQ(0, nmo_engine_block_input_source(&writer, 1));
#ifdef NMO_HAS_CHECKPOINTS
    nmo_region_image_t *image = nmo_region_image_create(f.engine->runtime_region);
    ASSERT_NOT_NULL(image);
    ASSERT_EQ(NMO_OK, nmo_engine_block_set_input_source_value(&writer, 0, &(float){99.0f}, sizeof(float)));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 10));
    float speculative = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_block_get_output_value(&reader, 0, &speculative, sizeof(speculative)));
    ASSERT_TRUE(speculative == 99.0f);
    ASSERT_EQ(NMO_OK, nmo_memory_region_restore(f.engine->runtime_region, image));
    nmo_region_image_destroy(image);
#endif
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 10));
    float result = 0;
    int32_t index = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_block_get_output_value(&reader, 0, &result, sizeof(result)));
    ASSERT_EQ(NMO_OK, nmo_engine_block_get_output_value(&reader, 1, &index, sizeof(index)));
    ASSERT_TRUE(result == distance);
    ASSERT_EQ(expected, index);
    int32_t words[2] = {0};
    nmo_engine_block_read_input_fields(&reader, 0, type, words, 2);
    ASSERT_EQ(expected, words[1]);
    if (storage == MEMBER_IDS) {
        nmo_object_id_t actual[2] = {0};
        ASSERT_EQ(NMO_OK, nmo_engine_block_get_output_value(&writer, 0, actual, sizeof(actual)));
        ASSERT_EQ(ids[0], actual[0]);
        ASSERT_EQ(ids[1], actual[1]);
    }
    {
        nmo_document_t *exported = NULL;
        ASSERT_EQ(NMO_OK, nmo_engine_export_document(f.engine, NULL, &exported, NULL));
        nmo_object_repository_t *repo = nmo_document_internal_repository(exported);
        nmo_object_t *behavior = nmo_object_repository_find_by_name(repo, "Set");
        ASSERT_NOT_NULL(behavior);
        const nmo_behavior_state_t *state = nmo_object_get_state(behavior);
        ASSERT_NOT_NULL(state);
        nmo_object_t *obj = nmo_object_repository_find_by_id(
            repo, nmo_behavior_ref_array_get_id(&state->out_parameters, 0));
        ASSERT_NOT_NULL(obj);
        ASSERT_EQ(NMO_CID_PARAMETEROUT, nmo_object_get_class_id(obj));
        ASSERT_TRUE(nmo_guid_equals(type, nmo_parameter_get_state(obj)->type_guid));
        ASSERT_EQ(CKPARAM_MODE_SUBCHUNK, nmo_parameter_get_state(obj)->mode);
        nmo_arena_t *scratch = nmo_arena_create(NULL, 4096);
        nmo_parameter_struct_member_t *got = NULL;
        size_t count;
        ASSERT_EQ(NMO_OK, nmo_parameter_read_struct(nmo_parameter_get_state(obj), scratch, &got, &count));
        ASSERT_EQ(2u, count);
        ASSERT_EQ(sizeof(distance), got[0].buffer_size);
        ASSERT_EQ(0, memcmp(got[0].buffer_data, &distance, sizeof(distance)));
        ASSERT_TRUE(nmo_guid_equals(members[1].type, got[1].type_guid));
        if (storage == TYPE_MEMBER) {
            nmo_guid_t guid = CKPGUID_FLOAT;
            ASSERT_EQ(sizeof(guid), got[1].buffer_size);
            ASSERT_EQ(0, memcmp(got[1].buffer_data, &guid, sizeof(guid)));
        } else {
            ASSERT_EQ(sizeof(index), got[1].buffer_size);
            ASSERT_EQ(0, memcmp(got[1].buffer_data, &index, sizeof(index)));
        }
        nmo_arena_destroy(scratch);
        nmo_document_release(exported);
    }
    ASSERT_TRUE(nmo_engine_block_retype_parameter(
        &reader, NMO_ENGINE_PARAMETER_INPUT, 0, CKPGUID_INT, NULL));
    notify_edit(&reader, false);
    ASSERT_EQ(0, nmo_engine_block_output_parameter_count(&reader));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_engine_block_pack_struct(NULL, 0));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_engine_block_pack_struct(&writer, -1));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_engine_block_unpack_struct(NULL, 0));
    fixture_end(&f);
}

TEST(block_edits, component_parameter_ids) { exercise_struct(MEMBER_IDS); }
TEST(block_edits, component_inline_tuple) { exercise_struct(EMPTY_TUPLE); }
TEST(block_edits, component_retains_unconnected_member) { exercise_struct(SAVED_TUPLE); }

TEST(block_edits, component_parameter_type) { exercise_struct(TYPE_MEMBER); }

TEST(block_edits, nested_component_preserves_members)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 4u * 1024u * 1024u;
#endif
    const nmo_guid_t inner = NMO_GUID(0x6dd07028, 0x1f223345);
    const nmo_type_engine_member_t inner_members[] = {{"F", 0, CKPGUID_FLOAT}, {"I", 0, CKPGUID_INT}};
    const nmo_guid_t type = NMO_GUID(0x6dd07027, 0x1f223344);
    const nmo_type_engine_member_t members[] = {{"Distance", 0, CKPGUID_FLOAT}, {"Index", 0, inner}};
    nmo_type_registry_t *types = nmo_context_get_type_registry(f.ctx);
    const nmo_type_descriptor_t desc = {.guid = type,
                                        .name = "Test Pair",
                                        .size = 8,
                                        .alignment = 4,
                                        .category = NMO_TYPE_CATEGORY_STRUCT,
                                        .valid = true,
                                        .engine = {.known = true,
                                                   .default_size = 8,
                                                   .parameter_flags = CKPARAMETERTYPE_STRUCT,
                                                   .members = members,
                                                   .member_count = 2}};
    ASSERT_EQ(NMO_OK, nmo_type_registry_begin_update(types));
    nmo_type_descriptor_t d2 = desc;
    d2.guid = inner;
    d2.name = "Inner";
    d2.engine.members = inner_members;
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(types, &d2));
    ASSERT_EQ(NMO_OK, nmo_type_registry_register(types, &desc));
    ASSERT_EQ(NMO_OK, nmo_type_registry_finalize(types));
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t set = fixture_block(&f, NMO_GUID(0x6e800755, 0x57b64acb), "Set");
    nmo_object_id_t get = fixture_block(&f, NMO_GUID(0x2689057b, 0x1a1a446a), "Get");
    ASSERT_TRUE(set && get);
    nmo_object_id_t out = BLOCK_POUT(&f, set, 0);
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_type(f.tx, out, type));
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_type(f.tx, BLOCK_PIN(&f, get, 0), type));
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, out, BLOCK_PIN(&f, get, 0)));
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_type(f.tx, BLOCK_PIN(&f, set, 1), inner));

    nmo_object_id_t source;
    ASSERT_EQ(NMO_OK, nmo_script_edit_ensure_input_parameter_source(f.tx, BLOCK_PIN(&f, set, 1), &source));
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_type(f.tx, source, inner));
    const float x = 2.5f;
    const int32_t y = 42;
    const nmo_parameter_struct_member_t saved[] = {
        {.type_guid = CKPGUID_FLOAT, .mode = CKPARAM_MODE_BUFFER, .buffer_data = &x, .buffer_size = 4},
        {.type_guid = CKPGUID_INT, .mode = CKPARAM_MODE_BUFFER, .buffer_data = &y, .buffer_size = 4}};
    nmo_parameter_state_t *st = nmo_parameter_get_mutable_state(nmo_object_repository_find_by_id(f.repo, source));
    ASSERT_EQ(NMO_OK, nmo_parameter_set_struct(st, nmo_document_internal_arena(f.document), inner, saved, 2));
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    nmo_engine_block_t writer = runtime_block(&f, set), reader = runtime_block(&f, get);
    notify_edit(&writer, false);
    notify_edit(&reader, false);
    int32_t words[2] = {0};
    ASSERT_EQ(NMO_OK, nmo_engine_block_read_input_fields_checked(&writer, 1, inner, words, 2));
    ASSERT_EQ(0, memcmp(&x, words, sizeof(x)));
    ASSERT_EQ(y, words[1]);
    ASSERT_EQ(NMO_OK, nmo_engine_block_pack_struct(&writer, 0));
    ASSERT_EQ(NMO_OK, nmo_engine_block_unpack_struct(&reader, 0));
    size_t size = 0;
    const void *raw = nmo_engine_block_output_data(&reader, 1, &size);
    ASSERT_NOT_NULL(raw);
    nmo_parameter_state_t param = {.type_guid = inner, .mode = CKPARAM_MODE_SUBCHUNK};
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096);
    ASSERT_EQ(NMO_OK, nmo_chunk_deserialize(raw, size, arena, &param.subchunk));
    size_t count;
    nmo_parameter_struct_member_t *fields;
    ASSERT_EQ(NMO_OK, nmo_parameter_read_struct(&param, arena, &fields, &count));
    ASSERT_EQ(2, count);
    ASSERT_EQ(sizeof(x), fields[0].buffer_size);
    ASSERT_EQ(0, memcmp(fields[0].buffer_data, &x, sizeof(x)));
    ASSERT_EQ(sizeof(y), fields[1].buffer_size);
    ASSERT_EQ(0, memcmp(fields[1].buffer_data, &y, sizeof(y)));
    nmo_arena_destroy(arena);
    fixture_end(&f);
}

TEST(block_edits, editing_physicalize_recreates_the_shape_inputs)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t block = fixture_block(&f, NMO_GUID(0x7522370e, 0x37ec15ec), "Physicalize");
    ASSERT_TRUE(block != 0);
    const nmo_behavior_state_t *state = fixture_state(&f, block);
    nmo_object_id_t previous = BLOCK_PIN(&f, block, 11);
    nmo_object_id_t surface = BLOCK_PIN(&f, block, 10);
    nmo_object_id_t settings[3];
    for (size_t i = 0; i < 3; i++) settings[i] = nmo_behavior_ref_array_get_id(&state->local_parameters, i);
    const char original[] = "Existing surface";
    nmo_object_id_t source = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_ensure_input_parameter_source(f.tx, surface, &source));
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, source, original, sizeof(original)));
    const int32_t counts[] = {2, 1, 1};
    for (size_t i = 0; i < 3; i++) {
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, settings[i], &counts[i], sizeof(counts[i])));
    }
    const char *names[] = {"convex 1", "convex 2", "ball position 1", "ball radius 1", "concave 1"};
    nmo_object_id_t pins[5] = {0};
    for (int edit = 0; edit < 2; edit++) {
        int32_t result = -1;
        ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_settings_edited(f.engine, block, &result));
        ASSERT_EQ(NMO_ENGINE_BR_OK, result);
        ASSERT_EQ(0, nmo_engine_object_class(f.engine, previous));
        for (size_t i = 0; i < 5; i++) {
            ASSERT_EQ(0, nmo_engine_object_class(f.engine, pins[i]));
            pins[i] = nmo_engine_object_named(f.engine, names[i], NMO_CID_PARAMETERIN);
            ASSERT_TRUE(pins[i] != 0);
            const void *value = NULL;
            ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_engine_param_value(f.engine, pins[i], &value, NULL, NULL));
        }
    }
    const int32_t negative = -1;
    for (size_t i = 0; i < 3; i++) {
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, settings[i], &negative, sizeof(negative)));
    }
    ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_settings_edited(f.engine, block, NULL));
    for (size_t i = 0; i < 5; i++) ASSERT_EQ(0, nmo_engine_object_class(f.engine, pins[i]));
    const void *data = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_param_value(f.engine, surface, &data, NULL, NULL));
    ASSERT_STR_EQ("Existing surface", (const char *)data);
    fixture_end(&f);
}

TEST(block_edits, editing_ball_joint_settings_recreates_the_optional_inputs)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t joint = fixture_block(&f, NMO_GUID(0x5e624f0a, 0x35160450), "Ball Joint");
    ASSERT_TRUE(joint != 0);
    const nmo_behavior_state_t *behavior = fixture_state(&f, joint);
    nmo_object_id_t setting = nmo_behavior_ref_array_get_id(&behavior->local_parameters, 1);
    nmo_object_id_t first_position = BLOCK_PIN(&f, joint, 1);
    ASSERT_TRUE(setting != 0 && first_position != 0);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));

    nmo_object_id_t old_position = 0, old_referential = 0;
    const int32_t on = 0x100;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, setting, &on, sizeof(on)));
    for (int edit = 0; edit < 2; edit++) {
        int32_t result = -1;
        ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_settings_edited(f.engine, joint, &result));
        ASSERT_EQ(NMO_ENGINE_BR_OK, result);
        nmo_object_id_t position = nmo_engine_object_named(f.engine, "Position 2", NMO_CID_PARAMETERIN);
        nmo_object_id_t referential = nmo_engine_object_named(f.engine, "Referential 2", NMO_CID_PARAMETERIN);
        ASSERT_TRUE(position != 0 && position != old_position);
        ASSERT_TRUE(referential != 0 && referential != old_referential);
        ASSERT_EQ(0, nmo_engine_object_class(f.engine, old_position));
        ASSERT_EQ(0, nmo_engine_object_class(f.engine, old_referential));
        old_position = position;
        old_referential = referential;
    }
    const int32_t off = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, setting, &off, sizeof(off)));
    ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_settings_edited(f.engine, joint, NULL));
    ASSERT_EQ(0, nmo_engine_object_class(f.engine, old_position));
    ASSERT_EQ(0, nmo_engine_object_class(f.engine, old_referential));
    ASSERT_STR_EQ("Position 1", nmo_engine_object_name(f.engine, first_position));
    fixture_end(&f);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(block_edits, component_parameter_type);
    REGISTER_TEST(block_edits, nested_component_preserves_members);
    REGISTER_TEST(block_edits, key_and_mouse_ports);
    REGISTER_TEST(block_edits, proximity_replaces_only_changed_outputs);
    REGISTER_TEST(block_edits, streaming_callbacks);
    REGISTER_TEST(block_edits, per_second_uses_original_output_guid);
    REGISTER_TEST(block_edits, component_layout_and_legacy_setting);
    REGISTER_TEST(block_edits, component_parameter_ids);
    REGISTER_TEST(block_edits, component_inline_tuple);
    REGISTER_TEST(block_edits, component_retains_unconnected_member);
    REGISTER_TEST(block_edits, editing_physicalize_recreates_the_shape_inputs);
    REGISTER_TEST(block_edits, editing_ball_joint_settings_recreates_the_optional_inputs);
TEST_MAIN_END()
