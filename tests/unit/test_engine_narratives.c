/**
 * @file test_engine_narratives.c
 * @brief Narratives.dll's global state, initial condition, object state,
 *        rename and script blocks run in graphs.
 */

#include "engine_fixture.h"
#include "../../src/engine/engine_internal.h"

#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_level_schemas.h"
#include "object/builtin/nmo_parameterlocal_schemas.h"
#include "object/builtin/nmo_parameteroperation_schemas.h"
#include "object/builtin/nmo_scene_schemas.h"
#include "type/nmo_operations.h"
#include "type/nmo_param_guids.h"
#ifdef NMO_COW_ENABLED
#include "engine/nmo_engine_checkpoint_provider.h"
#include "engine/sdk/nmo_engine_overlay.h"
#include "object/nmo_object_enum_defs.h"
#include <string.h>
#endif

#define GUID_NOP NMO_GUID(0x302561c4, 0x0d282980)
#define GUID_ACTIVATE_GLOBAL_STATE NMO_GUID(0x373a615b, 0x769a6d53)
#define GUID_DEACTIVATE_GLOBAL_STATE NMO_GUID(0x520d14a5, 0x797502ae)
#define GUID_IS_GLOBAL_STATE_ACTIVE NMO_GUID(0x04e65bdd, 0x473c3681)
#define GUID_SET_IC NMO_GUID(0x72671a24, 0x161a2347)
#define GUID_RESTORE_IC NMO_GUID(0x766e4e44, 0x4fac6d52)
#define GUID_SAVE_STATE NMO_GUID(0x200123d8, 0x65f802b6)
#define GUID_READ_STATE NMO_GUID(0x3ab6273f, 0x578f7118)
#define GUID_OBJECT_RENAME NMO_GUID(0x4cae18cc, 0x03520c5a)
#define GUID_ATTACH_SCRIPT NMO_GUID(0x1dba5f4a, 0x14481212)
#define GUID_ACTIVATE_SCRIPT NMO_GUID(0x4c7e7bc3, 0x0b693155)
#define GUID_CALL_SCRIPT NMO_GUID(0x1a7d5b17, 0x70630fed)
#define GUID_SOUND_LOAD NMO_GUID(0x02bc537c, 0x147c22e0)
#define GUID_GET_CURRENT_SCENE NMO_GUID(0x00dc125f, 0x592b00a8)
#define GUID_REMOVE_OBJECT_FROM_SCENE NMO_GUID(0x683925f3, 0x6fdd3f16)
#define GUID_LAUNCH_SCENE NMO_GUID(0x188d6d43, 0x169613dd)

static nmo_object_id_t after(engine_fixture_t *f, nmo_guid_t guid, const char *name, nmo_object_id_t previous,
                             uint32_t delay)
{
    nmo_object_id_t id = fixture_block(f, guid, name);
    if (id != 0) {
        fixture_link(f, previous != 0 ? BLOCK_OUT(f, previous, 0) : f->script_in, BLOCK_IN(f, id, 0), delay);
    }
    return id;
}

static void target_of(engine_fixture_t *f, nmo_object_id_t block, nmo_object_id_t object)
{
    nmo_object_id_t target = fixture_target(f, block);
    ASSERT_TRUE(target != 0);
    fixture_input_int(f, target, (int32_t)object);
}

static void place_x(engine_fixture_t *f, nmo_object_id_t id, float x)
{
    nmo_3dentity_state_t *state = (nmo_3dentity_state_t *)fixture_state(f, id);
    ASSERT_NOT_NULL(state);
    memset(state->world_matrix, 0, sizeof(state->world_matrix));
    state->world_matrix[0] = state->world_matrix[5] = state->world_matrix[10] = state->world_matrix[15] = 1;
    state->world_matrix[12] = x;
    state->has_entityndata_chunk = 1;
}

static float x_of(engine_fixture_t *f, nmo_object_id_t id)
{
    float world[16];
    return nmo_engine_entity_world_matrix(f->engine, id, world) ? world[12] : -1000.0f;
}

static void move_x(engine_fixture_t *f, nmo_object_id_t id, float x)
{
    float world[16];
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f->engine, id, world));
    world[12] = x;
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f->engine, id, world, true));
}

#ifdef NMO_COW_ENABLED
TEST(engine_narratives, migrate_copied_entity_group_and_array_after_sender_exit)
{
    nmo_engine_transfer_t *packet = NULL;
    nmo_object_id_t expected = 0;
    nmo_rect_t bounds = {3.5f, -1.0f, 56.0f, 82.25f};
    for (int pass = 0; pass < 3; ++pass) {
        engine_fixture_t f;
        fixture_begin_document(&f);
        nmo_object_id_t entity = fixture_create(&f, NMO_CID_2DENTITY, "Panel");
        nmo_object_id_t group = fixture_create(&f, NMO_CID_GROUP, "Panels");
        nmo_object_id_t array = fixture_create(&f, NMO_CID_DATAARRAY, "Locations");
        if (pass == 1) fixture_create(&f, NMO_CID_MATERIAL, "Different ID space");
        f.script_id = fixture_add_script(&f, "Script", &f.script_in);
        fixture_begin_edit(&f);
        f.region_capacity = 8u * 1024u * 1024u;
        fixture_commit(&f, NULL);
        nmo_engine_t *e = f.engine;
        ASSERT_EQ(NMO_OK, nmo_engine_start(e, NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_OK, nmo_engine_step(e, 16.0f));
        ASSERT_EQ(NMO_OK, nmo_engine_array_insert_column(e, array, -1, CKARRAYTYPE_OBJECT, CKPGUID_OBJECT));
        ASSERT_EQ(NMO_OK, nmo_engine_array_insert_column(e, array, -1, CKARRAYTYPE_PARAMETER, CKPGUID_2DVECTOR));
        nmo_engine_checkpoint_t *root = NULL;
        ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture_sector_root(e, 0, &root));
        nmo_engine_checkpoint_stats_t before = nmo_engine_checkpoint_stats(root);
        size_t used = nmo_memory_region_used(e->runtime_region);
        if (!pass) {
            nmo_engine_transfer_begin(e);
            ASSERT_EQ(NMO_OK, nmo_engine_copy_objects(e, &entity, 1, false, &expected));
            ASSERT_TRUE(expected != 0);
            ASSERT_TRUE(eng_group_add(e, group, expected));
            ASSERT_EQ(NMO_OK, nmo_engine_array_insert_row(e, array, -1, NULL));
            nmo_engine_cell_t object = {.type = CKARRAYTYPE_OBJECT, .value = expected};
            ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(e, array, 0, 0, &object));
            ASSERT_TRUE(nmo_engine_entity2d_set_rect(e, expected, bounds));
            size_t bytes = 0;
            nmo_engine_checkpoint_stats_t stats;
            packet = nmo_engine_transfer_publish(e, root, 31, NULL, &bytes, NULL, &stats, NULL);
            ASSERT_NOT_NULL(packet);
            nmo_engine_checkpoint_stats_t after = nmo_engine_checkpoint_stats(root);
            ASSERT_TRUE(after.engine_bytes > before.engine_bytes);
            ASSERT_TRUE(after.handle_bytes > before.handle_bytes);
            ASSERT_EQ(before.engine_raw_bytes, after.engine_raw_bytes);
        } else if (pass == 1) {
            ASSERT_FALSE(nmo_engine_transfer_apply(e, root, 31, packet));
            ASSERT_TRUE(nmo_engine_checkpoint_matches(e, root));
            ASSERT_EQ(used, nmo_memory_region_used(e->runtime_region));
        } else {
            for (int i = 0; i < 2; ++i) {
                ASSERT_TRUE(nmo_engine_transfer_apply(e, root, 31, packet));
                ASSERT_EQ(NMO_OK, nmo_engine_step(e, 16.0f));
                ASSERT_EQ(expected, nmo_engine_group_object(e, group, 0));
                nmo_engine_cell_t object;
                ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(e, array, 0, 0, &object));
                ASSERT_EQ(expected, object.value);
                nmo_rect_t actual;
                ASSERT_TRUE(nmo_engine_entity2d_rect(e, expected, &actual));
                ASSERT_EQ(0, memcmp(&bounds, &actual, sizeof(actual)));
                ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(e, root));
                ASSERT_TRUE(nmo_engine_checkpoint_matches(e, root));
                ASSERT_EQ(used, nmo_memory_region_used(e->runtime_region));
                ASSERT_EQ(0, nmo_engine_group_count(e, group));
                ASSERT_EQ(0, nmo_engine_array_row_count(e, array));
            }
        }
        nmo_engine_checkpoint_destroy(root);
        fixture_end(&f);
    }
    nmo_engine_transfer_release(packet);
}
#endif

