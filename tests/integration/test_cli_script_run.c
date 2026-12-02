#include "test_framework.h"

#include "../../cli/nmo_cli_common.h"
#include "behavior/nmo_behavior_query.h"
#include "document/nmo_document_load.h"
#include "behavior/nmo_behavior_view.h"
#include "format/nmo_interface_view.h"
#include "document/nmo_document_edit.h"
#include "document/nmo_document_save.h"
#include "object/nmo_context.h"
#include "object/nmo_object_edit.h"
#include "../../src/document/nmo_runtime_kernel.h"
#include "../../src/document/document_internal.h"
#include "yyjson.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if !defined(_WIN32)
#include <dirent.h>
#include <sys/stat.h>
#include <sys/wait.h>
#else
#include <direct.h>
#endif

#if defined(__MINGW32__) || defined(__MINGW64__)
#define NMO_POPEN popen
#define NMO_PCLOSE pclose
#elif defined(_WIN32)
#define NMO_POPEN _popen
#define NMO_PCLOSE _pclose
#else
#define NMO_POPEN popen
#define NMO_PCLOSE pclose
#endif

#ifndef NMO_CLI_PATH
#define NMO_CLI_PATH "nmo"
#endif

typedef struct cli_run_result {
    char *output;
    int exit_code;
} cli_run_result_t;

static int normalize_cli_exit_code(int status)
{
    if (status < 0) {
        return status;
    }
#if !defined(_WIN32)
    if (WIFEXITED(status)) {
        return WEXITSTATUS(status);
    }
#endif
    return status;
}

static cli_run_result_t run_cli_capture(const char *args)
{
    cli_run_result_t result = {0};
    char cmd[4096];
    snprintf(cmd, sizeof(cmd), "%s %s 2>&1", NMO_CLI_PATH, args);

    FILE *pipe = NMO_POPEN(cmd, "r");
    if (!pipe) {
        result.exit_code = -1;
        return result;
    }

    size_t cap = 4096;
    size_t len = 0;
    char *buffer = (char *)malloc(cap);
    if (buffer == NULL) {
        result.exit_code = normalize_cli_exit_code(NMO_PCLOSE(pipe));
        return result;
    }

    char chunk[1024];
    while (fgets(chunk, sizeof(chunk), pipe) != NULL) {
        size_t chunk_len = strlen(chunk);
        if (len + chunk_len + 1 > cap) {
            size_t new_cap = cap * 2;
            while (new_cap < len + chunk_len + 1) {
                new_cap *= 2;
            }
            char *new_buffer = (char *)realloc(buffer, new_cap);
            if (new_buffer == NULL) {
                free(buffer);
                result.exit_code = normalize_cli_exit_code(NMO_PCLOSE(pipe));
                return result;
            }
            buffer = new_buffer;
            cap = new_cap;
        }
        memcpy(buffer + len, chunk, chunk_len);
        len += chunk_len;
    }

    buffer[len] = '\0';
    result.output = buffer;
    result.exit_code = normalize_cli_exit_code(NMO_PCLOSE(pipe));
    return result;
}

static int file_exists(const char *path)
{
    FILE *fp = fopen(path, "rb");
    if (fp == NULL) {
        return 0;
    }
    fclose(fp);
    return 1;
}

static void remove_if_exists(const char *path)
{
    if (file_exists(path)) {
        remove(path);
    }
}

static int build_repo_fixture_path(const char *relative_path,
                                   char *buffer,
                                   size_t buffer_size)
{
    const char *source_path = __FILE__;
    const char *tests_dir = strstr(source_path, "tests");

    if (relative_path == NULL || buffer == NULL || buffer_size == 0u || tests_dir == NULL) {
        return 0;
    }

    snprintf(buffer, buffer_size, "%.*s%s",
             (int)(tests_dir - source_path), source_path, relative_path);
    return 1;
}

static const char *get_string_field(yyjson_val *obj, const char *key)
{
    yyjson_val *val = yyjson_obj_get(obj, key);
    return yyjson_get_str(val);
}

static yyjson_val *get_object_field(yyjson_val *obj, const char *key)
{
    yyjson_val *val = yyjson_obj_get(obj, key);
    return (val && yyjson_is_obj(val)) ? val : NULL;
}

static yyjson_val *get_array_field(yyjson_val *obj, const char *key)
{
    yyjson_val *val = yyjson_obj_get(obj, key);
    return (val && yyjson_is_arr(val)) ? val : NULL;
}

static uint64_t get_uint_field(yyjson_val *obj, const char *key)
{
    yyjson_val *val = yyjson_obj_get(obj, key);
    return (val && yyjson_is_uint(val)) ? yyjson_get_uint(val) : 0u;
}

static bool get_bool_field(yyjson_val *obj, const char *key)
{
    yyjson_val *val = yyjson_obj_get(obj, key);
    return val && yyjson_is_bool(val) && yyjson_get_bool(val);
}

static bool array_contains_object_id(yyjson_val *arr, uint64_t object_id)
{
    size_t index = 0u;
    size_t max = 0u;
    yyjson_val *item = NULL;

    if (arr == NULL || !yyjson_is_arr(arr)) {
        return false;
    }

    yyjson_arr_foreach(arr, index, max, item) {
        if (get_uint_field(item, "object_id") == object_id) {
            return true;
        }
    }

    return false;
}

static bool array_contains_object_id_with_role(
    yyjson_val *arr,
    uint64_t object_id,
    const char *role)
{
    size_t index = 0u;
    size_t max = 0u;
    yyjson_val *item = NULL;

    if (arr == NULL || !yyjson_is_arr(arr) || role == NULL) {
        return false;
    }

    yyjson_arr_foreach(arr, index, max, item) {
        const char *item_role = get_string_field(item, "role");
        if (get_uint_field(item, "object_id") == object_id &&
            item_role != NULL &&
            strcmp(item_role, role) == 0) {
            return true;
        }
    }

    return false;
}

static yyjson_val *find_semantic_risk(yyjson_val *arr, const char *code)
{
    size_t index = 0u;
    size_t max = 0u;
    yyjson_val *item = NULL;

    if (arr == NULL || !yyjson_is_arr(arr) || code == NULL) {
        return NULL;
    }

    yyjson_arr_foreach(arr, index, max, item) {
        const char *item_code = get_string_field(item, "code");
        if (item_code != NULL && strcmp(item_code, code) == 0) {
            return item;
        }
    }

    return NULL;
}

static yyjson_val *find_array_object_by_name(yyjson_val *arr, const char *name)
{
    size_t index = 0u;
    size_t max = 0u;
    yyjson_val *item = NULL;

    if (arr == NULL || name == NULL) {
        return NULL;
    }

    yyjson_arr_foreach(arr, index, max, item) {
        const char *item_name = get_string_field(item, "name");
        if (item_name != NULL && strcmp(item_name, name) == 0) {
            return item;
        }
    }

    return NULL;
}

static void assert_validate_ok(const char *path)
{
    char args[1024];
    cli_run_result_t result = {0};

    snprintf(args, sizeof(args), "validate all \"%s\"", path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "Result: VALID");
    free(result.output);
}

static void load_root_behavior_counts(const char *path,
                                      uint32_t *out_behavior_id,
                                      uint32_t *out_inputs,
                                      uint32_t *out_outputs)
{
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);

    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);
    ASSERT_EQ(NMO_OK, nmo_document_internal_load_file(document, path, NULL, NULL));

    nmo_behavior_script_view_t script = {0};
    ASSERT_EQ(NMO_OK, nmo_behavior_query_script_at(document, 0u, &script));

    nmo_behavior_view_t behavior = {0};
    ASSERT_EQ(NMO_OK,
              nmo_behavior_view_from_behavior(document, script.script_id, &behavior));

    if (out_behavior_id != NULL) {
        *out_behavior_id = script.script_id;
    }
    if (out_inputs != NULL) {
        *out_inputs = (uint32_t)behavior.input_count;
    }
    if (out_outputs != NULL) {
        *out_outputs = (uint32_t)behavior.output_count;
    }

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(cli, script_run_dry_run_emits_frozen_json_contract) {
    TEST_REQUIRE_FIXTURE("BBSamples/Collisions/Prevent Collision.cmo");
    char script_path[1024];
    const char *input_path = NMO_TEST_DATA_FILE("BBSamples/Collisions/Prevent Collision.cmo");
    const char *output_path = "test_cli_script_run_dry_out.cmo";
    char args[2048];
    cli_run_result_t result = {0};
    yyjson_doc *doc = NULL;
    yyjson_val *root = NULL;
    yyjson_val *data = NULL;
    yyjson_val *operations = NULL;
    yyjson_val *validation = NULL;
    yyjson_val *changed_objects = NULL;
    yyjson_val *created_objects = NULL;
    yyjson_val *first_changed = NULL;
    yyjson_val *first_created = NULL;
    yyjson_val *diff = NULL;
    yyjson_val *semantic_risks = NULL;
    yyjson_val *first_operation = NULL;
    yyjson_val *first_handles = NULL;

    remove_if_exists(output_path);
    ASSERT_TRUE(build_repo_fixture_path("tests/fixtures/lua/script_run_multi_action.lua",
                                        script_path,
                                        sizeof(script_path)));

    snprintf(args, sizeof(args),
             "-f json script run --dry-run \"%s\" \"%s\"",
             script_path,
             input_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);

    doc = yyjson_read(result.output, strlen(result.output), 0);
    free(result.output);
    ASSERT_NOT_NULL(doc);

    root = yyjson_doc_get_root(doc);
    ASSERT_NOT_NULL(root);
    ASSERT_STR_EQ("nmo", get_string_field(root, "tool"));
    ASSERT_STR_EQ("script.run", get_string_field(root, "command"));
    data = get_object_field(root, "data");
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(get_bool_field(data, "ok"));
    ASSERT_TRUE(get_bool_field(data, "dry_run"));
    ASSERT_NOT_NULL(get_array_field(data, "errors"));
    ASSERT_NOT_NULL(get_array_field(data, "warnings"));
    changed_objects = get_array_field(data, "changed_objects");
    ASSERT_NOT_NULL(changed_objects);
    ASSERT_EQ(1u, yyjson_arr_size(changed_objects));
    first_changed = yyjson_arr_get(changed_objects, 0);
    ASSERT_NOT_NULL(first_changed);
    ASSERT_STR_EQ("add_io", get_string_field(first_changed, "cause"));
    ASSERT_TRUE(yyjson_obj_get(data, "risk_level") == NULL);
    semantic_risks = get_array_field(data, "semantic_risks");
    ASSERT_NOT_NULL(semantic_risks);
    ASSERT_EQ(0u, yyjson_arr_size(semantic_risks));
    ASSERT_STR_EQ(script_path, get_string_field(data, "script_file"));
    ASSERT_TRUE(yyjson_obj_get(data, "op_count") == NULL);
    ASSERT_TRUE(yyjson_obj_get(data, "operation_count") == NULL);
    operations = get_array_field(data, "operations");
    ASSERT_NOT_NULL(operations);
    ASSERT_EQ(3u, yyjson_arr_size(operations));
    first_operation = yyjson_arr_get(operations, 0);
    ASSERT_NOT_NULL(first_operation);
    ASSERT_STR_EQ("add_io", get_string_field(first_operation, "op"));
    ASSERT_STR_EQ("add_io", get_string_field(first_operation, "kind"));
    ASSERT_EQ(3u, get_uint_field(first_operation, "primary_id"));
    ASSERT_EQ(276u, get_uint_field(first_operation, "result_id"));
    ASSERT_EQ(0u, get_uint_field(first_operation, "status"));
    ASSERT_STR_EQ("Success", get_string_field(first_operation, "status_name"));
    ASSERT_TRUE(yyjson_obj_get(first_operation, "result_handles") == NULL);
    first_handles = get_array_field(first_operation, "handles");
    ASSERT_NOT_NULL(first_handles);
    ASSERT_EQ(1u, yyjson_arr_size(first_handles));
    ASSERT_STR_EQ("io", get_string_field(yyjson_arr_get(first_handles, 0), "name"));
    validation = get_object_field(data, "validation");
    ASSERT_NOT_NULL(validation);
    ASSERT_TRUE(yyjson_obj_get(validation, "references") == NULL);
    ASSERT_TRUE(yyjson_obj_get(validation, "behavior_index") == NULL);
    ASSERT_TRUE(yyjson_obj_get(validation, "interface") == NULL);
    ASSERT_EQ(NMO_OK, (nmo_status_t)get_uint_field(validation, "final_status"));
    ASSERT_TRUE(yyjson_obj_get(validation, "roundtrip_status") != NULL);
    ASSERT_EQ(NMO_OK, (nmo_status_t)get_uint_field(validation, "roundtrip_status"));
    ASSERT_TRUE(yyjson_obj_get(validation, "reference_status") != NULL);
    ASSERT_EQ(NMO_OK, (nmo_status_t)get_uint_field(validation, "reference_status"));
    ASSERT_TRUE(yyjson_obj_get(validation, "behavior_index_status") != NULL);
    ASSERT_EQ(NMO_OK, (nmo_status_t)get_uint_field(validation, "behavior_index_status"));
    ASSERT_TRUE(yyjson_obj_get(validation, "interface_status") != NULL);
    ASSERT_EQ(NMO_OK, (nmo_status_t)get_uint_field(validation, "interface_status"));
    ASSERT_TRUE(yyjson_obj_get(data, "result_handles") == NULL);
    created_objects = get_array_field(data, "created_objects");
    ASSERT_NOT_NULL(created_objects);
    ASSERT_EQ(3u, yyjson_arr_size(created_objects));
    first_created = yyjson_arr_get(created_objects, 0);
    ASSERT_NOT_NULL(first_created);
    ASSERT_STR_EQ("add_io", get_string_field(first_created, "cause"));
    diff = get_object_field(data, "diff");
    ASSERT_NOT_NULL(diff);
    ASSERT_EQ(1u, get_uint_field(diff, "changed_object_count"));
    ASSERT_EQ(3u, get_uint_field(diff, "created_object_count"));
    ASSERT_EQ(0u, get_uint_field(diff, "deleted_object_count"));
    ASSERT_EQ(0u, get_uint_field(diff, "semantic_risk_count"));
    ASSERT_FALSE(file_exists(output_path));

    yyjson_doc_free(doc);
}

