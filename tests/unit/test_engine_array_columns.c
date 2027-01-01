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

TEST(engine_arrays, cell_text_preserves_key_constraints_and_legacy_write_result)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t array = create_array(&f, 0, 2, keys, weights, names);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t external = add_param(&f, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                         CKPGUID_INT, "Shared value");
    ASSERT_TRUE(external != 0);
    nmo_dataarray_state_t *state = fixture_state(&f, array);
    state->column_formats[2].type = CKARRAYTYPE_PARAMETER;
    state->column_formats[2].parameter_type_guid = CKPGUID_INT;
    state->rows[0].cells[2].parameter.ref = nmo_ref_from_id(external);
    state->rows[1].cells[2].parameter.ref = (nmo_ref_t){0};
    fixture_commit(&f, NULL);

    ASSERT_FALSE(nmo_engine_array_set_cell_text(f.engine, array, 0, 0, "20"));
    ASSERT_EQ(10, cell_int(&f, array, 0, 0));
    ASSERT_TRUE(nmo_engine_array_set_cell_text(f.engine, array, 0, 0, "-3suffix"));
    ASSERT_EQ(-3, cell_int(&f, array, 0, 0));
    ASSERT_TRUE(nmo_engine_array_set_cell_text(f.engine, array, 0, 1, "1.23456"));
    char buffer[20];
    ASSERT_EQ(7u, nmo_engine_array_cell_text(f.engine, array, 0, 1, buffer, sizeof(buffer)));
    ASSERT_STR_EQ("1.2346", buffer);
    ASSERT_EQ(7u, nmo_engine_array_cell_text(f.engine, array, 0, 1, buffer, 4));
    ASSERT_STR_EQ("1.2", buffer);

    ASSERT_FALSE(nmo_engine_array_set_cell_text(f.engine, array, 0, 2, "43"));
    ASSERT_EQ(5u, nmo_engine_array_cell_text(f.engine, array, 0, 2, buffer, sizeof(buffer)));
    ASSERT_STR_EQ("(43)", buffer);
    int32_t number = 0;
    read_value(&f, external, &number, sizeof(number));
    ASSERT_EQ(43, number);
    ASSERT_FALSE(nmo_engine_array_set_cell_text(f.engine, array, 1, 2, "912"));
    ASSERT_EQ(4u, nmo_engine_array_cell_text(f.engine, array, 1, 2, buffer, sizeof(buffer)));
    ASSERT_STR_EQ("912", buffer);
    ASSERT_FALSE(nmo_engine_array_set_cell_text(f.engine, array, 0, 3, "Missing"));
    ASSERT_EQ(0u, nmo_engine_array_cell_text(f.engine, array, 0, 3, buffer, sizeof(buffer)));
    ASSERT_STR_EQ("912", buffer);
    fixture_end(&f);
}

TEST(engine_arrays, inserted_rows_own_distinct_output_parameters)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    const char *const text[] = {"1", "2"};
    nmo_object_id_t array = create_array(&f, 0, 2, keys, weights, text);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_array_set_column_type(f.engine, array, 2, CKARRAYTYPE_PARAMETER, CKPGUID_INT));
    nmo_object_id_t original = nmo_engine_array_cell_parameter(f.engine, array, 1, 2);
    ASSERT_EQ(NMO_OK, nmo_engine_array_insert_row(f.engine, array, 1, NULL));
    nmo_object_id_t inserted = nmo_engine_array_cell_parameter(f.engine, array, 1, 2);
    ASSERT_EQ(NMO_CID_PARAMETEROUT, nmo_engine_object_class(f.engine, inserted));
    ASSERT_TRUE(inserted != original);
    ASSERT_EQ(original, nmo_engine_array_cell_parameter(f.engine, array, 2, 2));
    int32_t value = 42;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, inserted, &value, sizeof(value)));
    char buffer[16];
    nmo_engine_array_cell_text(f.engine, array, 1, 2, buffer, sizeof(buffer));
    ASSERT_STR_EQ("42", buffer);
    ASSERT_EQ(NMO_OK, nmo_engine_array_remove_row(f.engine, array, 1));
    ASSERT_EQ(0, nmo_engine_object_class(f.engine, inserted));
    ASSERT_EQ(original, nmo_engine_array_cell_parameter(f.engine, array, 1, 2));
    fixture_end(&f);
}


