#include "../unit/engine_fixture.h"

#include "../../cli/nmo_cli_common.h"
#include "../../src/platform/platform.h"
#include "document/nmo_document_load.h"
#include "document/nmo_document_objects.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_parameterlocal_schemas.h"
#include "object/builtin/nmo_camera_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/nmo_ref.h"
#include "yyjson.h"

#ifndef _WIN32
#include <sys/wait.h>
#define RUN_POPEN popen
#define RUN_PCLOSE pclose
#else
#define RUN_POPEN _popen
#define RUN_PCLOSE _pclose
#endif

#define GUID_NOP NMO_GUID(0x302561c4, 0x0d282980)
#define GUID_UNKNOWN NMO_GUID(0x6e6d6f00, 0x756e6b6e)
#define GUID_OP NMO_GUID(0x2d5d6d01, 0x6a353eb0)
#define GUID_KEY_EVENT NMO_GUID(0x1af2274b, 0x6b8c1524)
#define GUID_ACTIVATE_SCRIPT NMO_GUID(0x4c7e7bc3, 0x0b693155)
#define GUID_SET_POSITION NMO_GUID(0xe456e78a, 0x456789aa)

typedef enum run_fixture_kind {
    RUN_UNKNOWN, RUN_LOOP, RUN_OPERATION, RUN_OK
} run_fixture_kind_t;

static void write_run_fixture(const char *path, run_fixture_kind_t kind,
                              nmo_object_id_t *out_behavior)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_guid_t guid = kind == RUN_OPERATION ? GUID_OP : GUID_NOP;
    nmo_object_id_t block = fixture_block(&f, guid, "First");
    nmo_object_id_t after = fixture_block(&f, GUID_NOP, "After");
    ASSERT_TRUE(block != 0 && after != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, block, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, block, 0),
                  BLOCK_IN(&f, kind == RUN_LOOP ? block : after, 0), 0);
    fixture_commit(&f, NULL);
    if (kind == RUN_UNKNOWN) {
        ((nmo_behavior_state_t *)fixture_state(&f, block))->block_guid = GUID_UNKNOWN;
    }
    ASSERT_EQ(NMO_OK, nmo_document_internal_save_file(f.document, path, NULL, NULL));
    *out_behavior = kind == RUN_LOOP ? f.script_id : block;
    fixture_end(&f);
}

typedef struct run_result {
    char output[32768];
    int exit_code;
} run_result_t;

static run_result_t run_cli(const char *args)
{
    run_result_t result = {{0}, -1};
    char command[2048];
    /* the path unquoted, like the other CLI tests: cmd.exe strips the quotes of a command
       that starts with one */
    snprintf(command, sizeof(command), "%s %s 2>&1", NMO_CLI_PATH, args);
    FILE *pipe = RUN_POPEN(command, "r");
    if (pipe == NULL) {
        return result;
    }
    size_t length = fread(result.output, 1, sizeof(result.output) - 1, pipe);
    result.output[length] = '\0';
    bool complete = feof(pipe) && !ferror(pipe);
    int status = RUN_PCLOSE(pipe);
    if (!complete) {
        return result;
    }
    result.exit_code = status;
#ifndef _WIN32
    if (status >= 0 && WIFEXITED(status)) {
        result.exit_code = WEXITSTATUS(status);
    }
#endif
    return result;
}

TEST(cli_behavior_run, strict_reports_failures_in_json_even_when_quiet)
{
    const char *path = NMO_TEST_SCRATCH_FILE("cli_behavior_run_failure.cmo");
    const char *kinds[] = {"unknown block", "infinite loop", "operation"};
    int results[] = {0, 4, NMO_ERR_NOT_FOUND};
    const char *commands[] = {"--strict behavior run", "behavior run --strict"};
    for (int kind = RUN_UNKNOWN; kind <= RUN_OPERATION; kind++) {
        nmo_object_id_t behavior = 0;
        write_run_fixture(path, (run_fixture_kind_t)kind, &behavior);
        for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
            char args[1024];
            snprintf(args, sizeof(args),
                     "-f json %s --quiet --unknown pass --start all --frames 5 "
                     "--max-iterations 3 \"%s\"", commands[i], path);
            run_result_t result = run_cli(args);
            ASSERT_EQ(NMO_CLI_EXIT_STRICT_FAILURE, result.exit_code);
            yyjson_doc *doc = yyjson_read(result.output, strlen(result.output), 0);
            ASSERT_NOT_NULL(doc);
            yyjson_val *data = yyjson_obj_get(yyjson_doc_get_root(doc), "data");
            ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(data, "failed")));
            ASSERT_EQ(1u, yyjson_get_uint(yyjson_obj_get(data, "frames")));
            ASSERT_EQ(0u, yyjson_arr_size(yyjson_obj_get(data, "events")));
            yyjson_val *failure = yyjson_obj_get(data, "failure");
            ASSERT_NOT_NULL(failure);
            ASSERT_STR_EQ(kinds[kind], yyjson_get_str(yyjson_obj_get(failure, "kind")));
            ASSERT_EQ(behavior, yyjson_get_uint(yyjson_obj_get(failure, "behavior_id")));
            ASSERT_EQ(0u, yyjson_get_uint(yyjson_obj_get(failure, "frame")));
            ASSERT_EQ(results[kind], yyjson_get_sint(yyjson_obj_get(failure, "result")));
            yyjson_doc_free(doc);
        }
    }
    remove(path);
}

TEST(cli_behavior_run, default_unknown_policy_and_successful_strict_runs_still_succeed)
{
    const char *path = NMO_TEST_SCRATCH_FILE("cli_behavior_run_compatible.cmo");
    const char *options[] = {"--unknown stop", "--unknown pass", "--strict"};
    for (int i = 0; i < 3; i++) {
        nmo_object_id_t behavior = 0;
        write_run_fixture(path, i == 2 ? RUN_OK : RUN_UNKNOWN, &behavior);
        char args[1024];
        snprintf(args, sizeof(args), "-f json behavior run %s --start all --frames 2 \"%s\"",
                 options[i], path);
        run_result_t result = run_cli(args);
        ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
        yyjson_doc *doc = yyjson_read(result.output, strlen(result.output), 0);
        ASSERT_NOT_NULL(doc);
        yyjson_val *data = yyjson_obj_get(yyjson_doc_get_root(doc), "data");
        ASSERT_FALSE(yyjson_get_bool(yyjson_obj_get(data, "failed")));
        ASSERT_NULL(yyjson_obj_get(data, "failure"));
        ASSERT_EQ(2u, yyjson_get_uint(yyjson_obj_get(data, "frames")));
        ASSERT_EQ(i == 0 ? 1u : 2u, yyjson_get_uint(yyjson_obj_get(data, "block_executions")));
        yyjson_doc_free(doc);
    }
    remove(path);
}

TEST(cli_behavior_run, strict_text_names_the_failure)
{
    const char *path = NMO_TEST_SCRATCH_FILE("cli_behavior_run_text.cmo");
    nmo_object_id_t behavior = 0;
    write_run_fixture(path, RUN_UNKNOWN, &behavior);
    char args[1024];
    snprintf(args, sizeof(args), "behavior run --strict --quiet --start all \"%s\"", path);
    run_result_t result = run_cli(args);
    ASSERT_EQ(NMO_CLI_EXIT_STRICT_FAILURE, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "Failure kind");
    ASSERT_STR_CONTAINS(result.output, "unknown block");
    ASSERT_STR_CONTAINS(result.output, "Failure behavior");
    ASSERT_STR_CONTAINS(result.output, "First#");
    remove(path);
}

TEST(cli_behavior_run, finite_steering_returns_arrow_keys_to_the_player)
{
    const char *path = NMO_TEST_SCRATCH_FILE("cli_behavior_run_handoff.cmo");
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t event = fixture_block(&f, GUID_KEY_EVENT, "Watch Up");
    nmo_object_id_t pressed = fixture_block(&f, GUID_NOP, "Manual Up");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, event, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, event, 0), BLOCK_IN(&f, pressed, 0), 0);
    nmo_object_id_t source = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_ensure_input_parameter_source(
                          f.tx, BLOCK_PIN(&f, event, 0), &source));
    const uint8_t up[] = {0xc8, 0, 0, 0};
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_bytes(f.tx, source, up, sizeof(up)));
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_document_internal_save_file(f.document, path, NULL, NULL));
    fixture_end(&f);

    /* The injected keys use the same input state as the window. Check
       before, during, immediately after and well after the steering range. */
    const char *keys[] = {"Up@1", "Up@4", "Up@5", "Up@7", "Up@3-7"};
    const unsigned frames[] = {1, 4, 5, 7, 5};
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
        char args[1024];
        snprintf(args, sizeof(args),
                 "-f json behavior run --start all --frames 9 --keys %s "
                 "--steer \"0,0;10,0@3-4\" --steer-object Absent \"%s\"", keys[i], path);
        run_result_t result = run_cli(args);
        ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
        yyjson_doc *doc = yyjson_read(result.output, strlen(result.output), 0);
        ASSERT_NOT_NULL(doc);
        yyjson_val *data = yyjson_obj_get(yyjson_doc_get_root(doc), "data");
        yyjson_val *events = yyjson_obj_get(data, "events");
        size_t index, count;
        yyjson_val *item;
        unsigned presses = 0;
        yyjson_arr_foreach(events, index, count, item) {
            const char *kind = yyjson_get_str(yyjson_obj_get(item, "kind"));
            if (kind != NULL && strcmp(kind, "execute") == 0 &&
                yyjson_get_uint(yyjson_obj_get(item, "behavior_id")) == pressed) {
                ASSERT_EQ(frames[i], yyjson_get_uint(yyjson_obj_get(item, "frame")));
                presses++;
            }
        }
        ASSERT_EQ(frames[i] == 4 ? 0u : 1u, presses);
        yyjson_doc_free(doc);
    }
    remove(path);
}

TEST(cli_behavior_run, physics_trace_reports_output_failures)
{
    const char *path = NMO_TEST_SCRATCH_FILE("cli_behavior_run_physics.cmo");
    const char *log = NMO_TEST_SCRATCH_FILE("cli_behavior_run_physics.csv");
    nmo_object_id_t behavior = 0;
    write_run_fixture(path, RUN_OK, &behavior);
    char args[2048];
    snprintf(args, sizeof(args), "behavior run --physics none --frames 2 --physics-log \"%s\" \"%s\"", log, path);
    run_result_t result = run_cli(args);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    FILE *stream = fopen(log, "r");
    ASSERT_NOT_NULL(stream);
    char header[256];
    ASSERT_NOT_NULL(fgets(header, sizeof(header), stream));
    ASSERT_NOT_NULL(strstr(header, "frame,id,name,m0,m1,m2,m3"));
    ASSERT_NOT_NULL(strstr(header, ",m15\n"));
    ASSERT_EQ(EOF, fgetc(stream));
    fclose(stream);
    /* An existing file cannot be used as the directory of a log. */
    snprintf(args, sizeof(args), "behavior run --physics-log \"%s/no.csv\" \"%s\"", log, path);
    result = run_cli(args);
    ASSERT_TRUE(result.exit_code != NMO_CLI_EXIT_SUCCESS);
    ASSERT_NOT_NULL(strstr(result.output, "cannot write"));
    remove(log);
    remove(path);
}

