/** @file test_engine_toolbox.c Regressions for the seven legacy Toolbox bindings. */

#include "engine_fixture.h"
#include "engine/sdk/nmo_engine_bitmap.h"
#include "engine/sdk/nmo_engine_font.h"
#include "engine/nmo_engine_render.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_parameteroperation_schemas.h"
#include "object/nmo_object_enum_defs.h"
#include "type/nmo_operations.h"
#include "type/nmo_param_guids.h"
#include "../../src/engine/engine_internal.h"
#include "../../src/engine/io/media/media.h"
#include "../../src/bb/terratools/toolbox/toolbox_manager.h"

#include <math.h>

#define GUID_LOOK_AT NMO_GUID(0x3d4861f8, 0x2861703d)
#define GUID_FLUSH NMO_GUID(0x734f73b4, 0x01fc79ac)
#define GUID_PRELOAD NMO_GUID(0x416b4f0e, 0x192d339a)
#define GUID_RESTORE_IC NMO_GUID(0x7e0f2f58, 0x232d3109)
#define GUID_SAVE_IC NMO_GUID(0x30362f34, 0x1935316f)
#define GUID_INPUT_STRING NMO_GUID(0x52fd6294, 0x612f51a5)
#define GUID_KEY_WAITER NMO_GUID(0x2ffb3ef0, 0x21807ae3)
#define GUID_CREATE_FONT_EX NMO_GUID(0x260e4eb0, 0x0e256b90)
#define GUID_NOP NMO_GUID(0x302561c4, 0x0d282980)

static nmo_object_id_t local_of(engine_fixture_t *f, nmo_object_id_t id, size_t position)
{
    const nmo_behavior_state_t *state = fixture_state(f, id);
    return nmo_behavior_ref_array_get_id(&state->local_parameters, position);
}

static nmo_engine_block_t block_handle(engine_fixture_t *f, nmo_object_id_t id)
{
    return (nmo_engine_block_t){f->engine, eng_map_get(&f->engine->node_map, id)};
}

static void step_script(engine_fixture_t *f, nmo_object_id_t script)
{
    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f->engine, script, true, true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f->engine, 16.0f));
}

typedef struct toolbox_inventory {
    nmo_engine_t *engine;
    size_t prototypes;
    size_t bound;
} toolbox_inventory_t;

static int count_toolbox_blocks(const nmo_behavior_proto_t *proto, void *data)
{
    toolbox_inventory_t *inventory = data;
    if (proto->dll != NULL && strcmp(proto->dll, "TT_Toolbox_RT.dll") == 0) {
        inventory->prototypes++;
        inventory->bound += nmo_engine_has_block(inventory->engine, proto->guid);
    }
    return 0;
}

TEST(engine_toolbox, the_terratools_pack_binds_the_entire_dll)
{
    engine_fixture_t f;
    fixture_begin(&f);
    fixture_commit_bare(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_bb_terratools_register(f.engine));
    toolbox_inventory_t inventory = {.engine = f.engine};
    nmo_behavior_registry_foreach(nmo_context_get_bb_registry(f.ctx), count_toolbox_blocks, &inventory);
    ASSERT_EQ(95u, inventory.prototypes);
    ASSERT_EQ(inventory.prototypes, inventory.bound);
    ASSERT_FALSE(nmo_engine_has_block(f.engine, GUID_NOP));
    fixture_end(&f);
}

TEST(engine_toolbox, the_virtools_pack_keeps_legacy_toolbox_bindings)
{
    engine_fixture_t f;
    fixture_begin(&f);
    fixture_commit_bare(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_bb_virtools_register(f.engine));
    const nmo_guid_t bindings[] = {GUID_LOOK_AT, GUID_FLUSH, GUID_RESTORE_IC, GUID_SAVE_IC,
                                   GUID_INPUT_STRING, GUID_KEY_WAITER, GUID_CREATE_FONT_EX};
    for (size_t i = 0; i < sizeof(bindings) / sizeof(bindings[0]); i++) {
        ASSERT_TRUE(nmo_engine_has_block(f.engine, bindings[i]));
    }
    ASSERT_FALSE(nmo_engine_has_block(f.engine, GUID_PRELOAD));
    fixture_end(&f);
}

typedef struct operation_trace {
    nmo_object_id_t ids[5];
    size_t count;
} operation_trace_t;

