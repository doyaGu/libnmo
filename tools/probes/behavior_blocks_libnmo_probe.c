/* Audit acceptance probes: currently fail on the documented BB differences.
 * This is a manual probe, deliberately excluded from the passing CI suite.
 * Build out of tree with the same libraries as tests/unit/test_engine.
 */
#include "../../tests/unit/engine_fixture.h"
#include "engine/nmo_engine_block.h"
#include "object/builtin/nmo_parameteroperation_schemas.h"
#include "type/nmo_operations.h"
#include "type/nmo_type_guids.h"
#include "../../src/engine/engine_internal.h"

static int observed_outputs;
static int observe_shape(nmo_engine_block_t *b)
{
    observed_outputs = nmo_engine_block_output_count(b);
    nmo_engine_block_activate_input(b, 0, false);
    return NMO_ENGINE_BR_OK;
}

TEST(behavior_blocks_audit, all_but_one_edited_adds_output)
{
    engine_fixture_t f;
    fixture_begin(&f);
    const nmo_guid_t id = NMO_GUID(0x7ebc16ce, 0x75ba1301);
    nmo_object_id_t b = fixture_block(&f, id, "All But One"), in = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_io(f.tx, b, NMO_SCRIPT_EDIT_IO_INPUT, "In 2", &in));
    fixture_link(&f, f.script_in, BLOCK_IN(&f, b, 0), 0);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_edited(f.engine, b, NULL));
    /* Observe the resulting shape after the pack's notification above. */
    const nmo_engine_block_desc_t d = {.guid=id,.name="shape observer",.function=observe_shape};
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &d));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    printf("All But One outputs: expected=3 actual=%d\n", observed_outputs);
    ASSERT_EQ(3, observed_outputs);
    fixture_end(&f);
}

static unsigned operation_count;
static void count_operation(const nmo_engine_event_t *event, void *unused)
{
    (void)unused;
    if (event->kind == NMO_ENGINE_EVENT_OPERATION) ++operation_count;
}

TEST(behavior_blocks_audit, random_switch_reads_each_coefficient_once)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t sw = fixture_block(&f, NMO_GUID(0x79d72fde, 0x2e9d0912), "Random Switch");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, sw, 0), 0);
    nmo_object_id_t one = 0, zero = 0;
    const float a = 1, z = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL, CKPGUID_FLOAT, "One", &one));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL, CKPGUID_FLOAT, "Zero", &zero));
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_bytes(f.tx, one, (const uint8_t *)&a, sizeof(a)));
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_bytes(f.tx, zero, (const uint8_t *)&z, sizeof(z)));
    for (int i = 0; i < 2; ++i) {
        nmo_object_id_t op = 0;
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_operation(f.tx, f.script_id, NMO_OP_GUID_ADD, one, zero, 0, &op));
        const nmo_parameteroperation_state_t *state = fixture_state(&f, op);
        ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, nmo_parameteroperation_out_id(state), BLOCK_PIN(&f, sw, i)));
    }
    fixture_commit(&f, NULL);
    operation_count = 0;
    nmo_engine_set_trace(f.engine, count_operation, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    printf("Random Switch coefficient updates: expected=2 actual=%u\n", operation_count);
    ASSERT_EQ(2u, operation_count);
    fixture_end(&f);
}

TEST(behavior_blocks_audit, deleted_critical_owner_releases_lock)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t lock_id = fixture_create(&f, NMO_CID_CRITICALSECTION, "Lock");
    nmo_object_id_t b = fixture_create(&f, NMO_CID_3DENTITY, "B");
    fixture_commit(&f, NULL);
    eng_synchro_t *lock = eng_synchro(f.engine, lock_id);
    ASSERT_NOT_NULL(lock);
    ASSERT_TRUE(eng_critical_enter(lock, f.owner_id));
    nmo_engine_destroy_object(f.engine, f.owner_id);
    ASSERT_TRUE(eng_critical_enter(lock, b));
    fixture_end(&f);
}

TEST(behavior_blocks_audit, deleted_rendezvous_participant_is_removed)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t rendezvous = fixture_create(&f, NMO_CID_SYNCHRO, "Rendezvous");
    fixture_commit(&f, NULL);
    eng_synchro_t *state = eng_synchro(f.engine, rendezvous);
    ASSERT_NOT_NULL(state);
    state->max_waiters = 2;
    ASSERT_FALSE(eng_rendezvous_pass(f.engine, state, f.owner_id));
    ASSERT_EQ(1u, state->arrived.count);
    nmo_engine_destroy_object(f.engine, f.owner_id);
    ASSERT_EQ(0u, state->arrived.count);
    fixture_end(&f);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(behavior_blocks_audit, all_but_one_edited_adds_output);
REGISTER_TEST(behavior_blocks_audit, random_switch_reads_each_coefficient_once);
REGISTER_TEST(behavior_blocks_audit, deleted_critical_owner_releases_lock);
REGISTER_TEST(behavior_blocks_audit, deleted_rendezvous_participant_is_removed);
TEST_MAIN_END()