TEST(cli_behavior_run, observe_array_reports_final_cells)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    char args[2048];
    snprintf(args, sizeof(args),
             "-f json behavior run --quiet --frames 1 --observe-array GameSettings,NoSuchArray \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/base.cmo"));
    run_result_t result = run_cli(args);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    yyjson_doc *doc = yyjson_read(result.output, strlen(result.output), 0);
    ASSERT_NOT_NULL(doc);
    yyjson_val *cells = yyjson_obj_get(yyjson_obj_get(yyjson_doc_get_root(doc), "data"),
                                       "observed_arrays");
    ASSERT_NOT_NULL(cells);
    size_t index, count;
    yyjson_val *item;
    bool database = false;
    bool missing = false;
    yyjson_arr_foreach(cells, index, count, item) {
        const char *array = yyjson_get_str(yyjson_obj_get(item, "array"));
        const char *column = yyjson_get_str(yyjson_obj_get(item, "column_name"));
        if (array != NULL && strcmp(array, "GameSettings") == 0 && column != NULL &&
            strcmp(column, "Database Name") == 0) {
            ASSERT_EQ(0, yyjson_get_sint(yyjson_obj_get(item, "row")));
            ASSERT_STR_EQ("Database.tdb", yyjson_get_str(yyjson_obj_get(item, "value")));
            database = true;
        }
        if (array != NULL && strcmp(array, "NoSuchArray") == 0) {
            ASSERT_FALSE(yyjson_get_bool(yyjson_obj_get(item, "found")));
            missing = true;
        }
    }
    ASSERT_TRUE(database);
    ASSERT_TRUE(missing);
    yyjson_doc_free(doc);

    snprintf(args, sizeof(args), "behavior run --quiet --frames 1 --observe-array GameSettings \"%s\"",
             NMO_TEST_DATA_FILE("Ballance/base.cmo"));
    result = run_cli(args);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "GameSettings[0].Database Name = \"Database.tdb\"");
}

static void write_text_file(const char *path, const char *text)
{
    FILE *file = fopen(path, "wb");
    ASSERT_NOT_NULL(file);
    fputs(text, file);
    fclose(file);
}

static void check_steer_frames(unsigned workers, const char *commands,
                               const unsigned *frames, size_t count)
{
    const char *input = NMO_TEST_SCRATCH_FILE("steer_stall.txt");
    write_text_file(input, commands);
    char args[1024], pool[32] = "";
    if (workers) snprintf(pool, sizeof(pool), "--pool %u", workers);
    snprintf(args, sizeof(args), "-f json behavior run --control %s --observe Owner "
             "--steer-object Owner \"%s\" < \"%s\"", pool, NMO_STEER_FIXTURE, input);
    run_result_t result = run_cli(args);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    size_t i = 0;
    for (char *line = strtok(result.output, "\n"); line; line = strtok(NULL, "\n"), ++i) {
        yyjson_doc *doc = yyjson_read(line, strlen(line), 0);
        ASSERT_NOT_NULL(doc);
        yyjson_val *reply = yyjson_doc_get_root(doc);
        if (workers) ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(reply, "ok")));
        yyjson_val *state = workers ? yyjson_obj_get(reply, "state") : reply;
        if (i < count) ASSERT_EQ(frames[i], yyjson_get_uint(yyjson_obj_get(state, "frame")));
        yyjson_doc_free(doc);
    }
    ASSERT_EQ(count + 1, i); /* quit or close */
    remove(input);
}

TEST(cli_behavior_run, steering_respects_holds_waits_and_stalls)
{
    const unsigned frames[] = {0, 1, 4, 7, 15, 27, 28, 31, 36, 48, 60, 63};
    check_steer_frames(0,
        "step 1 0\nsteer 12 0 stall=2 100,100,,1;200,200\n"
        "steer 12 0 stall=2 100,100,,,Absent,42,48,1;200,200\n"
        "steer 12 0 stall=2 0,0,,5;200,200\n"
        "steer 12 0 stall=2 0,0,,,Absent,42,48,1;200,200\n"
        "steer 12 0 stall=2 miny=1 0,0,,8;200,200\n"
        "steer 12 0 stall=2 0,0,1,5;200,200\n"
        "steer 12 0 stall=2 0,0,,5\n"
        "steer 12 0 stall=2 0,0,,,Absent,42,48,1\n"
        "steer 12 0 0,0,1\n"
        "steer 12 0 0,0;0,0,0,3,Owner,0,0,1\nquit\n", frames, sizeof(frames) / sizeof(frames[0]));
}

#ifdef NMO_HAS_CHECKPOINT_PROBE
TEST(cli_behavior_run, steering_probe_restores_parent_before_advance)
{
    const unsigned frames[] = {1, 1, 9, 1, 6, 4};
    for (unsigned workers = 1; workers <= 4; workers *= 4) {
        check_steer_frames(workers,
            "{\"id\":1,\"op\":\"setup\",\"command\":\"step 1 0\"}\n"
            "{\"id\":2,\"op\":\"root\"}\n"
            "{\"id\":3,\"op\":\"probe\",\"node\":1,\"commands\":[\"steer 12 0 stall=2 0,0,,5;200,200\"]}\n"
            "{\"id\":4,\"op\":\"restore\",\"node\":1}\n"
            "{\"id\":5,\"op\":\"probe\",\"node\":1,\"commands\":[\"steer 12 0 stall=2 0,0,,5\"]}\n"
            "{\"id\":6,\"op\":\"advance\",\"node\":1,\"commands\":[\"steer 12 0 stall=2 100,100,,1;200,200\"]}\n"
            "{\"id\":7,\"op\":\"close\"}\n", frames, 6);
    }
}

static void set_saved_input(engine_fixture_t *f, nmo_object_id_t pin, const void *value, size_t size)
{
    nmo_object_id_t source = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_ensure_input_parameter_source(f->tx, pin, &source));
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_bytes(f->tx, source, value, size));
}

static void set_saved_text(engine_fixture_t *f, nmo_object_id_t pin, const char *name)
{
    nmo_object_id_t source = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_ensure_input_parameter_source(f->tx, pin, &source));
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_value(f->tx, source, name));
}

TEST(cli_behavior_run, pool_recovers_after_engine_step_failure)
{
    const char *scene = NMO_TEST_SCRATCH_FILE("pool_failure.cmo");
    const char *commands = NMO_TEST_SCRATCH_FILE("pool_failure.txt");
    nmo_object_id_t behavior;
    write_run_fixture(scene, RUN_UNKNOWN, &behavior);
    write_text_file(commands, "{\"id\":1,\"op\":\"root\"}\n"
                              "{\"id\":2,\"op\":\"advance\",\"node\":1,\"commands\":[\"step 1 0\"]}\n"
                              "{\"id\":3,\"op\":\"advance\",\"node\":1,\"commands\":[\"step 0 0\"]}\n"
                              "{\"id\":4,\"op\":\"close\"}\n");
    char args[1024];
    snprintf(args, sizeof(args), "behavior run --pool 1 --control --strict --unknown pass "
             "--start all --observe Owner \"%s\" < \"%s\"", scene, commands);
    run_result_t result = run_cli(args);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    unsigned id = 0;
    for (char *line = strtok(result.output, "\n"); line; line = strtok(NULL, "\n")) {
        yyjson_doc *doc = yyjson_read(line, strlen(line), 0);
        ASSERT_NOT_NULL(doc);
        yyjson_val *out = yyjson_doc_get_root(doc);
        ++id;
        ASSERT_EQ(id, yyjson_get_uint(yyjson_obj_get(out, "id")));
        ASSERT_EQ(id != 2, yyjson_get_bool(yyjson_obj_get(out, "ok")));
        if (id == 2) ASSERT_EQ(3u, yyjson_obj_size(out));
        if (id == 3) {
            ASSERT_EQ(2u, yyjson_get_uint(yyjson_obj_get(out, "node")));
            ASSERT_EQ(0u, yyjson_get_uint(yyjson_obj_get(yyjson_obj_get(out, "state"), "frame")));
        }
        yyjson_doc_free(doc);
    }
    ASSERT_EQ(4u, id);
    remove(commands);
    remove(scene);
}