TEST(engine_narratives, global_states_enter_leave_and_test)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t state = fixture_create(&f, NMO_CID_STATE, "Night");
    ASSERT_TRUE(state != 0);
    nmo_object_id_t enter = after(&f, GUID_ACTIVATE_GLOBAL_STATE, "Activate", 0, 0);
    nmo_object_id_t test1 = after(&f, GUID_IS_GLOBAL_STATE_ACTIVE, "Is Active", enter, 0);
    nmo_object_id_t leave = after(&f, GUID_DEACTIVATE_GLOBAL_STATE, "Deactivate", test1, 0);
    nmo_object_id_t test2 = after(&f, GUID_IS_GLOBAL_STATE_ACTIVE, "Is Active Again", leave, 0);
    nmo_object_id_t yes = fixture_block(&f, GUID_NOP, "Yes");
    nmo_object_id_t no = fixture_block(&f, GUID_NOP, "No");
    ASSERT_TRUE(enter != 0 && test1 != 0 && leave != 0 && test2 != 0 && yes != 0 && no != 0);
    fixture_link(&f, BLOCK_OUT(&f, test2, 0), BLOCK_IN(&f, yes, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, test2, 1), BLOCK_IN(&f, no, 0), 0);
    nmo_object_id_t blocks[] = {enter, test1, leave, test2};
    for (int i = 0; i < 4; i++) {
        fixture_input_int(&f, BLOCK_PIN(&f, blocks[i], 0), (int32_t)state);
    }
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 10.0f));
    ASSERT_EQ(1u, runs(&f, leave)); /* only the first test's True leads there */
    ASSERT_EQ(0u, runs(&f, yes));
    ASSERT_EQ(1u, runs(&f, no)); /* left by then */
    ASSERT_TRUE(!eng_synchro(f.engine, state)->state_active);
    fixture_end(&f);
}

TEST(engine_narratives, missing_global_state_consumes_input_without_pulsing_out)
{
    const nmo_guid_t blocks[] = {GUID_ACTIVATE_GLOBAL_STATE, GUID_DEACTIVATE_GLOBAL_STATE};
    for (size_t i = 0; i < sizeof(blocks) / sizeof(blocks[0]); i++) {
        engine_fixture_t f;
        fixture_begin(&f);
        nmo_object_id_t block = after(&f, blocks[i], "Missing state", 0, 0);
        ASSERT_TRUE(block != 0);
        nmo_object_id_t input = BLOCK_IN(&f, block, 0), output = BLOCK_OUT(&f, block, 0);
        fixture_input_int(&f, BLOCK_PIN(&f, block, 0), 0);
        nmo_engine_options_t options = nmo_engine_options_default();
        options.fail_on = NMO_ENGINE_FAIL_BLOCK_ERROR;
        fixture_commit(&f, &options);

        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_engine_step(f.engine, 10.0f));
        nmo_engine_event_t failure;
        ASSERT_TRUE(nmo_engine_failure(f.engine, &failure));
        ASSERT_EQ(block, failure.behavior_id);
        ASSERT_EQ(NMO_ENGINE_BR_PARAMETERERROR, failure.result);
        ASSERT_FALSE(nmo_engine_io_is_active(f.engine, input));
        ASSERT_FALSE(nmo_engine_io_is_active(f.engine, output));
        fixture_end(&f);
    }
}

TEST(engine_narratives, set_ic_save_state_and_read_state_bring_the_object_back)
{
    engine_fixture_t f;
    fixture_begin(&f);
    place_x(&f, f.owner_id, 5.0f);
    nmo_object_id_t set_ic = after(&f, GUID_SET_IC, "Set IC", 0, 0);
    nmo_object_id_t restore = after(&f, GUID_RESTORE_IC, "Restore IC", set_ic, 1);
    nmo_object_id_t save = after(&f, GUID_SAVE_STATE, "Save State", restore, 1);
    nmo_object_id_t read = after(&f, GUID_READ_STATE, "Read State", save, 1);
    ASSERT_TRUE(set_ic != 0 && restore != 0 && save != 0 && read != 0);
    nmo_object_id_t blocks[] = {set_ic, restore, save, read};
    for (int i = 0; i < 4; i++) {
        target_of(&f, blocks[i], f.owner_id);
    }
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, BLOCK_POUT(&f, save, 0), BLOCK_PIN(&f, read, 0)));
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));

    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 10.0f)); /* Set IC at 5 */
    move_x(&f, f.owner_id, 7.0f);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 10.0f)); /* Restore IC */
    ASSERT_FLOAT_EQ(5.0f, x_of(&f, f.owner_id), 0.0f);
    move_x(&f, f.owner_id, 9.0f);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 10.0f)); /* Save State at 9 */
    move_x(&f, f.owner_id, 11.0f);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 10.0f)); /* Read State */
    ASSERT_FLOAT_EQ(9.0f, x_of(&f, f.owner_id), 0.0f);
    fixture_end(&f);
}

