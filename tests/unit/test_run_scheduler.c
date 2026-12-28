#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L /* fileno */
#endif

#include "test_framework.h"
#include "../../cli/commands/nmo_run_scheduler.h"
#include "../../cli/commands/nmo_run_pool_local.h"
#include "../../src/platform/platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* MSVC offers C11 atomics only behind /experimental:c11atomics. */
#if defined(__STDC_NO_ATOMICS__) && defined(_WIN32)
#define NMO_TEST_TICK_T volatile LONG64
#define NMO_TEST_NEXT_TICK(p) ((uint64_t)InterlockedIncrement64(p))
#else
#include <stdatomic.h>
#define NMO_TEST_TICK_T atomic_uint_fast64_t
#define NMO_TEST_NEXT_TICK(p) ((uint64_t)atomic_fetch_add_explicit((p), 1u, memory_order_relaxed) + 1u)
#endif

#if defined(_WIN32)
#include <io.h>
#define NMO_TEST_DUP _dup
#define NMO_TEST_DUP2 _dup2
#define NMO_TEST_CLOSE _close
#define NMO_TEST_FILENO _fileno
#else
#include <unistd.h>
#define NMO_TEST_DUP dup
#define NMO_TEST_DUP2 dup2
#define NMO_TEST_CLOSE close
#define NMO_TEST_FILENO fileno
#endif

struct nmo_engine {
    uint64_t frame;
};

struct run_node {
    struct run_node *next;
    uint32_t serial;
    uint64_t frame;
};

#ifdef NMO_COW_ENABLED
/* Set before launching the pool, reset only after all lanes have joined. */
static bool export_packets;

struct run_node_transfer {
    uint64_t frame;
    uint32_t root; /* the encoding root it applies to */
};

void nmo_engine_transfer_begin(nmo_engine_t *engine) {
    (void)engine;
}

run_node_transfer_t *run_node_freeze(run_node_store_t *store, run_node_world_t *world,
                                     uint32_t serial, size_t *bytes,
                                     nmo_engine_transfer_status_t *status) {
    (void)store;
    (void)serial;
    *status = NMO_ENGINE_TRANSFER_REGION_SIZE;
    if (!export_packets)
        return NULL;
    run_node_transfer_t *packet = malloc(sizeof(*packet));
    if (packet) {
        packet->frame = world->engine->frame;
        packet->root = store->root->serial;
        *bytes = sizeof(*packet);
        *status = NMO_ENGINE_TRANSFER_OK;
    }
    return packet;
}

bool run_node_import(run_node_store_t *store, run_node_world_t *world, uint32_t serial,
                     const run_node_transfer_t *packet) {
    if (!store->root || serial != store->root->serial || serial != packet->root)
        return false;
    world->engine->frame = packet->frame;
    return true;
}

void run_node_transfer_free(run_node_transfer_t *packet) {
    free(packet);
}
#endif

uint64_t nmo_engine_frame(const nmo_engine_t *engine) {
    return engine->frame;
}

bool nmo_platform_monotonic_ns(uint64_t *out) {
    static NMO_TEST_TICK_T tick = 0;
    *out = NMO_TEST_NEXT_TICK(&tick);
    return true;
}

size_t nmo_platform_heap_bytes(const void *ptr, size_t size) {
    return ptr ? size : 0;
}

bool run_node_capture(run_node_store_t *store, run_node_world_t *world, uint32_t serial,
                      run_node_metrics_t *out) {
    struct run_node *node = malloc(sizeof(*node));
    if (!node)
        return false;
    *node = (struct run_node){store->latest, serial, world->engine->frame};
    store->latest = node;
    if (!store->root)
        store->root = node;
    *out = (run_node_metrics_t){.host = sizeof(*node), .capture_ns = 1};
    return true;
}

bool run_node_rebase(run_node_store_t *store, run_node_world_t *world, uint32_t serial,
                     bool release, run_node_metrics_t *out) {
    struct run_node *previous = store->root;
    if (release && previous) {
        struct run_node **link = &store->latest;
        while (*link && *link != previous)
            link = &(*link)->next;
        if (*link == previous)
            *link = previous->next;
        free(previous);
        previous = NULL;
    }
    store->root = NULL;
    if (run_node_capture(store, world, serial, out))
        return true;
    store->root = previous;
    return false;
}

