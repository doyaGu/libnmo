/**
 * @file test_cli_commands.c
 * @brief CLI command integration tests
 *
 * Tests new CLI command groups (convert, diff, extension),
 * batch processing, file stats, and validate --fix.
 */

#include "test_framework.h"

#include "../../cli/nmo_cli_common.h"
#include "yyjson.h"

#include "object/nmo_context.h"
#include "../../src/document/document_internal.h"
#include "../../src/document/nmo_runtime_kernel.h"
#include "../../src/document/nmo_document_pipeline.h"
#include "../../src/document/nmo_serializer.h"
#include "document/nmo_document_save.h"
#include "core/nmo_arena.h"
#include "core/nmo_array.h"
#include "format/nmo_stb_adapter.h"
#include "object/builtin/nmo_group_schemas.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_behaviorlink_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_targetcamera_schemas.h"
#include "object/builtin/nmo_scene_schemas.h"
#include "object/builtin/nmo_dataarray_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_statesave_ids.h"
#include "object/nmo_object_repository.h"
#include "format/nmo_object.h"
#include "type/nmo_type_guids.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(_WIN32)
#include <direct.h>
#else
#include <sys/stat.h>
#endif
#if !defined(_WIN32)
#include <sys/wait.h>
#endif

/*
 * On MinGW/MSYS, _popen uses cmd.exe which has path handling issues.
 * Use popen (which uses /bin/sh on MSYS) for reliable behavior.
 */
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

#ifndef NMO_SOURCE_DIR
#define NMO_SOURCE_DIR "."
#endif

/* ============================================================================
 * Helpers
 * ============================================================================ */

typedef struct cli_run_result {
    char *output;
    int exit_code;
} cli_run_result_t;

static int normalize_cli_exit_code(int status) {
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

static cli_run_result_t run_cli_capture(const char *args) {
    cli_run_result_t result;
    result.output = NULL;
    result.exit_code = -1;

    char cmd[2048];
    snprintf(cmd, sizeof(cmd), "%s %s 2>&1", NMO_CLI_PATH, args);

    FILE *pipe = NMO_POPEN(cmd, "r");
    if (!pipe) {
        return result;
    }

    size_t cap = 4096;
    size_t len = 0;
    char *buf = (char *)malloc(cap);
    if (!buf) {
        result.exit_code = normalize_cli_exit_code(NMO_PCLOSE(pipe));
        return result;
    }

    char chunk[1024];
    while (fgets(chunk, sizeof(chunk), pipe)) {
        size_t clen = strlen(chunk);
        if (len + clen + 1 > cap) {
            cap *= 2;
            char *nb = (char *)realloc(buf, cap);
            if (!nb) {
                free(buf);
                result.exit_code = normalize_cli_exit_code(NMO_PCLOSE(pipe));
                return result;
            }
            buf = nb;
        }
        memcpy(buf + len, chunk, clen);
        len += clen;
    }
    buf[len] = '\0';
    result.exit_code = normalize_cli_exit_code(NMO_PCLOSE(pipe));
    result.output = buf;
    return result;
}

static char *run_cli(const char *args) {
    cli_run_result_t result = run_cli_capture(args);
    if (result.exit_code < 0) {
        free(result.output);
        return NULL;
    }
    return result.output;
}

static char *read_file_text(const char *path) {
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        return NULL;
    }

    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        return NULL;
    }
    long size = ftell(fp);
    if (size < 0 || fseek(fp, 0, SEEK_SET) != 0) {
        fclose(fp);
        return NULL;
    }

    char *buf = (char *)malloc((size_t)size + 1);
    if (!buf) {
        fclose(fp);
        return NULL;
    }

    size_t read_size = fread(buf, 1, (size_t)size, fp);
    fclose(fp);
    if (read_size != (size_t)size) {
        free(buf);
        return NULL;
    }

    buf[size] = '\0';
    return buf;
}

static unsigned char *read_file_binary(const char *path, size_t *out_size) {
    if (out_size) {
        *out_size = 0;
    }
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        return NULL;
    }

    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        return NULL;
    }
    long size = ftell(fp);
    if (size < 0 || fseek(fp, 0, SEEK_SET) != 0) {
        fclose(fp);
        return NULL;
    }

    unsigned char *buf = (unsigned char *)malloc((size_t)size);
    if (!buf) {
        fclose(fp);
        return NULL;
    }

    size_t read_size = fread(buf, 1, (size_t)size, fp);
    fclose(fp);
    if (read_size != (size_t)size) {
        free(buf);
        return NULL;
    }
    if (out_size) {
        *out_size = read_size;
    }
    return buf;
}

static uint64_t file_size_bytes(const char *path) {
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        return 0;
    }
    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        return 0;
    }
    long size = ftell(fp);
    fclose(fp);
    return size > 0 ? (uint64_t)size : 0;
}

static size_t count_lines_with_prefix(const char *text, const char *prefix) {
    size_t count = 0;
    size_t prefix_len = strlen(prefix);
    const char *line = text;
    while (*line) {
        if (strncmp(line, prefix, prefix_len) == 0) {
            ++count;
        }
        const char *next = strchr(line, '\n');
        if (!next) {
            break;
        }
        line = next + 1;
    }
    return count;
}

static yyjson_doc *run_cli_json(const char *args) {
    char full_args[2048];
    snprintf(full_args, sizeof(full_args), "-f json %s", args);
    char *output = run_cli(full_args);
    if (!output) return NULL;
    yyjson_doc *doc = yyjson_read(output, strlen(output), 0);
    free(output);
    return doc;
}

static int file_exists(const char *path) {
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        return 0;
    }
    fclose(fp);
    return 1;
}

static void make_dir(const char *path) {
#if defined(_WIN32)
    _mkdir(path);
#else
    mkdir(path, 0777);
#endif
}

static yyjson_val *json_envelope_data(yyjson_doc *doc) {
    yyjson_val *root = yyjson_doc_get_root(doc);
    if (!root) return NULL;
    return yyjson_obj_get(root, "data");
}

static const char *json_envelope_command(yyjson_doc *doc) {
    yyjson_val *root = yyjson_doc_get_root(doc);
    if (!root) return NULL;
    yyjson_val *cmd = yyjson_obj_get(root, "command");
    return yyjson_get_str(cmd);
}

static nmo_object_id_t json_operation_handle_id(yyjson_val *operation,
                                                const char *name) {
    yyjson_val *handles = operation != NULL
        ? yyjson_obj_get(operation, "handles")
        : NULL;
    if (handles == NULL || !yyjson_is_arr(handles) || name == NULL) {
        return 0u;
    }
    size_t idx, max;
    yyjson_val *handle;
    yyjson_arr_foreach(handles, idx, max, handle) {
        const char *handle_name =
            yyjson_get_str(yyjson_obj_get(handle, "name"));
        if (handle_name != NULL && strcmp(handle_name, name) == 0) {
            return (nmo_object_id_t)yyjson_get_uint(
                yyjson_obj_get(handle, "object_id"));
        }
    }
    return 0u;
}

static bool read_behavior_link_delay_by_ios(const char *path,
                                            nmo_object_id_t from_io_id,
                                            nmo_object_id_t to_io_id,
                                            int16_t *out_delay) {
    if (out_delay == NULL) {
        return false;
    }
    *out_delay = 0;
    nmo_context_desc_t desc = {0};
    desc.data_dir = NMO_TEST_DATA_DIR;
    nmo_context_t *ctx = nmo_context_create(&desc);
    if (ctx == NULL) {
        return false;
    }
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    if (document == NULL) {
        nmo_context_release(ctx);
        return false;
    }
    bool ok = false;
    if (nmo_document_internal_load_file(document, path, NULL, NULL) == NMO_OK) {
        nmo_object_repository_t *repo = nmo_document_internal_repository(document);
        size_t object_count = 0u;
        nmo_object_t **objects = repo != NULL
            ? nmo_object_repository_get_all(repo, &object_count)
            : NULL;
        for (size_t i = 0; objects != NULL && i < object_count; ++i) {
            nmo_object_t *obj = objects[i];
            if (obj == NULL ||
                nmo_object_get_class_id(obj) != NMO_CID_BEHAVIORLINK) {
                continue;
            }
            const nmo_behaviorlink_state_t *state =
                (const nmo_behaviorlink_state_t *)nmo_object_get_state(obj);
            if (state != NULL &&
                nmo_behaviorlink_in_io_id(state) == from_io_id &&
                nmo_behaviorlink_out_io_id(state) == to_io_id) {
                *out_delay = state->activation_delay;
                ok = true;
                break;
            }
        }
    }
    nmo_document_release(document);
    nmo_context_release(ctx);
    return ok;
}

static bool saved_object_exists(const char *path, nmo_object_id_t object_id) {
    nmo_context_desc_t desc = {0};
    desc.data_dir = NMO_TEST_DATA_DIR;
    nmo_context_t *ctx = nmo_context_create(&desc);
    if (ctx == NULL) {
        return false;
    }
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    if (document == NULL) {
        nmo_context_release(ctx);
        return false;
    }
    bool ok = false;
    if (nmo_document_internal_load_file(document, path, NULL, NULL) == NMO_OK) {
        nmo_object_repository_t *repo = nmo_document_internal_repository(document);
        ok = repo != NULL &&
             nmo_object_repository_find_by_id(repo, object_id) != NULL;
    }
    nmo_document_release(document);
    nmo_context_release(ctx);
    return ok;
}

/* ============================================================================
 * completion
 * ============================================================================ */

TEST(cli, completion_bash_matches_generated_file) {
    cli_run_result_t result = run_cli_capture("completion bash");
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_NOT_NULL(result.output);

    char path[1024];
    snprintf(path, sizeof(path), "%s/cli/completions/nmo.bash", NMO_SOURCE_DIR);
    char *expected = read_file_text(path);
    ASSERT_NOT_NULL(expected);
    ASSERT_STR_EQ(expected, result.output);
    ASSERT_STR_CONTAINS(result.output, "--message-node");

    free(expected);
    free(result.output);
}

TEST(cli, completion_powershell_alias_matches_generated_file) {
    cli_run_result_t result = run_cli_capture("completion ps1");
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_NOT_NULL(result.output);

    char path[1024];
    snprintf(path, sizeof(path), "%s/cli/completions/nmo.ps1", NMO_SOURCE_DIR);
    char *expected = read_file_text(path);
    ASSERT_NOT_NULL(expected);
    ASSERT_STR_EQ(expected, result.output);
    ASSERT_STR_CONTAINS(result.output, "--message-node");

    free(expected);
    free(result.output);
}

/* ============================================================================
 * file info
 * ============================================================================ */

TEST(cli, file_info_text) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[512];
    snprintf(args, sizeof(args), "file info \"%s\"", NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    char *output = run_cli(args);
    ASSERT_NOT_NULL(output);
    ASSERT_STR_CONTAINS(output, "Objects");
    ASSERT_STR_CONTAINS(output, "Managers");
    ASSERT_STR_CONTAINS(output, "CK Version");
    free(output);
}

TEST(cli, file_info_json) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[512];
    snprintf(args, sizeof(args), "file info \"%s\"", NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);

    const char *cmd = json_envelope_command(doc);
    ASSERT_NOT_NULL(cmd);
    ASSERT_STR_EQ(cmd, "file.info");

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);

    yyjson_val *obj_count = yyjson_obj_get(data, "object_count");
    ASSERT_NOT_NULL(obj_count);
    ASSERT_TRUE(yyjson_get_uint(obj_count) > 0);

    yyjson_doc_free(doc);
}

TEST(cli, file_info_output_file_text) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    const char *report_path = "test_cli_file_info_output.txt";
    remove(report_path);

    char args[1024];
    snprintf(args, sizeof(args), "--output \"%s\" file info \"%s\"",
             report_path, NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_EQ(result.output, "");

    char *report = read_file_text(report_path);
    ASSERT_NOT_NULL(report);
    ASSERT_STR_CONTAINS(report, "File Info");
    ASSERT_STR_CONTAINS(report, "Objects");
    ASSERT_STR_CONTAINS(report, "Managers");
    ASSERT_STR_CONTAINS(report, "CK Version");

    free(report);
    free(result.output);
    remove(report_path);
}

TEST(cli, file_info_output_file_json) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    const char *report_path = "test_cli_file_info_output.json";
    remove(report_path);

    char args[1024];
    snprintf(args, sizeof(args), "--output \"%s\" -f json file info \"%s\"",
             report_path, NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_EQ(result.output, "");

    char *report = read_file_text(report_path);
    ASSERT_NOT_NULL(report);
    yyjson_doc *doc = yyjson_read(report, strlen(report), 0);
    ASSERT_NOT_NULL(doc);
    ASSERT_STR_EQ(json_envelope_command(doc), "file.info");
    ASSERT_NOT_NULL(json_envelope_data(doc));

    yyjson_doc_free(doc);
    free(report);
    free(result.output);
    remove(report_path);
}

TEST(cli, global_output_preserves_existing_file_on_failure) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    const char *report_path = "test_cli_preserved_output.txt";
    FILE *fp = fopen(report_path, "wb");
    ASSERT_NOT_NULL(fp);
    ASSERT_TRUE(fputs("sentinel-content\n", fp) >= 0);
    ASSERT_EQ(0, fclose(fp));

    char args[1024];
    snprintf(args, sizeof(args), "--output \"%s\" file info nonexistent_missing_input.nmo",
             report_path);
    cli_run_result_t missing_res = run_cli_capture(args);
    ASSERT_NOT_NULL(missing_res.output);
    ASSERT_EQ(NMO_CLI_EXIT_IO_ERROR, missing_res.exit_code);
    free(missing_res.output);

    char *after_missing = read_file_text(report_path);
    ASSERT_NOT_NULL(after_missing);
    ASSERT_STR_EQ("sentinel-content\n", after_missing);
    free(after_missing);

    snprintf(args, sizeof(args), "--output \"%s\" object show --id 99999999 \"%s\"",
             report_path, NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    cli_run_result_t lookup_res = run_cli_capture(args);
    ASSERT_NOT_NULL(lookup_res.output);
    ASSERT_NE(NMO_CLI_EXIT_SUCCESS, lookup_res.exit_code);
    free(lookup_res.output);

    char *after_lookup = read_file_text(report_path);
    ASSERT_NOT_NULL(after_lookup);
    ASSERT_STR_EQ("sentinel-content\n", after_lookup);
    free(after_lookup);

    remove(report_path);
}

/* ============================================================================
 * file stats (enhanced)
 * ============================================================================ */

TEST(cli, file_stats_text) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[512];
    snprintf(args, sizeof(args), "file stats \"%s\"", NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    char *output = run_cli(args);
    ASSERT_NOT_NULL(output);
    ASSERT_STR_CONTAINS(output, "File Statistics");
    ASSERT_STR_CONTAINS(output, "Objects");
    ASSERT_STR_CONTAINS(output, "Chunks");
    ASSERT_STR_CONTAINS(output, "Memory");
    ASSERT_STR_CONTAINS(output, "References");
    /* Performance only shown with -v */
    ASSERT_TRUE(strstr(output, "Performance") == NULL);
    free(output);
}

TEST(cli, file_stats_verbose) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[512];
    snprintf(args, sizeof(args), "-v file stats \"%s\"", NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    char *output = run_cli(args);
    ASSERT_NOT_NULL(output);
    ASSERT_STR_CONTAINS(output, "Performance");
    ASSERT_STR_CONTAINS(output, "Load Time");
    free(output);
}

TEST(cli, file_stats_json) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[512];
    snprintf(args, sizeof(args), "file stats \"%s\"", NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);

    /* Check all stat sections present in JSON */
    ASSERT_NOT_NULL(yyjson_obj_get(data, "objects"));
    ASSERT_NOT_NULL(yyjson_obj_get(data, "chunks"));
    ASSERT_NOT_NULL(yyjson_obj_get(data, "memory"));
    ASSERT_NOT_NULL(yyjson_obj_get(data, "references"));
    ASSERT_NOT_NULL(yyjson_obj_get(data, "performance"));

    /* Check memory fields */
    yyjson_val *mem = yyjson_obj_get(data, "memory");
    ASSERT_NOT_NULL(yyjson_obj_get(mem, "total_size"));
    ASSERT_NOT_NULL(yyjson_obj_get(mem, "header_size"));
    ASSERT_NOT_NULL(yyjson_obj_get(mem, "compression_ratio"));

    yyjson_doc_free(doc);
}

TEST(cli, global_yaml_format_is_rejected) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[512];
    snprintf(args, sizeof(args), "-f yaml file info \"%s\"", NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_ARG_ERROR, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "Invalid format 'yaml'");
    free(result.output);
}

TEST(cli, file_space_reports_file_and_packed_sizes) {
    TEST_REQUIRE_FIXTURE("Nop.cmo");
    const char *path = NMO_TEST_DATA_FILE("Nop.cmo");
    char args[512];
    snprintf(args, sizeof(args), "file space \"%s\"", path);
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);

    uint64_t expected_size = file_size_bytes(path);
    ASSERT_TRUE(expected_size > 0);
    ASSERT_EQ(expected_size, yyjson_get_uint(yyjson_obj_get(data, "file_size")));
    ASSERT_TRUE(yyjson_get_uint(yyjson_obj_get(data, "total_data_size")) > 0);
    ASSERT_TRUE(yyjson_get_uint(yyjson_obj_get(data, "total_pack_size")) > 0);

    yyjson_val *classes = yyjson_obj_get(data, "classes");
    ASSERT_NOT_NULL(classes);
    ASSERT_TRUE(yyjson_arr_size(classes) > 0);
    yyjson_val *first_class = yyjson_arr_get_first(classes);
    ASSERT_TRUE(yyjson_get_uint(yyjson_obj_get(first_class, "pack_size")) > 0);

    yyjson_val *top_objects = yyjson_obj_get(data, "top_objects");
    ASSERT_NOT_NULL(top_objects);
    ASSERT_TRUE(yyjson_arr_size(top_objects) > 0);
    yyjson_val *first_object = yyjson_arr_get_first(top_objects);
    ASSERT_TRUE(yyjson_get_uint(yyjson_obj_get(first_object, "pack_size")) > 0);

    yyjson_doc_free(doc);
}