TEST(cli, script_run_applies_changes_through_executor) {
    TEST_REQUIRE_FIXTURE("BBSamples/Collisions/Prevent Collision.cmo");
    char script_path[1024];
    const char *input_path = NMO_TEST_DATA_FILE("BBSamples/Collisions/Prevent Collision.cmo");
    const char *output_path = "test_cli_script_run_apply_out.cmo";
    uint32_t baseline_behavior_id = 0;
    uint32_t baseline_inputs = 0;
    uint32_t baseline_outputs = 0;
    uint32_t new_behavior_id = 0;
    uint32_t new_inputs = 0;
    uint32_t new_outputs = 0;
    char args[2048];
    cli_run_result_t result = {0};
    yyjson_doc *doc = NULL;
    yyjson_val *root = NULL;
    yyjson_val *data = NULL;
    yyjson_val *inputs = NULL;
    yyjson_val *outputs = NULL;
    yyjson_val *iface_parse = NULL;
    yyjson_val *graph = NULL;
    yyjson_val *control_edges = NULL;
    yyjson_val *data_edges = NULL;

    remove_if_exists(output_path);
    ASSERT_TRUE(build_repo_fixture_path("tests/fixtures/lua/script_run_multi_action.lua",
                                        script_path,
                                        sizeof(script_path)));
    load_root_behavior_counts(input_path,
                              &baseline_behavior_id,
                              &baseline_inputs,
                              &baseline_outputs);

    snprintf(args, sizeof(args),
             "-f json script run \"%s\" \"%s\" -o \"%s\"",
             script_path,
             input_path,
             output_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    doc = yyjson_read(result.output, strlen(result.output), 0);
    free(result.output);
    ASSERT_NOT_NULL(doc);
    root = yyjson_doc_get_root(doc);
    ASSERT_STR_EQ("script.run", get_string_field(root, "command"));
    data = get_object_field(root, "data");
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(get_bool_field(data, "ok"));
    ASSERT_FALSE(get_bool_field(data, "dry_run"));
    ASSERT_TRUE(yyjson_obj_get(data, "operation_count") == NULL);
    ASSERT_STR_EQ(output_path, get_string_field(data, "output_path"));
    yyjson_doc_free(doc);

    ASSERT_TRUE(file_exists(output_path));
    load_root_behavior_counts(output_path, &new_behavior_id, &new_inputs, &new_outputs);
    ASSERT_EQ(baseline_behavior_id, new_behavior_id);
    ASSERT_EQ(baseline_inputs + 2u, new_inputs);
    ASSERT_EQ(baseline_outputs + 1u, new_outputs);
    assert_validate_ok(output_path);

    snprintf(args, sizeof(args),
             "-f json behavior show %u \"%s\"",
             new_behavior_id,
             output_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    doc = yyjson_read(result.output, strlen(result.output), 0);
    free(result.output);
    ASSERT_NOT_NULL(doc);
    root = yyjson_doc_get_root(doc);
    data = get_object_field(root, "data");
    ASSERT_NOT_NULL(data);
    inputs = get_array_field(data, "inputs");
    outputs = get_array_field(data, "outputs");
    ASSERT_NOT_NULL(inputs);
    ASSERT_NOT_NULL(outputs);
    ASSERT_NOT_NULL(find_array_object_by_name(inputs, "Lua Multi In A"));
    ASSERT_NOT_NULL(find_array_object_by_name(inputs, "Lua Multi In B"));
    ASSERT_NOT_NULL(find_array_object_by_name(outputs, "Lua Multi Out A"));
    yyjson_doc_free(doc);

    snprintf(args, sizeof(args),
             "-f json behavior interface show %u \"%s\"",
             new_behavior_id,
             output_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    doc = yyjson_read(result.output, strlen(result.output), 0);
    free(result.output);
    ASSERT_NOT_NULL(doc);
    data = get_object_field(yyjson_doc_get_root(doc), "data");
    ASSERT_NOT_NULL(data);
    iface_parse = get_object_field(data, "interface_parse");
    ASSERT_NOT_NULL(iface_parse);
    ASSERT_TRUE(get_bool_field(iface_parse, "available"));
    yyjson_doc_free(doc);

    snprintf(args, sizeof(args),
             "-f json script graph %u \"%s\"",
             new_behavior_id,
             output_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    doc = yyjson_read(result.output, strlen(result.output), 0);
    free(result.output);
    ASSERT_NOT_NULL(doc);
    graph = get_object_field(yyjson_doc_get_root(doc), "data");
    ASSERT_NOT_NULL(graph);
    control_edges = get_array_field(graph, "control_edges");
    data_edges = get_array_field(graph, "data_edges");
    ASSERT_NOT_NULL(control_edges);
    ASSERT_NOT_NULL(data_edges);
    yyjson_doc_free(doc);

    remove_if_exists(output_path);
}

TEST(cli, script_run_lua_helpers_enqueue_until_script_end) {
    TEST_REQUIRE_FIXTURE("BBSamples/Collisions/Prevent Collision.cmo");
    char script_path[1024];
    const char *input_path = NMO_TEST_DATA_FILE("BBSamples/Collisions/Prevent Collision.cmo");
    const char *output_path = "test_cli_script_run_delayed_out.cmo";
    char args[2048];
    cli_run_result_t result = {0};
    yyjson_doc *doc = NULL;
    yyjson_val *data = NULL;
    yyjson_val *operations = NULL;

    remove_if_exists(output_path);
    ASSERT_TRUE(build_repo_fixture_path("tests/fixtures/lua/script_run_delayed_plan.lua",
                                        script_path,
                                        sizeof(script_path)));

    snprintf(args, sizeof(args),
             "-f json script run --dry-run \"%s\" \"%s\"",
             script_path,
             input_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);

    doc = yyjson_read(result.output, strlen(result.output), 0);
    free(result.output);
    ASSERT_NOT_NULL(doc);
    data = get_object_field(yyjson_doc_get_root(doc), "data");
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(get_bool_field(data, "ok"));
    ASSERT_TRUE(get_bool_field(data, "dry_run"));
    ASSERT_TRUE(yyjson_obj_get(data, "operation_count") == NULL);
    operations = get_array_field(data, "operations");
    ASSERT_NOT_NULL(operations);
    ASSERT_EQ(2u, yyjson_arr_size(operations));
    ASSERT_STR_EQ("add_io", get_string_field(yyjson_arr_get(operations, 0), "op"));
    ASSERT_STR_EQ("add_io", get_string_field(yyjson_arr_get(operations, 1), "op"));
    yyjson_doc_free(doc);
    ASSERT_FALSE(file_exists(output_path));
}

TEST(cli, script_run_executor_set_parameter_value_uses_edit_plan) {
    TEST_REQUIRE_FIXTURE("Ballance/MenuLevel.nmo");
    char script_path[1024];
    const char *input_path = NMO_TEST_DATA_FILE("Ballance/MenuLevel.nmo");
    char args[2048];
    cli_run_result_t result = {0};
    yyjson_doc *doc = NULL;
    yyjson_val *data = NULL;
    yyjson_val *operations = NULL;
    yyjson_val *changed_objects = NULL;
    yyjson_val *op = NULL;
    yyjson_val *changed = NULL;

    ASSERT_TRUE(build_repo_fixture_path(
        "tests/fixtures/lua/script_run_set_parameter_value.lua",
        script_path,
        sizeof(script_path)));

    snprintf(args, sizeof(args),
             "-f json script run --dry-run \"%s\" \"%s\"",
             script_path,
             input_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);

    doc = yyjson_read(result.output, strlen(result.output), 0);
    free(result.output);
    ASSERT_NOT_NULL(doc);
    data = get_object_field(yyjson_doc_get_root(doc), "data");
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(get_bool_field(data, "ok"));
    ASSERT_TRUE(get_bool_field(data, "dry_run"));
    ASSERT_TRUE(yyjson_obj_get(data, "operation_count") == NULL);
    operations = get_array_field(data, "operations");
    ASSERT_NOT_NULL(operations);
    ASSERT_EQ(1u, yyjson_arr_size(operations));
    op = yyjson_arr_get(operations, 0);
    ASSERT_STR_EQ("set_parameter_value", get_string_field(op, "op"));
    ASSERT_EQ(5u, get_uint_field(op, "primary_id"));
    changed_objects = get_array_field(data, "changed_objects");
    ASSERT_NOT_NULL(changed_objects);
    ASSERT_EQ(1u, yyjson_arr_size(changed_objects));
    changed = yyjson_arr_get(changed_objects, 0);
    ASSERT_EQ(5u, get_uint_field(changed, "object_id"));
    ASSERT_STR_EQ("set_parameter_value", get_string_field(changed, "cause"));
    yyjson_doc_free(doc);
}

TEST(cli, script_run_executor_set_parameter_bytes_uses_edit_plan) {
    TEST_REQUIRE_FIXTURE("Ballance/MenuLevel.nmo");
    char script_path[1024];
    const char *input_path = NMO_TEST_DATA_FILE("Ballance/MenuLevel.nmo");
    char args[2048];
    cli_run_result_t result = {0};
    yyjson_doc *doc = NULL;
    yyjson_val *data = NULL;
    yyjson_val *operations = NULL;
    yyjson_val *changed_objects = NULL;
    yyjson_val *op = NULL;
    yyjson_val *changed = NULL;

    ASSERT_TRUE(build_repo_fixture_path(
        "tests/fixtures/lua/script_run_set_parameter_bytes.lua",
        script_path,
        sizeof(script_path)));

    snprintf(args, sizeof(args),
             "-f json script run --dry-run \"%s\" \"%s\"",
             script_path,
             input_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);

    doc = yyjson_read(result.output, strlen(result.output), 0);
    free(result.output);
    ASSERT_NOT_NULL(doc);
    data = get_object_field(yyjson_doc_get_root(doc), "data");
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(get_bool_field(data, "ok"));
    ASSERT_TRUE(get_bool_field(data, "dry_run"));
    ASSERT_TRUE(yyjson_obj_get(data, "operation_count") == NULL);
    operations = get_array_field(data, "operations");
    ASSERT_NOT_NULL(operations);
    ASSERT_EQ(1u, yyjson_arr_size(operations));
    op = yyjson_arr_get(operations, 0);
    ASSERT_STR_EQ("set_parameter_bytes", get_string_field(op, "op"));
    ASSERT_EQ(64u, get_uint_field(op, "primary_id"));
    changed_objects = get_array_field(data, "changed_objects");
    ASSERT_NOT_NULL(changed_objects);
    ASSERT_EQ(1u, yyjson_arr_size(changed_objects));
    changed = yyjson_arr_get(changed_objects, 0);
    ASSERT_EQ(64u, get_uint_field(changed, "object_id"));
    ASSERT_STR_EQ("set_parameter_bytes", get_string_field(changed, "cause"));
    yyjson_doc_free(doc);
}

TEST(cli, script_run_executor_set_parameter_value_to_handle_uses_edit_plan) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    char script_path[1024];
    const char *input_path = NMO_TEST_DATA_FILE("Ballance/base.cmo");
    char args[2048];
    cli_run_result_t result = {0};
    yyjson_doc *doc = NULL;
    yyjson_val *data = NULL;
    yyjson_val *operations = NULL;
    yyjson_val *op = NULL;

    ASSERT_TRUE(build_repo_fixture_path(
        "tests/fixtures/lua/script_run_set_parameter_value_to_handle.lua",
        script_path,
        sizeof(script_path)));

    snprintf(args, sizeof(args),
             "-f json script run --dry-run \"%s\" \"%s\"",
             script_path,
             input_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);

    doc = yyjson_read(result.output, strlen(result.output), 0);
    free(result.output);
    ASSERT_NOT_NULL(doc);
    data = get_object_field(yyjson_doc_get_root(doc), "data");
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(get_bool_field(data, "ok"));
    ASSERT_TRUE(get_bool_field(data, "dry_run"));
    operations = get_array_field(data, "operations");
    ASSERT_NOT_NULL(operations);
    ASSERT_EQ(2u, yyjson_arr_size(operations));
    op = yyjson_arr_get(operations, 0);
    ASSERT_STR_EQ("add_node", get_string_field(op, "op"));
    op = yyjson_arr_get(operations, 1);
    ASSERT_STR_EQ("set_parameter_value", get_string_field(op, "op"));
    ASSERT_TRUE(get_uint_field(op, "result_id") != 0u);
    yyjson_doc_free(doc);
}

TEST(cli, script_run_executor_set_parameter_bytes_to_handle_uses_edit_plan) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    char script_path[1024];
    const char *input_path = NMO_TEST_DATA_FILE("Ballance/base.cmo");
    char args[2048];
    cli_run_result_t result = {0};
    yyjson_doc *doc = NULL;
    yyjson_val *data = NULL;
    yyjson_val *operations = NULL;
    yyjson_val *op = NULL;

    ASSERT_TRUE(build_repo_fixture_path(
        "tests/fixtures/lua/script_run_set_parameter_bytes_to_handle.lua",
        script_path,
        sizeof(script_path)));

    snprintf(args, sizeof(args),
             "-f json script run --dry-run \"%s\" \"%s\"",
             script_path,
             input_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);

    doc = yyjson_read(result.output, strlen(result.output), 0);
    free(result.output);
    ASSERT_NOT_NULL(doc);
    data = get_object_field(yyjson_doc_get_root(doc), "data");
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(get_bool_field(data, "ok"));
    ASSERT_TRUE(get_bool_field(data, "dry_run"));
    operations = get_array_field(data, "operations");
    ASSERT_NOT_NULL(operations);
    ASSERT_EQ(2u, yyjson_arr_size(operations));
    op = yyjson_arr_get(operations, 0);
    ASSERT_STR_EQ("add_node", get_string_field(op, "op"));
    op = yyjson_arr_get(operations, 1);
    ASSERT_STR_EQ("set_parameter_bytes", get_string_field(op, "op"));
    ASSERT_TRUE(get_uint_field(op, "result_id") != 0u);
    yyjson_doc_free(doc);
}

TEST(cli, script_run_executor_set_data_cell_uses_edit_plan) {
    TEST_REQUIRE_FIXTURE("Ballance/Balls.nmo");
    char script_path[1024];
    const char *input_path = NMO_TEST_DATA_FILE("Ballance/Balls.nmo");
    char args[2048];
    cli_run_result_t result = {0};
    yyjson_doc *doc = NULL;
    yyjson_val *data = NULL;
    yyjson_val *operations = NULL;
    yyjson_val *changed_objects = NULL;
    yyjson_val *op = NULL;

    ASSERT_TRUE(build_repo_fixture_path(
        "tests/fixtures/lua/script_run_set_data_cell.lua",
        script_path,
        sizeof(script_path)));

    snprintf(args, sizeof(args),
             "-f json script run --dry-run \"%s\" \"%s\"",
             script_path,
             input_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);

    doc = yyjson_read(result.output, strlen(result.output), 0);
    free(result.output);
    ASSERT_NOT_NULL(doc);
    data = get_object_field(yyjson_doc_get_root(doc), "data");
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(get_bool_field(data, "ok"));
    ASSERT_TRUE(get_bool_field(data, "dry_run"));
    ASSERT_TRUE(yyjson_obj_get(data, "operation_count") == NULL);
    operations = get_array_field(data, "operations");
    ASSERT_NOT_NULL(operations);
    ASSERT_EQ(1u, yyjson_arr_size(operations));
    op = yyjson_arr_get(operations, 0);
    ASSERT_STR_EQ("set_data_cell", get_string_field(op, "op"));
    ASSERT_EQ(2261u, get_uint_field(op, "primary_id"));
    changed_objects = get_array_field(data, "changed_objects");
    ASSERT_NOT_NULL(changed_objects);
    ASSERT_EQ(2u, yyjson_arr_size(changed_objects));
    ASSERT_TRUE(array_contains_object_id_with_role(
        changed_objects, 2261u, "data_cell"));
    ASSERT_TRUE(array_contains_object_id_with_role(
        changed_objects, 2261u, "primary"));
    yyjson_doc_free(doc);
}

TEST(cli, script_run_executor_add_behavior_link_uses_edit_plan) {
    TEST_REQUIRE_FIXTURE("Nop.cmo");
    char script_path[1024];
    const char *input_path = NMO_TEST_DATA_FILE("Nop.cmo");
    char args[2048];
    cli_run_result_t result = {0};
    yyjson_doc *doc = NULL;
    yyjson_val *data = NULL;
    yyjson_val *operations = NULL;
    yyjson_val *created_objects = NULL;
    yyjson_val *op = NULL;
    yyjson_val *created = NULL;

    ASSERT_TRUE(build_repo_fixture_path(
        "tests/fixtures/lua/script_run_add_behavior_link.lua",
        script_path,
        sizeof(script_path)));

    snprintf(args, sizeof(args),
             "-f json script run --dry-run \"%s\" \"%s\"",
             script_path,
             input_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);

    doc = yyjson_read(result.output, strlen(result.output), 0);
    free(result.output);
    ASSERT_NOT_NULL(doc);
    data = get_object_field(yyjson_doc_get_root(doc), "data");
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(get_bool_field(data, "ok"));
    ASSERT_TRUE(get_bool_field(data, "dry_run"));
    ASSERT_TRUE(yyjson_obj_get(data, "operation_count") == NULL);
    operations = get_array_field(data, "operations");
    ASSERT_NOT_NULL(operations);
    ASSERT_EQ(1u, yyjson_arr_size(operations));
    op = yyjson_arr_get(operations, 0);
    ASSERT_STR_EQ("add_behavior_link", get_string_field(op, "op"));
    ASSERT_EQ(6u, get_uint_field(op, "primary_id"));
    ASSERT_TRUE(get_uint_field(op, "result_id") != 0u);
    created_objects = get_array_field(data, "created_objects");
    ASSERT_NOT_NULL(created_objects);
    ASSERT_EQ(1u, yyjson_arr_size(created_objects));
    created = yyjson_arr_get(created_objects, 0);
    ASSERT_STR_EQ("add_behavior_link", get_string_field(created, "cause"));
    yyjson_doc_free(doc);
}

TEST(cli, script_run_executor_add_behavior_link_accepts_pending_handles) {
    TEST_REQUIRE_FIXTURE("Nop.cmo");
    char script_path[1024];
    const char *input_path = NMO_TEST_DATA_FILE("Nop.cmo");
    char args[2048];
    cli_run_result_t result = {0};
    yyjson_doc *doc = NULL;
    yyjson_val *data = NULL;
    yyjson_val *operations = NULL;
    yyjson_val *created_objects = NULL;
    yyjson_val *op = NULL;
    yyjson_val *created = NULL;
    size_t idx = 0;
    size_t max = 0;
    size_t link_creations = 0;

    ASSERT_TRUE(build_repo_fixture_path(
        "tests/fixtures/lua/script_run_add_behavior_link_handles.lua",
        script_path,
        sizeof(script_path)));

    snprintf(args, sizeof(args),
             "-f json script run --dry-run \"%s\" \"%s\"",
             script_path,
             input_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);

    doc = yyjson_read(result.output, strlen(result.output), 0);
    free(result.output);
    ASSERT_NOT_NULL(doc);
    data = get_object_field(yyjson_doc_get_root(doc), "data");
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(get_bool_field(data, "ok"));
    ASSERT_TRUE(get_bool_field(data, "dry_run"));
    operations = get_array_field(data, "operations");
    ASSERT_NOT_NULL(operations);
    ASSERT_EQ(3u, yyjson_arr_size(operations));
    op = yyjson_arr_get(operations, 2);
    ASSERT_STR_EQ("add_behavior_link", get_string_field(op, "op"));
    ASSERT_EQ(6u, get_uint_field(op, "primary_id"));
    ASSERT_TRUE(get_uint_field(op, "result_id") != 0u);

    created_objects = get_array_field(data, "created_objects");
    ASSERT_NOT_NULL(created_objects);
    yyjson_arr_foreach(created_objects, idx, max, created) {
        const char *cause = get_string_field(created, "cause");
        if (cause != NULL && strcmp(cause, "add_behavior_link") == 0) {
            ++link_creations;
        }
    }
    ASSERT_EQ(1u, link_creations);
    yyjson_doc_free(doc);
}

TEST(cli, script_run_executor_add_parameter_uses_edit_plan) {
    TEST_REQUIRE_FIXTURE("Nop.cmo");
    char script_path[1024];
    const char *input_path = NMO_TEST_DATA_FILE("Nop.cmo");
    char args[2048];
    cli_run_result_t result = {0};
    yyjson_doc *doc = NULL;
    yyjson_val *data = NULL;
    yyjson_val *operations = NULL;
    yyjson_val *created_objects = NULL;
    yyjson_val *op = NULL;
    yyjson_val *created = NULL;

    ASSERT_TRUE(build_repo_fixture_path(
        "tests/fixtures/lua/script_run_add_parameter.lua",
        script_path,
        sizeof(script_path)));

    snprintf(args, sizeof(args),
             "-f json script run --dry-run \"%s\" \"%s\"",
             script_path,
             input_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);

    doc = yyjson_read(result.output, strlen(result.output), 0);
    free(result.output);
    ASSERT_NOT_NULL(doc);
    data = get_object_field(yyjson_doc_get_root(doc), "data");
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(get_bool_field(data, "ok"));
    ASSERT_TRUE(get_bool_field(data, "dry_run"));
    ASSERT_TRUE(yyjson_obj_get(data, "operation_count") == NULL);
    operations = get_array_field(data, "operations");
    ASSERT_NOT_NULL(operations);
    ASSERT_EQ(1u, yyjson_arr_size(operations));
    op = yyjson_arr_get(operations, 0);
    ASSERT_STR_EQ("add_parameter", get_string_field(op, "op"));
    ASSERT_EQ(6u, get_uint_field(op, "primary_id"));
    ASSERT_TRUE(get_uint_field(op, "result_id") != 0u);
    created_objects = get_array_field(data, "created_objects");
    ASSERT_NOT_NULL(created_objects);
    ASSERT_EQ(1u, yyjson_arr_size(created_objects));
    created = yyjson_arr_get(created_objects, 0);
    ASSERT_STR_EQ("add_parameter", get_string_field(created, "cause"));
    yyjson_doc_free(doc);
}

TEST(cli, script_run_executor_add_operation_uses_edit_plan) {
    TEST_REQUIRE_FIXTURE("Nop.cmo");
    char script_path[1024];
    const char *input_path = NMO_TEST_DATA_FILE("Nop.cmo");
    char args[2048];
    cli_run_result_t result = {0};
    yyjson_doc *doc = NULL;
    yyjson_val *data = NULL;
    yyjson_val *operations = NULL;
    yyjson_val *created_objects = NULL;
    yyjson_val *op = NULL;
    yyjson_val *created = NULL;

    ASSERT_TRUE(build_repo_fixture_path(
        "tests/fixtures/lua/script_run_add_operation.lua",
        script_path,
        sizeof(script_path)));

    snprintf(args, sizeof(args),
             "-f json script run --dry-run \"%s\" \"%s\"",
             script_path,
             input_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);

    doc = yyjson_read(result.output, strlen(result.output), 0);
    free(result.output);
    ASSERT_NOT_NULL(doc);
    data = get_object_field(yyjson_doc_get_root(doc), "data");
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(get_bool_field(data, "ok"));
    ASSERT_TRUE(get_bool_field(data, "dry_run"));
    ASSERT_TRUE(yyjson_obj_get(data, "operation_count") == NULL);
    operations = get_array_field(data, "operations");
    ASSERT_NOT_NULL(operations);
    ASSERT_EQ(1u, yyjson_arr_size(operations));
    op = yyjson_arr_get(operations, 0);
    ASSERT_STR_EQ("add_operation", get_string_field(op, "op"));
    ASSERT_EQ(6u, get_uint_field(op, "primary_id"));
    ASSERT_TRUE(get_uint_field(op, "result_id") != 0u);
    created_objects = get_array_field(data, "created_objects");
    ASSERT_NOT_NULL(created_objects);
    ASSERT_EQ(4u, yyjson_arr_size(created_objects));
    created = yyjson_arr_get(created_objects, 0);
    ASSERT_EQ(get_uint_field(op, "result_id"),
              get_uint_field(created, "object_id"));
    ASSERT_STR_EQ("add_operation", get_string_field(created, "cause"));
    for (size_t i = 1u; i < yyjson_arr_size(created_objects); ++i) {
        created = yyjson_arr_get(created_objects, i);
        ASSERT_STR_EQ("add_operation", get_string_field(created, "cause"));
    }
    yyjson_doc_free(doc);
}

TEST(cli, script_run_executor_rename_io_uses_edit_plan) {
    TEST_REQUIRE_FIXTURE("BBSamples/Collisions/Prevent Collision.cmo");
    char script_path[1024];
    const char *input_path = NMO_TEST_DATA_FILE("BBSamples/Collisions/Prevent Collision.cmo");
    char args[2048];
    cli_run_result_t result = {0};
    yyjson_doc *doc = NULL;
    yyjson_val *data = NULL;
    yyjson_val *operations = NULL;
    yyjson_val *changed_objects = NULL;
    yyjson_val *op = NULL;
    yyjson_val *changed = NULL;

    ASSERT_TRUE(build_repo_fixture_path(
        "tests/fixtures/lua/script_run_rename_io.lua",
        script_path,
        sizeof(script_path)));

    snprintf(args, sizeof(args),
             "-f json script run --dry-run \"%s\" \"%s\"",
             script_path,
             input_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);

    doc = yyjson_read(result.output, strlen(result.output), 0);
    free(result.output);
    ASSERT_NOT_NULL(doc);
    data = get_object_field(yyjson_doc_get_root(doc), "data");
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(get_bool_field(data, "ok"));
    ASSERT_TRUE(get_bool_field(data, "dry_run"));
    ASSERT_TRUE(yyjson_obj_get(data, "operation_count") == NULL);
    operations = get_array_field(data, "operations");
    ASSERT_NOT_NULL(operations);
    ASSERT_EQ(1u, yyjson_arr_size(operations));
    op = yyjson_arr_get(operations, 0);
    ASSERT_STR_EQ("rename_io", get_string_field(op, "op"));
    ASSERT_EQ(2u, get_uint_field(op, "primary_id"));
    changed_objects = get_array_field(data, "changed_objects");
    ASSERT_NOT_NULL(changed_objects);
    ASSERT_EQ(1u, yyjson_arr_size(changed_objects));
    changed = yyjson_arr_get(changed_objects, 0);
    ASSERT_EQ(2u, get_uint_field(changed, "object_id"));
    ASSERT_STR_EQ("rename_io", get_string_field(changed, "cause"));
    yyjson_doc_free(doc);
}

TEST(cli, script_run_executor_add_node_uses_edit_plan) {
    TEST_REQUIRE_FIXTURE("BBSamples/Collisions/Prevent Collision.cmo");
    char script_path[1024];
    const char *input_path = NMO_TEST_DATA_FILE("BBSamples/Collisions/Prevent Collision.cmo");
    char args[2048];
    cli_run_result_t result = {0};
    yyjson_doc *doc = NULL;
    yyjson_val *data = NULL;
    yyjson_val *operations = NULL;
    yyjson_val *created_objects = NULL;
    yyjson_val *op = NULL;

    ASSERT_TRUE(build_repo_fixture_path(
        "tests/fixtures/lua/script_run_add_node.lua",
        script_path,
        sizeof(script_path)));

    snprintf(args, sizeof(args),
             "-f json script run --dry-run \"%s\" \"%s\"",
             script_path,
             input_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);

    doc = yyjson_read(result.output, strlen(result.output), 0);
    free(result.output);
    ASSERT_NOT_NULL(doc);
    data = get_object_field(yyjson_doc_get_root(doc), "data");
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(get_bool_field(data, "ok"));
    ASSERT_TRUE(get_bool_field(data, "dry_run"));
    ASSERT_TRUE(yyjson_obj_get(data, "operation_count") == NULL);
    operations = get_array_field(data, "operations");
    ASSERT_NOT_NULL(operations);
    ASSERT_EQ(1u, yyjson_arr_size(operations));
    op = yyjson_arr_get(operations, 0);
    ASSERT_STR_EQ("add_node", get_string_field(op, "op"));
    ASSERT_EQ(3u, get_uint_field(op, "primary_id"));
    ASSERT_TRUE(get_uint_field(op, "result_id") != 0u);
    created_objects = get_array_field(data, "created_objects");
    ASSERT_NOT_NULL(created_objects);
    ASSERT_TRUE(yyjson_arr_size(created_objects) > 1u);
    yyjson_doc_free(doc);
}

TEST(cli, script_run_executor_add_node_accepts_manager_entry_policy) {
    TEST_REQUIRE_FIXTURE("Nop.cmo");
    char script_path[1024];
    const char *input_path = NMO_TEST_DATA_FILE("Nop.cmo");
    char args[2048];
    cli_run_result_t result = {0};
    yyjson_doc *doc = NULL;
    yyjson_val *data = NULL;
    yyjson_val *operations = NULL;
    yyjson_val *changed_objects = NULL;
    yyjson_val *item = NULL;
    size_t idx = 0;
    size_t max = 0;
    bool found_manager_entry = false;

    ASSERT_TRUE(build_repo_fixture_path(
        "tests/fixtures/lua/script_run_add_node_manager_policy.lua",
        script_path,
        sizeof(script_path)));

    snprintf(args, sizeof(args),
             "-f json script run --dry-run \"%s\" \"%s\"",
             script_path,
             input_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);

    doc = yyjson_read(result.output, strlen(result.output), 0);
    free(result.output);
    ASSERT_NOT_NULL(doc);
    data = get_object_field(yyjson_doc_get_root(doc), "data");
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(get_bool_field(data, "ok"));
    operations = get_array_field(data, "operations");
    ASSERT_NOT_NULL(operations);
    ASSERT_EQ(1u, yyjson_arr_size(operations));
    changed_objects = get_array_field(data, "changed_objects");
    ASSERT_NOT_NULL(changed_objects);
    yyjson_arr_foreach(changed_objects, idx, max, item) {
        if (get_uint_field(item, "object_id") == NMO_OBJECT_ID_INVALID) {
            found_manager_entry = true;
            break;
        }
    }
    ASSERT_TRUE(found_manager_entry);
    yyjson_doc_free(doc);
}

TEST(cli, script_run_executor_set_parameter_value_accepts_manager_entry_policy) {
    TEST_REQUIRE_FIXTURE("Nop.cmo");
    char script_path[1024];
    const char *input_path = NMO_TEST_DATA_FILE("Nop.cmo");
    char args[2048];
    cli_run_result_t result = {0};
    yyjson_doc *doc = NULL;
    yyjson_val *data = NULL;
    yyjson_val *operations = NULL;
    yyjson_val *changed_objects = NULL;
    yyjson_val *item = NULL;
    size_t idx = 0;
    size_t max = 0;
    bool found_manager_entry = false;

    ASSERT_TRUE(build_repo_fixture_path(
        "tests/fixtures/lua/script_run_set_parameter_value_manager_policy.lua",
        script_path,
        sizeof(script_path)));

    snprintf(args, sizeof(args),
             "-f json script run --dry-run \"%s\" \"%s\"",
             script_path,
             input_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);

    doc = yyjson_read(result.output, strlen(result.output), 0);
    free(result.output);
    ASSERT_NOT_NULL(doc);
    data = get_object_field(yyjson_doc_get_root(doc), "data");
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(get_bool_field(data, "ok"));
    operations = get_array_field(data, "operations");
    ASSERT_NOT_NULL(operations);
    ASSERT_EQ(2u, yyjson_arr_size(operations));
    ASSERT_STR_EQ("set_parameter_value",
                  get_string_field(yyjson_arr_get(operations, 1), "op"));
    changed_objects = get_array_field(data, "changed_objects");
    ASSERT_NOT_NULL(changed_objects);
    yyjson_arr_foreach(changed_objects, idx, max, item) {
        if (get_uint_field(item, "object_id") == NMO_OBJECT_ID_INVALID) {
            found_manager_entry = true;
            break;
        }
    }
    ASSERT_TRUE(found_manager_entry);
    yyjson_doc_free(doc);
}

TEST(cli, script_run_rejects_unknown_manager_entry_field) {
    TEST_REQUIRE_FIXTURE("Nop.cmo");
    char script_path[1024];
    const char *input_path = NMO_TEST_DATA_FILE("Nop.cmo");
    char args[2048];

    ASSERT_TRUE(build_repo_fixture_path(
        "tests/fixtures/lua/script_run_unknown_manager_entry_field.lua",
        script_path,
        sizeof(script_path)));

    snprintf(args, sizeof(args),
             "script run --dry-run \"%s\" \"%s\"",
             script_path,
             input_path);
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_NE(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "Unknown manager_entry field 'manager'");
    free(result.output);
}

TEST(cli, script_run_executor_replace_bb_uses_edit_plan) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    char script_path[1024];
    const char *input_path = NMO_TEST_DATA_FILE("Ballance/base.cmo");
    char args[2048];
    cli_run_result_t result = {0};
    yyjson_doc *doc = NULL;
    yyjson_val *data = NULL;
    yyjson_val *operations = NULL;
    yyjson_val *changed_objects = NULL;
    yyjson_val *op = NULL;

    ASSERT_TRUE(build_repo_fixture_path(
        "tests/fixtures/lua/script_run_replace_bb.lua",
        script_path,
        sizeof(script_path)));

    snprintf(args, sizeof(args),
             "-f json script run --dry-run \"%s\" \"%s\"",
             script_path,
             input_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);

    doc = yyjson_read(result.output, strlen(result.output), 0);
    free(result.output);
    ASSERT_NOT_NULL(doc);
    data = get_object_field(yyjson_doc_get_root(doc), "data");
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(get_bool_field(data, "ok"));
    ASSERT_TRUE(get_bool_field(data, "dry_run"));
    operations = get_array_field(data, "operations");
    ASSERT_NOT_NULL(operations);
    ASSERT_EQ(1u, yyjson_arr_size(operations));
    op = yyjson_arr_get(operations, 0);
    ASSERT_STR_EQ("replace_bb", get_string_field(op, "op"));
    ASSERT_EQ(343u, get_uint_field(op, "primary_id"));
    ASSERT_EQ(343u, get_uint_field(op, "result_id"));
    changed_objects = get_array_field(data, "changed_objects");
    ASSERT_NOT_NULL(changed_objects);
    ASSERT_EQ(1u, yyjson_arr_size(changed_objects));
    ASSERT_STR_EQ("replace_bb",
                  get_string_field(yyjson_arr_get(changed_objects, 0),
                                   "cause"));
    yyjson_doc_free(doc);
}

TEST(cli, script_run_carries_executor_semantic_risks) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    char script_path[1024];
    const char *input_path = NMO_TEST_DATA_FILE("Ballance/base.cmo");
    char args[2048];
    cli_run_result_t result = {0};
    yyjson_doc *doc = NULL;
    yyjson_val *data = NULL;
    yyjson_val *semantic_risks = NULL;
    yyjson_val *risk = NULL;
    yyjson_val *diff = NULL;

    ASSERT_TRUE(build_repo_fixture_path(
        "tests/fixtures/lua/script_run_replace_bb_message_risk.lua",
        script_path,
        sizeof(script_path)));

    snprintf(args, sizeof(args),
             "-f json script run --dry-run \"%s\" \"%s\"",
             script_path,
             input_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);

    doc = yyjson_read(result.output, strlen(result.output), 0);
    free(result.output);
    ASSERT_NOT_NULL(doc);
    data = get_object_field(yyjson_doc_get_root(doc), "data");
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(get_bool_field(data, "ok"));
    ASSERT_TRUE(get_bool_field(data, "dry_run"));
    ASSERT_TRUE(yyjson_obj_get(data, "risk_level") == NULL);
    semantic_risks = get_array_field(data, "semantic_risks");
    ASSERT_NOT_NULL(semantic_risks);
    ASSERT_TRUE(yyjson_arr_size(semantic_risks) >= 1u);
    risk = find_semantic_risk(semantic_risks, "message_flow");
    ASSERT_NOT_NULL(risk);
    ASSERT_STR_EQ("warn", get_string_field(risk, "severity"));
    ASSERT_EQ(2233u, get_uint_field(risk, "object_id"));
    diff = get_object_field(data, "diff");
    ASSERT_NOT_NULL(diff);
    ASSERT_EQ(yyjson_arr_size(semantic_risks),
              get_uint_field(diff, "semantic_risk_count"));
    yyjson_doc_free(doc);
}