run_restore_result_t run_node_restore(run_node_store_t *store, run_node_world_t *world,
                                      uint32_t serial) {
    for (struct run_node *n = store->latest; n; n = n->next) {
        if (n->serial == serial) {
            world->engine->frame = n->frame;
            return RUN_RESTORE_COMPLETE;
        }
    }
    return RUN_RESTORE_REJECTED;
}

bool run_node_drop(run_node_store_t *store, uint32_t serial) {
    struct run_node **link = &store->latest;
    while (*link && (*link)->serial != serial)
        link = &(*link)->next;
    if (!*link || *link == store->root)
        return false;
    struct run_node *node = *link;
    *link = node->next;
    free(node);
    return true;
}

bool run_node_store_close(run_node_store_t *store) {
    while (store->latest) {
        struct run_node *n = store->latest;
        store->latest = n->next;
        free(n);
    }
    *store = (run_node_store_t){0};
    return true;
}

static int mock_command(void *ctx, run_node_world_t *world, const char *line) {
    (void)ctx;
    if (!strncmp(line, "step ", 5)) {
        unsigned long frames = strtoul(line + 5, NULL, 10);
        world->engine->frame += frames;
        return 1;
    }
    return 0;
}

static bool mock_snapshot(void *ctx, const run_node_world_t *world, yyjson_mut_doc *doc,
                          yyjson_mut_val *out) {
    (void)ctx;
    yyjson_mut_val *bodies = yyjson_mut_obj_add_arr(doc, out, "bodies");
    return bodies != NULL && yyjson_mut_obj_add_uint(doc, out, "frame", world->engine->frame);
}

static bool mock_digest(void *ctx, const run_node_world_t *world, run_pool_observation_t *out) {
    (void)ctx;
    *out = (run_pool_observation_t){world->engine->frame, 0};
    return true;
}

static bool mock_launch(void *context, run_pool_lane_t *lane) {
    (void)context;
    run_node_store_t store = {.external_history = true};
    nmo_engine_t engine = {.frame = 0};
    run_pool_worker_t worker = {
        .store = &store,
        .world = {.engine = &engine},
        .command = mock_command,
        .snapshot = mock_snapshot,
        .digest = mock_digest,
    };
    bool ok = run_pool_lane_serve(lane, &worker);
    ok &= run_node_store_close(&store);
    return ok;
}

static const char *const *g_script_lines = NULL;
static size_t g_script_count = 0;
static size_t g_script_index = 0;

char *run_control_line(size_t *size) {
    if (g_script_index >= g_script_count) {
        *size = 0;
        return NULL;
    }
    const char *src = g_script_lines[g_script_index++];
    size_t len = strlen(src);
    char *copy = malloc(len + 1u);
    if (!copy) {
        *size = 0;
        return NULL;
    }
    memcpy(copy, src, len + 1u);
    *size = len;
    return copy;
}

static bool run_script_and_capture(uint32_t workers, uint32_t cache_limit,
                                   const char *const *lines, size_t count,
                                   const char *scratch_name, char **out_buf) {
    *out_buf = NULL;
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", NMO_TEST_SCRATCH_DIR, scratch_name);
    FILE *cap = fopen(path, "wb");
    if (!cap)
        return false;

    fflush(stdout);
    int saved_stdout = NMO_TEST_DUP(NMO_TEST_FILENO(stdout));
    if (saved_stdout < 0 || NMO_TEST_DUP2(NMO_TEST_FILENO(cap), NMO_TEST_FILENO(stdout)) < 0) {
        if (saved_stdout >= 0)
            NMO_TEST_CLOSE(saved_stdout);
        fclose(cap);
        remove(path);
        return false;
    }
    fclose(cap);

    g_script_lines = lines;
    g_script_count = count;
    g_script_index = 0;
    bool ok = run_pool_scheduler_serve(workers, cache_limit, mock_launch, NULL, NULL, NULL);

    fflush(stdout);
    NMO_TEST_DUP2(saved_stdout, NMO_TEST_FILENO(stdout));
    NMO_TEST_CLOSE(saved_stdout);

    FILE *read_fp = fopen(path, "rb");
    if (read_fp) {
        if (fseek(read_fp, 0, SEEK_END) == 0) {
            long sz = ftell(read_fp);
            if (sz >= 0 && fseek(read_fp, 0, SEEK_SET) == 0) {
                *out_buf = malloc((size_t)sz + 1u);
                if (*out_buf) {
                    size_t n = fread(*out_buf, 1u, (size_t)sz, read_fp);
                    (*out_buf)[n] = '\0';
                }
            }
        }
        fclose(read_fp);
    }
    remove(path);
    return ok && *out_buf != NULL;
}