TEST(cli, file_plugins_resolves_known_behavior_dependencies) {
    TEST_REQUIRE_FIXTURE("Nop.cmo");
    char args[512];
    snprintf(args, sizeof(args), "file plugins \"%s\"", NMO_TEST_DATA_FILE("Nop.cmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);

    uint64_t entry_count = yyjson_get_uint(yyjson_obj_get(data, "entry_count"));
    uint64_t missing_count = yyjson_get_uint(yyjson_obj_get(data, "missing_count"));
    ASSERT_TRUE(entry_count >= 2);
    ASSERT_TRUE(missing_count < entry_count);

    yyjson_val *entries = yyjson_obj_get(data, "entries");
    ASSERT_NOT_NULL(entries);

    int found_nop = 0;
    size_t idx, max;
    yyjson_val *entry;
    yyjson_arr_foreach(entries, idx, max, entry) {
        const char *guid = yyjson_get_str(yyjson_obj_get(entry, "guid"));
        if (guid != NULL && strcmp(guid, "{302561C4-0D282980}") == 0) {
            const char *name = yyjson_get_str(yyjson_obj_get(entry, "name"));
            ASSERT_NOT_NULL(name);
            ASSERT_STR_EQ("Nop", name);
            ASSERT_EQ(0, yyjson_get_uint(yyjson_obj_get(entry, "status_flags")));
            found_nop = 1;
            break;
        }
    }
    ASSERT_TRUE(found_nop);

    yyjson_doc_free(doc);
}

TEST(cli, file_plugins_resolves_known_manager_dependencies) {
    TEST_REQUIRE_FIXTURE("Demo/Tunnel.cmo");
    char args[512];
    snprintf(args, sizeof(args), "file plugins \"%s\"", NMO_TEST_DATA_FILE("Demo/Tunnel.cmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    yyjson_val *entries = yyjson_obj_get(data, "entries");
    ASSERT_NOT_NULL(entries);

    int found_input = 0;
    int found_collision = 0;
    size_t idx, max;
    yyjson_val *entry;
    yyjson_arr_foreach(entries, idx, max, entry) {
        const char *guid = yyjson_get_str(yyjson_obj_get(entry, "guid"));
        if (guid == NULL) {
            continue;
        }

        if (strcmp(guid, "{F787C904-00000000}") == 0 ||
            strcmp(guid, "{38244712-00000000}") == 0) {
            const char *name = yyjson_get_str(yyjson_obj_get(entry, "name"));
            const char *category_name = yyjson_get_str(yyjson_obj_get(entry, "category_name"));
            ASSERT_NOT_NULL(name);
            ASSERT_NOT_NULL(category_name);
            ASSERT_NOT_NULL(yyjson_obj_get(entry, "category"));
            ASSERT_NOT_NULL(yyjson_obj_get(entry, "required_version"));
            ASSERT_EQ(0, yyjson_get_uint(yyjson_obj_get(entry, "status_flags")));

            if (strcmp(guid, "{F787C904-00000000}") == 0) {
                ASSERT_STR_EQ("DirectX Keyboard/Mouse/Joystick Manager", name);
                ASSERT_STR_EQ("manager", category_name);
                found_input = 1;
            } else {
                ASSERT_STR_EQ("Collision Manager", name);
                ASSERT_STR_EQ("manager", category_name);
                found_collision = 1;
            }
        }
    }
    ASSERT_TRUE(found_input);
    ASSERT_TRUE(found_collision);

    yyjson_doc_free(doc);
}

TEST(cli, file_plugins_resolves_exported_plugin_dependencies) {
    TEST_REQUIRE_FIXTURE("Demo/Tunnel.cmo");
    char args[512];
    snprintf(args, sizeof(args), "file plugins \"%s\"", NMO_TEST_DATA_FILE("Demo/Tunnel.cmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    ASSERT_EQ(0, yyjson_get_uint(yyjson_obj_get(data, "missing_count")));

    yyjson_val *entries = yyjson_obj_get(data, "entries");
    ASSERT_NOT_NULL(entries);

    int found_wav_reader = 0;
    int found_lod_manager = 0;
    int found_mesh_modifiers = 0;
    int found_lod_options = 0;
    size_t idx, max;
    yyjson_val *entry;
    yyjson_arr_foreach(entries, idx, max, entry) {
        const char *guid = yyjson_get_str(yyjson_obj_get(entry, "guid"));
        if (guid == NULL) {
            continue;
        }
        const char *category_name = yyjson_get_str(yyjson_obj_get(entry, "category_name"));
        const char *name = yyjson_get_str(yyjson_obj_get(entry, "name"));

        if (strcmp(guid, "{61ABC44F-E1233343}") == 0) {
            ASSERT_STR_EQ("sound_reader", category_name);
            ASSERT_STR_EQ("Wav Sound Files", name);
            found_wav_reader = 1;
        } else if (strcmp(guid, "{314F3F83-006F0E30}") == 0) {
            ASSERT_STR_EQ("manager", category_name);
            ASSERT_STR_EQ("Level Of Detail Manager", name);
            found_lod_manager = 1;
        } else if (strcmp(guid, "{68CA037D-6BEF5E1A}") == 0) {
            ASSERT_STR_EQ("behavior", category_name);
            ASSERT_STR_EQ("Mesh Modification building blocks", name);
            found_mesh_modifiers = 1;
        } else if (strcmp(guid, "{2B557187-02027BAF}") == 0) {
            ASSERT_STR_EQ("behavior", category_name);
            ASSERT_STR_EQ("LOD Manager Options", name);
            found_lod_options = 1;
        }
    }

    ASSERT_TRUE(found_wav_reader);
    ASSERT_TRUE(found_lod_manager);
    ASSERT_TRUE(found_mesh_modifiers);
    ASSERT_TRUE(found_lod_options);

    yyjson_doc_free(doc);
}

TEST(cli, file_plugins_resolves_bbsample_plugin_dependencies) {
    TEST_REQUIRE_FIXTURE("BBSamples/3D Transformations/Activate Link.cmo");
    char args[512];
    snprintf(args, sizeof(args), "file plugins \"%s\"",
             NMO_TEST_DATA_FILE("BBSamples/3D Transformations/Activate Link.cmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    ASSERT_EQ(0, yyjson_get_uint(yyjson_obj_get(data, "missing_count")));

    yyjson_doc_free(doc);
}

TEST(cli, file_plugins_ignores_null_guid_placeholder_dependencies) {
    TEST_REQUIRE_FIXTURE("Ballance/Balls.nmo");
    char args[512];
    snprintf(args, sizeof(args), "file plugins \"%s\"", NMO_TEST_DATA_FILE("Ballance/Balls.nmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    yyjson_val *entries = yyjson_obj_get(data, "entries");
    ASSERT_NOT_NULL(entries);

    size_t idx, max;
    yyjson_val *entry;
    yyjson_arr_foreach(entries, idx, max, entry) {
        const char *guid = yyjson_get_str(yyjson_obj_get(entry, "guid"));
        ASSERT_TRUE(guid == NULL || strcmp(guid, "{00000000-00000000}") != 0);
    }

    yyjson_doc_free(doc);
}

TEST(cli, object_list_fields_json_outputs_envelope) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[512];
    snprintf(args, sizeof(args), "object list-fields 1 \"%s\"", NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);
    ASSERT_STR_EQ(json_envelope_command(doc), "object.list-fields");

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    ASSERT_EQ(1, yyjson_get_uint(yyjson_obj_get(data, "id")));
    ASSERT_NOT_NULL(yyjson_get_str(yyjson_obj_get(data, "class_name")));
    yyjson_val *fields = yyjson_obj_get(data, "fields");
    ASSERT_NOT_NULL(fields);
    ASSERT_TRUE(yyjson_arr_size(fields) > 0);

    yyjson_val *field = yyjson_arr_get_first(fields);
    ASSERT_NOT_NULL(yyjson_get_str(yyjson_obj_get(field, "name")));
    ASSERT_NOT_NULL(yyjson_get_str(yyjson_obj_get(field, "type")));
    ASSERT_NOT_NULL(yyjson_obj_get(field, "value"));

    yyjson_doc_free(doc);
}

/* ============================================================================
 * object list
 * ============================================================================ */

TEST(cli, object_list_text) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[512];
    snprintf(args, sizeof(args), "object list \"%s\"", NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    char *output = run_cli(args);
    ASSERT_NOT_NULL(output);
    ASSERT_STR_CONTAINS(output, "Objects:");
    ASSERT_STR_CONTAINS(output, "InGameCam");
    free(output);
}

TEST(cli, object_list_class_filter) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[512];
    snprintf(args, sizeof(args), "object list --class CKGroup \"%s\"", NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    char *output = run_cli(args);
    ASSERT_NOT_NULL(output);
    ASSERT_STR_CONTAINS(output, "filtered by class");
    ASSERT_STR_CONTAINS(output, "CKGroup");
    free(output);
}

TEST(cli, object_list_json) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[512];
    snprintf(args, sizeof(args), "object list \"%s\"", NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);

    const char *cmd = json_envelope_command(doc);
    ASSERT_NOT_NULL(cmd);
    ASSERT_STR_EQ(cmd, "object.list");

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);

    yyjson_val *objects = yyjson_obj_get(data, "objects");
    ASSERT_NOT_NULL(objects);
    ASSERT_TRUE(yyjson_is_arr(objects));
    ASSERT_TRUE(yyjson_arr_size(objects) > 0);

    /* Check first object has required fields */
    yyjson_val *first = yyjson_arr_get(objects, 0);
    ASSERT_NOT_NULL(first);
    ASSERT_NOT_NULL(yyjson_obj_get(first, "id"));
    ASSERT_NOT_NULL(yyjson_obj_get(first, "class_id"));

    yyjson_doc_free(doc);
}

/* ============================================================================
 * validate commands
 * ============================================================================ */

/* ============================================================================
 * removed query commands and entity commands
 * ============================================================================ */

TEST(cli, query_commands_are_not_available) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    cli_run_result_t result;
    char args[512];

    snprintf(args, sizeof(args),
             "query eval --object 520 has_target \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_NE(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_TRUE(strlen(result.output) > 0);
    free(result.output);

    snprintf(args, sizeof(args),
             "query script script.nmodsl \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_NE(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_TRUE(strlen(result.output) > 0);
    free(result.output);

    snprintf(args, sizeof(args), "query schema schema.nmodsl");
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_NE(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_TRUE(strlen(result.output) > 0);
    free(result.output);

    snprintf(args, sizeof(args),
             "query module module.nmodsl \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_NE(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_TRUE(strlen(result.output) > 0);
    free(result.output);
}

TEST(cli, entity_list_class_filter_accepts_entity_derived_class) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[512];
    snprintf(args, sizeof(args),
             "entity list --class CKCamera \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);
    ASSERT_STR_EQ(json_envelope_command(doc), "entity.list");

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    yyjson_val *count = yyjson_obj_get(data, "count");
    yyjson_val *entities = yyjson_obj_get(data, "entities");
    ASSERT_NOT_NULL(count);
    ASSERT_NOT_NULL(entities);
    ASSERT_TRUE(yyjson_get_uint(count) > 0);
    ASSERT_TRUE(yyjson_arr_size(entities) > 0);
    yyjson_doc_free(doc);
}

TEST(cli, entity_list_class_filter_non_entity_class_returns_empty_result) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[512];
    snprintf(args, sizeof(args),
             "entity list --class CKMaterial \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);
    ASSERT_STR_EQ(json_envelope_command(doc), "entity.list");

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    yyjson_val *count = yyjson_obj_get(data, "count");
    yyjson_val *entities = yyjson_obj_get(data, "entities");
    ASSERT_NOT_NULL(count);
    ASSERT_NOT_NULL(entities);
    ASSERT_TRUE(yyjson_get_uint(count) == 0);
    ASSERT_TRUE(yyjson_arr_size(entities) == 0);
    yyjson_doc_free(doc);
}

TEST(cli, validate_all_text) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[512];
    snprintf(args, sizeof(args), "validate all \"%s\"", NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    char *output = run_cli(args);
    ASSERT_NOT_NULL(output);
    ASSERT_STR_CONTAINS(output, "Objects");
    ASSERT_STR_CONTAINS(output, "Errors");
    free(output);
}

TEST(cli, validate_all_json) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[512];
    snprintf(args, sizeof(args), "validate all \"%s\"", NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);

    yyjson_val *valid = yyjson_obj_get(data, "valid");
    ASSERT_NOT_NULL(valid);
    ASSERT_TRUE(yyjson_is_bool(valid));

    yyjson_doc_free(doc);
}

TEST(cli, validate_all_output_file_text) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    const char *report_path = "test_cli_validate_all_output.txt";
    remove(report_path);

    char args[1024];
    snprintf(args, sizeof(args), "--output \"%s\" validate all \"%s\"",
             report_path, NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_EQ(result.output, "");

    char *report = read_file_text(report_path);
    ASSERT_NOT_NULL(report);
    ASSERT_STR_CONTAINS(report, "Validation Results");
    ASSERT_STR_CONTAINS(report, "Objects");
    ASSERT_STR_CONTAINS(report, "Errors");
    ASSERT_STR_CONTAINS(report, "Warnings");
    ASSERT_STR_CONTAINS(report, "Result:");

    free(report);
    free(result.output);
    remove(report_path);
}

TEST(cli, validate_all_output_file_json) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    const char *report_path = "test_cli_validate_all_output.json";
    remove(report_path);

    char args[1024];
    snprintf(args, sizeof(args), "--output \"%s\" -f json validate all \"%s\"",
             report_path, NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_EQ(result.output, "");

    char *report = read_file_text(report_path);
    ASSERT_NOT_NULL(report);
    yyjson_doc *doc = yyjson_read(report, strlen(report), 0);
    ASSERT_NOT_NULL(doc);
    ASSERT_STR_EQ(json_envelope_command(doc), "validate.all");
    ASSERT_NOT_NULL(json_envelope_data(doc));

    yyjson_doc_free(doc);
    free(report);
    free(result.output);
    remove(report_path);
}

TEST(cli, validate_structure_text) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[512];
    snprintf(args, sizeof(args), "validate structure \"%s\"", NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    char *output = run_cli(args);
    ASSERT_NOT_NULL(output);
    ASSERT_STR_CONTAINS(output, "Structure Validation");
    ASSERT_STR_CONTAINS(output, "Errors");
    free(output);
}

TEST(cli, validate_structure_fix) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[512];
    snprintf(args, sizeof(args), "validate structure --fix \"%s\"", NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    char *output = run_cli(args);
    ASSERT_NOT_NULL(output);
    /* Should run without error (Camera.nmo is valid so no fix suggestions shown) */
    ASSERT_STR_CONTAINS(output, "Structure Validation");
    free(output);
}

TEST(cli, validate_references_text) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[512];
    snprintf(args, sizeof(args), "validate references \"%s\"", NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    char *output = run_cli(args);
    ASSERT_NOT_NULL(output);
    ASSERT_STR_CONTAINS(output, "Reference Validation");
    ASSERT_STR_CONTAINS(output, "Total references");
    free(output);
}

TEST(cli, validate_references_json) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[512];
    snprintf(args, sizeof(args), "validate references \"%s\"", NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);

    ASSERT_NOT_NULL(yyjson_obj_get(data, "total_references"));
    ASSERT_NOT_NULL(yyjson_obj_get(data, "valid"));

    yyjson_doc_free(doc);
}

static bool create_dangling_reference_fixture(const char *path) {
    nmo_context_desc_t desc = {0};
    nmo_context_t *ctx = nmo_context_create(&desc);
    if (!ctx) return false;

    nmo_document_t *document = nmo_document_create(ctx, NULL);
    if (!document) {
        nmo_context_release(ctx);
        return false;
    }

    nmo_object_id_t group_id = 0;
    bool ok = false;

    if (nmo_document_internal_create_object(document, NMO_CID_GROUP, "dangling-group",
            (nmo_guid_t){0, 0}, &group_id, NULL) != NMO_OK) {
        goto cleanup;
    }

    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    nmo_object_t *group_obj = nmo_object_repository_find_by_id(repo, group_id);
    if (!group_obj || !group_obj->state) {
        goto cleanup;
    }

    nmo_group_state_t *group_state = (nmo_group_state_t *)group_obj->state;
    nmo_array_clear(&group_state->object_ids);
    if (nmo_array_reserve(&group_state->object_ids, 1) != NMO_OK) {
        goto cleanup;
    }
    nmo_ref_t *refs = NULL;
    if (nmo_array_extend(&group_state->object_ids, 1, (void **)&refs) != NMO_OK) {
        goto cleanup;
    }
    refs[0] = nmo_ref_from_raw(99999u);

    nmo_save_options_t save_opts = nmo_save_options_default();
    ok = (nmo_document_internal_save_file(document, path, &save_opts, NULL) == NMO_OK);

cleanup:
    nmo_document_release(document);
    nmo_context_release(ctx);
    return ok;
}

static bool create_typed_dangling_reference_fixture(const char *path) {
    nmo_context_t *ctx = nmo_context_create(NULL);
    if (ctx == NULL) return false;
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    if (document == NULL) {
        nmo_context_release(ctx);
        return false;
    }

    nmo_object_id_t behavior_id = 0;
    bool ok = false;
    if (nmo_document_internal_create_object(
            document, NMO_CID_BEHAVIOR, "typed-dangling-behavior",
            (nmo_guid_t){0, 0}, &behavior_id, NULL) != NMO_OK) {
        goto cleanup;
    }
    nmo_object_t *object = nmo_object_repository_find_by_id(
        nmo_document_internal_repository(document), behavior_id);
    if (object == NULL || object->state == NULL) goto cleanup;

    nmo_behavior_state_t *behavior = (nmo_behavior_state_t *)object->state;
    nmo_behavior_ref_t unresolved = {
        .ref = nmo_ref_from_raw(987654u),
        .chunk = NULL
    };
    if (nmo_array_append(&behavior->inputs, &unresolved) != NMO_OK) {
        goto cleanup;
    }
    behavior->save_flags |= CK_STATESAVE_BEHAVIORINPUTS;
    behavior->has_save_flags = true;

    nmo_save_options_t save_opts = nmo_save_options_default();
    ok = nmo_document_internal_save_file(document, path, &save_opts, NULL) == NMO_OK;

cleanup:
    nmo_document_release(document);
    nmo_context_release(ctx);
    return ok;
}

static bool create_behavior_input_parameter_fixture(const char *path) {
    nmo_context_t *ctx = nmo_context_create(NULL);
    if (ctx == NULL) return false;
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    if (document == NULL) {
        nmo_context_release(ctx);
        return false;
    }

    nmo_object_id_t input_id = 0;
    nmo_object_id_t behavior_id = 0;
    bool ok = false;
    if (nmo_document_internal_create_object(
            document, NMO_CID_PARAMETERIN, "input",
            (nmo_guid_t){0, 0}, &input_id, NULL) != NMO_OK ||
        nmo_document_internal_create_object(
            document, NMO_CID_BEHAVIOR, "behavior",
            (nmo_guid_t){0, 0}, &behavior_id, NULL) != NMO_OK) {
        goto cleanup;
    }

    nmo_object_t *object = nmo_object_repository_find_by_id(
        nmo_document_internal_repository(document), behavior_id);
    if (object == NULL || object->state == NULL) goto cleanup;

    nmo_behavior_state_t *behavior = (nmo_behavior_state_t *)object->state;
    nmo_behavior_ref_t input = nmo_behavior_ref_from_id(input_id);
    if (nmo_array_append(&behavior->in_parameters, &input) != NMO_OK) {
        goto cleanup;
    }
    behavior->save_flags |= CK_STATESAVE_BEHAVIORINPARAMS;
    behavior->has_save_flags = true;

    nmo_save_options_t save_opts = nmo_save_options_default();
    ok = nmo_document_internal_save_file(document, path, &save_opts, NULL) == NMO_OK;

cleanup:
    nmo_document_release(document);
    nmo_context_release(ctx);
    return ok;
}

static bool create_nested_dangling_reference_fixture(const char *path) {
    nmo_context_t *ctx = nmo_context_create(NULL);
    if (ctx == NULL) return false;
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    if (document == NULL) {
        nmo_context_release(ctx);
        return false;
    }

    nmo_object_id_t scene_id = 0;
    bool ok = false;
    if (nmo_document_internal_create_object(
            document, NMO_CID_SCENE, "nested-dangling-scene",
            (nmo_guid_t){0, 0}, &scene_id, NULL) != NMO_OK) {
        goto cleanup;
    }
    nmo_object_t *object = nmo_object_repository_find_by_id(
        nmo_document_internal_repository(document), scene_id);
    if (object == NULL || object->state == NULL) goto cleanup;

    nmo_scene_object_desc_t desc = {0};
    desc.ref = nmo_ref_from_raw(876543u);
    if (nmo_array_append(
            &((nmo_scene_state_t *)object->state)->object_descs,
            &desc) != NMO_OK) {
        goto cleanup;
    }

    nmo_save_options_t save_opts = nmo_save_options_default();
    ok = nmo_document_internal_save_file(document, path, &save_opts, NULL) == NMO_OK;

cleanup:
    nmo_document_release(document);
    nmo_context_release(ctx);
    return ok;
}

static bool create_skin_dangling_reference_fixture(const char *path) {
    nmo_context_t *ctx = nmo_context_create(NULL);
    if (ctx == NULL) return false;
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    if (document == NULL) {
        nmo_context_release(ctx);
        return false;
    }

    nmo_object_id_t entity_id = 0;
    bool ok = false;
    if (nmo_document_internal_create_object(
            document, NMO_CID_3DENTITY, "skin-dangling-entity",
            (nmo_guid_t){0, 0}, &entity_id, NULL) != NMO_OK) {
        goto cleanup;
    }
    nmo_object_t *object = nmo_object_repository_find_by_id(
        nmo_document_internal_repository(document), entity_id);
    if (object == NULL || object->state == NULL) goto cleanup;

    nmo_3dentity_skin_bone_t bone = {0};
    nmo_3dentity_skin_t skin = {0};
    bone.bone = nmo_ref_from_raw(765432u);
    skin.bone_count = 1;
    skin.bones = &bone;
    nmo_3dentity_state_t *state = (nmo_3dentity_state_t *)object->state;
    state->skin = &skin;

    nmo_save_options_t save_opts = nmo_save_options_default();
    ok = nmo_document_internal_save_file(document, path, &save_opts, NULL) == NMO_OK;
    state->skin = NULL;

cleanup:
    nmo_document_release(document);
    nmo_context_release(ctx);
    return ok;
}

static bool create_dataarray_dangling_reference_fixture(const char *path) {
    nmo_context_t *ctx = nmo_context_create(NULL);
    if (ctx == NULL) return false;
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    if (document == NULL) {
        nmo_context_release(ctx);
        return false;
    }

    nmo_object_id_t dataarray_id = 0;
    bool ok = false;
    if (nmo_document_internal_create_object(
            document, NMO_CID_DATAARRAY, "dataarray-dangling-object",
            (nmo_guid_t){0, 0}, &dataarray_id, NULL) != NMO_OK) {
        goto cleanup;
    }
    nmo_object_t *object = nmo_object_repository_find_by_id(
        nmo_document_internal_repository(document), dataarray_id);
    if (object == NULL || object->state == NULL) goto cleanup;

    nmo_dataarray_column_format_t format = {
        .name = "object",
        .type = CKARRAYTYPE_OBJECT,
    };
    nmo_dataarray_cell_t cell = {0};
    cell.object_ref = nmo_ref_from_raw(654321u);
    nmo_dataarray_row_t row = {
        .column_count = 1,
        .cells = &cell,
    };
    nmo_dataarray_state_t *state = (nmo_dataarray_state_t *)object->state;
    state->column_count = 1;
    state->column_formats = &format;
    state->row_count = 1;
    state->rows = &row;

    nmo_save_options_t save_opts = nmo_save_options_default();
    ok = nmo_document_internal_save_file(document, path, &save_opts, NULL) == NMO_OK;

cleanup:
    nmo_document_release(document);
    nmo_context_release(ctx);
    return ok;
}

static bool create_class_mismatch_reference_fixture(const char *path) {
    nmo_context_t *ctx = nmo_context_create(NULL);
    if (ctx == NULL) return false;
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    if (document == NULL) {
        nmo_context_release(ctx);
        return false;
    }

    nmo_object_id_t entity_id = 0;
    nmo_object_id_t material_id = 0;
    bool ok = false;
    if (nmo_document_internal_create_object(
            document, NMO_CID_3DENTITY, "mismatched-entity",
            (nmo_guid_t){0, 0}, &entity_id, NULL) != NMO_OK ||
        nmo_document_internal_create_object(
            document, NMO_CID_MATERIAL, "not-a-mesh",
            (nmo_guid_t){0, 0}, &material_id, NULL) != NMO_OK) {
        goto cleanup;
    }
    nmo_object_t *entity = nmo_object_repository_find_by_id(
        nmo_document_internal_repository(document), entity_id);
    if (entity == NULL || entity->state == NULL) goto cleanup;
    ((nmo_3dentity_state_t *)entity->state)->current_mesh =
        nmo_ref_from_id(material_id);

    nmo_save_options_t save_opts = nmo_save_options_default();
    ok = nmo_document_internal_save_file(document, path, &save_opts, NULL) == NMO_OK;

cleanup:
    nmo_document_release(document);
    nmo_context_release(ctx);
    return ok;
}

static bool create_typed_scalar_class_mismatch_fixture(const char *path) {
    nmo_context_t *ctx = nmo_context_create(NULL);
    if (ctx == NULL) return false;
    nmo_document_t *document = nmo_document_create(ctx, NULL);
    if (document == NULL) {
        nmo_context_release(ctx);
        return false;
    }

    nmo_object_id_t material_id = 0;
    nmo_object_id_t camera_id = 0;
    bool ok = false;
    if (nmo_document_internal_create_object(
            document, NMO_CID_MATERIAL, "not-an-entity",
            (nmo_guid_t){0, 0}, &material_id, NULL) != NMO_OK ||
        nmo_document_internal_create_object(
            document, NMO_CID_TARGETCAMERA, "mismatched-target-camera",
            (nmo_guid_t){0, 0}, &camera_id, NULL) != NMO_OK) {
        goto cleanup;
    }

    nmo_object_t *camera = nmo_object_repository_find_by_id(
        nmo_document_internal_repository(document), camera_id);
    if (camera == NULL || camera->state == NULL) goto cleanup;
    nmo_targetcamera_state_t *state =
        (nmo_targetcamera_state_t *)camera->state;
    state->has_target = 1;
    state->target = nmo_ref_from_id(material_id);

    nmo_save_options_t save_opts = nmo_save_options_default();
    ok = nmo_document_internal_save_file(document, path, &save_opts, NULL) == NMO_OK;

cleanup:
    nmo_document_release(document);
    nmo_context_release(ctx);
    return ok;
}

TEST(cli, validate_references_strict_scans_before_failing) {
    const char *fixture = "test_validate_refs_dangling.nmo";
    remove(fixture);

    ASSERT_TRUE(create_dangling_reference_fixture(fixture));

    char args[512];
    snprintf(args, sizeof(args), "--strict validate references \"%s\"", fixture);
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_STRICT_FAILURE, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "Reference Validation");
    ASSERT_STR_CONTAINS(result.output, "Broken references found");

    free(result.output);
    remove(fixture);
}

TEST(cli, validate_references_reports_typed_unresolved_refs) {
    const char *fixture = "test_validate_refs_typed_dangling.nmo";
    remove(fixture);
    ASSERT_TRUE(create_typed_dangling_reference_fixture(fixture));

    char args[512];
    snprintf(args, sizeof(args), "validate references \"%s\"", fixture);
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "inputs[0]");
    ASSERT_STR_CONTAINS(result.output, "987654");
    ASSERT_STR_CONTAINS(result.output, "unresolved");

    free(result.output);
    remove(fixture);
}

TEST(cli, validate_references_reports_nested_unresolved_refs) {
    const char *fixture = "test_validate_refs_nested_dangling.nmo";
    remove(fixture);
    ASSERT_TRUE(create_nested_dangling_reference_fixture(fixture));

    char args[512];
    snprintf(args, sizeof(args), "validate references \"%s\"", fixture);
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "object_descs[0]");
    ASSERT_STR_CONTAINS(result.output, "876543");
    ASSERT_STR_CONTAINS(result.output, "unresolved");

    free(result.output);
    remove(fixture);
}

TEST(cli, validate_references_reports_skin_bone_unresolved_refs) {
    const char *fixture = "test_validate_refs_skin_dangling.nmo";
    remove(fixture);
    ASSERT_TRUE(create_skin_dangling_reference_fixture(fixture));

    char args[512];
    snprintf(args, sizeof(args), "validate references \"%s\"", fixture);
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "skin.bones[0]");
    ASSERT_STR_CONTAINS(result.output, "765432");
    ASSERT_STR_CONTAINS(result.output, "unresolved");

    free(result.output);
    remove(fixture);
}

TEST(cli, validate_references_reports_dataarray_unresolved_refs) {
    const char *fixture = "test_validate_refs_dataarray_dangling.nmo";
    remove(fixture);
    ASSERT_TRUE(create_dataarray_dangling_reference_fixture(fixture));

    char args[512];
    snprintf(args, sizeof(args), "validate references \"%s\"", fixture);
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "rows[0]");
    ASSERT_STR_CONTAINS(result.output, "654321");
    ASSERT_STR_CONTAINS(result.output, "unresolved");

    free(result.output);
    remove(fixture);
}

TEST(cli, validate_references_normalize_saves_distinct_clean_output) {
    const char *fixture = "test_validate_refs_normalize_input.nmo";
    const char *output = "test_validate_refs_normalize_output.nmo";
    remove(fixture);
    remove(output);
    ASSERT_TRUE(create_typed_dangling_reference_fixture(fixture));

    char args[768];
    snprintf(args, sizeof(args),
             "validate references --normalize -o \"%s\" \"%s\"",
             output, fixture);
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "Normalized references: 1");
    ASSERT_TRUE(file_exists(output));
    free(result.output);

    snprintf(args, sizeof(args), "validate references \"%s\"", output);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "All references valid");
    free(result.output);

    snprintf(args, sizeof(args), "validate references \"%s\"", fixture);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "987654");
    ASSERT_STR_CONTAINS(result.output, "unresolved");
    free(result.output);

    remove(fixture);
    remove(output);
}

TEST(cli, validate_references_normalize_preserves_clean_chunks) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    const char *fixture = NMO_TEST_DATA_FILE("Ballance/base.cmo");
    const char *output = "test_validate_refs_normalize_clean_output.cmo";
    remove(output);

    char args[768];
    snprintf(args, sizeof(args),
             "validate references --normalize -o \"%s\" \"%s\"",
             output, fixture);
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "Normalized references: 0");
    free(result.output);

    snprintf(args, sizeof(args), "diff chunks \"%s\" \"%s\"",
             fixture, output);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "Chunks are identical");
    free(result.output);

    /* Normalization must keep the source file's write mode. The reference
     * base.cmo is WHOLE_COMPRESSED; other builds of the same file also carry
     * FOR_VIEWER, so compare against the source header instead of a constant. */
    snprintf(args, sizeof(args), "-f json file header \"%s\"", fixture);
    yyjson_doc *source_doc = run_cli_json(args);
    ASSERT_NOT_NULL(source_doc);
    yyjson_val *source_data = json_envelope_data(source_doc);
    ASSERT_NOT_NULL(source_data);
    uint64_t source_mode = yyjson_get_uint(yyjson_obj_get(source_data, "file_write_mode"));
    ASSERT_TRUE((source_mode & NMO_FILE_WRITE_WHOLE_COMPRESSED) != 0);
    yyjson_doc_free(source_doc);

    snprintf(args, sizeof(args), "-f json file header \"%s\"", output);
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);
    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    ASSERT_EQ(source_mode, yyjson_get_uint(yyjson_obj_get(data, "file_write_mode")));
    yyjson_doc_free(doc);

    ASSERT_EQ(0, remove(output));
}

TEST(cli, validate_references_normalize_preserves_uncompressed_mode) {
    TEST_REQUIRE_FIXTURE("TechnicalSamples/VSL/Documentation samples/Hello World.cmo");
    const char *fixture = NMO_TEST_DATA_FILE(
        "TechnicalSamples/VSL/Documentation samples/Hello World.cmo");
    const char *output = "test_validate_refs_normalize_uncompressed_output.cmo";
    remove(output);

    char args[768];
    snprintf(args, sizeof(args),
             "validate references --normalize -o \"%s\" \"%s\"",
             output, fixture);
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "Normalized references: 0");
    free(result.output);

    snprintf(args, sizeof(args), "-f json file header \"%s\"", output);
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);
    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    ASSERT_EQ(NMO_FILE_WRITE_UNCOMPRESSED,
              yyjson_get_uint(yyjson_obj_get(data, "file_write_mode")));
    yyjson_doc_free(doc);

    ASSERT_EQ(0, remove(output));
}

TEST(cli, validate_references_normalize_rejects_input_overwrite) {
    const char *fixture = "test_validate_refs_normalize_same_file.nmo";
    remove(fixture);
    ASSERT_TRUE(create_typed_dangling_reference_fixture(fixture));

    char args[768];
    snprintf(args, sizeof(args),
             "validate references --normalize -o \"%s\" \"%s\"",
             fixture, fixture);
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_ARG_ERROR, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "must write to a different file");
    free(result.output);

    snprintf(args, sizeof(args), "validate references \"%s\"", fixture);
    result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "987654");
    free(result.output);

    remove(fixture);
}

TEST(cli, validate_references_reports_raw_field_class_mismatch) {
    const char *fixture = "test_validate_refs_class_mismatch.nmo";
    remove(fixture);
    ASSERT_TRUE(create_class_mismatch_reference_fixture(fixture));

    char args[512];
    snprintf(args, sizeof(args), "validate references \"%s\"", fixture);
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "current_mesh");
    ASSERT_STR_CONTAINS(result.output, "class_mismatch");

    free(result.output);
    remove(fixture);
}

TEST(cli, validate_references_reports_typed_scalar_class_mismatch) {
    const char *fixture = "test_validate_refs_typed_scalar_mismatch.nmo";
    remove(fixture);
    ASSERT_TRUE(create_typed_scalar_class_mismatch_fixture(fixture));

    char args[512];
    snprintf(args, sizeof(args), "validate references \"%s\"", fixture);
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "target[0]");
    ASSERT_STR_CONTAINS(result.output, "class_mismatch");

    free(result.output);
    remove(fixture);
}

TEST(cli, validate_references_accepts_behavior_input_parameters) {
    const char *fixture = "test_validate_refs_behavior_input.nmo";
    remove(fixture);
    ASSERT_TRUE(create_behavior_input_parameter_fixture(fixture));

    char args[512];
    snprintf(args, sizeof(args), "validate references \"%s\"", fixture);
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "All references valid");

    free(result.output);
    remove(fixture);
}

/* ============================================================================
 * type commands
 * ============================================================================ */

TEST(cli, type_list_text) {
    char *output = run_cli("type list");
    ASSERT_NOT_NULL(output);
    /* Should list registered types */
    ASSERT_STR_CONTAINS(output, "CKObject");
    free(output);
}

TEST(cli, type_list_json) {
    yyjson_doc *doc = run_cli_json("type list");
    ASSERT_NOT_NULL(doc);

    const char *cmd = json_envelope_command(doc);
    ASSERT_NOT_NULL(cmd);
    ASSERT_STR_EQ(cmd, "type.list");

    yyjson_doc_free(doc);
}

