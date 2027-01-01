#include "engine_fixture.h"
#include "engine/engine_internal.h"

#include "object/builtin/nmo_group_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/nmo_object_edit.h"
#include "object/nmo_ref.h"
#include "type/nmo_type_guids.h"

#define GUID_NOP NMO_GUID(0x302561c4, 0x0d282980)

/* The message types the fixture document declares; a type is its position. */
static const char *const message_names[] = {"OnClick", "Message A", "Message B"};
#define MSG_A 1
#define MSG_B 2

/* One script on the owner, with the message types declared. */
static void begin(engine_fixture_t *f)
{
    fixture_begin_document(f);
    fixture_install_messages(f, message_names, 3);
    f->script_id = fixture_add_script(f, "Script", &f->script_in);
    ASSERT_TRUE(f->script_id != 0);
    fixture_begin_edit(f);
}

static int wait_for_both(nmo_engine_block_t *block)
{
    nmo_engine_block_activate_input(block, 0, false);
    nmo_object_id_t owner = nmo_engine_block_owner(block);
    if (nmo_engine_block_register_wait(block, MSG_A, 0, owner) != NMO_OK ||
        nmo_engine_block_register_wait(block, MSG_B, 1, owner) != NMO_OK) {
        return NMO_ENGINE_BR_GENERICERROR;
    }
    return NMO_ENGINE_BR_OK;
}

TEST(engine_messages, separate_outputs_wait_independently)
{
    for (int split = 0; split <= 1; split++) {
        engine_fixture_t f;
        begin(&f);
        const nmo_engine_block_desc_t desc = {
            .guid = NMO_GUID(0xeb506901, 0x984afccc), .name = "Wait Both", .function = wait_for_both,
        };
        nmo_object_id_t wait = fixture_block(&f, desc.guid, "Wait Both");
        nmo_object_id_t a = fixture_block(&f, GUID_NOP, "A");
        nmo_object_id_t b = fixture_block(&f, GUID_NOP, "B");
        fixture_link(&f, f.script_in, BLOCK_IN(&f, wait, 0), 0);
        fixture_link(&f, BLOCK_OUT(&f, wait, 0), BLOCK_IN(&f, a, 0), 0);
        fixture_link(&f, BLOCK_OUT(&f, wait, 1), BLOCK_IN(&f, b, 0), 0);
        fixture_commit_bare(&f, NULL);
        ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_OK, nmo_engine_send_message(f.engine, split ? MSG_B : MSG_A, f.owner_id, 0));
        if (split) {
            ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
            ASSERT_TRUE(nmo_engine_behavior_flags(f.engine, wait) & CKBEHAVIOR_WAITSFORMESSAGE);
        }
        ASSERT_EQ(NMO_OK, nmo_engine_send_message(f.engine, split ? MSG_A : MSG_B, f.owner_id, 0));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
        ASSERT_FALSE(nmo_engine_behavior_flags(f.engine, wait) & CKBEHAVIOR_WAITSFORMESSAGE);
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
        ASSERT_EQ(1u, runs(&f, a));
        ASSERT_EQ(1u, runs(&f, b));
        fixture_end(&f);
    }
}

TEST(engine_messages, queued_slots_survive_pool_growth_and_reuse)
{
    engine_fixture_t f;
    begin(&f);
    fixture_commit_nop(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    nmo_engine_block_t observer = {.engine = f.engine};
    nmo_engine_block_set_waiting_for_messages(&observer, f.owner_id, true);
    enum { COUNT = ENG_MESSAGES_PER_PAGE * 5 + 3 };
    nmo_engine_message_t *messages[COUNT];
    for (int round = 0; round < 2; ++round) {
        for (int i = 0; i < COUNT; ++i) {
            ASSERT_EQ(NMO_OK, nmo_engine_message_create(f.engine, MSG_A, NMO_ENGINE_MESSAGE_SINGLE,
                                                        f.owner_id, 0, &messages[i]));
            ASSERT_EQ(NMO_OK, nmo_engine_message_send(messages[i]));
            nmo_engine_message_release(messages[i]);
        }
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1));
        ASSERT_EQ(COUNT, nmo_engine_block_last_frame_message_count(&observer, f.owner_id));
        for (int i = 0; i < COUNT; ++i)
            ASSERT_TRUE(messages[i] == nmo_engine_last_frame_message(f.engine, f.owner_id, i));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1));
        ASSERT_EQ(6u, f.engine->messages.pages.count);
    }
    fixture_end(&f);
}

