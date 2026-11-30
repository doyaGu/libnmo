/* End-to-end subproject smoke test for the optional nmo::flow component:
 * verifies in-process compile/decompile/compare/format and (when NMO_BUILD_ENGINE
 * is enabled) inline vs registered runtime execution on nmo_engine_t. */
#include "test_framework.h"

#include "nmf/libnmo.h"
#include "nmf/library.h"
#include "nmf/runtime.h"
#include "document/nmo_document.h"
#include "document/nmo_document_edit.h"
#include "document/nmo_document_load.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_context.h"
#include "object/nmo_object_edit.h"
#include "object/nmo_object_repository.h"

#ifdef NMO_HAS_FLOW_ENGINE
#include "bb/nmo_bb_virtools.h"
#include "engine/nmo_engine_block.h"
#include "nmf/libnmo_engine.h"
#include "nmo_engine.h"
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *k_flow_source =
    "@[guid: guid\"4E4D4691-00000001\", version: 1]\n"
    "block StepCounter {\n"
    "    in Start; in Stop; in Tick; out Hit;\n"
    "    pin delta: int = 1;\n"
    "    setting goal: int = 3;\n"
    "    reg acc: int = 0;\n"
    "    lifecycle(start: Start, stop: Stop);\n"
    "    on tick(Tick) {\n"
    "        acc = acc + delta;\n"
    "        if acc >= goal { emit Hit; }\n"
    "    }\n"
    "}\n"
    "block Drivers {\n"
    "    in Go;\n"
    "    out S; out T;\n"
    "    node d_s: Sequencer; node d_t: Sequencer;\n"
    "    link Go -> d_s.in[1]; link d_s.out[1] -> S;\n"
    "    link Go -> d_t.in[1]; link d_t.out[1] -> T;\n"
    "}\n"
    "script FlowSmoke on none {\n"
    "    in Go;\n"
    "    node drv: Drivers;\n"
    "    node counter: StepCounter with { pin delta = 2; setting goal = 4; }\n"
    "    node sink: Nop;\n"
    "    link Go -> drv.in[\"Go\"];\n"
    "    link drv.out[\"S\"] -> counter.in[\"Start\"];\n"
    "    link drv.out[\"T\"] -> counter.in[\"Tick\"];\n"
    "    link counter.out[\"Hit\"] -> sink.in[0];\n"
    "}\n";

static int write_text_file(const char *path, const char *text)
{
    FILE *fp = fopen(path, "wb");
    if (!fp)
        return 0;
    size_t len = strlen(text);
    int ok = fwrite(text, 1, len, fp) == len;
    if (fclose(fp) != 0)
        ok = 0;
    return ok;
}

static nmo_context_t *create_flow_context(void)
{
    nmo_context_desc_t desc = {0};
    desc.data_dir = NMO_TEST_DATA_DIR;
    return nmo_context_create(&desc);
}

static nmf_library_path_t *create_flow_libraries(void)
{
    const char *dirs[1] = {NMO_FLOW_LIBRARY_DIR};
    nmf_library_path_t *path = NULL;
    nmf_diagnostic_t diag = {0};
    nmf_status_t st = nmf_library_path_create(dirs, 1, &path, &diag);
    nmf_diagnostic_release(&diag);
    if (st != NMF_OK)
        return NULL;
    return path;
}