TEST(cli, script_run_executor_fold_uses_edit_plan) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    char script_path[1024];
    const char *input_path = NMO_TEST_DATA_FILE("Ballance/base.cmo");
    char args[2048];
    cli_run_result_t result = {0};
    yyjson_doc *doc = NULL;
    yyjson_val *data = NULL;
    yyjson_val *operations = NULL;
    yyjson_val *changed_objects = NULL;
    yyjson_val *op = NULL;

    ASSERT_TRUE(build_repo_fixture_path(
        "tests/fixtures/lua/script_run_fold.lua",
        script_path,
        sizeof(script_path)));

    snprintf(args, sizeof(args),
             "-f json script run --dry-run \"%s\" \"%s\"",
             script_path,
             input_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);

    doc = yyjson_read(result.output, strlen(result.output), 0);
    free(result.output);
    ASSERT_NOT_NULL(doc);
    data = get_object_field(yyjson_doc_get_root(doc), "data");
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(get_bool_field(data, "ok"));
    ASSERT_TRUE(get_bool_field(data, "dry_run"));
    operations = get_array_field(data, "operations");
    ASSERT_NOT_NULL(operations);
    ASSERT_EQ(1u, yyjson_arr_size(operations));
    op = yyjson_arr_get(operations, 0);
    ASSERT_STR_EQ("fold", get_string_field(op, "op"));
    ASSERT_EQ(4692u, get_uint_field(op, "primary_id"));
    ASSERT_EQ(2367u, get_uint_field(op, "result_id"));
    changed_objects = get_array_field(data, "changed_objects");
    ASSERT_NOT_NULL(changed_objects);
    ASSERT_TRUE(yyjson_arr_size(changed_objects) >= 1u);
    yyjson_doc_free(doc);
}

TEST(cli, script_run_executor_fold_accepts_maps) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    char script_path[1024];
    const char *input_path = NMO_TEST_DATA_FILE("Ballance/base.cmo");
    char args[2048];
    cli_run_result_t result = {0};
    yyjson_doc *doc = NULL;
    yyjson_val *data = NULL;
    yyjson_val *operations = NULL;
    yyjson_val *op = NULL;

    ASSERT_TRUE(build_repo_fixture_path(
        "tests/fixtures/lua/script_run_fold_mapped.lua",
        script_path,
        sizeof(script_path)));

    snprintf(args, sizeof(args),
             "-f json script run --dry-run \"%s\" \"%s\"",
             script_path,
             input_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);

    doc = yyjson_read(result.output, strlen(result.output), 0);
    free(result.output);
    ASSERT_NOT_NULL(doc);
    data = get_object_field(yyjson_doc_get_root(doc), "data");
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(get_bool_field(data, "ok"));
    operations = get_array_field(data, "operations");
    ASSERT_NOT_NULL(operations);
    ASSERT_EQ(1u, yyjson_arr_size(operations));
    op = yyjson_arr_get(operations, 0);
    ASSERT_STR_EQ("fold", get_string_field(op, "op"));
    ASSERT_EQ(4692u, get_uint_field(op, "primary_id"));
    ASSERT_EQ(2364u, get_uint_field(op, "result_id"));
    yyjson_doc_free(doc);
}

TEST(cli, script_run_executor_rewire_behavior_link_uses_edit_plan) {
    TEST_REQUIRE_FIXTURE("BBSamples/Collisions/Prevent Collision.cmo");
    char script_path[1024];
    const char *input_path = NMO_TEST_DATA_FILE("BBSamples/Collisions/Prevent Collision.cmo");
    char args[2048];
    cli_run_result_t result = {0};
    yyjson_doc *doc = NULL;
    yyjson_val *data = NULL;
    yyjson_val *operations = NULL;
    yyjson_val *changed_objects = NULL;
    yyjson_val *op = NULL;

    ASSERT_TRUE(build_repo_fixture_path(
        "tests/fixtures/lua/script_run_rewire_behavior_link.lua",
        script_path,
        sizeof(script_path)));

    snprintf(args, sizeof(args),
             "-f json script run --dry-run \"%s\" \"%s\"",
             script_path,
             input_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);

    doc = yyjson_read(result.output, strlen(result.output), 0);
    free(result.output);
    ASSERT_NOT_NULL(doc);
    data = get_object_field(yyjson_doc_get_root(doc), "data");
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(get_bool_field(data, "ok"));
    ASSERT_TRUE(get_bool_field(data, "dry_run"));
    ASSERT_TRUE(yyjson_obj_get(data, "operation_count") == NULL);
    operations = get_array_field(data, "operations");
    ASSERT_NOT_NULL(operations);
    ASSERT_EQ(1u, yyjson_arr_size(operations));
    op = yyjson_arr_get(operations, 0);
    ASSERT_STR_EQ("rewire_behavior_link", get_string_field(op, "op"));
    ASSERT_EQ(75u, get_uint_field(op, "primary_id"));
    changed_objects = get_array_field(data, "changed_objects");
    ASSERT_NOT_NULL(changed_objects);
    ASSERT_EQ(3u, yyjson_arr_size(changed_objects));
    ASSERT_TRUE(array_contains_object_id(changed_objects, 75u));
    ASSERT_TRUE(array_contains_object_id_with_role(
        changed_objects, 78u, "control_link_endpoint"));
    ASSERT_TRUE(array_contains_object_id_with_role(
        changed_objects, 25u, "control_link_endpoint"));
    yyjson_doc_free(doc);
}

TEST(cli, script_run_executor_set_behavior_link_delay_uses_edit_plan) {
    TEST_REQUIRE_FIXTURE("BBSamples/Collisions/Prevent Collision.cmo");
    char script_path[1024];
    const char *input_path = NMO_TEST_DATA_FILE("BBSamples/Collisions/Prevent Collision.cmo");
    char args[2048];
    cli_run_result_t result = {0};
    yyjson_doc *doc = NULL;
    yyjson_val *data = NULL;
    yyjson_val *operations = NULL;
    yyjson_val *changed_objects = NULL;
    yyjson_val *op = NULL;

    ASSERT_TRUE(build_repo_fixture_path(
        "tests/fixtures/lua/script_run_set_behavior_link_delay.lua",
        script_path,
        sizeof(script_path)));

    snprintf(args, sizeof(args),
             "-f json script run --dry-run \"%s\" \"%s\"",
             script_path,
             input_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);

    doc = yyjson_read(result.output, strlen(result.output), 0);
    free(result.output);
    ASSERT_NOT_NULL(doc);
    data = get_object_field(yyjson_doc_get_root(doc), "data");
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(get_bool_field(data, "ok"));
    ASSERT_TRUE(get_bool_field(data, "dry_run"));
    ASSERT_TRUE(yyjson_obj_get(data, "operation_count") == NULL);
    operations = get_array_field(data, "operations");
    ASSERT_NOT_NULL(operations);
    ASSERT_EQ(1u, yyjson_arr_size(operations));
    op = yyjson_arr_get(operations, 0);
    ASSERT_STR_EQ("set_behavior_link_delay", get_string_field(op, "op"));
    ASSERT_EQ(75u, get_uint_field(op, "primary_id"));
    changed_objects = get_array_field(data, "changed_objects");
    ASSERT_NOT_NULL(changed_objects);
    ASSERT_EQ(1u, yyjson_arr_size(changed_objects));
    ASSERT_EQ(75u, get_uint_field(yyjson_arr_get(changed_objects, 0), "object_id"));
    yyjson_doc_free(doc);
}

TEST(cli, script_run_executor_remove_behavior_link_uses_edit_plan) {
    TEST_REQUIRE_FIXTURE("BBSamples/Collisions/Prevent Collision.cmo");
    char script_path[1024];
    const char *input_path = NMO_TEST_DATA_FILE("BBSamples/Collisions/Prevent Collision.cmo");
    char args[2048];
    cli_run_result_t result = {0};
    yyjson_doc *doc = NULL;
    yyjson_val *data = NULL;
    yyjson_val *operations = NULL;
    yyjson_val *changed_objects = NULL;
    yyjson_val *deleted_objects = NULL;
    yyjson_val *op = NULL;

    ASSERT_TRUE(build_repo_fixture_path(
        "tests/fixtures/lua/script_run_remove_behavior_link.lua",
        script_path,
        sizeof(script_path)));

    snprintf(args, sizeof(args),
             "-f json script run --dry-run \"%s\" \"%s\"",
             script_path,
             input_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);

    doc = yyjson_read(result.output, strlen(result.output), 0);
    free(result.output);
    ASSERT_NOT_NULL(doc);
    data = get_object_field(yyjson_doc_get_root(doc), "data");
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(get_bool_field(data, "ok"));
    ASSERT_TRUE(get_bool_field(data, "dry_run"));
    ASSERT_TRUE(yyjson_obj_get(data, "operation_count") == NULL);
    operations = get_array_field(data, "operations");
    ASSERT_NOT_NULL(operations);
    ASSERT_EQ(1u, yyjson_arr_size(operations));
    op = yyjson_arr_get(operations, 0);
    ASSERT_STR_EQ("remove_behavior_link", get_string_field(op, "op"));
    ASSERT_EQ(79u, get_uint_field(op, "primary_id"));
    deleted_objects = get_array_field(data, "deleted_objects");
    ASSERT_NOT_NULL(deleted_objects);
    ASSERT_EQ(1u, yyjson_arr_size(deleted_objects));
    ASSERT_EQ(75u, get_uint_field(yyjson_arr_get(deleted_objects, 0), "object_id"));
    changed_objects = get_array_field(data, "changed_objects");
    ASSERT_NOT_NULL(changed_objects);
    ASSERT_TRUE(array_contains_object_id_with_role(
        changed_objects, 78u, "control_link_endpoint"));
    ASSERT_TRUE(array_contains_object_id_with_role(
        changed_objects, 4u, "control_link_endpoint"));
    yyjson_doc_free(doc);
}