static yyjson_doc *find_reply_by_id(const char *output, uint64_t id) {
    const char *cursor = output;
    while (cursor && *cursor) {
        const char *nl = strchr(cursor, '\n');
        size_t len = nl ? (size_t)(nl - cursor) : strlen(cursor);
        if (len > 0) {
            yyjson_doc *doc = yyjson_read(cursor, len, 0);
            if (doc) {
                yyjson_val *root = yyjson_doc_get_root(doc);
                yyjson_val *id_val = yyjson_obj_get(root, "id");
                if (yyjson_is_uint(id_val) && yyjson_get_uint(id_val) == id)
                    return doc;
                yyjson_doc_free(doc);
            }
        }
        cursor = nl ? nl + 1 : NULL;
    }
    return NULL;
}

TEST(run_scheduler, prepared_root_keeps_original_branch_and_survives_rebase) {
    static const char *const script[] = {
        "{\"id\":1,\"op\":\"root\",\"prepare_frames\":257}",
        "{\"id\":2,\"op\":\"setup\",\"command\":\"step 3 0\"}",
        "{\"id\":3,\"op\":\"root\",\"prepare_frames\":64}",
        "{\"id\":4,\"op\":\"advance\",\"worker\":1,\"node\":1,\"commands\":[\"step 2 0\"]}",
        "{\"id\":5,\"op\":\"root\",\"node\":2}",
        "{\"id\":6,\"op\":\"probe\",\"node\":1,\"worker\":0,\"commands\":[\"step 1 0\"]}",
        "{\"id\":7,\"op\":\"release\",\"node\":1}",
        "{\"id\":8,\"op\":\"advance\",\"node\":2,\"worker\":0,\"commands\":[\"step 4 0\"]}",
        "{\"id\":9,\"op\":\"close\"}",
    };
    char *output = NULL;
    ASSERT_TRUE(run_script_and_capture(2u, 4u, script, sizeof(script) / sizeof(script[0]),
                                       "test_run_scheduler_prepare.jsonl", &output));
    const uint64_t frames[] = {0, 0, 3, 3, 5, 0, 4, 0, 9, 0};
    for (uint64_t id = 1; id <= 9; ++id) {
        yyjson_doc *reply = find_reply_by_id(output, id);
        ASSERT_NOT_NULL(reply);
        yyjson_val *root = yyjson_doc_get_root(reply);
        ASSERT_EQ(id != 1, yyjson_get_bool(yyjson_obj_get(root, "ok")));
        if (frames[id]) {
            yyjson_val *state = yyjson_obj_get(root, "state");
            ASSERT_EQ(frames[id], yyjson_get_uint(yyjson_obj_get(state, "frame")));
        }
        yyjson_doc_free(reply);
    }
    free(output);
}