TEST(engine_arrays, column_conversion_preserves_native_values_and_parameter_identity)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    const char *const text[] = {"42.5", "-7.25"};
    nmo_object_id_t array = create_array(&f, 0, 2, keys, weights, text);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_array_set_column_type(f.engine, array, 2, CKARRAYTYPE_FLOAT, NMO_GUID_NULL));
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_column_type(f.engine, array, 2, CKARRAYTYPE_INT, NMO_GUID_NULL));
    ASSERT_EQ(42, cell_int(&f, array, 0, 2));
    ASSERT_EQ(-7, cell_int(&f, array, 1, 2));
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_column_type(f.engine, array, 2, CKARRAYTYPE_PARAMETER, CKPGUID_INT));
    nmo_object_id_t first = nmo_engine_array_cell_parameter(f.engine, array, 0, 2);
    nmo_object_id_t second = nmo_engine_array_cell_parameter(f.engine, array, 1, 2);
    ASSERT_TRUE(first != 0 && second != 0 && first != second);
    ASSERT_EQ(NMO_CID_PARAMETEROUT, nmo_engine_object_class(f.engine, first));
    int32_t value = 0;
    read_value(&f, first, &value, sizeof(value));
    ASSERT_EQ(42, value);
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_column_type(f.engine, array, 2, CKARRAYTYPE_PARAMETER, CKPGUID_FLOAT));
    ASSERT_EQ(first, nmo_engine_array_cell_parameter(f.engine, array, 0, 2));
    ASSERT_EQ(second, nmo_engine_array_cell_parameter(f.engine, array, 1, 2));
    float number = -1.0f;
    read_value(&f, first, &number, sizeof(number));
    ASSERT_FLOAT_EQ(0.0f, number, 0.0f);
    ASSERT_FALSE(nmo_engine_array_set_cell_text(f.engine, array, 0, 2, "1.25"));
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_column_type(f.engine, array, 2, CKARRAYTYPE_FLOAT, NMO_GUID_NULL));
    ASSERT_EQ(0, nmo_engine_object_class(f.engine, first));
    ASSERT_EQ(0, nmo_engine_object_class(f.engine, second));
    char buffer[16];
    ASSERT_EQ(7u, nmo_engine_array_cell_text(f.engine, array, 0, 2, buffer, sizeof(buffer)));
    ASSERT_STR_EQ("1.2500", buffer);
    ASSERT_EQ(0, nmo_engine_array_key_column(f.engine, array));
    ASSERT_STR_EQ("Name", nmo_engine_array_column_name(f.engine, array, 2));
    fixture_end(&f);
}

/* Each row's parameter is a world object, and creating the later ones may
 * move the storage that holds the earlier ones. */
TEST(engine_arrays, column_conversion_creates_parameters_for_many_rows)
{
    enum { ROWS = 400 };
    engine_fixture_t f;
    fixture_begin_document(&f);
    const char *const text[] = {"1", "2"};
    nmo_object_id_t array = create_array(&f, 0, 2, keys, weights, text);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit(&f, NULL);

    for (int row = 2; row < ROWS; ++row)
        ASSERT_EQ(NMO_OK, nmo_engine_array_insert_row(f.engine, array, row, NULL));
    ASSERT_EQ(ROWS, nmo_engine_array_row_count(f.engine, array));
    const int32_t first = cell_int(&f, array, 0, 0), second = cell_int(&f, array, 1, 0);
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_column_type(f.engine, array, 0, CKARRAYTYPE_PARAMETER, CKPGUID_INT));
    nmo_object_id_t previous = 0;
    for (int row = 0; row < ROWS; ++row) {
        nmo_object_id_t parameter = nmo_engine_array_cell_parameter(f.engine, array, row, 0);
        ASSERT_TRUE(parameter != 0 && parameter != previous);
        ASSERT_EQ(NMO_CID_PARAMETEROUT, nmo_engine_object_class(f.engine, parameter));
        int32_t value = -1;
        read_value(&f, parameter, &value, sizeof(value));
        ASSERT_EQ(row == 0 ? first : row == 1 ? second : 0, value);
        previous = parameter;
    }
    fixture_end(&f);
}

