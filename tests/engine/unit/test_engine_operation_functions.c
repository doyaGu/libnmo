/**
 * @file test_engine_operation_functions.c
 * @brief Every parameter operation function the original plugins register
 *        (data/virtools_operation_functions.json) has one in the engine for
 *        exactly its types: a missing one only shows as an output that never
 *        changes, so it is checked here, signature by signature.
 */

#include "engine_fixture.h"
#include "engine/engine_internal.h"

#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameterin_schemas.h"
#include "object/builtin/nmo_parameteroperation_schemas.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_type_guids.h"
#include "yyjson.h"

#include <stdio.h>
#include <string.h>

/* "0xD1-0xD2" into a GUID; a JSON null is no GUID */
static bool parse_guid(yyjson_val *value, nmo_guid_t *out)
{
    *out = NMO_GUID(0u, 0u);
    if (value == NULL || yyjson_is_null(value)) {
        return true;
    }
    unsigned d1 = 0, d2 = 0;
    const char *text = yyjson_get_str(value);
    if (text == NULL || sscanf(text, "0x%x-0x%x", &d1, &d2) != 2) {
        return false;
    }
    *out = NMO_GUID(d1, d2);
    return true;
}

TEST(engine_operation_functions, every_registered_function_is_there)
{
    yyjson_doc *doc = yyjson_read_file(NMO_TEST_DATA_DIR "/virtools_operation_functions.json", 0, NULL, NULL);
    ASSERT_NOT_NULL(doc);
    yyjson_val *functions = yyjson_obj_get(yyjson_doc_get_root(doc), "functions");
    ASSERT_TRUE(yyjson_is_arr(functions));
    ASSERT_TRUE(yyjson_arr_size(functions) > 400u);

    engine_fixture_t f;
    fixture_begin(&f);
    fixture_commit_nop(&f, NULL);
    size_t index, count, missing = 0;
    yyjson_val *entry;
    yyjson_arr_foreach(functions, index, count, entry) {
        nmo_guid_t operation, result, input1, input2;
        ASSERT_TRUE(parse_guid(yyjson_obj_get(entry, "operation_guid"), &operation));
        ASSERT_TRUE(parse_guid(yyjson_obj_get(entry, "result_guid"), &result));
        ASSERT_TRUE(parse_guid(yyjson_obj_get(entry, "input1_guid"), &input1));
        ASSERT_TRUE(parse_guid(yyjson_obj_get(entry, "input2_guid"), &input2));
        if (!eng_operation_available(f.engine, operation, result, input1, input2)) {
            missing++;
            fprintf(stderr, "  missing: %s (%s)\n", yyjson_get_str(yyjson_obj_get(entry, "function")),
                    yyjson_get_str(yyjson_obj_get(entry, "plugin")));
        }
    }
    ASSERT_EQ(0u, missing);
    fixture_end(&f);
    yyjson_doc_free(doc);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(engine_operation_functions, every_registered_function_is_there);
TEST_MAIN_END()