static void capture_operations(const nmo_engine_event_t *event, void *data)
{
    operation_trace_t *trace = data;
    if (event->kind == NMO_ENGINE_EVENT_OPERATION && trace->count < 5) {
        trace->ids[trace->count++] = event->object_id;
    }
}

TEST(engine_toolbox, look_at_reads_hierarchy_and_each_axis_in_order)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t look = fixture_block(&f, GUID_LOOK_AT, "Look");
    ASSERT_TRUE(look != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, look, 0), 0);
    const nmo_vector_t point = {3.0f, 4.0f, 5.0f};
    fixture_input_value(&f, BLOCK_PIN(&f, look, 0), &point, sizeof(point));
    fixture_input_int(&f, fixture_target(&f, look), (int32_t)f.owner_id);
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_value(f.tx, local_of(&f, look, 0), "FALSE"));
    nmo_object_id_t expected[4];
    for (size_t i = 0; i < 4; i++) {
        nmo_object_id_t operand = 0;
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
            CKPGUID_BOOL, "Operand", &operand));
        ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_value(f.tx, operand, i == 2 ? "FALSE" : "TRUE"));
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_operation(f.tx, f.script_id, NMO_OP_GUID_NOT,
            operand, 0, 0, &expected[i]));
        const nmo_parameteroperation_state_t *operation = fixture_state(&f, expected[i]);
        ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, nmo_parameteroperation_out_id(operation),
            BLOCK_PIN(&f, look, 3 + i)));
    }
    fixture_commit_bare(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_bb_terratools_register(f.engine));
    operation_trace_t trace = {0};
    nmo_engine_set_trace(f.engine, capture_operations, &trace);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(4u, trace.count);
    ASSERT_MEM_EQ(expected, trace.ids, sizeof(expected));
    float matrix[16];
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, f.owner_id, matrix));
    ASSERT_FLOAT_EQ(3.0f / sqrtf(34.0f), matrix[8], 1e-6f);
    ASSERT_FLOAT_EQ(0.0f, matrix[9], 1e-6f);
    ASSERT_FLOAT_EQ(5.0f / sqrtf(34.0f), matrix[10], 1e-6f);
    fixture_end(&f);
}

TEST(engine_toolbox, flush_evicts_resident_textures_and_checkpoint_restores_residency)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 4u * 1024u * 1024u;
#endif
    nmo_object_id_t texture = fixture_create(&f, NMO_CID_TEXTURE, "Texture");
    ASSERT_TRUE(texture != 0);
    nmo_object_id_t flush_in = 0;
    nmo_object_id_t flush_script = fixture_add_script(&f, "Flush", &flush_in);
    fixture_begin_edit(&f);
    nmo_object_id_t flush = fixture_block_in(&f, flush_script, GUID_FLUSH, "Flush");
    nmo_object_id_t preload = fixture_block_in(&f, flush_script, GUID_PRELOAD, "Preload");
    ASSERT_TRUE(flush && preload);
    fixture_link_in(&f, flush_script, flush_in, BLOCK_IN(&f, flush, 0), 0);
    fixture_link_in(&f, flush_script, BLOCK_OUT(&f, flush, 0), BLOCK_IN(&f, preload, 0), 0);
    fixture_commit_bare(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_bb_terratools_register(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    eng_texture_t *bitmap = eng_texture(f.engine, texture);
    ASSERT_TRUE(bitmap != NULL && eng_texture_create(f.engine, bitmap, 2, 2, 0));
    nmo_engine_image_t original;
    ASSERT_TRUE(nmo_engine_texture_image(f.engine, texture, &original));
    ASSERT_EQ(1, tt_toolbox_preload_textures_rt(f.engine));
#ifdef NMO_HAS_CHECKPOINTS
    ASSERT_TRUE(nmo_engine_at_checkpoint_boundary(f.engine));
    nmo_region_image_t *image = nmo_region_image_create(f.engine->runtime_region);
    ASSERT_NOT_NULL(image);
#endif
    step_script(&f, flush_script);
    int32_t loaded = -1;
    read_value(&f, BLOCK_POUT(&f, preload, 0), &loaded, sizeof(loaded));
    ASSERT_EQ(1, loaded);
    ASSERT_EQ(1u, nmo_engine_texture_flush_generation(f.engine));
    nmo_engine_image_t after;
    ASSERT_TRUE(nmo_engine_texture_image(f.engine, texture, &after));
    ASSERT_EQ(original.version, after.version);
    ASSERT_EQ(original.rgba, after.rgba);
#ifdef NMO_HAS_CHECKPOINTS
    ASSERT_TRUE(nmo_engine_at_checkpoint_boundary(f.engine));
    ASSERT_EQ(NMO_OK, nmo_memory_region_restore(f.engine->runtime_region, image));
    ASSERT_EQ(0u, nmo_engine_texture_flush_generation(f.engine));
    ASSERT_EQ(0, tt_toolbox_preload_textures_rt(f.engine));
    step_script(&f, flush_script);
    read_value(&f, BLOCK_POUT(&f, preload, 0), &loaded, sizeof(loaded));
    ASSERT_EQ(1, loaded);
    ASSERT_EQ(1u, nmo_engine_texture_flush_generation(f.engine));
    nmo_region_image_destroy(image);
#endif
    fixture_end(&f);
}

static void set_x(engine_fixture_t *f, nmo_object_id_t id, float x)
{
    float matrix[16];
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f->engine, id, matrix));
    matrix[12] = x;
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f->engine, id, matrix, true));
}