TEST(cli_behavior_run, pool_migrates_jobs_and_pins_released_sources)
{
    const char *scene = NMO_TEST_SCRATCH_FILE("pool_workers.cmo");
    const char *input = NMO_TEST_SCRATCH_FILE("pool_workers.txt");
    nmo_object_id_t behavior;
    write_run_fixture(scene, RUN_OK, &behavior);
    write_text_file(input,
        "{\"id\":1,\"op\":\"root\",\"observe\":false}\n"
        "{\"id\":2,\"op\":\"advance\",\"node\":1,\"worker\":0,\"commands\":[\"step 2 0\"]}\n"
        "{\"id\":3,\"op\":\"clone\",\"node\":2}\n"
        "{\"id\":4,\"op\":\"submit\",\"action\":\"probe\",\"node\":3,\"worker\":1,"
        "\"commands\":[\"step 1 0\"],\"held\":true}\n"
        "{\"id\":5,\"op\":\"release\",\"node\":2}\n"
        "{\"id\":6,\"op\":\"release\",\"node\":3}\n"
        "{\"id\":7,\"op\":\"stats\"}\n"
        "{\"id\":8,\"op\":\"start\",\"job\":1}\n"
        "{\"id\":9,\"op\":\"wait\",\"job\":1}\n"
        "{\"id\":10,\"op\":\"stats\"}\n"
        "{\"id\":11,\"op\":\"advance\",\"node\":1,\"worker\":0,\"commands\":[\"step 1 0\"]}\n"
        "{\"id\":12,\"op\":\"submit\",\"action\":\"advance\",\"node\":4,\"worker\":1,"
        "\"commands\":[\"step 2 0\"],\"held\":true}\n"
        "{\"id\":13,\"op\":\"release\",\"node\":4}\n"
        "{\"id\":14,\"op\":\"cancel\",\"job\":2}\n"
        "{\"id\":15,\"op\":\"wait\",\"job\":2}\n"
        "{\"id\":16,\"op\":\"stats\"}\n"
        "{\"id\":17,\"op\":\"submit\",\"action\":\"advance\",\"node\":1,\"worker\":2,"
        "\"commands\":[\"step 2 0\"],\"held\":true}\n"
        "{\"id\":18,\"op\":\"submit\",\"action\":\"advance\",\"node\":1,\"worker\":2,"
        "\"commands\":[\"step 4 0\"]}\n"
        "{\"id\":19,\"op\":\"wait\",\"job\":4}\n"
        "{\"id\":20,\"op\":\"start\",\"job\":3}\n"
        "{\"id\":21,\"op\":\"wait\",\"job\":3}\n"
        "{\"id\":22,\"op\":\"restore\",\"node\":5,\"worker\":3}\n"
        "{\"id\":23,\"op\":\"restore\",\"node\":6,\"worker\":3}\n"
        "{\"id\":24,\"op\":\"stats\"}\n"
        "{\"id\":25,\"op\":\"submit\",\"action\":\"probe\",\"node\":5,\"worker\":3,"
        "\"commands\":[\"step 1 0\"],\"held\":true}\n"
        "{\"id\":26,\"op\":\"submit\",\"action\":\"advance\",\"node\":6,\"worker\":0,"
        "\"commands\":[\"step 1 0\"]}\n"
        "{\"id\":27,\"op\":\"close\"}\n"
        "{\"id\":28,\"op\":\"stats\"}\n");
    char args[1024];
    snprintf(args, sizeof(args), "behavior run --pool 4 --pool-cache 1 --control --observe Owner "
             "--start all \"%s\" < \"%s\"", scene, input);
    run_result_t result = run_cli(args);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    uint32_t id = 0;
    for (char *line = strtok(result.output, "\n"); line; line = strtok(NULL, "\n")) {
        yyjson_doc *doc = yyjson_read(line, strlen(line), 0);
        ASSERT_NOT_NULL(doc);
        yyjson_val *out = yyjson_doc_get_root(doc), *state = yyjson_obj_get(out, "state");
        ++id;
        ASSERT_EQ(id, yyjson_get_uint(yyjson_obj_get(out, "id")));
        ASSERT_EQ(id != 15, yyjson_get_bool(yyjson_obj_get(out, "ok")));
        if (id == 4 || id == 9) ASSERT_EQ(1u, yyjson_get_uint(yyjson_obj_get(out, "worker")));
        if (id == 7) {
            ASSERT_EQ(1u, yyjson_get_uint(yyjson_obj_get(out, "held")));
            ASSERT_EQ(2u, yyjson_get_uint(yyjson_obj_get(out, "logical_nodes")));
            ASSERT_EQ(1u, yyjson_get_uint(yyjson_obj_get(out, "handles")));
        }
        if (id == 9) ASSERT_EQ(3u, yyjson_get_uint(yyjson_obj_get(state, "frame")));
        if (id == 10 || id == 16) {
            ASSERT_EQ(0u, yyjson_get_uint(yyjson_obj_get(out, "jobs")));
            ASSERT_EQ(1u, yyjson_get_uint(yyjson_obj_get(out, "logical_nodes")));
            ASSERT_TRUE(yyjson_get_uint(yyjson_obj_get(out, "replayed_frames")) >= 2);
        }
        if (id == 15) {
            ASSERT_EQ(3u, yyjson_obj_size(out));
            ASSERT_STR_EQ("stale_job", yyjson_get_str(yyjson_obj_get(out, "error")));
        }
        if (id == 16) ASSERT_EQ(1u, yyjson_get_uint(yyjson_obj_get(out, "cancelled")));
        if (id == 19 || id == 22) ASSERT_EQ(4u, yyjson_get_uint(yyjson_obj_get(state, "frame")));
        if (id == 21 || id == 23) ASSERT_EQ(2u, yyjson_get_uint(yyjson_obj_get(state, "frame")));
        if (id == 24) {
            ASSERT_EQ(4u, yyjson_arr_size(yyjson_obj_get(out, "workers")));
            ASSERT_TRUE(yyjson_get_uint(yyjson_obj_get(out, "evictions")) > 0);
        }
        yyjson_doc_free(doc);
    }
    ASSERT_EQ(27u, id);
    write_text_file(input,
        "{\"id\":1,\"op\":\"root\",\"observe\":false}\n"
        "{\"id\":2,\"op\":\"submit\",\"action\":\"advance\",\"node\":1,"
        "\"commands\":[\"step 2 0\"],\"held\":true}\n"
        "{\"id\":3,\"op\":\"submit\",\"action\":\"advance\",\"node\":1,"
        "\"commands\":[\"step 4 0\"]}\n");
    result = run_cli(args);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_NOT_NULL(strstr(result.output, "\"id\":3"));
    ASSERT_NULL(strstr(result.output, "\"ok\":false"));
    snprintf(args, sizeof(args), "behavior run --pool 4 --control --observe Owner "
             "--script 9999999 \"%s\" < \"%s\"", scene, input);
    result = run_cli(args);
    ASSERT_EQ(NMO_CLI_EXIT_INTERNAL_ERROR, result.exit_code);
    ASSERT_NOT_NULL(strstr(result.output, "is not a script"));
    ASSERT_NULL(strstr(result.output, "\"id\":"));
    remove(input);
    remove(scene);
}

TEST(cli_behavior_run, pool_rebase_keeps_old_roots_while_reachable)
{
    const char *scene = NMO_TEST_SCRATCH_FILE("pool_rebase.cmo");
    const char *input = NMO_TEST_SCRATCH_FILE("pool_rebase.txt");
    nmo_object_id_t behavior;
    write_run_fixture(scene, RUN_OK, &behavior);
    /* Node 2 stays reachable from the old root after node 3 becomes the root, through
     * a held job, a running job and the child it publishes, until each is released. */
    write_text_file(input,
        "{\"id\":1,\"op\":\"root\",\"observe\":false}\n"
        "{\"id\":2,\"op\":\"advance\",\"node\":1,\"worker\":0,\"commands\":[\"step 2 0\"]}\n"
        "{\"id\":3,\"op\":\"advance\",\"node\":2,\"worker\":1,\"commands\":[\"step 3 0\"]}\n"
        "{\"id\":4,\"op\":\"release\",\"node\":1}\n"
        "{\"id\":5,\"op\":\"root\",\"node\":3}\n"
        "{\"id\":6,\"op\":\"restore\",\"node\":2,\"worker\":3}\n"
        "{\"id\":7,\"op\":\"submit\",\"action\":\"probe\",\"node\":2,\"worker\":2,"
        "\"commands\":[\"step 1 0\"],\"held\":true}\n"
        "{\"id\":8,\"op\":\"submit\",\"action\":\"advance\",\"node\":2,\"worker\":1,"
        "\"commands\":[\"step 1 0\"]}\n"
        "{\"id\":9,\"op\":\"release\",\"node\":2}\n"
        "{\"id\":10,\"op\":\"cancel\",\"job\":1}\n"
        "{\"id\":11,\"op\":\"stats\"}\n"
        "{\"id\":12,\"op\":\"wait\",\"job\":2}\n"
        "{\"id\":13,\"op\":\"stats\"}\n"
        "{\"id\":14,\"op\":\"restore\",\"node\":4,\"worker\":0}\n"
        "{\"id\":15,\"op\":\"release\",\"node\":4}\n"
        "{\"id\":16,\"op\":\"stats\"}\n"
        "{\"id\":17,\"op\":\"advance\",\"node\":3,\"worker\":2,\"commands\":[\"step 1 0\"]}\n"
        "{\"id\":18,\"op\":\"restore\",\"node\":5,\"worker\":0}\n"
        "{\"id\":19,\"op\":\"root\",\"node\":1}\n"
        "{\"id\":20,\"op\":\"root\",\"node\":3}\n"
        "{\"id\":21,\"op\":\"advance\",\"node\":5,\"worker\":1,\"commands\":[\"step 1 0\"]}\n"
        "{\"id\":22,\"op\":\"release\",\"node\":5}\n"
        "{\"id\":23,\"op\":\"release\",\"node\":3}\n"
        "{\"id\":24,\"op\":\"root\",\"node\":6}\n"
        "{\"id\":25,\"op\":\"restore\",\"node\":6,\"worker\":3}\n"
        "{\"id\":26,\"op\":\"stats\"}\n"
        "{\"id\":27,\"op\":\"close\"}\n");
    char args[1024];
    snprintf(args, sizeof(args), "behavior run --pool 4 --pool-cache 1 --control --observe Owner "
             "--start all \"%s\" < \"%s\"", scene, input);
    run_result_t result = run_cli(args);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    static const unsigned frames[27] = {[5] = 2, [11] = 3, [13] = 3, [17] = 6, [24] = 7};
    static const unsigned roots[27] = {[4] = 2,  [10] = 2, [12] = 2, [15] = 1,
                                       [19] = 1, [23] = 1, [25] = 1};
    uint32_t id = 0;
    for (char *line = strtok(result.output, "\n"); line; line = strtok(NULL, "\n")) {
        yyjson_doc *doc = yyjson_read(line, strlen(line), 0);
        ASSERT_NOT_NULL(doc);
        yyjson_val *out = yyjson_doc_get_root(doc), *state = yyjson_obj_get(out, "state");
        ++id;
        ASSERT_EQ(id, yyjson_get_uint(yyjson_obj_get(out, "id")));
        ASSERT_EQ(id != 19, yyjson_get_bool(yyjson_obj_get(out, "ok")));
        if (frames[id - 1])
            ASSERT_EQ(frames[id - 1], yyjson_get_uint(yyjson_obj_get(state, "frame")));
        if (roots[id - 1])
            ASSERT_EQ(roots[id - 1], yyjson_get_uint(yyjson_obj_get(out, "roots")));
        if (id == 5 || id == 20 || id == 24)
            ASSERT_EQ(id != 20, yyjson_get_bool(yyjson_obj_get(out, "rebased")));
        if (id == 19)
            ASSERT_STR_EQ("stale_node", yyjson_get_str(yyjson_obj_get(out, "error")));
        if (id == 26) {
            ASSERT_EQ(1u, yyjson_get_uint(yyjson_obj_get(out, "handles")));
            ASSERT_EQ(0u, yyjson_get_uint(yyjson_obj_get(out, "jobs")));
            yyjson_val *worker;
            size_t i, n;
            yyjson_arr_foreach(yyjson_obj_get(out, "workers"), i, n, worker)
                ASSERT_FALSE(yyjson_get_bool(yyjson_obj_get(worker, "retired")));
        }
        yyjson_doc_free(doc);
    }
    ASSERT_EQ(27u, id);
    remove(input);
    remove(scene);
}

TEST(cli_behavior_run, pool_rolls_back_zero_frame_input_before_reusing_a_node)
{
    const char *scene = NMO_TEST_SCRATCH_FILE("pool_zero_frame.cmo");
    const char *input = NMO_TEST_SCRATCH_FILE("pool_zero_frame.txt");
    nmo_object_id_t behavior;
    write_run_fixture(scene, RUN_OK, &behavior);
    write_text_file(input,
        "{\"id\":1,\"op\":\"root\"}\n"
        "{\"id\":2,\"op\":\"advance\",\"node\":1,\"commands\":[\"step 0 4\"]}\n"
        "{\"id\":3,\"op\":\"clone\",\"node\":2}\n"
        "{\"id\":4,\"op\":\"probe\",\"node\":3,\"commands\":[\"step 0 8\"]}\n"
        "{\"id\":5,\"op\":\"restore\",\"node\":2}\n"
        "{\"id\":6,\"op\":\"advance\",\"node\":2,\"commands\":[\"step 0 1\",\"step -1 0\"]}\n"
        "{\"id\":7,\"op\":\"restore\",\"node\":3}\n"
        "{\"id\":8,\"op\":\"restore\",\"node\":1}\n"
        "{\"id\":9,\"op\":\"close\"}\n");
    char args[1024];
    snprintf(args, sizeof(args), "behavior run --control --pool 1 --observe Owner "
             "\"%s\" < \"%s\"", scene, input);
    run_result_t result = run_cli(args);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    uint32_t id = 0;
    for (char *line = strtok(result.output, "\n"); line; line = strtok(NULL, "\n")) {
        yyjson_doc *doc = yyjson_read(line, strlen(line), 0);
        ASSERT_NOT_NULL(doc);
        yyjson_val *out = yyjson_doc_get_root(doc);
        ++id;
        ASSERT_EQ(id, yyjson_get_uint(yyjson_obj_get(out, "id")));
        ASSERT_EQ(id != 6, yyjson_get_bool(yyjson_obj_get(out, "ok")));
        if (id == 2 || id == 4 || id == 5 || id == 7 || id == 8) {
            yyjson_val *state = yyjson_obj_get(out, "state");
            ASSERT_EQ(0u, yyjson_get_uint(yyjson_obj_get(state, "frame")));
            ASSERT_EQ(id == 4 ? 8u : id == 8 ? 0u : 4u,
                      yyjson_get_uint(yyjson_obj_get(state, "keys")));
        }
        yyjson_doc_free(doc);
    }
    ASSERT_EQ(9u, id);
    remove(input);
    remove(scene);
}