TEST(engine_arrays, column_conversion_with_unregistered_type_preserves_parameter_identity)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t array = create_array(&f, 0, 2, keys, weights, names);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit(&f, NULL);

    const nmo_guid_t missing = NMO_GUID(0x712bc33fu, 0x6f039c93u);
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_column_type(f.engine, array, 0, CKARRAYTYPE_PARAMETER, missing));
    ASSERT_EQ(CKARRAYTYPE_PARAMETER, nmo_engine_array_column_type(f.engine, array, 0));
    nmo_object_id_t parameter = nmo_engine_array_cell_parameter(f.engine, array, 0, 0);
    ASSERT_EQ(NMO_CID_PARAMETEROUT, nmo_engine_object_class(f.engine, parameter));
    const void *data = NULL;
    size_t size = 0;
    nmo_guid_t guid;
    ASSERT_EQ(NMO_OK, nmo_engine_param_value(f.engine, parameter, &data, &size, &guid));
    ASSERT_TRUE(nmo_guid_equals(guid, NMO_GUID_NULL));
    ASSERT_EQ(0u, size);

    ASSERT_EQ(NMO_OK, nmo_engine_array_set_column_type(f.engine, array, 0, CKARRAYTYPE_PARAMETER, CKPGUID_INT));
    ASSERT_EQ(parameter, nmo_engine_array_cell_parameter(f.engine, array, 0, 0));
    int32_t value = 42;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, parameter, &value, sizeof(value)));
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_column_type(f.engine, array, 0, CKARRAYTYPE_PARAMETER, missing));
    ASSERT_EQ(parameter, nmo_engine_array_cell_parameter(f.engine, array, 0, 0));
    ASSERT_EQ(NMO_OK, nmo_engine_param_value(f.engine, parameter, &data, &size, &guid));
    ASSERT_TRUE(nmo_guid_equals(guid, CKPGUID_INT));
    ASSERT_EQ(sizeof(value), size);
    ASSERT_EQ(0, memcmp(data, &value, sizeof(value)));
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_column_type(f.engine, array, 0, CKARRAYTYPE_INT, NMO_GUID_NULL));
    ASSERT_EQ(value, cell_int(&f, array, 0, 0));
    ASSERT_EQ(0, nmo_engine_object_class(f.engine, parameter));
    fixture_end(&f);
}

#ifdef NMO_HAS_CHECKPOINTS
TEST(engine_arrays, restore_recovers_replaced_strings_rows_and_parameter_bytes)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    f.region_capacity = 1024u * 1024u;
    nmo_object_id_t array = create_array(&f, 0, 2, keys, weights, names);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t param = add_param(&f, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                      CKPGUID_STRING, "Label");
    fixture_commit(&f, NULL);
    const char label[] = "root";
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, param, label, sizeof(label)));
    nmo_region_image_t *root = nmo_region_image_create(f.engine->runtime_region);
    ASSERT_NOT_NULL(root);
    for (int branch = 0; branch < 2; ++branch) {
        ASSERT_EQ(NMO_OK, nmo_engine_array_set_column_name(f.engine, array, 2, "Branch"));
        ASSERT_TRUE(nmo_engine_array_set_cell_text(f.engine, array, 0, 2, "replacement"));
        ASSERT_EQ(NMO_OK, nmo_engine_array_remove_row(f.engine, array, 1));
        for (int i = 0; i < 32; i++) {
            int32_t row = -1;
            ASSERT_EQ(NMO_OK, nmo_engine_array_insert_row(f.engine, array, -1, &row));
        }
        char expanded[128] = "expanded label";
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, param, expanded, sizeof(expanded)));
        ASSERT_EQ(NMO_OK, nmo_memory_region_restore(f.engine->runtime_region, root));
        ASSERT_EQ(2, nmo_engine_array_row_count(f.engine, array));
        ASSERT_STR_EQ("Name", nmo_engine_array_column_name(f.engine, array, 2));
        for (int row = 0; row < 2; row++) {
            char buffer[16];
            nmo_engine_array_cell_text(f.engine, array, row, 2, buffer, sizeof(buffer));
            ASSERT_STR_EQ(names[row], buffer);
            ASSERT_EQ(keys[row], cell_int(&f, array, row, 0));
        }
        char restored[sizeof(label)];
        read_value(&f, param, restored, sizeof(restored));
        ASSERT_MEM_EQ(label, restored, sizeof(label));
    }
    nmo_region_image_destroy(root);
    fixture_end(&f);
}
#endif