TEST(engine_toolbox, save_and_restore_ic_follow_the_hierarchy_flag)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t child = fixture_create(&f, NMO_CID_3DENTITY, "Child");
    nmo_3dentity_state_t *state = fixture_state(&f, child);
    ASSERT_NOT_NULL(state);
    state->parent = nmo_ref_from_id(f.owner_id);
    nmo_object_id_t save_in = 0, restore_in = 0;
    nmo_object_id_t save_script = fixture_add_script(&f, "Save", &save_in);
    nmo_object_id_t restore_script = fixture_add_script(&f, "Restore", &restore_in);
    fixture_begin_edit(&f);
    nmo_object_id_t save = fixture_block_in(&f, save_script, GUID_SAVE_IC, "Save");
    nmo_object_id_t restore = fixture_block_in(&f, restore_script, GUID_RESTORE_IC, "Restore");
    ASSERT_TRUE(save && restore);
    fixture_input_int(&f, fixture_target(&f, save), (int32_t)f.owner_id);
    fixture_input_int(&f, fixture_target(&f, restore), (int32_t)f.owner_id);
    fixture_input_int(&f, BLOCK_PIN(&f, save, 0), 1);
    fixture_input_int(&f, BLOCK_PIN(&f, restore, 0), 1);
    fixture_link_in(&f, save_script, save_in, BLOCK_IN(&f, save, 0), 0);
    fixture_link_in(&f, restore_script, restore_in, BLOCK_IN(&f, restore, 0), 0);
    fixture_commit_bare(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_bb_terratools_register(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    set_x(&f, f.owner_id, 2.0f);
    set_x(&f, child, 5.0f);
    step_script(&f, save_script);
    set_x(&f, f.owner_id, 9.0f);
    set_x(&f, child, 15.0f);
    step_script(&f, restore_script);
    float matrix[16];
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, f.owner_id, matrix));
    ASSERT_FLOAT_EQ(2.0f, matrix[12], 0.0f);
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, child, matrix));
    ASSERT_FLOAT_EQ(5.0f, matrix[12], 0.0f);
    fixture_end(&f);
}

TEST(engine_toolbox, key_waiter_replaces_the_key_port_and_off_takes_priority)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t wait = fixture_block(&f, GUID_KEY_WAITER, "Wait");
    nmo_object_id_t done = fixture_block(&f, GUID_NOP, "Done");
    ASSERT_TRUE(wait && done);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, wait, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, wait, 0), BLOCK_IN(&f, done, 0), 0);
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_value(f.tx, local_of(&f, wait, 0), "TRUE"));
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    nmo_engine_block_t block = block_handle(&f, wait);
    ASSERT_EQ(0, nmo_engine_block_input_parameter_count(&block));
    ASSERT_EQ(1, nmo_engine_block_output_parameter_count(&block));
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_KEY, nmo_engine_block_output_parameter_type(&block, 0)));

    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_TRUE(nmo_engine_behavior_is_active(f.engine, wait));
    nmo_engine_set_key(f.engine, 0x1E, true);
    nmo_engine_block_activate_input(&block, 1, true);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_FALSE(nmo_engine_behavior_is_active(f.engine, wait));
    ASSERT_EQ(0u, runs(&f, done));

    nmo_engine_set_key(f.engine, 0x1E, false);
    nmo_engine_set_key(f.engine, 0x30, true);
    step_script(&f, f.script_id);
    ASSERT_EQ(0u, runs(&f, done)); /* first buffered event is a release */
    nmo_engine_set_key(f.engine, 0x2E, true);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(1u, runs(&f, done));
    uint32_t key = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_block_get_output_value(&block, 0, &key, sizeof(key)));
    ASSERT_EQ(0x2Eu, key);

    int32_t specific = 0, result = -1;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, local_of(&f, wait, 0), &specific, sizeof(specific)));
    ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_settings_edited(f.engine, wait, &result));
    ASSERT_EQ(NMO_ENGINE_BR_OK, result);
    ASSERT_EQ(1, nmo_engine_block_input_parameter_count(&block));
    ASSERT_EQ(0, nmo_engine_block_output_parameter_count(&block));
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_KEY, nmo_engine_block_input_parameter_type(&block, 0)));
    fixture_end(&f);
}