TEST(cli, type_class_tree_text) {
    cli_run_result_t result = run_cli_capture("type class-tree");
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "Class Tree:");
    ASSERT_STR_CONTAINS(result.output, "CKObject");

    free(result.output);
}

/* ============================================================================
 * batch processing
 * ============================================================================ */

TEST(cli, batch_file_info) {
    TEST_REQUIRE_FIXTURE("Ballance/Balls.nmo");
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[1024];
    snprintf(args, sizeof(args),
             "--batch file info \"%s\" \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/Camera.nmo"),
             NMO_TEST_DATA_FILE("Ballance/Balls.nmo"));
    char *output = run_cli(args);
    ASSERT_NOT_NULL(output);
    ASSERT_STR_CONTAINS(output, "Camera.nmo");
    ASSERT_STR_CONTAINS(output, "Balls.nmo");
    ASSERT_STR_CONTAINS(output, "Batch Summary");
    free(output);
}

TEST(cli, batch_file_info_json) {
    TEST_REQUIRE_FIXTURE("Ballance/Balls.nmo");
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[1024];
    snprintf(args, sizeof(args),
             "--batch file info \"%s\" \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/Camera.nmo"),
             NMO_TEST_DATA_FILE("Ballance/Balls.nmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);

    yyjson_val *root = yyjson_doc_get_root(doc);
    ASSERT_NOT_NULL(root);

    /* Batch JSON has results/summary at root level */
    yyjson_val *results = yyjson_obj_get(root, "results");
    ASSERT_NOT_NULL(results);
    ASSERT_TRUE(yyjson_is_arr(results));
    ASSERT_TRUE(yyjson_arr_size(results) == 2);

    yyjson_val *summary = yyjson_obj_get(root, "summary");
    ASSERT_NOT_NULL(summary);

    /* Check batch_mode flag */
    yyjson_val *batch_mode = yyjson_obj_get(root, "batch_mode");
    ASSERT_NOT_NULL(batch_mode);
    ASSERT_TRUE(yyjson_get_bool(batch_mode));

    yyjson_doc_free(doc);
}

TEST(cli, batch_validate_all) {
    TEST_REQUIRE_FIXTURE("Ballance/Balls.nmo");
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[1024];
    snprintf(args, sizeof(args),
             "--batch validate all \"%s\" \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/Camera.nmo"),
             NMO_TEST_DATA_FILE("Ballance/Balls.nmo"));
    char *output = run_cli(args);
    ASSERT_NOT_NULL(output);
    ASSERT_STR_CONTAINS(output, "Camera.nmo");
    ASSERT_STR_CONTAINS(output, "Balls.nmo");
    free(output);
}

TEST(cli, batch_file_info_output_file_text) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    TEST_REQUIRE_FIXTURE("Ballance/Menu.nmo");
    const char *report_path = "test_cli_batch_file_info_output.txt";
    remove(report_path);

    char args[1024];
    snprintf(args, sizeof(args), "--output \"%s\" --batch file info \"%s\" \"%s\"",
             report_path, NMO_TEST_DATA_FILE("Ballance/Camera.nmo"), NMO_TEST_DATA_FILE("Ballance/Menu.nmo"));
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_EQ(result.output, "");

    char *report = read_file_text(report_path);
    ASSERT_NOT_NULL(report);
    ASSERT_STR_CONTAINS(report, "--- [1/2]");
    ASSERT_STR_CONTAINS(report, "--- [2/2]");
    ASSERT_STR_CONTAINS(report, "Objects");
    ASSERT_STR_CONTAINS(report, "=== Batch Summary ===");

    free(report);
    free(result.output);
    remove(report_path);
}

TEST(cli, batch_validate_all_output_file_text) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    TEST_REQUIRE_FIXTURE("Ballance/Menu.nmo");
    const char *report_path = "test_cli_batch_validate_all_output.txt";
    remove(report_path);

    char args[1024];
    snprintf(args, sizeof(args), "--output \"%s\" --batch validate all \"%s\" \"%s\"",
             report_path, NMO_TEST_DATA_FILE("Ballance/Camera.nmo"), NMO_TEST_DATA_FILE("Ballance/Menu.nmo"));
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_EQ(result.output, "");

    char *report = read_file_text(report_path);
    ASSERT_NOT_NULL(report);
    ASSERT_STR_CONTAINS(report, "--- [1/2]");
    ASSERT_STR_CONTAINS(report, "--- [2/2]");
    ASSERT_STR_CONTAINS(report, "Result:");
    ASSERT_STR_CONTAINS(report, "=== Batch Summary ===");

    free(report);
    free(result.output);
    remove(report_path);
}

TEST(cli, convert_version_output_file_text) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    const char *report_path = "test_cli_convert_version_output.txt";
    remove(report_path);

    char args[1024];
    snprintf(args, sizeof(args), "--output \"%s\" convert version \"%s\"",
             report_path, NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_EQ(result.output, "");

    char *report = read_file_text(report_path);
    ASSERT_NOT_NULL(report);
    ASSERT_STR_CONTAINS(report, "File version:");
    ASSERT_STR_CONTAINS(report, "CK version:");
    ASSERT_STR_CONTAINS(report, "Manager count:");

    free(report);
    free(result.output);
    remove(report_path);
}

TEST(cli, convert_version_output_file_json) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    const char *report_path = "test_cli_convert_version_output.json";
    remove(report_path);

    char args[1024];
    snprintf(args, sizeof(args), "--output \"%s\" -f json convert version \"%s\"",
             report_path, NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_EQ(result.output, "");

    char *report = read_file_text(report_path);
    ASSERT_NOT_NULL(report);
    yyjson_doc *doc = yyjson_read(report, strlen(report), 0);
    ASSERT_NOT_NULL(doc);
    ASSERT_STR_EQ(json_envelope_command(doc), "convert.version");
    ASSERT_NOT_NULL(json_envelope_data(doc));

    yyjson_doc_free(doc);
    free(report);
    free(result.output);
    remove(report_path);
}

TEST(cli, convert_version_fast_save_json_reports_durability) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    const char *report_path = "test_cli_convert_version_fast_report.json";
    const char *save_path = "test_cli_convert_version_fast_output.nmo";
    remove(report_path);
    remove(save_path);

    char args[1024];
    snprintf(args, sizeof(args),
             "--output \"%s\" -f json convert version --fast-save -o \"%s\" \"%s\"",
             report_path, save_path, NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_EQ(result.output, "");
    ASSERT_TRUE(file_exists(save_path));

    char *report = read_file_text(report_path);
    ASSERT_NOT_NULL(report);
    yyjson_doc *doc = yyjson_read(report, strlen(report), 0);
    ASSERT_NOT_NULL(doc);
    ASSERT_STR_EQ(json_envelope_command(doc), "convert.version");
    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    ASSERT_STR_EQ(yyjson_get_str(yyjson_obj_get(data, "save_durability")), "fast");
    ASSERT_EQ(8u, (unsigned)yyjson_get_uint(yyjson_obj_get(data, "from_version")));
    ASSERT_EQ(8u, (unsigned)yyjson_get_uint(yyjson_obj_get(data, "to_version")));

    yyjson_doc_free(doc);
    free(report);
    free(result.output);
    remove(report_path);
    remove(save_path);
}

/* libnmo writes version 8 only: another target is refused, nothing saved */
TEST(cli, convert_version_refuses_a_target_other_than_8) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    const char *save_path = "test_cli_convert_version_to_7.nmo";
    remove(save_path);
    cli_run_result_t result = run_cli_capture(
        "convert version --to 7 -o test_cli_convert_version_to_7.nmo \""
        NMO_TEST_DATA_FILE("Ballance/Camera.nmo") "\"");
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_ARG_ERROR, result.exit_code);
    ASSERT_TRUE(strstr(result.output, "version 8 only") != NULL);
    ASSERT_FALSE(file_exists(save_path));
    free(result.output);
}

TEST(cli, convert_copy_output_and_report_files) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    const char *report_path = "test_cli_convert_copy_report.txt";
    const char *save_path = "test_cli_convert_copy_output.nmo";
    remove(report_path);
    remove(save_path);

    char args[1024];
    snprintf(args, sizeof(args), "--output \"%s\" convert copy -o \"%s\" \"%s\"",
             report_path, save_path, NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_EQ(result.output, "");
    ASSERT_TRUE(file_exists(save_path));

    char *report = read_file_text(report_path);
    ASSERT_NOT_NULL(report);
    ASSERT_STR_CONTAINS(report, "Saved to");
    ASSERT_STR_CONTAINS(report, save_path);

    free(report);
    free(result.output);
    remove(report_path);
    remove(save_path);
}

TEST(cli, convert_copy_fast_save_json_reports_durability) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    const char *report_path = "test_cli_convert_copy_fast_report.json";
    const char *save_path = "test_cli_convert_copy_fast_output.nmo";
    remove(report_path);
    remove(save_path);

    char args[1024];
    snprintf(args, sizeof(args),
             "--output \"%s\" -f json convert copy --fast-save -o \"%s\" \"%s\"",
             report_path, save_path, NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_EQ(result.output, "");
    ASSERT_TRUE(file_exists(save_path));

    char *report = read_file_text(report_path);
    ASSERT_NOT_NULL(report);
    yyjson_doc *doc = yyjson_read(report, strlen(report), 0);
    ASSERT_NOT_NULL(doc);
    ASSERT_STR_EQ(json_envelope_command(doc), "convert.copy");
    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    ASSERT_STR_EQ(yyjson_get_str(yyjson_obj_get(data, "save_durability")), "fast");

    yyjson_doc_free(doc);
    free(report);
    free(result.output);
    remove(report_path);
    remove(save_path);
}

TEST(cli, convert_merge_option_values_not_treated_as_files) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    TEST_REQUIRE_FIXTURE("Ballance/Menu.nmo");
    const char *report_path = "test_cli_convert_merge_report.txt";
    const char *save_path = "test_cli_convert_merge_output.nmo";
    remove(report_path);
    remove(save_path);

    char args[1024];
    snprintf(args, sizeof(args),
             "--output \"%s\" convert merge -o \"%s\" \"%s\" \"%s\"",
             report_path, save_path,
             NMO_TEST_DATA_FILE("Ballance/Camera.nmo"),
             NMO_TEST_DATA_FILE("Ballance/Menu.nmo"));
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_EQ(result.output, "");
    ASSERT_TRUE(file_exists(save_path));

    char *report = read_file_text(report_path);
    ASSERT_NOT_NULL(report);
    ASSERT_STR_CONTAINS(report, "Copied");
    ASSERT_STR_CONTAINS(report, "Saved to");

    free(report);
    free(result.output);
    remove(report_path);
    remove(save_path);
}

TEST(cli, diff_chunks_object_option_value_not_treated_as_file) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[1024];
    snprintf(args, sizeof(args),
             "diff chunks --object 1 \"%s\" \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/Camera.nmo"),
             NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "Chunk Comparison");
    ASSERT_STR_CONTAINS(result.output, "File 1");
    ASSERT_STR_CONTAINS(result.output, "File 2");
    free(result.output);
}

TEST(cli, file_info_output_open_failure) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    const char *report_path = "test_cli_missing_dir_a8d74e/report.txt";
    char args[1024];
    snprintf(args, sizeof(args), "--output \"%s\" file info \"%s\"",
             report_path, NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_IO_ERROR, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "Cannot open");
    free(result.output);
}

TEST(cli, validate_all_output_open_failure) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    const char *report_path = "test_cli_missing_dir_b19c52/report.txt";
    char args[1024];
    snprintf(args, sizeof(args), "--output \"%s\" validate all \"%s\"",
             report_path, NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_IO_ERROR, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "Cannot open");
    free(result.output);
}

TEST(cli, convert_copy_output_open_failure) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    const char *report_path = "test_cli_missing_dir_c27d1f/report.txt";
    const char *save_path = "test_cli_convert_copy_fail_output.nmo";
    remove(save_path);

    char args[1024];
    snprintf(args, sizeof(args), "--output \"%s\" convert copy -o \"%s\" \"%s\"",
             report_path, save_path, NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_IO_ERROR, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "Cannot open");
    ASSERT_FALSE(file_exists(save_path));

    free(result.output);
    remove(save_path);
}

/* ============================================================================
 * object list SIZE column
 * ============================================================================ */

TEST(cli, object_list_has_size_json) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[512];
    snprintf(args, sizeof(args), "object list \"%s\"", NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    yyjson_val *objects = yyjson_obj_get(data, "objects");
    ASSERT_NOT_NULL(objects);
    ASSERT_TRUE(yyjson_arr_size(objects) > 0);

    yyjson_val *first = yyjson_arr_get_first(objects);
    ASSERT_NOT_NULL(first);
    yyjson_val *size_val = yyjson_obj_get(first, "size");
    ASSERT_NOT_NULL(size_val);
    ASSERT_TRUE(yyjson_is_uint(size_val));

    yyjson_doc_free(doc);
}

TEST(cli, object_list_has_size_text) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[512];
    snprintf(args, sizeof(args), "object list \"%s\"", NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    char *output = run_cli(args);
    ASSERT_NOT_NULL(output);

    ASSERT_STR_CONTAINS(output, "SIZE");
    ASSERT_STR_CONTAINS(output, "ID");
    ASSERT_STR_CONTAINS(output, "CLASS");
    ASSERT_STR_CONTAINS(output, "NAME");

    free(output);
}

/* ============================================================================
 * object list --sort / --top / --reverse
 * ============================================================================ */

TEST(cli, object_list_sort_by_size_json) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[512];
    snprintf(args, sizeof(args), "object list --sort=size --reverse \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);

    yyjson_val *data = json_envelope_data(doc);
    yyjson_val *objects = yyjson_obj_get(data, "objects");
    size_t count = yyjson_arr_size(objects);
    ASSERT_TRUE(count >= 2);

    uint64_t prev_size = UINT64_MAX;
    size_t idx, max;
    yyjson_val *obj;
    yyjson_arr_foreach(objects, idx, max, obj) {
        uint64_t sz = yyjson_get_uint(yyjson_obj_get(obj, "size"));
        ASSERT_TRUE(sz <= prev_size);
        prev_size = sz;
    }

    yyjson_doc_free(doc);
}

TEST(cli, object_list_top_limits_output) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[512];
    snprintf(args, sizeof(args), "object list --top 3 \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);

    yyjson_val *data = json_envelope_data(doc);
    yyjson_val *objects = yyjson_obj_get(data, "objects");
    ASSERT_TRUE(yyjson_arr_size(objects) == 3);

    yyjson_doc_free(doc);
}

TEST(cli, object_list_sort_and_top_combined) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[512];
    snprintf(args, sizeof(args), "object list --sort=size --reverse --top 5 \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);

    yyjson_val *data = json_envelope_data(doc);
    yyjson_val *objects = yyjson_obj_get(data, "objects");
    ASSERT_TRUE(yyjson_arr_size(objects) <= 5);

    uint64_t prev_size = UINT64_MAX;
    size_t idx, max;
    yyjson_val *obj;
    yyjson_arr_foreach(objects, idx, max, obj) {
        uint64_t sz = yyjson_get_uint(yyjson_obj_get(obj, "size"));
        ASSERT_TRUE(sz <= prev_size);
        prev_size = sz;
    }

    yyjson_doc_free(doc);
}

/* ============================================================================
 * file classes SIZE columns and --sort
 * ============================================================================ */

TEST(cli, file_classes_has_size_json) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[512];
    snprintf(args, sizeof(args), "file classes \"%s\"", NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);
    yyjson_val *data = json_envelope_data(doc);
    yyjson_val *classes = yyjson_obj_get(data, "classes");
    ASSERT_NOT_NULL(classes);
    ASSERT_TRUE(yyjson_arr_size(classes) > 0);
    yyjson_val *first = yyjson_arr_get_first(classes);
    ASSERT_NOT_NULL(yyjson_obj_get(first, "total_size"));
    ASSERT_NOT_NULL(yyjson_obj_get(first, "avg_size"));
    ASSERT_NOT_NULL(yyjson_obj_get(first, "percentage"));
    yyjson_doc_free(doc);
}

TEST(cli, file_classes_sort_by_size) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[512];
    snprintf(args, sizeof(args), "file classes --sort=size \"%s\"", NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);
    yyjson_val *data = json_envelope_data(doc);
    yyjson_val *classes = yyjson_obj_get(data, "classes");
    size_t count = yyjson_arr_size(classes);
    ASSERT_TRUE(count >= 2);
    uint64_t prev = UINT64_MAX;
    size_t idx, max;
    yyjson_val *cls;
    yyjson_arr_foreach(classes, idx, max, cls) {
        uint64_t sz = yyjson_get_uint(yyjson_obj_get(cls, "total_size"));
        ASSERT_TRUE(sz <= prev);
        prev = sz;
    }
    yyjson_doc_free(doc);
}

/* ============================================================================
 * resource list --sort
 * ============================================================================ */