typedef struct column_oom_allocator {
    nmo_allocator_t system;
    bool armed;
    unsigned allocations_before_failure;
    unsigned failures;
} column_oom_allocator_t;

static void *allocate_for_column_test(void *user, size_t size, size_t alignment)
{
    column_oom_allocator_t *allocator = user;
    if (allocator->armed) {
        if (allocator->allocations_before_failure == 0) {
            allocator->failures++;
            return NULL;
        }
        allocator->allocations_before_failure--;
    }
    return nmo_alloc(&allocator->system, size, alignment);
}

static void free_for_column_test(void *user, void *ptr)
{
    column_oom_allocator_t *allocator = user;
    nmo_free(&allocator->system, ptr);
}

TEST(engine_arrays, column_conversion_is_atomic_when_allocation_fails_mid_column)
{
    static const int32_t col_keys[] = {10, 20, 30, 40};
    static const float col_weights[] = {0.5f, 1.5f, 2.5f, 3.5f};
    static const char *const col_names[] = {"one", "two", "three", "four"};

    column_oom_allocator_t heap = {.system = nmo_allocator_default()};
    const nmo_allocator_t allocator = {
        .alloc = allocate_for_column_test,
        .free = free_for_column_test,
        .user_data = &heap,
    };
    engine_fixture_t f;
    fixture_begin_document_with_allocator(&f, &allocator);
    nmo_object_id_t array = create_array(&f, 0, 4, col_keys, col_weights, col_names);
    ASSERT_TRUE(array != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit(&f, NULL);

    const size_t initial_params = f.engine->params.count;
    const size_t initial_map_count = eng_map_count(&f.engine->param_map);
    bool saw_partial_row_failure = false;
    bool succeeded = false;

    for (unsigned budget = 0; budget < 64u; ++budget) {
        const nmo_object_id_t id_before = eng_next_engine_id(f.engine);
        heap.armed = true;
        heap.allocations_before_failure = budget;
        heap.failures = 0;
        const nmo_status_t status =
            nmo_engine_array_set_column_type(f.engine, array, 0, CKARRAYTYPE_PARAMETER, CKPGUID_INT);
        heap.armed = false;
        const nmo_object_id_t id_after = eng_next_engine_id(f.engine);

        if (status == NMO_OK) {
            succeeded = true;
            break;
        }
        ASSERT_EQ(NMO_ERR_NOMEM, status);
        ASSERT_TRUE(heap.failures > 0);
        if (id_after - id_before >= 2u) {
            saw_partial_row_failure = true;
        }
        ASSERT_EQ(CKARRAYTYPE_INT, nmo_engine_array_column_type(f.engine, array, 0));
        ASSERT_EQ(initial_params, f.engine->params.count);
        ASSERT_EQ(initial_map_count, eng_map_count(&f.engine->param_map));
        for (int32_t row = 0; row < 4; ++row) {
            ASSERT_EQ(col_keys[row], cell_int(&f, array, row, 0));
            ASSERT_EQ(0u, nmo_engine_array_cell_parameter(f.engine, array, row, 0));
        }
        for (nmo_object_id_t id = id_before; id < id_after; ++id) {
            ASSERT_EQ(0u, nmo_engine_object_class(f.engine, id));
            ASSERT_TRUE(eng_map_get(&f.engine->param_map, id) < 0);
        }
    }

    ASSERT_TRUE(succeeded);
    ASSERT_TRUE(saw_partial_row_failure);
    ASSERT_EQ(CKARRAYTYPE_PARAMETER, nmo_engine_array_column_type(f.engine, array, 0));
    ASSERT_EQ(initial_params + 4u, f.engine->params.count);
    ASSERT_EQ(initial_map_count + 4u, eng_map_count(&f.engine->param_map));
    for (int32_t row = 0; row < 4; ++row) {
        nmo_object_id_t param = nmo_engine_array_cell_parameter(f.engine, array, row, 0);
        int32_t value = 0;
        ASSERT_EQ(NMO_CID_PARAMETEROUT, nmo_engine_object_class(f.engine, param));
        read_value(&f, param, &value, sizeof(value));
        ASSERT_EQ(col_keys[row], value);
    }
    fixture_end(&f);
}

#ifdef NMO_COW_ENABLED
TEST(engine_arrays, transfer_carries_parameter_cells_of_inserted_rows)
{
    static const nmo_guid_t types[] = {CKPGUID_BOOL, CKPGUID_2DVECTOR, CKPGUID_MATRIX};
    static const size_t sizes[] = {sizeof(uint32_t), 2 * sizeof(float), 16 * sizeof(float)};
    enum { COLUMNS = sizeof(sizes) / sizeof(sizes[0]) };
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t array = fixture_create(&f, NMO_CID_DATAARRAY, "State");
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    f.region_capacity = 8u * 1024u * 1024u;
    fixture_commit(&f, NULL);
    nmo_engine_t *e = f.engine;
    ASSERT_EQ(NMO_OK, nmo_engine_start(e, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(e, 16.0f));
    for (int c = 0; c < COLUMNS; ++c)
        ASSERT_EQ(NMO_OK, nmo_engine_array_insert_column(e, array, -1, CKARRAYTYPE_PARAMETER, types[c]));
    /* The inserted row's parameters own the values, not the cells. */
    ASSERT_EQ(NMO_OK, nmo_engine_array_insert_row(e, array, -1, NULL));
    for (int c = 0; c < COLUMNS; ++c)
        ASSERT_TRUE(nmo_engine_array_cell_parameter(e, array, 0, c) != 0);
    nmo_engine_checkpoint_t *root = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture_sector_root(e, 0, &root));

    float written[16];
    for (int i = 0; i < 16; ++i) written[i] = 1.5f + (float)i;
    nmo_engine_transfer_begin(e);
    for (int c = 0; c < COLUMNS; ++c) {
        nmo_engine_cell_t cell = {.type = CKARRAYTYPE_PARAMETER, .data = written, .size = sizes[c]};
        ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(e, array, 0, c, &cell));
    }
    size_t bytes = 0;
    nmo_engine_transfer_status_t status;
    nmo_engine_checkpoint_stats_t stats;
    nmo_engine_transfer_t *packet = nmo_engine_transfer_publish(e, root, 41, NULL, &bytes,
                                                                &status, &stats, NULL);
    ASSERT_EQ(NMO_ENGINE_TRANSFER_OK, status);
    ASSERT_NOT_NULL(packet);
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(e, root));
    nmo_engine_cell_t actual;
    ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(e, array, 0, 1, &actual));
    ASSERT_TRUE(memcmp(written, actual.data, sizes[1]) != 0);
    ASSERT_TRUE(nmo_engine_transfer_apply(e, root, 41, packet));
    for (int c = 0; c < COLUMNS; ++c) {
        ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(e, array, 0, c, &actual));
        ASSERT_EQ(sizes[c], actual.size);
        ASSERT_EQ(0, memcmp(written, actual.data, sizes[c]));
    }
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(e, root));
    ASSERT_TRUE(nmo_engine_checkpoint_matches(e, root));
    nmo_engine_transfer_release(packet);
    nmo_engine_checkpoint_destroy(root);
    fixture_end(&f);
}
#endif

TEST_MAIN_BEGIN()
#ifdef NMO_COW_ENABLED
    REGISTER_TEST(engine_arrays, transfer_carries_parameter_cells_of_inserted_rows);
#endif
    REGISTER_TEST(engine_arrays, inserted_rows_own_distinct_output_parameters);
    REGISTER_TEST(engine_arrays, column_conversion_is_atomic_when_allocation_fails_mid_column);
#ifdef NMO_HAS_CHECKPOINTS
    REGISTER_TEST(engine_arrays, restore_recovers_replaced_strings_rows_and_parameter_bytes);
#endif
    REGISTER_TEST(engine_arrays, column_conversion_preserves_native_values_and_parameter_identity);
    REGISTER_TEST(engine_arrays, column_conversion_with_unregistered_type_preserves_parameter_identity);
    REGISTER_TEST(engine_arrays, column_conversion_creates_parameters_for_many_rows);
    REGISTER_TEST(engine_arrays, cell_text_preserves_key_constraints_and_legacy_write_result);
    REGISTER_TEST(engine_arrays, array_input_operations_run_only_for_cells_that_request_them);
    REGISTER_TEST(engine_arrays, writing_a_row_preserves_the_existing_sort_marker);
TEST_MAIN_END()