TEST(cli_behavior_run, pool_lookahead_is_speculative_and_uses_legacy_probe_fields)
{
    const char *scene = NMO_TEST_SCRATCH_FILE("pool_lookahead.cmo");
    const char *input = NMO_TEST_SCRATCH_FILE("pool_lookahead.txt");
    nmo_object_id_t behavior;
    write_run_fixture(scene, RUN_OK, &behavior);
    write_text_file(input,
        "{\"id\":1,\"op\":\"root\"}\n"
        "{\"id\":2,\"op\":\"probe\",\"node\":1,\"commands\":[\"lookahead 3 0 1\"]}\n"
        "{\"id\":3,\"op\":\"advance\",\"node\":1,\"commands\":[\"lookahead 3 0 1\"]}\n"
        "{\"id\":4,\"op\":\"probe\",\"node\":1,\"commands\":[\"lookahead 3 10 16 1,1\"]}\n"
        "{\"id\":5,\"op\":\"restore\",\"node\":1}\n"
        "{\"id\":6,\"op\":\"close\"}\n");
    const uint32_t widths[] = {1, 4};
    for (size_t w = 0; w < sizeof(widths) / sizeof(widths[0]); ++w) {
        char args[1024];
        snprintf(args, sizeof(args),
                 "behavior run --control --pool %u --observe Owner --steer-object Owner "
                 "\"%s\" < \"%s\"",
                 widths[w], scene, input);
        run_result_t result = run_cli(args);
        ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
        uint32_t id = 0;
        for (char *line = strtok(result.output, "\n"); line; line = strtok(NULL, "\n")) {
            yyjson_doc *doc = yyjson_read(line, strlen(line), 0);
            ASSERT_NOT_NULL(doc);
            yyjson_val *reply = yyjson_doc_get_root(doc);
            ++id;
            ASSERT_EQ(id, yyjson_get_uint(yyjson_obj_get(reply, "id")));
            ASSERT_EQ(id != 3 && id != 4, yyjson_get_bool(yyjson_obj_get(reply, "ok")));
            if (id == 2) {
                yyjson_val *sample = yyjson_obj_get(reply, "sample");
                ASSERT_EQ(3u, yyjson_get_uint(yyjson_obj_get(sample, "frame")));
                ASSERT_EQ(3u, yyjson_arr_size(yyjson_obj_get(sample, "velocity")));
                ASSERT_NULL(yyjson_obj_get(reply, "node"));
            } else if (id == 5) {
                yyjson_val *state = yyjson_obj_get(reply, "state");
                ASSERT_NOT_NULL(state);
                ASSERT_EQ(0u, yyjson_get_uint(yyjson_obj_get(state, "frame")));
            }
            yyjson_doc_free(doc);
        }
        ASSERT_EQ(6u, id);
    }
    remove(input);
    remove(scene);
}

TEST(cli_behavior_run, checkpoint_control_rejects_malformed_requests) {
    const char *scene = NMO_TEST_SCRATCH_FILE("invalid_checkpoint.cmo");
    const char *commands = NMO_TEST_SCRATCH_FILE("invalid_checkpoint.txt");
    nmo_object_id_t behavior;
    write_run_fixture(scene, RUN_OK, &behavior);
    char args[1024];
    snprintf(args, sizeof(args), "behavior run --control --pool 1 --steer-object Owner "
             "--observe Owner \"%s\" < \"%s\"", scene, commands);
    write_text_file(commands,
        "{\"id\":1,\"op\":\"unrecognized\"}\n"
        "{\"id\":2,\"op\":\"setup\",\"command\":\"step1 0\"}\n"
        "{\"id\":3,\"op\":\"setup\",\"command\":\"step -0 0\"}\n"
        "{\"id\":4,\"op\":\"setup\",\"command\":\"step 4294967296 0\"}\n"
        "{\"id\":5,\"op\":\"setup\",\"command\":\"steer 1 0 pace=nan 0,0\"}\n"
        "{\"id\":6,\"op\":\"root\"}\n"
        "{\"id\":7,\"op\":\"advance\",\"node\":1,\"commands\":[\"step 2\\n0\"]}\n"
        "{\"id\":8,\"op\":\"advance\",\"node\":1,\"commands\":[\"step 1 0\",\"step -1 0\"]}\n"
        "{\"id\":9,\"op\":\"restore\",\"node\":1}\n"
        "{\"id\":10,\"op\":\"close\"}\n");
    run_result_t result = run_cli(args);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    uint32_t id = 0;
    for (char *line = strtok(result.output, "\n"); line; line = strtok(NULL, "\n")) {
        yyjson_doc *doc = yyjson_read(line, strlen(line), 0);
        ASSERT_NOT_NULL(doc);
        yyjson_val *out = yyjson_doc_get_root(doc);
        ++id;
        ASSERT_EQ(id, yyjson_get_uint(yyjson_obj_get(out, "id")));
        if (id == 6 || id == 9 || id == 10) {
            ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(out, "ok")));
            if (id == 9) {
                ASSERT_EQ(0u, yyjson_get_uint(yyjson_obj_get(yyjson_obj_get(out, "state"), "frame")));
            }
        } else {
            ASSERT_FALSE(yyjson_get_bool(yyjson_obj_get(out, "ok")));
            ASSERT_EQ(3u, yyjson_obj_size(out));
            ASSERT_STR_EQ(id == 1 ? "unknown_operation" : "command_failed",
                          yyjson_get_str(yyjson_obj_get(out, "error")));
        }
        yyjson_doc_free(doc);
    }
    ASSERT_EQ(10u, id);
    snprintf(args, sizeof(args), "behavior run --control --physics ivp-region --observe Owner "
             "\"%s\" < \"%s\"", scene, commands);
    write_text_file(commands, "probe 1 2 0 0,0\n");
    result = run_cli(args);
    ASSERT_TRUE(result.exit_code != NMO_CLI_EXIT_SUCCESS);
    ASSERT_NULL(strstr(result.output, "\"probe\":"));
    write_text_file(commands, "node save 0\nnode bench 0 99999999\n");
    result = run_cli(args);
    ASSERT_TRUE(result.exit_code != NMO_CLI_EXIT_SUCCESS);
    ASSERT_NULL(strstr(result.output, "\"restore_ns\":["));
    snprintf(args, sizeof(args), "behavior run --headless --control --physics ivp-region "
             "--observe Owner \"%s\" < \"%s\"", scene, commands);
    write_text_file(commands, "probe 1 0 0 0,0\nquit\n");
    ASSERT_TRUE(run_cli(args).exit_code != NMO_CLI_EXIT_SUCCESS);
    write_text_file(commands, "node save 0\nquit\n");
    ASSERT_TRUE(run_cli(args).exit_code != NMO_CLI_EXIT_SUCCESS);
    result = run_cli("behavior run --window --control --observe Owner nonexistent-control.cmo");
    ASSERT_EQ(NMO_CLI_EXIT_ARG_ERROR, result.exit_code);
    remove(commands);
    remove(scene);
}

/* All requests are pipelined before the worker starts. The two inputs cause
 * different file effects and outcomes in the same scene used by the legacy probe. */
static void check_pool_file_branches(const char *scene, const char *write_dir,
                                     const char *commands, uint32_t workers)
{
    char args[1024], transcript[4096];
    snprintf(args, sizeof(args), "behavior run --control --pool %u --observe Owner --start all "
             "--write \"%s\" \"%s\" < \"%s\"", workers, write_dir, scene, commands);
    snprintf(transcript, sizeof(transcript),
        "{\"id\":1,\"op\":\"root\"}\n"
        "{\"id\":2,\"op\":\"clone\",\"node\":1}\n"
        "{\"id\":3,\"op\":\"advance\",\"node\":2,\"commands\":[\"step 4 4\",\"step -1 8\"]}\n"
        "{\"id\":4,\"op\":\"restore\",\"node\":2}\n"
        "{\"id\":5,\"op\":\"advance\",\"node\":2,\"commands\":[\"step 4 4\"]}\n"
        "{\"id\":6,\"op\":\"release\",\"node\":1}\n"
        "{\"id\":7,\"op\":\"release\",\"node\":1}\n"
        "{\"id\":8,\"op\":\"restore\",\"node\":1}\n"
        "{\"id\":9,\"op\":\"probe\",\"node\":2,\"commands\":[\"step 4 8\"]}\n"
        "{\"id\":10,\"op\":\"probe\",\"node\":2,\"commands\":[\"step 4 4\"]}\n"
        "{\"id\":11,\"op\":\"fork\",\"node\":3}\n"
        "{\"id\":12,\"op\":\"release\",\"node\":3}\n"
        "{\"id\":13,\"op\":\"restore\",\"node\":4%s}\n"
        "{\"id\":14,\"op\":\"advance\",\"node\":2,\"commands\":[\"step 4 8\"]}\n"
        "{\"id\":15,\"op\":\"release\",\"node\":2}\n"
        "{\"id\":16,\"op\":\"restore\",\"node\":5%s}\n"
        "{\"id\":17,\"op\":\"release\",\"node\":4}\n"
        "{\"id\":18,\"op\":\"release\",\"node\":5}\n"
        "{\"id\":19,\"op\":\"restore\",\"node\":5}\n"
        "{\"id\":20,\"op\":\"close\"}\n"
        "{\"id\":21,\"op\":\"root\"}\n", workers > 1 ? ",\"worker\":3" : "",
        workers > 1 ? ",\"worker\":2" : "");
    write_text_file(commands, transcript);
    run_result_t result = run_cli(args);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    uint32_t replies = 0;
    for (char *line = strtok(result.output, "\n"); line; line = strtok(NULL, "\n")) {
        yyjson_doc *doc = yyjson_read(line, strlen(line), 0);
        ASSERT_NOT_NULL(doc);
        yyjson_val *out = yyjson_doc_get_root(doc);
        uint32_t id = ++replies;
        ASSERT_EQ(id, yyjson_get_uint(yyjson_obj_get(out, "id")));
        bool stale = id == 7 || id == 8 || id == 19;
        ASSERT_EQ(!stale && id != 3, yyjson_get_bool(yyjson_obj_get(out, "ok")));
        if (stale || id == 3)
            ASSERT_STR_EQ(stale ? "stale_node" : "command_failed", yyjson_get_str(yyjson_obj_get(out, "error")));
        if (id == 1 || id == 4 || id == 5 || id == 9 || id == 10 || id == 13 || id == 14 || id == 16) {
            yyjson_val *state = yyjson_obj_get(out, "state");
            yyjson_val *game = yyjson_obj_get(state, "gameplay");
            ASSERT_NOT_NULL(game);
            ASSERT_EQ(id == 5 || id == 10 || id == 13, yyjson_get_bool(yyjson_obj_get(game, "finished")));
            if (id == 4) ASSERT_EQ(0u, yyjson_get_uint(yyjson_obj_get(state, "frame")));
        }
        yyjson_doc_free(doc);
    }
    ASSERT_EQ(20u, replies); /* the request after close was never accepted */
    write_text_file(commands, "{\"id\":50,\"op\":\"root\"}\n");
    result = run_cli(args);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_TRUE(strstr(result.output, "\"id\":50") != NULL);
}