TEST(flow, compile_decompile_compare_and_format)
{
    nmo_context_t *ctx = create_flow_context();
    ASSERT_NOT_NULL(ctx);
    nmf_library_path_t *lib_path = create_flow_libraries();
    ASSERT_NOT_NULL(lib_path);
    const nmf_libraries_t *libs = nmf_library_path_libraries(lib_path);

    const char *src_path = NMO_TEST_SCRATCH_FILE("flow_smoke.nmf");
    const char *out_a = NMO_TEST_SCRATCH_FILE("flow_smoke_a.nms");
    const char *out_b = NMO_TEST_SCRATCH_FILE("flow_smoke_b.nms");
    ASSERT_TRUE(write_text_file(src_path, k_flow_source));

    nmf_compile_options_t opts = {.libraries = libs};
    nmf_report_t report = {0};
    ASSERT_EQ(NMO_OK, nmf_libnmo_compile_new(ctx, src_path, out_a, &opts, &report));
    ASSERT_TRUE(report.standalone);
    ASSERT_TRUE(report.artifact_written);
    nmf_report_release(&report);

    ASSERT_EQ(NMO_OK, nmf_libnmo_compile_new(ctx, src_path, out_b, &opts, &report));
    nmf_report_release(&report);

    ASSERT_EQ(NMO_OK, nmf_libnmo_compare_files(ctx, out_a, out_b, libs, &report));
    ASSERT_EQ((size_t)0, report.differences);
    nmf_report_release(&report);

    char *decompiled = NULL;
    size_t decompiled_size = 0;
    nmf_decompile_options_t dec_opts = {.libraries = libs, .inline_raw = true};
    ASSERT_EQ(NMO_OK, nmf_libnmo_decompile_path(ctx, out_a, NULL, &dec_opts, &decompiled,
                                                &decompiled_size, &report));
    ASSERT_NOT_NULL(decompiled);
    ASSERT_TRUE(decompiled_size > 0);
    nmf_report_release(&report);

    char *formatted = NULL;
    size_t formatted_size = 0;
    ASSERT_EQ(NMO_OK,
              nmf_libnmo_format(decompiled, decompiled_size, &formatted, &formatted_size, &report));
    ASSERT_NOT_NULL(formatted);
    ASSERT_TRUE(formatted_size > 0);
    nmf_free(formatted);
    nmf_free(decompiled);
    nmf_report_release(&report);

    nmf_library_path_destroy(lib_path);
    nmo_context_release(ctx);
}

#ifdef NMO_HAS_FLOW_ENGINE
static const nmo_guid_t k_sequencer_guid = {0x42530844u, 0x257b6053u};

typedef struct flow_run {
    nmo_object_id_t drive_start;
    nmo_object_id_t drive_tick;
    nmo_object_id_t sink;
    uint32_t pulses;
    unsigned hits;
} flow_run_t;

static int flow_drive_fn(nmo_engine_block_t *block)
{
    flow_run_t *run = nmo_engine_block_user_data(block);
    nmo_object_id_t id = nmo_engine_block_id(block);
    nmo_engine_block_activate_input(block, 0, false);
    nmo_engine_block_activate_input(block, 1, false);
    if ((id == run->drive_start && (run->pulses & 1u)) ||
        (id == run->drive_tick && (run->pulses & 2u))) {
        nmo_engine_block_activate_output(block, 1, true);
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

static void flow_trace_fn(const nmo_engine_event_t *event, void *user)
{
    flow_run_t *run = user;
    if (event->kind == NMO_ENGINE_EVENT_EXECUTE && event->behavior_id == run->sink)
        run->hits++;
}

static nmo_object_id_t find_obj(const nmo_object_repository_t *repo, nmo_class_id_t cid,
                                const char *name)
{
    size_t count = nmo_object_repository_get_count(repo);
    for (size_t i = 0; i < count; ++i) {
        const nmo_object_t *obj = nmo_object_repository_get_by_index(repo, i);
        if (obj && obj->class_id == cid && obj->name && strcmp(obj->name, name) == 0)
            return obj->id;
    }
    return 0;
}

static void run_script_mode(nmo_context_t *ctx, const char *nms_path,
                            const nmf_runtime_library_t *rt_lib, bool registered,
                            unsigned *out_hits)
{
    *out_hits = 0;
    nmo_document_t *doc = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, nms_path, NULL, NULL, &doc));
    const nmo_object_repository_t *repo = nmo_document_get_repository(doc);
    nmo_object_id_t script = find_obj(repo, NMO_CID_BEHAVIOR, "FlowSmoke");
    ASSERT_NE(0u, script);

    flow_run_t run = {
        .drive_start = find_obj(repo, NMO_CID_BEHAVIOR, "d_s"),
        .drive_tick = find_obj(repo, NMO_CID_BEHAVIOR, "d_t"),
        .sink = find_obj(repo, NMO_CID_BEHAVIOR, "sink"),
    };
    ASSERT_NE(0u, run.drive_start);
    ASSERT_NE(0u, run.drive_tick);
    ASSERT_NE(0u, run.sink);

    nmo_document_edit_t *edit = NULL;
    nmo_object_id_t owner = 0;
    nmo_object_create_desc_t owner_desc = {.class_id = NMO_CID_BEOBJECT, .name = "FlowOwner"};
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(doc, "bind", &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(edit, &owner_desc, &owner));
    ASSERT_EQ(NMO_OK, nmo_object_edit_bind_script(edit, owner, script));
    ASSERT_EQ(NMO_OK, nmo_document_edit_commit(edit));

    nmo_engine_t *engine = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_create(doc, NULL, &engine));
    ASSERT_EQ(NMO_OK, nmo_bb_virtools_register(engine));
    nmo_engine_block_desc_t driver = {
        .guid = k_sequencer_guid,
        .name = "Sequencer",
        .function = flow_drive_fn,
        .user_data = &run,
    };
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(engine, &driver));

    nmf_libnmo_runtime_t *binder = NULL;
    if (registered) {
        ASSERT_EQ(NMO_OK, nmf_libnmo_runtime_create(rt_lib, &binder));
        ASSERT_EQ(NMO_OK, nmf_libnmo_runtime_bind(binder, engine));
    }

    nmo_engine_set_trace(engine, flow_trace_fn, &run);
    ASSERT_EQ(NMO_OK, nmo_engine_start(engine, NMO_ENGINE_START_ALL));

    /* Frame 1: Start + Tick (acc: 0 -> 2, below goal=4, 0 hits). */
    run.pulses = 1u | 2u;
    ASSERT_EQ(NMO_OK, nmo_engine_step(engine, 16.0f));
    ASSERT_EQ(0u, run.hits);

    /* Frame 2: Tick (acc: 2 -> 4 >= goal=4, 1 hit). */
    run.pulses = 2u;
    ASSERT_EQ(NMO_OK, nmo_engine_step(engine, 16.0f));
    ASSERT_EQ(1u, run.hits);

    /* Frame 3: Tick (acc: 4 -> 6 >= goal=4, 2 hits). */
    run.pulses = 2u;
    ASSERT_EQ(NMO_OK, nmo_engine_step(engine, 16.0f));
    ASSERT_EQ(2u, run.hits);

    nmo_engine_destroy(engine);
    nmf_libnmo_runtime_destroy(binder);
    nmo_document_release(doc);
    *out_hits = run.hits;
}