TEST(run_scheduler, rebase_prunes_obsolete_ancestor_chain) {
    /* 2 workers, 6 advance/release/rebase cycles: only the current root stays live. */
    static const char *const script[] = {
        "{\"id\":1,\"op\":\"root\"}",
        "{\"id\":2,\"op\":\"advance\",\"node\":1,\"commands\":[\"step 2 0\"]}",
        "{\"id\":3,\"op\":\"release\",\"node\":1}",
        "{\"id\":4,\"op\":\"root\",\"node\":2}",
        "{\"id\":5,\"op\":\"advance\",\"node\":2,\"commands\":[\"step 2 0\"]}",
        "{\"id\":6,\"op\":\"release\",\"node\":2}",
        "{\"id\":7,\"op\":\"root\",\"node\":3}",
        "{\"id\":8,\"op\":\"advance\",\"node\":3,\"commands\":[\"step 2 0\"]}",
        "{\"id\":9,\"op\":\"release\",\"node\":3}",
        "{\"id\":10,\"op\":\"root\",\"node\":4}",
        "{\"id\":11,\"op\":\"advance\",\"node\":4,\"commands\":[\"step 2 0\"]}",
        "{\"id\":12,\"op\":\"release\",\"node\":4}",
        "{\"id\":13,\"op\":\"root\",\"node\":5}",
        "{\"id\":14,\"op\":\"advance\",\"node\":5,\"commands\":[\"step 2 0\"]}",
        "{\"id\":15,\"op\":\"release\",\"node\":5}",
        "{\"id\":16,\"op\":\"root\",\"node\":6}",
        "{\"id\":17,\"op\":\"advance\",\"node\":6,\"commands\":[\"step 2 0\"]}",
        "{\"id\":18,\"op\":\"release\",\"node\":6}",
        "{\"id\":19,\"op\":\"root\",\"node\":7}",
        "{\"id\":20,\"op\":\"stats\"}",
        "{\"id\":21,\"op\":\"close\"}",
    };

    char *output = NULL;
    ASSERT_TRUE(run_script_and_capture(2u, 4u, script, sizeof(script) / sizeof(script[0]),
                                       "test_run_scheduler_rebase_prune.jsonl", &output));

    for (uint64_t id = 1; id <= 21; ++id) {
        yyjson_doc *reply = find_reply_by_id(output, id);
        ASSERT_NOT_NULL(reply);
        yyjson_val *root = yyjson_doc_get_root(reply);
        ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(root, "ok")));
        if (id == 20) {
            yyjson_val *sim = yyjson_obj_get(root, "simulation");
            ASSERT_TRUE(yyjson_is_obj(yyjson_obj_get(sim, "replay")));
            ASSERT_TRUE(yyjson_is_uint(yyjson_obj_get(sim, "materialize_ns")));
            ASSERT_TRUE(yyjson_is_uint(yyjson_obj_get(sim, "capture_ns")));
            ASSERT_EQ(1u, yyjson_get_uint(yyjson_obj_get(root, "roots")));
            ASSERT_EQ(1u, yyjson_get_uint(yyjson_obj_get(root, "handles")));
            ASSERT_EQ(0u, yyjson_get_uint(yyjson_obj_get(root, "cached_nodes")));
            ASSERT_EQ(1u, yyjson_get_uint(yyjson_obj_get(root, "logical_nodes")));
        }
        yyjson_doc_free(reply);
    }
    free(output);
}

TEST(run_scheduler, retire_roots_preserves_live_intermediate_branch_then_prunes) {
    /* Build R0(1) -> A(2) -> B(3) -> R1(4). Release B(3), keep R0/A live across rebase(R1):
     * R0 must stay retained (roots == 2) so A can still execute on any worker, then releasing
     * R0 and A retires R0 and drops A together with dead intermediate node B. */
    static const char *const script[] = {
        "{\"id\":1,\"op\":\"root\"}",
        "{\"id\":2,\"op\":\"advance\",\"worker\":0,\"node\":1,\"commands\":[\"step 2 0\"]}",
        "{\"id\":3,\"op\":\"advance\",\"worker\":0,\"node\":2,\"commands\":[\"step 2 0\"]}",
        "{\"id\":4,\"op\":\"advance\",\"worker\":0,\"node\":3,\"commands\":[\"step 3 1\"]}",
        "{\"id\":5,\"op\":\"release\",\"node\":3}",
        "{\"id\":6,\"op\":\"root\",\"node\":4}",
        "{\"id\":7,\"op\":\"advance\",\"worker\":1,\"node\":2,\"commands\":[\"step 1 0\"]}",
        "{\"id\":8,\"op\":\"release\",\"node\":5}",
        "{\"id\":9,\"op\":\"release\",\"node\":1}",
        "{\"id\":10,\"op\":\"release\",\"node\":2}",
        "{\"id\":11,\"op\":\"stats\"}",
        "{\"id\":12,\"op\":\"close\"}",
    };

    char *output = NULL;
    ASSERT_TRUE(run_script_and_capture(2u, 4u, script, sizeof(script) / sizeof(script[0]),
                                       "test_run_scheduler_retire_roots.jsonl", &output));

    yyjson_doc *rebase_reply = find_reply_by_id(output, 6u);
    ASSERT_NOT_NULL(rebase_reply);
    yyjson_val *rebase_root = yyjson_doc_get_root(rebase_reply);
    ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(rebase_root, "ok")));
    ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(rebase_root, "rebased")));
    ASSERT_EQ(2u, yyjson_get_uint(yyjson_obj_get(rebase_root, "roots")));
    yyjson_doc_free(rebase_reply);

    yyjson_doc *branch_reply = find_reply_by_id(output, 7u);
    ASSERT_NOT_NULL(branch_reply);
    yyjson_val *branch_root = yyjson_doc_get_root(branch_reply);
    ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(branch_root, "ok")));
    ASSERT_EQ(3u, yyjson_get_uint(yyjson_obj_get(yyjson_obj_get(branch_root, "state"), "frame")));
    yyjson_doc_free(branch_reply);

    yyjson_doc *stats_reply = find_reply_by_id(output, 11u);
    ASSERT_NOT_NULL(stats_reply);
    yyjson_val *stats_root = yyjson_doc_get_root(stats_reply);
    ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(stats_root, "ok")));
    ASSERT_EQ(1u, yyjson_get_uint(yyjson_obj_get(stats_root, "roots")));
    ASSERT_EQ(1u, yyjson_get_uint(yyjson_obj_get(stats_root, "handles")));
    ASSERT_EQ(1u, yyjson_get_uint(yyjson_obj_get(stats_root, "logical_nodes")));
    yyjson_doc_free(stats_reply);

    free(output);
}