TEST(cli, resource_list_sort_by_size) {
    TEST_REQUIRE_FIXTURE("Ballance/Balls.nmo");
    char args[512];
    snprintf(args, sizeof(args), "resource list --sort=size \"%s\"", NMO_TEST_DATA_FILE("Ballance/Balls.nmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);
    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    yyjson_val *resources = yyjson_obj_get(data, "resources");
    if (resources && yyjson_arr_size(resources) >= 2) {
        uint64_t prev = UINT64_MAX;
        size_t idx, max;
        yyjson_val *res;
        yyjson_arr_foreach(resources, idx, max, res) {
            uint64_t sz = yyjson_get_uint(yyjson_obj_get(res, "size"));
            ASSERT_TRUE(sz <= prev);
            prev = sz;
        }
    }
    yyjson_doc_free(doc);
}

TEST(cli, texture_list_uses_slot_dimensions_when_reader_dimensions_missing) {
    TEST_REQUIRE_FIXTURE("Demo/Tunnel.cmo");
    char args[512];
    snprintf(args, sizeof(args), "texture list \"%s\"", NMO_TEST_DATA_FILE("Demo/Tunnel.cmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    yyjson_val *textures = yyjson_obj_get(data, "textures");
    ASSERT_NOT_NULL(textures);

    int found = 0;
    size_t idx, max;
    yyjson_val *tex;
    yyjson_arr_foreach(textures, idx, max, tex) {
        if (yyjson_get_uint(yyjson_obj_get(tex, "id")) == 783) {
            ASSERT_EQ(256, yyjson_get_uint(yyjson_obj_get(tex, "width")));
            ASSERT_EQ(256, yyjson_get_uint(yyjson_obj_get(tex, "height")));
            found = 1;
            break;
        }
    }
    ASSERT_TRUE(found);
    yyjson_doc_free(doc);
}

TEST(cli, texture_show_accepts_exact_name_selector) {
    TEST_REQUIRE_FIXTURE("Ballance/Balls.nmo");
    char args[512];
    snprintf(args, sizeof(args),
             "texture show --name BallWood.bmp \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/Balls.nmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    ASSERT_EQ(2030, yyjson_get_uint(yyjson_obj_get(data, "id")));
    ASSERT_STR_EQ("BallWood.bmp", yyjson_get_str(yyjson_obj_get(data, "name")));

    yyjson_doc_free(doc);
}

TEST(cli, texture_show_name_selector_reports_missing_texture) {
    TEST_REQUIRE_FIXTURE("Ballance/Balls.nmo");
    char args[512];
    snprintf(args, sizeof(args),
             "texture show --name DefinitelyMissingTexture \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/Balls.nmo"));
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_NE(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "Texture 'DefinitelyMissingTexture' not found");
    free(result.output);
}

TEST(cli, texture_show_reports_raw_slot_channels) {
    TEST_REQUIRE_FIXTURE("TechnicalSamples/VSL/Samples/MipMap.cmo");
    char args[512];
    snprintf(args, sizeof(args),
             "texture show --id 42 \"%s\"",
             NMO_TEST_DATA_FILE("TechnicalSamples/VSL/Samples/MipMap.cmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    ASSERT_EQ(42, yyjson_get_uint(yyjson_obj_get(data, "id")));
    ASSERT_STR_EQ("CheckBoard1", yyjson_get_str(yyjson_obj_get(data, "name")));
    ASSERT_STR_EQ("raw", yyjson_get_str(yyjson_obj_get(data, "bitmap_kind")));
    ASSERT_STR_EQ("use_global", yyjson_get_str(yyjson_obj_get(data, "save_options")));
    ASSERT_EQ(1, yyjson_get_uint(yyjson_obj_get(data, "slot_count")));

    yyjson_val *slots = yyjson_obj_get(data, "slots");
    ASSERT_NOT_NULL(slots);
    yyjson_val *slot = yyjson_arr_get_first(slots);
    ASSERT_NOT_NULL(slot);
    ASSERT_STR_EQ("raw", yyjson_get_str(yyjson_obj_get(slot, "type")));
    ASSERT_EQ(64, yyjson_get_uint(yyjson_obj_get(slot, "width")));
    ASSERT_EQ(64, yyjson_get_uint(yyjson_obj_get(slot, "height")));
    ASSERT_EQ(32, yyjson_get_uint(yyjson_obj_get(slot, "bits_per_pixel")));
    ASSERT_EQ(4096, yyjson_get_uint(yyjson_obj_get(slot, "red_size")));
    ASSERT_EQ(4096, yyjson_get_uint(yyjson_obj_get(slot, "green_size")));
    ASSERT_EQ(4096, yyjson_get_uint(yyjson_obj_get(slot, "blue_size")));
    ASSERT_EQ(4096, yyjson_get_uint(yyjson_obj_get(slot, "alpha_size")));

    yyjson_doc_free(doc);
}

TEST(cli, texture_extract_decodes_raw_slot) {
    TEST_REQUIRE_FIXTURE("TechnicalSamples/VSL/Samples/MipMap.cmo");
    make_dir("test_cli_tmp_raw_extract");
    remove("test_cli_tmp_raw_extract/CheckBoard1_42.png");

    char args[512];
    snprintf(args, sizeof(args),
             "texture extract --id 42 --out-dir \"test_cli_tmp_raw_extract\" --overwrite \"%s\"",
             NMO_TEST_DATA_FILE("TechnicalSamples/VSL/Samples/MipMap.cmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    ASSERT_EQ(1, yyjson_get_uint(yyjson_obj_get(data, "extracted")));
    ASSERT_EQ(0, yyjson_get_uint(yyjson_obj_get(data, "skipped")));
    ASSERT_EQ(0, yyjson_get_uint(yyjson_obj_get(data, "warnings")));

    yyjson_val *entries = yyjson_obj_get(data, "entries");
    ASSERT_NOT_NULL(entries);
    yyjson_val *entry = yyjson_arr_get_first(entries);
    ASSERT_NOT_NULL(entry);
    ASSERT_EQ(42, yyjson_get_uint(yyjson_obj_get(entry, "id")));
    ASSERT_EQ(64, yyjson_get_uint(yyjson_obj_get(entry, "width")));
    ASSERT_EQ(64, yyjson_get_uint(yyjson_obj_get(entry, "height")));
    ASSERT_STR_EQ("ok", yyjson_get_str(yyjson_obj_get(entry, "status")));
    ASSERT_TRUE(file_exists("test_cli_tmp_raw_extract/CheckBoard1_42.png"));
    ASSERT_TRUE(file_size_bytes("test_cli_tmp_raw_extract/CheckBoard1_42.png") > 0);

    yyjson_doc_free(doc);
}

TEST(cli, texture_use_global_raw_slot_extracts_from_real_fixture) {
    TEST_REQUIRE_FIXTURE("BBSamples/Controllers/Get Mouse Displacement.cmo");
    make_dir("test_cli_tmp_external_extract");
    remove("test_cli_tmp_external_extract/Wood_175.png");

    char show_args[512];
    snprintf(show_args, sizeof(show_args),
             "texture show --id 175 \"%s\"",
             NMO_TEST_DATA_FILE("BBSamples/Controllers/Get Mouse Displacement.cmo"));
    yyjson_doc *show_doc = run_cli_json(show_args);
    ASSERT_NOT_NULL(show_doc);

    yyjson_val *show_data = json_envelope_data(show_doc);
    ASSERT_NOT_NULL(show_data);
    ASSERT_EQ(175, yyjson_get_uint(yyjson_obj_get(show_data, "id")));
    ASSERT_STR_EQ("Wood", yyjson_get_str(yyjson_obj_get(show_data, "name")));
    ASSERT_STR_EQ("raw", yyjson_get_str(yyjson_obj_get(show_data, "bitmap_kind")));
    ASSERT_STR_EQ("use_global", yyjson_get_str(yyjson_obj_get(show_data, "save_options")));
    ASSERT_FALSE(yyjson_get_bool(yyjson_obj_get(show_data, "is_external")));

    yyjson_val *filenames = yyjson_obj_get(show_data, "slot_filenames");
    ASSERT_NOT_NULL(filenames);
    ASSERT_STR_EQ("wood.jpg", yyjson_get_str(yyjson_arr_get_first(filenames)));

    yyjson_val *slots = yyjson_obj_get(show_data, "slots");
    ASSERT_NOT_NULL(slots);
    yyjson_val *slot = yyjson_arr_get_first(slots);
    ASSERT_NOT_NULL(slot);
    ASSERT_STR_EQ("raw", yyjson_get_str(yyjson_obj_get(slot, "type")));
    ASSERT_EQ(64, yyjson_get_uint(yyjson_obj_get(slot, "width")));
    ASSERT_EQ(64, yyjson_get_uint(yyjson_obj_get(slot, "height")));
    ASSERT_EQ(32, yyjson_get_uint(yyjson_obj_get(slot, "bits_per_pixel")));
    ASSERT_EQ(4096, yyjson_get_uint(yyjson_obj_get(slot, "alpha_size")));
    yyjson_doc_free(show_doc);

    char extract_args[512];
    snprintf(extract_args, sizeof(extract_args),
             "texture extract --id 175 --out-dir \"test_cli_tmp_external_extract\" --overwrite \"%s\"",
             NMO_TEST_DATA_FILE("BBSamples/Controllers/Get Mouse Displacement.cmo"));
    yyjson_doc *extract_doc = run_cli_json(extract_args);
    ASSERT_NOT_NULL(extract_doc);

    yyjson_val *extract_data = json_envelope_data(extract_doc);
    ASSERT_NOT_NULL(extract_data);
    ASSERT_EQ(1, yyjson_get_uint(yyjson_obj_get(extract_data, "extracted")));
    ASSERT_EQ(0, yyjson_get_uint(yyjson_obj_get(extract_data, "skipped")));
    ASSERT_EQ(0, yyjson_get_uint(yyjson_obj_get(extract_data, "warnings")));

    yyjson_val *entries = yyjson_obj_get(extract_data, "entries");
    ASSERT_NOT_NULL(entries);
    yyjson_val *entry = yyjson_arr_get_first(entries);
    ASSERT_NOT_NULL(entry);
    ASSERT_EQ(175, yyjson_get_uint(yyjson_obj_get(entry, "id")));
    ASSERT_STR_EQ("Wood", yyjson_get_str(yyjson_obj_get(entry, "name")));
    ASSERT_EQ(64, yyjson_get_uint(yyjson_obj_get(entry, "width")));
    ASSERT_EQ(64, yyjson_get_uint(yyjson_obj_get(entry, "height")));
    ASSERT_STR_EQ("ok", yyjson_get_str(yyjson_obj_get(entry, "status")));
    ASSERT_TRUE(file_exists("test_cli_tmp_external_extract/Wood_175.png"));
    ASSERT_TRUE(file_size_bytes("test_cli_tmp_external_extract/Wood_175.png") > 0);

    yyjson_doc_free(extract_doc);
}

TEST(cli, texture_use_global_reader_slot_reports_mipmap_and_extracts) {
    TEST_REQUIRE_FIXTURE("BBSamples/Controllers/Switch On Midi.cmo");
    make_dir("test_cli_tmp_reader_external_extract");
    remove("test_cli_tmp_reader_external_extract/Eva_609.png");

    char show_args[512];
    snprintf(show_args, sizeof(show_args),
             "texture show --id 609 \"%s\"",
             NMO_TEST_DATA_FILE("BBSamples/Controllers/Switch On Midi.cmo"));
    yyjson_doc *show_doc = run_cli_json(show_args);
    ASSERT_NOT_NULL(show_doc);

    yyjson_val *show_data = json_envelope_data(show_doc);
    ASSERT_NOT_NULL(show_data);
    ASSERT_EQ(609, yyjson_get_uint(yyjson_obj_get(show_data, "id")));
    ASSERT_STR_EQ("Eva", yyjson_get_str(yyjson_obj_get(show_data, "name")));
    ASSERT_STR_EQ("reader", yyjson_get_str(yyjson_obj_get(show_data, "bitmap_kind")));
    ASSERT_STR_EQ("use_global", yyjson_get_str(yyjson_obj_get(show_data, "save_options")));
    ASSERT_FALSE(yyjson_get_bool(yyjson_obj_get(show_data, "is_external")));
    ASSERT_EQ(8, yyjson_get_uint(yyjson_obj_get(show_data, "mipmap_level")));
    ASSERT_EQ(256, yyjson_get_uint(yyjson_obj_get(show_data, "reader_width")));
    ASSERT_EQ(256, yyjson_get_uint(yyjson_obj_get(show_data, "reader_height")));
    ASSERT_EQ(32, yyjson_get_uint(yyjson_obj_get(show_data, "reader_bpp")));

    yyjson_val *filenames = yyjson_obj_get(show_data, "slot_filenames");
    ASSERT_NOT_NULL(filenames);
    ASSERT_STR_EQ("Eva.Bmp", yyjson_get_str(yyjson_arr_get_first(filenames)));

    yyjson_val *slots = yyjson_obj_get(show_data, "slots");
    ASSERT_NOT_NULL(slots);
    yyjson_val *slot = yyjson_arr_get_first(slots);
    ASSERT_NOT_NULL(slot);
    ASSERT_STR_EQ("reader", yyjson_get_str(yyjson_obj_get(slot, "type")));
    ASSERT_EQ(7593, yyjson_get_uint(yyjson_obj_get(slot, "data_size")));
    ASSERT_EQ(2, yyjson_get_uint(yyjson_obj_get(slot, "format_type")));
    yyjson_doc_free(show_doc);

    char extract_args[512];
    snprintf(extract_args, sizeof(extract_args),
             "texture extract --id 609 --out-dir \"test_cli_tmp_reader_external_extract\" --overwrite \"%s\"",
             NMO_TEST_DATA_FILE("BBSamples/Controllers/Switch On Midi.cmo"));
    yyjson_doc *extract_doc = run_cli_json(extract_args);
    ASSERT_NOT_NULL(extract_doc);

    yyjson_val *extract_data = json_envelope_data(extract_doc);
    ASSERT_NOT_NULL(extract_data);
    ASSERT_EQ(1, yyjson_get_uint(yyjson_obj_get(extract_data, "extracted")));
    ASSERT_EQ(0, yyjson_get_uint(yyjson_obj_get(extract_data, "skipped")));
    ASSERT_EQ(0, yyjson_get_uint(yyjson_obj_get(extract_data, "warnings")));

    yyjson_val *entries = yyjson_obj_get(extract_data, "entries");
    ASSERT_NOT_NULL(entries);
    yyjson_val *entry = yyjson_arr_get_first(entries);
    ASSERT_NOT_NULL(entry);
    ASSERT_EQ(609, yyjson_get_uint(yyjson_obj_get(entry, "id")));
    ASSERT_STR_EQ("Eva", yyjson_get_str(yyjson_obj_get(entry, "name")));
    ASSERT_EQ(256, yyjson_get_uint(yyjson_obj_get(entry, "width")));
    ASSERT_EQ(256, yyjson_get_uint(yyjson_obj_get(entry, "height")));
    ASSERT_STR_EQ("ok", yyjson_get_str(yyjson_obj_get(entry, "status")));
    ASSERT_TRUE(file_exists("test_cli_tmp_reader_external_extract/Eva_609.png"));
    ASSERT_TRUE(file_size_bytes("test_cli_tmp_reader_external_extract/Eva_609.png") > 0);

    yyjson_doc_free(extract_doc);
}

TEST(cli, texture_reader_alpha_plane_extracts_transparency) {
    TEST_REQUIRE_FIXTURE("BBSamples/Controllers/Switch On Midi.cmo");
    make_dir("test_cli_tmp_alpha_plane_extract");
    remove("test_cli_tmp_alpha_plane_extract/MaskNote_719.png");

    const char *fixture =
        NMO_TEST_DATA_FILE("BBSamples/Controllers/Switch On Midi.cmo");

    char args[1024];
    snprintf(args, sizeof(args),
             "-f json texture show --id 719 \"%s\"",
             fixture);
    yyjson_doc *show_doc = run_cli_json(args);
    ASSERT_NOT_NULL(show_doc);
    yyjson_val *show_data = json_envelope_data(show_doc);
    ASSERT_NOT_NULL(show_data);
    ASSERT_STR_EQ("MaskNote", yyjson_get_str(yyjson_obj_get(show_data, "name")));
    ASSERT_STR_EQ("reader", yyjson_get_str(yyjson_obj_get(show_data, "bitmap_kind")));

    yyjson_val *slots = yyjson_obj_get(show_data, "slots");
    ASSERT_NOT_NULL(slots);
    yyjson_val *slot = yyjson_arr_get_first(slots);
    ASSERT_NOT_NULL(slot);
    ASSERT_STR_EQ("reader", yyjson_get_str(yyjson_obj_get(slot, "type")));
    ASSERT_EQ(285, yyjson_get_uint(yyjson_obj_get(slot, "data_size")));
    ASSERT_EQ(2, yyjson_get_uint(yyjson_obj_get(slot, "format_type")));
    ASSERT_EQ(64, yyjson_get_uint(yyjson_obj_get(slot, "alpha_plane_size")));
    yyjson_doc_free(show_doc);

    snprintf(args, sizeof(args),
             "texture extract --id 719 --out-dir \"test_cli_tmp_alpha_plane_extract\" "
             "--overwrite \"%s\"",
             fixture);
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "Extracted");
    free(result.output);

    const char *png_path = "test_cli_tmp_alpha_plane_extract/MaskNote_719.png";
    ASSERT_TRUE(file_exists(png_path));
    size_t png_size = 0;
    unsigned char *png_data = read_file_binary(png_path, &png_size);
    ASSERT_NOT_NULL(png_data);
    ASSERT_TRUE(png_size > 0);

    nmo_arena_t *decode_arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(decode_arena);
    int width = 0;
    int height = 0;
    int channels = 0;
    uint8_t *pixels = nmo_stbi_load_from_memory(
        decode_arena, png_data, (int)png_size, &width, &height, &channels, 4);
    ASSERT_NOT_NULL(pixels);
    ASSERT_EQ(8, width);
    ASSERT_EQ(8, height);
    ASSERT_EQ(4, channels);

    bool saw_transparent = false;
    bool saw_opaque = false;
    for (int i = 0; i < width * height; ++i) {
        uint8_t alpha = pixels[i * 4 + 3];
        if (alpha == 0) {
            saw_transparent = true;
        }
        if (alpha == 255) {
            saw_opaque = true;
        }
    }
    ASSERT_TRUE(saw_transparent);
    ASSERT_TRUE(saw_opaque);

    nmo_arena_destroy(decode_arena);
    free(png_data);
}

TEST(cli, texture_extract_applies_constant_reader_alpha) {
    /* The reader slot stores one distinct alpha (0) instead of an alpha plane;
     * the engine blits that constant, so the extracted image is transparent. */
    TEST_REQUIRE_FIXTURE("BBSamples/Visuals/Volumetric Fog.cmo");
    make_dir("test_cli_tmp_constant_alpha_extract");
    remove("test_cli_tmp_constant_alpha_extract/fog_133.png");

    char args[512];
    snprintf(args, sizeof(args),
             "texture extract --id 133 --out-dir \"test_cli_tmp_constant_alpha_extract\" "
             "--overwrite \"%s\"",
             NMO_TEST_DATA_FILE("BBSamples/Visuals/Volumetric Fog.cmo"));
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    free(result.output);

    const char *png_path = "test_cli_tmp_constant_alpha_extract/fog_133.png";
    size_t png_size = 0;
    unsigned char *png_data = read_file_binary(png_path, &png_size);
    ASSERT_NOT_NULL(png_data);

    nmo_arena_t *decode_arena = nmo_arena_create(NULL, 8192);
    ASSERT_NOT_NULL(decode_arena);
    int width = 0;
    int height = 0;
    int channels = 0;
    uint8_t *pixels = nmo_stbi_load_from_memory(
        decode_arena, png_data, (int)png_size, &width, &height, &channels, 4);
    ASSERT_NOT_NULL(pixels);
    ASSERT_EQ(4, width);
    ASSERT_EQ(256, height);

    for (int i = 0; i < width * height; ++i) {
        ASSERT_EQ(0, pixels[i * 4 + 3]);
    }

    nmo_arena_destroy(decode_arena);
    free(png_data);
}

TEST(cli, texture_extract_reports_unsupported_empty_raw_slot) {
    TEST_REQUIRE_FIXTURE("BBSamples/3D Transformations/BillBoard.cmo");
    make_dir("test_cli_tmp_empty_raw_extract");

    char args[512];
    snprintf(args, sizeof(args),
             "-f json texture extract --id 74 --out-dir \"test_cli_tmp_empty_raw_extract\" --overwrite \"%s\"",
             NMO_TEST_DATA_FILE("BBSamples/3D Transformations/BillBoard.cmo"));
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_NE(NMO_CLI_EXIT_SUCCESS, result.exit_code);

    yyjson_doc *doc = yyjson_read(result.output, strlen(result.output), 0);
    ASSERT_NOT_NULL(doc);
    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    ASSERT_EQ(0, yyjson_get_uint(yyjson_obj_get(data, "extracted")));
    ASSERT_EQ(0, yyjson_get_uint(yyjson_obj_get(data, "skipped")));
    ASSERT_EQ(1, yyjson_get_uint(yyjson_obj_get(data, "warnings")));

    yyjson_val *entries = yyjson_obj_get(data, "entries");
    ASSERT_NOT_NULL(entries);
    yyjson_val *entry = yyjson_arr_get_first(entries);
    ASSERT_NOT_NULL(entry);
    ASSERT_EQ(74, yyjson_get_uint(yyjson_obj_get(entry, "id")));
    ASSERT_STR_EQ("Skull", yyjson_get_str(yyjson_obj_get(entry, "name")));
    ASSERT_STR_EQ("warn", yyjson_get_str(yyjson_obj_get(entry, "status")));
    ASSERT_STR_EQ("unsupported_raw_bpp", yyjson_get_str(yyjson_obj_get(entry, "reason")));

    yyjson_doc_free(doc);
    free(result.output);
}

TEST(cli, animation_real_sample_reports_keyed_and_object_controllers) {
    TEST_REQUIRE_FIXTURE("BBSamples/Characters/Share Character Animation Keys.cmo");
    const char *fixture = NMO_TEST_DATA_FILE("BBSamples/Characters/Share Character Animation Keys.cmo");

    char args[512];
    snprintf(args, sizeof(args), "animation list \"%s\"", fixture);
    yyjson_doc *list_doc = run_cli_json(args);
    ASSERT_NOT_NULL(list_doc);
    yyjson_val *list_data = json_envelope_data(list_doc);
    ASSERT_NOT_NULL(list_data);
    ASSERT_EQ(140, yyjson_get_uint(yyjson_obj_get(list_data, "count")));
    yyjson_doc_free(list_doc);

    snprintf(args, sizeof(args), "animation show --id 224 \"%s\"", fixture);
    yyjson_doc *keyed_doc = run_cli_json(args);
    ASSERT_NOT_NULL(keyed_doc);
    yyjson_val *keyed_data = json_envelope_data(keyed_doc);
    ASSERT_NOT_NULL(keyed_data);
    ASSERT_EQ(224, yyjson_get_uint(yyjson_obj_get(keyed_data, "id")));
    ASSERT_STR_EQ("CKKeyedAnimation", yyjson_get_str(yyjson_obj_get(keyed_data, "class")));
    ASSERT_STR_EQ("Walk.Copy", yyjson_get_str(yyjson_obj_get(keyed_data, "name")));
    ASSERT_EQ(34, yyjson_get_uint(yyjson_obj_get(keyed_data, "animation_count")));
    ASSERT_EQ(0, yyjson_get_uint(yyjson_obj_get(keyed_data, "subanim_count")));
    ASSERT_EQ(30, yyjson_get_num(yyjson_obj_get(keyed_data, "frame_rate")));

    yyjson_val *animations = yyjson_obj_get(keyed_data, "animations");
    ASSERT_NOT_NULL(animations);
    yyjson_val *first_anim = yyjson_arr_get_first(animations);
    ASSERT_NOT_NULL(first_anim);
    ASSERT_EQ(118, yyjson_get_uint(yyjson_obj_get(first_anim, "id")));
    ASSERT_STR_EQ("Bip01", yyjson_get_str(yyjson_obj_get(first_anim, "name")));
    yyjson_doc_free(keyed_doc);

    snprintf(args, sizeof(args), "animation show --id 118 \"%s\"", fixture);
    yyjson_doc *object_doc = run_cli_json(args);
    ASSERT_NOT_NULL(object_doc);
    yyjson_val *object_data = json_envelope_data(object_doc);
    ASSERT_NOT_NULL(object_data);
    ASSERT_EQ(118, yyjson_get_uint(yyjson_obj_get(object_data, "id")));
    ASSERT_STR_EQ("CKObjectAnimation", yyjson_get_str(yyjson_obj_get(object_data, "class")));
    ASSERT_STR_EQ("Bip01", yyjson_get_str(yyjson_obj_get(object_data, "name")));
    ASSERT_STR_EQ("CONTROLLERS", yyjson_get_str(yyjson_obj_get(object_data, "format")));
    ASSERT_EQ(1, yyjson_get_uint(yyjson_obj_get(object_data, "flags")));
    ASSERT_EQ(223, yyjson_get_uint(yyjson_obj_get(object_data, "entity_id")));
    ASSERT_EQ(30, yyjson_get_num(yyjson_obj_get(object_data, "length")));
    ASSERT_EQ(4, yyjson_get_uint(yyjson_obj_get(object_data, "controller_count")));
    yyjson_doc_free(object_doc);

    snprintf(args, sizeof(args), "animation keys --id 118 \"%s\"", fixture);
    yyjson_doc *keys_doc = run_cli_json(args);
    ASSERT_NOT_NULL(keys_doc);
    yyjson_val *keys_data = json_envelope_data(keys_doc);
    ASSERT_NOT_NULL(keys_data);
    ASSERT_EQ(118, yyjson_get_uint(yyjson_obj_get(keys_data, "id")));
    ASSERT_EQ(4, yyjson_get_uint(yyjson_obj_get(keys_data, "controller_count")));

    yyjson_val *controllers = yyjson_obj_get(keys_data, "controllers");
    ASSERT_NOT_NULL(controllers);
    yyjson_val *ctrl0 = yyjson_arr_get(controllers, 0);
    yyjson_val *ctrl1 = yyjson_arr_get(controllers, 1);
    ASSERT_NOT_NULL(ctrl0);
    ASSERT_NOT_NULL(ctrl1);
    ASSERT_STR_EQ("0x637c4301", yyjson_get_str(yyjson_obj_get(ctrl0, "type")));
    ASSERT_STR_EQ("position/scale", yyjson_get_str(yyjson_obj_get(ctrl0, "type_name")));
    ASSERT_EQ(16, yyjson_get_uint(yyjson_obj_get(ctrl0, "key_size")));
    /* The controller blob is [key_count][keys]: 4 + 7 * 16 bytes on disk. */
    ASSERT_EQ(7, yyjson_get_uint(yyjson_obj_get(ctrl0, "key_count")));
    ASSERT_EQ(112, yyjson_get_uint(yyjson_obj_get(ctrl0, "data_size")));
    ASSERT_EQ(7, yyjson_arr_size(yyjson_obj_get(ctrl0, "keys")));
    yyjson_val *key0 = yyjson_arr_get(yyjson_obj_get(ctrl0, "keys"), 0);
    ASSERT_NOT_NULL(key0);
    ASSERT_NOT_NULL(yyjson_obj_get(key0, "time"));
    ASSERT_EQ(3, yyjson_arr_size(yyjson_obj_get(key0, "values")));
    ASSERT_STR_EQ("0x49ed4002", yyjson_get_str(yyjson_obj_get(ctrl1, "type")));
    ASSERT_STR_EQ("rotation", yyjson_get_str(yyjson_obj_get(ctrl1, "type_name")));
    ASSERT_EQ(20, yyjson_get_uint(yyjson_obj_get(ctrl1, "key_size")));
    ASSERT_EQ(7, yyjson_get_uint(yyjson_obj_get(ctrl1, "key_count")));
    ASSERT_EQ(140, yyjson_get_uint(yyjson_obj_get(ctrl1, "data_size")));
    ASSERT_EQ(7, yyjson_arr_size(yyjson_obj_get(ctrl1, "keys")));
    yyjson_doc_free(keys_doc);
}

TEST(cli, animation_export_real_sample_preserves_controller_metadata) {
    TEST_REQUIRE_FIXTURE("BBSamples/Characters/Share Character Animation Keys.cmo");
    make_dir("test_cli_tmp_anim_real_export");
    remove("test_cli_tmp_anim_real_export/Bip01_118.anim.json");

    char args[512];
    snprintf(args, sizeof(args),
             "animation export --id 118 --out-dir \"test_cli_tmp_anim_real_export\" \"%s\"",
             NMO_TEST_DATA_FILE("BBSamples/Characters/Share Character Animation Keys.cmo"));
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_TRUE(file_exists("test_cli_tmp_anim_real_export/Bip01_118.anim.json"));

    char *json = read_file_text("test_cli_tmp_anim_real_export/Bip01_118.anim.json");
    ASSERT_NOT_NULL(json);
    yyjson_doc *doc = yyjson_read(json, strlen(json), 0);
    ASSERT_NOT_NULL(doc);
    yyjson_val *root = yyjson_doc_get_root(doc);
    ASSERT_NOT_NULL(root);
    ASSERT_EQ(118, yyjson_get_uint(yyjson_obj_get(root, "id")));
    ASSERT_STR_EQ("CKObjectAnimation", yyjson_get_str(yyjson_obj_get(root, "class")));
    ASSERT_STR_EQ("CONTROLLERS", yyjson_get_str(yyjson_obj_get(root, "format")));
    ASSERT_EQ(223, yyjson_get_uint(yyjson_obj_get(root, "entity_id")));
    ASSERT_EQ(30, yyjson_get_num(yyjson_obj_get(root, "length")));
    ASSERT_EQ(1, yyjson_get_uint(yyjson_obj_get(root, "flags")));

    yyjson_val *controllers = yyjson_obj_get(root, "controllers");
    ASSERT_NOT_NULL(controllers);
    ASSERT_EQ(4, yyjson_arr_size(controllers));
    yyjson_val *ctrl0 = yyjson_arr_get(controllers, 0);
    yyjson_val *ctrl1 = yyjson_arr_get(controllers, 1);
    ASSERT_NOT_NULL(ctrl0);
    ASSERT_NOT_NULL(ctrl1);
    ASSERT_STR_EQ("0x637c4301", yyjson_get_str(yyjson_obj_get(ctrl0, "type")));
    ASSERT_EQ(16, yyjson_get_uint(yyjson_obj_get(ctrl0, "key_size")));
    ASSERT_EQ(7, yyjson_get_uint(yyjson_obj_get(ctrl0, "key_count")));
    ASSERT_EQ(7, yyjson_arr_size(yyjson_obj_get(ctrl0, "keys")));
    ASSERT_STR_EQ("0x49ed4002", yyjson_get_str(yyjson_obj_get(ctrl1, "type")));
    ASSERT_EQ(20, yyjson_get_uint(yyjson_obj_get(ctrl1, "key_size")));
    ASSERT_EQ(7, yyjson_get_uint(yyjson_obj_get(ctrl1, "key_count")));
    ASSERT_EQ(7, yyjson_arr_size(yyjson_obj_get(ctrl1, "keys")));

    yyjson_doc_free(doc);
    free(json);
    free(result.output);
}

TEST(cli, animation_real_sample_reports_shared_format) {
    TEST_REQUIRE_FIXTURE("BBSamples/Characters/Share Character Animation Keys.cmo");
    make_dir("test_cli_tmp_anim_shared_export");
    remove("test_cli_tmp_anim_shared_export/FloorRef_255.anim.json");

    const char *fixture =
        NMO_TEST_DATA_FILE("BBSamples/Characters/Share Character Animation Keys.cmo");

    char args[512];
    snprintf(args, sizeof(args), "animation show --id 255 \"%s\"", fixture);
    yyjson_doc *show_doc = run_cli_json(args);
    ASSERT_NOT_NULL(show_doc);
    yyjson_val *show_data = json_envelope_data(show_doc);
    ASSERT_NOT_NULL(show_data);
    ASSERT_EQ(255, yyjson_get_uint(yyjson_obj_get(show_data, "id")));
    ASSERT_STR_EQ("CKObjectAnimation", yyjson_get_str(yyjson_obj_get(show_data, "class")));
    ASSERT_STR_EQ("FloorRef", yyjson_get_str(yyjson_obj_get(show_data, "name")));
    ASSERT_STR_EQ("SHARED", yyjson_get_str(yyjson_obj_get(show_data, "format")));
    ASSERT_EQ(364, yyjson_get_uint(yyjson_obj_get(show_data, "entity_id")));
    ASSERT_EQ(2, yyjson_get_uint(yyjson_obj_get(show_data, "flags")));
    ASSERT_EQ(0, yyjson_get_uint(yyjson_obj_get(show_data, "controller_count")));
    yyjson_doc_free(show_doc);

    snprintf(args, sizeof(args), "animation keys --id 255 \"%s\"", fixture);
    yyjson_doc *keys_doc = run_cli_json(args);
    ASSERT_NOT_NULL(keys_doc);
    yyjson_val *keys_data = json_envelope_data(keys_doc);
    ASSERT_NOT_NULL(keys_data);
    ASSERT_EQ(255, yyjson_get_uint(yyjson_obj_get(keys_data, "id")));
    ASSERT_EQ(0, yyjson_get_uint(yyjson_obj_get(keys_data, "controller_count")));
    yyjson_val *controllers = yyjson_obj_get(keys_data, "controllers");
    ASSERT_NOT_NULL(controllers);
    ASSERT_EQ(0, yyjson_arr_size(controllers));
    yyjson_doc_free(keys_doc);

    snprintf(args, sizeof(args),
             "animation export --id 255 --out-dir \"test_cli_tmp_anim_shared_export\" \"%s\"",
             fixture);
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    free(result.output);

    ASSERT_TRUE(file_exists("test_cli_tmp_anim_shared_export/FloorRef_255.anim.json"));
    char *json = read_file_text("test_cli_tmp_anim_shared_export/FloorRef_255.anim.json");
    ASSERT_NOT_NULL(json);
    yyjson_doc *doc = yyjson_read(json, strlen(json), 0);
    ASSERT_NOT_NULL(doc);
    yyjson_val *root = yyjson_doc_get_root(doc);
    ASSERT_NOT_NULL(root);
    ASSERT_STR_EQ("SHARED", yyjson_get_str(yyjson_obj_get(root, "format")));
    ASSERT_EQ(364, yyjson_get_uint(yyjson_obj_get(root, "entity_id")));
    ASSERT_EQ(2, yyjson_get_uint(yyjson_obj_get(root, "flags")));
    yyjson_val *exported_controllers = yyjson_obj_get(root, "controllers");
    ASSERT_NOT_NULL(exported_controllers);
    ASSERT_EQ(0, yyjson_arr_size(exported_controllers));
    yyjson_doc_free(doc);
    free(json);
}

TEST(cli, mesh_real_sample_reports_material_groups_and_exports_obj_mtl) {
    TEST_REQUIRE_FIXTURE("TechnicalSamples/ScriptedCameras/MouseCamera.cmo");
    const char *fixture = NMO_TEST_DATA_FILE("TechnicalSamples/ScriptedCameras/MouseCamera.cmo");

    char args[512];
    snprintf(args, sizeof(args), "mesh list \"%s\"", fixture);
    yyjson_doc *list_doc = run_cli_json(args);
    ASSERT_NOT_NULL(list_doc);
    yyjson_val *list_data = json_envelope_data(list_doc);
    ASSERT_NOT_NULL(list_data);
    ASSERT_EQ(23, yyjson_get_uint(yyjson_obj_get(list_data, "count")));

    yyjson_val *meshes = yyjson_obj_get(list_data, "meshes");
    ASSERT_NOT_NULL(meshes);
    int found = 0;
    size_t idx, max;
    yyjson_val *mesh;
    yyjson_arr_foreach(meshes, idx, max, mesh) {
        if (yyjson_get_uint(yyjson_obj_get(mesh, "id")) == 50) {
            found = 1;
            ASSERT_STR_EQ("Calculator_Mesh", yyjson_get_str(yyjson_obj_get(mesh, "name")));
            ASSERT_EQ(412, yyjson_get_uint(yyjson_obj_get(mesh, "vertices")));
            ASSERT_EQ(198, yyjson_get_uint(yyjson_obj_get(mesh, "faces")));
            ASSERT_EQ(39, yyjson_get_uint(yyjson_obj_get(mesh, "materials")));
            break;
        }
    }
    ASSERT_TRUE(found);
    yyjson_doc_free(list_doc);

    snprintf(args, sizeof(args), "mesh show --id 50 \"%s\"", fixture);
    yyjson_doc *show_doc = run_cli_json(args);
    ASSERT_NOT_NULL(show_doc);
    yyjson_val *show_data = json_envelope_data(show_doc);
    ASSERT_NOT_NULL(show_data);
    ASSERT_EQ(50, yyjson_get_uint(yyjson_obj_get(show_data, "id")));
    ASSERT_STR_EQ("Calculator_Mesh", yyjson_get_str(yyjson_obj_get(show_data, "name")));
    ASSERT_EQ(412, yyjson_get_uint(yyjson_obj_get(show_data, "vertex_count")));
    ASSERT_EQ(198, yyjson_get_uint(yyjson_obj_get(show_data, "face_count")));
    ASSERT_EQ(0, yyjson_get_uint(yyjson_obj_get(show_data, "line_count")));
    ASSERT_EQ(39, yyjson_get_uint(yyjson_obj_get(show_data, "material_group_count")));
    ASSERT_FALSE(yyjson_get_bool(yyjson_obj_get(show_data, "has_progressive_mesh")));
    /* The mean of the 412 vertex positions and the largest distance from it,
     * computed independently from the exported OBJ. */
    ASSERT_FLOAT_EQ(1.691681f, (float)yyjson_get_num(yyjson_obj_get(show_data, "radius")), 0.0001f);

    yyjson_val *box_min = yyjson_obj_get(show_data, "local_box_min");
    yyjson_val *box_max = yyjson_obj_get(show_data, "local_box_max");
    ASSERT_NOT_NULL(box_min);
    ASSERT_NOT_NULL(box_max);
    ASSERT_FLOAT_EQ(-1.0893812f, (float)yyjson_get_num(yyjson_obj_get(box_min, "x")), 0.0001f);
    ASSERT_FLOAT_EQ(-1.0021085f, (float)yyjson_get_num(yyjson_obj_get(box_min, "y")), 0.0001f);
    ASSERT_FLOAT_EQ(1.0893817f, (float)yyjson_get_num(yyjson_obj_get(box_max, "x")), 0.0001f);
    ASSERT_FLOAT_EQ(1.0021087f, (float)yyjson_get_num(yyjson_obj_get(box_max, "y")), 0.0001f);

    yyjson_val *groups = yyjson_obj_get(show_data, "material_groups");
    ASSERT_NOT_NULL(groups);
    ASSERT_EQ(39, yyjson_arr_size(groups));
    yyjson_val *group0 = yyjson_arr_get(groups, 0);
    yyjson_val *group5 = yyjson_arr_get(groups, 5);
    ASSERT_NOT_NULL(group0);
    ASSERT_NOT_NULL(group5);
    ASSERT_EQ(0, yyjson_get_uint(yyjson_obj_get(group0, "material_id")));
    ASSERT_EQ(45, yyjson_get_uint(yyjson_obj_get(group5, "material_id")));
    ASSERT_STR_EQ("Calculator_Material", yyjson_get_str(yyjson_obj_get(group5, "material_name")));
    yyjson_doc_free(show_doc);

    make_dir("test_cli_tmp_mesh_real_export");
    remove("test_cli_tmp_mesh_real_export/Calculator_Mesh_50.obj");
    remove("test_cli_tmp_mesh_real_export/Calculator_Mesh_50.mtl");
    snprintf(args, sizeof(args),
             "mesh export --id 50 --out-dir \"test_cli_tmp_mesh_real_export\" \"%s\"",
             fixture);
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "Exported: 1, Errors: 0");
    ASSERT_TRUE(file_exists("test_cli_tmp_mesh_real_export/Calculator_Mesh_50.obj"));
    ASSERT_TRUE(file_exists("test_cli_tmp_mesh_real_export/Calculator_Mesh_50.mtl"));

    char *obj_text = read_file_text("test_cli_tmp_mesh_real_export/Calculator_Mesh_50.obj");
    char *mtl_text = read_file_text("test_cli_tmp_mesh_real_export/Calculator_Mesh_50.mtl");
    ASSERT_NOT_NULL(obj_text);
    ASSERT_NOT_NULL(mtl_text);
    ASSERT_STR_CONTAINS(obj_text, "mtllib Calculator_Mesh_50.mtl");
    ASSERT_STR_CONTAINS(obj_text, "usemtl Calculator_Material");
    ASSERT_STR_CONTAINS(mtl_text, "newmtl Calculator_Material");
    ASSERT_EQ(412, count_lines_with_prefix(obj_text, "v "));
    ASSERT_EQ(412, count_lines_with_prefix(obj_text, "vt "));
    ASSERT_EQ(412, count_lines_with_prefix(obj_text, "vn "));
    ASSERT_EQ(198, count_lines_with_prefix(obj_text, "f "));
    ASSERT_EQ(39, count_lines_with_prefix(obj_text, "usemtl "));
    ASSERT_EQ(39, count_lines_with_prefix(mtl_text, "newmtl "));

    free(obj_text);
    free(mtl_text);
    free(result.output);
}

TEST(cli, mesh_real_sample_reports_progressive_and_point_variants) {
    TEST_REQUIRE_FIXTURE("BBSamples/Optimizations/LOD.cmo");
    TEST_REQUIRE_FIXTURE("Ballance/MenuLevel.nmo");
    make_dir("test_cli_tmp_mesh_variant_export");
    remove("test_cli_tmp_mesh_variant_export/Pot_Mesh_712.obj");
    remove("test_cli_tmp_mesh_variant_export/Pot_Mesh_712.mtl");
    remove("test_cli_tmp_mesh_variant_export/Point_Mesh.Copy_1236.obj");
    remove("test_cli_tmp_mesh_variant_export/Point_Mesh.Copy_1236.mtl");

    char args[512];
    snprintf(args, sizeof(args), "mesh show --id 712 \"%s\"",
             NMO_TEST_DATA_FILE("BBSamples/Optimizations/LOD.cmo"));
    yyjson_doc *progressive_doc = run_cli_json(args);
    ASSERT_NOT_NULL(progressive_doc);
    yyjson_val *progressive_data = json_envelope_data(progressive_doc);
    ASSERT_NOT_NULL(progressive_data);
    ASSERT_STR_EQ("Pot_Mesh", yyjson_get_str(yyjson_obj_get(progressive_data, "name")));
    ASSERT_EQ(77, yyjson_get_uint(yyjson_obj_get(progressive_data, "vertex_count")));
    ASSERT_EQ(97, yyjson_get_uint(yyjson_obj_get(progressive_data, "face_count")));
    ASSERT_EQ(2, yyjson_get_uint(yyjson_obj_get(progressive_data, "material_group_count")));
    ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(progressive_data, "has_progressive_mesh")));
    yyjson_doc_free(progressive_doc);

    snprintf(args, sizeof(args),
             "mesh export --id 712 --out-dir \"test_cli_tmp_mesh_variant_export\" \"%s\"",
             NMO_TEST_DATA_FILE("BBSamples/Optimizations/LOD.cmo"));
    cli_run_result_t progressive_export = run_cli_capture(args);
    ASSERT_NOT_NULL(progressive_export.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, progressive_export.exit_code);
    free(progressive_export.output);
    ASSERT_TRUE(file_exists("test_cli_tmp_mesh_variant_export/Pot_Mesh_712.obj"));
    ASSERT_TRUE(file_exists("test_cli_tmp_mesh_variant_export/Pot_Mesh_712.mtl"));

    char *pot_obj = read_file_text("test_cli_tmp_mesh_variant_export/Pot_Mesh_712.obj");
    char *pot_mtl = read_file_text("test_cli_tmp_mesh_variant_export/Pot_Mesh_712.mtl");
    ASSERT_NOT_NULL(pot_obj);
    ASSERT_NOT_NULL(pot_mtl);
    ASSERT_EQ(77, count_lines_with_prefix(pot_obj, "v "));
    ASSERT_EQ(77, count_lines_with_prefix(pot_obj, "vt "));
    ASSERT_EQ(77, count_lines_with_prefix(pot_obj, "vn "));
    ASSERT_EQ(97, count_lines_with_prefix(pot_obj, "f "));
    ASSERT_EQ(2, count_lines_with_prefix(pot_obj, "usemtl "));
    ASSERT_EQ(2, count_lines_with_prefix(pot_mtl, "newmtl "));
    free(pot_obj);
    free(pot_mtl);

    snprintf(args, sizeof(args), "mesh show --id 1236 \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/MenuLevel.nmo"));
    yyjson_doc *point_doc = run_cli_json(args);
    ASSERT_NOT_NULL(point_doc);
    yyjson_val *point_data = json_envelope_data(point_doc);
    ASSERT_NOT_NULL(point_data);
    ASSERT_STR_EQ("Point Mesh.Copy", yyjson_get_str(yyjson_obj_get(point_data, "name")));
    ASSERT_EQ(5, yyjson_get_uint(yyjson_obj_get(point_data, "vertex_count")));
    ASSERT_EQ(0, yyjson_get_uint(yyjson_obj_get(point_data, "face_count")));
    ASSERT_EQ(0, yyjson_get_uint(yyjson_obj_get(point_data, "line_count")));
    ASSERT_EQ(1, yyjson_get_uint(yyjson_obj_get(point_data, "material_group_count")));
    ASSERT_FALSE(yyjson_get_bool(yyjson_obj_get(point_data, "has_progressive_mesh")));
    yyjson_doc_free(point_doc);

    snprintf(args, sizeof(args),
             "mesh export --id 1236 --out-dir \"test_cli_tmp_mesh_variant_export\" \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/MenuLevel.nmo"));
    cli_run_result_t point_export = run_cli_capture(args);
    ASSERT_NOT_NULL(point_export.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, point_export.exit_code);
    free(point_export.output);
    ASSERT_TRUE(file_exists("test_cli_tmp_mesh_variant_export/Point_Mesh.Copy_1236.obj"));
    ASSERT_TRUE(file_exists("test_cli_tmp_mesh_variant_export/Point_Mesh.Copy_1236.mtl"));

    char *point_obj = read_file_text("test_cli_tmp_mesh_variant_export/Point_Mesh.Copy_1236.obj");
    char *point_mtl = read_file_text("test_cli_tmp_mesh_variant_export/Point_Mesh.Copy_1236.mtl");
    ASSERT_NOT_NULL(point_obj);
    ASSERT_NOT_NULL(point_mtl);
    ASSERT_EQ(5, count_lines_with_prefix(point_obj, "v "));
    ASSERT_EQ(5, count_lines_with_prefix(point_obj, "vt "));
    ASSERT_EQ(5, count_lines_with_prefix(point_obj, "vn "));
    ASSERT_EQ(0, count_lines_with_prefix(point_obj, "f "));
    ASSERT_EQ(0, count_lines_with_prefix(point_obj, "usemtl "));
    ASSERT_EQ(1, count_lines_with_prefix(point_mtl, "newmtl "));
    free(point_obj);
    free(point_mtl);
}

TEST(cli, specialized_read_commands_accept_exact_name_selectors) {
    TEST_REQUIRE_FIXTURE("BBSamples/Narratives/Add To Scene-Remove From Scene.cmo");
    TEST_REQUIRE_FIXTURE("Ballance/Balls.nmo");
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    TEST_REQUIRE_FIXTURE("Ballance/MenuLevel.nmo");
    TEST_REQUIRE_FIXTURE("Ballance/P_Box.nmo");
    char args[512];

    snprintf(args, sizeof(args),
             "material show --name Interface_Life \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    yyjson_doc *material_doc = run_cli_json(args);
    ASSERT_NOT_NULL(material_doc);
    yyjson_val *material_data = json_envelope_data(material_doc);
    ASSERT_NOT_NULL(material_data);
    ASSERT_EQ(8, yyjson_get_uint(yyjson_obj_get(material_data, "id")));
    yyjson_doc_free(material_doc);

    snprintf(args, sizeof(args),
             "scene show --name \"Scene 1\" \"%s\"",
             NMO_TEST_DATA_FILE("BBSamples/Narratives/Add To Scene-Remove From Scene.cmo"));
    yyjson_doc *scene_doc = run_cli_json(args);
    ASSERT_NOT_NULL(scene_doc);
    yyjson_val *scene_data = json_envelope_data(scene_doc);
    ASSERT_NOT_NULL(scene_data);
    ASSERT_EQ(32, yyjson_get_uint(yyjson_obj_get(scene_data, "id")));
    yyjson_doc_free(scene_doc);

    snprintf(args, sizeof(args),
             "data show --name Physicalize_GameBall \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/Balls.nmo"));
    yyjson_doc *data_doc = run_cli_json(args);
    ASSERT_NOT_NULL(data_doc);
    yyjson_val *data_data = json_envelope_data(data_doc);
    ASSERT_NOT_NULL(data_data);
    ASSERT_EQ(2261, yyjson_get_uint(yyjson_obj_get(data_data, "id")));
    yyjson_doc_free(data_doc);

    snprintf(args, sizeof(args),
             "data dump --name Physicalize_GameBall --row 0 \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/Balls.nmo"));
    cli_run_result_t data_dump = run_cli_capture(args);
    ASSERT_NOT_NULL(data_dump.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, data_dump.exit_code);
    ASSERT_STR_CONTAINS(data_dump.output, "Physicalize_GameBall");
    free(data_dump.output);

    snprintf(args, sizeof(args),
             "mesh show --name P_Box_Mesh \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/P_Box.nmo"));
    yyjson_doc *mesh_doc = run_cli_json(args);
    ASSERT_NOT_NULL(mesh_doc);
    yyjson_val *mesh_data = json_envelope_data(mesh_doc);
    ASSERT_NOT_NULL(mesh_data);
    ASSERT_EQ(3, yyjson_get_uint(yyjson_obj_get(mesh_data, "id")));
    yyjson_doc_free(mesh_doc);

    snprintf(args, sizeof(args),
             "animation show --name Kamera02 \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/MenuLevel.nmo"));
    yyjson_doc *anim_doc = run_cli_json(args);
    ASSERT_NOT_NULL(anim_doc);
    yyjson_val *anim_data = json_envelope_data(anim_doc);
    ASSERT_NOT_NULL(anim_data);
    ASSERT_EQ(519, yyjson_get_uint(yyjson_obj_get(anim_data, "id")));
    yyjson_doc_free(anim_doc);

    snprintf(args, sizeof(args),
             "animation keys --name Kamera02 \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/MenuLevel.nmo"));
    cli_run_result_t keys = run_cli_capture(args);
    ASSERT_NOT_NULL(keys.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, keys.exit_code);
    ASSERT_STR_CONTAINS(keys.output, "Kamera02");
    free(keys.output);

    snprintf(args, sizeof(args),
             "entity show --name Cam_Pos \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    yyjson_doc *entity_doc = run_cli_json(args);
    ASSERT_NOT_NULL(entity_doc);
    yyjson_val *entity_data = json_envelope_data(entity_doc);
    ASSERT_NOT_NULL(entity_data);
    ASSERT_EQ(2, yyjson_get_uint(yyjson_obj_get(entity_data, "id")));
    yyjson_doc_free(entity_doc);
}

