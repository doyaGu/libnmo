/**
 * @file test_engine_io_pulses.c
 * @brief Pulses a caller stages on behavior IOs between engine calls.
 */

#include "engine_fixture.h"

#define GUID_NOP NMO_GUID(0x302561c4, 0x0d282980)

TEST(engine, explicit_pulses_are_consumed_by_the_called_graph)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t source = fixture_block(&f, GUID_NOP, "Source");
    nmo_object_id_t sink = fixture_block(&f, GUID_NOP, "Sink");
    nmo_object_id_t output = BLOCK_OUT(&f, source, 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, source, 0), 0);
    fixture_link(&f, output, BLOCK_IN(&f, sink, 0), 0);
    fixture_commit_nop(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_engine_set_io_active(NULL, output, true));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_engine_set_io_active(f.engine, source, true));
    ASSERT_EQ(NMO_OK, nmo_engine_set_io_active(f.engine, f.script_in, false));
    ASSERT_EQ(NMO_OK, nmo_engine_set_io_active(f.engine, output, true));
    ASSERT_TRUE(nmo_engine_io_is_active(f.engine, output));
    ASSERT_EQ(0u, nmo_engine_behavior_execution_count(f.engine, sink));
    nmo_engine_call_behavior(f.engine, f.script_id, false);
    ASSERT_FALSE(nmo_engine_io_is_active(f.engine, output));
    ASSERT_EQ(0u, nmo_engine_behavior_execution_count(f.engine, source));
    ASSERT_EQ(1u, nmo_engine_behavior_execution_count(f.engine, sink));
    nmo_engine_call_behavior(f.engine, f.script_id, false);
    ASSERT_EQ(1u, nmo_engine_behavior_execution_count(f.engine, sink));
    ASSERT_EQ(NMO_OK, nmo_engine_set_io_active(f.engine, f.script_in, true));
    nmo_engine_call_behavior(f.engine, f.script_id, false);
    ASSERT_EQ(1u, nmo_engine_behavior_execution_count(f.engine, source));
    ASSERT_EQ(2u, nmo_engine_behavior_execution_count(f.engine, sink));
    fixture_end(&f);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(engine, explicit_pulses_are_consumed_by_the_called_graph);
TEST_MAIN_END()
