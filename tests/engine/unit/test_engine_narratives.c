/**
 * @file test_engine_narratives.c
 * @brief Narratives.dll's global state, initial condition, object state,
 *        rename and script blocks run in graphs.
 */

#include "engine_fixture.h"
#include "engine/engine_internal.h"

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
        fixture_commit_nop(&f, NULL);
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
        fixture_commit_nop(&f, NULL);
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

TEST_MAIN_BEGIN()
#ifdef NMO_COW_ENABLED
    REGISTER_TEST(engine_narratives, migrate_copied_entity_group_and_array_after_sender_exit);
#endif
    REGISTER_TEST(engine_narratives, attach_checks_owner_class_unless_a_target_is_used);
    REGISTER_TEST(engine_narratives, owner_callbacks_veto_and_roll_back_the_whole_behavior_tree);
    REGISTER_TEST(engine_narratives, failed_attachment_retries_a_vetoed_child_rollback);
    REGISTER_TEST(engine_narratives, myself_tracks_owner_type_and_keeps_the_native_partial_rollback);
    REGISTER_TEST(engine_narratives, reading_behavior_state_notifies_children_before_restoring_graph_locals);
    REGISTER_TEST(engine_narratives, attaching_sorts_by_priority_and_preserves_equal_order);
TEST_MAIN_END()