TEST(cli, script_run_executor_connect_parameter_uses_edit_plan) {
    TEST_REQUIRE_FIXTURE("BBSamples/Collisions/Prevent Collision.cmo");
    char script_path[1024];
    const char *input_path = NMO_TEST_DATA_FILE("BBSamples/Collisions/Prevent Collision.cmo");
    char args[2048];
    cli_run_result_t result = {0};
    yyjson_doc *doc = NULL;
    yyjson_val *data = NULL;
    yyjson_val *operations = NULL;
    yyjson_val *changed_objects = NULL;
    yyjson_val *op = NULL;

    ASSERT_TRUE(build_repo_fixture_path(
        "tests/fixtures/lua/script_run_connect_parameter.lua",
        script_path,
        sizeof(script_path)));

    snprintf(args, sizeof(args),
             "-f json script run --dry-run \"%s\" \"%s\"",
             script_path,
             input_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);

    doc = yyjson_read(result.output, strlen(result.output), 0);
    free(result.output);
    ASSERT_NOT_NULL(doc);
    data = get_object_field(yyjson_doc_get_root(doc), "data");
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(get_bool_field(data, "ok"));
    ASSERT_TRUE(get_bool_field(data, "dry_run"));
    ASSERT_TRUE(yyjson_obj_get(data, "operation_count") == NULL);
    operations = get_array_field(data, "operations");
    ASSERT_NOT_NULL(operations);
    ASSERT_EQ(1u, yyjson_arr_size(operations));
    op = yyjson_arr_get(operations, 0);
    ASSERT_STR_EQ("connect_parameter", get_string_field(op, "op"));
    ASSERT_EQ(8u, get_uint_field(op, "primary_id"));
    changed_objects = get_array_field(data, "changed_objects");
    ASSERT_NOT_NULL(changed_objects);
    ASSERT_EQ(2u, yyjson_arr_size(changed_objects));
    ASSERT_TRUE(array_contains_object_id(changed_objects, 8u));
    ASSERT_TRUE(array_contains_object_id_with_role(
        changed_objects, 7u, "parameter_edge_source"));
    yyjson_doc_free(doc);
}

TEST(cli, script_run_executor_connect_parameter_to_handle_uses_edit_plan) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    char script_path[1024];
    const char *input_path = NMO_TEST_DATA_FILE("Ballance/base.cmo");
    char args[2048];
    cli_run_result_t result = {0};
    yyjson_doc *doc = NULL;
    yyjson_val *data = NULL;
    yyjson_val *operations = NULL;
    yyjson_val *op = NULL;

    ASSERT_TRUE(build_repo_fixture_path(
        "tests/fixtures/lua/script_run_connect_parameter_to_handle.lua",
        script_path,
        sizeof(script_path)));

    snprintf(args, sizeof(args),
             "-f json script run --dry-run \"%s\" \"%s\"",
             script_path,
             input_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);

    doc = yyjson_read(result.output, strlen(result.output), 0);
    free(result.output);
    ASSERT_NOT_NULL(doc);
    data = get_object_field(yyjson_doc_get_root(doc), "data");
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(get_bool_field(data, "ok"));
    ASSERT_TRUE(get_bool_field(data, "dry_run"));
    operations = get_array_field(data, "operations");
    ASSERT_NOT_NULL(operations);
    ASSERT_EQ(2u, yyjson_arr_size(operations));
    op = yyjson_arr_get(operations, 0);
    ASSERT_STR_EQ("add_node", get_string_field(op, "op"));
    op = yyjson_arr_get(operations, 1);
    ASSERT_STR_EQ("connect_parameter", get_string_field(op, "op"));
    ASSERT_TRUE(get_uint_field(op, "result_id") != 0u);
    yyjson_doc_free(doc);
}

TEST(cli, script_run_executor_disconnect_parameter_uses_edit_plan) {
    TEST_REQUIRE_FIXTURE("BBSamples/Collisions/Prevent Collision.cmo");
    char script_path[1024];
    const char *input_path = NMO_TEST_DATA_FILE("BBSamples/Collisions/Prevent Collision.cmo");
    char args[2048];
    cli_run_result_t result = {0};
    yyjson_doc *doc = NULL;
    yyjson_val *data = NULL;
    yyjson_val *operations = NULL;
    yyjson_val *changed_objects = NULL;
    yyjson_val *op = NULL;

    ASSERT_TRUE(build_repo_fixture_path(
        "tests/fixtures/lua/script_run_disconnect_parameter.lua",
        script_path,
        sizeof(script_path)));

    snprintf(args, sizeof(args),
             "-f json script run --dry-run \"%s\" \"%s\"",
             script_path,
             input_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);

    doc = yyjson_read(result.output, strlen(result.output), 0);
    free(result.output);
    ASSERT_NOT_NULL(doc);
    data = get_object_field(yyjson_doc_get_root(doc), "data");
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(get_bool_field(data, "ok"));
    ASSERT_TRUE(get_bool_field(data, "dry_run"));
    ASSERT_TRUE(yyjson_obj_get(data, "operation_count") == NULL);
    operations = get_array_field(data, "operations");
    ASSERT_NOT_NULL(operations);
    ASSERT_EQ(1u, yyjson_arr_size(operations));
    op = yyjson_arr_get(operations, 0);
    ASSERT_STR_EQ("disconnect_parameter", get_string_field(op, "op"));
    ASSERT_EQ(8u, get_uint_field(op, "primary_id"));
    changed_objects = get_array_field(data, "changed_objects");
    ASSERT_NOT_NULL(changed_objects);
    ASSERT_EQ(2u, yyjson_arr_size(changed_objects));
    ASSERT_TRUE(array_contains_object_id(changed_objects, 8u));
    ASSERT_TRUE(array_contains_object_id_with_role(
        changed_objects, 7u, "parameter_edge_source"));
    yyjson_doc_free(doc);
}

TEST(cli, script_run_executor_remove_parameter_uses_edit_plan) {
    TEST_REQUIRE_FIXTURE("BBSamples/Collisions/Prevent Collision.cmo");
    char script_path[1024];
    const char *input_path = NMO_TEST_DATA_FILE("BBSamples/Collisions/Prevent Collision.cmo");
    char args[2048];
    cli_run_result_t result = {0};
    yyjson_doc *doc = NULL;
    yyjson_val *data = NULL;
    yyjson_val *operations = NULL;
    yyjson_val *deleted_objects = NULL;
    yyjson_val *op = NULL;

    ASSERT_TRUE(build_repo_fixture_path(
        "tests/fixtures/lua/script_run_remove_parameter.lua",
        script_path,
        sizeof(script_path)));

    snprintf(args, sizeof(args),
             "-f json script run --dry-run \"%s\" \"%s\"",
             script_path,
             input_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);

    doc = yyjson_read(result.output, strlen(result.output), 0);
    free(result.output);
    ASSERT_NOT_NULL(doc);
    data = get_object_field(yyjson_doc_get_root(doc), "data");
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(get_bool_field(data, "ok"));
    ASSERT_TRUE(get_bool_field(data, "dry_run"));
    ASSERT_TRUE(yyjson_obj_get(data, "operation_count") == NULL);
    operations = get_array_field(data, "operations");
    ASSERT_NOT_NULL(operations);
    ASSERT_EQ(1u, yyjson_arr_size(operations));
    op = yyjson_arr_get(operations, 0);
    ASSERT_STR_EQ("remove_parameter", get_string_field(op, "op"));
    ASSERT_EQ(18u, get_uint_field(op, "primary_id"));
    deleted_objects = get_array_field(data, "deleted_objects");
    ASSERT_NOT_NULL(deleted_objects);
    ASSERT_EQ(1u, yyjson_arr_size(deleted_objects));
    ASSERT_EQ(18u, get_uint_field(yyjson_arr_get(deleted_objects, 0), "object_id"));
    yyjson_doc_free(doc);
}

TEST(cli, script_run_executor_rewire_operation_uses_edit_plan) {
    TEST_REQUIRE_FIXTURE("Nop.cmo");
    char script_path[1024];
    const char *input_path = NMO_TEST_DATA_FILE("Nop.cmo");
    char args[2048];
    cli_run_result_t result = {0};
    yyjson_doc *doc = NULL;
    yyjson_val *data = NULL;
    yyjson_val *operations = NULL;
    yyjson_val *changed_objects = NULL;
    yyjson_val *op = NULL;

    ASSERT_TRUE(build_repo_fixture_path(
        "tests/fixtures/lua/script_run_rewire_operation.lua",
        script_path,
        sizeof(script_path)));

    snprintf(args, sizeof(args),
             "-f json script run --dry-run \"%s\" \"%s\"",
             script_path,
             input_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);

    doc = yyjson_read(result.output, strlen(result.output), 0);
    free(result.output);
    ASSERT_NOT_NULL(doc);
    data = get_object_field(yyjson_doc_get_root(doc), "data");
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(get_bool_field(data, "ok"));
    ASSERT_TRUE(get_bool_field(data, "dry_run"));
    ASSERT_TRUE(yyjson_obj_get(data, "operation_count") == NULL);
    operations = get_array_field(data, "operations");
    ASSERT_NOT_NULL(operations);
    ASSERT_EQ(3u, yyjson_arr_size(operations));
    op = yyjson_arr_get(operations, 2);
    ASSERT_STR_EQ("rewire_operation", get_string_field(op, "op"));
    ASSERT_EQ(17u, get_uint_field(op, "primary_id"));
    changed_objects = get_array_field(data, "changed_objects");
    ASSERT_NOT_NULL(changed_objects);
    ASSERT_TRUE(array_contains_object_id(changed_objects, 17u));
    ASSERT_TRUE(array_contains_object_id_with_role(
        changed_objects, 16u, "operation_slot_parameter"));
    yyjson_doc_free(doc);
}

TEST(cli, script_run_executor_remove_operation_uses_edit_plan) {
    TEST_REQUIRE_FIXTURE("Nop.cmo");
    char script_path[1024];
    const char *input_path = NMO_TEST_DATA_FILE("Nop.cmo");
    char args[2048];
    cli_run_result_t result = {0};
    yyjson_doc *doc = NULL;
    yyjson_val *data = NULL;
    yyjson_val *operations = NULL;
    yyjson_val *deleted_objects = NULL;
    yyjson_val *op = NULL;

    ASSERT_TRUE(build_repo_fixture_path(
        "tests/fixtures/lua/script_run_remove_operation.lua",
        script_path,
        sizeof(script_path)));

    snprintf(args, sizeof(args),
             "-f json script run --dry-run \"%s\" \"%s\"",
             script_path,
             input_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);

    doc = yyjson_read(result.output, strlen(result.output), 0);
    free(result.output);
    ASSERT_NOT_NULL(doc);
    data = get_object_field(yyjson_doc_get_root(doc), "data");
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(get_bool_field(data, "ok"));
    ASSERT_TRUE(get_bool_field(data, "dry_run"));
    ASSERT_TRUE(yyjson_obj_get(data, "operation_count") == NULL);
    operations = get_array_field(data, "operations");
    ASSERT_NOT_NULL(operations);
    ASSERT_EQ(2u, yyjson_arr_size(operations));
    op = yyjson_arr_get(operations, 1);
    ASSERT_STR_EQ("remove_operation", get_string_field(op, "op"));
    ASSERT_EQ(16u, get_uint_field(op, "primary_id"));
    deleted_objects = get_array_field(data, "deleted_objects");
    ASSERT_NOT_NULL(deleted_objects);
    ASSERT_EQ(4u, yyjson_arr_size(deleted_objects));
    ASSERT_TRUE(array_contains_object_id(deleted_objects, 16u));
    ASSERT_TRUE(array_contains_object_id(deleted_objects, 17u));
    ASSERT_TRUE(array_contains_object_id(deleted_objects, 18u));
    ASSERT_TRUE(array_contains_object_id(deleted_objects, 19u));
    yyjson_doc_free(doc);
}

TEST(cli, script_run_reports_executor_operations) {
    TEST_REQUIRE_FIXTURE("BBSamples/Collisions/Prevent Collision.cmo");
    char script_path[1024];
    const char *input_path = NMO_TEST_DATA_FILE("BBSamples/Collisions/Prevent Collision.cmo");
    char args[2048];
    cli_run_result_t result = {0};
    yyjson_doc *doc = NULL;
    yyjson_val *data = NULL;
    yyjson_val *operations = NULL;

    ASSERT_TRUE(build_repo_fixture_path("tests/fixtures/lua/script_run_canonicalize_io.lua",
                                        script_path,
                                        sizeof(script_path)));

    snprintf(args, sizeof(args),
             "-f json script run --dry-run \"%s\" \"%s\"",
             script_path,
             input_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);

    doc = yyjson_read(result.output, strlen(result.output), 0);
    free(result.output);
    ASSERT_NOT_NULL(doc);
    data = get_object_field(yyjson_doc_get_root(doc), "data");
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(get_bool_field(data, "ok"));
    ASSERT_TRUE(yyjson_obj_get(data, "operation_count") == NULL);
    operations = get_array_field(data, "operations");
    ASSERT_NOT_NULL(operations);
    ASSERT_EQ(2u, yyjson_arr_size(operations));
    ASSERT_STR_EQ("remove_io", get_string_field(yyjson_arr_get(operations, 0), "op"));
    ASSERT_STR_EQ("interface_policy", get_string_field(yyjson_arr_get(operations, 1), "op"));
    yyjson_doc_free(doc);
}

TEST(cli, script_run_noop_emits_schema_v2_report) {
    TEST_REQUIRE_FIXTURE("BBSamples/Collisions/Prevent Collision.cmo");
    char script_path[1024];
    const char *input_path = NMO_TEST_DATA_FILE("BBSamples/Collisions/Prevent Collision.cmo");
    char args[2048];
    cli_run_result_t result = {0};
    yyjson_doc *doc = NULL;
    yyjson_val *data = NULL;
    yyjson_val *validation = NULL;

    ASSERT_TRUE(build_repo_fixture_path("tests/fixtures/lua/script_run_noop.lua",
                                        script_path,
                                        sizeof(script_path)));

    snprintf(args, sizeof(args),
             "-f json script run --dry-run \"%s\" \"%s\"",
             script_path,
             input_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);

    doc = yyjson_read(result.output, strlen(result.output), 0);
    free(result.output);
    ASSERT_NOT_NULL(doc);
    data = get_object_field(yyjson_doc_get_root(doc), "data");
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(get_bool_field(data, "ok"));
    ASSERT_TRUE(yyjson_obj_get(data, "operation_count") == NULL);
    ASSERT_NOT_NULL(get_array_field(data, "operations"));
    ASSERT_NOT_NULL(get_array_field(data, "changed_objects"));
    ASSERT_NOT_NULL(get_array_field(data, "created_objects"));
    ASSERT_NOT_NULL(get_array_field(data, "deleted_objects"));
    ASSERT_NOT_NULL(get_array_field(data, "semantic_risks"));
    validation = get_object_field(data, "validation");
    ASSERT_NOT_NULL(validation);
    ASSERT_TRUE(yyjson_obj_get(validation, "references") == NULL);
    ASSERT_EQ(NMO_OK, (nmo_status_t)get_uint_field(validation, "final_status"));
    yyjson_doc_free(doc);
}

TEST(cli, script_run_runtime_error_does_not_write_output)
{
    TEST_REQUIRE_FIXTURE("Nop.cmo");
    char script_path[1024];
    const char *input_path = NMO_TEST_DATA_FILE("Nop.cmo");
    const char *output_path = "test_cli_script_run_runtime_error_out.cmo";
    char args[2048];
    cli_run_result_t result = {0};

    ASSERT_TRUE(build_repo_fixture_path("tests/fixtures/lua/script_run_runtime_error.lua",
                                        script_path,
                                        sizeof(script_path)));
    remove_if_exists(output_path);

    snprintf(args, sizeof(args),
             "script run \"%s\" \"%s\" -o \"%s\"",
             script_path,
             input_path,
             output_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_NE(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "lua runtime acceptance failure");
    free(result.output);
    ASSERT_FALSE(file_exists(output_path));
}

TEST(cli, script_run_validation_failure_does_not_write_output)
{
    TEST_REQUIRE_FIXTURE("BBSamples/Collisions/Prevent Collision.cmo");
    char script_path[1024];
    const char *input_path = NMO_TEST_DATA_FILE("BBSamples/Collisions/Prevent Collision.cmo");
    const char *output_path = "test_cli_script_run_validation_error_out.cmo";
    char args[2048];
    cli_run_result_t result = {0};

    ASSERT_TRUE(build_repo_fixture_path(
        "tests/fixtures/lua/script_run_validation_failure.lua",
        script_path,
        sizeof(script_path)));
    remove_if_exists(output_path);

    snprintf(args, sizeof(args),
             "script run \"%s\" \"%s\" -o \"%s\"",
             script_path,
             input_path,
             output_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_NE(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "interface");
    free(result.output);
    ASSERT_FALSE(file_exists(output_path));
}

TEST(cli, script_analyze_runs_a_script_over_the_models_of_each_file)
{
    TEST_REQUIRE_FIXTURE("Ballance/Gameplay.nmo");
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    char script_path[1024];
    char args[4096];
    ASSERT_TRUE(build_repo_fixture_path("tests/fixtures/lua/script_analyze_models.lua",
                                        script_path, sizeof(script_path)));
    snprintf(args, sizeof(args), "script analyze \"%s\" \"%s\" \"%s\" -- one two", script_path,
             NMO_TEST_DATA_FILE("Ballance/Gameplay.nmo"),
             NMO_TEST_DATA_FILE("Ballance/base.cmo"));

    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "files\t2\tGameplay.nmo\tbase.cmo\n");
    ASSERT_STR_CONTAINS(result.output, "args\tone\ttwo\ttrue\n");
    ASSERT_STR_CONTAINS(result.output,
                        "send\tSend Message#495 in Gameplay_Ingame#3128 / Trafo Manager#877\t"
                        "BallNav deactivate\n");
    ASSERT_STR_CONTAINS(result.output, "scripts\tGameplay.nmo\ttrue\n");
    ASSERT_STR_CONTAINS(result.output, "scripts\tbase.cmo\ttrue\n");
    free(result.output);
}

TEST(cli, script_analyze_bundled_messages_join_the_files)
{
    TEST_REQUIRE_FIXTURE("Ballance/Gameplay.nmo");
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    TEST_REQUIRE_FIXTURE("Ballance/Sound.nmo");
    char args[4096];
    snprintf(args, sizeof(args),
             "script analyze messages \"%s\" \"%s\" \"%s\" -- \"ballnav activate\"",
             NMO_TEST_DATA_FILE("Ballance/Gameplay.nmo"),
             NMO_TEST_DATA_FILE("Ballance/base.cmo"),
             NMO_TEST_DATA_FILE("Ballance/Sound.nmo"));

    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "\"BallNav activate\"  6 sent, 2 received\n");
    /* base.cmo sends to the object Gameplay.nmo holds, by name */
    ASSERT_STR_CONTAINS(result.output,
                        "  send     Send Message#2294 in Event_handler#4692 / "
                        "Unpause Level#2364 (base.cmo) to \"All_Gameplay\"\n"
                        "             reaches   Wait Message#3074 in Gameplay_Ingame#3128 / "
                        "BallNav On/Off#3086 (Gameplay.nmo)\n");
    /* the same message sent to All_Sound reaches only Sound.nmo's receiver */
    ASSERT_STR_CONTAINS(result.output,
                        "  send     Send Message#845 in Gameplay_Ingame#3128 / "
                        "Trafo Manager#877 (Gameplay.nmo) to \"All_Sound\"\n"
                        "             reaches   Wait Message#574 in Sound_Manager#1229 "
                        "(Sound.nmo)\n");
    ASSERT_STR_CONTAINS(result.output,
                        "  receive  Wait Message#3074 in Gameplay_Ingame#3128 / "
                        "BallNav On/Off#3086 (Gameplay.nmo) on All_Gameplay#10713\n");
    ASSERT_TRUE(strstr(result.output, "\"BallNav deactivate\"") == NULL);
    free(result.output);
}

TEST(cli, script_analyze_bundled_analyses_run)
{
    TEST_REQUIRE_FIXTURE("Ballance/Gameplay.nmo");
    char args[4096];
    snprintf(args, sizeof(args), "script analyze summary \"%s\" -- gameplay_energy",
             NMO_TEST_DATA_FILE("Ballance/Gameplay.nmo"));
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "  Gameplay_Energy#4969 (on All_Gameplay#10713): ");
    ASSERT_STR_CONTAINS(result.output, "    writes       Energy#10709[Lifes], ");
    ASSERT_STR_CONTAINS(result.output, "    keys         Key Event(F3)\n");
    free(result.output);

    snprintf(args, sizeof(args), "script analyze arrays \"%s\" -- currentlevel",
             NMO_TEST_DATA_FILE("Ballance/Gameplay.nmo"));
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "\"CurrentLevel\"  CurrentLevel#10703\n");
    ASSERT_STR_CONTAINS(result.output, "  read   [Ball_Pos_Frame]         Get Cell#989 in "
                                       "Gameplay_Ingame#3128 / Set Init-Positions#1052\n");
    free(result.output);

    snprintf(args, sizeof(args), "script analyze interactions \"%s\" -- --dot",
             NMO_TEST_DATA_FILE("Ballance/Gameplay.nmo"));
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "digraph interactions {\n");
    ASSERT_STR_CONTAINS(result.output,
                        "  \"Gameplay_Ingame#3128\" -> \"Gameplay_Energy#4969\" [label=");
    free(result.output);
}