static void expect_text(const nmo_engine_block_t *block, int pos, const char *expected)
{
    size_t size = 0;
    const char *text = nmo_engine_block_output_data(block, pos, &size);
    ASSERT_NOT_NULL(text);
    ASSERT_TRUE(size >= strlen(expected) + 1u);
    ASSERT_STR_EQ(expected, text);
}

TEST(engine_toolbox, input_string_replays_caret_repeats_and_end_key)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 4u * 1024u * 1024u;
#endif
    f.script_id = fixture_add_script(&f, "Editor", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t edit = fixture_block(&f, GUID_INPUT_STRING, "Input");
    ASSERT_TRUE(edit != 0);
    const char reset[] = "Seed";
    fixture_input_value(&f, BLOCK_PIN(&f, edit, 0), reset, sizeof(reset));
    fixture_input_int(&f, BLOCK_PIN(&f, edit, 1), 0x01);
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_value(f.tx, local_of(&f, edit, 4), "TRUE"));
    fixture_link(&f, f.script_in, BLOCK_IN(&f, edit, 0), 0);
    fixture_commit_bare(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_bb_terratools_register(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    nmo_engine_block_t block = block_handle(&f, edit);
    ASSERT_FALSE(nmo_engine_block_input_parameter_enabled(&block, 1));
    expect_text(&block, 0, "");
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    expect_text(&block, 0, "Seed\b");
    expect_text(&block, 1, "Seed");

    const int32_t multiline = 1;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, local_of(&f, edit, 2), &multiline, sizeof(multiline)));
    int32_t result = -1;
    ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_settings_edited(f.engine, edit, &result));
    ASSERT_EQ(NMO_ENGINE_BR_OK, result);
    ASSERT_TRUE(nmo_engine_block_input_parameter_enabled(&block, 1));
    expect_text(&block, 0, "");
    nmo_engine_block_activate_input(&block, 0, true); /* reinitialize the caret after settings edit */
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    nmo_engine_set_key(f.engine, 0x1E, true);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    expect_text(&block, 0, "Seeda\b");
#ifdef NMO_HAS_CHECKPOINTS
    ASSERT_TRUE(nmo_engine_at_checkpoint_boundary(f.engine));
    nmo_region_image_t *image = nmo_region_image_create(f.engine->runtime_region);
    ASSERT_NOT_NULL(image);
    const int passes = 2;
#else
    const int passes = 1;
#endif
    for (int pass = 0; pass < passes; pass++) {
#ifdef NMO_HAS_CHECKPOINTS
        if (pass != 0) {
            ASSERT_TRUE(nmo_engine_at_checkpoint_boundary(f.engine));
            ASSERT_EQ(NMO_OK, nmo_memory_region_restore(f.engine->runtime_region, image));
            expect_text(&block, 0, "Seeda\b");
        }
#endif
        nmo_engine_repeat_key(f.engine, 0x1E);
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
        expect_text(&block, 1, "Seedaa");
        nmo_engine_set_key(f.engine, 0x1C, true);
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
        expect_text(&block, 0, "Seedaa\n\b");
        nmo_engine_set_key(f.engine, 0x01, true);
        nmo_engine_set_key(f.engine, 0x30, true);
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
        expect_text(&block, 0, "Seedaa\n");
        ASSERT_FALSE(nmo_engine_behavior_is_active(f.engine, edit));
        uint32_t key = 0;
        ASSERT_EQ(NMO_OK, nmo_engine_block_get_output_value(&block, 2, &key, sizeof(key)));
        ASSERT_EQ(0x01u, key);
        if (pass == 0) {
            step_script(&f, f.script_id);
            nmo_engine_block_activate_input(&block, 1, true);
            ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
            expect_text(&block, 0, "Seed");
            nmo_engine_repeat_key(f.engine, 0x1E);
            ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
            ASSERT_EQ(0, nmo_engine_key_buffer_count(f.engine));
        }
    }