typedef struct reset_observation {
    nmo_object_id_t operation;
    unsigned reads;
} reset_observation_t;

static void observe_reset_input(const nmo_engine_event_t *event, void *user_data)
{
    reset_observation_t *observation = user_data;
    if (event->kind == NMO_ENGINE_EVENT_OPERATION && event->object_id == observation->operation) {
        observation->reads++;
    }
}

TEST(engine_narratives, attach_script_reads_reset_even_without_activation)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t holder = fixture_create(&f, NMO_CID_3DENTITY, "Holder");
    ASSERT_TRUE(holder != 0);
    nmo_object_id_t main_owner = f.owner_id;
    f.owner_id = holder;
    nmo_object_id_t template_in = 0;
    nmo_object_id_t template = fixture_add_script(&f, "Template", &template_in);
    ASSERT_TRUE(template != 0);
    f.owner_id = main_owner;
    f.script_id = fixture_add_script(&f, "Main", &f.script_in);
    fixture_begin_edit(&f);

    nmo_object_id_t attach = after(&f, GUID_ATTACH_SCRIPT, "Attach", 0, 0);
    ASSERT_TRUE(attach != 0);
    target_of(&f, attach, main_owner);
    fixture_input_int(&f, BLOCK_PIN(&f, attach, 0), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, attach, 1), (int32_t)template);
    fixture_input_int(&f, BLOCK_PIN(&f, attach, 2), 0);

    nmo_object_id_t value = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_BOOL, "Reset source", &value));
    reset_observation_t observation = {0};
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_operation_ex(f.tx, f.script_id, NMO_OP_GUID_NOT,
        CKPGUID_BOOL, CKPGUID_BOOL, CKPGUID_NONE, value, 0, 0, &observation.operation));
    const nmo_parameteroperation_state_t *operation = fixture_state(&f, observation.operation);
    ASSERT_NOT_NULL(operation);
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, nmo_parameteroperation_out_id(operation),
                                                        BLOCK_PIN(&f, attach, 3)));
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    nmo_engine_set_trace(f.engine, observe_reset_input, &observation);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 10.0f));
    ASSERT_EQ(1u, observation.reads);
    fixture_end(&f);
}

TEST(engine_narratives, legacy_activate_script_reads_reset_before_missing_script)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t activate = after(&f, GUID_ACTIVATE_SCRIPT, "Legacy Activate Script", 0, 0);
    ASSERT_TRUE(activate != 0);
    nmo_object_id_t script_pin = BLOCK_PIN(&f, activate, 0);
    nmo_object_id_t reset_pin = BLOCK_PIN(&f, activate, 1);
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_type(f.tx, script_pin, CKPGUID_SCRIPT));
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_type(f.tx, reset_pin, CKPGUID_BOOL));
    fixture_input_int(&f, script_pin, 0);
    nmo_object_id_t value = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                     CKPGUID_BOOL, "Reset source", &value));
    reset_observation_t observation = {0};
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_operation_ex(f.tx, f.script_id, NMO_OP_GUID_NOT,
        CKPGUID_BOOL, CKPGUID_BOOL, CKPGUID_NONE, value, 0, 0, &observation.operation));
    const nmo_parameteroperation_state_t *operation = fixture_state(&f, observation.operation);
    ASSERT_NOT_NULL(operation);
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, nmo_parameteroperation_out_id(operation), reset_pin));
    nmo_engine_options_t options = nmo_engine_options_default();
    options.fail_on = NMO_ENGINE_FAIL_BLOCK_ERROR;
    fixture_commit(&f, &options);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    nmo_engine_set_trace(f.engine, observe_reset_input, &observation);
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_engine_step(f.engine, 10.0f));
    nmo_engine_event_t failure;
    ASSERT_TRUE(nmo_engine_failure(f.engine, &failure));
    ASSERT_EQ(activate, failure.behavior_id);
    ASSERT_EQ(NMO_ENGINE_BR_PARAMETERERROR, failure.result);
    ASSERT_EQ(1u, observation.reads);
    fixture_end(&f);
}

typedef struct call_order {
    nmo_object_id_t delayed, continuation;
    nmo_object_id_t executed[2];
    unsigned count;
} call_order_t;

static void observe_call_order(const nmo_engine_event_t *event, void *user_data)
{
    call_order_t *order = user_data;
    if (event->kind != NMO_ENGINE_EVENT_EXECUTE ||
        (event->behavior_id != order->delayed && event->behavior_id != order->continuation)) return;
    if (order->count < 2) order->executed[order->count] = event->behavior_id;
    ++order->count;
}

TEST(engine_narratives, call_script_wait_completes_delayed_work_before_the_caller_continues)
{
    for (int32_t wait = 0; wait <= 1; ++wait) {
        engine_fixture_t f;
        fixture_begin_document(&f);
        f.script_id = fixture_add_script(&f, "Caller", &f.script_in);
        nmo_object_id_t callee_input = 0;
        nmo_object_id_t callee = fixture_add_script(&f, "Callee", &callee_input);
        ASSERT_TRUE(f.script_id != 0 && callee != 0);
        fixture_begin_edit(&f);

        nmo_object_id_t call = after(&f, GUID_CALL_SCRIPT, "Call", 0, 0);
        nmo_object_id_t done = after(&f, GUID_NOP, "After Call", call, 0);
        nmo_object_id_t first = fixture_block_in(&f, callee, GUID_NOP, "First");
        nmo_object_id_t delayed = fixture_block_in(&f, callee, GUID_NOP, "Delayed");
        ASSERT_TRUE(call != 0 && done != 0 && first != 0 && delayed != 0);
        fixture_link_in(&f, callee, callee_input, BLOCK_IN(&f, first, 0), 0);
        fixture_link_in(&f, callee, BLOCK_OUT(&f, first, 0), BLOCK_IN(&f, delayed, 0), 2);
        fixture_input_int(&f, BLOCK_PIN(&f, call, 0), 1);
        fixture_input_int(&f, BLOCK_PIN(&f, call, 1), (int32_t)callee);
        fixture_input_int(&f, BLOCK_PIN(&f, call, 2), wait);
        fixture_commit(&f, NULL);

        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
        call_order_t order = {.delayed = delayed, .continuation = done};
        nmo_engine_set_trace(f.engine, observe_call_order, &order);
        ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, true, true));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 10.0f));
        ASSERT_EQ(1u, runs(&f, first));
        ASSERT_EQ((uint64_t)wait, runs(&f, delayed));
        ASSERT_EQ(1u, runs(&f, done));
        ASSERT_EQ(1u + (unsigned)wait, order.count);
        if (wait != 0) ASSERT_EQ(delayed, order.executed[0]);
        ASSERT_EQ(done, order.executed[wait]);
        ASSERT_TRUE(!nmo_engine_behavior_is_active(f.engine, callee));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 10.0f));
        ASSERT_EQ((uint64_t)wait, runs(&f, delayed));
        fixture_end(&f);
    }
}

