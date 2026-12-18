#include "cli_behavior_fixture.h"
#include "test_framework.h"
#include "../../cli/nmo_cli_common.h"
#include "yyjson.h"

#include <stdio.h>
#include <string.h>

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
    run_result_t result = run_cli_stdout(args);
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

#ifdef NMO_TEST_WORLD_TRANSFER
TEST(cli_behavior_run, pool_transfers_quiescent_world_in_both_directions)
{
    const char *scene = NMO_TEST_SCRATCH_FILE("pool_cold.cmo");
    const char *input = NMO_TEST_SCRATCH_FILE("pool_cold.txt");
    nmo_object_id_t behavior;
    write_run_fixture(scene, RUN_OK, &behavior);
    write_text_file(input,
        "{\"id\":1,\"op\":\"setup\",\"command\":\"step 5 0\"}\n"
        "{\"id\":2,\"op\":\"root\"}\n"
        "{\"id\":3,\"op\":\"advance\",\"node\":1,\"worker\":0,\"commands\":[\"step 120 1\"]}\n"
        "{\"id\":4,\"op\":\"probe\",\"node\":2,\"worker\":1,\"commands\":[\"step 2 0\"]}\n"
        "{\"id\":5,\"op\":\"probe\",\"node\":2,\"worker\":0,\"commands\":[\"step 2 0\"]}\n"
        "{\"id\":6,\"op\":\"advance\",\"node\":1,\"worker\":1,\"commands\":[\"step 35 0\"]}\n"
        "{\"id\":7,\"op\":\"probe\",\"node\":3,\"worker\":0,\"commands\":[\"step 2 0\"]}\n"
        "{\"id\":8,\"op\":\"probe\",\"node\":1,\"worker\":0,\"commands\":[\"step 1 0\"]}\n"
        "{\"id\":9,\"op\":\"advance\",\"node\":3,\"worker\":1,\"commands\":[\"step 12 2\"]}\n"
        "{\"id\":10,\"op\":\"probe\",\"node\":4,\"worker\":2,\"commands\":[\"step 2 0\"]}\n"
        "{\"id\":11,\"op\":\"stats\"}\n"
        "{\"id\":12,\"op\":\"close\"}\n");
    char args[2048];
    snprintf(args, sizeof(args), "behavior run --pool 3 --pool-cache 1 --control --observe Owner "
             "--start all \"%s\" < \"%s\"", scene, input);
    run_result_t result = run_cli_stdout(args);
    ASSERT_EQ(NMO_CLI_EXIT_SUCCESS, result.exit_code);
    uint32_t id = 0;
    for (char *line = strtok(result.output, "\n"); line; line = strtok(NULL, "\n")) {
        yyjson_doc *doc = yyjson_read(line, strlen(line), 0);
        ASSERT_NOT_NULL(doc);
        yyjson_val *out = yyjson_doc_get_root(doc), *state = yyjson_obj_get(out, "state");
        ++id;
        ASSERT_EQ(id, yyjson_get_uint(yyjson_obj_get(out, "id")));
        ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(out, "ok")));
        if (id == 4 || id == 5 || id == 7 || id == 8) {
            ASSERT_EQ(id == 4 ? 1u : 0u, yyjson_get_uint(yyjson_obj_get(out, "worker")));
            ASSERT_EQ(id == 8 ? 6u : id == 7 ? 42u : 127u,
                      yyjson_get_uint(yyjson_obj_get(state, "frame")));
        }
        if (id == 10) {
            ASSERT_EQ(2u, yyjson_get_uint(yyjson_obj_get(out, "worker")));
            ASSERT_EQ(54u, yyjson_get_uint(yyjson_obj_get(state, "frame")));
        }
        if (id == 11) {
            ASSERT_NOT_NULL(yyjson_obj_get(out, "replayed_frames"));
            ASSERT_EQ(0u, yyjson_get_uint(yyjson_obj_get(out, "replayed_frames")));
            ASSERT_EQ(0u, yyjson_get_uint(yyjson_obj_get(out, "replayed_edges")));
        }
        yyjson_doc_free(doc);
    }
    ASSERT_EQ(12u, id);
}
#endif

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
    run_result_t result = run_cli_stdout(args);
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
    run_result_t result = run_cli_stdout(args);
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
    run_result_t result = run_cli_stdout(args);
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
        run_result_t result = run_cli_stdout(args);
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
    run_result_t result = run_cli_stdout(args);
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

void register_cli_behavior_checkpoint_tests(void)
{
#ifdef NMO_TEST_WORLD_TRANSFER
    REGISTER_TEST(cli_behavior_run, pool_transfers_quiescent_world_in_both_directions);
#endif
    REGISTER_TEST(cli_behavior_run, pool_recovers_after_engine_step_failure);
    REGISTER_TEST(cli_behavior_run, pool_migrates_jobs_and_pins_released_sources);
    REGISTER_TEST(cli_behavior_run, pool_rebase_keeps_old_roots_while_reachable);
    REGISTER_TEST(cli_behavior_run, pool_rolls_back_zero_frame_input_before_reusing_a_node);
    REGISTER_TEST(cli_behavior_run, pool_lookahead_is_speculative_and_uses_legacy_probe_fields);
    REGISTER_TEST(cli_behavior_run, checkpoint_control_rejects_malformed_requests);
}