#ifdef NMO_HAS_CHECKPOINTS
    nmo_region_image_destroy(image);
#endif
    fixture_end(&f);
}

TEST(engine_toolbox, create_font_ex_applies_only_the_dlls_first_255_rows)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t texture = fixture_create(&f, NMO_CID_TEXTURE, "Atlas");
    nmo_object_id_t coordinates = fixture_create(&f, NMO_CID_DATAARRAY, "Coordinates");
    ASSERT_TRUE(texture && coordinates);
    f.script_id = fixture_add_script(&f, "Font", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t make = fixture_block(&f, GUID_CREATE_FONT_EX, "Create");
    ASSERT_TRUE(make != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, make, 0), 0);
    const char name[] = "ToolboxAtlas";
    fixture_input_value(&f, BLOCK_PIN(&f, make, 0), name, sizeof(name));
    fixture_input_int(&f, BLOCK_PIN(&f, make, 1), (int32_t)texture);
    fixture_input_int(&f, BLOCK_PIN(&f, make, 3), 0);
    const nmo_rect_t zone = {0, 0, 16, 16};
    fixture_input_value(&f, BLOCK_PIN(&f, make, 4), &zone, sizeof(zone));
    fixture_input_int(&f, BLOCK_PIN(&f, make, 6), (int32_t)coordinates);
    fixture_commit_bare(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_bb_terratools_register(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    eng_texture_t *bitmap = eng_texture(f.engine, texture);
    ASSERT_TRUE(bitmap != NULL && eng_texture_create(f.engine, bitmap, 16, 16, 0));
    for (int column = 0; column < 6; column++) {
        ASSERT_EQ(NMO_OK, nmo_engine_array_insert_column(f.engine, coordinates, -1, CKARRAYTYPE_FLOAT, NMO_GUID_NULL));
    }
    for (int row = 0; row < 256; row++) {
        ASSERT_EQ(NMO_OK, nmo_engine_array_insert_row(f.engine, coordinates, -1, NULL));
    }
    for (int column = 0; column < 6; column++) {
        float expected = (float)(column + 2) / 16.0f;
        nmo_engine_cell_t cell = {.type = CKARRAYTYPE_FLOAT};
        memcpy(&cell.value, &expected, sizeof(expected));
        ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(f.engine, coordinates, 254, column, &cell));
        ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(f.engine, coordinates, 255, column, &cell));
    }
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    int32_t font = 0;
    read_value(&f, BLOCK_POUT(&f, make, 0), &font, sizeof(font));
    ASSERT_EQ(1, font);
    ASSERT_STR_EQ(name, nmo_engine_font_name(f.engine, font));
    float glyphs[256][6];
    ASSERT_TRUE(nmo_engine_font_glyph_coordinates(f.engine, font, glyphs));
    for (int column = 0; column < 6; column++) {
        ASSERT_FLOAT_EQ((float)(column + 2) / 16.0f, glyphs[254][column], 0.0f);
    }
    ASSERT_NE(glyphs[254][0], glyphs[255][0]);
    fixture_end(&f);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(engine_toolbox, the_terratools_pack_binds_the_entire_dll);
REGISTER_TEST(engine_toolbox, the_virtools_pack_keeps_legacy_toolbox_bindings);
REGISTER_TEST(engine_toolbox, look_at_reads_hierarchy_and_each_axis_in_order);
REGISTER_TEST(engine_toolbox, flush_evicts_resident_textures_and_checkpoint_restores_residency);
REGISTER_TEST(engine_toolbox, save_and_restore_ic_follow_the_hierarchy_flag);
REGISTER_TEST(engine_toolbox, key_waiter_replaces_the_key_port_and_off_takes_priority);
REGISTER_TEST(engine_toolbox, input_string_replays_caret_repeats_and_end_key);
REGISTER_TEST(engine_toolbox, create_font_ex_applies_only_the_dlls_first_255_rows);
TEST_MAIN_END()