TEST(engine_narratives, asynchronous_sound_load_reports_failure_on_the_next_frame)
{
    engine_fixture_t f;
    fixture_begin(&f);
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 4u * 1024u * 1024u;
#endif
    nmo_object_id_t sound = fixture_create(&f, NMO_CID_WAVESOUND, "Sound");
    nmo_object_id_t load = after(&f, GUID_SOUND_LOAD, "Load", 0, 0);
    nmo_object_id_t failed = fixture_block(&f, GUID_NOP, "Failed");
    ASSERT_TRUE(sound != 0 && load != 0 && failed != 0);
    target_of(&f, load, sound);
    fixture_link(&f, BLOCK_OUT(&f, load, 1), BLOCK_IN(&f, failed, 0), 0);
    nmo_object_id_t async = nmo_behavior_ref_array_get_id(
        &((const nmo_behavior_state_t *)fixture_state(&f, load))->local_parameters, 2);
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_value(f.tx, async, "TRUE"));
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 10.0f));
    ASSERT_EQ(1u, runs(&f, load));
    ASSERT_EQ(0u, runs(&f, failed));
#ifdef NMO_HAS_CHECKPOINTS
    nmo_region_image_t *pending = nmo_region_image_create(f.engine->runtime_region);
    ASSERT_NOT_NULL(pending);
#endif
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 10.0f));
    ASSERT_EQ(1u, runs(&f, failed));
#ifdef NMO_HAS_CHECKPOINTS
    ASSERT_EQ(NMO_OK, nmo_memory_region_restore(f.engine->runtime_region, pending));
    ASSERT_EQ(0u, runs(&f, failed));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 10.0f));
    ASSERT_EQ(1u, runs(&f, failed));
    nmo_region_image_destroy(pending);
#endif
    fixture_end(&f);
}

TEST(engine_narratives, object_rename_and_attach_script)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t main_owner = f.owner_id;
    nmo_object_id_t holder = fixture_create(&f, NMO_CID_3DENTITY, "Holder");
    nmo_object_id_t receiver = fixture_create(&f, NMO_CID_3DENTITY, "Receiver");
    ASSERT_TRUE(holder != 0 && receiver != 0);
    f.owner_id = holder;
    nmo_object_id_t template_in = 0;
    nmo_object_id_t template = fixture_add_script(&f, "Template", &template_in);
    f.owner_id = main_owner;
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    ASSERT_TRUE(template != 0 && f.script_id != 0);
    /* A "This" local of the template script: its owner */
    nmo_object_id_t myself = fixture_create(&f, NMO_CID_PARAMETERLOCAL, "This");
    nmo_parameterlocal_state_t *myself_state = (nmo_parameterlocal_state_t *)fixture_state(&f, myself);
    ASSERT_NOT_NULL(myself_state);
    myself_state->is_myself = 1;
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(
        &((nmo_behavior_state_t *)fixture_state(&f, template))->local_parameters, myself, NULL));
    fixture_begin_edit(&f);
    nmo_object_id_t inner = fixture_block_in(&f, template, GUID_NOP, "Inner");
    ASSERT_TRUE(inner != 0);
    fixture_link_in(&f, template, template_in, BLOCK_IN(&f, inner, 0), 0);
    nmo_object_id_t rename = after(&f, GUID_OBJECT_RENAME, "Object Rename", 0, 0);
    nmo_object_id_t attach = after(&f, GUID_ATTACH_SCRIPT, "Attach Script", rename, 0);
    ASSERT_TRUE(rename != 0 && attach != 0);
    target_of(&f, rename, receiver);
    target_of(&f, attach, receiver);
    const char name[] = "Renamed";
    fixture_input_value(&f, BLOCK_PIN(&f, rename, 0), name, sizeof(name));
    fixture_input_int(&f, BLOCK_PIN(&f, attach, 1), (int32_t)template);
    fixture_input_int(&f, BLOCK_PIN(&f, attach, 0), 0); /* not dynamic */
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 10.0f));

    ASSERT_STR_EQ("Renamed", nmo_world_name(f.engine->world, receiver));
    nmo_object_id_t copy = 0;
    read_value(&f, BLOCK_POUT(&f, attach, 0), &copy, sizeof(copy));
    ASSERT_TRUE(copy != 0 && copy != template);
    int32_t node = eng_map_get(&f.engine->node_map, copy);
    ASSERT_TRUE(node >= 0);
    ASSERT_EQ(receiver, NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[node].owner);
    /* CKBehavior::SetOwner: the copy's "This" holds its new owner, the template's its own */
    int found = 0;
    for (size_t i = 0; i < f.engine->params.count; i++) {
        const eng_param_t *param = &NMO_ARRAY_DATA(eng_param_t, &f.engine->params)[i];
        if (!param->myself || eng_param_value(f.engine, param)->size < sizeof(uint32_t)) continue;
        uint32_t value = 0;
        memcpy(&value, eng_param_value(f.engine, param)->data, sizeof(value));
        if (param->myself_of == copy) {
            ASSERT_EQ(receiver, value);
            found++;
        } else if (param->myself_of == template) {
            ASSERT_EQ(holder, value);
        }
    }
    ASSERT_EQ(1, found);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 10.0f));
    ASSERT_TRUE(runs(&f, copy) >= 1u); /* the copy runs on its new owner */
    fixture_end(&f);
}