TEST(engine_messages, resending_the_same_message_keeps_one_recipient_reference)
{
    engine_fixture_t f;
    begin(&f);
    nmo_object_id_t value = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_INT, "Owned", &value));
    fixture_commit_nop(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    nmo_engine_block_t observer = {.engine = f.engine};
    nmo_engine_block_set_waiting_for_messages(&observer, f.owner_id, true);
    nmo_engine_message_t *message = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_message_create(f.engine, MSG_A, NMO_ENGINE_MESSAGE_SINGLE,
                                                f.owner_id, 0, &message));
    ASSERT_EQ(NMO_OK, nmo_engine_message_add_parameter(message, value, true));
    ASSERT_EQ(NMO_OK, nmo_engine_message_send(message));
    ASSERT_EQ(NMO_OK, nmo_engine_message_send(message));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1));

    ASSERT_TRUE(message == nmo_engine_last_frame_message(f.engine, f.owner_id, 0));
    ASSERT_EQ(1, nmo_engine_block_last_frame_message_count(&observer, f.owner_id));
    ASSERT_EQ(value, nmo_engine_message_parameter(message, 0));
    nmo_engine_message_release(message);
    ASSERT_TRUE(eng_live_value_parameter(f.engine, value) != NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1));
    ASSERT_TRUE(eng_live_value_parameter(f.engine, value) == NULL);
    fixture_end(&f);
}

TEST(engine_messages, scriptless_beobjects_own_their_listener_counts_and_messages)
{
    engine_fixture_t f;
    begin(&f);
    nmo_object_id_t table = fixture_create(&f, NMO_CID_DATAARRAY, "Listener");
    nmo_object_id_t value = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_INT, "Owned", &value));
    fixture_commit_nop(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    ASSERT_NULL(eng_beobject_find(f.engine, table));
    nmo_engine_block_t observer = {.engine = f.engine};
    nmo_engine_block_set_waiting_for_messages(&observer, table, true);
    nmo_engine_block_set_waiting_for_messages(&observer, table, true);
    nmo_engine_block_set_waiting_for_messages(&observer, table, false);
    ASSERT_EQ(NMO_OK, nmo_engine_send_message(f.engine, MSG_A, table, 0));
    nmo_engine_message_t *broadcast = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_message_create(f.engine, MSG_B, NMO_ENGINE_MESSAGE_BROADCAST,
                                               NMO_CID_DATAARRAY, 0, &broadcast));
    ASSERT_EQ(NMO_OK, nmo_engine_message_add_parameter(broadcast, value, true));
    ASSERT_EQ(NMO_OK, nmo_engine_message_send(broadcast));
    nmo_engine_message_release(broadcast);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1.0f));
    ASSERT_EQ(2, nmo_engine_block_last_frame_message_count(&observer, table));
    ASSERT_EQ(MSG_A, nmo_engine_block_last_frame_message_type(&observer, table, 0));
    ASSERT_EQ(MSG_B, nmo_engine_block_last_frame_message_type(&observer, table, 1));
    ASSERT_TRUE(eng_live_value_parameter(f.engine, value) != NULL);
    nmo_engine_block_set_waiting_for_messages(&observer, table, false);
    nmo_engine_block_set_waiting_for_messages(&observer, table, false);
    ASSERT_EQ(0u, f.engine->messages.listeners.count);
    nmo_engine_destroy_object(f.engine, table);
    ASSERT_EQ(0, nmo_engine_block_last_frame_message_count(&observer, table));
    ASSERT_TRUE(eng_live_value_parameter(f.engine, value) == NULL);
    fixture_end(&f);
}