TEST(run_scheduler, bodies_false_omits_wire_bodies_while_keeping_replay_proof) {
    static const char *const script[] = {
        "{\"id\":1,\"op\":\"root\"}",
        "{\"id\":2,\"op\":\"advance\",\"worker\":0,\"node\":1,\"commands\":[\"step 2 0\"],\"bodies\":false}",
        "{\"id\":3,\"op\":\"submit_batch\",\"items\":[{\"action\":\"probe\",\"worker\":1,\"node\":2,\"commands\":[\"step 3 1\"],\"bodies\":false},{\"action\":\"advance\",\"worker\":1,\"node\":2,\"commands\":[\"step 1 0\"],\"bodies\":true}]}",
        "{\"id\":4,\"op\":\"wait_any\",\"jobs\":[1,2]}",
        "{\"id\":5,\"op\":\"advance\",\"node\":1,\"commands\":[\"step 1 0\"],\"bodies\":123}",
        "{\"id\":6,\"op\":\"close\"}",
    };

    char *output = NULL;
    ASSERT_TRUE(run_script_and_capture(2u, 4u, script, sizeof(script) / sizeof(script[0]),
                                       "test_run_scheduler_bodies_false.jsonl", &output));

    yyjson_doc *r2 = find_reply_by_id(output, 2u);
    ASSERT_NOT_NULL(r2);
    yyjson_val *r2_root = yyjson_doc_get_root(r2);
    ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(r2_root, "ok")));
    yyjson_val *r2_state = yyjson_obj_get(r2_root, "state");
    ASSERT_EQ(2u, yyjson_get_uint(yyjson_obj_get(r2_state, "frame")));
    ASSERT_NULL(yyjson_obj_get(r2_state, "bodies"));
    yyjson_doc_free(r2);

    yyjson_doc *r5 = find_reply_by_id(output, 5u);
    ASSERT_NOT_NULL(r5);
    yyjson_val *r5_root = yyjson_doc_get_root(r5);
    ASSERT_FALSE(yyjson_get_bool(yyjson_obj_get(r5_root, "ok")));
    ASSERT_STR_EQ("invalid_request", yyjson_get_str(yyjson_obj_get(r5_root, "error")));
    yyjson_doc_free(r5);

    free(output);
}