TEST(engine_narratives, attach_checks_owner_class_unless_a_target_is_used)
{
    for (int mode = 0; mode < 3; mode++) {
        engine_fixture_t f;
        fixture_begin(&f);
        nmo_object_id_t receiver = fixture_create(&f, mode == 2 ? NMO_CID_CAMERA : NMO_CID_BEOBJECT, "Receiver");
        nmo_behavior_state_t *state = fixture_state(&f, f.script_id);
        state->compatible_class_id = NMO_CID_3DENTITY;
        if (mode == 1) {
            nmo_object_id_t target = fixture_create(&f, NMO_CID_PARAMETERIN, "Target");
            ASSERT_TRUE(target != 0);
            nmo_behavior_set_target_parameter_id(state, target);
        }
        fixture_commit(&f, NULL);
        ASSERT_EQ(mode != 0, eng_attach_script(f.engine, f.script_id, receiver));
        int32_t node = eng_map_get(&f.engine->node_map, f.script_id);
        ASSERT_EQ(mode ? receiver : f.owner_id, NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[node].owner);
        const eng_object_t *original = eng_beobject_find(f.engine, f.owner_id);
        ASSERT_NOT_NULL(original);
        ASSERT_EQ(mode ? 0u : 1u, original->script_count);
        const eng_object_t *destination = eng_beobject_find(f.engine, receiver);
        if (mode) {
            ASSERT_NOT_NULL(destination);
            ASSERT_EQ(1u, destination->script_count);
            ASSERT_FALSE(eng_attach_script(f.engine, f.script_id, receiver));
            ASSERT_EQ(1u, destination->script_count);
        } else {
            ASSERT_NULL(destination);
        }
        fixture_end(&f);
    }
}

typedef struct script_order_log {
    nmo_object_id_t ids[4];
    unsigned count;
} script_order_log_t;

typedef struct owner_callback_log {
    nmo_object_id_t next_owner, reject_node;
    nmo_object_id_t reject_first_rollback;
    uint32_t reject_message;
    nmo_object_id_t nodes[16], owners[16];
    uint32_t messages[16];
    unsigned count;
} owner_callback_log_t;

static int observe_owner_change(nmo_engine_block_t *block, uint32_t message)
{
    owner_callback_log_t *log = nmo_engine_block_user_data(block);
    if (message != NMO_ENGINE_MSG_ATTACH && message != NMO_ENGINE_MSG_DETACH) return NMO_ENGINE_BR_OK;
    nmo_object_id_t node = nmo_engine_block_id(block), owner = nmo_engine_block_owner(block);
    if (log->count < 16) {
        unsigned i = log->count++;
        log->nodes[i] = node; log->owners[i] = owner; log->messages[i] = message;
    }
    if (node == log->reject_first_rollback && owner == log->next_owner &&
        message == NMO_ENGINE_MSG_DETACH) {
        log->reject_first_rollback = 0;
        return NMO_ENGINE_BR_GENERICERROR;
    }
    if (node == log->reject_node && message == log->reject_message &&
        (message == NMO_ENGINE_MSG_DETACH || owner == log->next_owner)) return NMO_ENGINE_BR_GENERICERROR;
    return NMO_ENGINE_BR_OK;
}

TEST(engine_narratives, owner_callbacks_veto_and_roll_back_the_whole_behavior_tree)
{
    for (unsigned mode = 0; mode < 4; mode++) {
        engine_fixture_t f;
        fixture_begin(&f);
        nmo_object_id_t receiver = fixture_create(&f, NMO_CID_3DENTITY, "Receiver");
        nmo_object_id_t a, b = 0;
        if (mode < 2) {
            nmo_behavior_state_t *state = fixture_state(&f, f.script_id);
            state->flags |= CKBEHAVIOR_USEFUNCTION;
            state->block_guid = GUID_NOP;
            a = f.script_id;
        } else {
            a = fixture_block(&f, GUID_NOP, "A");
            b = fixture_block(&f, GUID_NOP, "B");
        }
        fixture_commit_bare(&f, NULL);
        owner_callback_log_t log = {.next_owner = receiver, .reject_node = mode < 2 ? a : b,
            .reject_message = mode == 0 ? NMO_ENGINE_MSG_DETACH : NMO_ENGINE_MSG_ATTACH};
        if (mode == 3) log.reject_node = 0;
        const nmo_engine_block_desc_t desc = {.guid = GUID_NOP, .name = "Owner Observer",
            .callback = observe_owner_change, .user_data = &log};
        ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
        log.count = 0;
        ASSERT_EQ(mode == 3, eng_add_script(f.engine, f.script_id, receiver));
        int32_t root = eng_map_get(&f.engine->node_map, f.script_id);
        ASSERT_EQ(mode == 3 ? receiver : f.owner_id, NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[root].owner);
        if (b != 0) {
            ASSERT_EQ(mode == 3 ? receiver : f.owner_id, NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[eng_map_get(&f.engine->node_map, a)].owner);
            ASSERT_EQ(mode == 3 ? receiver : f.owner_id, NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[eng_map_get(&f.engine->node_map, b)].owner);
        }
        const unsigned expected_count[] = {1, 3, 7, 4};
        ASSERT_EQ(expected_count[mode], log.count);
        ASSERT_EQ(NMO_ENGINE_MSG_DETACH, log.messages[0]);
        ASSERT_EQ(f.owner_id, log.owners[0]);
        if (mode > 0) {
            ASSERT_EQ(NMO_ENGINE_MSG_ATTACH, log.messages[1]);
            ASSERT_EQ(receiver, log.owners[1]);
        }
        if (mode == 1) ASSERT_EQ(f.owner_id, log.owners[2]);
        if (mode == 2) {
            const nmo_object_id_t expected_nodes[] = {a, a, b, b, b, a, a};
            const uint32_t expected_messages[] = {4, 3, 4, 3, 3, 4, 3};
            const nmo_object_id_t expected_owners[] = {f.owner_id, receiver, f.owner_id, receiver, f.owner_id, receiver, f.owner_id};
            for (unsigned i = 0; i < 7; i++) {
                ASSERT_EQ(expected_nodes[i], log.nodes[i]);
                ASSERT_EQ(expected_messages[i], log.messages[i]);
                ASSERT_EQ(expected_owners[i], log.owners[i]);
            }
        }
        const eng_object_t *original = eng_beobject_find(f.engine, f.owner_id);
        ASSERT_NOT_NULL(original);
        ASSERT_EQ(1u, original->script_count);
        fixture_end(&f);
    }
}