TEST(engine_messages, final_release_uses_live_delete_policy_and_only_attached_slots)
{
    engine_fixture_t f;
    begin(&f);
    nmo_object_id_t shared = 0, removed = 0, duplicate = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_INT, "Shared", &shared));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_INT, "Removed", &removed));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_INT, "Duplicate", &duplicate));
    fixture_commit_nop(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    nmo_engine_message_t *first = NULL, *second = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_message_create(f.engine, -1, NMO_ENGINE_MESSAGE_SINGLE,
                                                f.owner_id, 0, &first));
    ASSERT_EQ(NMO_OK, nmo_engine_message_create(f.engine, MSG_A, NMO_ENGINE_MESSAGE_SINGLE,
                                                f.owner_id, 0, &second));
    ASSERT_EQ(NMO_OK, nmo_engine_message_add_parameter(first, shared, true));
    ASSERT_EQ(NMO_OK, nmo_engine_message_add_parameter(second, shared, false));
    ASSERT_EQ(NMO_OK, nmo_engine_message_add_parameter(first, removed, true));
    ASSERT_EQ(NMO_OK, nmo_engine_message_remove_parameter(first, removed));
    ASSERT_EQ(NMO_OK, nmo_engine_message_add_parameter(first, duplicate, true));
    ASSERT_EQ(NMO_OK, nmo_engine_message_add_parameter(first, duplicate, true));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_engine_message_send(first));
    ASSERT_EQ(3u, nmo_engine_message_parameter_count(first));
    nmo_engine_message_release(first);
    ASSERT_TRUE(eng_live_value_parameter(f.engine, shared) != NULL);
    ASSERT_TRUE(eng_live_value_parameter(f.engine, removed) != NULL);
    ASSERT_TRUE(eng_live_value_parameter(f.engine, duplicate) == NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_message_add_parameter(second, shared, true));
    ASSERT_EQ(NMO_OK, nmo_engine_message_send(second));
    nmo_engine_message_release(second);
    ASSERT_TRUE(eng_live_value_parameter(f.engine, shared) != NULL);
    /* Reset runs the Message Manager even without a Level's initial state. */
    ASSERT_EQ(NMO_ERR_NOT_SUPPORTED, nmo_engine_reset(f.engine));
    ASSERT_TRUE(eng_live_value_parameter(f.engine, shared) == NULL);
    fixture_end(&f);
}