/* With overwrite disabled a leaked copy would also stop the second candidate.
 * Object Load only sends Level_Finish after it parses the private copy. */
TEST(cli_behavior_run, probes_load_their_own_copy_and_leave_the_parent_file_absent)
{
    const char source[] = "probe_asset.cmo", copy_name[] = "probe_saved.cmo";
    const char *scene = NMO_TEST_SCRATCH_FILE("probe_io_scene.cmo");
    const char *commands = NMO_TEST_SCRATCH_FILE("probe_io_commands.txt");
    char *write_dir = nmo_platform_make_temporary_directory("nmo-probe-test-");
    ASSERT_NOT_NULL(write_dir);
    char saved[1024];
    ASSERT_TRUE(snprintf(saved, sizeof(saved), "%s/%s", write_dir, copy_name) < (int)sizeof(saved));
    engine_fixture_t f;
    fixture_begin_document(&f);
    ASSERT_EQ(NMO_OK, nmo_document_internal_save_file(f.document, NMO_TEST_SCRATCH_FILE("probe_asset.cmo"), NULL, NULL));
    fixture_end(&f);
    fixture_begin_document(&f);
    static const char *const messages[] = {"OnClick", "Level_Finish"};
    fixture_install_messages(&f, messages, 2);
    f.script_id = fixture_add_script(&f, "File branch", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t left = fixture_block(&f, NMO_GUID(0x016d010b, 0x017d010b), "Left arrow");
    nmo_object_id_t copy = fixture_block(&f, NMO_GUID(0x22e510f9, 0x070f528a), "Copy");
    nmo_object_id_t load = fixture_block(&f, NMO_GUID(0x7bd977d7, 0x26396c0c), "Read copy");
    nmo_object_id_t send = fixture_block(&f, NMO_GUID(0xa20e8d5b, 0xdf002150), "Finish");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, left, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, left, 0), BLOCK_IN(&f, copy, 0), 0);
    set_saved_input(&f, BLOCK_PIN(&f, left, 0), &(int32_t){0xcb}, 4);
    fixture_link(&f, BLOCK_OUT(&f, copy, 0), BLOCK_IN(&f, load, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, load, 0), BLOCK_IN(&f, send, 0), 0);
    set_saved_text(&f, BLOCK_PIN(&f, copy, 0), source);
    set_saved_text(&f, BLOCK_PIN(&f, copy, 1), copy_name);
    set_saved_input(&f, BLOCK_PIN(&f, copy, 2), &(int32_t){0}, 4);
    set_saved_text(&f, BLOCK_PIN(&f, load, 0), copy_name);
    set_saved_text(&f, BLOCK_PIN(&f, send, 0), "Level_Finish");
    nmo_object_id_t sender = 0, recipient = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_ensure_input_parameter_source(f.tx, fixture_target(&f, send), &sender));
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_object(f.tx, sender, f.owner_id));
    ASSERT_EQ(NMO_OK, nmo_script_edit_ensure_input_parameter_source(f.tx, BLOCK_PIN(&f, send, 1), &recipient));
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_object(f.tx, recipient, f.owner_id));
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_document_internal_save_file(f.document, scene, NULL, NULL));
    fixture_end(&f);
    const char *right = "step 1 8\nstep 1 8\nstep 1 8\nstep 1 8\nquit\n";
    const char *backends[] = {
        "ivp-region",
#ifndef _WIN32
        "ivp",
#endif
    };
    for (size_t i = 0; i < sizeof(backends)/sizeof(backends[0]); ++i) {
        char args[1024];
        snprintf(args, sizeof(args), "behavior run --control --observe Owner --start all "
                 "--physics %s --write \"%s\" \"%s\" < \"%s\"", backends[i], write_dir, scene, commands);
        write_text_file(commands, right);
        run_result_t independent = run_cli(args);
        ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, independent.exit_code);
        char trial[160];
        snprintf(trial, sizeof(trial), "probe 4 0 4,8,4 0,0\n%s", right);
        write_text_file(commands, trial);
        run_result_t result = run_cli(args);
        ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
        unsigned seen = 0, parents = 0, replayed = 0;
        for (char *line = strtok(result.output, "\n"); line; line = strtok(NULL, "\n")) {
            yyjson_doc *doc = yyjson_read(line, strlen(line), 0);
            yyjson_val *root = yyjson_doc_get_root(doc);
            if (yyjson_obj_get(root, "probe")) {
                uint64_t index = yyjson_get_uint(yyjson_obj_get(root, "probe"));
                ASSERT_TRUE(index < 3);
                ASSERT_EQ(index != 1, yyjson_get_bool(yyjson_obj_get(root, "finished")));
                seen |= 1u << index;
            } else if (yyjson_obj_get(root, "gameplay")) {
                ASSERT_FALSE(yyjson_get_bool(yyjson_obj_get(yyjson_obj_get(root, "gameplay"), "finished")));
                uint64_t frame = yyjson_get_uint(yyjson_obj_get(root, "frame"));
                if (!frame) ++parents;
                else {
                    ASSERT_EQ(++replayed, frame);
                    const char *match = strstr(independent.output, line);
                    ASSERT_TRUE(match && (match == independent.output || match[-1] == '\n') &&
                                (match[strlen(line)] == '\n' || match[strlen(line)] == '\0'));
                }
            }
            yyjson_doc_free(doc);
        }
        ASSERT_TRUE(parents >= 2);
        ASSERT_EQ(4u, replayed);
        ASSERT_EQ(7u, seen);
        ASSERT_EQ(0, nmo_platform_path_kind(saved));
    }
    char node_args[1024];
    snprintf(node_args, sizeof(node_args), "behavior run --control --observe Owner --start all "
             "--physics ivp-region --write \"%s\" \"%s\" < \"%s\"", write_dir, scene, commands);
    write_text_file(commands, "node save 0\nstep 4 4\nnode save 1\nnode load 0\n"
                              "step 4 8\nnode save 2\nnode load 1\nnode load 0\nstep 4 4\nquit\n");
    run_result_t branches = run_cli(node_args);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, branches.exit_code);
    const bool finished[] = {false, false, true, true, false, false, false, true, false, true};
    size_t index = 0;
    for (char *line = strtok(branches.output, "\n"); line; line = strtok(NULL, "\n")) {
        yyjson_doc *doc = yyjson_read(line, strlen(line), 0);
        yyjson_val *game = yyjson_obj_get(yyjson_doc_get_root(doc), "gameplay");
        if (game) {
            ASSERT_TRUE(index < sizeof(finished) / sizeof(finished[0]));
            ASSERT_EQ(finished[index++], yyjson_get_bool(yyjson_obj_get(game, "finished")));
        }
        yyjson_doc_free(doc);
    }
    ASSERT_EQ(sizeof(finished) / sizeof(finished[0]), index);
    check_pool_file_branches(scene, write_dir, commands, 1);
    check_pool_file_branches(scene, write_dir, commands, 4);
    ASSERT_EQ(0, nmo_platform_path_kind(saved));
    ASSERT_EQ(0, nmo_platform_remove_directory(write_dir));
    free(write_dir);
    remove(commands);
    remove(scene);
    remove(NMO_TEST_SCRATCH_FILE("probe_asset.cmo"));
}