TEST(cli, entity_show_names_camera_and_light_fields_as_the_engine_does) {
    TEST_REQUIRE_FIXTURE("BBSamples/Cameras/Orthographic Zoom.cmo");
    TEST_REQUIRE_FIXTURE("BBSamples/3D Transformations/BillBoard.cmo");
    char args[512];

    snprintf(args, sizeof(args), "entity show --id 240 \"%s\"",
             NMO_TEST_DATA_FILE("BBSamples/Cameras/Orthographic Zoom.cmo"));
    yyjson_doc *camera_doc = run_cli_json(args);
    ASSERT_NOT_NULL(camera_doc);
    yyjson_val *camera = json_envelope_data(camera_doc);
    ASSERT_NOT_NULL(camera);
    ASSERT_STR_EQ("orthographic", yyjson_get_str(yyjson_obj_get(camera, "projection_type")));
    ASSERT_FLOAT_EQ(0.045, yyjson_get_real(yyjson_obj_get(camera, "orthographic_zoom")), 0.0001);
    ASSERT_EQ(4, yyjson_get_uint(yyjson_obj_get(camera, "aspect_width")));
    ASSERT_EQ(3, yyjson_get_uint(yyjson_obj_get(camera, "aspect_height")));
    yyjson_doc_free(camera_doc);

    snprintf(args, sizeof(args), "entity show --id 103 \"%s\"",
             NMO_TEST_DATA_FILE("BBSamples/3D Transformations/BillBoard.cmo"));
    yyjson_doc *light_doc = run_cli_json(args);
    ASSERT_NOT_NULL(light_doc);
    yyjson_val *light = json_envelope_data(light_doc);
    ASSERT_NOT_NULL(light);
    ASSERT_STR_EQ("spot", yyjson_get_str(yyjson_obj_get(light, "light_type")));
    ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(light, "light_active")));
    ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(light, "light_specular_flag")));
    ASSERT_NOT_NULL(yyjson_obj_get(light, "light_inner_cone"));
    ASSERT_NOT_NULL(yyjson_obj_get(light, "light_outer_cone"));
    ASSERT_NULL(yyjson_obj_get(light, "light_ambient"));
    yyjson_doc_free(light_doc);
}

TEST(cli, object_read_commands_accept_exact_name_selectors) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[512];

    snprintf(args, sizeof(args),
             "object show --name InGameCam \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    yyjson_doc *show_doc = run_cli_json(args);
    ASSERT_NOT_NULL(show_doc);
    yyjson_val *show_data = json_envelope_data(show_doc);
    ASSERT_NOT_NULL(show_data);
    ASSERT_EQ(5, yyjson_get_uint(yyjson_obj_get(show_data, "id")));
    yyjson_doc_free(show_doc);

    snprintf(args, sizeof(args),
             "object list-fields --name InGameCam \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    yyjson_doc *fields_doc = run_cli_json(args);
    ASSERT_NOT_NULL(fields_doc);
    yyjson_val *fields_data = json_envelope_data(fields_doc);
    ASSERT_NOT_NULL(fields_data);
    ASSERT_EQ(5, yyjson_get_uint(yyjson_obj_get(fields_data, "id")));
    yyjson_doc_free(fields_doc);

    snprintf(args, sizeof(args),
             "object refs --name InGameCam \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    cli_run_result_t refs = run_cli_capture(args);
    ASSERT_NOT_NULL(refs.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, refs.exit_code);
    ASSERT_STR_CONTAINS(refs.output, "References for object #5");
    free(refs.output);

    snprintf(args, sizeof(args),
             "object impact --name InGameCam \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    cli_run_result_t impact = run_cli_capture(args);
    ASSERT_NOT_NULL(impact.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, impact.exit_code);
    ASSERT_STR_CONTAINS(impact.output, "Impact Analysis");
    free(impact.output);
}

TEST(cli, name_selectors_report_family_specific_missing_errors) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[512];

    snprintf(args, sizeof(args),
             "material show --name DefinitelyMissingMaterial \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    cli_run_result_t material = run_cli_capture(args);
    ASSERT_NOT_NULL(material.output);
    ASSERT_NE(NMO_CLI_EXIT_SUCCESS, material.exit_code);
    ASSERT_STR_CONTAINS(material.output, "Material 'DefinitelyMissingMaterial' not found");
    free(material.output);

    snprintf(args, sizeof(args),
             "scene show --name DefinitelyMissingScene \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    cli_run_result_t scene = run_cli_capture(args);
    ASSERT_NOT_NULL(scene.output);
    ASSERT_NE(NMO_CLI_EXIT_SUCCESS, scene.exit_code);
    ASSERT_STR_CONTAINS(scene.output, "Scene 'DefinitelyMissingScene' not found");
    free(scene.output);

    snprintf(args, sizeof(args),
             "object show --name DefinitelyMissingObject \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    cli_run_result_t object = run_cli_capture(args);
    ASSERT_NOT_NULL(object.output);
    ASSERT_NE(NMO_CLI_EXIT_SUCCESS, object.exit_code);
    ASSERT_STR_CONTAINS(object.output, "Object 'DefinitelyMissingObject' not found");
    free(object.output);
}

TEST(cli, id_selector_reports_requested_missing_id) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[512];

    snprintf(args, sizeof(args),
             "object show 999999 \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_NOT_FOUND, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "Object 999999 not found");
    free(result.output);
}

/* ============================================================================
 * Argument parsing
 * ============================================================================ */

TEST(cli, file_operand_may_precede_options) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[512];

    snprintf(args, sizeof(args), "object list \"%s\" --class CKMaterial",
             NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "filtered by class: CKMaterial");
    free(result.output);
}

TEST(cli, global_options_may_follow_the_action) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[512];

    snprintf(args, sizeof(args), "object list \"%s\" -f json",
             NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    cli_run_result_t list = run_cli_capture(args);
    ASSERT_NOT_NULL(list.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, list.exit_code);
    ASSERT_STR_CONTAINS(list.output, "\"command\":\"object.list\"");
    free(list.output);

    snprintf(args, sizeof(args), "diff objects -f json \"%s\" \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/Camera.nmo"),
             NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    cli_run_result_t diff = run_cli_capture(args);
    ASSERT_NOT_NULL(diff.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, diff.exit_code);
    ASSERT_STR_CONTAINS(diff.output, "\"command\":\"diff.objects\"");
    free(diff.output);
}

TEST(cli, unknown_options_are_rejected) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[512];

    snprintf(args, sizeof(args), "file info \"%s\" --bogus",
             NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    cli_run_result_t local = run_cli_capture(args);
    ASSERT_NOT_NULL(local.output);
    ASSERT_EQ(NMO_CLI_EXIT_ARG_ERROR, local.exit_code);
    ASSERT_STR_CONTAINS(local.output, "Unknown option '--bogus'");
    free(local.output);

    snprintf(args, sizeof(args), "-F Cam_* object list \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    cli_run_result_t global = run_cli_capture(args);
    ASSERT_NOT_NULL(global.output);
    ASSERT_EQ(NMO_CLI_EXIT_ARG_ERROR, global.exit_code);
    ASSERT_STR_CONTAINS(global.output, "Unknown global option '-F'");
    free(global.output);
}

TEST(cli, negative_numbers_are_positional_arguments) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[512];

    snprintf(args, sizeof(args), "entity set-position 2 -1 -0.5 3 \"%s\" --dry-run",
             NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "(-1.0000, -0.5000, 3.0000)");
    free(result.output);
}

TEST(cli, help_after_double_dash_is_an_argument) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[512];

    snprintf(args, sizeof(args), "object show 2 \"%s\" -- --help",
             NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_NE(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "Cannot load '--help'");
    free(result.output);
}

TEST(cli, id_selector_reports_class_mismatch) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[512];

    snprintf(args, sizeof(args), "material show 2 \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_ARG_ERROR, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "Object 2 is not a CKMaterial");
    free(result.output);
}

TEST(cli, missing_output_explains_global_output_option) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[512];

    snprintf(args, sizeof(args), "-o unused_output.nmo object rename 2 Renamed \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_ARG_ERROR, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "only redirects the report");
    free(result.output);
}

TEST(cli, global_output_preserves_umask_for_new_files_and_mode_on_replace) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
#if !defined(_WIN32)
    const char *report_path = NMO_TEST_SCRATCH_FILE("cli_report_umask_mode.txt");
    remove(report_path);

    char args[512];
    snprintf(args, sizeof(args), "-o \"%s\" file info \"%s\"",
             report_path, NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));

    mode_t previous_mask = umask(0077);
    cli_run_result_t result = run_cli_capture(args);
    umask(previous_mask);

    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    free(result.output);

    struct stat st;
    ASSERT_EQ(0, stat(report_path, &st));
    ASSERT_EQ((mode_t)0600, (mode_t)(st.st_mode & 0777));

    /* Replacing an existing target preserves its permissions even under restrictive umask. */
    ASSERT_EQ(0, chmod(report_path, 0640));
    previous_mask = umask(0077);
    result = run_cli_capture(args);
    umask(previous_mask);

    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    free(result.output);
    ASSERT_EQ(0, stat(report_path, &st));
    ASSERT_EQ((mode_t)0640, (mode_t)(st.st_mode & 0777));

    remove(report_path);
#endif
}

TEST(cli, too_many_plugins_are_rejected) {
    char args[1024];
    size_t len = 0;
    for (int i = 0; i < 17; ++i) {
        len += (size_t)snprintf(args + len, sizeof(args) - len,
                                "--plugin missing_%d.json ", i);
    }
    snprintf(args + len, sizeof(args) - len, "type list");
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_ARG_ERROR, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "Too many --plugin options");
    free(result.output);
}

/* ============================================================================
 * chunk list --top
 * ============================================================================ */

TEST(cli, chunk_list_top_limits_output) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[512];
    snprintf(args, sizeof(args), "chunk list --top 5 \"%s\"", NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);
    yyjson_val *data = json_envelope_data(doc);
    yyjson_val *chunks = yyjson_obj_get(data, "chunks");
    ASSERT_NOT_NULL(chunks);
    ASSERT_TRUE(yyjson_arr_size(chunks) <= 5);
    yyjson_doc_free(doc);
}

/* ============================================================================
 * JSON schema envelope
 * ============================================================================ */

TEST(cli, json_schema_envelope) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[512];
    snprintf(args, sizeof(args), "file info \"%s\"", NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);

    yyjson_val *root = yyjson_doc_get_root(doc);
    ASSERT_NOT_NULL(root);

    /* Required envelope fields */
    yyjson_val *schema = yyjson_obj_get(root, "schema_version");
    ASSERT_NOT_NULL(schema);
    ASSERT_STR_EQ(yyjson_get_str(schema), "3.0.0");

    yyjson_val *tool = yyjson_obj_get(root, "tool");
    ASSERT_NOT_NULL(tool);
    ASSERT_STR_EQ(yyjson_get_str(tool), "nmo");

    ASSERT_NOT_NULL(yyjson_obj_get(root, "command"));
    ASSERT_NOT_NULL(yyjson_obj_get(root, "timestamp"));
    ASSERT_NOT_NULL(yyjson_obj_get(root, "data"));

    yyjson_doc_free(doc);
}

/* ============================================================================
 * object rename
 * ============================================================================ */

/**
 * Create a minimal NMO test fixture with 2 objects for rename tests.
 * Object 1: "Alpha" (CKObject, class_id=1)
 * Object 2: "Beta"  (CKObject, class_id=1)
 */