TEST(engine_narratives, failed_attachment_retries_a_vetoed_child_rollback)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t receiver = fixture_create(&f, NMO_CID_3DENTITY, "Receiver");
    nmo_object_id_t a = fixture_block(&f, GUID_NOP, "A");
    nmo_object_id_t b = fixture_block(&f, GUID_NOP, "B");
    fixture_commit_bare(&f, NULL);
    owner_callback_log_t log = {.next_owner = receiver, .reject_node = b,
        .reject_message = NMO_ENGINE_MSG_ATTACH, .reject_first_rollback = a};
    const nmo_engine_block_desc_t desc = {.guid = GUID_NOP, .name = "Owner Observer",
        .callback = observe_owner_change, .user_data = &log};
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    ASSERT_FALSE(eng_add_script(f.engine, f.script_id, receiver));
    ASSERT_EQ(8u, log.count);
    for (unsigned i = 5; i < 8; i++) ASSERT_EQ(a, log.nodes[i]);
    ASSERT_EQ(NMO_ENGINE_MSG_DETACH, log.messages[5]);
    ASSERT_EQ(NMO_ENGINE_MSG_DETACH, log.messages[6]);
    ASSERT_EQ(NMO_ENGINE_MSG_ATTACH, log.messages[7]);
    ASSERT_EQ(receiver, log.owners[5]);
    ASSERT_EQ(receiver, log.owners[6]);
    ASSERT_EQ(f.owner_id, log.owners[7]);
    ASSERT_EQ(f.owner_id, NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[eng_map_get(&f.engine->node_map, a)].owner);
    ASSERT_EQ(f.owner_id, NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[eng_map_get(&f.engine->node_map, b)].owner);
    fixture_end(&f);
}

TEST(engine_narratives, myself_tracks_owner_type_and_keeps_the_native_partial_rollback)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t receiver = fixture_create(&f, NMO_CID_BEOBJECT, "Receiver");
    nmo_object_id_t myself = fixture_create(&f, NMO_CID_PARAMETERLOCAL, "This");
    nmo_parameterlocal_state_t *local = fixture_state(&f, myself);
    local->is_myself = 1;
    nmo_behavior_state_t *script = fixture_state(&f, f.script_id);
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&script->local_parameters, myself, NULL));
    nmo_object_id_t child = fixture_block(&f, GUID_NOP, "Child");
    fixture_commit_bare(&f, NULL);
    owner_callback_log_t log = {.next_owner = receiver, .reject_node = child,
        .reject_message = NMO_ENGINE_MSG_ATTACH};
    const nmo_engine_block_desc_t desc = {.guid = GUID_NOP, .name = "Owner Observer",
        .callback = observe_owner_change, .user_data = &log};
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    int32_t root = eng_map_get(&f.engine->node_map, f.script_id);
    int32_t param = eng_map_get(&f.engine->param_map, myself);
    ASSERT_TRUE(root >= 0 && param >= 0);
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_3DENTITY, NMO_ARRAY_DATA(eng_param_t, &f.engine->params)[param].type));

    ASSERT_EQ(NMO_ENGINE_BR_GENERICERROR, eng_set_behavior_owner(f.engine, root, receiver));
    ASSERT_EQ(f.owner_id, NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[root].owner);
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_BEOBJECT, NMO_ARRAY_DATA(eng_param_t, &f.engine->params)[param].type));
    nmo_object_id_t value = 0;
    read_value(&f, myself, &value, sizeof(value));
    ASSERT_EQ(receiver, value);
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_engine_set_param_value(f.engine, myself, &f.owner_id, sizeof(f.owner_id)));
    read_value(&f, myself, &value, sizeof(value));
    ASSERT_EQ(receiver, value);

    ASSERT_EQ(NMO_ENGINE_BR_OK, eng_set_behavior_owner(f.engine, root, 0));
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_BEOBJECT, NMO_ARRAY_DATA(eng_param_t, &f.engine->params)[param].type));
    read_value(&f, myself, &value, sizeof(value));
    ASSERT_EQ(0u, value);
    fixture_end(&f);
}

typedef struct state_log {
    nmo_object_id_t graph_local;
    int32_t graph_value, block_value;
    unsigned reads;
} state_log_t;

static int observe_read_state(nmo_engine_block_t *block, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_READSTATE) {
        state_log_t *log = nmo_engine_block_user_data(block);
        nmo_engine_t *engine = nmo_engine_block_engine(block);
        const void *data = NULL;
        size_t size = 0;
        if (nmo_engine_param_value(engine, log->graph_local, &data, &size, NULL) == NMO_OK &&
            size == sizeof(log->graph_value)) {
            memcpy(&log->graph_value, data, size);
        }
        nmo_engine_block_get_local_value(block, 0, &log->block_value, sizeof(log->block_value));
        log->reads++;
    }
    return NMO_ENGINE_BR_OK;
}

TEST(engine_narratives, reading_behavior_state_notifies_children_before_restoring_graph_locals)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t child = fixture_block(&f, GUID_NOP, "Observer");
    nmo_object_id_t graph_local = 0, block_local = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                   CKPGUID_INT, "Graph Value", &graph_local));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, child, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                   CKPGUID_INT, "Block Value", &block_local));
    fixture_commit_bare(&f, NULL);
    state_log_t log = {.graph_local = graph_local};
    const nmo_engine_block_desc_t desc = {.guid = GUID_NOP, .name = "Observer",
        .callback = observe_read_state, .user_data = &log};
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));
    ASSERT_EQ(NMO_OK, nmo_engine_configure_block_callback(f.engine, GUID_NOP,
                                                        NMO_ENGINE_CB_READSTATE, NULL));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));

    int32_t value = 3;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, graph_local, &value, sizeof(value)));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, block_local, &value, sizeof(value)));
    uint32_t state = eng_save_state(f.engine, f.script_id, 0);
    ASSERT_TRUE(state != 0);
    value = 9;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, graph_local, &value, sizeof(value)));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, block_local, &value, sizeof(value)));
    ASSERT_TRUE(eng_read_state(f.engine, f.script_id, state));
    ASSERT_EQ(1u, log.reads);
    ASSERT_EQ(9, log.graph_value);
    ASSERT_EQ(9, log.block_value);
    read_value(&f, graph_local, &value, sizeof(value));
    ASSERT_EQ(3, value);
    read_value(&f, block_local, &value, sizeof(value));
    ASSERT_EQ(9, value);
    fixture_end(&f);
}

static int log_script_order(nmo_engine_block_t *block)
{
    script_order_log_t *log = nmo_engine_block_user_data(block);
    if (log->count < 4) log->ids[log->count++] = nmo_engine_block_id(block);
    nmo_engine_block_activate_input(block, 0, false);
    return NMO_ENGINE_BR_OK;
}

