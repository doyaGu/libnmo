#include "engine_fixture.h"
#include "../../src/engine/engine_internal.h"

static void execute_delay_graph(engine_fixture_t *f, nmo_object_id_t graph, unsigned inputs)
{
    int32_t index = eng_map_get(&f->engine->node_map, graph);
    ASSERT_TRUE(index >= 0);
    const eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &f->engine->nodes)[index];
    for (uint32_t i = 0; i < node->input_count; i++) {
        if ((inputs & (1u << i)) != 0)
            eng_set_io_active(f->engine, *eng_index(f->engine, node->first_input + i), true);
    }
    ASSERT_EQ(NMO_ENGINE_BR_OK, eng_execute_behavior(f->engine, index));
}

TEST(engine_copy, copying_a_pending_graph_keeps_the_queue_but_clears_the_link_flags)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t graph = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_graph(f.tx, f.script_id, "Pending", &graph));
    nmo_object_id_t in = 0, out = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_io(f.tx, graph, NMO_SCRIPT_EDIT_IO_INPUT, "In", &in));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_io(f.tx, graph, NMO_SCRIPT_EDIT_IO_OUTPUT, "Out", &out));
    fixture_link_in(&f, graph, in, out, 3);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    execute_delay_graph(&f, graph, 1);
    nmo_object_id_t copy = 0, reset_copy = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_copy_objects(f.engine, &graph, 1, false, &copy));
    ASSERT_EQ(NMO_OK, nmo_engine_copy_objects(f.engine, &graph, 1, false, &reset_copy));

    int32_t node = eng_map_get(&f.engine->node_map, copy);
    ASSERT_TRUE(node >= 0);
    eng_node_t *pending = &NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[node];
    ASSERT_EQ(1u, pending->delayed_count);
    ASSERT_EQ(2, eng_link_delay(f.engine, pending->first_link));
    ASSERT_FALSE(NMO_ARRAY_DATA(eng_link_t, &f.engine->links)[pending->first_link].in_delayed_list);
    execute_delay_graph(&f, copy, 1);
    ASSERT_TRUE(eng_io_active(f.engine, *eng_index(f.engine, pending->first_output)));
    ASSERT_EQ(0, eng_link_delay(f.engine, pending->first_link));

    int32_t reset = eng_map_get(&f.engine->node_map, reset_copy);
    ASSERT_TRUE(reset >= 0);
    eng_behavior_reset(f.engine, reset);
    ASSERT_EQ(0u, NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[reset].delayed_count);
    execute_delay_graph(&f, reset_copy, 1);
    ASSERT_EQ(2, eng_link_delay(f.engine, NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[reset].first_link));
    ASSERT_FALSE(eng_io_active(f.engine, *eng_index(f.engine, NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[reset].first_output)));
    fixture_end(&f);
}

TEST(engine_copy, copies_preserve_delayed_queue_order_and_duplicate_entries)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t graph = 0, in[2], out[2];
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_graph(f.tx, f.script_id, "Ordered", &graph));
    for (unsigned i = 0; i < 2; i++) {
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_io(f.tx, graph, NMO_SCRIPT_EDIT_IO_INPUT,
                                               i ? "Second In" : "First In", &in[i]));
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_io(f.tx, graph, NMO_SCRIPT_EDIT_IO_OUTPUT,
                                               i ? "Second Out" : "First Out", &out[i]));
        fixture_link_in(&f, graph, in[i], out[i], 6);
    }
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    execute_delay_graph(&f, graph, 2);
    execute_delay_graph(&f, graph, 1);
    nmo_object_id_t first = 0, second = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_copy_objects(f.engine, &graph, 1, false, &first));
    execute_delay_graph(&f, first, 3);
    ASSERT_EQ(NMO_OK, nmo_engine_copy_objects(f.engine, &first, 1, false, &second));
    int32_t node = eng_map_get(&f.engine->node_map, second);
    ASSERT_TRUE(node >= 0);
    const eng_node_t *pending = &NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[node];
    ASSERT_EQ(4u, pending->delayed_count);
    const int32_t *queue = eng_index(f.engine, pending->first_delayed);
    ASSERT_EQ((int32_t)pending->first_link + 1, queue[0]);
    ASSERT_EQ((int32_t)pending->first_link, queue[1]);
    ASSERT_EQ(queue[1], queue[2]);
    ASSERT_EQ(queue[0], queue[3]);
    ASSERT_FALSE(NMO_ARRAY_DATA(eng_link_t, &f.engine->links)[queue[0]].in_delayed_list);
    ASSERT_FALSE(NMO_ARRAY_DATA(eng_link_t, &f.engine->links)[queue[1]].in_delayed_list);
    fixture_end(&f);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(engine_copy, copying_a_pending_graph_keeps_the_queue_but_clears_the_link_flags);
REGISTER_TEST(engine_copy, copies_preserve_delayed_queue_order_and_duplicate_entries);
TEST_MAIN_END()
