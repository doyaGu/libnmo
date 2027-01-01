#include "engine_array_fixture.h"
#define GUID_INSERT_COLUMN NMO_GUID(0x05cb7802, 0x04a64a58)

TEST(engine_arrays, find_row_compares_as_the_operator_says)
{
    /* Iterator If searches this way */
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t array = create_array(&f, -1, 3, keys, weights, names);
    ASSERT_TRUE(array != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit_nop(&f, NULL);

    nmo_engine_cell_t fifteen = {.type = CKARRAYTYPE_INT, .value = 15};
    ASSERT_EQ(1, nmo_engine_array_find_row_op(f.engine, array, 0, 5 /* CKGREATER */, &fifteen, 0));
    ASSERT_EQ(2, nmo_engine_array_find_row_op(f.engine, array, 0, 5, &fifteen, 2));
    ASSERT_EQ(-1, nmo_engine_array_find_row_op(f.engine, array, 0, 1 /* CKEQUAL */, &fifteen, 0));
    float one = 1.0f;
    nmo_engine_cell_t weight = {.type = CKARRAYTYPE_FLOAT};
    memcpy(&weight.value, &one, sizeof(one));
    ASSERT_EQ(0, nmo_engine_array_find_row_op(f.engine, array, 1, 3 /* CKLESSER */, &weight, 0));
    /* A missing string compares as "" */
    nmo_engine_cell_t empty = {.type = CKARRAYTYPE_STRING, .text = ""};
    ASSERT_EQ(2, nmo_engine_array_find_row(f.engine, array, 2, &empty, 0));
    nmo_engine_cell_t twenty = {.type = CKARRAYTYPE_STRING, .text = "twenty"};
    ASSERT_EQ(0, nmo_engine_array_find_row_op(f.engine, array, 2, 3 /* CKLESSER */, &twenty, 0));
    fixture_end(&f);
}

/* The parameter input `pin` of `repo` takes its value from; NULL for none. */
static const nmo_parameter_state_t *input_source(nmo_object_repository_t *repo,
                                                 nmo_object_id_t pin)
{
    const nmo_parameterin_state_t *input = (const nmo_parameterin_state_t *)nmo_object_get_state(
        nmo_object_repository_find_by_id(repo, pin));
    if (input == NULL) {
        return NULL;
    }
    return nmo_parameter_get_state(
        nmo_object_repository_find_by_id(repo, nmo_parameterin_source_id(input)));
}

/* The type GUID a Registered Parameter `param` holds; a non-GUID gives {1, 1}. */
static nmo_guid_t held_parameter_type(const nmo_parameter_state_t *param)
{
    nmo_guid_t held = NMO_GUID(1u, 1u);
    if (param != NULL && nmo_guid_equals(CKPGUID_PARAMETERTYPE, param->type_guid) &&
        param->buffer_data.count == sizeof(held) && param->buffer_data.data != NULL) {
        memcpy(&held, param->buffer_data.data, sizeof(held));
    }
    return held;
}

/* A file saved with a fresh Insert Column holds its default type's GUID. */
TEST(engine_arrays, insert_column_default_parameter_type_saves)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t array = create_array(&f, -1, 3, keys, weights, names);
    ASSERT_TRUE(array != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t insert = array_block(&f, GUID_INSERT_COLUMN, "Insert Default", array);
    ASSERT_TRUE(insert != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, insert, 0), 0);
    nmo_object_id_t column_type = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_ensure_input_parameter_source(
                          f.tx, BLOCK_PIN(&f, insert, 2), &column_type));
    const int32_t parameter_column = CKARRAYTYPE_PARAMETER;
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_bytes(f.tx, column_type,
                                                          (const uint8_t *)&parameter_column,
                                                          sizeof(parameter_column)));
    fixture_commit_nop(&f, NULL);

    const char *path = NMO_TEST_SCRATCH_FILE("engine_insert_column_default.cmo");
    ASSERT_EQ(NMO_OK, nmo_document_internal_save_file(f.document, path, NULL, NULL));
    nmo_document_t *loaded = nmo_document_create(f.ctx, NULL);
    ASSERT_NOT_NULL(loaded);
    ASSERT_EQ(NMO_OK, nmo_document_internal_load_file(loaded, path, NULL, NULL));
    nmo_object_repository_t *repo = nmo_document_internal_repository(loaded);
    const nmo_behavior_state_t *block = (const nmo_behavior_state_t *)nmo_object_get_state(
        nmo_object_repository_find_by_name(repo, "Insert Default"));
    ASSERT_NOT_NULL(block);
    ASSERT_EQ(4u, block->in_parameters.count);
    ASSERT_TRUE(nmo_guid_equals(
        CKPGUID_VECTOR,
        held_parameter_type(
            input_source(repo, nmo_behavior_ref_array_get_id(&block->in_parameters, 3)))));
    nmo_document_release(loaded);
    fixture_end(&f);
    remove(path);
}

