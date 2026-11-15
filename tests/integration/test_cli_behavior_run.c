#include "../unit/engine_fixture.h"

#include "../../tools/nmo_cli_common.h"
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
    ASSERT_EQ(NMO_OK, nmo_session_save_file(f.session, path, NULL, NULL));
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
    ASSERT_EQ(NMO_OK, nmo_session_save_file(f.session, path, NULL, NULL));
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
    ASSERT_EQ(NMO_OK, nmo_session_save_file(f.session, path, NULL, NULL));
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

TEST_MAIN_BEGIN()
REGISTER_TEST(cli_behavior_run, strict_reports_failures_in_json_even_when_quiet);
REGISTER_TEST(cli_behavior_run, default_unknown_policy_and_successful_strict_runs_still_succeed);
REGISTER_TEST(cli_behavior_run, strict_text_names_the_failure);
REGISTER_TEST(cli_behavior_run, finite_steering_returns_arrow_keys_to_the_player);
REGISTER_TEST(cli_behavior_run, physics_trace_reports_output_failures);
REGISTER_TEST(cli_behavior_run, observe_array_reports_final_cells);
REGISTER_TEST(cli_behavior_run, lua_script_watches_the_run_and_fails_it);
REGISTER_TEST(cli_behavior_run, record_uses_match_the_script_model);
REGISTER_TEST(cli_behavior_run, record_uses_names_activated_scripts);
TEST_MAIN_END()
