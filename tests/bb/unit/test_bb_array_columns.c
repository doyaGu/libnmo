#include "bb_fixture.h"
#include "engine_array_fixture.h"

static nmo_object_id_t array_input_operation(engine_fixture_t *f, nmo_object_id_t pin,
                                              nmo_guid_t type, const char *value)
{
    nmo_object_id_t operand = add_param(f, f->script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL, type, "Operand");
    nmo_object_id_t op = 0;
    if (operand == 0 || nmo_script_edit_set_parameter_value(f->tx, operand, value) != NMO_OK ||
        nmo_script_edit_add_operation(f->tx, f->script_id, NMO_OP_GUID_ADD, operand, operand, 0,
                                      &op) != NMO_OK) {
        return 0;
    }
    const nmo_parameteroperation_state_t *state = fixture_state(f, op);
    return nmo_script_edit_connect_parameter(f->tx, nmo_parameteroperation_out_id(state), pin) ==
           NMO_OK ? op : 0;
}

typedef struct array_reads {
    nmo_object_id_t ops[5];
    unsigned counts[5];
} array_reads_t;

static void count_array_reads(const nmo_engine_event_t *event, void *data)
{
    array_reads_t *reads = data;
    if (event->kind == NMO_ENGINE_EVENT_OPERATION) {
        for (size_t i = 0; i < sizeof(reads->ops) / sizeof(*reads->ops); ++i) {
            if (reads->ops[i] == event->object_id) ++reads->counts[i];
        }
    }
}

TEST(engine_arrays, array_input_operations_run_only_for_cells_that_request_them)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    static const int32_t equal_keys[] = {10, 10, 30};
    nmo_object_id_t array = create_array(&f, -1, 3, equal_keys, weights, names);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t add = array_block(&f, GUID_ADD_ROW, "Add", array);
    nmo_object_id_t invalid = array_block(&f, GUID_SET_CELL, "Invalid", array);
    nmo_object_id_t change = array_block(&f, GUID_CHANGE_VALUE_IF, "Hits", array);
    nmo_object_id_t miss = array_block(&f, GUID_CHANGE_VALUE_IF, "Miss", array);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, add, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, add, 0), BLOCK_IN(&f, invalid, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, invalid, 1), BLOCK_IN(&f, change, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, change, 0), BLOCK_IN(&f, miss, 0), 0);
    nmo_object_id_t key = add_param(&f, add, NMO_SCRIPT_EDIT_PARAM_IN, CKPGUID_INT, "Key");
    nmo_object_id_t mismatch = add_param(&f, add, NMO_SCRIPT_EDIT_PARAM_IN, CKPGUID_INT, "Mismatch");
    nmo_object_id_t name = add_param(&f, add, NMO_SCRIPT_EDIT_PARAM_IN, CKPGUID_STRING, "Name");
    fixture_input_int(&f, key, 20);
    fixture_input_int(&f, BLOCK_PIN(&f, invalid, 0), -1);
    fixture_input_int(&f, BLOCK_PIN(&f, invalid, 1), 0);
    array_reads_t reads = {.ops = {
        array_input_operation(&f, mismatch, CKPGUID_INT, "1"),
        array_input_operation(&f, name, CKPGUID_STRING, "a"),
        array_input_operation(&f, BLOCK_PIN(&f, invalid, 2), CKPGUID_INT, "4")
    }};
    const nmo_object_id_t changes[] = {change, miss};
    for (size_t i = 0; i < 2; ++i) {
        nmo_object_id_t search = add_param(&f, changes[i], NMO_SCRIPT_EDIT_PARAM_IN, CKPGUID_INT, "Find");
        nmo_object_id_t replacement = add_param(&f, changes[i], NMO_SCRIPT_EDIT_PARAM_IN, CKPGUID_INT, "New");
        fixture_input_int(&f, search, i == 0 ? 10 : 99);
        reads.ops[3 + i] = array_input_operation(&f, replacement, CKPGUID_INT, "6");
    }
    for (size_t i = 0; i < sizeof(reads.ops) / sizeof(*reads.ops); ++i) {
        ASSERT_TRUE(reads.ops[i] != 0);
    }
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    nmo_engine_set_trace(f.engine, count_array_reads, &reads);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1));
    ASSERT_EQ(0u, reads.counts[0]);
    ASSERT_EQ(1u, reads.counts[1]);
    ASSERT_EQ(0u, reads.counts[2]);
    ASSERT_EQ(2u, reads.counts[3]);
    ASSERT_EQ(0u, reads.counts[4]);
    ASSERT_EQ(12, cell_int(&f, array, 0, 0));
    ASSERT_EQ(12, cell_int(&f, array, 1, 0));
    nmo_engine_cell_t cell;
    ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(f.engine, array, 3, 2, &cell));
    ASSERT_STR_EQ("aa", cell.text);
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_column_name(f.engine, array, 2, NULL));
    ASSERT_STR_EQ("Name", nmo_engine_array_column_name(f.engine, array, 2));
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_key_column(f.engine, array, 2));
    ASSERT_EQ(NMO_ERR_OUT_OF_BOUNDS, nmo_engine_array_set_key_column(f.engine, array, 4));
    ASSERT_EQ(2, nmo_engine_array_key_column(f.engine, array));
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_key_column(f.engine, array, -1));
    ASSERT_EQ(-1, nmo_engine_array_key_column(f.engine, array));
    fixture_end(&f);
}

TEST(engine_arrays, writing_a_row_preserves_the_existing_sort_marker)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t array = create_array(&f, -1, 3, keys, weights, names);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t set_row = array_block(&f, NMO_GUID(0x62e87901, 0x2df007dd), "Set Row", array);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, set_row, 0), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, set_row, 0), 0);
    nmo_object_id_t key = add_param(&f, set_row, NMO_SCRIPT_EDIT_PARAM_IN, CKPGUID_INT, "Key");
    fixture_input_int(&f, key, 99);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    nmo_engine_array_sort(f.engine, array, 0, true);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1));
    ASSERT_EQ(99, cell_int(&f, array, 0, 0));
    ASSERT_EQ(2, nmo_engine_array_highest_row(f.engine, array, 0));
    fixture_end(&f);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(engine_arrays, array_input_operations_run_only_for_cells_that_request_them);
    REGISTER_TEST(engine_arrays, writing_a_row_preserves_the_existing_sort_marker);
TEST_MAIN_END()