TEST(cli, script_analyze_reports_unknown_and_failing_scripts)
{
    TEST_REQUIRE_FIXTURE("Ballance/Gameplay.nmo");
    char script_path[1024];
    char args[4096];
    snprintf(args, sizeof(args), "script analyze no-such-analysis \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/Gameplay.nmo"));
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_ARG_ERROR, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "neither a Lua file nor a bundled analysis");
    free(result.output);

    ASSERT_TRUE(build_repo_fixture_path("tests/fixtures/lua/script_analyze_error.lua",
                                        script_path, sizeof(script_path)));
    snprintf(args, sizeof(args), "script analyze \"%s\" \"%s\"", script_path,
             NMO_TEST_DATA_FILE("Ballance/Gameplay.nmo"));
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_NE(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "script_analyze_error.lua:4: analysis failure over 1 file(s)");
    free(result.output);

    result = run_cli_capture("script analyze --list");
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "  interactions   ");
    free(result.output);
}

/* The four-step workflow on a real game file: a script finds its targets in
 * the file's model by name, emits a patch, the patch replays and validates. */
TEST(cli, script_run_ballance_model_splice_emits_replayable_patch) {
    TEST_REQUIRE_FIXTURE("Ballance/Gameplay.nmo");
    const char *input_path = NMO_TEST_DATA_FILE("Ballance/Gameplay.nmo");
    const char *output_path = "test_cli_script_run_ball_off_penalty.nmo";
    const char *patch_path = "test_cli_script_run_ball_off_penalty.json";
    char script_path[1024];
    char args[4096];
    cli_run_result_t result = {0};

    remove_if_exists(output_path);
    remove_if_exists(patch_path);
    ASSERT_TRUE(build_repo_fixture_path(
        "tests/fixtures/lua/script_run_ballance_ball_off_penalty.lua",
        script_path, sizeof(script_path)));

    /* --emit-patch needs -o: the patch's output file. */
    snprintf(args, sizeof(args), "script run --dry-run --emit-patch \"%s\" \"%s\" \"%s\"",
             patch_path, script_path, input_path);
    result = run_cli_capture(args);
    free(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_ARG_ERROR, result.exit_code);
    ASSERT_FALSE(file_exists(patch_path));

    snprintf(args, sizeof(args),
             "-f json script run --dry-run --emit-patch \"%s\" \"%s\" \"%s\" -o \"%s\"",
             patch_path, script_path, input_path, output_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    yyjson_doc *doc = yyjson_read(result.output, strlen(result.output), 0);
    free(result.output);
    ASSERT_NOT_NULL(doc);
    yyjson_val *data = get_object_field(yyjson_doc_get_root(doc), "data");
    ASSERT_TRUE(get_bool_field(data, "ok"));
    ASSERT_TRUE(get_bool_field(data, "dry_run"));
    ASSERT_EQ(18u, yyjson_arr_size(get_array_field(data, "operations")));
    yyjson_doc_free(doc);
    ASSERT_FALSE(file_exists(output_path));

    /* The patch: ids only for objects of the input file, handles for new ones. */
    doc = yyjson_read_file(patch_path, 0, NULL, NULL);
    ASSERT_NOT_NULL(doc);
    yyjson_val *manifest = yyjson_doc_get_root(doc);
    ASSERT_EQ(2u, (uint32_t)get_uint_field(manifest, "version"));
    ASSERT_STR_EQ(input_path, get_string_field(manifest, "input"));
    ASSERT_STR_EQ(output_path, get_string_field(manifest, "output"));
    yyjson_val *operations = get_array_field(manifest, "operations");
    ASSERT_EQ(18u, yyjson_arr_size(operations));
    yyjson_val *op = yyjson_arr_get(operations, 0);
    ASSERT_STR_EQ("add_node", get_string_field(op, "op"));
    ASSERT_STR_EQ("Ball Off Penalty Get Points", get_string_field(op, "name"));
    op = yyjson_arr_get(operations, 10);
    ASSERT_STR_EQ("add_operation", get_string_field(op, "op"));
    ASSERT_EQ(1u, (uint32_t)get_uint_field(op, "in1_operation"));
    ASSERT_STR_EQ("output_param:Cell Value", get_string_field(op, "in1_handle"));
    op = yyjson_arr_get(operations, 11);
    ASSERT_STR_EQ("connect_parameter", get_string_field(op, "op"));
    ASSERT_EQ(11u, (uint32_t)get_uint_field(op, "source_operation"));
    ASSERT_STR_EQ("out", get_string_field(op, "source_handle"));
    yyjson_doc_free(doc);

    /* patch diff names what each step touches */
    snprintf(args, sizeof(args), "patch diff \"%s\"", patch_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output,
                        "  1  add Get Cell \"Ball Off Penalty Get Points\" to Gameplay_Energy#4969\n");
    ASSERT_STR_CONTAINS(result.output,
                        " 11  add Subtraction(Ball Off Penalty Get Points[1].Cell Value, "
                        "Ball Off Penalty[9]) to Gameplay_Energy#4969\n");
    ASSERT_STR_CONTAINS(result.output,
                        " 12  connect Subtraction[11].out -> Ball Off Penalty Set Points[2].Value\n");
    ASSERT_STR_CONTAINS(result.output, " 13  unlink Delayer#4490.Out -> sub Life#4332.In 0\n");
    free(result.output);

    snprintf(args, sizeof(args), "patch apply \"%s\"", patch_path);
    result = run_cli_capture(args);
    free(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_TRUE(file_exists(output_path));
    assert_validate_ok(output_path);

    /* Gameplay_Energy now runs Delayer -> Get -> Subtraction -> Set -> sub Life. */
    snprintf(args, sizeof(args), "script view 4969 \"%s\"", output_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "Out -> Ball Off Penalty Get Points#");
    ASSERT_STR_CONTAINS(result.output,
                        "Subtraction(Ball Off Penalty Get Points#");
    ASSERT_STR_CONTAINS(result.output, "Value <- Subtraction#");
    ASSERT_STR_CONTAINS(result.output, "Found -> sub Life#4332.In 0");
    free(result.output);

    /* Run again on the patched file, the script finds no link to splice. */
    snprintf(args, sizeof(args), "script run --dry-run \"%s\" \"%s\"",
             script_path, output_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_TRUE(result.exit_code != NMO_CLI_EXIT_SUCCESS);
    ASSERT_STR_CONTAINS(result.output, "the Delayer does not start sub Life");
    free(result.output);

    remove_if_exists(output_path);
    remove_if_exists(patch_path);
}

/* The same mod on the edit API: names, no ids, GUIDs or handle strings. */
TEST(cli, script_run_edit_api_splices_by_name) {
    TEST_REQUIRE_FIXTURE("Ballance/Gameplay.nmo");
    const char *input_path = NMO_TEST_DATA_FILE("Ballance/Gameplay.nmo");
    const char *output_path = "test_cli_script_run_edit_api.nmo";
    const char *patch_path = "test_cli_script_run_edit_api.json";
    char script_path[1024];
    char args[4096];
    cli_run_result_t result = {0};

    remove_if_exists(output_path);
    remove_if_exists(patch_path);
    ASSERT_TRUE(build_repo_fixture_path(
        "tests/fixtures/lua/script_run_ballance_edit_ball_off_penalty.lua",
        script_path, sizeof(script_path)));
    snprintf(args, sizeof(args),
             "script run --dry-run --emit-patch \"%s\" \"%s\" \"%s\" -o \"%s\"",
             patch_path, script_path, input_path, output_path);
    result = run_cli_capture(args);
    free(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);

    snprintf(args, sizeof(args), "patch diff \"%s\"", patch_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, ": 18 operation(s)\n");
    ASSERT_STR_CONTAINS(result.output,
                        "  2  connect Gameplay_Energy#4969.Target (Array) -> "
                        "Ball Off Penalty Get Points[1].target\n");
    ASSERT_STR_CONTAINS(result.output, "  6  set Ball Off Penalty[5] = 200\n");
    ASSERT_STR_CONTAINS(result.output,
                        "  7  add Subtraction(Ball Off Penalty Get Points[1].Cell Value, "
                        "Ball Off Penalty[5]) to Gameplay_Energy#4969\n");
    ASSERT_STR_CONTAINS(result.output,
                        " 12  connect Subtraction[7].out -> Ball Off Penalty Set Points[8].Value\n");
    ASSERT_STR_CONTAINS(result.output, " 13  unlink Delayer#4490.Out -> sub Life#4332.In 0\n");
    ASSERT_STR_CONTAINS(result.output,
                        " 14  link Delayer#4490.Out -> Ball Off Penalty Get Points[1].In\n");
    ASSERT_STR_CONTAINS(result.output,
                        " 18  link Ball Off Penalty Set Points[8].Not Found -> sub Life#4332.In 0\n");
    free(result.output);

    snprintf(args, sizeof(args), "patch apply \"%s\"", patch_path);
    result = run_cli_capture(args);
    free(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    assert_validate_ok(output_path);

    /* The new blocks' values are locals of the graph, as Virtools Dev keeps them */
    snprintf(args, sizeof(args), "script view 4969 \"%s\"", output_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_STR_CONTAINS(result.output, "Row Index <- Gameplay_Energy#4969.Row Index (local = 0)");
    ASSERT_STR_CONTAINS(result.output, "Value <- Subtraction#");
    ASSERT_TRUE(strstr(result.output, "(external") == NULL);
    free(result.output);

    /* The diff by names lists what the mod changed, and nothing for a file against itself */
    snprintf(args, sizeof(args), "script analyze diff \"%s\" \"%s\"", input_path, output_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output,
                        "  - link Gameplay_Energy/Delayer.out.Out -> Gameplay_Energy/sub Life.in.In 0\n");
    ASSERT_STR_CONTAINS(result.output,
                        "  + node Gameplay_Energy/Ball Off Penalty Get Points (Get Cell)\n");
    ASSERT_STR_CONTAINS(result.output,
                        "  + Gameplay_Energy/Ball Off Penalty Get Points.pin:Row Index <- "
                        "Gameplay_Energy.local:Row Index(2)\n");
    ASSERT_TRUE(strstr(result.output, "  ~ ") == NULL);
    ASSERT_STR_CONTAINS(result.output, "21 change(s) in 1 script(s)\n");
    free(result.output);
    snprintf(args, sizeof(args), "script analyze diff \"%s\" \"%s\"", input_path, input_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_STR_CONTAINS(result.output, "0 change(s) in 0 script(s)\n");
    free(result.output);

    /* Anchors: the patch names Delayer#4490's link; given the patched file,
       where that id is another link, it stops instead of editing */
    yyjson_doc *read = yyjson_read_file(patch_path, 0, NULL, NULL);
    ASSERT_NOT_NULL(read);
    ASSERT_TRUE(yyjson_arr_size(yyjson_obj_get(yyjson_doc_get_root(read), "anchors")) > 0u);
    yyjson_mut_doc *other = yyjson_doc_mut_copy(read, NULL);
    yyjson_doc_free(read);
    yyjson_mut_val *root = yyjson_mut_doc_get_root(other);
    yyjson_mut_obj_put(root, yyjson_mut_str(other, "input"), yyjson_mut_str(other, output_path));
    yyjson_mut_obj_put(root, yyjson_mut_str(other, "output"),
                       yyjson_mut_str(other, "test_cli_script_run_edit_api_again.nmo"));
    ASSERT_TRUE(yyjson_mut_write_file(patch_path, other, 0, NULL, NULL));
    yyjson_mut_doc_free(other);
    snprintf(args, sizeof(args), "patch apply \"%s\"", patch_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_ARG_ERROR, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "the patch was made for another file");
    ASSERT_STR_CONTAINS(result.output,
                        "expected Gameplay_Energy/Delayer.out.Out -> Gameplay_Energy/sub Life.in.In 0");
    free(result.output);
    ASSERT_FALSE(file_exists("test_cli_script_run_edit_api_again.nmo"));

    remove_if_exists(output_path);
    remove_if_exists(patch_path);
}

/* splice, insert_after, bypass and guard as patch steps; bad names fail at the script's line. */
TEST(cli, script_run_edit_api_verbs) {
    TEST_REQUIRE_FIXTURE("Ballance/Gameplay.nmo");
    const char *input_path = NMO_TEST_DATA_FILE("Ballance/Gameplay.nmo");
    const char *patch_path = "test_cli_script_run_edit_verbs.json";
    static const struct {
        const char *verb;
        const char *lines[4];
    } cases[] = {
        {"bypass", {"  1  link Wait Message#4514.Out -> sub Life#4332.In 0\n",
                    "  2  remove Delayer#4490 from Gameplay_Energy#4969\n"}},
        {"guard", {"  3  add Binary Switch \"Guard\" to Gameplay_Energy#4969\n",
                   "  4  connect Penalty On[1] -> Guard[3].Condition\n",
                   "  6  link Delayer#4490.Out -> Guard[3].In\n",
                   "  7  link Guard[3].True -> sub Life#4332.In 0\n"}},
        {"insert", {"  2  unlink Delayer#4490.Out -> sub Life#4332.In 0\n",
                    "  3  link Delayer#4490.Out -> After Delay[1].In\n",
                    "  4  link After Delay[1].Out -> sub Life#4332.In 0\n"}},
    };
    char script_path[1024];
    char args[4096];
    cli_run_result_t result = {0};

    ASSERT_TRUE(build_repo_fixture_path("tests/fixtures/lua/script_run_ballance_edit_verbs.lua",
                                        script_path, sizeof(script_path)));
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        remove_if_exists(patch_path);
        snprintf(args, sizeof(args),
                 "script run --dry-run --emit-patch \"%s\" \"%s\" \"%s\" -o unused.nmo -- %s",
                 patch_path, script_path, input_path, cases[i].verb);
        result = run_cli_capture(args);
        free(result.output);
        ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
        snprintf(args, sizeof(args), "patch diff \"%s\"", patch_path);
        result = run_cli_capture(args);
        ASSERT_NOT_NULL(result.output);
        ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
        for (size_t j = 0; j < 4 && cases[i].lines[j] != NULL; j++) {
            ASSERT_STR_CONTAINS(result.output, cases[i].lines[j]);
        }
        free(result.output);
    }
    remove_if_exists(patch_path);

    snprintf(args, sizeof(args), "script run --dry-run \"%s\" \"%s\" -- badpin",
             script_path, input_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_TRUE(result.exit_code != NMO_CLI_EXIT_SUCCESS);
    ASSERT_STR_CONTAINS(result.output, "script_run_ballance_edit_verbs.lua:15: Get Cell[1] has no "
                                       "input parameter Row (it has: Row Index, Column Index)");
    free(result.output);
}

/* lint: the original files' few leftovers; an edit's unused local is flagged */
TEST(cli, script_analyze_lint_flags_edit_leftovers) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    TEST_REQUIRE_FIXTURE("Ballance/Gameplay.nmo");
    const char *input_path = NMO_TEST_DATA_FILE("Ballance/Gameplay.nmo");
    const char *output_path = "test_cli_script_run_lint.nmo";
    const char *script = "test_cli_script_run_lint.lua";
    char args[4096];
    cli_run_result_t result = {0};

    snprintf(args, sizeof(args), "script analyze lint \"%s\"", NMO_TEST_DATA_FILE("Ballance/base.cmo"));
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output,
                        "Event_handler/Show Cursor(2).Message is a local nothing reads or writes");
    ASSERT_STR_CONTAINS(result.output, "8 finding(s)");
    free(result.output);

    FILE *file = fopen(script, "wb");
    ASSERT_NOT_NULL(file);
    fputs("local e = require('nmo._executor').edit()\n"
          "local energy = e.model:find{ kind = 'Script', name = 'Gameplay_Energy' }[1]\n"
          "e:param(energy, 'Integer', 'Forgotten', 1)\n", file);
    fclose(file);
    remove_if_exists(output_path);
    snprintf(args, sizeof(args), "script run \"%s\" \"%s\" -o \"%s\"", script, input_path, output_path);
    result = run_cli_capture(args);
    free(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    snprintf(args, sizeof(args), "script analyze lint \"%s\"", output_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_STR_CONTAINS(result.output, "Gameplay_Energy.Forgotten is a local nothing reads or writes");
    ASSERT_STR_CONTAINS(result.output, "1 finding(s)");
    free(result.output);
    remove_if_exists(output_path);
    remove(script);
}

/* e:commit() runs a pass; the next finds what it made by name. The patch of
 * both passes replays to the same file, and anchors only name the input's objects. */
TEST(cli, script_run_edit_api_two_passes) {
    TEST_REQUIRE_FIXTURE("Ballance/Gameplay.nmo");
    const char *input_path = NMO_TEST_DATA_FILE("Ballance/Gameplay.nmo");
    const char *output_path = "test_cli_script_run_two_passes.nmo";
    const char *replay_path = "test_cli_script_run_two_passes_replay.nmo";
    const char *patch_path = "test_cli_script_run_two_passes.json";
    char script_path[1024];
    char args[4096];
    cli_run_result_t result = {0};

    remove_if_exists(output_path);
    remove_if_exists(replay_path);
    ASSERT_TRUE(build_repo_fixture_path("tests/fixtures/lua/script_run_ballance_edit_two_passes.lua",
                                        script_path, sizeof(script_path)));
    snprintf(args, sizeof(args), "-f json script run --emit-patch \"%s\" \"%s\" \"%s\" -o \"%s\"",
             patch_path, script_path, input_path, output_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    yyjson_doc *doc = yyjson_read(result.output, strlen(result.output), 0);
    free(result.output);
    ASSERT_NOT_NULL(doc);
    /* both passes' steps are in the run's report (Get Cell, given no target, drops its
       Target input: it acts on its script's owner) */
    ASSERT_EQ(7u, yyjson_arr_size(get_array_field(get_object_field(yyjson_doc_get_root(doc), "data"),
                                                  "operations")));
    yyjson_doc_free(doc);

    snprintf(args, sizeof(args), "patch diff \"%s\"", patch_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_STR_CONTAINS(result.output, "  5  link Delayer#4490.Out -> Pass One[1].In\n");
    ASSERT_STR_CONTAINS(result.output, "  7  link Pass One[1].Not Found -> sub Life#4332.In 0\n");
    free(result.output);

    yyjson_doc *read = yyjson_read_file(patch_path, 0, NULL, NULL);
    ASSERT_NOT_NULL(read);
    yyjson_mut_doc *copy = yyjson_doc_mut_copy(read, NULL);
    yyjson_val *anchor;
    size_t index, max;
    yyjson_arr_foreach(yyjson_obj_get(yyjson_doc_get_root(read), "anchors"), index, max, anchor) {
        ASSERT_TRUE(yyjson_get_uint(yyjson_obj_get(anchor, "id")) < 10714u);
    }
    yyjson_doc_free(read);
    yyjson_mut_obj_put(yyjson_mut_doc_get_root(copy), yyjson_mut_str(copy, "output"),
                       yyjson_mut_str(copy, replay_path));
    ASSERT_TRUE(yyjson_mut_write_file(patch_path, copy, 0, NULL, NULL));
    yyjson_mut_doc_free(copy);
    snprintf(args, sizeof(args), "patch apply \"%s\"", patch_path);
    result = run_cli_capture(args);
    free(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    snprintf(args, sizeof(args), "script analyze diff \"%s\" \"%s\"", output_path, replay_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_STR_CONTAINS(result.output, "0 change(s) in 0 script(s)");
    free(result.output);

    snprintf(args, sizeof(args), "script run --dry-run \"%s\" \"%s\" -- stale", script_path, input_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_TRUE(result.exit_code != NMO_CLI_EXIT_SUCCESS);
    ASSERT_STR_CONTAINS(result.output, "Pass One[1] was made before e:commit(); find it in the "
                                       "edit's model now");
    free(result.output);
    remove_if_exists(output_path);
    remove_if_exists(replay_path);
    remove_if_exists(patch_path);
}

/* e:copy() copies blocks faithfully: types the original gave open inputs,
 * values, settings, sources and links; the copy lints clean and replays. */
TEST(cli, script_run_edit_api_copies_blocks) {
    TEST_REQUIRE_FIXTURE("Ballance/Gameplay.nmo");
    const char *input_path = NMO_TEST_DATA_FILE("Ballance/Gameplay.nmo");
    const char *output_path = "test_cli_script_run_copy.nmo";
    const char *patch_path = "test_cli_script_run_copy.json";
    char script_path[1024];
    char check_path[1024];
    char args[4096];
    cli_run_result_t result = {0};

    remove_if_exists(output_path);
    ASSERT_TRUE(build_repo_fixture_path("tests/fixtures/lua/script_run_ballance_edit_copy.lua",
                                        script_path, sizeof(script_path)));
    ASSERT_TRUE(build_repo_fixture_path("tests/fixtures/lua/script_analyze_check_copy.lua",
                                        check_path, sizeof(check_path)));
    snprintf(args, sizeof(args), "script run --emit-patch \"%s\" \"%s\" \"%s\" -o \"%s\"",
             patch_path, script_path, input_path, output_path);
    result = run_cli_capture(args);
    free(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    assert_validate_ok(output_path);

    snprintf(args, sizeof(args), "script analyze \"%s\" \"%s\"", check_path, output_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_STR_CONTAINS(result.output, "checked\t9\tproblems\t0");
    free(result.output);
    snprintf(args, sizeof(args), "script analyze lint \"%s\"", output_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_STR_CONTAINS(result.output, "0 finding(s)");
    free(result.output);

    snprintf(args, sizeof(args), "patch diff \"%s\"", patch_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_STR_CONTAINS(result.output, "retype Op Copy[1].p1 to int\n");
    /* values are copied as stored, into locals of their own */
    ASSERT_STR_CONTAINS(result.output, " = the value of ");
    ASSERT_TRUE(strstr(result.output, "disconnect ") == NULL);
    free(result.output);
    remove_if_exists(output_path);
    remove_if_exists(patch_path);
}

/* e:copy() copies a graph as deep as it goes: the copy describes as its
 * original does, saves valid, and its patch (add_graph, steps naming the
 * graphs earlier steps made, copied values) replays to the same file. */
TEST(cli, script_run_edit_api_copies_graphs) {
    TEST_REQUIRE_FIXTURE("Ballance/Gameplay.nmo");
    const char *input_path = NMO_TEST_DATA_FILE("Ballance/Gameplay.nmo");
    const char *output_path = "test_cli_script_run_copy_graph.nmo";
    const char *patch_path = "test_cli_script_run_copy_graph.json";
    const char *replay_path = "test_cli_script_run_copy_graph_replay.nmo";
    char script_path[1024];
    char check_path[1024];
    char args[4096];
    cli_run_result_t result = {0};

    remove_if_exists(output_path);
    remove_if_exists(replay_path);
    ASSERT_TRUE(build_repo_fixture_path("tests/fixtures/lua/script_run_ballance_edit_copy_graph.lua",
                                        script_path, sizeof(script_path)));
    ASSERT_TRUE(build_repo_fixture_path("tests/fixtures/lua/script_analyze_check_graph_copy.lua",
                                        check_path, sizeof(check_path)));
    snprintf(args, sizeof(args), "script run --emit-patch \"%s\" \"%s\" \"%s\" -o \"%s\"",
             patch_path, script_path, input_path, output_path);
    result = run_cli_capture(args);
    free(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    assert_validate_ok(output_path);

    snprintf(args, sizeof(args), "script analyze \"%s\" \"%s\" -- \"Deactivate Ball\"", check_path,
             output_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "Deactivate Ball: 232 line(s)\n0 difference(s)");
    free(result.output);

    snprintf(args, sizeof(args), "patch diff \"%s\"", patch_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "  1  add graph \"Deactivate Ball Copy\" to BallManager#");
    ASSERT_STR_CONTAINS(result.output, "add graph \"reset Ballpieces\" to Deactivate Ball Copy[1]\n");
    ASSERT_STR_CONTAINS(result.output, " = the value of ");
    ASSERT_STR_CONTAINS(result.output, " the attributes of ");
    ASSERT_STR_CONTAINS(result.output,
                        "give Deactivate Ball Copy[1] the editor layout of Deactivate Ball#2509\n");
    free(result.output);

    /* the copy of the graph inside has its original's layout, naming the copy's objects */
    snprintf(args, sizeof(args), "behavior interface show 2417 \"%s\"", output_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "pos: (1700.0, 440.0)");
    char *original_layout = result.output;
    {
        FILE *probe = fopen("test_cli_script_run_copy_graph_id.lua", "wb");
        ASSERT_NOT_NULL(probe);
        fputs("for _, n in ipairs(model:find{ name = 'reset Ballpieces' }) do\n"
              "  if n.parent.name == 'Deactivate Ball Copy' then print('copy=' .. n.id) end\n"
              "end\n", probe);
        fclose(probe);
    }
    snprintf(args, sizeof(args), "script analyze test_cli_script_run_copy_graph_id.lua \"%s\"",
             output_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    const char *copy_id = strstr(result.output, "copy=");
    ASSERT_NOT_NULL(copy_id);
    snprintf(args, sizeof(args), "behavior interface show %ld \"%s\"", strtol(copy_id + 5, NULL, 10),
             output_path);
    free(result.output);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "pos: (1700.0, 440.0)");
    ASSERT_STR_CONTAINS(result.output, "Sub-behaviors (4)");
    ASSERT_STR_CONTAINS(original_layout, "Sub-behaviors (4)");
    free(original_layout);
    free(result.output);
    remove("test_cli_script_run_copy_graph_id.lua");

    /* the patch replays: the same file, by names ("Überblendung" in the
       system code page, as saved: bytes JSON keeps as they are) */
    yyjson_doc *read =
        yyjson_read_file(patch_path, YYJSON_READ_ALLOW_INVALID_UNICODE, NULL, NULL);
    ASSERT_NOT_NULL(read);
    yyjson_mut_doc *doc = yyjson_doc_mut_copy(read, NULL);
    yyjson_doc_free(read);
    yyjson_mut_obj_put(yyjson_mut_doc_get_root(doc), yyjson_mut_str(doc, "output"),
                       yyjson_mut_str(doc, replay_path));
    ASSERT_TRUE(yyjson_mut_write_file(patch_path, doc, YYJSON_WRITE_ALLOW_INVALID_UNICODE, NULL,
                                      NULL));
    yyjson_mut_doc_free(doc);
    snprintf(args, sizeof(args), "patch apply \"%s\"", patch_path);
    result = run_cli_capture(args);
    free(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    snprintf(args, sizeof(args), "script analyze diff \"%s\" \"%s\"", output_path, replay_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_STR_CONTAINS(result.output, "0 change(s) in 0 script(s)\n");
    free(result.output);

    remove_if_exists(output_path);
    remove_if_exists(replay_path);
    remove_if_exists(patch_path);
}

/* Each "+ " line of a check_graph_copy report: what the copy lacks next to its
 * original, all of it what the file it went to does not have (an input
 * reading nothing, a value naming no object, an output writing nothing) */
static void assert_copy_lacks_only_absent(const char *report)
{
    for (const char *line = strstr(report, "\n+ "); line != NULL; line = strstr(line + 1, "\n+ ")) {
        const char *end = strchr(line + 1, '\n');
        size_t length = end != NULL ? (size_t)(end - line) : strlen(line);
        char text[512];
        snprintf(text, sizeof(text), "%.*s", (int)(length < sizeof(text) ? length : sizeof(text) - 1),
                 line);
        ASSERT_TRUE(strstr(text, "<- none") != NULL || strstr(text, "= (null)") != NULL ||
                    strstr(text, "writes()") != NULL);
    }
}

/* e:copy() copies a graph of another file (exec.open()): into a file that has
 * what it reads and names (another Gameplay.nmo) the copy describes as its
 * original does; into Menu.nmo, what Menu.nmo lacks is left out with a
 * warning. The copy saves valid, has its original's editor layout, its patch
 * replays on the target alone, and a file libnmo saved is copied from too. */
TEST(cli, script_run_edit_api_copies_graphs_across_files) {
    TEST_REQUIRE_FIXTURE("Ballance/Gameplay.nmo");
    TEST_REQUIRE_FIXTURE("Ballance/Menu.nmo");
    const char *gameplay = NMO_TEST_DATA_FILE("Ballance/Gameplay.nmo");
    const char *menu = NMO_TEST_DATA_FILE("Ballance/Menu.nmo");
    const char *same_path = "test_cli_script_run_cross_gameplay.nmo";
    const char *output_path = "test_cli_script_run_cross_menu.nmo";
    const char *patch_path = "test_cli_script_run_cross_menu.json";
    const char *replay_path = "test_cli_script_run_cross_menu_replay.nmo";
    const char *again_path = "test_cli_script_run_cross_menu_again.nmo";
    char script_path[1024];
    char check_path[1024];
    char mixed_path[1024];
    char args[4096];
    cli_run_result_t result = {0};

    remove_if_exists(same_path);
    remove_if_exists(output_path);
    remove_if_exists(replay_path);
    remove_if_exists(again_path);
    ASSERT_TRUE(build_repo_fixture_path("tests/fixtures/lua/script_run_ballance_edit_copy_across_files.lua",
                                        script_path, sizeof(script_path)));
    ASSERT_TRUE(build_repo_fixture_path("tests/fixtures/lua/script_analyze_check_graph_copy.lua",
                                        check_path, sizeof(check_path)));
    ASSERT_TRUE(build_repo_fixture_path("tests/fixtures/lua/script_run_edit_copy_mixed_files.lua",
                                        mixed_path, sizeof(mixed_path)));

    /* into a file with everything it reads: the copy is its original */
    snprintf(args, sizeof(args), "script run \"%s\" \"%s\" -o \"%s\" -- \"%s\" \"Deactivate Ball\"",
             script_path, gameplay, same_path, gameplay);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "0 warning(s)");
    free(result.output);
    assert_validate_ok(same_path);
    snprintf(args, sizeof(args), "script analyze \"%s\" \"%s\" -- \"Deactivate Ball\"", check_path,
             same_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "Deactivate Ball: 232 line(s)\n0 difference(s)");
    free(result.output);

    /* into Menu.nmo: what it lacks is left out, with a warning each */
    snprintf(args, sizeof(args),
             "script run --emit-patch \"%s\" \"%s\" \"%s\" -o \"%s\" -- \"%s\" \"Deactivate Ball\" "
             "Menu_Init",
             patch_path, script_path, menu, output_path, gameplay);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output,
                        "warning: Set Cell#2446.Value: Gameplay_Ingame.local:ActLifes is not in "
                        "Menu.nmo; left unconnected");
    ASSERT_STR_CONTAINS(result.output, "IngameParameter#10706 is not in Menu.nmo; it holds none");
    ASSERT_STR_CONTAINS(result.output, "21 warning(s)");
    free(result.output);
    assert_validate_ok(output_path);
    snprintf(args, sizeof(args), "script analyze \"%s\" \"%s\" \"%s\" -- \"Deactivate Ball\"",
             check_path, gameplay, output_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "Deactivate Ball: 232 line(s)\n42 difference(s)");
    assert_copy_lacks_only_absent(result.output);
    free(result.output);

    /* the steps carry what they copy: a curve as a sub-chunk, attributes, layouts */
    snprintf(args, sizeof(args), "patch diff \"%s\"", patch_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, " = a sub-chunk of ");
    ASSERT_STR_CONTAINS(result.output, " flags 0x8008, priority ");
    ASSERT_STR_CONTAINS(result.output,
                        "give Deactivate Ball Copy[1] the editor layout of its original (309 objects)");
    ASSERT_TRUE(strstr(result.output, "the value of") == NULL);
    free(result.output);

    /* the copy of the graph inside has its original's layout */
    snprintf(args, sizeof(args), "behavior interface show 2417 \"%s\"", gameplay);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_STR_CONTAINS(result.output, "pos: (1700.0, 440.0)");
    ASSERT_STR_CONTAINS(result.output, "Sub-behaviors (4)");
    free(result.output);
    {
        FILE *probe = fopen("test_cli_script_run_cross_id.lua", "wb");
        ASSERT_NOT_NULL(probe);
        fputs("for _, n in ipairs(model:find{ name = 'reset Ballpieces' }) do\n"
              "  if n.parent.name == 'Deactivate Ball Copy' then print('copy=' .. n.id) end\n"
              "end\n", probe);
        fclose(probe);
    }
    snprintf(args, sizeof(args), "script analyze test_cli_script_run_cross_id.lua \"%s\"",
             output_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    const char *copy_id = strstr(result.output, "copy=");
    ASSERT_NOT_NULL(copy_id);
    snprintf(args, sizeof(args), "behavior interface show %ld \"%s\"", strtol(copy_id + 5, NULL, 10),
             output_path);
    free(result.output);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "pos: (1700.0, 440.0)");
    ASSERT_STR_CONTAINS(result.output, "Sub-behaviors (4)");
    free(result.output);
    remove("test_cli_script_run_cross_id.lua");

    /* the patch replays on Menu.nmo alone */
    yyjson_doc *read =
        yyjson_read_file(patch_path, YYJSON_READ_ALLOW_INVALID_UNICODE, NULL, NULL);
    ASSERT_NOT_NULL(read);
    yyjson_mut_doc *doc = yyjson_doc_mut_copy(read, NULL);
    yyjson_doc_free(read);
    yyjson_mut_obj_put(yyjson_mut_doc_get_root(doc), yyjson_mut_str(doc, "output"),
                       yyjson_mut_str(doc, replay_path));
    ASSERT_TRUE(yyjson_mut_write_file(patch_path, doc, YYJSON_WRITE_ALLOW_INVALID_UNICODE, NULL,
                                      NULL));
    yyjson_mut_doc_free(doc);
    snprintf(args, sizeof(args), "patch apply \"%s\"", patch_path);
    result = run_cli_capture(args);
    free(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    snprintf(args, sizeof(args), "script analyze diff \"%s\" \"%s\"", output_path, replay_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_STR_CONTAINS(result.output, "0 change(s) in 0 script(s)\n");
    free(result.output);

    /* a file libnmo saved (its layouts without an id table) is copied from too */
    snprintf(args, sizeof(args),
             "script run \"%s\" \"%s\" -o \"%s\" -- \"%s\" \"Deactivate Ball Copy\" Menu_Init",
             script_path, menu, again_path, output_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    free(result.output);
    assert_validate_ok(again_path);

    /* an item of the other file where one of this file is meant is refused */
    snprintf(args, sizeof(args), "script run --dry-run \"%s\" \"%s\" -- \"%s\" Menu_Init",
             mixed_path, menu, gameplay);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_NE(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "is of another file (Gameplay.nmo), not of the file edited");
    free(result.output);

    remove_if_exists(same_path);
    remove_if_exists(output_path);
    remove_if_exists(replay_path);
    remove_if_exists(again_path);
    remove_if_exists(patch_path);
}

/* e:replace() puts copies in place of their originals: replacing every graph
 * of every script of Gameplay.nmo by its copy gives a file the diff by names
 * finds unchanged (shared inputs, "This" locals and node order included). */
TEST(cli, script_run_edit_api_replaces_graphs) {
    TEST_REQUIRE_FIXTURE("Ballance/Gameplay.nmo");
    const char *input_path = NMO_TEST_DATA_FILE("Ballance/Gameplay.nmo");
    const char *output_path = "test_cli_script_run_replace.nmo";
    char script_path[1024];
    char args[4096];
    remove_if_exists(output_path);
    ASSERT_TRUE(build_repo_fixture_path("tests/fixtures/lua/script_run_ballance_replace_graphs.lua",
                                        script_path, sizeof(script_path)));
    snprintf(args, sizeof(args), "script run \"%s\" \"%s\" -o \"%s\"", script_path, input_path,
             output_path);
    cli_run_result_t result = run_cli_capture(args);
    free(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    assert_validate_ok(output_path);
    snprintf(args, sizeof(args), "script analyze diff \"%s\" \"%s\"", input_path, output_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_STR_CONTAINS(result.output, "0 change(s) in 0 script(s)\n");
    free(result.output);
    remove_if_exists(output_path);
}

/* A parameter holding a replaced graph as its value holds its copy: one
 * outside the graphs replaced, and one in a graph copied with it. The file
 * is one libnmo saved, whose layouts name file indices without an id table. */
TEST(cli, script_run_replace_moves_values_naming_graphs) {
    TEST_REQUIRE_FIXTURE("Ballance/Gameplay.nmo");
    const char *prepare = "test_cli_script_run_point_at_graph.lua";
    const char *check = "test_cli_script_run_graph_values.lua";
    const char *pointed_path = "test_cli_script_run_point_at_graph.nmo";
    const char *output_path = "test_cli_script_run_replace_values.nmo";
    char script_path[1024];
    char args[4096];
    FILE *file = fopen(prepare, "wb");
    ASSERT_NOT_NULL(file);
    fputs("local e = require('nmo._executor').edit()\n"
          "local target = e.model:find{ name = 'reset Ballpieces' }[1]\n"
          "for _, holder in ipairs{ 'activate Scripts', 'Deactivate Ball' } do\n"
          "    for _, l in ipairs(e.model:find{ name = holder }[1].locals) do\n"
          "        if l.type == 'Script' then e:set(l, target) break end\n"
          "    end\n"
          "end\n", file);
    fclose(file);
    file = fopen(check, "wb");
    ASSERT_NOT_NULL(file);
    fputs("for _, n in ipairs(models[1].nodes) do\n"
          "    for _, l in ipairs(n.locals or {}) do\n"
          "        if l.type == 'Script' and l.data ~= nil and l.data.parent ~= nil then\n"
          "            print(n.name .. ' -> ' .. l.data.name .. ' in ' .. l.data.parent.name)\n"
          "        end\n"
          "    end\n"
          "end\n"
          "print(#models[1]:find{ name = 'reset Ballpieces' } .. ' reset Ballpieces')\n", file);
    fclose(file);
    remove_if_exists(pointed_path);
    remove_if_exists(output_path);
    snprintf(args, sizeof(args), "script run \"%s\" \"%s\" -o \"%s\"", prepare,
             NMO_TEST_DATA_FILE("Ballance/Gameplay.nmo"), pointed_path);
    cli_run_result_t result = run_cli_capture(args);
    free(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);

    ASSERT_TRUE(build_repo_fixture_path("tests/fixtures/lua/script_run_ballance_replace_graphs.lua",
                                        script_path, sizeof(script_path)));
    snprintf(args, sizeof(args), "script run \"%s\" \"%s\" -o \"%s\"", script_path,
             pointed_path, output_path);
    result = run_cli_capture(args);
    free(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    assert_validate_ok(output_path);

    snprintf(args, sizeof(args), "script analyze \"%s\" \"%s\"", check, output_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "activate Scripts -> reset Ballpieces in Deactivate Ball\n");
    ASSERT_STR_CONTAINS(result.output, "Deactivate Ball -> reset Ballpieces in Deactivate Ball\n");
    ASSERT_STR_CONTAINS(result.output, "1 reset Ballpieces\n");
    free(result.output);

    /* only the ids the two values name differ */
    snprintf(args, sizeof(args), "script analyze diff \"%s\" \"%s\"", pointed_path,
             output_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_STR_CONTAINS(result.output, "2 change(s) in 1 script(s)\n");
    free(result.output);
    remove_if_exists(prepare);
    remove_if_exists(check);
    remove_if_exists(pointed_path);
    remove_if_exists(output_path);
}

/* A script copies as a graph does, a script of its original's owner with
 * its activation; replacing it takes its place among its owner's scripts,
 * and what names it as a value names the copy. */
TEST(cli, script_run_copies_and_replaces_scripts) {
    TEST_REQUIRE_FIXTURE("Ballance/Gameplay.nmo");
    const char *input_path = NMO_TEST_DATA_FILE("Ballance/Gameplay.nmo");
    const char *copy_script = "test_cli_script_run_copy_script.lua";
    const char *replace_script = "test_cli_script_run_replace_script.lua";
    const char *copy_path = "test_cli_script_run_copy_script.nmo";
    const char *replace_path = "test_cli_script_run_replace_script.nmo";
    char check_path[1024];
    char args[4096];
    FILE *file = fopen(copy_script, "wb");
    ASSERT_NOT_NULL(file);
    fputs("local e = require('nmo._executor').edit()\n"
          "e:copy(e.model:find{ name = 'Gameplay_Energy' }[1], nil, ' Copy')\n", file);
    fclose(file);
    file = fopen(replace_script, "wb");
    ASSERT_NOT_NULL(file);
    fputs("local e = require('nmo._executor').edit()\n"
          "local s = e.model:find{ name = 'Gameplay_Energy' }[1]\n"
          "local _, made = e:copy(s, nil, '')\n"
          "e:replace(s, made)\n", file);
    fclose(file);
    remove_if_exists(copy_path);
    remove_if_exists(replace_path);
    ASSERT_TRUE(build_repo_fixture_path("tests/fixtures/lua/script_analyze_check_graph_copy.lua",
                                        check_path, sizeof(check_path)));

    snprintf(args, sizeof(args), "script run \"%s\" \"%s\" -o \"%s\"", copy_script, input_path,
             copy_path);
    cli_run_result_t result = run_cli_capture(args);
    free(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    assert_validate_ok(copy_path);
    snprintf(args, sizeof(args), "script analyze \"%s\" \"%s\" -- Gameplay_Energy", check_path,
             copy_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "\n0 difference(s)");
    free(result.output);

    /* an operation's slot saved without its owner reads the copy; a layout
       of another script naming the removed original's objects still saves */
    snprintf(args, sizeof(args), "script run \"%s\" \"%s\" -o \"%s\"", replace_script,
             input_path, replace_path);
    result = run_cli_capture(args);
    free(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    assert_validate_ok(replace_path);
    snprintf(args, sizeof(args), "script analyze diff \"%s\" \"%s\"", input_path, replace_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_STR_CONTAINS(result.output, "activate Scripts.local:Script(2): #4969 (Gameplay_Energy) -> #");
    ASSERT_STR_CONTAINS(result.output, "1 change(s) in 1 script(s)\n");
    free(result.output);
    remove_if_exists(copy_script);
    remove_if_exists(replace_script);
    remove_if_exists(copy_path);
    remove_if_exists(replace_path);
}

/* Copied together, a layout naming an object of another script copied with
 * it names that object's copy, whichever copy comes first: Extrapoint's
 * "Shared" entries name locals of Gameplay_Energy. */
TEST(cli, script_run_copied_layouts_name_copies_of_each_other) {
    TEST_REQUIRE_FIXTURE("Ballance/Gameplay.nmo");
    const char *script = "test_cli_script_run_copy_two_scripts.lua";
    const char *ids_script = "test_cli_script_run_extrapoint_ids.lua";
    const char *output_path = "test_cli_script_run_copy_two_scripts.nmo";
    char args[4096];
    FILE *file = fopen(script, "wb");
    ASSERT_NOT_NULL(file);
    fputs("local e = require('nmo._executor').edit()\n"
          "e:copy({ e.model:find{ name = 'Gameplay_Tutorial' }[1],\n"
          "         e.model:find{ name = 'Gameplay_Energy' }[1] }, nil, ' Copy')\n", file);
    fclose(file);
    file = fopen(ids_script, "wb");
    ASSERT_NOT_NULL(file);
    fputs("for _, n in ipairs(models[1]:find{ name = 'Extrapoint' }) do\n"
          "    local r = n; while r.parent do r = r.parent end\n"
          "    print((r.name:match(' Copy$') and 'copy ' or 'original ') .. n.id)\n"
          "end\n", file);
    fclose(file);
    remove_if_exists(output_path);
    snprintf(args, sizeof(args), "script run \"%s\" \"%s\" -o \"%s\"", script,
             NMO_TEST_DATA_FILE("Ballance/Gameplay.nmo"), output_path);
    cli_run_result_t result = run_cli_capture(args);
    free(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);

    snprintf(args, sizeof(args), "script analyze \"%s\" \"%s\"", ids_script, output_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    unsigned original_id = 0u, copy_id = 0u;
    const char *at = strstr(result.output, "original ");
    ASSERT_NOT_NULL(at);
    ASSERT_EQ(1, sscanf(at, "original %u", &original_id));
    at = strstr(result.output, "copy ");
    ASSERT_NOT_NULL(at);
    ASSERT_EQ(1, sscanf(at, "copy %u", &copy_id));
    free(result.output);

    char *shared[2] = {NULL, NULL};
    const unsigned ids[2] = {original_id, copy_id};
    for (int i = 0; i < 2; ++i) {
        snprintf(args, sizeof(args), "behavior interface show %u \"%s\"", ids[i], output_path);
        result = run_cli_capture(args);
        ASSERT_NOT_NULL(result.output);
        const char *line = strstr(result.output, "Shared (6):");
        ASSERT_NOT_NULL(line);
        const char *end = strchr(line, '\n');
        size_t length = end != NULL ? (size_t)(end - line) : strlen(line);
        shared[i] = (char *)malloc(length + 1u);
        ASSERT_NOT_NULL(shared[i]);
        memcpy(shared[i], line, length);
        shared[i][length] = '\0';
        free(result.output);
    }
    /* every entry names an object, and the copy's name others than the original's */
    size_t arrows = 0u;
    for (const char *p = shared[1]; (p = strstr(p, "->")) != NULL; p += 2) {
        arrows++;
    }
    ASSERT_EQ(6u, arrows);
    ASSERT_TRUE(strcmp(shared[0], shared[1]) != 0);
    free(shared[0]);
    free(shared[1]);
    remove_if_exists(script);
    remove_if_exists(ids_script);
    remove_if_exists(output_path);
}

/* A composition starts a script as its level's scene says: a copy of one is
 * in that scene as its original is, so it starts with it */
TEST(cli, script_run_copied_script_starts_as_its_original) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    const char *script = "test_cli_script_run_copy_default_level.lua";
    const char *output_path = "test_cli_script_run_copy_default_level.cmo";
    char args[4096];
    FILE *file = fopen(script, "wb");
    ASSERT_NOT_NULL(file);
    fputs("local e = require('nmo._executor').edit()\n"
          "e:copy(e.model:find{ name = 'Default Level' }[1], nil, ' Copy')\n", file);
    fclose(file);
    remove_if_exists(output_path);
    snprintf(args, sizeof(args), "script run \"%s\" \"%s\" -o \"%s\"", script,
             NMO_TEST_DATA_FILE("Ballance/base.cmo"), output_path);
    cli_run_result_t result = run_cli_capture(args);
    free(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    assert_validate_ok(output_path);

#ifndef NMO_TEST_ENGINE_DISABLED
    snprintf(args, sizeof(args), "behavior run -n 2 \"%s\"", output_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_STR_CONTAINS(result.output, "[0]  activate Default Level#");
    ASSERT_STR_CONTAINS(result.output, "[0]  activate Default Level Copy#");
    free(result.output);
#endif
    remove_if_exists(script);
    remove_if_exists(output_path);
}

/* An output that gets a destination, then a value that outgrows its buffer,
 * then a step that fails: the edit rolls back without freeing that buffer
 * twice (the destination's undo leaves the value alone). */
TEST(cli, script_run_rolls_back_output_destination_and_value) {
    TEST_REQUIRE_FIXTURE("Ballance/Gameplay.nmo");
    const char *script = "test_cli_script_run_rollback_output.lua";
    const char *output_path = "test_cli_script_run_rollback_output.nmo";
    char args[4096];
    FILE *file = fopen(script, "wb");
    ASSERT_NOT_NULL(file);
    fputs("local e = require('nmo._executor').edit()\n"
          "local g = e.model:find{ name = 'Deactivate Ball' }[1]\n"
          "local s = e:param(g, 'String', 'S', 'a', 'output')\n"
          "local l = e:param(g, 'String', 'L', 'b')\n"
          "e:connect(s, l)\n"
          "e:set(s, string.rep('x', 4000))\n"
          "e.lib.set_parameter_value(e.plan, 987654321, 'x')\n", file);
    fclose(file);
    remove_if_exists(output_path);
    snprintf(args, sizeof(args), "script run \"%s\" \"%s\" -o \"%s\"", script,
             NMO_TEST_DATA_FILE("Ballance/Gameplay.nmo"), output_path);
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_INTERNAL_ERROR, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "step 7 (set_parameter_value) failed");
    free(result.output);
    remove_if_exists(script);
    remove_if_exists(output_path);
}

/* Removing a graph removes the graphs inside it too: none is left behind
 * naming objects that are gone. */
TEST(cli, script_run_removes_nested_graphs) {
    TEST_REQUIRE_FIXTURE("Ballance/Gameplay.nmo");
    const char *script = "test_cli_script_run_remove_graph.lua";
    const char *output_path = "test_cli_script_run_remove_graph.nmo";
    char args[4096];
    FILE *file = fopen(script, "wb");
    ASSERT_NOT_NULL(file);
    fputs("local e = require('nmo._executor').edit()\n"
          "e:remove(e.model:find{ name = 'Deactivate Ball' }[1])\n", file);
    fclose(file);
    remove_if_exists(output_path);
    snprintf(args, sizeof(args), "script run \"%s\" \"%s\" -o \"%s\"", script,
             NMO_TEST_DATA_FILE("Ballance/Gameplay.nmo"), output_path);
    cli_run_result_t result = run_cli_capture(args);
    free(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    assert_validate_ok(output_path);
    snprintf(args, sizeof(args), "script analyze diff \"%s\" \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/Gameplay.nmo"), output_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_STR_CONTAINS(result.output, "  - node Gameplay_Ingame/BallManager/Deactivate Ball/reset Ballpieces");
    free(result.output);
    remove_if_exists(output_path);
    remove(script);
}

/* gate: a mod that waits for a message nothing sends brings a new problem
 * and fails; the Ball Off penalty mod brings none. Problems match by paths of
 * names, so the modded file may be named otherwise. */
TEST(cli, script_analyze_gate_flags_what_a_mod_breaks) {
    TEST_REQUIRE_FIXTURE("Ballance/Gameplay.nmo");
    const char *input_path = NMO_TEST_DATA_FILE("Ballance/Gameplay.nmo");
    const char *broken_path = "test_cli_script_run_gate_broken.nmo";
    const char *penalty_path = "test_cli_script_run_gate_penalty.nmo";
    char script_path[1024];
    char args[4096];
    cli_run_result_t result = {0};

    remove_if_exists(broken_path);
    remove_if_exists(penalty_path);
    ASSERT_TRUE(build_repo_fixture_path("tests/fixtures/lua/script_run_ballance_break_ball_off.lua",
                                        script_path, sizeof(script_path)));
    snprintf(args, sizeof(args), "script run \"%s\" \"%s\" -o \"%s\"", script_path, input_path,
             broken_path);
    result = run_cli_capture(args);
    free(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_TRUE(build_repo_fixture_path(
        "tests/fixtures/lua/script_run_ballance_edit_ball_off_penalty.lua", script_path,
        sizeof(script_path)));
    snprintf(args, sizeof(args), "script run \"%s\" \"%s\" -o \"%s\"", script_path, input_path,
             penalty_path);
    result = run_cli_capture(args);
    free(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);

    snprintf(args, sizeof(args), "script analyze gate \"%s\" \"%s\"", input_path, broken_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_NE(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output,
                        "New (1):\n  Gameplay_Energy/Wait Message(4) "
                        "(test_cli_script_run_gate_broken.nmo) waits for \"Ball Of\", "
                        "which no send reaches\n");
    ASSERT_STR_CONTAINS(result.output, "1 new, 0 fixed, ");
    ASSERT_STR_CONTAINS(result.output, "gate: the mod brings 1 new problem(s)");
    free(result.output);

    snprintf(args, sizeof(args), "script analyze gate \"%s\" \"%s\"", input_path, penalty_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "0 new, 0 fixed, ");
    free(result.output);

    snprintf(args, sizeof(args), "script analyze gate \"%s\"", input_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_NE(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "gate compares two folders");
    free(result.output);

    remove_if_exists(broken_path);
    remove_if_exists(penalty_path);
}

/* An operation's input may be a literal: a new local of the graph holds it */
TEST(cli, script_run_edit_api_literal_operation_inputs) {
    TEST_REQUIRE_FIXTURE("Ballance/Gameplay.nmo");
    const char *script = "test_cli_script_run_literal.lua";
    const char *patch_path = "test_cli_script_run_literal.json";
    char args[4096];
    FILE *file = fopen(script, "wb");
    ASSERT_NOT_NULL(file);
    fputs("local e = require('nmo._executor').edit()\n"
          "local energy = e.model:find{ kind = 'Script', name = 'Gameplay_Energy' }[1]\n"
          "local base = e:param(energy, 'Integer', 'Base', 1000)\n"
          "e:op(energy, 'Subtraction', base, { value = 200, name = 'Penalty' })\n"
          "e:op(energy, 'Multiplication', base, { value = 1.5 })\n", file);
    fclose(file);
    remove_if_exists(patch_path);
    snprintf(args, sizeof(args),
             "script run --dry-run --emit-patch \"%s\" \"%s\" \"%s\" -o test_cli_script_run_literal.nmo",
             patch_path, script, NMO_TEST_DATA_FILE("Ballance/Gameplay.nmo"));
    cli_run_result_t result = run_cli_capture(args);
    free(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);

    snprintf(args, sizeof(args), "patch diff \"%s\"", patch_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "  3  add local \"Penalty\" (int) to Gameplay_Energy#4969\n"
                                       "  4  set Penalty[3] = 200\n"
                                       "  5  add Subtraction(Base[1], Penalty[3]) to Gameplay_Energy#4969\n");
    ASSERT_STR_CONTAINS(result.output,
                        "  6  add local \"Value\" (float) to Gameplay_Energy#4969\n"
                        "  7  set Value[6] = 1.5\n"
                        "  8  add Multiplication(Base[1], Value[6]) to Gameplay_Energy#4969\n");
    free(result.output);
    remove(script);
    remove_if_exists(patch_path);
}

/* A plan the checks reject says why */
TEST(cli, script_run_reports_why_steps_are_rejected) {
    TEST_REQUIRE_FIXTURE("Ballance/Gameplay.nmo");
    const char *script = "test_cli_script_run_rejected.lua";
    char args[4096];
    FILE *file = fopen(script, "wb");
    ASSERT_NOT_NULL(file);
    fputs("local e = require('nmo._executor').edit()\n"
          "local energy = e.model:find{ kind = 'Script', name = 'Gameplay_Energy' }[1]\n"
          "local op = e:bb(energy, 'Op')\n"
          "e:connect(e:param(energy, 'String', 'Text', 'x'), op:pin('p1'))\n", file);
    fclose(file);
    snprintf(args, sizeof(args), "script run --dry-run \"%s\" \"%s\"", script,
             NMO_TEST_DATA_FILE("Ballance/Gameplay.nmo"));
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_TRUE(result.exit_code != NMO_CLI_EXIT_SUCCESS);
    ASSERT_STR_CONTAINS(result.output, "parameter_type_mismatch: the source is ");
    free(result.output);
    remove(script);
}

/* A level built from a manifest runs a script a Lua edit gives one of its
 * entities: the manifest makes the CKLevel whose own scene starts it, the new
 * script joins its owner's scenes and starts at its Start, and a targetable
 * block given no target acts on the script's owner. No game files needed. */
TEST(cli, script_run_new_script_runs_in_a_generated_level) {
    const char *manifest = "test_cli_script_run_level.json";
    const char *script = "test_cli_script_run_level.lua";
    const char *level_path = "test_cli_script_run_level.cmo";
    const char *output_path = "test_cli_script_run_level_moved.cmo";
    char args[4096];
    FILE *file = fopen(manifest, "wb");
    ASSERT_NOT_NULL(file);
    fputs("{\"version\":1,\"document\":{\"name\":\"Level\"},\"scenes\":[{\"name\":\"Level\","
          "\"objects\":[{\"name\":\"Box\",\"class\":\"CK3dEntity\",\"mesh\":{\"primitive\":\"cube\"}}]}]}",
          file);
    fclose(file);
    file = fopen(script, "wb");
    ASSERT_NOT_NULL(file);
    fputs("local e = require('nmo._executor').edit()\n"
          "local box = assert(e.model:object('Box', 'CK3dEntity'))\n"
          "assert(e.model:object('No Such Object') == nil)\n"
          "local s = e:graph(box, 'Move')\n"
          "local move = e:bb(s, 'Translate', nil, { ['Translate Vector'] = { 1, 0, 0 } })\n"
          "e:link(s.start, move:input())\n", file);
    fclose(file);
    remove_if_exists(level_path);
    remove_if_exists(output_path);
    snprintf(args, sizeof(args), "patch apply --project \"%s\" -o \"%s\"", manifest, level_path);
    cli_run_result_t result = run_cli_capture(args);
    free(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    snprintf(args, sizeof(args), "script run \"%s\" \"%s\" -o \"%s\"", script, level_path,
             output_path);
    result = run_cli_capture(args);
    free(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    assert_validate_ok(output_path);

#ifndef NMO_TEST_ENGINE_DISABLED
    snprintf(args, sizeof(args), "behavior run -n 3 --strict --observe Box \"%s\"", output_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "activate Move#");
    /* moved once, at the start, by the Translate the Start activated */
    ASSERT_STR_CONTAINS(result.output, " at (1, 0, 0)\n");
    free(result.output);
#endif
    remove(manifest);
    remove(script);
    remove_if_exists(level_path);
    remove_if_exists(output_path);
}

/* Values go in as they print: a key by its name, a color from 0 to 1, a box as
 * two vectors. A message block in a file with no messages takes the message a
 * later step gives it; one no step gives a message is rejected, saying how. */
TEST(cli, script_run_values_go_in_as_they_print) {
    const char *manifest = "test_cli_script_run_values.json";
    const char *script = "test_cli_script_run_values.lua";
    const char *unset_script = "test_cli_script_run_values_unset.lua";
    const char *level_path = "test_cli_script_run_values.cmo";
    char args[4096];
    FILE *file = fopen(manifest, "wb");
    ASSERT_NOT_NULL(file);
    fputs("{\"version\":1,\"document\":{\"name\":\"Values\"},\"scenes\":[{\"name\":\"Level\","
          "\"objects\":[{\"name\":\"Box\",\"class\":\"CK3dEntity\"}]}]}", file);
    fclose(file);
    file = fopen(script, "wb");
    ASSERT_NOT_NULL(file);
    fputs("local e = require('nmo._executor').edit()\n"
          "local s = e:graph(e.model:object('Box'), 'Values')\n"
          "e:set(e:param(s, 'Keyboard Key', 'Key'), 'Up')\n"
          "e:set(e:param(s, 'Keyboard Key', 'Digit'), '1')\n"
          "e:set(e:param(s, 'Color', 'Gold'), { 1, 0.85, 0.2, 1 })\n"
          "e:set(e:param(s, 'Box', 'Bounds'), { { 0, 0, 0 }, { 1, 2, 3 } })\n"
          "local send = e:bb(s, 'Send Message', nil, { Dest = e.model:object('Box') })\n"
          "e:set(send:pin('Message'), 'Ping', { manager_entry = { policy = 'create_missing' } })\n"
          "local m = e:commit()\n"
          "for _, l in ipairs(m:find{ name = 'Values' }[1].locals) do print(l.name .. ' = ' .. l.text) end\n",
          file);
    fclose(file);
    file = fopen(unset_script, "wb");
    ASSERT_NOT_NULL(file);
    fputs("local e = require('nmo._executor').edit()\n"
          "e:bb(e:graph(e.model:object('Box'), 'Values'), 'Send Message')\n", file);
    fclose(file);
    remove_if_exists(level_path);
    snprintf(args, sizeof(args), "patch apply --project \"%s\" -o \"%s\"", manifest, level_path);
    cli_run_result_t result = run_cli_capture(args);
    free(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);

    snprintf(args, sizeof(args), "script run --dry-run \"%s\" \"%s\"", script, level_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "Key = \"Up\" (200)\n");
    ASSERT_STR_CONTAINS(result.output, "Digit = \"1\" (2)\n");
    ASSERT_STR_CONTAINS(result.output, "Gold = (1, 0.85, 0.2, 1)\n");
    ASSERT_STR_CONTAINS(result.output, "Bounds = ((0, 0, 0), (1, 2, 3))\n");
    ASSERT_STR_CONTAINS(result.output, "Message = \"Ping\"\n");
    free(result.output);

    snprintf(args, sizeof(args), "script run --dry-run \"%s\" \"%s\"", unset_script, level_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_TRUE(result.exit_code != NMO_CLI_EXIT_SUCCESS);
    ASSERT_STR_CONTAINS(result.output, "give the input a message");
    free(result.output);
    remove(manifest);
    remove(script);
    remove(unset_script);
    remove_if_exists(level_path);
}

/* A manifest's script template starts with its level: from its script's Start */
TEST(cli, script_run_manifest_script_starts_with_its_level) {
    const char *manifest = "test_cli_script_run_template.json";
    const char *level_path = "test_cli_script_run_template.cmo";
    char args[4096];
    FILE *file = fopen(manifest, "wb");
    ASSERT_NOT_NULL(file);
    fputs("{\"version\":1,\"document\":{\"name\":\"Template\"},\"scenes\":[{\"name\":\"Level\","
          "\"objects\":[{\"name\":\"Thing\",\"class\":\"CK3dEntity\",\"scripts\":[{\"name\":\"Hello\","
          "\"template\":\"on_start_debug_output\",\"message\":\"hello\"}]}]}]}",
          file);
    fclose(file);
    remove_if_exists(level_path);
    snprintf(args, sizeof(args), "patch apply --project \"%s\" -o \"%s\"", manifest, level_path);
    cli_run_result_t result = run_cli_capture(args);
    free(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    assert_validate_ok(level_path);

#ifndef NMO_TEST_ENGINE_DISABLED
    snprintf(args, sizeof(args), "behavior run -n 1 --strict \"%s\"", level_path);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "activate Hello#");
    ASSERT_STR_CONTAINS(result.output, "Hello_DebugOutput#");
    ASSERT_STR_CONTAINS(result.output, "Building block executions: 1\n");
    free(result.output);
#endif
    remove(manifest);
    remove_if_exists(level_path);
}

TEST(cli, script_run_failed_save_does_not_write_emit_patch)
{
    TEST_REQUIRE_FIXTURE("Nop.cmo");
    char script_path[1024];
    const char *input_path = NMO_TEST_DATA_FILE("Nop.cmo");
    const char *patch_path = "test_cli_script_run_failed_save.patch.json";
    const char *missing_output = "test_cli_script_run_missing_dir/missing/out.cmo";
    char args[2048];
    cli_run_result_t result = {0};

    ASSERT_TRUE(build_repo_fixture_path("tests/fixtures/lua/script_run_noop.lua",
                                        script_path,
                                        sizeof(script_path)));
    remove_if_exists(patch_path);

    snprintf(args, sizeof(args),
             "script run --emit-patch \"%s\" \"%s\" \"%s\" -o \"%s\"",
             patch_path,
             script_path,
             input_path,
             missing_output);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_NE(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    free(result.output);
    ASSERT_FALSE(file_exists(patch_path));
}

TEST(cli, script_analyze_unwritable_output_returns_io_error)
{
    TEST_REQUIRE_FIXTURE("Nop.cmo");
    const char *input_path = NMO_TEST_DATA_FILE("Nop.cmo");
    char args[2048];
    snprintf(args, sizeof(args),
             "-o \"test_cli_script_analyze_missing_dir/missing/out.txt\" script analyze messages \"%s\"",
             input_path);
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_IO_ERROR, result.exit_code);
    free(result.output);
}

#if !defined(_WIN32)
TEST(cli, script_analyze_closed_stdout_fd_returns_io_error)
{
    const char *err_path = NMO_TEST_SCRATCH_FILE("test_cli_analyze_ebadf.stderr");
    remove_if_exists(err_path);

    char cmd[4096];
    snprintf(cmd, sizeof(cmd),
             "\"%s\" script analyze --list 1>&- 2>\"%s\"",
             NMO_CLI_PATH, err_path);
    int raw = system(cmd);
    int exit_code = normalize_cli_exit_code(raw);
    ASSERT_EQ(NMO_CLI_EXIT_IO_ERROR, exit_code);

    FILE *err_fp = fopen(err_path, "rb");
    ASSERT_NOT_NULL(err_fp);
    char buf[256] = {0};
    size_t read_bytes = fread(buf, 1, sizeof(buf) - 1u, err_fp);
    fclose(err_fp);
    ASSERT_TRUE(read_bytes > 0u);
    ASSERT_STR_CONTAINS(buf, "Failed to write output");

    remove_if_exists(err_path);
}

TEST(cli, script_analyze_broken_pipe_exits_cleanly)
{
    TEST_REQUIRE_FIXTURE("Nop.cmo");
    const char *input_path = NMO_TEST_DATA_FILE("Nop.cmo");
    const char *lua_path = NMO_TEST_SCRATCH_FILE("test_cli_analyze_epipe.lua");
    const char *err_path = NMO_TEST_SCRATCH_FILE("test_cli_analyze_epipe.stderr");
    const char *rc_path = NMO_TEST_SCRATCH_FILE("test_cli_analyze_epipe.rc");
    remove_if_exists(lua_path);
    remove_if_exists(err_path);
    remove_if_exists(rc_path);

    FILE *lua_fp = fopen(lua_path, "wb");
    ASSERT_NOT_NULL(lua_fp);
    fputs("for i = 1, 2000 do\n"
          "  print('line ' .. i .. ' abcdefghijklmnopqrstuvwxyz0123456789')\n"
          "end\n",
          lua_fp);
    fclose(lua_fp);

    char cmd[4096];
    snprintf(cmd, sizeof(cmd),
             "(\"%s\" script analyze \"%s\" \"%s\" 2>\"%s\"; echo $? >\"%s\") | head -n 1 >/dev/null",
             NMO_CLI_PATH, lua_path, input_path, err_path, rc_path);
    ASSERT_EQ(0, normalize_cli_exit_code(system(cmd)));

    FILE *rc_fp = fopen(rc_path, "rb");
    ASSERT_NOT_NULL(rc_fp);
    int child_rc = -1;
    ASSERT_EQ(1, fscanf(rc_fp, "%d", &child_rc));
    fclose(rc_fp);
    ASSERT_EQ(0, child_rc);

    FILE *err_fp = fopen(err_path, "rb");
    ASSERT_NOT_NULL(err_fp);
    char err_buf[64] = {0};
    size_t err_bytes = fread(err_buf, 1, sizeof(err_buf), err_fp);
    fclose(err_fp);
    ASSERT_EQ(0u, err_bytes);

    remove_if_exists(lua_path);
    remove_if_exists(err_path);
    remove_if_exists(rc_path);
}
#endif

static void create_minimal_cmo_for_emit_patch(const char *path)
{
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *doc = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(doc);

    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "minimal", &edit));
    nmo_object_id_t cam_id = 0;
    nmo_object_create_desc_t desc = {
        .class_id = NMO_CID_CAMERA,
        .name = "EmitPatchCam",
        .type_guid = NMO_GUID_NULL,
    };
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(edit, &desc, &cam_id));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));
    ASSERT_EQ(NMO_OK, nmo_document_save_file(doc, path, NULL));

    nmo_document_release(doc);
    nmo_context_release(ctx);
}

static void write_scratch_text(const char *path, const char *text)
{
    FILE *fp = fopen(path, "wb");
    ASSERT_NOT_NULL(fp);
    size_t len = strlen(text);
    ASSERT_EQ(len, fwrite(text, 1u, len, fp));
    ASSERT_EQ(0, fclose(fp));
}

static void assert_scratch_bytes_equal(const char *path, const char *expected)
{
    FILE *fp = fopen(path, "rb");
    ASSERT_NOT_NULL(fp);
    char buf[512] = {0};
    size_t expected_len = strlen(expected);
    ASSERT_TRUE(expected_len < sizeof(buf));
    size_t n = fread(buf, 1u, sizeof(buf), fp);
    ASSERT_EQ(0, fclose(fp));
    ASSERT_EQ(expected_len, n);
    ASSERT_TRUE(memcmp(buf, expected, expected_len) == 0);
}

static int ensure_scratch_subdir(const char *dir)
{
#ifdef _WIN32
    return (_mkdir(dir) == 0 || errno == EEXIST) ? 0 : -1;
#else
    return (mkdir(dir, 0755) == 0 || errno == EEXIST) ? 0 : -1;
#endif
}

static int count_tmp_files_in_dir(const char *dir)
{
    int count = 0;
#ifdef _WIN32
    char pattern[512];
    snprintf(pattern, sizeof(pattern), "%s\\*", dir);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            size_t len = strlen(fd.cFileName);
            if (len >= 4u && strcmp(fd.cFileName + len - 4u, ".tmp") == 0) {
                count++;
            }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
#else
    DIR *d = opendir(dir);
    if (d != NULL) {
        struct dirent *entry;
        while ((entry = readdir(d)) != NULL) {
            size_t len = strlen(entry->d_name);
            if (len >= 4u && strcmp(entry->d_name + len - 4u, ".tmp") == 0) {
                count++;
            }
        }
        closedir(d);
    }
#endif
    return count;
}

TEST(cli, script_run_failed_script_preserves_existing_emit_patch)
{
    const char *input_path = NMO_TEST_SCRATCH_FILE("emit_patch_fail_script.cmo");
    const char *lua_path = NMO_TEST_SCRATCH_FILE("emit_patch_fail_script.lua");
    const char *patch_path = NMO_TEST_SCRATCH_FILE("emit_patch_fail_script.patch.json");
    const char *sentinel = "{\"sentinel\":\"preserve-on-script-error\"}\n";

    remove_if_exists(input_path);
    remove_if_exists(lua_path);
    remove_if_exists(patch_path);

    create_minimal_cmo_for_emit_patch(input_path);
    write_scratch_text(lua_path, "error('boom inside script')\n");
    write_scratch_text(patch_path, sentinel);

    char args[2048];
    snprintf(args, sizeof(args),
             "script run --dry-run --emit-patch \"%s\" \"%s\" \"%s\" -o unused.cmo",
             patch_path, lua_path, input_path);
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_NE(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    free(result.output);

    assert_scratch_bytes_equal(patch_path, sentinel);

    remove_if_exists(input_path);
    remove_if_exists(lua_path);
    remove_if_exists(patch_path);
}

TEST(cli, script_run_failed_save_preserves_existing_emit_patch)
{
    const char *input_path = NMO_TEST_SCRATCH_FILE("emit_patch_fail_save.cmo");
    const char *lua_path = NMO_TEST_SCRATCH_FILE("emit_patch_fail_save.lua");
    const char *patch_path = NMO_TEST_SCRATCH_FILE("emit_patch_fail_save.patch.json");
    const char *missing_output = NMO_TEST_SCRATCH_FILE("missing_emit_dir/missing/out.cmo");
    const char *sentinel = "{\"sentinel\":\"preserve-on-save-error\"}\n";

    remove_if_exists(input_path);
    remove_if_exists(lua_path);
    remove_if_exists(patch_path);

    create_minimal_cmo_for_emit_patch(input_path);
    write_scratch_text(lua_path, "-- noop script\n");
    write_scratch_text(patch_path, sentinel);

    char args[2048];
    snprintf(args, sizeof(args),
             "script run --emit-patch \"%s\" \"%s\" \"%s\" -o \"%s\"",
             patch_path, lua_path, input_path, missing_output);
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_NE(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    free(result.output);

    assert_scratch_bytes_equal(patch_path, sentinel);

    remove_if_exists(input_path);
    remove_if_exists(lua_path);
    remove_if_exists(patch_path);
}

TEST(cli, script_run_unwritable_emit_patch_preserves_existing_file)
{
    const char *input_path = NMO_TEST_SCRATCH_FILE("emit_patch_unwritable.cmo");
    const char *lua_path = NMO_TEST_SCRATCH_FILE("emit_patch_unwritable.lua");
    const char *dir_path = NMO_TEST_SCRATCH_FILE("emit_patch_ro_dir");
    const char *patch_path = NMO_TEST_SCRATCH_FILE("emit_patch_ro_dir/existing.patch.json");
    const char *sentinel = "{\"sentinel\":\"preserve-on-unwritable-emit\"}\n";

    remove_if_exists(input_path);
    remove_if_exists(lua_path);
#ifdef _WIN32
    SetFileAttributesA(patch_path, FILE_ATTRIBUTE_NORMAL);
#else
    (void)chmod(dir_path, 0755);
#endif
    remove_if_exists(patch_path);
    ASSERT_EQ(0, ensure_scratch_subdir(dir_path));

    create_minimal_cmo_for_emit_patch(input_path);
    write_scratch_text(lua_path, "-- noop script\n");
    write_scratch_text(patch_path, sentinel);

    /* Passing an existing directory as --emit-patch must fail without clobbering. */
    char args[2048];
    snprintf(args, sizeof(args),
             "script run --dry-run --emit-patch \"%s\" \"%s\" \"%s\" -o unused.cmo",
             dir_path, lua_path, input_path);
    cli_run_result_t dir_result = run_cli_capture(args);
    ASSERT_NOT_NULL(dir_result.output);
    ASSERT_NE(NMO_CLI_EXIT_SUCCESS, dir_result.exit_code);
    free(dir_result.output);

    /* Make replacing patch_path fail on write/open/replace while sentinel exists. */
#ifdef _WIN32
    HANDLE lock_handle = CreateFileA(
        patch_path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    ASSERT_TRUE(lock_handle != INVALID_HANDLE_VALUE);
    snprintf(args, sizeof(args),
             "script run --dry-run --emit-patch \"%s\" \"%s\" \"%s\" -o unused.cmo",
             patch_path, lua_path, input_path);
    cli_run_result_t lock_result = run_cli_capture(args);
    CloseHandle(lock_handle);
    ASSERT_NOT_NULL(lock_result.output);
    ASSERT_NE(NMO_CLI_EXIT_SUCCESS, lock_result.exit_code);
    free(lock_result.output);
#else
    if (geteuid() != 0) {
        ASSERT_EQ(0, chmod(dir_path, 0555));
        snprintf(args, sizeof(args),
                 "script run --dry-run --emit-patch \"%s\" \"%s\" \"%s\" -o unused.cmo",
                 patch_path, lua_path, input_path);
        cli_run_result_t ro_result = run_cli_capture(args);
        int chmod_rc = chmod(dir_path, 0755);
        ASSERT_EQ(0, chmod_rc);
        ASSERT_NOT_NULL(ro_result.output);
        ASSERT_NE(NMO_CLI_EXIT_SUCCESS, ro_result.exit_code);
        free(ro_result.output);
    }
#endif

    assert_scratch_bytes_equal(patch_path, sentinel);
    ASSERT_EQ(0, count_tmp_files_in_dir(dir_path));

    remove_if_exists(patch_path);
#ifdef _WIN32
    _rmdir(dir_path);
#else
    rmdir(dir_path);
#endif
    remove_if_exists(input_path);
    remove_if_exists(lua_path);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(cli, script_run_dry_run_emits_frozen_json_contract);
    REGISTER_TEST(cli, script_run_applies_changes_through_executor);
    REGISTER_TEST(cli, script_run_lua_helpers_enqueue_until_script_end);
    REGISTER_TEST(cli, script_run_executor_set_parameter_value_uses_edit_plan);
    REGISTER_TEST(cli, script_run_executor_set_parameter_bytes_uses_edit_plan);
    REGISTER_TEST(cli, script_run_executor_set_parameter_value_to_handle_uses_edit_plan);
    REGISTER_TEST(cli, script_run_executor_set_parameter_bytes_to_handle_uses_edit_plan);
    REGISTER_TEST(cli, script_run_executor_set_data_cell_uses_edit_plan);
    REGISTER_TEST(cli, script_run_executor_add_behavior_link_uses_edit_plan);
    REGISTER_TEST(cli, script_run_executor_add_behavior_link_accepts_pending_handles);
    REGISTER_TEST(cli, script_run_executor_add_parameter_uses_edit_plan);
    REGISTER_TEST(cli, script_run_executor_add_operation_uses_edit_plan);
    REGISTER_TEST(cli, script_run_executor_rename_io_uses_edit_plan);
    REGISTER_TEST(cli, script_run_executor_add_node_uses_edit_plan);
    REGISTER_TEST(cli, script_run_executor_add_node_accepts_manager_entry_policy);
    REGISTER_TEST(cli, script_run_executor_set_parameter_value_accepts_manager_entry_policy);
    REGISTER_TEST(cli, script_run_rejects_unknown_manager_entry_field);
    REGISTER_TEST(cli, script_run_executor_replace_bb_uses_edit_plan);
    REGISTER_TEST(cli, script_run_carries_executor_semantic_risks);
    REGISTER_TEST(cli, script_run_executor_fold_uses_edit_plan);
    REGISTER_TEST(cli, script_run_executor_fold_accepts_maps);
    REGISTER_TEST(cli, script_run_executor_rewire_behavior_link_uses_edit_plan);
    REGISTER_TEST(cli, script_run_executor_set_behavior_link_delay_uses_edit_plan);
    REGISTER_TEST(cli, script_run_executor_remove_behavior_link_uses_edit_plan);
    REGISTER_TEST(cli, script_run_executor_connect_parameter_uses_edit_plan);
    REGISTER_TEST(cli, script_run_executor_connect_parameter_to_handle_uses_edit_plan);
    REGISTER_TEST(cli, script_run_executor_disconnect_parameter_uses_edit_plan);
    REGISTER_TEST(cli, script_run_executor_remove_parameter_uses_edit_plan);
    REGISTER_TEST(cli, script_run_executor_rewire_operation_uses_edit_plan);
    REGISTER_TEST(cli, script_run_executor_remove_operation_uses_edit_plan);
    REGISTER_TEST(cli, script_run_reports_executor_operations);
    REGISTER_TEST(cli, script_run_noop_emits_schema_v2_report);
    REGISTER_TEST(cli, script_run_runtime_error_does_not_write_output);
    REGISTER_TEST(cli, script_run_validation_failure_does_not_write_output);
    REGISTER_TEST(cli, script_run_ballance_model_splice_emits_replayable_patch);
    REGISTER_TEST(cli, script_run_edit_api_splices_by_name);
    REGISTER_TEST(cli, script_run_edit_api_verbs);
    REGISTER_TEST(cli, script_analyze_lint_flags_edit_leftovers);
    REGISTER_TEST(cli, script_run_edit_api_two_passes);
    REGISTER_TEST(cli, script_run_edit_api_copies_blocks);
    REGISTER_TEST(cli, script_run_reports_why_steps_are_rejected);
    REGISTER_TEST(cli, script_analyze_runs_a_script_over_the_models_of_each_file);
    REGISTER_TEST(cli, script_analyze_bundled_messages_join_the_files);
    REGISTER_TEST(cli, script_analyze_bundled_analyses_run);
    REGISTER_TEST(cli, script_analyze_reports_unknown_and_failing_scripts);
    REGISTER_TEST(cli, script_analyze_gate_flags_what_a_mod_breaks);
    REGISTER_TEST_WITH_TIMEOUT(cli, script_run_edit_api_copies_graphs, 180.0);
    REGISTER_TEST_WITH_TIMEOUT(cli, script_run_edit_api_copies_graphs_across_files, 180.0);
    REGISTER_TEST(cli, script_run_removes_nested_graphs);
    REGISTER_TEST_WITH_TIMEOUT(cli, script_run_edit_api_replaces_graphs, 180.0);
    REGISTER_TEST_WITH_TIMEOUT(cli, script_run_replace_moves_values_naming_graphs, 180.0);
    REGISTER_TEST(cli, script_run_rolls_back_output_destination_and_value);
    REGISTER_TEST_WITH_TIMEOUT(cli, script_run_copies_and_replaces_scripts, 180.0);
    REGISTER_TEST_WITH_TIMEOUT(cli, script_run_copied_layouts_name_copies_of_each_other, 180.0);
    REGISTER_TEST(cli, script_run_copied_script_starts_as_its_original);
    REGISTER_TEST(cli, script_run_edit_api_literal_operation_inputs);
    REGISTER_TEST(cli, script_run_new_script_runs_in_a_generated_level);
    REGISTER_TEST(cli, script_run_manifest_script_starts_with_its_level);
    REGISTER_TEST(cli, script_run_values_go_in_as_they_print);
    REGISTER_TEST(cli, script_run_failed_save_does_not_write_emit_patch);
    REGISTER_TEST(cli, script_run_failed_script_preserves_existing_emit_patch);
    REGISTER_TEST(cli, script_run_failed_save_preserves_existing_emit_patch);
    REGISTER_TEST(cli, script_run_unwritable_emit_patch_preserves_existing_file);
    REGISTER_TEST(cli, script_analyze_unwritable_output_returns_io_error);
#if !defined(_WIN32)
    REGISTER_TEST(cli, script_analyze_closed_stdout_fd_returns_io_error);
    REGISTER_TEST(cli, script_analyze_broken_pipe_exits_cleanly);
#endif
TEST_MAIN_END()