/*
 * A Registered Parameter is written with a type's name and holds its GUID: a
 * prototype default naming no type holds the null GUID, no type.
 */
TEST(engine_arrays, registered_parameter_text_names_a_type)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    const nmo_type_registry_t *types = nmo_context_get_type_registry(f.ctx);
    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(types, CKPGUID_PARAMETERTYPE);
    ASSERT_NOT_NULL(type);
    ASSERT_EQ(sizeof(nmo_guid_t), type->size);
    nmo_guid_t value = NMO_GUID(0u, 0u);
    ASSERT_EQ(NMO_OK, nmo_type_value_from_string(&value, type, types, "vector3"));
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_VECTOR, value));
    char *text = NULL;
    ASSERT_EQ(NMO_OK, nmo_type_value_dup(&value, type, types, &text));
    ASSERT_STR_EQ("vector3", text);
    free(text);
    ASSERT_NE(NMO_OK, nmo_type_value_from_string(&value, type, types, "No Such Type"));

    const nmo_behavior_param_desc_t inputs[] = {
        {.name = "Named", .type_guid = CKPGUID_PARAMETERTYPE, .default_value = "Float"},
        {.name = "Unknown", .type_guid = CKPGUID_PARAMETERTYPE, .default_value = "No Such Type"},
    };
    const nmo_guid_t probe_guid = NMO_GUID(0x5ec0ffeeu, 0x7e57d00du);
    const nmo_behavior_proto_t probe = {.guid = probe_guid,
                                        .name = "Registered Parameter probe",
                                        .input_params = inputs,
                                        .input_param_count = 2u};
    ASSERT_EQ(NMO_OK, nmo_behavior_registry_add(nmo_context_get_bb_registry(f.ctx), &probe));
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t block = fixture_block(&f, probe_guid, "Probe");
    ASSERT_TRUE(block != 0);
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_FLOAT,
                                held_parameter_type(input_source(f.repo, BLOCK_PIN(&f, block, 0)))));
    ASSERT_TRUE(nmo_guid_equals(NMO_GUID(0u, 0u),
                                held_parameter_type(input_source(f.repo, BLOCK_PIN(&f, block, 1)))));
    fixture_end(&f);
}

TEST(engine_arrays, sort_moves_equal_rows_in_ck_order_and_caches_ascending_sort)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    static const int32_t same[] = {7, 3, 7};
    nmo_object_id_t array = create_array(&f, 0, 3, same, weights, names);
    ASSERT_TRUE(array != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit_nop(&f, NULL);

    nmo_engine_array_sort(f.engine, array, 0, true);
    /* The short sort moves the first maximum to the end, including its weight. */
    nmo_engine_cell_t cell;
    ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(f.engine, array, 0, 0, &cell));
    ASSERT_EQ(3u, cell.value);
    float weight = 0.0f;
    ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(f.engine, array, 1, 1, &cell));
    memcpy(&weight, &cell.value, sizeof(weight));
    ASSERT_FLOAT_EQ(2.5f, weight, 0.0001f);
    ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(f.engine, array, 2, 1, &cell));
    memcpy(&weight, &cell.value, sizeof(weight));
    ASSERT_FLOAT_EQ(0.5f, weight, 0.0001f);
    /* Swapping rows is no change CK tracks: GetHighest still trusts the sort */
    ASSERT_EQ(NMO_OK, nmo_engine_array_swap_rows(f.engine, array, 0, 2));
    ASSERT_EQ(2, nmo_engine_array_highest_row(f.engine, array, 0));
    /* Setting a cell of the sort column ends the sort: sorting again moves the 1 first */
    nmo_engine_cell_t one = {.type = CKARRAYTYPE_INT, .value = 1u};
    ASSERT_EQ(NMO_OK, nmo_engine_array_set_cell(f.engine, array, 1, 0, &one));
    nmo_engine_array_sort(f.engine, array, 0, true);
    ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(f.engine, array, 0, 0, &cell));
    ASSERT_EQ(1u, cell.value);
    fixture_end(&f);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(engine_arrays, find_row_compares_as_the_operator_says);
    REGISTER_TEST(engine_arrays, insert_column_default_parameter_type_saves);
    REGISTER_TEST(engine_arrays, registered_parameter_text_names_a_type);
    REGISTER_TEST(engine_arrays, sort_moves_equal_rows_in_ck_order_and_caches_ascending_sort);
TEST_MAIN_END()