TEST(engine_narratives, attaching_sorts_by_priority_and_preserves_equal_order)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t original = f.owner_id;
    nmo_object_id_t ids[4], input = 0;
    const int32_t priorities[] = {-5, 0, 5, 0};
    for (int i = 0; i < 4; i++) {
        if (i == 3) f.owner_id = fixture_create(&f, NMO_CID_3DENTITY, "Source");
        ids[i] = fixture_add_script(&f, "Function Script", &input);
        ASSERT_TRUE(ids[i] != 0);
        nmo_behavior_state_t *state = fixture_state(&f, ids[i]);
        state->flags |= CKBEHAVIOR_USEFUNCTION;
        state->block_guid = GUID_NOP;
        state->priority = priorities[i];
    }
    fixture_begin_edit(&f);
    fixture_commit_bare(&f, NULL);
    script_order_log_t log = {0};
    const nmo_engine_block_desc_t desc = {
        .guid = GUID_NOP, .name = "Order", .function = log_script_order, .user_data = &log,
    };
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));
    const eng_object_t *owner = eng_beobject_find(f.engine, original);
    ASSERT_NOT_NULL(owner);
    /* Loading preserves the saved order, even when it is not sorted. */
    ASSERT_EQ(ids[0], NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[NMO_ARRAY_DATA(int32_t, &f.engine->indexes)[owner->first_script]].id);
    ASSERT_TRUE(eng_attach_script(f.engine, ids[3], original));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(4u, log.count);
    const nmo_object_id_t expected[] = {ids[2], ids[1], ids[3], ids[0]};
    for (int i = 0; i < 4; i++) ASSERT_EQ(expected[i], log.ids[i]);
    fixture_end(&f);
}

TEST(engine_narratives, attach_block_keeps_created_output_and_flow_when_class_is_rejected)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t main_owner = f.owner_id;
    f.owner_id = fixture_create(&f, NMO_CID_CAMERA, "Template Owner");
    nmo_object_id_t template_owner = f.owner_id;
    nmo_object_id_t input = 0, template = fixture_add_script(&f, "Template", &input);
    nmo_behavior_state_t *state = fixture_state(&f, template);
    state->compatible_class_id = NMO_CID_CAMERA;
    f.owner_id = main_owner;
    f.script_id = fixture_add_script(&f, "Attach", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t attach = fixture_block(&f, GUID_ATTACH_SCRIPT, "Attach");
    nmo_object_id_t continued = fixture_block(&f, GUID_NOP, "Continued");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, attach, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, attach, 0), BLOCK_IN(&f, continued, 0), 0);
    target_of(&f, attach, main_owner); /* 3D Entity cannot host a Camera-only script */
    fixture_input_int(&f, BLOCK_PIN(&f, attach, 0), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, attach, 1), (int32_t)template);
    fixture_input_int(&f, BLOCK_PIN(&f, attach, 2), 0);
    nmo_engine_options_t options = nmo_engine_options_default();
    options.fail_on = NMO_ENGINE_FAIL_BLOCK_ERROR;
    fixture_commit(&f, &options);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, true, true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    nmo_object_id_t copy = 0;
    read_value(&f, BLOCK_POUT(&f, attach, 0), &copy, sizeof(copy));
    ASSERT_TRUE(copy != 0 && copy != template);
    int32_t node = eng_map_get(&f.engine->node_map, copy);
    ASSERT_TRUE(node >= 0);
    ASSERT_EQ(template_owner, NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[node].owner);
    const eng_object_t *owner = eng_beobject_find(f.engine, main_owner);
    ASSERT_NOT_NULL(owner);
    ASSERT_EQ(1u, owner->script_count);
    ASSERT_EQ(1u, runs(&f, continued));
    fixture_end(&f);
}

/* The owner's state at x, saved as a chunk (its initial value) */
static nmo_chunk_t *entity_ic(engine_fixture_t *f, nmo_object_id_t id, float x)
{
    nmo_arena_t *arena = nmo_document_internal_arena(f->document);
    nmo_3dentity_state_t saved = *(nmo_3dentity_state_t *)fixture_state(f, id);
    saved.world_matrix[12] = x;
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    if (chunk == NULL) {
        return NULL;
    }
    chunk->class_id = NMO_CID_3DENTITY;
    nmo_serialize_context_t context = nmo_serialize_context_create_nonfile(arena, f->repo, CK_STATESAVE_ALL);
    if (nmo_chunk_start_write(chunk) != NMO_OK || nmo_3dentity_vtable.serialize(&saved, chunk, NULL, &context) != NMO_OK) {
        return NULL;
    }
    nmo_chunk_close(chunk);
    return chunk;
}

/* A level whose scene holds `ids`, starting active and reset, with their initial values */
static void install_level_scene(engine_fixture_t *f, const nmo_object_id_t *ids, nmo_chunk_t *const *ics, size_t count)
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
        descs[i].ref = nmo_ref_from_id(ids[i]);
        descs[i].flags = CK_SCENEOBJECT_START_ACTIVATE | CK_SCENEOBJECT_START_RESET;
        descs[i].initial_value = ics[i];
    }
    nmo_arena_t *arena = nmo_document_internal_arena(f->document);
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = NMO_CID_SCENE;
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_serialize_context_t context = nmo_serialize_context_create(arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_scene_serialize(&scene, chunk, NULL, &context));
    nmo_chunk_close(chunk);
    level->level_scene_chunk = chunk;
    nmo_scene_vtable.destroy(&scene, NULL, NULL);
}