#ifdef NMO_COW_ENABLED
TEST(run_scheduler, distinguish_packet_import_from_deep_replay_in_backlog) {
    static const char *const script[] = {
        "{\"id\":1,\"op\":\"root\"}",
        "{\"id\":2,\"op\":\"advance\",\"worker\":1,\"node\":1,\"commands\":[\"step 2000 0\"]}",
        "{\"id\":3,\"op\":\"submit_batch\",\"items\":["
        "{\"action\":\"probe\",\"worker\":0,\"node\":2,\"commands\":[\"step 1 0\"]},"
        "{\"action\":\"probe\",\"worker\":1,\"node\":1,\"commands\":[\"step 300 0\"]},"
        "{\"action\":\"probe\",\"node\":1,\"commands\":[\"step 1 0\"]}]}",
        "{\"id\":4,\"op\":\"wait\",\"job\":1}",
        "{\"id\":5,\"op\":\"wait\",\"job\":2}",
        "{\"id\":6,\"op\":\"wait\",\"job\":3}",
        "{\"id\":7,\"op\":\"close\"}",
    };
    for (unsigned packets = 0; packets < 2; ++packets) {
        char *output = NULL;
        export_packets = packets != 0;
        bool ok = run_script_and_capture(2u, 4u, script, sizeof(script) / sizeof(script[0]),
                                         "test_run_scheduler_import.jsonl", &output);
        export_packets = false;
        ASSERT_TRUE(ok);
        yyjson_doc *batch = find_reply_by_id(output, 3);
        ASSERT_NOT_NULL(batch);
        yyjson_val *jobs = yyjson_obj_get(yyjson_doc_get_root(batch), "jobs");
        ASSERT_EQ(3u, yyjson_arr_size(jobs));
        yyjson_val *worker = yyjson_obj_get(yyjson_arr_get(jobs, 2), "worker");
        ASSERT_TRUE(yyjson_is_uint(worker));
        ASSERT_EQ(packets ? 0u : 1u, yyjson_get_uint(worker));
        yyjson_doc_free(batch);
        const unsigned frames[] = {2001, 300, 1};
        for (unsigned i = 0; i < 3; ++i) {
            yyjson_doc *doc = find_reply_by_id(output, 4u + i);
            ASSERT_NOT_NULL(doc);
            yyjson_val *root = yyjson_doc_get_root(doc);
            ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(root, "ok")));
            ASSERT_EQ(frames[i], yyjson_get_uint(yyjson_obj_get(yyjson_obj_get(root, "state"), "frame")));
            yyjson_doc_free(doc);
        }
        free(output);
    }
}

TEST(run_scheduler, return_to_an_older_branch_without_replay) {
    /* Branch A(2) becomes a root, then the search returns to B(3) beside it. Every
     * edge below B is published on worker 0 and continued on worker 1. */
    static const char *const start[] = {
        "{\"id\":1,\"op\":\"root\"}",
        "{\"id\":1,\"op\":\"root\",\"prepare_frames\":64}",
    };
    const char *script[] = {
        NULL,
        "{\"id\":2,\"op\":\"advance\",\"worker\":0,\"node\":1,\"commands\":[\"step 2 0\"]}",
        "{\"id\":3,\"op\":\"advance\",\"worker\":0,\"node\":1,\"commands\":[\"step 5 0\"]}",
        "{\"id\":4,\"op\":\"root\",\"node\":2}",
        "{\"id\":5,\"op\":\"root\",\"node\":3}",
        "{\"id\":6,\"op\":\"advance\",\"worker\":0,\"node\":3,\"commands\":[\"step 7 0\"]}",
        "{\"id\":7,\"op\":\"probe\",\"worker\":1,\"node\":4,\"commands\":[\"step 1 0\"]}",
        "{\"id\":8,\"op\":\"root\",\"node\":2}",
        "{\"id\":9,\"op\":\"probe\",\"worker\":1,\"node\":2,\"commands\":[\"step 1 0\"]}",
        "{\"id\":10,\"op\":\"root\",\"node\":4}",
        "{\"id\":11,\"op\":\"release\",\"node\":2}",
        "{\"id\":12,\"op\":\"root\",\"node\":4}",
        "{\"id\":13,\"op\":\"probe\",\"worker\":1,\"node\":4,\"commands\":[\"step 1 0\"]}",
        "{\"id\":14,\"op\":\"stats\"}",
        "{\"id\":15,\"op\":\"close\"}",
    };
    for (unsigned prepared = 0; prepared < 2; ++prepared) {
        script[0] = start[prepared];
        char *output = NULL;
        export_packets = true;
        bool ok = run_script_and_capture(2u, 4u, script, sizeof(script) / sizeof(script[0]),
                                         "test_run_scheduler_return.jsonl", &output);
        export_packets = false;
        ASSERT_TRUE(ok);
        const unsigned frames[] = {[7] = 13, [9] = 3, [13] = 13, [15] = 0};
        const unsigned roots[] = {[4] = 2, [5] = 2, [8] = 2, [10] = 2, [12] = 2, [14] = 2, [15] = 0};
        for (unsigned id = 1; id <= 15; ++id) {
            yyjson_doc *doc = find_reply_by_id(output, id);
            ASSERT_NOT_NULL(doc);
            yyjson_val *root = yyjson_doc_get_root(doc);
            ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(root, "ok")));
            if (frames[id])
                ASSERT_EQ(frames[id], yyjson_get_uint(yyjson_obj_get(yyjson_obj_get(root, "state"), "frame")));
            if (roots[id])
                ASSERT_EQ(roots[id], yyjson_get_uint(yyjson_obj_get(root, "roots")));
            /* B gets a root of its own only after the last use of A. */
            if (roots[id] && id != 14)
                ASSERT_EQ(id == 4 || id == 12, yyjson_get_bool(yyjson_obj_get(root, "rebased")));
            if (id == 14)
                ASSERT_EQ(0u, yyjson_get_uint(yyjson_obj_get(root, "replayed_frames")));
            yyjson_doc_free(doc);
        }
        free(output);
    }
}
#endif

