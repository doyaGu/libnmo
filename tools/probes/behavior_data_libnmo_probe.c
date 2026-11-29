/* Manual NeMo2 data/host acceptance cases, including one agreement guard. */
#include "engine_fixture.h"
#include "engine/engine_internal.h"
#include "object/builtin/nmo_dataarray_schemas.h"
#include "object/builtin/nmo_parameteroperation_schemas.h"
#include "type/nmo_type_guids.h"
#include "type/nmo_operations.h"
#include "bb/terratools/terratools.h"

static nmo_object_id_t table(engine_fixture_t *f, CK_ARRAYTYPE type, nmo_object_id_t source) {
    nmo_object_id_t id = fixture_create(f, NMO_CID_DATAARRAY, "Table");
    nmo_dataarray_state_t *s = fixture_state(f, id);
    nmo_arena_t *arena = nmo_document_internal_arena(f->document);
    s->column_count = s->row_count = 1;
    s->column_formats = nmo_arena_alloc(arena, sizeof(*s->column_formats), _Alignof(nmo_dataarray_column_format_t));
    s->rows = nmo_arena_alloc(arena, sizeof(*s->rows), _Alignof(nmo_dataarray_row_t));
    memset(s->column_formats, 0, sizeof(*s->column_formats));
    memset(s->rows, 0, sizeof(*s->rows));
    s->column_formats[0].type = type;
    s->column_formats[0].name = "x";
    s->column_formats[0].parameter_type_guid = CKPGUID_FLOAT;
    s->rows[0].column_count = 1;
    s->rows[0].cells = nmo_arena_alloc(arena, sizeof(*s->rows[0].cells), _Alignof(nmo_dataarray_cell_t));
    memset(s->rows[0].cells, 0, sizeof(*s->rows[0].cells));
    if (type == CKARRAYTYPE_PARAMETER) s->rows[0].cells[0].parameter.ref = nmo_ref_from_id(source);
    else if (type == CKARRAYTYPE_STRING) s->rows[0].cells[0].string_value = "old";
    else s->rows[0].cells[0].int_value = 7;
    s->key_column = -1;
    return id;
}
TEST(data_audit, column_transform_zero) {
    engine_fixture_t f; fixture_begin(&f);
    nmo_object_id_t id = table(&f, CKARRAYTYPE_INT, 0);
    fixture_commit(&f, NULL);
    eng_array_column_transform(f.engine, id, 0, 4, 0);
    nmo_engine_cell_t cell;
    ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(f.engine, id, 0, 0, &cell));
    int actual = (int32_t)cell.value;
    printf("COLUMN_TRANSFORM_ZERO value=%d\n", actual);
    fixture_end(&f); ASSERT_EQ(7, actual);
}
TEST(data_audit, shortcut_alias) {
    engine_fixture_t f; fixture_begin(&f);
    nmo_object_id_t source = 0; float initial = 9;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL, CKPGUID_FLOAT, "External", &source));
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_bytes(f.tx, source, (uint8_t *)&initial, 4));
    nmo_object_id_t id = table(&f, CKARRAYTYPE_PARAMETER, source);
    fixture_commit(&f, NULL);
    float value = 42;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, source, &value, 4));
    nmo_engine_cell_t cell;
    ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(f.engine, id, 0, 0, &cell));
    ASSERT_TRUE(cell.data != NULL && cell.size >= 4);
    float actual = 0; memcpy(&actual, cell.data, 4);
    printf("PARAMETER_CELL_ALIAS value=%g\n", actual);
    fixture_end(&f); ASSERT_TRUE(actual == 42);
}
TEST(data_audit, substring_capacity) {
    engine_fixture_t f; fixture_begin(&f);
    nmo_object_id_t b = fixture_block(&f, NMO_GUID(0x10b16051, 0x26173b39), "Substring");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, b, 0), 0);
    fixture_input_value(&f, BLOCK_PIN(&f, b, 0), "abc", 4);
    fixture_input_int(&f, BLOCK_PIN(&f, b, 1), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, b, 2), 1);
    fixture_commit(&f, NULL);
    char seed[64] = "seed";
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, BLOCK_POUT(&f, b, 0), seed, sizeof(seed)));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    const void *data = NULL; size_t size = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_param_value(f.engine, BLOCK_POUT(&f, b, 0), &data, &size, NULL));
    printf("SUBSTRING_CAPACITY size=%zu\n", size);
    fixture_end(&f); ASSERT_EQ(64u, size);
}
TEST(data_audit, bool_cell_text) {
    engine_fixture_t f; fixture_begin(&f);
    nmo_object_id_t id = table(&f, CKARRAYTYPE_STRING, 0);
    nmo_object_id_t b = fixture_block(&f, NMO_GUID(0x30ed1c6d, 0x4a3b7067), "Set Cell");
    fixture_input_int(&f, fixture_target(&f, b), (int32_t)id);
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_type(f.tx, BLOCK_PIN(&f, b, 2), CKPGUID_BOOL));
    fixture_input_int(&f, BLOCK_PIN(&f, b, 0), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, b, 1), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, b, 2), 1);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, b, 0), 0);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    nmo_engine_cell_t cell;
    ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(f.engine, id, 0, 0, &cell));
    ASSERT_NOT_NULL(cell.text);
    bool matches = strcmp(cell.text, "TRUE") == 0;
    printf("BOOL_CELL_TEXT value=%s\n", cell.text);
    fixture_end(&f); ASSERT_TRUE(matches);
}
static nmo_object_id_t database_ok_id;
static unsigned database_ok_calls, database_error_calls;
static int database_branch(nmo_engine_block_t *b) {
    if (nmo_engine_block_id(b) == database_ok_id) ++database_ok_calls;
    else ++database_error_calls;
    nmo_engine_block_activate_input(b, 0, false);
    return NMO_ENGINE_BR_OK;
}
TEST(data_audit, database_empty_filename) {
    engine_fixture_t f; fixture_begin(&f);
    nmo_object_id_t b = fixture_block(&f, NMO_GUID(0x1436624f, 0x34e1290a), "Database Properties");
    fixture_input_value(&f, BLOCK_PIN(&f, b, 0), "", 1);
    fixture_input_int(&f, BLOCK_PIN(&f, b, 1), 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, b, 0), 0);
    const nmo_guid_t nop = NMO_GUID(0x302561c4, 0x0d282980);
    database_ok_id = fixture_block(&f, nop, "OK observer");
    nmo_object_id_t error_id = fixture_block(&f, nop, "Error observer");
    fixture_link(&f, BLOCK_OUT(&f, b, 0), BLOCK_IN(&f, database_ok_id, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, b, 1), BLOCK_IN(&f, error_id, 0), 0);
    fixture_commit(&f, NULL);
    nmo_engine_block_desc_t desc = {.guid=nop,.name="branch observer",.function=database_branch};
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));
    database_ok_calls = database_error_calls = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    bool ok = database_ok_calls != 0;
    bool error = database_error_calls != 0;
    printf("DATABASE_EMPTY_FILENAME ok=%d error=%d\n", ok, error);
    fixture_end(&f); ASSERT_TRUE(ok && !error);
}
TEST(data_audit, restart_without_game_info) {
    engine_fixture_t f; fixture_begin(&f);
    nmo_object_id_t b = fixture_block(&f, NMO_GUID(0x0b585f6f, 0x46253c21), "Restart");
    const nmo_guid_t nop = NMO_GUID(0x302561c4, 0x0d282980);
    database_ok_id = fixture_block(&f, nop, "Out observer");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, b, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, b, 0), BLOCK_IN(&f, database_ok_id, 0), 0);
    fixture_commit(&f, NULL);
    nmo_engine_block_desc_t desc = {.guid=nop,.name="branch observer",.function=database_branch};
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));
    database_ok_calls = database_error_calls = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    bool out = database_ok_calls != 0;
    bool queued = f.engine->host.messages.count != 0;
    printf("TT_RESTART_NO_GAMEINFO out=%d queued=%d\n", out, queued);
    fixture_end(&f); ASSERT_TRUE(out && queued);
}
TEST(data_audit, read_array_consumes_input) {
    engine_fixture_t f; fixture_begin(&f);
    nmo_object_id_t id = table(&f, CKARRAYTYPE_INT, 0);
    nmo_object_id_t b = fixture_block(&f, NMO_GUID(0x5c825017, 0x6d367973), "Read Array");
    fixture_input_int(&f, BLOCK_PIN(&f, b, 0), (int32_t)id);
    fixture_input_value(&f, BLOCK_PIN(&f, b, 1), "test", 5);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, b, 0), 0);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    nmo_object_id_t io = BLOCK_IN(&f, b, 0);
    bool active = f.engine->ios.data[eng_map_get(&f.engine->io_map, io)].active;
    printf("TT_READ_ARRAY_INPUT active=%d\n", active);
    fixture_end(&f); ASSERT_FALSE(active);
}
TEST(data_audit, task_switch_bool) {
    engine_fixture_t f; fixture_begin(&f);
    nmo_object_id_t create = fixture_block(&f, NMO_GUID(0x0a8b6c27, 0x402b43b4), "GameInfo");
    nmo_object_id_t b = fixture_block(&f, NMO_GUID(0x10043a79, 0x03ba2461), "Task Switch");
    fixture_input_value(&f, BLOCK_PIN(&f, create, 0), "test", 5);
    fixture_input_int(&f, BLOCK_PIN(&f, b, 0), 2);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, create, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, create, 0), BLOCK_IN(&f, b, 0), 0);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    bool enabled = eng_tt(f.engine)->task_switch;
    printf("TT_TASK_SWITCH_BOOL2 enabled=%d\n", enabled);
    fixture_end(&f); ASSERT_FALSE(enabled);
}
static unsigned updates;
static void trace(const nmo_engine_event_t *event, void *user) {
    (void)user; if (event->kind == NMO_ENGINE_EVENT_OPERATION) ++updates;
}
TEST(data_audit, unformatted_string) {
    engine_fixture_t f; fixture_begin(&f);
    nmo_object_id_t b = fixture_block(&f, NMO_GUID(0x4bcd2f9d, 0x382652e2), "Create String");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, b, 0), 0);
    nmo_object_id_t value_pin = 0, format = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, b, NMO_SCRIPT_EDIT_PARAM_IN, CKPGUID_FLOAT, "Value", &value_pin));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, b, NMO_SCRIPT_EDIT_PARAM_LOCAL, CKPGUID_STRING, "Format", &format));
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_bytes(f.tx, format, (const uint8_t *)"", 1));
    nmo_object_id_t a = 0, z = 0, op = 0; float one = 1, two = 2;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL, CKPGUID_FLOAT, "One", &a));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL, CKPGUID_FLOAT, "Two", &z));
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_bytes(f.tx, a, (uint8_t *)&one, 4));
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_bytes(f.tx, z, (uint8_t *)&two, 4));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_operation(f.tx, f.script_id, NMO_OP_GUID_ADD, a, z, 0, &op));
    const nmo_parameteroperation_state_t *s = fixture_state(&f, op);
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, nmo_parameteroperation_out_id(s), BLOCK_PIN(&f, b, 1)));
    fixture_commit(&f, NULL);
    updates = 0; nmo_engine_set_trace(f.engine, trace, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    unsigned actual = updates;
    printf("CREATE_STRING_UNFORMATTED updates=%u\n", actual);
    fixture_end(&f); ASSERT_EQ(1u, actual);
}
TEST_MAIN_BEGIN()
REGISTER_TEST(data_audit, column_transform_zero);
REGISTER_TEST(data_audit, shortcut_alias);
REGISTER_TEST(data_audit, substring_capacity);
REGISTER_TEST(data_audit, unformatted_string);
REGISTER_TEST(data_audit, bool_cell_text);
REGISTER_TEST(data_audit, database_empty_filename);
REGISTER_TEST(data_audit, restart_without_game_info);
REGISTER_TEST(data_audit, read_array_consumes_input);
REGISTER_TEST(data_audit, task_switch_bool);
TEST_MAIN_END()