static bool create_rename_test_fixture(const char *path) {
    nmo_context_desc_t desc = {0};
    nmo_context_t *ctx = nmo_context_create(&desc);
    if (!ctx) return false;

    nmo_document_t *document = nmo_document_create(ctx, NULL);
    if (!document) {
        nmo_context_release(ctx);
        return false;
    }

    nmo_runtime_report_t report = {0};
    nmo_object_id_t id1 = 0, id2 = 0;

    if (nmo_document_internal_create_object(document, 1, "Alpha", (nmo_guid_t){0, 0}, &id1, &report) != NMO_OK) {
        nmo_document_release(document);
        nmo_context_release(ctx);
        return false;
    }
    if (nmo_document_internal_create_object(document, 1, "Beta", (nmo_guid_t){0, 0}, &id2, &report) != NMO_OK) {
        nmo_document_release(document);
        nmo_context_release(ctx);
        return false;
    }

    nmo_save_options_t save_opts = nmo_save_options_default();
    int rc = nmo_document_internal_save_file(document, path, &save_opts, NULL);

    nmo_document_release(document);
    nmo_context_release(ctx);
    return rc == NMO_OK;
}

static bool create_parameter_hex_fixture(const char *path, nmo_object_id_t *out_param_id) {
    if (out_param_id == NULL) {
        return false;
    }
    *out_param_id = 0;

    nmo_context_desc_t desc = {0};
    nmo_context_t *ctx = nmo_context_create(&desc);
    if (!ctx) return false;

    nmo_document_t *document = nmo_document_create(ctx, NULL);
    if (!document) {
        nmo_context_release(ctx);
        return false;
    }

    nmo_runtime_report_t report = {0};
    nmo_object_id_t param_id = 0;
    bool ok = nmo_document_internal_create_object(
        document,
        NMO_CID_PARAMETER,
        "HexParam",
        (nmo_guid_t){0, 0},
        &param_id,
        &report) == NMO_OK;

    if (ok) {
        nmo_object_repository_t *repo = nmo_document_internal_repository(document);
        nmo_object_t *param = repo ? nmo_object_repository_find_by_id(repo, param_id) : NULL;
        nmo_parameter_state_t *state = param ? nmo_parameter_get_mutable_state(param) : NULL;
        ok = state != NULL;
        if (ok) {
            state->type_guid = CKPGUID_INT;
            state->mode = CKPARAM_MODE_BUFFER;
            state->has_state = true;
            ok = nmo_array_alloc(&state->buffer_data, sizeof(uint8_t), 4, NULL) == NMO_OK;
        }
        if (ok) {
            uint8_t initial[4] = {0xAA, 0xBB, 0xCC, 0xDD};
            memcpy(state->buffer_data.data, initial, sizeof(initial));
        }
    }

    if (ok) {
        nmo_save_options_t save_opts = nmo_save_options_default();
        ok = nmo_document_internal_save_file(document, path, &save_opts, NULL) == NMO_OK;
    }

    nmo_document_release(document);
    nmo_context_release(ctx);
    if (ok) {
        *out_param_id = param_id;
    }
    return ok;
}

TEST(cli, object_rename_json) {
    const char *fixture = "test_rename_fixture.nmo";
    const char *output = "test_rename_output.nmo";
    remove(fixture);
    remove(output);

    ASSERT_TRUE(create_rename_test_fixture(fixture));

    /* Find the ID of "Alpha" */
    char list_args[512];
    snprintf(list_args, sizeof(list_args), "object list \"%s\"", fixture);
    yyjson_doc *list_doc = run_cli_json(list_args);
    ASSERT_NOT_NULL(list_doc);
    yyjson_val *list_data = json_envelope_data(list_doc);
    yyjson_val *objects = yyjson_obj_get(list_data, "objects");
    ASSERT_NOT_NULL(objects);

    /* Find Alpha's ID */
    uint64_t alpha_id = 0;
    size_t idx, max;
    yyjson_val *obj;
    yyjson_arr_foreach(objects, idx, max, obj) {
        yyjson_val *name = yyjson_obj_get(obj, "name");
        if (name && strcmp(yyjson_get_str(name), "Alpha") == 0) {
            alpha_id = yyjson_get_uint(yyjson_obj_get(obj, "id"));
            break;
        }
    }
    yyjson_doc_free(list_doc);
    ASSERT_TRUE(alpha_id > 0);

    /* Rename Alpha -> NewAlpha */
    char args[1024];
    snprintf(args, sizeof(args), "object rename %u NewAlpha \"%s\" -o \"%s\"",
             (unsigned)alpha_id, fixture, output);
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);

    const char *cmd = json_envelope_command(doc);
    ASSERT_NOT_NULL(cmd);
    ASSERT_STR_EQ(cmd, "object.rename");

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    ASSERT_STR_EQ(yyjson_get_str(yyjson_obj_get(data, "old_name")), "Alpha");
    ASSERT_STR_EQ(yyjson_get_str(yyjson_obj_get(data, "new_name")), "NewAlpha");
    ASSERT_TRUE(yyjson_get_uint(yyjson_obj_get(data, "id")) == alpha_id);
    ASSERT_NOT_NULL(yyjson_obj_get(data, "output"));
    yyjson_doc_free(doc);

    /* Reload output and verify rename took effect */
    char verify_args[512];
    snprintf(verify_args, sizeof(verify_args), "object list \"%s\"", output);
    yyjson_doc *verify_doc = run_cli_json(verify_args);
    ASSERT_NOT_NULL(verify_doc);
    yyjson_val *verify_data = json_envelope_data(verify_doc);
    yyjson_val *verify_objects = yyjson_obj_get(verify_data, "objects");
    ASSERT_NOT_NULL(verify_objects);

    bool found_new = false;
    yyjson_arr_foreach(verify_objects, idx, max, obj) {
        yyjson_val *name = yyjson_obj_get(obj, "name");
        if (name && strcmp(yyjson_get_str(name), "NewAlpha") == 0) {
            found_new = true;
            break;
        }
    }
    ASSERT_TRUE(found_new);
    yyjson_doc_free(verify_doc);

    remove(fixture);
    remove(output);
}

TEST(cli, object_rename_text) {
    const char *fixture = "test_rename_text_fixture.nmo";
    const char *output = "test_rename_text_output.nmo";
    remove(fixture);
    remove(output);

    ASSERT_TRUE(create_rename_test_fixture(fixture));

    /* Find Alpha's ID */
    char list_args[512];
    snprintf(list_args, sizeof(list_args), "object list \"%s\"", fixture);
    yyjson_doc *list_doc = run_cli_json(list_args);
    ASSERT_NOT_NULL(list_doc);
    yyjson_val *list_data = json_envelope_data(list_doc);
    yyjson_val *objects = yyjson_obj_get(list_data, "objects");
    uint64_t alpha_id = 0;
    size_t idx, max;
    yyjson_val *obj;
    yyjson_arr_foreach(objects, idx, max, obj) {
        yyjson_val *name = yyjson_obj_get(obj, "name");
        if (name && strcmp(yyjson_get_str(name), "Alpha") == 0) {
            alpha_id = yyjson_get_uint(yyjson_obj_get(obj, "id"));
            break;
        }
    }
    yyjson_doc_free(list_doc);
    ASSERT_TRUE(alpha_id > 0);

    char args[1024];
    snprintf(args, sizeof(args), "object rename %u RenamedAlpha \"%s\" -o \"%s\"",
             (unsigned)alpha_id, fixture, output);
    char *text_output = run_cli(args);
    ASSERT_NOT_NULL(text_output);
    ASSERT_STR_CONTAINS(text_output, "Renamed");
    ASSERT_STR_CONTAINS(text_output, "Alpha");
    ASSERT_STR_CONTAINS(text_output, "RenamedAlpha");
    free(text_output);

    remove(fixture);
    remove(output);
}

TEST(cli, object_rename_name_collision) {
    const char *fixture = "test_rename_collision_fixture.nmo";
    const char *output = "test_rename_collision_output.nmo";
    remove(fixture);
    remove(output);

    ASSERT_TRUE(create_rename_test_fixture(fixture));

    /* Find Alpha's and Beta's IDs */
    char list_args[512];
    snprintf(list_args, sizeof(list_args), "object list \"%s\"", fixture);
    yyjson_doc *list_doc = run_cli_json(list_args);
    ASSERT_NOT_NULL(list_doc);
    yyjson_val *list_data = json_envelope_data(list_doc);
    yyjson_val *objects = yyjson_obj_get(list_data, "objects");
    uint64_t alpha_id = 0;
    size_t idx, max;
    yyjson_val *obj;
    yyjson_arr_foreach(objects, idx, max, obj) {
        yyjson_val *name = yyjson_obj_get(obj, "name");
        if (name && strcmp(yyjson_get_str(name), "Alpha") == 0) {
            alpha_id = yyjson_get_uint(yyjson_obj_get(obj, "id"));
            break;
        }
    }
    yyjson_doc_free(list_doc);
    ASSERT_TRUE(alpha_id > 0);

    /* Rename Alpha -> Beta (collision with existing Beta) */
    char args[1024];
    snprintf(args, sizeof(args), "object rename %u Beta \"%s\" -o \"%s\"",
             (unsigned)alpha_id, fixture, output);
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    yyjson_val *collision = yyjson_obj_get(data, "name_collision");
    ASSERT_NOT_NULL(collision);
    ASSERT_TRUE(yyjson_get_bool(collision));
    yyjson_doc_free(doc);

    /* File should still be saved */
    ASSERT_TRUE(file_exists(output));

    remove(fixture);
    remove(output);
}

TEST(cli, object_rename_nonexistent_id) {
    const char *fixture = "test_rename_notfound_fixture.nmo";
    const char *output = "test_rename_notfound_output.nmo";
    remove(fixture);
    remove(output);

    ASSERT_TRUE(create_rename_test_fixture(fixture));

    char args[1024];
    snprintf(args, sizeof(args), "object rename 9999 NewName \"%s\" -o \"%s\"",
             fixture, output);
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_ARG_ERROR, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "not found");
    free(result.output);

    remove(fixture);
    remove(output);
}

TEST(cli, object_rename_missing_output) {
    const char *fixture = "test_rename_noout_fixture.nmo";
    remove(fixture);

    ASSERT_TRUE(create_rename_test_fixture(fixture));

    char args[1024];
    snprintf(args, sizeof(args), "object rename 1 NewName \"%s\"", fixture);
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_ARG_ERROR, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "output");
    free(result.output);

    remove(fixture);
}

TEST(cli, object_delete_batch_name_filter_saves) {
    const char *fixture = "test_delete_batch_fixture.nmo";
    const char *output = "test_delete_batch_output.nmo";
    remove(fixture);
    remove(output);

    ASSERT_TRUE(create_rename_test_fixture(fixture));

    char args[1024];
    snprintf(args, sizeof(args),
             "--batch object delete --name Alpha \"%s\" -o \"%s\"",
             fixture, output);
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "Deleted 1 object");
    ASSERT_TRUE(file_exists(output));
    free(result.output);

    char verify_args[512];
    snprintf(verify_args, sizeof(verify_args), "object list \"%s\"", output);
    char *verify_output = run_cli(verify_args);
    ASSERT_NOT_NULL(verify_output);
    ASSERT_STR_CONTAINS(verify_output, "Beta");
    ASSERT_TRUE(strstr(verify_output, "Alpha") == NULL);
    free(verify_output);

    remove(fixture);
    remove(output);
}

TEST(cli, object_delete_rejects_filter_option) {
    const char *fixture = "test_delete_empty_filter_fixture.nmo";
    remove(fixture);

    ASSERT_TRUE(create_rename_test_fixture(fixture));

    char args[1024];
    snprintf(args, sizeof(args),
             "object delete --dry-run --filter \"id > 0\" \"%s\"",
             fixture);
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_NE(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "filter");
    free(result.output);

    remove(fixture);
}

TEST(cli, parameter_set_hex_dry_run_does_not_write_output) {
    const char *fixture = "test_parameter_hex_dry_fixture.nmo";
    const char *output = "test_parameter_hex_dry_output.nmo";
    remove(fixture);
    remove(output);

    nmo_object_id_t param_id = 0;
    ASSERT_TRUE(create_parameter_hex_fixture(fixture, &param_id));

    char args[1024];
    snprintf(args, sizeof(args),
             "parameter set --hex --dry-run -o \"%s\" %u 0102 \"%s\"",
             output, (unsigned)param_id, fixture);
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "dry run");
    ASSERT_FALSE(file_exists(output));
    free(result.output);

    remove(fixture);
    remove(output);
}

TEST(cli, parameter_set_hex_saves_output) {
    const char *fixture = "test_parameter_hex_save_fixture.nmo";
    const char *output = "test_parameter_hex_save_output.nmo";
    remove(fixture);
    remove(output);

    nmo_object_id_t param_id = 0;
    ASSERT_TRUE(create_parameter_hex_fixture(fixture, &param_id));

    char args[1024];
    snprintf(args, sizeof(args),
             "parameter set --hex -o \"%s\" %u 0102 \"%s\"",
             output, (unsigned)param_id, fixture);
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "Saved to");
    ASSERT_TRUE(file_exists(output));
    free(result.output);

    remove(fixture);
    remove(output);
}

/* ============================================================================
 * convert strip --dry-run
 * ============================================================================ */

TEST(cli, convert_strip_dry_run_json) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[1024];
    snprintf(args, sizeof(args),
             "convert strip --dry-run --name \"Cam_OrientRef\" \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);

    const char *cmd = json_envelope_command(doc);
    ASSERT_NOT_NULL(cmd);
    ASSERT_STR_EQ(cmd, "convert.strip");

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);

    yyjson_val *dry_run_val = yyjson_obj_get(data, "dry_run");
    ASSERT_NOT_NULL(dry_run_val);
    ASSERT_TRUE(yyjson_get_bool(dry_run_val));

    yyjson_val *match_count = yyjson_obj_get(data, "match_count");
    ASSERT_NOT_NULL(match_count);
    ASSERT_TRUE(yyjson_get_uint(match_count) == 1);

    yyjson_val *matches = yyjson_obj_get(data, "matches");
    ASSERT_NOT_NULL(matches);
    ASSERT_TRUE(yyjson_is_arr(matches));
    ASSERT_TRUE(yyjson_arr_size(matches) == 1);

    yyjson_val *first = yyjson_arr_get_first(matches);
    yyjson_val *name = yyjson_obj_get(first, "name");
    ASSERT_NOT_NULL(name);
    ASSERT_STR_EQ(yyjson_get_str(name), "Cam_OrientRef");

    yyjson_doc_free(doc);
}

TEST(cli, convert_strip_dry_run_no_file_written) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    const char *output = "test_strip_dry_run_no_write.nmo";
    remove(output);

    char args[1024];
    snprintf(args, sizeof(args),
             "convert strip --dry-run --name \"Cam_*\" -o \"%s\" \"%s\"",
             output, NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);

    /* Dry-run should not write output file */
    ASSERT_FALSE(file_exists(output));

    free(result.output);
    remove(output);
}

TEST(cli, convert_strip_dry_run_no_output_required) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    /* --dry-run should not require -o */
    char args[1024];
    snprintf(args, sizeof(args),
             "convert strip --dry-run --name \"Cam_*\" \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    free(result.output);
}

TEST(cli, convert_strip_dry_run_text) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    char args[1024];
    snprintf(args, sizeof(args),
             "convert strip --dry-run --name \"Cam_OrientRef\" \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    char *output = run_cli(args);
    ASSERT_NOT_NULL(output);
    ASSERT_STR_CONTAINS(output, "Dry Run");
    ASSERT_STR_CONTAINS(output, "Cam_OrientRef");
    free(output);
}

TEST(cli, convert_strip_dry_run_no_matches_exit_0) {
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    /* --dry-run with no matches should still exit 0 */
    char args[1024];
    snprintf(args, sizeof(args),
             "convert strip --dry-run --name \"NonexistentObject_XYZ_12345\" \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/Camera.nmo"));
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NOT_NULL(result.output);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    free(result.output);
}

/* ============================================================================
 * help / usage
 * ============================================================================ */

TEST(cli, help_shows_groups) {
    char *output = run_cli("--help");
    ASSERT_NOT_NULL(output);
    ASSERT_STR_CONTAINS(output, "file");
    ASSERT_STR_CONTAINS(output, "object");
    ASSERT_STR_CONTAINS(output, "validate");
    ASSERT_STR_CONTAINS(output, "convert");
    ASSERT_STR_CONTAINS(output, "diff");
    ASSERT_FALSE(strstr(output, "query") != NULL);
    ASSERT_STR_CONTAINS(output, "extension");
    free(output);
}

TEST(cli, help_documents_batch_supported_subset) {
    char *output = run_cli("--help");
    ASSERT_NOT_NULL(output);
    ASSERT_STR_CONTAINS(output, "Supported batch commands");
    ASSERT_STR_CONTAINS(output, "file info");
    ASSERT_STR_CONTAINS(output, "object list");
    ASSERT_STR_CONTAINS(output, "object rename");
    ASSERT_STR_CONTAINS(output, "object delete");
    ASSERT_STR_CONTAINS(output, "parameter list");
    ASSERT_STR_CONTAINS(output, "behavior list");
    ASSERT_STR_CONTAINS(output, "behavior stats");
    ASSERT_STR_CONTAINS(output, "validate all");
    free(output);
}

TEST(cli, resource_replace_help_distinguishes_payload_from_texture_bitmap) {
    char *output = run_cli("resource replace --help");
    ASSERT_NOT_NULL(output);
    ASSERT_STR_CONTAINS(output, "included resource payload");
    ASSERT_STR_CONTAINS(output, "does not update CKTexture bitmap data");
    ASSERT_STR_CONTAINS(output, "texture replace");
    free(output);
}

TEST(cli, patch_apply_project_usage_mentions_dry_run) {
    cli_run_result_t result = run_cli_capture("patch apply --project manifest.json unexpected.cmo");
    ASSERT_TRUE(result.exit_code != NMO_CLI_EXIT_SUCCESS);
    ASSERT_NOT_NULL(result.output);
    ASSERT_STR_CONTAINS(result.output, "nmo patch apply --project <manifest.json> -o <output.cmo> [--dry-run]");
    ASSERT_STR_CONTAINS(result.output, "--project");
    free(result.output);
}

TEST(cli, patch_apply_help_mentions_project_generation) {
    char *output = run_cli("patch apply --help");
    ASSERT_NOT_NULL(output);
    ASSERT_STR_CONTAINS(output, "Apply rewrite patch or generate project manifest");
    ASSERT_STR_CONTAINS(output, "Output file for project generation");
    free(output);
}

TEST(cli, debug_help_marks_output_as_diagnostic) {
    const char *commands[] = {
        "debug load-phases --help",
        "debug chunks --help",
        "debug objects --help",
        "debug export --help",
    };
    for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); ++i) {
        char *output = run_cli(commands[i]);
        ASSERT_NOT_NULL(output);
        ASSERT_STR_CONTAINS(output, "Diagnostic output");
        ASSERT_STR_CONTAINS(output, "not a stable API");
        free(output);
    }
}

TEST(cli, debug_probe_help_lists_probe_kinds) {
    char *output = run_cli("debug probe --help");
    ASSERT_NOT_NULL(output);
    ASSERT_STR_CONTAINS(output, "message-logger");
    ASSERT_STR_CONTAINS(output, "parameter-logger");
    ASSERT_STR_CONTAINS(output, "data-cell-logger");
    ASSERT_STR_CONTAINS(output, "--parameter <id>");
    ASSERT_STR_CONTAINS(output, "--message-node <id>");
    ASSERT_STR_CONTAINS(output, "--dataarray <id>");
    free(output);
}

TEST(cli, debug_probe_2d_text_dry_run_reports_edit_plan) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    const char *output = "test_debug_probe_2d_text.cmo";
    remove(output);

    char args[1024];
    snprintf(args, sizeof(args),
             "-f json debug probe 2d-text --behavior 237 "
             "--name DebugProbe \"%s\" --dry-run",
             NMO_TEST_DATA_FILE("Ballance/base.cmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);
    ASSERT_STR_EQ(json_envelope_command(doc), "debug.probe");

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(data, "ok")));
    ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(data, "dry_run")));
    ASSERT_TRUE(yyjson_obj_get(data, "operation_count") == NULL);
    yyjson_val *operations = yyjson_obj_get(data, "operations");
    ASSERT_TRUE(operations && yyjson_is_arr(operations));
    ASSERT_EQ(1u, yyjson_arr_size(operations));
    yyjson_val *op = yyjson_arr_get(operations, 0);
    ASSERT_TRUE(op && yyjson_is_obj(op));
    ASSERT_STR_EQ("add_node", yyjson_get_str(yyjson_obj_get(op, "op")));
    ASSERT_STR_EQ("add_node", yyjson_get_str(yyjson_obj_get(op, "kind")));
    ASSERT_TRUE(yyjson_obj_get(op, "diagnostic_code") == NULL);
    ASSERT_TRUE(yyjson_obj_get(op, "diagnostic_message") == NULL);
    yyjson_val *semantic_risks = yyjson_obj_get(data, "semantic_risks");
    ASSERT_TRUE(semantic_risks && yyjson_is_arr(semantic_risks));
    yyjson_val *validation = yyjson_obj_get(data, "validation");
    ASSERT_TRUE(validation && yyjson_is_obj(validation));
    ASSERT_TRUE(yyjson_obj_get(validation, "final_status") != NULL);
    yyjson_val *created = yyjson_obj_get(data, "created_objects");
    ASSERT_TRUE(created && yyjson_is_arr(created));
    ASSERT_TRUE(yyjson_arr_size(created) > 1u);
    yyjson_val *diff = yyjson_obj_get(data, "diff");
    ASSERT_TRUE(diff && yyjson_is_obj(diff));
    ASSERT_TRUE(yyjson_obj_get(diff, "changed_object_count") != NULL);
    ASSERT_TRUE(yyjson_obj_get(diff, "created_object_count") != NULL);
    ASSERT_TRUE(yyjson_obj_get(diff, "deleted_object_count") != NULL);
    ASSERT_TRUE(yyjson_obj_get(diff, "semantic_risk_count") != NULL);
    ASSERT_FALSE(file_exists(output));
    yyjson_doc_free(doc);
}

TEST(cli, debug_probe_2d_text_text_option_uses_edit_plan) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    char args[1024];
    snprintf(args, sizeof(args),
             "-f json debug probe 2d-text --behavior 237 "
             "--name DebugProbe --text \"loading trace\" \"%s\" --dry-run",
             NMO_TEST_DATA_FILE("Ballance/base.cmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);
    ASSERT_STR_EQ(json_envelope_command(doc), "debug.probe");

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(data, "ok")));
    ASSERT_STR_EQ("2d-text", yyjson_get_str(yyjson_obj_get(data, "probe_kind")));
    yyjson_val *operations = yyjson_obj_get(data, "operations");
    ASSERT_TRUE(operations && yyjson_is_arr(operations));
    ASSERT_EQ(2u, yyjson_arr_size(operations));
    yyjson_val *set_op = yyjson_arr_get(operations, 1);
    ASSERT_TRUE(set_op && yyjson_is_obj(set_op));
    ASSERT_STR_EQ("set_parameter_value",
                  yyjson_get_str(yyjson_obj_get(set_op, "op")));
    ASSERT_EQ(0u, (uint32_t)yyjson_get_uint(
                      yyjson_obj_get(set_op, "status")));
    ASSERT_TRUE(yyjson_get_uint(yyjson_obj_get(set_op, "result_id")) != 0u);
    yyjson_doc_free(doc);
}

TEST(cli, debug_probe_from_io_links_probe_input) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    char args[1024];
    snprintf(args, sizeof(args),
             "-f json debug probe 2d-text --behavior 237 --from-io 232 "
             "--name LinkedProbe --text \"loading trace\" \"%s\" --dry-run",
             NMO_TEST_DATA_FILE("Ballance/base.cmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);
    ASSERT_STR_EQ(json_envelope_command(doc), "debug.probe");

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(data, "ok")));
    yyjson_val *operations = yyjson_obj_get(data, "operations");
    ASSERT_TRUE(operations && yyjson_is_arr(operations));
    ASSERT_EQ(3u, yyjson_arr_size(operations));
    yyjson_val *link_op = yyjson_arr_get(operations, 2);
    ASSERT_TRUE(link_op && yyjson_is_obj(link_op));
    ASSERT_STR_EQ("add_behavior_link",
                  yyjson_get_str(yyjson_obj_get(link_op, "op")));
    ASSERT_EQ(0u, (uint32_t)yyjson_get_uint(
                      yyjson_obj_get(link_op, "status")));
    ASSERT_TRUE(yyjson_get_uint(yyjson_obj_get(link_op, "result_id")) != 0u);
    yyjson_doc_free(doc);
}

TEST(cli, debug_probe_to_io_links_probe_output) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    char args[1024];
    snprintf(args, sizeof(args),
             "-f json debug probe 2d-text --behavior 237 --from-io 232 "
             "--to-io 233 --name LinkedProbe --text \"loading trace\" "
             "\"%s\" --dry-run",
             NMO_TEST_DATA_FILE("Ballance/base.cmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);
    ASSERT_STR_EQ(json_envelope_command(doc), "debug.probe");

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(data, "ok")));
    yyjson_val *operations = yyjson_obj_get(data, "operations");
    ASSERT_TRUE(operations && yyjson_is_arr(operations));
    ASSERT_EQ(4u, yyjson_arr_size(operations));
    yyjson_val *out_link_op = yyjson_arr_get(operations, 3);
    ASSERT_TRUE(out_link_op && yyjson_is_obj(out_link_op));
    ASSERT_STR_EQ("add_behavior_link",
                  yyjson_get_str(yyjson_obj_get(out_link_op, "op")));
    ASSERT_EQ(0u, (uint32_t)yyjson_get_uint(
                      yyjson_obj_get(out_link_op, "status")));
    ASSERT_TRUE(yyjson_get_uint(yyjson_obj_get(out_link_op, "result_id")) != 0u);
    yyjson_doc_free(doc);
}

TEST(cli, debug_probe_remove_link_inserts_probe) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    char args[1024];
    snprintf(args, sizeof(args),
             "-f json debug probe 2d-text --behavior 237 --remove-link 213 "
             "--from-io 232 --to-io 150 --name InsertedProbe "
             "--text \"loading trace\" \"%s\" --dry-run",
             NMO_TEST_DATA_FILE("Ballance/base.cmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);
    ASSERT_STR_EQ(json_envelope_command(doc), "debug.probe");

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(data, "ok")));
    yyjson_val *operations = yyjson_obj_get(data, "operations");
    ASSERT_TRUE(operations && yyjson_is_arr(operations));
    ASSERT_EQ(5u, yyjson_arr_size(operations));
    yyjson_val *remove_op = yyjson_arr_get(operations, 0);
    ASSERT_TRUE(remove_op && yyjson_is_obj(remove_op));
    ASSERT_STR_EQ("remove_behavior_link",
                  yyjson_get_str(yyjson_obj_get(remove_op, "op")));
    ASSERT_EQ(0u, (uint32_t)yyjson_get_uint(
                      yyjson_obj_get(remove_op, "status")));
    yyjson_val *deleted = yyjson_obj_get(data, "deleted_objects");
    ASSERT_TRUE(deleted && yyjson_is_arr(deleted));
    ASSERT_TRUE(yyjson_arr_size(deleted) >= 1u);
    yyjson_doc_free(doc);
}