TEST(run_scheduler, balance_resident_parents_without_serializing_one_parent) {
    static const char *const script[] = {
        "{\"id\":1,\"op\":\"root\"}",
        "{\"id\":2,\"op\":\"advance\",\"worker\":0,\"node\":1,\"commands\":[\"step 2 0\"]}",
        "{\"id\":3,\"op\":\"advance\",\"worker\":1,\"node\":1,\"commands\":[\"step 2 0\"]}",
        "{\"id\":4,\"op\":\"submit_batch\",\"items\":[{\"action\":\"probe\",\"node\":2,\"commands\":[\"step 300 0\"]},{\"action\":\"probe\",\"node\":2,\"commands\":[\"step 300 0\"]},{\"action\":\"probe\",\"node\":3,\"commands\":[\"step 300 0\"]},{\"action\":\"probe\",\"node\":3,\"commands\":[\"step 300 0\"]}]}",
        "{\"id\":5,\"op\":\"wait\",\"job\":1}",
        "{\"id\":6,\"op\":\"wait\",\"job\":2}",
        "{\"id\":7,\"op\":\"wait\",\"job\":3}",
        "{\"id\":8,\"op\":\"wait\",\"job\":4}",
        "{\"id\":9,\"op\":\"submit_batch\",\"items\":[{\"action\":\"probe\",\"node\":2,\"commands\":[\"step 300 0\"]},{\"action\":\"probe\",\"node\":2,\"commands\":[\"step 300 0\"]}]}",
        "{\"id\":10,\"op\":\"wait\",\"job\":5}",
        "{\"id\":11,\"op\":\"wait\",\"job\":6}",
        "{\"id\":12,\"op\":\"close\"}",
    };
    char *output = NULL;
    ASSERT_TRUE(run_script_and_capture(2u, 4u, script, sizeof(script) / sizeof(script[0]),
                                       "test_run_scheduler_residency.jsonl", &output));
    const unsigned expected[] = {0, 0, 1, 1, 0, 1};
    for (unsigned i = 0; i < 6; ++i) {
        unsigned batch_id = i < 4 ? 4 : 9;
        unsigned offset = i < 4 ? i : i - 4;
        yyjson_doc *batch = find_reply_by_id(output, batch_id);
        ASSERT_NOT_NULL(batch);
        yyjson_val *jobs = yyjson_obj_get(yyjson_doc_get_root(batch), "jobs");
        yyjson_val *planned = yyjson_arr_get(jobs, offset);
        ASSERT_NOT_NULL(planned);
        ASSERT_EQ(expected[i], yyjson_get_uint(yyjson_obj_get(planned, "worker")));
        yyjson_doc_free(batch);
        yyjson_doc *doc = find_reply_by_id(output, batch_id + offset + 1);
        ASSERT_NOT_NULL(doc);
        yyjson_val *result = yyjson_doc_get_root(doc);
        ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(result, "ok")));
        ASSERT_EQ(expected[i], yyjson_get_uint(yyjson_obj_get(result, "worker")));
        ASSERT_EQ(302u, yyjson_get_uint(yyjson_obj_get(yyjson_obj_get(result, "state"), "frame")));
        yyjson_doc_free(doc);
    }
    free(output);
}