TEST(flow, engine_inline_and_registered_match)
{
    nmo_context_t *ctx = create_flow_context();
    ASSERT_NOT_NULL(ctx);
    nmf_library_path_t *lib_path = create_flow_libraries();
    ASSERT_NOT_NULL(lib_path);
    const nmf_libraries_t *libs = nmf_library_path_libraries(lib_path);

    const char *src_path = NMO_TEST_SCRATCH_FILE("flow_dual.nmf");
    const char *inline_path = NMO_TEST_SCRATCH_FILE("flow_dual_inline.nms");
    const char *reg_path = NMO_TEST_SCRATCH_FILE("flow_dual_reg.nms");
    ASSERT_TRUE(write_text_file(src_path, k_flow_source));

    nmf_source_t mem = {"flow_dual.nmf", k_flow_source, strlen(k_flow_source)};
    nmf_runtime_library_t *rt_lib = NULL;
    nmf_diagnostic_t diag = {0};
    ASSERT_EQ(NMF_OK, nmf_runtime_compile(&mem, 1, libs, &rt_lib, &diag));
    nmf_diagnostic_release(&diag);
    ASSERT_NOT_NULL(rt_lib);
    ASSERT_EQ(NMO_OK, nmf_libnmo_register_runtime_library(ctx, rt_lib));

    nmf_report_t report = {0};
    nmf_compile_options_t inline_opts = {.libraries = libs, .registered = false};
    ASSERT_EQ(NMO_OK, nmf_libnmo_compile_new(ctx, src_path, inline_path, &inline_opts, &report));
    nmf_report_release(&report);

    nmf_compile_options_t reg_opts = {.libraries = libs, .registered = true};
    ASSERT_EQ(NMO_OK, nmf_libnmo_compile_new(ctx, src_path, reg_path, &reg_opts, &report));
    nmf_report_release(&report);

    unsigned inline_hits = 0, reg_hits = 0;
    run_script_mode(ctx, inline_path, rt_lib, false, &inline_hits);
    run_script_mode(ctx, reg_path, rt_lib, true, &reg_hits);
    ASSERT_EQ(2u, inline_hits);
    ASSERT_EQ(inline_hits, reg_hits);

    nmf_libnmo_unregister_runtime_library(ctx, rt_lib);
    nmf_runtime_library_destroy(rt_lib);
    nmf_library_path_destroy(lib_path);
    nmo_context_release(ctx);
}
#endif

TEST_MAIN_BEGIN()
    REGISTER_TEST(flow, compile_decompile_compare_and_format);
#ifdef NMO_HAS_FLOW_ENGINE
    REGISTER_TEST(flow, engine_inline_and_registered_match);
#endif
TEST_MAIN_END()