TEST(cli, debug_probe_remove_link_infers_endpoints) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    char args[1024];
    snprintf(args, sizeof(args),
             "-f json debug probe 2d-text --behavior 237 --remove-link 213 "
             "--name InsertedProbe --text \"loading trace\" \"%s\" --dry-run",
             NMO_TEST_DATA_FILE("Ballance/base.cmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);
    ASSERT_STR_EQ(json_envelope_command(doc), "debug.probe");

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(data, "ok")));
    yyjson_val *operations = yyjson_obj_get(data, "operations");
    ASSERT_TRUE(operations && yyjson_is_arr(operations));
    ASSERT_EQ(5u, yyjson_arr_size(operations));
    ASSERT_STR_EQ("remove_behavior_link",
                  yyjson_get_str(yyjson_obj_get(yyjson_arr_get(operations, 0), "op")));
    ASSERT_STR_EQ("add_behavior_link",
                  yyjson_get_str(yyjson_obj_get(yyjson_arr_get(operations, 3), "op")));
    ASSERT_STR_EQ("add_behavior_link",
                  yyjson_get_str(yyjson_obj_get(yyjson_arr_get(operations, 4), "op")));
    yyjson_doc_free(doc);
}

TEST(cli, debug_probe_delay_applies_to_inserted_input_link) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    const char *output = "test_debug_probe_delay_2d_text.cmo";
    remove(output);

    char args[1024];
    snprintf(args, sizeof(args),
             "-f json debug probe 2d-text --behavior 237 --remove-link 213 "
             "--delay 4 --name InsertedProbe --text \"loading trace\" "
             "\"%s\" -o \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/base.cmo"), output);
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);
    ASSERT_STR_EQ(json_envelope_command(doc), "debug.probe");

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(data, "ok")));
    yyjson_val *operations = yyjson_obj_get(data, "operations");
    ASSERT_TRUE(operations && yyjson_is_arr(operations));
    ASSERT_EQ(5u, yyjson_arr_size(operations));
    yyjson_val *node_op = yyjson_arr_get(operations, 1);
    nmo_object_id_t input_on_id =
        json_operation_handle_id(node_op, "input:On");
    nmo_object_id_t output_exit_on_id =
        json_operation_handle_id(node_op, "output:Exit On");
    ASSERT_TRUE(input_on_id != 0u);
    ASSERT_TRUE(output_exit_on_id != 0u);
    yyjson_doc_free(doc);

    int16_t input_delay = 0;
    int16_t output_delay = 0;
    ASSERT_TRUE(read_behavior_link_delay_by_ios(output, 232u, input_on_id,
                                                &input_delay));
    ASSERT_TRUE(read_behavior_link_delay_by_ios(output, output_exit_on_id, 150u,
                                                &output_delay));
    ASSERT_EQ(4, input_delay);
    ASSERT_EQ(0, output_delay);
    remove(output);
}

TEST(cli, debug_probe_remove_link_preserves_original_delay) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    const char *delayed_input = "test_debug_probe_source_delay.cmo";
    const char *output = "test_debug_probe_preserve_delay.cmo";
    remove(delayed_input);
    remove(output);

    char set_delay_args[1024];
    snprintf(set_delay_args, sizeof(set_delay_args),
             "script link set-delay --link 213 --delay 6 \"%s\" -o \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/base.cmo"), delayed_input);
    yyjson_doc *delay_doc = run_cli_json(set_delay_args);
    ASSERT_NOT_NULL(delay_doc);
    ASSERT_STR_EQ(json_envelope_command(delay_doc), "script.link.set-delay");
    ASSERT_TRUE(yyjson_get_bool(
        yyjson_obj_get(json_envelope_data(delay_doc), "ok")));
    yyjson_doc_free(delay_doc);

    char args[1024];
    snprintf(args, sizeof(args),
             "debug probe 2d-text --behavior 237 --remove-link 213 "
             "--name InsertedProbe --text \"loading trace\" \"%s\" -o \"%s\"",
             delayed_input, output);
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);
    ASSERT_STR_EQ(json_envelope_command(doc), "debug.probe");

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(data, "ok")));
    yyjson_val *operations = yyjson_obj_get(data, "operations");
    ASSERT_TRUE(operations && yyjson_is_arr(operations));
    ASSERT_EQ(5u, yyjson_arr_size(operations));
    yyjson_val *node_op = yyjson_arr_get(operations, 1);
    nmo_object_id_t input_on_id =
        json_operation_handle_id(node_op, "input:On");
    nmo_object_id_t output_exit_on_id =
        json_operation_handle_id(node_op, "output:Exit On");
    ASSERT_TRUE(input_on_id != 0u);
    ASSERT_TRUE(output_exit_on_id != 0u);
    yyjson_doc_free(doc);

    int16_t input_delay = 0;
    int16_t output_delay = 0;
    ASSERT_TRUE(read_behavior_link_delay_by_ios(output, 232u, input_on_id,
                                                &input_delay));
    ASSERT_TRUE(read_behavior_link_delay_by_ios(output, output_exit_on_id, 150u,
                                                &output_delay));
    ASSERT_EQ(6, input_delay);
    ASSERT_EQ(0, output_delay);
    remove(delayed_input);
    remove(output);
}

TEST(cli, debug_probe_report_created_ids_match_saved_file) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    const char *output = "test_debug_probe_report_saved_ids.cmo";
    remove(output);

    char args[1024];
    snprintf(args, sizeof(args),
             "debug probe 2d-text --behavior 237 --remove-link 213 "
             "--name InsertedProbe --text \"loading trace\" \"%s\" -o \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/base.cmo"), output);
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);
    ASSERT_STR_EQ(json_envelope_command(doc), "debug.probe");

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(data, "ok")));
    yyjson_val *operations = yyjson_obj_get(data, "operations");
    ASSERT_TRUE(operations && yyjson_is_arr(operations));
    ASSERT_EQ(5u, yyjson_arr_size(operations));

    nmo_object_id_t link1_id = (nmo_object_id_t)yyjson_get_uint(
        yyjson_obj_get(yyjson_arr_get(operations, 3), "result_id"));
    nmo_object_id_t link2_id = (nmo_object_id_t)yyjson_get_uint(
        yyjson_obj_get(yyjson_arr_get(operations, 4), "result_id"));
    ASSERT_TRUE(link1_id != 0u);
    ASSERT_TRUE(link2_id != 0u);
    ASSERT_TRUE(saved_object_exists(output, link1_id));
    ASSERT_TRUE(saved_object_exists(output, link2_id));

    yyjson_doc_free(doc);
    remove(output);
}

TEST(cli, debug_probe_console_dry_run_reports_edit_plan) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    char args[1024];
    snprintf(args, sizeof(args),
             "-f json debug probe console --behavior 237 "
             "--name ConsoleProbe \"%s\" --dry-run",
             NMO_TEST_DATA_FILE("Ballance/base.cmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);
    ASSERT_STR_EQ(json_envelope_command(doc), "debug.probe");

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(data, "ok")));
    ASSERT_STR_EQ("console", yyjson_get_str(yyjson_obj_get(data, "probe_kind")));
    yyjson_val *created = yyjson_obj_get(data, "created_objects");
    ASSERT_TRUE(created && yyjson_is_arr(created));
    ASSERT_TRUE(yyjson_arr_size(created) > 1u);
    yyjson_doc_free(doc);
}

TEST(cli, debug_probe_console_text_option_uses_edit_plan) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    char args[1024];
    snprintf(args, sizeof(args),
             "-f json debug probe console --behavior 237 "
             "--name ConsoleProbe --text \"loading trace\" \"%s\" --dry-run",
             NMO_TEST_DATA_FILE("Ballance/base.cmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);
    ASSERT_STR_EQ(json_envelope_command(doc), "debug.probe");

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(data, "ok")));
    ASSERT_STR_EQ("console", yyjson_get_str(yyjson_obj_get(data, "probe_kind")));
    yyjson_val *operations = yyjson_obj_get(data, "operations");
    ASSERT_TRUE(operations && yyjson_is_arr(operations));
    ASSERT_EQ(2u, yyjson_arr_size(operations));
    ASSERT_STR_EQ("set_parameter_value",
                  yyjson_get_str(yyjson_obj_get(
                      yyjson_arr_get(operations, 1), "op")));
    ASSERT_TRUE(yyjson_get_uint(yyjson_obj_get(
                    yyjson_arr_get(operations, 1), "result_id")) != 0u);
    yyjson_doc_free(doc);
}

TEST(cli, debug_probe_debug_output_dry_run_reports_edit_plan) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    char args[1024];
    snprintf(args, sizeof(args),
             "-f json debug probe debug-output --behavior 237 "
             "--name DebugOutputProbe \"%s\" --dry-run",
             NMO_TEST_DATA_FILE("Ballance/base.cmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);
    ASSERT_STR_EQ(json_envelope_command(doc), "debug.probe");

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(data, "ok")));
    ASSERT_STR_EQ("debug-output",
                  yyjson_get_str(yyjson_obj_get(data, "probe_kind")));
    yyjson_val *operations = yyjson_obj_get(data, "operations");
    ASSERT_TRUE(operations && yyjson_is_arr(operations));
    ASSERT_EQ(1u, yyjson_arr_size(operations));
    yyjson_val *created = yyjson_obj_get(data, "created_objects");
    ASSERT_TRUE(created && yyjson_is_arr(created));
    ASSERT_TRUE(yyjson_arr_size(created) > 1u);
    yyjson_doc_free(doc);
}

TEST(cli, debug_probe_debug_output_text_option_uses_edit_plan) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    char args[1024];
    snprintf(args, sizeof(args),
             "-f json debug probe debug-output --behavior 237 "
             "--name DebugOutputProbe --text \"loading trace\" \"%s\" --dry-run",
             NMO_TEST_DATA_FILE("Ballance/base.cmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);
    ASSERT_STR_EQ(json_envelope_command(doc), "debug.probe");

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(data, "ok")));
    ASSERT_STR_EQ("debug-output", yyjson_get_str(yyjson_obj_get(data, "probe_kind")));
    yyjson_val *operations = yyjson_obj_get(data, "operations");
    ASSERT_TRUE(operations && yyjson_is_arr(operations));
    ASSERT_EQ(2u, yyjson_arr_size(operations));
    ASSERT_STR_EQ("set_parameter_value",
                  yyjson_get_str(yyjson_obj_get(
                      yyjson_arr_get(operations, 1), "op")));
    ASSERT_TRUE(yyjson_get_uint(yyjson_obj_get(
                    yyjson_arr_get(operations, 1), "result_id")) != 0u);
    yyjson_doc_free(doc);
}

TEST(cli, debug_probe_message_logger_text_option_uses_edit_plan) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    char args[1024];
    snprintf(args, sizeof(args),
             "-f json debug probe message-logger --behavior 2172 "
             "--name MessageLoggerProbe --text \"message trace\" \"%s\" --dry-run",
             NMO_TEST_DATA_FILE("Ballance/base.cmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);
    ASSERT_STR_EQ(json_envelope_command(doc), "debug.probe");

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(data, "ok")));
    ASSERT_STR_EQ("message-logger",
                  yyjson_get_str(yyjson_obj_get(data, "probe_kind")));
    ASSERT_EQ(1667u, yyjson_get_uint(yyjson_obj_get(data, "message_node_id")));
    ASSERT_STR_EQ("message_flow",
                  yyjson_get_str(yyjson_obj_get(data, "probe_selector")));
    yyjson_val *diag = yyjson_obj_get(data, "probe_selector_diagnostics");
    ASSERT_NOT_NULL(diag);
    ASSERT_STR_EQ("auto", yyjson_get_str(yyjson_obj_get(diag, "mode")));
    ASSERT_STR_EQ("selected", yyjson_get_str(yyjson_obj_get(diag, "status")));
    ASSERT_EQ(1667u,
              yyjson_get_uint(yyjson_obj_get(diag, "selected_node_id")));
    ASSERT_EQ(2152u,
              yyjson_get_uint(yyjson_obj_get(diag, "selected_link_id")));
    yyjson_val *safe = yyjson_obj_get(diag, "safe_insertion");
    ASSERT_NOT_NULL(safe);
    ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(safe, "selected")));
    ASSERT_EQ(1667u,
              yyjson_get_uint(yyjson_obj_get(safe, "selected_node_id")));
    ASSERT_EQ(2152u,
              yyjson_get_uint(yyjson_obj_get(safe, "remove_link_id")));
    ASSERT_TRUE(yyjson_get_uint(
                    yyjson_obj_get(safe, "insert_from_io_id")) != 0u);
    ASSERT_TRUE(yyjson_get_uint(
                    yyjson_obj_get(safe, "insert_to_io_id")) != 0u);
    yyjson_val *candidates = yyjson_obj_get(diag, "candidates");
    ASSERT_TRUE(candidates && yyjson_is_arr(candidates));
    ASSERT_EQ(1u, yyjson_arr_size(candidates));
    yyjson_val *candidate = yyjson_arr_get(candidates, 0);
    ASSERT_EQ(1667u, yyjson_get_uint(yyjson_obj_get(candidate, "node_id")));
    ASSERT_EQ(2172u, yyjson_get_uint(yyjson_obj_get(candidate, "parent_id")));
    ASSERT_EQ(2172u, yyjson_get_uint(
                          yyjson_obj_get(candidate, "boundary_behavior_id")));
    ASSERT_NOT_NULL(yyjson_get_str(yyjson_obj_get(candidate, "bb_guid")));
    ASSERT_NOT_NULL(yyjson_get_str(yyjson_obj_get(candidate, "proto_name")));
    ASSERT_STR_EQ("sender", yyjson_get_str(yyjson_obj_get(candidate, "role")));
    ASSERT_FLOAT_EQ(1.0,
                    yyjson_get_real(yyjson_obj_get(candidate, "confidence")),
                    0.001);
    yyjson_val *operations = yyjson_obj_get(data, "operations");
    ASSERT_TRUE(operations && yyjson_is_arr(operations));
    ASSERT_EQ(5u, yyjson_arr_size(operations));
    ASSERT_STR_EQ("remove_behavior_link",
                  yyjson_get_str(yyjson_obj_get(
                      yyjson_arr_get(operations, 0), "op")));
    ASSERT_STR_EQ("add_node",
                  yyjson_get_str(yyjson_obj_get(
                      yyjson_arr_get(operations, 1), "op")));
    ASSERT_STR_EQ("set_parameter_value",
                  yyjson_get_str(yyjson_obj_get(
                      yyjson_arr_get(operations, 2), "op")));
    ASSERT_TRUE(yyjson_get_uint(yyjson_obj_get(
                    yyjson_arr_get(operations, 2), "result_id")) != 0u);
    ASSERT_STR_EQ("add_behavior_link",
                  yyjson_get_str(yyjson_obj_get(
                      yyjson_arr_get(operations, 3), "op")));
    ASSERT_STR_EQ("add_behavior_link",
                  yyjson_get_str(yyjson_obj_get(
                      yyjson_arr_get(operations, 4), "op")));
    yyjson_doc_free(doc);
}

TEST(cli, debug_probe_message_logger_analyzes_message_node_without_display_name) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    char args[1024];
    snprintf(args, sizeof(args),
             "-f json debug probe message-logger --behavior 2172 "
             "--message-node 1667 --name MessageLoggerProbe "
             "--text \"message trace\" \"%s\" --dry-run",
             NMO_TEST_DATA_FILE("Ballance/base.cmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);
    ASSERT_STR_EQ(json_envelope_command(doc), "debug.probe");

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(data, "ok")));
    ASSERT_STR_EQ("message-logger",
                  yyjson_get_str(yyjson_obj_get(data, "probe_kind")));
    ASSERT_EQ(1667u, yyjson_get_uint(yyjson_obj_get(data, "message_node_id")));
    ASSERT_STR_EQ("message_flow",
                  yyjson_get_str(yyjson_obj_get(data, "probe_selector")));
    yyjson_val *diag = yyjson_obj_get(data, "probe_selector_diagnostics");
    ASSERT_NOT_NULL(diag);
    ASSERT_STR_EQ("explicit_node", yyjson_get_str(yyjson_obj_get(diag, "mode")));
    ASSERT_STR_EQ("selected", yyjson_get_str(yyjson_obj_get(diag, "status")));
    ASSERT_EQ(1667u,
              yyjson_get_uint(yyjson_obj_get(diag, "selected_node_id")));
    yyjson_val *candidates = yyjson_obj_get(diag, "candidates");
    ASSERT_TRUE(candidates && yyjson_is_arr(candidates));
    ASSERT_EQ(1u, yyjson_arr_size(candidates));
    yyjson_doc_free(doc);
}

TEST(cli, debug_probe_message_logger_inserts_on_selected_message_link) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    char args[1024];
    snprintf(args, sizeof(args),
             "-f json debug probe message-logger --behavior 2172 "
             "--message-node 1667 --remove-link 2152 "
             "--name MessageLoggerProbe --text \"message trace\" "
             "\"%s\" --dry-run",
             NMO_TEST_DATA_FILE("Ballance/base.cmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);
    ASSERT_STR_EQ(json_envelope_command(doc), "debug.probe");

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(data, "ok")));
    ASSERT_EQ(1667u, yyjson_get_uint(yyjson_obj_get(data, "message_node_id")));
    ASSERT_STR_EQ("message_flow",
                  yyjson_get_str(yyjson_obj_get(data, "probe_selector")));
    yyjson_val *diag = yyjson_obj_get(data, "probe_selector_diagnostics");
    ASSERT_NOT_NULL(diag);
    ASSERT_STR_EQ("explicit_link", yyjson_get_str(yyjson_obj_get(diag, "mode")));
    ASSERT_STR_EQ("selected", yyjson_get_str(yyjson_obj_get(diag, "status")));
    ASSERT_EQ(1667u,
              yyjson_get_uint(yyjson_obj_get(diag, "selected_node_id")));
    ASSERT_EQ(2152u,
              yyjson_get_uint(yyjson_obj_get(diag, "selected_link_id")));
    yyjson_val *operations = yyjson_obj_get(data, "operations");
    ASSERT_TRUE(operations && yyjson_is_arr(operations));
    ASSERT_EQ(5u, yyjson_arr_size(operations));
    ASSERT_STR_EQ("remove_behavior_link",
                  yyjson_get_str(yyjson_obj_get(
                      yyjson_arr_get(operations, 0), "op")));
    ASSERT_STR_EQ("add_behavior_link",
                  yyjson_get_str(yyjson_obj_get(
                      yyjson_arr_get(operations, 3), "op")));
    ASSERT_STR_EQ("add_behavior_link",
                  yyjson_get_str(yyjson_obj_get(
                      yyjson_arr_get(operations, 4), "op")));
    yyjson_doc_free(doc);
}

TEST(cli, debug_probe_parameter_logger_connects_source_parameter) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    char args[1024];
    snprintf(args, sizeof(args),
             "-f json debug probe parameter-logger --behavior 237 "
             "--name ParameterLoggerProbe --parameter 234 \"%s\" --dry-run",
             NMO_TEST_DATA_FILE("Ballance/base.cmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);
    ASSERT_STR_EQ(json_envelope_command(doc), "debug.probe");

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(data, "ok")));
    ASSERT_STR_EQ("parameter-logger",
                  yyjson_get_str(yyjson_obj_get(data, "probe_kind")));
    yyjson_val *operations = yyjson_obj_get(data, "operations");
    ASSERT_TRUE(operations && yyjson_is_arr(operations));
    ASSERT_EQ(2u, yyjson_arr_size(operations));
    ASSERT_STR_EQ("add_node",
                  yyjson_get_str(yyjson_obj_get(
                      yyjson_arr_get(operations, 0), "op")));
    ASSERT_STR_EQ("connect_parameter",
                  yyjson_get_str(yyjson_obj_get(
                      yyjson_arr_get(operations, 1), "op")));
    ASSERT_TRUE(yyjson_get_uint(yyjson_obj_get(
                    yyjson_arr_get(operations, 1), "result_id")) != 0u);
    yyjson_doc_free(doc);
}

TEST(cli, debug_probe_data_cell_logger_uses_edit_plan) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    char args[1024];
    snprintf(args, sizeof(args),
             "-f json debug probe data-cell-logger --behavior 5275 "
             "--dataarray 6067 --row 0 --col 1 \"%s\" --dry-run",
             NMO_TEST_DATA_FILE("Ballance/base.cmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);
    ASSERT_STR_EQ(json_envelope_command(doc), "debug.probe");

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(data, "ok")));
    ASSERT_STR_EQ("data-cell-logger",
                  yyjson_get_str(yyjson_obj_get(data, "probe_kind")));
    ASSERT_STR_EQ("data_cell_write",
                  yyjson_get_str(yyjson_obj_get(data, "probe_selector")));
    yyjson_val *diag = yyjson_obj_get(data, "probe_selector_diagnostics");
    ASSERT_NOT_NULL(diag);
    ASSERT_STR_EQ("explicit_data_cell",
                  yyjson_get_str(yyjson_obj_get(diag, "mode")));
    ASSERT_STR_EQ("selected", yyjson_get_str(yyjson_obj_get(diag, "status")));
    yyjson_val *operations = yyjson_obj_get(data, "operations");
    ASSERT_TRUE(operations && yyjson_is_arr(operations));
    ASSERT_EQ(2u, yyjson_arr_size(operations));
    ASSERT_STR_EQ("add_node",
                  yyjson_get_str(yyjson_obj_get(yyjson_arr_get(operations, 0), "op")));
    yyjson_val *set_op = yyjson_arr_get(operations, 1);
    ASSERT_TRUE(set_op && yyjson_is_obj(set_op));
    ASSERT_STR_EQ("set_parameter_value",
                  yyjson_get_str(yyjson_obj_get(set_op, "op")));
    ASSERT_EQ(0u, (uint32_t)yyjson_get_uint(
                      yyjson_obj_get(set_op, "status")));
    ASSERT_TRUE(yyjson_get_uint(yyjson_obj_get(set_op, "result_id")) != 0u);
    yyjson_doc_free(doc);
}

TEST(cli, debug_probe_data_cell_logger_reports_explicit_write_node) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    char args[1024];
    snprintf(args, sizeof(args),
             "-f json debug probe data-cell-logger --behavior 3880 "
             "--dataarray 6067 --row 0 --col 1 --write-node 3871 "
             "--remove-link 3874 "
             "\"%s\" --dry-run",
             NMO_TEST_DATA_FILE("Ballance/base.cmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);
    ASSERT_STR_EQ(json_envelope_command(doc), "debug.probe");

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(data, "ok")));
    ASSERT_STR_EQ("data_cell_write",
                  yyjson_get_str(yyjson_obj_get(data, "probe_selector")));
    yyjson_val *diag = yyjson_obj_get(data, "probe_selector_diagnostics");
    ASSERT_NOT_NULL(diag);
    ASSERT_STR_EQ("explicit_node", yyjson_get_str(yyjson_obj_get(diag, "mode")));
    ASSERT_STR_EQ("selected", yyjson_get_str(yyjson_obj_get(diag, "status")));
    ASSERT_EQ(3871u,
              yyjson_get_uint(yyjson_obj_get(diag, "selected_node_id")));
    ASSERT_EQ(3874u,
              yyjson_get_uint(yyjson_obj_get(diag, "selected_link_id")));
    yyjson_val *candidates = yyjson_obj_get(diag, "candidates");
    ASSERT_TRUE(candidates && yyjson_is_arr(candidates));
    ASSERT_EQ(1u, yyjson_arr_size(candidates));
    yyjson_val *candidate = yyjson_arr_get(candidates, 0);
    ASSERT_EQ(3871u, yyjson_get_uint(yyjson_obj_get(candidate, "node_id")));
    ASSERT_STR_EQ("data_writer", yyjson_get_str(yyjson_obj_get(candidate, "role")));
    yyjson_val *operations = yyjson_obj_get(data, "operations");
    ASSERT_TRUE(operations && yyjson_is_arr(operations));
    ASSERT_EQ(5u, yyjson_arr_size(operations));
    ASSERT_STR_EQ("remove_behavior_link",
                  yyjson_get_str(yyjson_obj_get(
                      yyjson_arr_get(operations, 0), "op")));
    ASSERT_STR_EQ("add_behavior_link",
                  yyjson_get_str(yyjson_obj_get(
                      yyjson_arr_get(operations, 3), "op")));
    ASSERT_STR_EQ("add_behavior_link",
                  yyjson_get_str(yyjson_obj_get(
                      yyjson_arr_get(operations, 4), "op")));
    yyjson_val *diff = yyjson_obj_get(data, "diff");
    ASSERT_TRUE(diff && yyjson_is_obj(diff));
    yyjson_val *graph_edge_diff = yyjson_obj_get(diff, "graph_edge_diff");
    ASSERT_TRUE(graph_edge_diff && yyjson_is_obj(graph_edge_diff));
    yyjson_val *deleted = yyjson_obj_get(graph_edge_diff, "deleted");
    ASSERT_TRUE(deleted && yyjson_is_arr(deleted));
    yyjson_val *deleted_edge = yyjson_arr_get(deleted, 0);
    ASSERT_TRUE(deleted_edge && yyjson_is_obj(deleted_edge));
    ASSERT_EQ(3874u,
              yyjson_get_uint(yyjson_obj_get(deleted_edge, "object_id")));
    yyjson_val *before = yyjson_obj_get(deleted_edge, "before");
    ASSERT_TRUE(before && yyjson_is_obj(before));
    ASSERT_EQ(3839u, yyjson_get_uint(yyjson_obj_get(before, "from_io_id")));
    ASSERT_EQ(3861u, yyjson_get_uint(yyjson_obj_get(before, "to_io_id")));
    yyjson_val *created = yyjson_obj_get(graph_edge_diff, "created");
    ASSERT_TRUE(created && yyjson_is_arr(created));
    ASSERT_TRUE(yyjson_arr_size(created) >= 2u);
    yyjson_val *created_edge = yyjson_arr_get(created, 0);
    ASSERT_TRUE(created_edge && yyjson_is_obj(created_edge));
    yyjson_val *after = yyjson_obj_get(created_edge, "after");
    ASSERT_TRUE(after && yyjson_is_obj(after));
    ASSERT_TRUE(yyjson_obj_get(after, "from_io_id") != NULL);
    ASSERT_TRUE(yyjson_obj_get(after, "to_io_id") != NULL);
    yyjson_doc_free(doc);
}