TEST(run_scheduler, reserve_single_replica_before_placing_flexible_advances) {
    /* Both parents originate on lane 0. Only the first has a second
     * verified copy. A greedy assignment would replay the second parent. */
    static const char *const script[] = {
        "{\"id\":1,\"op\":\"root\"}",
        "{\"id\":2,\"op\":\"advance\",\"worker\":0,\"node\":1,\"commands\":[\"step 2 0\"]}",
        "{\"id\":3,\"op\":\"advance\",\"worker\":0,\"node\":1,\"commands\":[\"step 2 0\"]}",
        "{\"id\":4,\"op\":\"probe\",\"worker\":1,\"node\":2,\"commands\":[\"step 1 0\"]}",
        "{\"id\":5,\"op\":\"stats\"}",
        "{\"id\":6,\"op\":\"submit_batch\",\"items\":[{\"action\":\"advance\",\"node\":2,\"commands\":[\"step 300 0\"]},{\"action\":\"probe\",\"node\":2,\"commands\":[\"step 300 0\"]},{\"action\":\"advance\",\"node\":3,\"commands\":[\"step 300 0\"]},{\"action\":\"probe\",\"node\":3,\"commands\":[\"step 300 0\"]}]}",
        "{\"id\":7,\"op\":\"wait\",\"job\":1}",
        "{\"id\":8,\"op\":\"wait\",\"job\":2}",
        "{\"id\":9,\"op\":\"wait\",\"job\":3}",
        "{\"id\":10,\"op\":\"wait\",\"job\":4}",
        "{\"id\":11,\"op\":\"stats\"}",
        "{\"id\":12,\"op\":\"close\"}",
    };
    char *output = NULL;
    ASSERT_TRUE(run_script_and_capture(2u, 8u, script, sizeof(script) / sizeof(script[0]),
                                       "test_run_scheduler_replicas.jsonl", &output));
    yyjson_doc *before = find_reply_by_id(output, 5);
    yyjson_doc *after = find_reply_by_id(output, 11);
    ASSERT_NOT_NULL(before);
    ASSERT_NOT_NULL(after);
    uint64_t replayed = yyjson_get_uint(yyjson_obj_get(yyjson_doc_get_root(before), "replayed_frames"));
    ASSERT_EQ(2u, replayed);
    ASSERT_EQ(replayed, yyjson_get_uint(yyjson_obj_get(yyjson_doc_get_root(after), "replayed_frames")));
    yyjson_doc_free(before);
    yyjson_doc_free(after);
    for (unsigned i = 0; i < 4; ++i) {
        yyjson_doc *doc = find_reply_by_id(output, 7 + i);
        ASSERT_NOT_NULL(doc);
        yyjson_val *result = yyjson_doc_get_root(doc);
        ASSERT_TRUE(yyjson_get_bool(yyjson_obj_get(result, "ok")));
        ASSERT_EQ(i < 2 ? 1u : 0u, yyjson_get_uint(yyjson_obj_get(result, "worker")));
        ASSERT_EQ(302u, yyjson_get_uint(yyjson_obj_get(yyjson_obj_get(result, "state"), "frame")));
        yyjson_doc_free(doc);
    }
    free(output);
}

TEST_MAIN_BEGIN()
#ifdef NMO_COW_ENABLED
    REGISTER_TEST(run_scheduler, distinguish_packet_import_from_deep_replay_in_backlog);
    REGISTER_TEST(run_scheduler, return_to_an_older_branch_without_replay);
#endif
    REGISTER_TEST(run_scheduler, prepared_root_keeps_original_branch_and_survives_rebase);
    REGISTER_TEST(run_scheduler, reserve_single_replica_before_placing_flexible_advances);
    REGISTER_TEST(run_scheduler, balance_resident_parents_without_serializing_one_parent);
    REGISTER_TEST(run_scheduler, rebase_prunes_obsolete_ancestor_chain);
    REGISTER_TEST(run_scheduler, retire_roots_preserves_live_intermediate_branch_then_prunes);
    REGISTER_TEST(run_scheduler, bodies_false_omits_wire_bodies_while_keeping_replay_proof);
TEST_MAIN_END()