TEST(cli_behavior_run, pool_scales_to_16_workers_and_supports_batch_ops)
{
    const char *scene = NMO_TEST_SCRATCH_FILE("pool_batch16.cmo");
    const char *input = NMO_TEST_SCRATCH_FILE("pool_batch16.txt");
    nmo_object_id_t behavior;
    write_run_fixture(scene, RUN_OK, &behavior);

    char args[1024];
    snprintf(args, sizeof(args), "behavior run --pool 33 --control --observe Owner \"%s\"", scene);
    run_result_t bad = run_cli(args);
    ASSERT_EQ(NMO_CLI_EXIT_ARG_ERROR, bad.exit_code);

    /* --pool 1 supports release_batch atomically. */
    write_text_file(input,
        "{\"id\":1,\"op\":\"root\",\"observe\":false}\n"
        "{\"id\":2,\"op\":\"advance\",\"node\":1,\"commands\":[\"step 1 0\"],\"observe\":false}\n"
        "{\"id\":3,\"op\":\"advance\",\"node\":1,\"commands\":[\"step 2 0\"],\"observe\":false}\n"
        "{\"id\":4,\"op\":\"release_batch\",\"nodes\":[2,999]}\n"
        "{\"id\":5,\"op\":\"release_batch\",\"nodes\":[2,2]}\n"
        "{\"id\":6,\"op\":\"release_batch\",\"nodes\":[2,3]}\n"
        "{\"id\":7,\"op\":\"restore\",\"node\":2}\n"
        "{\"id\":8,\"op\":\"close\"}\n");
    snprintf(args, sizeof(args), "behavior run --pool 1 --control --observe Owner --start all "
             "\"%s\" < \"%s\"", scene, input);
    run_result_t single = run_cli(args);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, single.exit_code);
    uint32_t sid = 0;
    for (char *line = strtok(single.output, "\n"); line; line = strtok(NULL, "\n")) {
        yyjson_doc *doc = yyjson_read(line, strlen(line), 0);
        ASSERT_NOT_NULL(doc);
        yyjson_val *out = yyjson_doc_get_root(doc);
        ++sid;
        ASSERT_EQ(sid, yyjson_get_uint(yyjson_obj_get(out, "id")));
        bool expect_ok = sid != 4 && sid != 5 && sid != 7;
        ASSERT_EQ(expect_ok, yyjson_get_bool(yyjson_obj_get(out, "ok")));
        if (sid == 4 || sid == 7)
            ASSERT_STR_EQ("stale_node", yyjson_get_str(yyjson_obj_get(out, "error")));
        if (sid == 5)
            ASSERT_STR_EQ("invalid_request", yyjson_get_str(yyjson_obj_get(out, "error")));
        yyjson_doc_free(doc);
    }
    ASSERT_EQ(8u, sid);

    /* --pool 16 with submit_batch, wait_any (including validation), release_batch, and stats. */
    write_text_file(input,
        "{\"id\":1,\"op\":\"root\",\"observe\":false}\n"
        "{\"id\":2,\"op\":\"submit_batch\",\"items\":["
            "{\"action\":\"advance\",\"node\":1,\"commands\":[\"step 1 0\"]},"
            "{\"action\":\"advance\",\"node\":999,\"commands\":[\"step 1 0\"]}"
        "]}\n"
        "{\"id\":3,\"op\":\"submit_batch\",\"items\":["
            "{\"action\":\"advance\",\"node\":1,\"worker\":15,\"commands\":[\"step 2 0\"]},"
            "{\"action\":\"advance\",\"node\":1,\"worker\":7,\"commands\":[\"step 3 0\"]},"
            "{\"action\":\"probe\",\"node\":1,\"worker\":12,\"commands\":[\"step 1 0\"]},"
            "{\"action\":\"advance\",\"node\":1,\"worker\":0,\"commands\":[\"step 1 0\"],\"held\":true}"
        "]}\n"
        "{\"id\":4,\"op\":\"wait_any\",\"jobs\":[1,1]}\n"
        "{\"id\":5,\"op\":\"wait_any\",\"jobs\":[4]}\n"
        "{\"id\":6,\"op\":\"wait_any\",\"jobs\":[999]}\n"
        "{\"id\":7,\"op\":\"wait\",\"job\":1}\n"
        "{\"id\":8,\"op\":\"wait\",\"job\":2}\n"
        "{\"id\":9,\"op\":\"wait\",\"job\":3}\n"
        "{\"id\":10,\"op\":\"start\",\"job\":4}\n"
        "{\"id\":11,\"op\":\"wait_any\",\"jobs\":[4]}\n"
        "{\"id\":12,\"op\":\"release_batch\",\"nodes\":[2,999]}\n"
        "{\"id\":13,\"op\":\"release_batch\",\"nodes\":[2,3,4]}\n"
        "{\"id\":14,\"op\":\"stats\"}\n"
        "{\"id\":15,\"op\":\"close\"}\n");
    snprintf(args, sizeof(args), "behavior run --pool 16 --control --observe Owner --start all "
             "\"%s\" < \"%s\"", scene, input);
    run_result_t result = run_cli(args);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    uint32_t id = 0;
    for (char *line = strtok(result.output, "\n"); line; line = strtok(NULL, "\n")) {
        yyjson_doc *doc = yyjson_read(line, strlen(line), 0);
        ASSERT_NOT_NULL(doc);
        yyjson_val *out = yyjson_doc_get_root(doc);
        ++id;
        ASSERT_EQ(id, yyjson_get_uint(yyjson_obj_get(out, "id")));
        bool expect_ok = id != 2 && id != 4 && id != 5 && id != 6 && id != 12;
        ASSERT_EQ(expect_ok, yyjson_get_bool(yyjson_obj_get(out, "ok")));
        if (id == 2 || id == 12)
            ASSERT_STR_EQ("stale_node", yyjson_get_str(yyjson_obj_get(out, "error")));
        if (id == 3) {
            yyjson_val *jobs = yyjson_obj_get(out, "jobs");
            ASSERT_EQ(4u, yyjson_arr_size(jobs));
            ASSERT_EQ(1u, yyjson_get_uint(yyjson_obj_get(yyjson_arr_get(jobs, 0), "job")));
            ASSERT_EQ(15u, yyjson_get_uint(yyjson_obj_get(yyjson_arr_get(jobs, 0), "worker")));
            ASSERT_EQ(4u, yyjson_get_uint(yyjson_obj_get(yyjson_arr_get(jobs, 3), "job")));
        }
        if (id == 4)
            ASSERT_STR_EQ("invalid_request", yyjson_get_str(yyjson_obj_get(out, "error")));
        if (id == 5)
            ASSERT_STR_EQ("job_held", yyjson_get_str(yyjson_obj_get(out, "error")));
        if (id == 6)
            ASSERT_STR_EQ("stale_job", yyjson_get_str(yyjson_obj_get(out, "error")));
        if (id == 7) ASSERT_EQ(2u, yyjson_get_uint(yyjson_obj_get(yyjson_obj_get(out, "state"), "frame")));
        if (id == 8) ASSERT_EQ(3u, yyjson_get_uint(yyjson_obj_get(yyjson_obj_get(out, "state"), "frame")));
        if (id == 9) ASSERT_EQ(1u, yyjson_get_uint(yyjson_obj_get(yyjson_obj_get(out, "state"), "frame")));
        if (id == 11) {
            yyjson_val *results = yyjson_obj_get(out, "results");
            ASSERT_EQ(1u, yyjson_arr_size(results));
            yyjson_val *r0 = yyjson_arr_get(results, 0);
            ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(r0, "ok")));
            ASSERT_EQ(4u, yyjson_get_uint(yyjson_obj_get(r0, "job")));
            ASSERT_EQ(4u, yyjson_get_uint(yyjson_obj_get(r0, "node")));
            ASSERT_EQ(1u, yyjson_get_uint(yyjson_obj_get(yyjson_obj_get(r0, "state"), "frame")));
        }
        if (id == 14) {
            ASSERT_EQ(16u, yyjson_arr_size(yyjson_obj_get(out, "workers")));
            ASSERT_EQ(1u, yyjson_get_uint(yyjson_obj_get(out, "handles")));
            ASSERT_EQ(0u, yyjson_get_uint(yyjson_obj_get(out, "jobs")));
            ASSERT_TRUE(yyjson_obj_get(out, "shared_module_bytes") != NULL);
            ASSERT_TRUE(yyjson_get_uint(yyjson_obj_get(out, "shared_module_bytes")) > 0u);
        }
        yyjson_doc_free(doc);
    }
    ASSERT_EQ(15u, id);
    remove(input);
    remove(scene);
}
#endif

TEST(cli_behavior_run, lua_script_watches_the_run_and_fails_it)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    const char *script = NMO_TEST_SCRATCH_FILE("cli_behavior_run_check.lua");
    write_text_file(script,
                    "local frames = 0\n"
                    "function on_frame(run)\n"
                    "    frames = frames + 1\n"
                    "    assert(run:cell('NoSuchArray', 0, 0) == nil)\n"
                    "    local name = run:cell('GameSettings', 0, 'Database Name')\n"
                    "    assert(name == arg[1], tostring(name))\n"
                    "    if run.frame == 2 then run:stop() end\n"
                    "end\n"
                    "function on_end(run)\n"
                    "    assert(frames == 3, 'frames ' .. frames)\n"
                    "    print('checked ' .. frames)\n"
                    "end\n");
    char args[2048];
    snprintf(args, sizeof(args), "behavior run -q --frames 10 --lua \"%s\" \"%s\" -- Database.tdb",
             script, NMO_TEST_DATA_FILE("Ballance/base.cmo"));
    run_result_t result = run_cli(args);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "checked 3");
    ASSERT_STR_CONTAINS(result.output, "Frames: 3");

    /* A failing assertion fails the run (exit 3), and names the frame and the line */
    snprintf(args, sizeof(args), "behavior run -q --frames 10 --lua \"%s\" \"%s\" -- Other.tdb",
             script, NMO_TEST_DATA_FILE("Ballance/base.cmo"));
    result = run_cli(args);
    ASSERT_EQ(NMO_CLI_EXIT_STRICT_FAILURE, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "Error: --lua on_frame failed at frame 0: ");
    ASSERT_STR_CONTAINS(result.output, "cli_behavior_run_check.lua:6: Database.tdb");
    ASSERT_STR_CONTAINS(result.output, "Frames: 1");
    remove(script);
}

/* --record-uses names blocks by the same paths as the script model, so
 * Model:annotate() finds every one of them */
TEST(cli_behavior_run, record_uses_match_the_script_model)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    const char *uses = NMO_TEST_SCRATCH_FILE("cli_behavior_run_uses.lua");
    const char *check = NMO_TEST_SCRATCH_FILE("cli_behavior_run_annotate.lua");
    remove(uses);
    char args[4096];
    snprintf(args, sizeof(args), "behavior run -q --frames 2 --record-uses \"%s\" \"%s\"", uses,
             NMO_TEST_DATA_FILE("Ballance/base.cmo"));
    run_result_t result = run_cli(args);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    write_text_file(check,
                    "local evidence = dofile(arg[1])\n"
                    "assert(#evidence > 0)\n"
                    "local matched, missed = model:annotate(evidence)\n"
                    "assert(missed == 0, missed .. ' entries found no node')\n"
                    "local found = false\n"
                    "for _, e in ipairs(evidence) do\n"
                    "    if e.path == 'Default Level/Set Language/Get Cell' then\n"
                    "        assert(e.kind == 'array' and e.value == 'GameSettings' and e.count >= 1)\n"
                    "        found = true\n"
                    "    end\n"
                    "end\n"
                    "assert(found)\n"
                    "print('annotated ' .. matched)\n");
    snprintf(args, sizeof(args), "script analyze \"%s\" \"%s\" -- \"%s\"", check,
             NMO_TEST_DATA_FILE("Ballance/base.cmo"), uses);
    result = run_cli(args);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "annotated ");
    remove(check);
    remove(uses);
}

/* --record-uses names the scripts an Activate Script block switched, by the
 * Script input it read when it ran; Model:annotate() gives them to its use */
TEST(cli_behavior_run, record_uses_names_activated_scripts)
{
    const char *path = NMO_TEST_SCRATCH_FILE("cli_behavior_run_activate.cmo");
    const char *uses = NMO_TEST_SCRATCH_FILE("cli_behavior_run_activate_uses.lua");
    const char *check = NMO_TEST_SCRATCH_FILE("cli_behavior_run_activate_check.lua");
    engine_fixture_t f;
    fixture_begin_document(&f);
    f.script_id = fixture_add_script(&f, "Starter", &f.script_in);
    nmo_object_id_t other_in = 0;
    nmo_object_id_t other = fixture_add_script(&f, "Started", &other_in);
    ASSERT_TRUE(f.script_id != 0 && other != 0);
    fixture_begin_edit(&f);
    nmo_object_id_t block = fixture_block(&f, GUID_ACTIVATE_SCRIPT, "Activate Script");
    ASSERT_TRUE(block != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, block, 0), 0);
    /* the Script input names the other script in the saved file */
    nmo_object_id_t source = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_ensure_input_parameter_source(f.tx, BLOCK_PIN(&f, block, 1),
                                                                     &source));
    char value[32];
    snprintf(value, sizeof(value), "#%u", (unsigned)other);
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_value(f.tx, source, value));
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_document_internal_save_file(f.document, path, NULL, NULL));
    fixture_end(&f);

    remove(uses);
    char args[4096];
    snprintf(args, sizeof(args), "behavior run -q --start all --frames 2 --record-uses \"%s\" \"%s\"",
             uses, path);
    run_result_t result = run_cli(args);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    write_text_file(check,
                    "local evidence = dofile(arg[1])\n"
                    "local found\n"
                    "for _, e in ipairs(evidence) do\n"
                    "    if e.kind == 'activate' then found = e end\n"
                    "end\n"
                    "assert(found, 'no activation recorded')\n"
                    "assert(found.path == 'Starter/Activate Script', found.path)\n"
                    "assert(found.value == 'Started', found.value)\n"
                    "local matched, missed = model:annotate(evidence)\n"
                    "assert(missed == 0)\n"
                    "print('activated ' .. found.value)\n");
    snprintf(args, sizeof(args), "script analyze \"%s\" \"%s\" -- \"%s\"", check, path, uses);
    result = run_cli(args);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_STR_CONTAINS(result.output, "activated Started");
    remove(check);
    remove(uses);
    remove(path);
}

#ifdef NMO_HAS_CHECKPOINT_PROBE
#define GUID_PHYSICALIZE NMO_GUID(0x7522370e, 0x37ec15ec)
#define GUID_SET_AS_ACTIVE_CAMERA NMO_GUID(0x368f0ab1, 0x2d8957e4)