#ifdef NMO_HAS_CHECKPOINTS
TEST(engine_messages, created_object_document_and_next_id_follow_the_branch)
{
    engine_fixture_t f;
    begin(&f);
    f.region_capacity = 8u * 1024u * 1024u;
    fixture_commit_nop(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    nmo_memory_region_t *region = f.engine->runtime_region;
    nmo_region_image_t *root = nmo_region_image_create(region);
    ASSERT_NOT_NULL(root);
    nmo_object_id_t expected_id = 0, expected_next = 0;
    for (int branch = 0; branch < 2; ++branch) {
        nmo_object_id_t gate = eng_create_object(f.engine, NMO_CID_3DENTITY, "Gate");
        ASSERT_TRUE(gate != 0);
        ASSERT_STR_EQ("Gate", nmo_engine_object_name(f.engine, gate));
        if (branch == 0) expected_id = gate;
        ASSERT_EQ(expected_id, gate);
        nmo_region_image_t *created = nmo_region_image_create(region);
        ASSERT_NOT_NULL(created);
        ASSERT_EQ(NMO_OK, eng_destroy_objects(f.engine, &gate, 1, NULL));
        ASSERT_EQ(0u, nmo_engine_object_class(f.engine, gate));
        nmo_object_id_t next = eng_create_object(f.engine, NMO_CID_GROUP, "Following");
        ASSERT_TRUE(next != gate && next != 0);
        if (branch == 0) expected_next = next;
        ASSERT_EQ(expected_next, next);
        ASSERT_EQ(NMO_OK, nmo_memory_region_restore(region, created));
        ASSERT_STR_EQ("Gate", nmo_engine_object_name(f.engine, gate));
        ASSERT_EQ(0u, nmo_engine_object_class(f.engine, next));
        ASSERT_EQ(next, eng_create_object(f.engine, NMO_CID_GROUP, "Sibling"));
        ASSERT_STR_EQ("Sibling", nmo_engine_object_name(f.engine, next));
        nmo_region_image_destroy(created);
        ASSERT_EQ(NMO_OK, nmo_memory_region_restore(region, root));
        ASSERT_EQ(0u, nmo_engine_object_class(f.engine, gate));
        ASSERT_EQ(0u, nmo_engine_object_class(f.engine, next));
    }
    nmo_region_image_destroy(root);
    fixture_end(&f);
}

static void assert_engine_diag_eq(const nmo_engine_diagnostic_summary_t *a,
                                  const nmo_engine_diagnostic_summary_t *b)
{
    ASSERT_EQ(a->time_bits, b->time_bits);
    ASSERT_EQ(a->random_state, b->random_state);
    ASSERT_EQ(a->next_engine_id, b->next_engine_id);
    ASSERT_EQ(a->live_object_count, b->live_object_count);
    ASSERT_EQ(a->pending_message_count, b->pending_message_count);
    ASSERT_EQ(a->pending_message_hash, b->pending_message_hash);
    ASSERT_EQ(a->received_message_count, b->received_message_count);
    ASSERT_EQ(a->received_message_hash, b->received_message_hash);
    ASSERT_EQ(a->delayed_link_count, b->delayed_link_count);
    ASSERT_EQ(a->delayed_link_hash, b->delayed_link_hash);
    ASSERT_EQ(a->wait_count, b->wait_count);
    ASSERT_EQ(a->wait_hash, b->wait_hash);
    ASSERT_EQ(a->active_script_count, b->active_script_count);
    ASSERT_EQ(a->active_behavior_count, b->active_behavior_count);
    ASSERT_EQ(a->joint_count, b->joint_count);
}

TEST(engine_messages, data_array_parameter_attribute_and_group_mutations_roll_back)
{
    engine_fixture_t f;
    begin(&f);
    f.region_capacity = 4u * 1024u * 1024u;
    nmo_object_id_t nop = fixture_block(&f, GUID_NOP, "Holder");
    ASSERT_TRUE(nop != 0);
    nmo_object_id_t param = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(
        f.tx, nop, NMO_SCRIPT_EDIT_PARAM_OUT, CKPGUID_STRING, "TextParam", &param));
    ASSERT_TRUE(param != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, nop, 0), 0);

    nmo_manager_entry_create_options_t attr_opts = {
        .enabled = true, .attribute_type_guid = CKPGUID_INT, .category = "Test",
        .has_compatible_class_id = true, .compatible_class_id = NMO_CID_BEOBJECT,
        .has_flags = true, .flags = 0u
    };
    uint32_t attr_a = UINT32_MAX, attr_b = UINT32_MAX;
    ASSERT_EQ(NMO_OK, nmo_object_edit_ensure_attribute_manager_entry(
        nmo_script_edit_document_edit(f.tx), "AttrA", &attr_opts, &attr_a));
    ASSERT_EQ(NMO_OK, nmo_object_edit_ensure_attribute_manager_entry(
        nmo_script_edit_document_edit(f.tx), "AttrB", &attr_opts, &attr_b));
    fixture_commit_nop(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, param, "short", 6u));

    /* Set up runtime CKDataArray (INT, FLOAT, STRING, OBJECT), Attribute, and CKGroup. */
    nmo_object_id_t arr = eng_create_object(f.engine, NMO_CID_DATAARRAY, "ScoreTable");
    nmo_object_id_t grp = eng_create_object(f.engine, NMO_CID_GROUP, "ActiveGroup");
    ASSERT_TRUE(arr != 0 && grp != 0);
    ASSERT_EQ(NMO_OK, nmo_engine_array_insert_column(
        f.engine, arr, -1, CKARRAYTYPE_INT, NMO_GUID(0, 0)));
    ASSERT_EQ(NMO_OK, nmo_engine_array_insert_column(
        f.engine, arr, -1, CKARRAYTYPE_FLOAT, NMO_GUID(0, 0)));
    ASSERT_EQ(NMO_OK, nmo_engine_array_insert_column(
        f.engine, arr, -1, CKARRAYTYPE_STRING, NMO_GUID(0, 0)));
    ASSERT_EQ(NMO_OK, nmo_engine_array_insert_column(
        f.engine, arr, -1, CKARRAYTYPE_OBJECT, NMO_GUID(0, 0)));
    int32_t r0 = -1, r1 = -1;
    ASSERT_EQ(NMO_OK, nmo_engine_array_insert_row(f.engine, arr, -1, &r0));
    ASSERT_EQ(NMO_OK, nmo_engine_array_insert_row(f.engine, arr, -1, &r1));
    float f0 = 1.5f, f1 = -3.25f;
    uint32_t f0_bits = 0, f1_bits = 0;
    memcpy(&f0_bits, &f0, 4);
    memcpy(&f1_bits, &f1, 4);
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(
        f.engine, arr, r0, 0, &(nmo_engine_cell_t){.value = 10u}));
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(
        f.engine, arr, r0, 1, &(nmo_engine_cell_t){.value = f0_bits}));
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(
        f.engine, arr, r0, 2, &(nmo_engine_cell_t){.text = "alpha"}));
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(
        f.engine, arr, r0, 3, &(nmo_engine_cell_t){.value = f.owner_id}));
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(
        f.engine, arr, r1, 0, &(nmo_engine_cell_t){.value = 20u}));
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(
        f.engine, arr, r1, 1, &(nmo_engine_cell_t){.value = f1_bits}));
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(
        f.engine, arr, r1, 2, &(nmo_engine_cell_t){.text = "beta"}));
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(
        f.engine, arr, r1, 3, &(nmo_engine_cell_t){.value = grp}));

    ASSERT_TRUE(nmo_engine_object_set_attribute(f.engine, f.owner_id, (int32_t)attr_a));
    ASSERT_TRUE(eng_group_add(f.engine, grp, f.owner_id));

    nmo_engine_diagnostic_summary_t root_diag;
    ASSERT_TRUE(nmo_engine_diagnostic_summary(f.engine, &root_diag));
    nmo_region_image_t *root = nmo_region_image_create(f.engine->runtime_region);
    ASSERT_NOT_NULL(root);

    for (int pass = 0; pass < 2; ++pass) {
        /* Destructive branch mutations across DataArray, Parameter, Attribute, Group, RNG. */
        int32_t r2 = -1;
        ASSERT_EQ(NMO_OK, nmo_engine_array_insert_row(f.engine, arr, -1, &r2));
        ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(
            f.engine, arr, r2, 0, &(nmo_engine_cell_t){.value = 999u}));
        ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(f.engine, arr, r0, 2,
            &(nmo_engine_cell_t){.text = "mutated-very-long-string-for-realloc-check"}));
        ASSERT_EQ(NMO_OK, nmo_engine_array_remove_row(f.engine, arr, r1));
        ASSERT_EQ(2, nmo_engine_array_row_count(f.engine, arr));

        char big[200];
        memset(big, 'Z', sizeof(big) - 1u);
        big[sizeof(big) - 1u] = '\0';
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, param, big, sizeof(big)));
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, param, "ok", 3u));

        ASSERT_TRUE(nmo_engine_object_remove_attribute(f.engine, f.owner_id, (int32_t)attr_a));
        ASSERT_TRUE(nmo_engine_object_set_attribute(f.engine, f.owner_id, (int32_t)attr_b));
        nmo_object_id_t extra = eng_create_object(f.engine, NMO_CID_3DENTITY, "TempEntity");
        ASSERT_TRUE(extra != 0);
        ASSERT_TRUE(eng_group_add(f.engine, grp, extra));
        ASSERT_TRUE(eng_group_remove(f.engine, grp, f.owner_id));
        ASSERT_EQ(1, nmo_engine_group_count(f.engine, grp));
        ASSERT_EQ(extra, nmo_engine_group_object(f.engine, grp, 0));
        (void)eng_random_u15(f.engine);

        nmo_engine_diagnostic_summary_t branch_diag;
        ASSERT_TRUE(nmo_engine_diagnostic_summary(f.engine, &branch_diag));
        ASSERT_NE(root_diag.random_state, branch_diag.random_state);
        ASSERT_NE(root_diag.live_object_count, branch_diag.live_object_count);

        /* Restore and verify every container and diagnostic counter matches root. */
        ASSERT_EQ(NMO_OK, nmo_memory_region_restore(f.engine->runtime_region, root));
        nmo_engine_diagnostic_summary_t restored_diag;
        ASSERT_TRUE(nmo_engine_diagnostic_summary(f.engine, &restored_diag));
        assert_engine_diag_eq(&root_diag, &restored_diag);

        ASSERT_EQ(2, nmo_engine_array_row_count(f.engine, arr));
        nmo_engine_cell_t cell;
        ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(f.engine, arr, 0, 0, &cell));
        ASSERT_EQ(10u, cell.value);
        ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(f.engine, arr, 0, 1, &cell));
        ASSERT_EQ(f0_bits, cell.value);
        ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(f.engine, arr, 0, 2, &cell));
        ASSERT_STR_EQ("alpha", cell.text);
        ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(f.engine, arr, 1, 2, &cell));
        ASSERT_STR_EQ("beta", cell.text);
        ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(f.engine, arr, 1, 3, &cell));
        ASSERT_EQ(grp, cell.value);

        const void *pdata = NULL;
        size_t psize = 0;
        ASSERT_EQ(NMO_OK, nmo_engine_param_value(f.engine, param, &pdata, &psize, NULL));
        ASSERT_EQ(6u, psize);
        ASSERT_STR_EQ("short", (const char *)pdata);

        ASSERT_TRUE(nmo_engine_object_has_attribute(f.engine, f.owner_id, (int32_t)attr_a));
        ASSERT_FALSE(nmo_engine_object_has_attribute(f.engine, f.owner_id, (int32_t)attr_b));
        ASSERT_EQ(1, nmo_engine_group_count(f.engine, grp));
        ASSERT_EQ(f.owner_id, nmo_engine_group_object(f.engine, grp, 0));
        ASSERT_EQ(0u, nmo_engine_object_class(f.engine, extra));
    }

    nmo_region_image_destroy(root);
    fixture_end(&f);
}
#endif

TEST_MAIN_BEGIN()
#ifdef NMO_HAS_CHECKPOINTS
REGISTER_TEST(engine_messages, created_object_document_and_next_id_follow_the_branch);
REGISTER_TEST(engine_messages, data_array_parameter_attribute_and_group_mutations_roll_back);
#endif
REGISTER_TEST(engine_messages, queued_slots_survive_pool_growth_and_reuse);
REGISTER_TEST(engine_messages, resending_the_same_message_keeps_one_recipient_reference);
REGISTER_TEST(engine_messages, scriptless_beobjects_own_their_listener_counts_and_messages);
REGISTER_TEST(engine_messages, final_release_uses_live_delete_policy_and_only_attached_slots);
REGISTER_TEST(engine_messages, separate_outputs_wait_independently);
TEST_MAIN_END()