TEST(cli, debug_probe_data_cell_logger_inserts_on_selected_write_link) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    char args[1024];
    snprintf(args, sizeof(args),
             "-f json debug probe data-cell-logger --behavior 3880 "
             "--dataarray 6067 --row 0 --col 1 --write-link 3874 "
             "\"%s\" --dry-run",
             NMO_TEST_DATA_FILE("Ballance/base.cmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);
    ASSERT_STR_EQ(json_envelope_command(doc), "debug.probe");

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(data, "ok")));
    ASSERT_STR_EQ("data_cell_write",
                  yyjson_get_str(yyjson_obj_get(data, "probe_selector")));
    yyjson_val *diag = yyjson_obj_get(data, "probe_selector_diagnostics");
    ASSERT_NOT_NULL(diag);
    ASSERT_STR_EQ("explicit_link", yyjson_get_str(yyjson_obj_get(diag, "mode")));
    ASSERT_STR_EQ("selected", yyjson_get_str(yyjson_obj_get(diag, "status")));
    ASSERT_EQ(3874u,
              yyjson_get_uint(yyjson_obj_get(diag, "selected_link_id")));
    yyjson_val *operations = yyjson_obj_get(data, "operations");
    ASSERT_TRUE(operations && yyjson_is_arr(operations));
    ASSERT_EQ(5u, yyjson_arr_size(operations));
    ASSERT_STR_EQ("remove_behavior_link",
                  yyjson_get_str(yyjson_obj_get(
                      yyjson_arr_get(operations, 0), "op")));
    ASSERT_STR_EQ("add_node",
                  yyjson_get_str(yyjson_obj_get(
                      yyjson_arr_get(operations, 1), "op")));
    ASSERT_STR_EQ("set_parameter_value",
                  yyjson_get_str(yyjson_obj_get(
                      yyjson_arr_get(operations, 2), "op")));
    ASSERT_STR_EQ("add_behavior_link",
                  yyjson_get_str(yyjson_obj_get(
                      yyjson_arr_get(operations, 3), "op")));
    ASSERT_STR_EQ("add_behavior_link",
                  yyjson_get_str(yyjson_obj_get(
                      yyjson_arr_get(operations, 4), "op")));
    yyjson_doc_free(doc);
}

TEST(cli, debug_probe_data_cell_logger_rejects_cross_boundary_write_operation) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    char args[1024];
    snprintf(args, sizeof(args),
             "-f json debug probe data-cell-logger --behavior 3880 "
             "--dataarray 6067 --row 0 --col 1 --write-operation 3791 "
             "--remove-link 3874 \"%s\" --dry-run",
             NMO_TEST_DATA_FILE("Ballance/base.cmo"));
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NE(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_NOT_NULL(result.output);
    ASSERT_STR_CONTAINS(result.output, "unsafe_probe_insertion");
    ASSERT_STR_CONTAINS(result.output, "write-operation is outside the selected behavior boundary");
    free(result.output);
}

TEST(cli, debug_probe_data_cell_logger_accepts_operation_consumer_link) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    char args[1024];
    snprintf(args, sizeof(args),
             "-f json debug probe data-cell-logger --behavior 3798 "
             "--dataarray 6067 --row 0 --col 1 --write-operation 3791 "
             "--remove-link 3780 \"%s\" --dry-run",
             NMO_TEST_DATA_FILE("Ballance/base.cmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);
    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(data, "ok")));
    yyjson_val *diag = yyjson_obj_get(data, "probe_selector_diagnostics");
    ASSERT_NOT_NULL(diag);
    ASSERT_STR_EQ("explicit_operation",
                  yyjson_get_str(yyjson_obj_get(diag, "mode")));
    ASSERT_STR_EQ("selected", yyjson_get_str(yyjson_obj_get(diag, "status")));
    ASSERT_EQ(3791u,
              yyjson_get_uint(yyjson_obj_get(diag, "selected_operation_id")));
    ASSERT_EQ(3780u,
              yyjson_get_uint(yyjson_obj_get(diag, "selected_link_id")));
    yyjson_val *safe = yyjson_obj_get(diag, "safe_insertion");
    ASSERT_NOT_NULL(safe);
    ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(safe, "selected")));
    ASSERT_EQ(3791u,
              yyjson_get_uint(yyjson_obj_get(safe, "selected_operation_id")));
    ASSERT_EQ(3780u,
              yyjson_get_uint(yyjson_obj_get(safe, "remove_link_id")));
    yyjson_val *candidates = yyjson_obj_get(diag, "candidates");
    ASSERT_TRUE(candidates && yyjson_is_arr(candidates));
    ASSERT_EQ(1u, yyjson_arr_size(candidates));
    yyjson_val *candidate = yyjson_arr_get(candidates, 0);
    ASSERT_EQ(3791u,
              yyjson_get_uint(yyjson_obj_get(candidate, "operation_id")));
    ASSERT_EQ(3780u,
              yyjson_get_uint(yyjson_obj_get(candidate, "link_id")));
    ASSERT_EQ(3798u, yyjson_get_uint(
                          yyjson_obj_get(candidate, "boundary_behavior_id")));
    ASSERT_EQ(6067u,
              yyjson_get_uint(yyjson_obj_get(candidate, "dataarray_id")));
    ASSERT_STR_EQ("{6BD010E2-115617EA}",
                  yyjson_get_str(
                      yyjson_obj_get(candidate, "column_type_guid")));
    ASSERT_EQ(3789u,
              yyjson_get_uint(
                  yyjson_obj_get(candidate, "source_parameter_id")));
    ASSERT_EQ(3717u,
              yyjson_get_uint(
                  yyjson_obj_get(candidate, "value_parameter_id")));
    ASSERT_STR_EQ("data_write_operation",
                  yyjson_get_str(yyjson_obj_get(candidate, "role")));
    yyjson_val *operations = yyjson_obj_get(data, "operations");
    ASSERT_TRUE(operations && yyjson_is_arr(operations));
    ASSERT_EQ(5u, yyjson_arr_size(operations));
    yyjson_doc_free(doc);
}

TEST(cli, debug_probe_data_cell_logger_auto_rejects_multi_link_write_node) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    char args[1024];
    snprintf(args, sizeof(args),
             "-f json debug probe data-cell-logger --behavior 3880 "
             "--dataarray 6067 --row 0 --col 1 "
             "\"%s\" --dry-run",
             NMO_TEST_DATA_FILE("Ballance/base.cmo"));
    cli_run_result_t result = run_cli_capture(args);
    ASSERT_NE(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_NOT_NULL(result.output);
    ASSERT_STR_CONTAINS(result.output, "unsafe_probe_insertion");
    ASSERT_STR_CONTAINS(result.output, "3873,3874");
    free(result.output);
}

TEST(cli, debug_probe_control_marker_dry_run_reports_edit_plan) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    char args[1024];
    snprintf(args, sizeof(args),
             "-f json debug probe control-marker --behavior 237 "
             "--name ControlProbe \"%s\" --dry-run",
             NMO_TEST_DATA_FILE("Ballance/base.cmo"));
    yyjson_doc *doc = run_cli_json(args);
    ASSERT_NOT_NULL(doc);
    ASSERT_STR_EQ(json_envelope_command(doc), "debug.probe");

    yyjson_val *data = json_envelope_data(doc);
    ASSERT_NOT_NULL(data);
    ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(data, "ok")));
    ASSERT_STR_EQ("control-marker",
                  yyjson_get_str(yyjson_obj_get(data, "probe_kind")));
    yyjson_val *operations = yyjson_obj_get(data, "operations");
    ASSERT_TRUE(operations && yyjson_is_arr(operations));
    ASSERT_EQ(1u, yyjson_arr_size(operations));
    yyjson_val *created = yyjson_obj_get(data, "created_objects");
    ASSERT_TRUE(created && yyjson_is_arr(created));
    ASSERT_TRUE(yyjson_arr_size(created) > 1u);
    yyjson_doc_free(doc);
}

TEST(cli, debug_probe_rejects_invalid_probe_options) {
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    struct probe_case {
        const char *args;
        const char *message;
    } cases[] = {
        {
            "debug probe parameter-logger --behavior 237 "
            "\"" NMO_TEST_DATA_FILE("Ballance/base.cmo") "\" --dry-run",
            "parameter-logger requires --parameter",
        },
        {
            "debug probe parameter-logger --behavior 237 --parameter 234 "
            "--text bad \"" NMO_TEST_DATA_FILE("Ballance/base.cmo") "\" --dry-run",
            "parameter-logger uses --parameter, not --text",
        },
        {
            "debug probe data-cell-logger --behavior 237 --dataarray 2261 "
            "--row 0 \"" NMO_TEST_DATA_FILE("Ballance/base.cmo") "\" --dry-run",
            "data-cell-logger requires --dataarray",
        },
        {
            "debug probe control-marker --behavior 237 --text bad "
            "\"" NMO_TEST_DATA_FILE("Ballance/base.cmo") "\" --dry-run",
            "--text is only supported",
        },
        {
            "debug probe 2d-text --behavior 237 --parameter 234 "
            "\"" NMO_TEST_DATA_FILE("Ballance/base.cmo") "\" --dry-run",
            "--parameter is only supported",
        },
        {
            "debug probe 2d-text --behavior 999999 "
            "\"" NMO_TEST_DATA_FILE("Ballance/base.cmo") "\" --dry-run",
            "debug probe behavior not found",
        },
        {
            "debug probe parameter-logger --behavior 237 --parameter 999999 "
            "\"" NMO_TEST_DATA_FILE("Ballance/base.cmo") "\" --dry-run",
            "debug probe parameter not found",
        },
        {
            "debug probe data-cell-logger --behavior 237 --dataarray 999999 "
            "--row 0 --col 1 \"" NMO_TEST_DATA_FILE("Ballance/base.cmo") "\" --dry-run",
            "debug probe data array not found",
        },
        {
            "debug probe data-cell-logger --behavior 237 --dataarray 237 "
            "--row 0 --col 1 \"" NMO_TEST_DATA_FILE("Ballance/base.cmo") "\" --dry-run",
            "debug probe data array target is not a CKDataArray",
        },
        {
            "debug probe data-cell-logger --behavior 237 --dataarray 6067 "
            "--row 999999 --col 1 \"" NMO_TEST_DATA_FILE("Ballance/base.cmo") "\" --dry-run",
            "debug probe data cell is out of range",
        },
        {
            "debug probe data-cell-logger --behavior 237 --dataarray 6067 "
            "--row nope --col 1 \"" NMO_TEST_DATA_FILE("Ballance/base.cmo") "\" --dry-run",
            "Invalid --row",
        },
        {
            "debug probe data-cell-logger --behavior 3880 --dataarray 6067 "
            "--row 0 --col 1 --write-node 237 \""
            NMO_TEST_DATA_FILE("Ballance/base.cmo") "\" --dry-run",
            "debug probe write-node target is not a data write behavior",
        },
        {
            "debug probe data-cell-logger --behavior 3880 --dataarray 6067 "
            "--row 0 --col 1 --write-node 3871 \""
            NMO_TEST_DATA_FILE("Ballance/base.cmo") "\" --dry-run",
            "debug probe automatic data write insertion is unsafe",
        },
        {
            "debug probe data-cell-logger --behavior 3880 --dataarray 6067 "
            "--row 0 --col 1 --write-link 3874 --remove-link 3873 \""
            NMO_TEST_DATA_FILE("Ballance/base.cmo") "\" --dry-run",
            "debug probe --write-link conflicts with --remove-link",
        },
        {
            "debug probe data-cell-logger --behavior 3880 --dataarray 6067 "
            "--row 0 --col 1 --write-operation 3791 \""
            NMO_TEST_DATA_FILE("Ballance/base.cmo") "\" --dry-run",
            "debug probe write-operation requires --remove-link or explicit IO endpoints",
        },
        {
            "debug probe 2d-text --behavior 237 --write-node 3871 "
            "\"" NMO_TEST_DATA_FILE("Ballance/base.cmo") "\" --dry-run",
            "--write-node/--write-operation/--write-link are only supported",
        },
        {
            "debug probe 2d-text --behavior 237 --delay 10 "
            "\"" NMO_TEST_DATA_FILE("Ballance/base.cmo") "\" --dry-run",
            "--delay requires --from-io, --to-io, or --remove-link",
        },
        {
            "debug probe message-logger --behavior 237 --text trace "
            "\"" NMO_TEST_DATA_FILE("Ballance/base.cmo") "\" --dry-run",
            "candidates: []",
        },
        {
            "debug probe message-logger --behavior 237 --message-node 237 "
            "\"" NMO_TEST_DATA_FILE("Ballance/base.cmo") "\" --dry-run",
            "debug probe message-node target is not a message behavior",
        },
        {
            "debug probe message-logger --behavior 2172 --message-node 1667 "
            "--remove-link 2156 "
            "\"" NMO_TEST_DATA_FILE("Ballance/base.cmo") "\" --dry-run",
            "debug probe remove-link does not touch selected message-node",
        },
        {
            "debug probe 2d-text --behavior 237 --message-node 1667 "
            "\"" NMO_TEST_DATA_FILE("Ballance/base.cmo") "\" --dry-run",
            "--message-node is only supported for message-logger probes",
        },
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        cli_run_result_t result = run_cli_capture(cases[i].args);
        ASSERT_NOT_NULL(result.output);
        ASSERT_TRUE(result.exit_code != NMO_CLI_EXIT_SUCCESS);
        ASSERT_STR_CONTAINS(result.output, cases[i].message);
        free(result.output);
    }
}

TEST(cli, unknown_command_error) {
    char *output = run_cli("nonexistent foobar");
    ASSERT_NOT_NULL(output);
    /* Should show error or help */
    ASSERT_TRUE(strlen(output) > 0);
    free(output);
}

/* ============================================================================
 * Main
 * ============================================================================ */

#ifdef NMO_TEST_ENGINE_DISABLED
TEST(cli, behavior_run_requires_engine) {
    cli_run_result_t help = run_cli_capture("behavior run --help");
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, help.exit_code);
    ASSERT_NOT_NULL(help.output);
    ASSERT_STR_CONTAINS(help.output, "requires Engine");
    ASSERT_STR_CONTAINS(help.output, "-DNMO_BUILD_ENGINE=ON");
    free(help.output);

    cli_run_result_t run = run_cli_capture("behavior run engine-disabled-missing.nmo");
    ASSERT_EQ(NMO_CLI_EXIT_ARG_ERROR, run.exit_code);
    ASSERT_NOT_NULL(run.output);
    ASSERT_STR_CONTAINS(run.output, "Error: behavior run requires Engine");
    ASSERT_STR_CONTAINS(run.output, "-DNMO_BUILD_ENGINE=ON");
    free(run.output);
}
#endif

TEST_MAIN_BEGIN()
#ifdef NMO_TEST_ENGINE_DISABLED
    REGISTER_TEST(cli, behavior_run_requires_engine);
#endif

    /* completion */
    REGISTER_TEST(cli, completion_bash_matches_generated_file);
    REGISTER_TEST(cli, completion_powershell_alias_matches_generated_file);

    /* file commands */
    REGISTER_TEST(cli, file_info_text);
    REGISTER_TEST(cli, file_info_json);
    REGISTER_TEST(cli, global_yaml_format_is_rejected);
    REGISTER_TEST(cli, file_info_output_file_text);
    REGISTER_TEST(cli, file_info_output_file_json);
    REGISTER_TEST(cli, global_output_preserves_existing_file_on_failure);
    REGISTER_TEST(cli, file_stats_text);
    REGISTER_TEST(cli, file_stats_verbose);
    REGISTER_TEST(cli, file_stats_json);
    REGISTER_TEST(cli, file_space_reports_file_and_packed_sizes);
    REGISTER_TEST(cli, file_plugins_resolves_known_behavior_dependencies);
    REGISTER_TEST(cli, file_plugins_resolves_known_manager_dependencies);
    REGISTER_TEST(cli, file_plugins_resolves_exported_plugin_dependencies);
    REGISTER_TEST(cli, file_plugins_resolves_bbsample_plugin_dependencies);
    REGISTER_TEST(cli, file_plugins_ignores_null_guid_placeholder_dependencies);
    REGISTER_TEST(cli, file_classes_has_size_json);
    REGISTER_TEST(cli, file_classes_sort_by_size);

    /* object commands */
    REGISTER_TEST(cli, object_list_text);
    REGISTER_TEST(cli, object_list_class_filter);
    REGISTER_TEST(cli, object_list_json);
    REGISTER_TEST(cli, object_list_has_size_json);
    REGISTER_TEST(cli, object_list_has_size_text);
    REGISTER_TEST(cli, object_list_sort_by_size_json);
    REGISTER_TEST(cli, object_list_top_limits_output);
    REGISTER_TEST(cli, object_list_sort_and_top_combined);
    REGISTER_TEST(cli, object_list_fields_json_outputs_envelope);
    REGISTER_TEST(cli, query_commands_are_not_available);
    REGISTER_TEST(cli, entity_list_class_filter_accepts_entity_derived_class);
    REGISTER_TEST(cli, entity_list_class_filter_non_entity_class_returns_empty_result);

    /* validate commands */
    REGISTER_TEST(cli, validate_all_text);
    REGISTER_TEST(cli, validate_all_json);
    REGISTER_TEST(cli, validate_all_output_file_text);
    REGISTER_TEST(cli, validate_all_output_file_json);
    REGISTER_TEST(cli, validate_structure_text);
    REGISTER_TEST(cli, validate_structure_fix);
    REGISTER_TEST(cli, validate_references_text);
    REGISTER_TEST(cli, validate_references_json);
    REGISTER_TEST(cli, validate_references_strict_scans_before_failing);
    REGISTER_TEST(cli, validate_references_reports_typed_unresolved_refs);
    REGISTER_TEST(cli, validate_references_reports_nested_unresolved_refs);
    REGISTER_TEST(cli, validate_references_reports_skin_bone_unresolved_refs);
    REGISTER_TEST(cli, validate_references_reports_dataarray_unresolved_refs);
    REGISTER_TEST(cli, validate_references_normalize_saves_distinct_clean_output);
    REGISTER_TEST(cli, validate_references_normalize_preserves_clean_chunks);
    REGISTER_TEST(cli, validate_references_normalize_preserves_uncompressed_mode);
    REGISTER_TEST(cli, validate_references_normalize_rejects_input_overwrite);
    REGISTER_TEST(cli, validate_references_reports_raw_field_class_mismatch);
    REGISTER_TEST(cli, validate_references_reports_typed_scalar_class_mismatch);
    REGISTER_TEST(cli, validate_references_accepts_behavior_input_parameters);

    /* type commands */
    REGISTER_TEST(cli, type_list_text);
    REGISTER_TEST(cli, type_list_json);
    REGISTER_TEST(cli, type_class_tree_text);

    /* batch processing */
    REGISTER_TEST(cli, batch_file_info);
    REGISTER_TEST(cli, batch_file_info_json);
    REGISTER_TEST(cli, batch_file_info_output_file_text);
    REGISTER_TEST(cli, batch_validate_all);
    REGISTER_TEST(cli, batch_validate_all_output_file_text);

    /* convert command output redirection */
    REGISTER_TEST(cli, convert_version_output_file_text);
    REGISTER_TEST(cli, convert_version_output_file_json);
    REGISTER_TEST(cli, convert_version_fast_save_json_reports_durability);
    REGISTER_TEST(cli, convert_version_refuses_a_target_other_than_8);
    REGISTER_TEST(cli, convert_copy_output_and_report_files);
    REGISTER_TEST(cli, convert_copy_fast_save_json_reports_durability);
    REGISTER_TEST(cli, convert_merge_option_values_not_treated_as_files);
    REGISTER_TEST(cli, diff_chunks_object_option_value_not_treated_as_file);

    /* output-open failure handling */
    REGISTER_TEST(cli, file_info_output_open_failure);
    REGISTER_TEST(cli, validate_all_output_open_failure);
    REGISTER_TEST(cli, convert_copy_output_open_failure);

    /* object rename */
    REGISTER_TEST(cli, object_rename_json);
    REGISTER_TEST(cli, object_rename_text);
    REGISTER_TEST(cli, object_rename_name_collision);
    REGISTER_TEST(cli, object_rename_nonexistent_id);
    REGISTER_TEST(cli, object_rename_missing_output);
    REGISTER_TEST(cli, object_delete_batch_name_filter_saves);
    REGISTER_TEST(cli, object_delete_rejects_filter_option);
    REGISTER_TEST(cli, parameter_set_hex_dry_run_does_not_write_output);
    REGISTER_TEST(cli, parameter_set_hex_saves_output);

    /* convert strip --dry-run */
    REGISTER_TEST(cli, convert_strip_dry_run_json);
    REGISTER_TEST(cli, convert_strip_dry_run_no_file_written);
    REGISTER_TEST(cli, convert_strip_dry_run_no_output_required);
    REGISTER_TEST(cli, convert_strip_dry_run_text);
    REGISTER_TEST(cli, convert_strip_dry_run_no_matches_exit_0);

    /* resource list --sort */
    REGISTER_TEST(cli, resource_list_sort_by_size);
    REGISTER_TEST(cli, texture_list_uses_slot_dimensions_when_reader_dimensions_missing);
    REGISTER_TEST(cli, texture_show_accepts_exact_name_selector);
    REGISTER_TEST(cli, texture_show_name_selector_reports_missing_texture);
    REGISTER_TEST(cli, texture_show_reports_raw_slot_channels);
    REGISTER_TEST(cli, texture_extract_decodes_raw_slot);
    REGISTER_TEST(cli, texture_extract_applies_constant_reader_alpha);
    REGISTER_TEST(cli, texture_use_global_raw_slot_extracts_from_real_fixture);
    REGISTER_TEST(cli, texture_use_global_reader_slot_reports_mipmap_and_extracts);
    REGISTER_TEST(cli, texture_reader_alpha_plane_extracts_transparency);
    REGISTER_TEST(cli, texture_extract_reports_unsupported_empty_raw_slot);
    REGISTER_TEST(cli, animation_real_sample_reports_keyed_and_object_controllers);
    REGISTER_TEST(cli, animation_export_real_sample_preserves_controller_metadata);
    REGISTER_TEST(cli, animation_real_sample_reports_shared_format);
    REGISTER_TEST(cli, mesh_real_sample_reports_material_groups_and_exports_obj_mtl);
    REGISTER_TEST(cli, mesh_real_sample_reports_progressive_and_point_variants);
    REGISTER_TEST(cli, specialized_read_commands_accept_exact_name_selectors);
    REGISTER_TEST(cli, entity_show_names_camera_and_light_fields_as_the_engine_does);
    REGISTER_TEST(cli, object_read_commands_accept_exact_name_selectors);
    REGISTER_TEST(cli, name_selectors_report_family_specific_missing_errors);
    REGISTER_TEST(cli, id_selector_reports_requested_missing_id);
    REGISTER_TEST(cli, file_operand_may_precede_options);
    REGISTER_TEST(cli, global_options_may_follow_the_action);
    REGISTER_TEST(cli, unknown_options_are_rejected);
    REGISTER_TEST(cli, negative_numbers_are_positional_arguments);
    REGISTER_TEST(cli, help_after_double_dash_is_an_argument);
    REGISTER_TEST(cli, id_selector_reports_class_mismatch);
    REGISTER_TEST(cli, missing_output_explains_global_output_option);
    REGISTER_TEST(cli, global_output_preserves_umask_for_new_files_and_mode_on_replace);
    REGISTER_TEST(cli, too_many_plugins_are_rejected);

    /* chunk list --top */
    REGISTER_TEST(cli, chunk_list_top_limits_output);

    /* JSON envelope */
    REGISTER_TEST(cli, json_schema_envelope);

    /* help/usage */
    REGISTER_TEST(cli, help_shows_groups);
    REGISTER_TEST(cli, help_documents_batch_supported_subset);
    REGISTER_TEST(cli, resource_replace_help_distinguishes_payload_from_texture_bitmap);
    REGISTER_TEST(cli, patch_apply_project_usage_mentions_dry_run);
    REGISTER_TEST(cli, patch_apply_help_mentions_project_generation);
    REGISTER_TEST(cli, debug_help_marks_output_as_diagnostic);
    REGISTER_TEST(cli, debug_probe_help_lists_probe_kinds);
    REGISTER_TEST(cli, debug_probe_2d_text_dry_run_reports_edit_plan);
    REGISTER_TEST(cli, debug_probe_2d_text_text_option_uses_edit_plan);
    REGISTER_TEST(cli, debug_probe_from_io_links_probe_input);
    REGISTER_TEST(cli, debug_probe_to_io_links_probe_output);
    REGISTER_TEST(cli, debug_probe_remove_link_inserts_probe);
    REGISTER_TEST(cli, debug_probe_remove_link_infers_endpoints);
    REGISTER_TEST(cli, debug_probe_delay_applies_to_inserted_input_link);
    REGISTER_TEST(cli, debug_probe_remove_link_preserves_original_delay);
    REGISTER_TEST(cli, debug_probe_report_created_ids_match_saved_file);
    REGISTER_TEST(cli, debug_probe_console_dry_run_reports_edit_plan);
    REGISTER_TEST(cli, debug_probe_console_text_option_uses_edit_plan);
    REGISTER_TEST(cli, debug_probe_debug_output_dry_run_reports_edit_plan);
    REGISTER_TEST(cli, debug_probe_debug_output_text_option_uses_edit_plan);
    REGISTER_TEST(cli, debug_probe_message_logger_text_option_uses_edit_plan);
    REGISTER_TEST(cli, debug_probe_message_logger_analyzes_message_node_without_display_name);
    REGISTER_TEST(cli, debug_probe_message_logger_inserts_on_selected_message_link);
    REGISTER_TEST(cli, debug_probe_parameter_logger_connects_source_parameter);
    REGISTER_TEST(cli, debug_probe_data_cell_logger_uses_edit_plan);
    REGISTER_TEST(cli, debug_probe_data_cell_logger_reports_explicit_write_node);
    REGISTER_TEST(cli, debug_probe_data_cell_logger_inserts_on_selected_write_link);
    REGISTER_TEST(cli, debug_probe_data_cell_logger_rejects_cross_boundary_write_operation);
    REGISTER_TEST(cli, debug_probe_data_cell_logger_accepts_operation_consumer_link);
    REGISTER_TEST(cli, debug_probe_data_cell_logger_auto_rejects_multi_link_write_node);
    REGISTER_TEST(cli, debug_probe_control_marker_dry_run_reports_edit_plan);
    REGISTER_TEST(cli, debug_probe_rejects_invalid_probe_options);
    REGISTER_TEST(cli, unknown_command_error);
TEST_MAIN_END()