static bool write_ivp_state_2_fixture(const char *path, nmo_object_id_t *out_body)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t body = fixture_create(&f, NMO_CID_3DOBJECT, "Box");
    nmo_object_id_t mesh = fixture_create(&f, NMO_CID_MESH, "BoxMesh");
    nmo_object_id_t cam = fixture_create(&f, NMO_CID_CAMERA, "MainCam");
    if (body == 0 || mesh == 0 || cam == 0) {
        fixture_end(&f);
        return false;
    }

    nmo_3dentity_state_t *ent = (nmo_3dentity_state_t *)fixture_state(&f, body);
    nmo_mesh_state_t *ms = (nmo_mesh_state_t *)fixture_state(&f, mesh);
    nmo_camera_state_t *cs = (nmo_camera_state_t *)fixture_state(&f, cam);
    if (ent == NULL || ms == NULL || cs == NULL) {
        fixture_end(&f);
        return false;
    }
    memset(ent->world_matrix, 0, sizeof(ent->world_matrix));
    ent->world_matrix[0] = ent->world_matrix[5] = ent->world_matrix[10] = 1.0f;
    ent->world_matrix[15] = 1.0f;
    ent->world_matrix[13] = 4.0f;
    ent->current_mesh = nmo_ref_from_id(mesh);

    memset(cs->entity.world_matrix, 0, sizeof(cs->entity.world_matrix));
    cs->entity.world_matrix[0] = cs->entity.world_matrix[5] = 1.0f;
    cs->entity.world_matrix[10] = cs->entity.world_matrix[15] = 1.0f;
    cs->entity.world_matrix[14] = -10.0f;
    cs->entity.has_entityndata_chunk = 1;
    cs->has_cameraonly_chunk = 1;
    cs->projection_type = CK_PERSPECTIVEPROJECTION;
    cs->fov = 1.0f;
    cs->orthographic_zoom = 1.0f;
    cs->aspect_width = 4;
    cs->aspect_height = 3;
    cs->near_plane = 1.0f;
    cs->far_plane = 4000.0f;

    nmo_arena_t *arena = nmo_document_internal_arena(f.document);
    ms->vertices = (nmo_vertex_t *)nmo_arena_alloc(
        arena, 8u * sizeof(nmo_vertex_t), _Alignof(nmo_vertex_t));
    ms->vertex_colors = (uint32_t *)nmo_arena_alloc(
        arena, 8u * sizeof(uint32_t), _Alignof(uint32_t));
    ms->vertex_specular = (uint32_t *)nmo_arena_alloc(
        arena, 8u * sizeof(uint32_t), _Alignof(uint32_t));
    if (ms->vertices == NULL || ms->vertex_colors == NULL || ms->vertex_specular == NULL) {
        fixture_end(&f);
        return false;
    }
    memset(ms->vertices, 0, 8u * sizeof(nmo_vertex_t));
    memset(ms->vertex_colors, 0, 8u * sizeof(uint32_t));
    memset(ms->vertex_specular, 0, 8u * sizeof(uint32_t));
    for (int i = 0; i < 8; ++i) {
        ms->vertices[i].position = (nmo_vector_t){
            (i & 1) ? 0.5f : -0.5f, (i & 2) ? 0.5f : -0.5f, (i & 4) ? 0.5f : -0.5f
        };
    }
    ms->vertex_count = 8u;

    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t phys = fixture_block(&f, GUID_PHYSICALIZE, "Physicalize");
    nmo_object_id_t set_cam = fixture_block(&f, GUID_SET_AS_ACTIVE_CAMERA, "Set Camera");
    if (phys == 0 || fixture_target(&f, phys) == 0 ||
        set_cam == 0 || fixture_target(&f, set_cam) == 0) {
        fixture_end(&f);
        return false;
    }
    char body_ref[32], mesh_ref[32], cam_ref[32];
    snprintf(body_ref, sizeof(body_ref), "%u", (unsigned)body);
    snprintf(mesh_ref, sizeof(mesh_ref), "%u", (unsigned)mesh);
    snprintf(cam_ref, sizeof(cam_ref), "%u", (unsigned)cam);
    int32_t fixed = 0;
    set_saved_text(&f, fixture_target(&f, phys), body_ref);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, phys, 0), 0);
    set_saved_input(&f, BLOCK_PIN(&f, phys, 0), &fixed, sizeof(fixed));
    set_saved_text(&f, BLOCK_PIN(&f, phys, 10), "BoxSurf");
    set_saved_text(&f, BLOCK_PIN(&f, phys, 11), mesh_ref);

    set_saved_text(&f, fixture_target(&f, set_cam), cam_ref);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, set_cam, 0), 0);

    fixture_commit_bare(&f, NULL);
    nmo_status_t saved = nmo_document_internal_save_file(f.document, path, NULL, NULL);
    *out_body = body;
    fixture_end(&f);
    return saved == NMO_OK;
}

TEST(cli_behavior_run, control_ivp_state_2_emits_bit_patterns_and_diagnostics)
{
    const char *scene = NMO_TEST_SCRATCH_FILE("ivp_state_2.cmo");
    const char *input = NMO_TEST_SCRATCH_FILE("ivp_state_2.txt");
    nmo_object_id_t body = 0;
    ASSERT_TRUE(write_ivp_state_2_fixture(scene, &body));
    write_text_file(input, "ivp-state 2\nstep 3 0\nquit\n");

    char args[1024];
    snprintf(args, sizeof(args), "behavior run --control --observe Box --start all "
             "--physics ivp-region \"%s\" < \"%s\"", scene, input);
    run_result_t result = run_cli(args);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);

    size_t lines = 0;
    bool saw_body_bits = false;
    for (char *line = strtok(result.output, "\n"); line; line = strtok(NULL, "\n")) {
        yyjson_doc *doc = yyjson_read(line, strlen(line), 0);
        if (doc == NULL) continue;
        yyjson_val *root = yyjson_doc_get_root(doc);
        if (!yyjson_obj_get(root, "gameplay")) {
            yyjson_doc_free(doc);
            continue;
        }
        ++lines;
        if (lines >= 2) {
            ASSERT_NULL(yyjson_obj_get(root, "ivp"));
            yyjson_val *ivp_bits = yyjson_obj_get(root, "ivp_bits");
            ASSERT_TRUE(yyjson_is_arr(ivp_bits));
            yyjson_val *diag = yyjson_obj_get(root, "diag");
            ASSERT_TRUE(yyjson_is_obj(diag));
            ASSERT_TRUE(yyjson_is_uint(yyjson_obj_get(diag, "engine_time_bits")));
            ASSERT_TRUE(yyjson_is_bool(yyjson_obj_get(diag, "ivp_has_env")));
            ASSERT_TRUE(yyjson_is_uint(yyjson_obj_get(diag, "ivp_time_bits")));
            ASSERT_TRUE(yyjson_is_uint(yyjson_obj_get(diag, "ivp_next_psi_time_bits")));
            ASSERT_TRUE(yyjson_is_int(yyjson_obj_get(diag, "ivp_movement_check_countdown")));
            ASSERT_TRUE(yyjson_is_uint(yyjson_obj_get(diag, "engine_random_state")));
            ASSERT_TRUE(yyjson_is_uint(yyjson_obj_get(diag, "next_engine_id")));
            ASSERT_TRUE(yyjson_is_uint(yyjson_obj_get(diag, "live_objects")));
            ASSERT_TRUE(yyjson_is_uint(yyjson_obj_get(diag, "pending_message_hash")));
            ASSERT_TRUE(yyjson_is_uint(yyjson_obj_get(diag, "delayed_link_hash")));
            ASSERT_TRUE(yyjson_is_uint(yyjson_obj_get(diag, "wait_hash")));
            ASSERT_TRUE(yyjson_is_uint(yyjson_obj_get(diag, "active_scripts")));
            ASSERT_TRUE(yyjson_is_uint(yyjson_obj_get(diag, "joint_count")));
            yyjson_val *cam_bits = yyjson_obj_get(diag, "camera_matrix_bits");
            ASSERT_TRUE(yyjson_is_arr(cam_bits));
            ASSERT_EQ(16u, yyjson_arr_size(cam_bits));
            if (lines == 3) {
                ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(diag, "ivp_has_env")));
                ASSERT_TRUE(yyjson_get_uint(yyjson_obj_get(diag, "engine_time_bits")) > 0u);
                ASSERT_TRUE(yyjson_get_uint(yyjson_obj_get(diag, "ivp_time_bits")) > 0u);
                ASSERT_TRUE(yyjson_get_uint(yyjson_arr_get(cam_bits, 14)) != 0u);
                ASSERT_TRUE(yyjson_arr_size(ivp_bits) >= 1u);
                yyjson_val *b0 = yyjson_arr_get_first(ivp_bits);
                ASSERT_TRUE(yyjson_is_arr(b0));
                ASSERT_EQ(17u, yyjson_arr_size(b0));
                ASSERT_EQ(body, yyjson_get_uint(yyjson_arr_get(b0, 0)));
                ASSERT_TRUE(yyjson_get_bool(yyjson_arr_get(b0, 1)));
                ASSERT_TRUE(yyjson_is_uint(yyjson_arr_get(b0, 2)));
                ASSERT_FALSE(yyjson_get_bool(yyjson_arr_get(b0, 3)));
                for (size_t k = 4; k < 17; ++k) {
                    ASSERT_TRUE(yyjson_is_uint(yyjson_arr_get(b0, k)));
                }
                ASSERT_TRUE(yyjson_get_uint(yyjson_arr_get(b0, 5)) != 0u);
                saw_body_bits = true;
            }
        }
        yyjson_doc_free(doc);
    }
    ASSERT_EQ(3u, lines);
    ASSERT_TRUE(saw_body_bits);
    remove(input);
    remove(scene);
}
#endif

static nmo_object_t *find_doc_object(nmo_document_t *doc, const char *name, nmo_class_id_t cid)
{
    nmo_object_repository_t *repo = nmo_document_internal_repository(doc);
    size_t count = nmo_object_repository_get_count(repo);
    for (size_t i = 0u; i < count; ++i) {
        nmo_object_t *obj = nmo_object_repository_get_by_index(repo, i);
        if (obj != NULL && (cid == 0u || obj->class_id == cid) &&
            obj->name != NULL && strcmp(obj->name, name) == 0) {
            return obj;
        }
    }
    return NULL;
}

TEST(cli_behavior_run, optimized_copy_preserves_script_material_slots)
{
    const char *output = NMO_TEST_SCRATCH_FILE("cli_optimized_material_slots.nmo");
    char args[2048];
    snprintf(args, sizeof(args), "convert copy --optimize --compress 9 -o \"%s\" \"%s\"",
             output, NMO_MATERIAL_SLOT_FIXTURE);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, run_cli(args).exit_code);

    engine_fixture_t f = {0};
    f.ctx = nmo_context_create(&(nmo_context_desc_t){.data_dir = NMO_TEST_DATA_DIR});
    ASSERT_NOT_NULL(f.ctx);
    ASSERT_EQ(NMO_OK, nmo_document_load_file(f.ctx, output, NULL, &f.document));
    ASSERT_EQ(NMO_OK, nmo_engine_create(f.document, NULL, &f.engine));
    ASSERT_EQ(NMO_OK, nmo_bb_virtools_register(f.engine));

    /* The only face uses B. The graph reads both A and B through GetMaterial. */
    nmo_object_t *mesh = find_doc_object(f.document, "ProbeMesh", NMO_CID_MESH);
    nmo_object_t *input = find_doc_object(f.document, "MeshInput", NMO_CID_PARAMETERLOCAL);
    ASSERT_NOT_NULL(mesh);
    ASSERT_NOT_NULL(input);
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, input->id, &mesh->id, sizeof(mesh->id)));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));

    const char *const reads[] = {"Read0", "Read1"};
    const char *const materials[] = {"A", "B"};
    for (size_t i = 0; i < 2; ++i) {
        nmo_object_t *read = find_doc_object(f.document, reads[i], NMO_CID_PARAMETEROUT);
        nmo_object_t *expected = find_doc_object(f.document, materials[i], NMO_CID_MATERIAL);
        ASSERT_NOT_NULL(read);
        ASSERT_NOT_NULL(expected);
        nmo_object_id_t actual = 0;
        read_value(&f, read->id, &actual, sizeof(actual));
        ASSERT_EQ(expected->id, actual);
    }
    fixture_end(&f);
    remove(output);
}