TEST(engine_narratives, launch_scene_resets_the_level_scene_and_objects_leave_it)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    place_x(&f, f.owner_id, 3.0f);
    nmo_object_id_t other = fixture_create(&f, NMO_CID_3DENTITY, "Other");
    ASSERT_TRUE(other != 0);
    place_x(&f, other, 0.0f);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    nmo_object_id_t ids[] = {f.owner_id, f.script_id, other};
    nmo_chunk_t *ics[] = {entity_ic(&f, f.owner_id, 3.0f), NULL, NULL};
    ASSERT_NOT_NULL(ics[0]);
    install_level_scene(&f, ids, ics, 3);
    fixture_begin_edit(&f);
    nmo_object_id_t current = after(&f, GUID_GET_CURRENT_SCENE, "Get Current Scene", 0, 0);
    nmo_object_id_t remove = after(&f, GUID_REMOVE_OBJECT_FROM_SCENE, "Remove Object From Scene", current, 0);
    nmo_object_id_t launch = after(&f, GUID_LAUNCH_SCENE, "Launch Scene", remove, 0);
    ASSERT_TRUE(current != 0 && remove != 0 && launch != 0);
    target_of(&f, remove, other);
    fixture_input_int(&f, BLOCK_PIN(&f, launch, 2), 1); /* Reset */
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));
    ASSERT_TRUE(eng_in_scene(f.engine, other));

    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 10.0f));
    nmo_object_id_t scene = 1;
    read_value(&f, BLOCK_POUT(&f, current, 0), &scene, sizeof(scene));
    ASSERT_EQ(0u, scene); /* the level scene */
    ASSERT_TRUE(!eng_in_scene(f.engine, other));
    move_x(&f, f.owner_id, 100.0f);
    /* The launch happens as the next frame starts: the owner back at its initial value */
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 10.0f));
    ASSERT_FLOAT_EQ(3.0f, x_of(&f, f.owner_id), 0.0f);
    ASSERT_TRUE(runs(&f, current) >= 2u); /* the script ran again after the reset */
    fixture_end(&f);
}

#ifdef NMO_COW_ENABLED
static void *capture_copy_tag(void *provider, const void *base, const void *child,
                              uint64_t lineage, size_t *bytes)
{
    (void)base;
    (void)child;
    (void)lineage;
    *bytes = 0;
    return provider;
}

static bool accept_copy_tag(void *provider, uint64_t lineage, const void *packet)
{
    (void)provider;
    (void)packet;
    return lineage == 32;
}

TEST(engine_narratives, rejected_copy_keeps_root_available_for_another_layout)
{
    nmo_engine_transfer_t *packets[2] = {NULL, NULL};
    const nmo_engine_transfer_codec_t codec = {
        .ops = fixture_checkpoint_ops(), .capture = capture_copy_tag,
        .apply = accept_copy_tag, .release = fixture_ckpt_destroy
    };
    for (int pass = 0; pass < 3; ++pass) {
        engine_fixture_t f;
        fixture_begin_document(&f);
        nmo_object_id_t ids[2];
        ids[0] = fixture_create(&f, NMO_CID_2DENTITY, "A");
        ids[1] = fixture_create(&f, NMO_CID_2DENTITY, "B");
        f.script_id = fixture_add_script(&f, "Script", &f.script_in);
        fixture_begin_edit(&f);
        f.region_capacity = 8u * 1024u * 1024u;
        fixture_commit(&f, NULL);
        fixture_attach_stub_checkpoint_provider(&f);
        nmo_engine_t *e = f.engine;
        ASSERT_EQ(NMO_OK, nmo_engine_start(e, NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_OK, nmo_engine_step(e, 16.0f));
        nmo_engine_checkpoint_t *root = NULL;
        ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture_sector_root(e, 0, &root));
        if (pass < 2) {
            nmo_engine_transfer_begin(e);
            nmo_object_id_t copy = 0;
            ASSERT_EQ(NMO_OK, nmo_engine_copy_objects(e, &ids[pass], 1, false, &copy));
            size_t bytes = 0;
            nmo_engine_checkpoint_stats_t stats;
            packets[pass] = nmo_engine_transfer_publish(e, root, 31u + pass, &codec,
                                                        &bytes, NULL, &stats, NULL);
            ASSERT_NOT_NULL(packets[pass]);
        } else {
            size_t used = nmo_memory_region_used(e->runtime_region);
            size_t bytes = nmo_engine_checkpoint_stats(root).engine_bytes;
            ASSERT_FALSE(nmo_engine_transfer_apply(e, root, 31, packets[0]));
            ASSERT_TRUE(nmo_engine_checkpoint_matches(e, root));
            ASSERT_EQ(used, nmo_memory_region_used(e->runtime_region));
            ASSERT_EQ(bytes, nmo_engine_checkpoint_stats(root).engine_bytes);
            ASSERT_TRUE(nmo_engine_transfer_apply(e, root, 32, packets[1]));
            ASSERT_EQ(NMO_OK, nmo_engine_step(e, 16.0f));
            ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(e, root));
            ASSERT_TRUE(nmo_engine_transfer_apply(e, root, 32, packets[1]));
        }
        nmo_engine_checkpoint_destroy(root);
        fixture_end(&f);
    }
    nmo_engine_transfer_release(packets[0]);
    nmo_engine_transfer_release(packets[1]);
}
#endif

TEST_MAIN_BEGIN()
#ifdef NMO_COW_ENABLED
    REGISTER_TEST(engine_narratives, rejected_copy_keeps_root_available_for_another_layout);
#endif
#ifdef NMO_COW_ENABLED
    REGISTER_TEST(engine_narratives, migrate_copied_entity_group_and_array_after_sender_exit);
#endif
    REGISTER_TEST(engine_narratives, global_states_enter_leave_and_test);
    REGISTER_TEST(engine_narratives, missing_global_state_consumes_input_without_pulsing_out);
    REGISTER_TEST(engine_narratives, set_ic_save_state_and_read_state_bring_the_object_back);
    REGISTER_TEST(engine_narratives, object_rename_and_attach_script);
    REGISTER_TEST(engine_narratives, attach_script_reads_reset_even_without_activation);
    REGISTER_TEST(engine_narratives, legacy_activate_script_reads_reset_before_missing_script);
    REGISTER_TEST(engine_narratives, call_script_wait_completes_delayed_work_before_the_caller_continues);
    REGISTER_TEST(engine_narratives, asynchronous_sound_load_reports_failure_on_the_next_frame);
    REGISTER_TEST(engine_narratives, attach_checks_owner_class_unless_a_target_is_used);
    REGISTER_TEST(engine_narratives, owner_callbacks_veto_and_roll_back_the_whole_behavior_tree);
    REGISTER_TEST(engine_narratives, failed_attachment_retries_a_vetoed_child_rollback);
    REGISTER_TEST(engine_narratives, myself_tracks_owner_type_and_keeps_the_native_partial_rollback);
    REGISTER_TEST(engine_narratives, reading_behavior_state_notifies_children_before_restoring_graph_locals);
    REGISTER_TEST(engine_narratives, attaching_sorts_by_priority_and_preserves_equal_order);
    REGISTER_TEST(engine_narratives, attach_block_keeps_created_output_and_flow_when_class_is_rejected);
    REGISTER_TEST(engine_narratives, launch_scene_resets_the_level_scene_and_objects_leave_it);
TEST_MAIN_END()