TEST(cli_behavior_run, save_exports_post_run_state_subset_deps_and_validates_flags)
{
    const char *input = NMO_TEST_SCRATCH_FILE("cli_behavior_run_save_in.cmo");
    const char *out_full = NMO_TEST_SCRATCH_FILE("cli_behavior_run_save_full.nmo");
    const char *out_default = NMO_TEST_SCRATCH_FILE("cli_behavior_run_save_def.nmo");
    const char *out_none = NMO_TEST_SCRATCH_FILE("cli_behavior_run_save_none.nmo");
    remove(out_full);
    remove(out_default);
    remove(out_none);

    engine_fixture_t f;
    fixture_begin(&f);
    nmo_3dentity_state_t *owner_st = (nmo_3dentity_state_t *)fixture_state(&f, f.owner_id);
    ASSERT_NOT_NULL(owner_st);
    memset(owner_st->world_matrix, 0, sizeof(owner_st->world_matrix));
    owner_st->world_matrix[0] = 1.0f;
    owner_st->world_matrix[5] = 1.0f;
    owner_st->world_matrix[10] = 1.0f;
    owner_st->world_matrix[15] = 1.0f;
    owner_st->moveable_flags = NMO_3DENTITY_CTOR_MOVEABLE_FLAGS;
    owner_st->has_entityndata_chunk = 1u;
    owner_st->has_matrix_chunk = 1u;

    nmo_object_id_t mesh = fixture_create(&f, NMO_CID_MESH, "RunnerMesh");
    nmo_object_id_t extra = fixture_create(&f, NMO_CID_3DENTITY, "Unrelated");
    ASSERT_TRUE(mesh != 0u && extra != 0u);
    nmo_arena_t *arena = nmo_document_internal_arena(f.document);
    nmo_ref_t *mrefs = (nmo_ref_t *)nmo_arena_alloc(arena, sizeof(nmo_ref_t), _Alignof(nmo_ref_t));
    ASSERT_NOT_NULL(mrefs);
    mrefs[0] = nmo_ref_from_id(mesh);
    owner_st->mesh_ids = mrefs;
    owner_st->mesh_count = 1u;
    owner_st->current_mesh = nmo_ref_from_id(mesh);
    owner_st->has_mesh_chunk = 1u;

    nmo_object_id_t move_bb = fixture_block(&f, GUID_SET_POSITION, "MoveOwner");
    ASSERT_TRUE(move_bb != 0u);
    nmo_object_id_t tgt_pin = fixture_target(&f, move_bb);
    ASSERT_TRUE(tgt_pin != 0u);
    nmo_object_id_t tgt_src = 0u;
    ASSERT_EQ(NMO_OK, nmo_script_edit_ensure_input_parameter_source(f.tx, tgt_pin, &tgt_src));
    fixture_link(&f, f.script_in, BLOCK_IN(&f, move_bb, 0), 0);
    nmo_object_id_t pos_src = 0u;
    ASSERT_EQ(NMO_OK, nmo_script_edit_ensure_input_parameter_source(
                          f.tx, BLOCK_PIN(&f, move_bb, 0), &pos_src));
    const float target_pos[3] = {12.5f, 3.0f, -7.25f};
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_bytes(
                          f.tx, pos_src, (const uint8_t *)target_pos, sizeof(target_pos)));
    fixture_commit(&f, NULL);
    nmo_parameterlocal_state_t *tgt_state =
        (nmo_parameterlocal_state_t *)fixture_state(&f, tgt_src);
    ASSERT_NOT_NULL(tgt_state);
    tgt_state->base.mode = CKPARAM_MODE_OBJECT;
    tgt_state->base.object_ref = nmo_ref_from_id(f.owner_id);
    tgt_state->base.has_state = true;
    ASSERT_EQ(NMO_OK, nmo_document_internal_save_file(f.document, input, NULL, NULL));
    const nmo_object_id_t owner_id = f.owner_id;

    /* 1. Full save after stepping persists mutated world_matrix and emits JSON save stats. */
    char args[2048];
    snprintf(args, sizeof(args),
             "-f json behavior run --quiet --start all --frames 2 --save \"%s\" \"%s\"",
             out_full, input);
    run_result_t result = run_cli(args);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    yyjson_doc *jdoc = yyjson_read(result.output, strlen(result.output), 0);
    ASSERT_NOT_NULL(jdoc);
    yyjson_val *save_obj = yyjson_obj_get(
        yyjson_obj_get(yyjson_doc_get_root(jdoc), "data"), "save");
    ASSERT_NOT_NULL(save_obj);
    ASSERT_STR_EQ(out_full, yyjson_get_str(yyjson_obj_get(save_obj, "path")));
    ASSERT_TRUE(yyjson_get_uint(yyjson_obj_get(save_obj, "exported_objects")) >= 4u);
    yyjson_doc_free(jdoc);

    nmo_document_t *reloaded = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_load_file(f.ctx, out_full, NULL, &reloaded));
    nmo_object_t *re_owner = find_doc_object(reloaded, "Owner", NMO_CID_3DENTITY);
    ASSERT_NOT_NULL(re_owner);
    const nmo_3dentity_state_t *re_st =
        (const nmo_3dentity_state_t *)nmo_object_get_state(re_owner);
    ASSERT_NOT_NULL(re_st);
    ASSERT_FLOAT_EQ(12.5f, re_st->world_matrix[12], 1e-4f);
    ASSERT_FLOAT_EQ(3.0f, re_st->world_matrix[13], 1e-4f);
    ASSERT_FLOAT_EQ(-7.25f, re_st->world_matrix[14], 1e-4f);
    ASSERT_NOT_NULL(find_doc_object(reloaded, "Unrelated", NMO_CID_3DENTITY));
    nmo_document_release(reloaded);

    snprintf(args, sizeof(args), "validate all \"%s\"", out_full);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, run_cli(args).exit_code);

    /* 2. Subset save with --save-deps default includes mesh & script, excludes Unrelated. */
    snprintf(args, sizeof(args),
             "-f json behavior run --quiet --start all --frames 2 --save \"%s\" "
             "--save-include %u --save-deps default \"%s\"",
             out_default, owner_id, input);
    result = run_cli(args);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_EQ(NMO_OK, nmo_document_load_file(f.ctx, out_default, NULL, &reloaded));
    ASSERT_NOT_NULL(find_doc_object(reloaded, "Owner", NMO_CID_3DENTITY));
    ASSERT_NOT_NULL(find_doc_object(reloaded, "RunnerMesh", NMO_CID_MESH));
    ASSERT_NOT_NULL(find_doc_object(reloaded, "MoveOwner", NMO_CID_BEHAVIOR));
    ASSERT_NULL(find_doc_object(reloaded, "Unrelated", NMO_CID_3DENTITY));
    nmo_document_release(reloaded);

    snprintf(args, sizeof(args), "validate all \"%s\"", out_default);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, run_cli(args).exit_code);

    /* 3. Subset save with --save-deps none exports ONLY the requested Owner entity. */
    snprintf(args, sizeof(args),
             "-f json behavior run --quiet --start all --frames 2 --save \"%s\" "
             "--save-include=%u --save-deps=none \"%s\"",
             out_none, owner_id, input);
    result = run_cli(args);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    ASSERT_EQ(NMO_OK, nmo_document_load_file(f.ctx, out_none, NULL, &reloaded));
    ASSERT_EQ(1u, nmo_document_object_count(reloaded));
    ASSERT_NOT_NULL(find_doc_object(reloaded, "Owner", NMO_CID_3DENTITY));
    nmo_document_release(reloaded);

    snprintf(args, sizeof(args), "validate all \"%s\"", out_none);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, run_cli(args).exit_code);

    /* 4. Flag validation and missing object ID error handling. */
    snprintf(args, sizeof(args), "behavior run --quiet --save-deps none \"%s\"", input);
    ASSERT_EQ(NMO_CLI_EXIT_ARG_ERROR, run_cli(args).exit_code);

    snprintf(args, sizeof(args),
             "behavior run --quiet --save \"%s\" --save-deps none \"%s\"", out_none, input);
    ASSERT_EQ(NMO_CLI_EXIT_ARG_ERROR, run_cli(args).exit_code);

    snprintf(args, sizeof(args),
             "behavior run --quiet --save \"%s\" --save-include 999999 \"%s\"", out_none, input);
    ASSERT_EQ(NMO_CLI_EXIT_NOT_FOUND, run_cli(args).exit_code);

    fixture_end(&f);
    remove(out_full);
    remove(out_default);
    remove(out_none);
    remove(input);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(cli_behavior_run, steering_respects_holds_waits_and_stalls);
#ifdef NMO_HAS_CHECKPOINT_PROBE
REGISTER_TEST(cli_behavior_run, steering_probe_restores_parent_before_advance);
REGISTER_TEST(cli_behavior_run, pool_recovers_after_engine_step_failure);
REGISTER_TEST(cli_behavior_run, pool_migrates_jobs_and_pins_released_sources);
REGISTER_TEST(cli_behavior_run, pool_rebase_keeps_old_roots_while_reachable);
REGISTER_TEST(cli_behavior_run, pool_rolls_back_zero_frame_input_before_reusing_a_node);
REGISTER_TEST(cli_behavior_run, pool_lookahead_is_speculative_and_uses_legacy_probe_fields);
REGISTER_TEST(cli_behavior_run, checkpoint_control_rejects_malformed_requests);
REGISTER_TEST(cli_behavior_run, probes_load_their_own_copy_and_leave_the_parent_file_absent);
REGISTER_TEST(cli_behavior_run, pool_scales_to_16_workers_and_supports_batch_ops);
REGISTER_TEST(cli_behavior_run, control_ivp_state_2_emits_bit_patterns_and_diagnostics);
#endif
REGISTER_TEST(cli_behavior_run, strict_reports_failures_in_json_even_when_quiet);
REGISTER_TEST(cli_behavior_run, default_unknown_policy_and_successful_strict_runs_still_succeed);
REGISTER_TEST(cli_behavior_run, strict_text_names_the_failure);
REGISTER_TEST(cli_behavior_run, finite_steering_returns_arrow_keys_to_the_player);
REGISTER_TEST(cli_behavior_run, physics_trace_reports_output_failures);
REGISTER_TEST(cli_behavior_run, observe_array_reports_final_cells);
REGISTER_TEST(cli_behavior_run, lua_script_watches_the_run_and_fails_it);
REGISTER_TEST(cli_behavior_run, record_uses_match_the_script_model);
REGISTER_TEST(cli_behavior_run, record_uses_names_activated_scripts);
REGISTER_TEST(cli_behavior_run, optimized_copy_preserves_script_material_slots);
REGISTER_TEST(cli_behavior_run, save_exports_post_run_state_subset_deps_and_validates_flags);
TEST_MAIN_END()
