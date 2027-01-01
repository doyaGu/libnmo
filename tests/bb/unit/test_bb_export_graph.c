/**
 * @file test_engine_export_graph.c
 * @brief M3 round-trip, execution parity, InterfaceChunk, dynamic-filtering,
 *        and read-only tests for live engine behavior graph export.
 */

#include "bb_fixture.h"

#include "document/nmo_document_load.h"
#include "document/nmo_document_objects.h"
#include "document/nmo_document_save.h"
#include "engine/nmo_engine_export.h"
#include "engine/sdk/nmo_engine_block.h"
#include "engine/sdk/nmo_engine_object.h"
#include "format/nmo_interface_chunk.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/builtin/nmo_behaviorio_schemas.h"
#include "object/builtin/nmo_behaviorlink_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameterin_schemas.h"
#include "object/builtin/nmo_parameterlocal_schemas.h"
#include "object/builtin/nmo_parameteroperation_schemas.h"
#include "object/builtin/nmo_parameterout_schemas.h"
#include "type/nmo_operations.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_type_guids.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define GRAPH_GUID_NOP NMO_GUID(0x302561c4u, 0x0d282980u)
#define GRAPH_GUID_IDENTITY NMO_GUID(0x15151652u, 0xaeefffd5u)

static void export_save_and_reload_ex(
    nmo_engine_t *engine,
    nmo_context_t *ctx,
    const nmo_engine_export_options_t *opts,
    const char *filename,
    nmo_document_t **out_mem,
    nmo_document_t **out_file,
    nmo_engine_export_stats_t *out_stats)
{
    nmo_engine_export_stats_t mem_stats = {0};
    ASSERT_EQ(NMO_OK, nmo_engine_export_document(engine, opts, out_mem, &mem_stats));
    ASSERT_NOT_NULL(*out_mem);

    char path[512];
    int len = snprintf(path, sizeof(path), "%s/%s", NMO_TEST_SCRATCH_DIR, filename);
    ASSERT_TRUE(len > 0 && (size_t)len < sizeof(path));
    remove(path);

    nmo_engine_export_stats_t save_stats = {0};
    ASSERT_EQ(NMO_OK, nmo_engine_save_file(engine, path, opts, NULL, &save_stats));
    ASSERT_EQ(mem_stats.exported_objects, save_stats.exported_objects);
    ASSERT_EQ(mem_stats.unremappable_raw_chunks, save_stats.unremappable_raw_chunks);

    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, path, NULL, out_file));
    ASSERT_NOT_NULL(*out_file);
    ASSERT_EQ(mem_stats.exported_objects, nmo_document_object_count(*out_file));
    remove(path);

    if (out_stats != NULL) {
        *out_stats = save_stats;
    }
}

static nmo_object_t *find_obj(nmo_document_t *doc, const char *name, nmo_class_id_t class_id)
{
    nmo_object_repository_t *repo = nmo_document_internal_repository(doc);
    size_t count = nmo_object_repository_get_count(repo);
    for (size_t i = 0u; i < count; ++i) {
        nmo_object_t *obj = nmo_object_repository_get_by_index(repo, i);
        if (obj != NULL && obj->class_id == class_id &&
            obj->name != NULL && strcmp(obj->name, name) == 0) {
            return obj;
        }
    }
    return NULL;
}

static nmo_interface_data_t *build_sample_interface_data(
    nmo_arena_t *arena,
    nmo_object_id_t script_id,
    nmo_object_id_t sub_id,
    float h_pos,
    float v_pos,
    const char *comment_text)
{
    nmo_interface_data_t *idata = (nmo_interface_data_t *)nmo_arena_alloc(
        arena, sizeof(*idata), _Alignof(nmo_interface_data_t));
    if (idata == NULL) {
        return NULL;
    }
    memset(idata, 0, sizeof(*idata));
    idata->version = 0x16u;
    idata->format_flags = NMO_INTERFACE_FORMAT_SECTIONED;
    idata->script.behavior_id = script_id;
    idata->script.body.has_body = true;
    if (comment_text != NULL) {
        idata->script.body.has_comments_section = true;
        idata->script.body.comment_count = 1u;
        idata->script.body.comments = (nmo_interface_comment_t *)nmo_arena_alloc(
            arena, sizeof(nmo_interface_comment_t), _Alignof(nmo_interface_comment_t));
        if (idata->script.body.comments == NULL) {
            return NULL;
        }
        memset(idata->script.body.comments, 0, sizeof(nmo_interface_comment_t));
        idata->script.body.comments[0].left = 10.0f;
        idata->script.body.comments[0].top = 20.0f;
        idata->script.body.comments[0].right = 110.0f;
        idata->script.body.comments[0].bottom = 60.0f;
        idata->script.body.comments[0].text = comment_text;
    }
    idata->sub_count = 1u;
    idata->subs = (nmo_interface_behavior_t *)nmo_arena_alloc(
        arena, sizeof(nmo_interface_behavior_t), _Alignof(nmo_interface_behavior_t));
    if (idata->subs == NULL) {
        return NULL;
    }
    memset(idata->subs, 0, sizeof(nmo_interface_behavior_t));
    idata->subs[0].behavior_id = sub_id;
    idata->subs[0].flags = NMO_INTERFACE_FLAG_HEADER_ONLY;
    idata->subs[0].depth = 1u;
    idata->subs[0].h_pos = h_pos;
    idata->subs[0].v_pos = v_pos;
    return idata;
}

TEST(engine_export_graph, copied_graph_and_deleted_subbehavior_roundtrip)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t id_block = fixture_block(&f, GRAPH_GUID_IDENTITY, "CopyIdentity");
    nmo_object_id_t doom_block = fixture_block(&f, GRAPH_GUID_NOP, "DoomedNop");
    ASSERT_TRUE(id_block != 0u && doom_block != 0u);
    fixture_input_int(&f, BLOCK_PIN(&f, id_block, 0u), 101);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, id_block, 0u), 0u);
    fixture_link(&f, BLOCK_OUT(&f, id_block, 0u), BLOCK_IN(&f, doom_block, 0u), 0u);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));

    /* Copy Owner (brings a full copy of its script and sub-blocks). */
    nmo_object_id_t copy_owner = 0u;
    ASSERT_EQ(NMO_OK, nmo_engine_copy_objects(f.engine, &f.owner_id, 1, true, &copy_owner));
    ASSERT_TRUE(copy_owner != 0u);
    ASSERT_EQ(NMO_OK, eng_set_object_name(f.engine, copy_owner, "OwnerCopy"));

    nmo_object_id_t copy_script = nmo_engine_object_script(f.engine, copy_owner, 0u);
    ASSERT_TRUE(copy_script != 0u && copy_script != f.script_id);
    ASSERT_EQ(NMO_OK, eng_set_object_name(f.engine, copy_script, "CopiedScript"));

    /* Find copied Identity block, mutate input value and append a dynamic output. */
    int32_t copy_script_idx = eng_map_get(&f.engine->node_map, copy_script);
    ASSERT_TRUE(copy_script_idx >= 0);
    const eng_node_t *cs_node = &NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[copy_script_idx];
    nmo_object_id_t copy_id_block = 0u;
    for (uint32_t i = 0u; i < cs_node->child_count; ++i) {
        int32_t cidx = *eng_index(f.engine, cs_node->first_child + i);
        nmo_object_id_t cid = NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[cidx].id;
        const char *cname = nmo_engine_object_name(f.engine, cid);
        if (cname != NULL && strcmp(cname, "CopyIdentity") == 0) {
            copy_id_block = cid;
            break;
        }
    }
    ASSERT_TRUE(copy_id_block != 0u);
    ASSERT_EQ(NMO_OK, eng_set_object_name(f.engine, copy_id_block, "CopiedIdentity"));

    int32_t copy_id_idx = eng_map_get(&f.engine->node_map, copy_id_block);
    nmo_engine_block_t copy_blk = {.engine = f.engine, .node = copy_id_idx};
    ASSERT_TRUE(nmo_engine_block_append_output(&copy_blk, "CopiedDynOut"));

    int32_t copy_pin0_idx = *eng_index(
        f.engine, NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[copy_id_idx].first_pin);
    int32_t copy_src_idx =
        NMO_ARRAY_DATA(eng_param_t, &f.engine->params)[copy_pin0_idx].source;
    ASSERT_TRUE(copy_src_idx >= 0);
    int32_t v202 = 202;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(
                          f.engine,
                          NMO_ARRAY_DATA(eng_param_t, &f.engine->params)[copy_src_idx].id,
                          &v202, sizeof(v202)));

    ASSERT_EQ(NMO_OK, eng_destroy_objects(f.engine, &doom_block, 1, NULL));
    ASSERT_TRUE(eng_destroyed(f.engine, doom_block));

    nmo_document_t *mem_doc = NULL;
    nmo_document_t *reloaded = NULL;
    export_save_and_reload_ex(
        f.engine, f.ctx, NULL, "test_engine_export_graph_copy.nmo",
        &mem_doc, &reloaded, NULL);

    nmo_object_t *rel_orig_script = find_obj(reloaded, "Script", NMO_CID_BEHAVIOR);
    ASSERT_NOT_NULL(rel_orig_script);
    const nmo_behavior_state_t *rel_orig_st =
        (const nmo_behavior_state_t *)nmo_object_get_state(rel_orig_script);
    ASSERT_EQ(1u, rel_orig_st->sub_behaviors.count);

    nmo_object_t *rel_copy_script = find_obj(reloaded, "CopiedScript", NMO_CID_BEHAVIOR);
    ASSERT_NOT_NULL(rel_copy_script);
    const nmo_behavior_state_t *rel_copy_st =
        (const nmo_behavior_state_t *)nmo_object_get_state(rel_copy_script);
    ASSERT_EQ(2u, rel_copy_st->sub_behaviors.count);

    nmo_object_t *rel_copy_id = find_obj(reloaded, "CopiedIdentity", NMO_CID_BEHAVIOR);
    ASSERT_NOT_NULL(rel_copy_id);
    const nmo_behavior_state_t *rel_copy_id_st =
        (const nmo_behavior_state_t *)nmo_object_get_state(rel_copy_id);
    ASSERT_EQ(2u, rel_copy_id_st->outputs.count);

    /* Execute reloaded engine and verify independent outputs (101 vs 202). */
    nmo_engine_t *re_eng = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_create(reloaded, NULL, &re_eng));
    ASSERT_EQ(NMO_OK, nmo_bb_virtools_register(re_eng));
    ASSERT_EQ(NMO_OK, nmo_engine_start(re_eng, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(re_eng, 16.0f));

    nmo_object_t *rel_orig_id = find_obj(reloaded, "CopyIdentity", NMO_CID_BEHAVIOR);
    ASSERT_NOT_NULL(rel_orig_id);
    int32_t re_orig_idx = eng_map_get(&re_eng->node_map, rel_orig_id->id);
    int32_t re_copy_idx = eng_map_get(&re_eng->node_map, rel_copy_id->id);
    ASSERT_TRUE(re_orig_idx >= 0 && re_copy_idx >= 0);

    nmo_engine_block_t re_orig_blk = {.engine = re_eng, .node = re_orig_idx};
    nmo_engine_block_t re_copy_blk = {.engine = re_eng, .node = re_copy_idx};
    int32_t out_orig = 0;
    int32_t out_copy = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_block_get_output_value(
                          &re_orig_blk, 0, &out_orig, sizeof(out_orig)));
    ASSERT_EQ(NMO_OK, nmo_engine_block_get_output_value(
                          &re_copy_blk, 0, &out_copy, sizeof(out_copy)));
    ASSERT_EQ(101, out_orig);
    ASSERT_EQ(202, out_copy);

    nmo_engine_destroy(re_eng);
    nmo_document_release(reloaded);
    nmo_document_release(mem_doc);
    fixture_end(&f);
}

TEST(engine_export_graph, interface_chunk_reconciliation_and_readonly_immutability)
{
    /* Phase 1: build and save a genuine .nmo document containing two scripts with real
       InterfaceChunks, then reload via nmo_document_load_file (leaving interface_data == NULL
       and interface_chunk != NULL with file_context, matching real Virtools files). */
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t doomed_entity = fixture_create(&f, NMO_CID_3DENTITY, "DoomedSpacer");
    ASSERT_TRUE(doomed_entity != 0u);

    nmo_object_id_t real_script_in = 0u;
    f.script_id = fixture_add_script(&f, "RealChunkScript", &real_script_in);
    f.script_in = real_script_in;
    nmo_object_id_t raw_script_in = 0u;
    nmo_object_id_t raw_script_id =
        fixture_add_script(&f, "RawDataScript", &raw_script_in);
    ASSERT_TRUE(f.script_id != 0u && raw_script_id != 0u);

    fixture_begin_edit(&f);
    nmo_object_id_t nop_real = fixture_block(&f, GRAPH_GUID_NOP, "RealIfaceNop");
    ASSERT_TRUE(nop_real != 0u);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, nop_real, 0u), 0u);

    nmo_object_id_t nop_raw =
        fixture_block_in(&f, raw_script_id, GRAPH_GUID_NOP, "RawIfaceNop");
    ASSERT_TRUE(nop_raw != 0u);
    fixture_link_in(&f, raw_script_id, raw_script_in, BLOCK_IN(&f, nop_raw, 0u), 0u);
    ASSERT_EQ(NMO_OK, nmo_script_edit_commit(f.tx));
    f.tx = NULL;

    nmo_arena_t *src_arena = nmo_document_internal_arena(f.document);
    nmo_behavior_state_t *real_beh = (nmo_behavior_state_t *)fixture_state(&f, f.script_id);
    nmo_behavior_state_t *raw_beh = (nmo_behavior_state_t *)fixture_state(&f, raw_script_id);
    real_beh->has_interface = true;
    real_beh->interface_data = build_sample_interface_data(
        src_arena, f.script_id, nop_real, 240.0f, 160.0f, "RealChunkComment");
    real_beh->interface_ids_are_runtime = true;
    ASSERT_NOT_NULL(real_beh->interface_data);

    raw_beh->has_interface = true;
    raw_beh->interface_data = build_sample_interface_data(
        src_arena, raw_script_id, nop_raw, 120.0f, 80.0f, "RawDataComment");
    raw_beh->interface_ids_are_runtime = true;
    ASSERT_NOT_NULL(raw_beh->interface_data);

    const char *seed_path = NMO_TEST_SCRATCH_FILE("test_engine_export_graph_iface_seed.nmo");
    remove(seed_path);
    ASSERT_EQ(NMO_OK, nmo_document_save_file(f.document, seed_path, NULL));

    nmo_document_t *loaded_seed = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_load_file(f.ctx, seed_path, NULL, &loaded_seed));
    remove(seed_path);
    ASSERT_NOT_NULL(loaded_seed);

    /* Confirm loaded_seed has unparsed interface_chunk != NULL and interface_data == NULL. */
    nmo_object_t *seed_doomed = find_obj(loaded_seed, "DoomedSpacer", NMO_CID_3DENTITY);
    nmo_object_t *seed_real = find_obj(loaded_seed, "RealChunkScript", NMO_CID_BEHAVIOR);
    nmo_object_t *seed_raw = find_obj(loaded_seed, "RawDataScript", NMO_CID_BEHAVIOR);
    nmo_object_t *seed_nop_raw = find_obj(loaded_seed, "RawIfaceNop", NMO_CID_BEHAVIOR);
    ASSERT_TRUE(seed_doomed != NULL && seed_real != NULL &&
                seed_raw != NULL && seed_nop_raw != NULL);

    const nmo_behavior_state_t *seed_real_beh =
        (const nmo_behavior_state_t *)nmo_object_get_state(seed_real);
    ASSERT_TRUE(seed_real_beh->has_interface);
    ASSERT_NULL(seed_real_beh->interface_data);
    ASSERT_NOT_NULL(seed_real_beh->interface_chunk);

    /* Give RawDataScript a pre-parsed raw-file-ID interface_data to cover that path too. */
    nmo_behavior_state_t *seed_raw_beh =
        (nmo_behavior_state_t *)nmo_object_get_state(seed_raw);
    seed_raw_beh->interface_data = build_sample_interface_data(
        nmo_document_internal_arena(loaded_seed),
        seed_raw->file_id, seed_nop_raw->file_id, 120.0f, 80.0f, "RawDataComment");
    seed_raw_beh->interface_ids_are_runtime = false;

    /* Create engine with checkpoint region if available, delete DoomedSpacer to force shift. */
    nmo_engine_t *eng = NULL;
#ifdef NMO_HAS_CHECKPOINTS
    ASSERT_EQ(NMO_OK, nmo_engine_create_with_region(
                          loaded_seed, NULL, 8u * 1024u * 1024u, &eng));
#else
    ASSERT_EQ(NMO_OK, nmo_engine_create(loaded_seed, NULL, &eng));
#endif
    ASSERT_EQ(NMO_OK, nmo_bb_virtools_register(eng));
    ASSERT_EQ(NMO_OK, nmo_bb_physics_register(eng));
    ASSERT_EQ(NMO_OK, nmo_engine_start(eng, NMO_ENGINE_START_NONE));
    ASSERT_EQ(NMO_OK, eng_destroy_objects(eng, &seed_doomed->id, 1, NULL));

#ifdef NMO_HAS_CHECKPOINTS
    engine_fixture_t ck_holder;
    memset(&ck_holder, 0, sizeof(ck_holder));
    ck_holder.engine = eng;
    fixture_attach_stub_checkpoint_provider(&ck_holder);
    nmo_engine_checkpoint_t *before = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(eng, 0u, &before));
    ASSERT_NOT_NULL(before);
#endif

    /* Default export (NO ALLOW_OPAQUE_CHUNK_SHIFT) MUST succeed and preserve BOTH layouts! */
    nmo_document_t *mem_doc = NULL;
    nmo_document_t *reloaded = NULL;
    nmo_engine_export_stats_t exp_stats = {0};
    export_save_and_reload_ex(
        eng, f.ctx, NULL, "test_engine_export_graph_iface.nmo",
        &mem_doc, &reloaded, &exp_stats);
    ASSERT_EQ(0u, exp_stats.unremappable_raw_chunks);

#ifdef NMO_HAS_CHECKPOINTS
    ASSERT_TRUE(nmo_engine_checkpoint_matches(eng, before));
    nmo_engine_checkpoint_destroy(before);
#endif

    nmo_behavior_interface_parse_stats_t parse_stats = {0};
    ASSERT_EQ(NMO_OK, nmo_behavior_parse_all_interfaces_ex(
                          nmo_document_internal_repository(reloaded), NULL, &parse_stats));
    ASSERT_EQ(2u, parse_stats.parsed_count);
    ASSERT_EQ(0u, parse_stats.failed_count);

    nmo_object_t *rel_real = find_obj(reloaded, "RealChunkScript", NMO_CID_BEHAVIOR);
    nmo_object_t *rel_nop_real = find_obj(reloaded, "RealIfaceNop", NMO_CID_BEHAVIOR);
    nmo_object_t *rel_raw = find_obj(reloaded, "RawDataScript", NMO_CID_BEHAVIOR);
    nmo_object_t *rel_nop_raw = find_obj(reloaded, "RawIfaceNop", NMO_CID_BEHAVIOR);
    ASSERT_TRUE(rel_real != NULL && rel_nop_real != NULL &&
                rel_raw != NULL && rel_nop_raw != NULL);
    ASSERT_TRUE(rel_real->id != seed_real->id); /* IDs actually shifted */

    const nmo_behavior_state_t *rel_real_beh =
        (const nmo_behavior_state_t *)nmo_object_get_state(rel_real);
    ASSERT_NOT_NULL(rel_real_beh->interface_data);
    ASSERT_EQ(rel_real->id, rel_real_beh->interface_data->script.behavior_id);
    ASSERT_EQ(1u, rel_real_beh->interface_data->sub_count);
    ASSERT_EQ(rel_nop_real->id, rel_real_beh->interface_data->subs[0].behavior_id);
    ASSERT_FLOAT_EQ(240.0f, rel_real_beh->interface_data->subs[0].h_pos, 1e-4f);
    ASSERT_EQ(1u, rel_real_beh->interface_data->script.body.comment_count);
    ASSERT_STR_EQ("RealChunkComment",
                  rel_real_beh->interface_data->script.body.comments[0].text);

    const nmo_behavior_state_t *rel_raw_beh =
        (const nmo_behavior_state_t *)nmo_object_get_state(rel_raw);
    ASSERT_NOT_NULL(rel_raw_beh->interface_data);
    ASSERT_EQ(rel_raw->id, rel_raw_beh->interface_data->script.behavior_id);
    ASSERT_EQ(1u, rel_raw_beh->interface_data->sub_count);
    ASSERT_EQ(rel_nop_raw->id, rel_raw_beh->interface_data->subs[0].behavior_id);
    ASSERT_FLOAT_EQ(120.0f, rel_raw_beh->interface_data->subs[0].h_pos, 1e-4f);

    nmo_document_release(reloaded);
    nmo_document_release(mem_doc);
    nmo_engine_destroy(eng);
    nmo_document_release(loaded_seed);
    fixture_end(&f);

    /* Phase 2: truly unparseable opaque shifted interface_chunk MUST fail with
       NMO_ERR_VALIDATION_FAILED unless ALLOW_OPAQUE_CHUNK_SHIFT is set, and report stats. */
    engine_fixture_t f2;
    fixture_begin_document(&f2);
#ifdef NMO_HAS_CHECKPOINTS
    f2.region_capacity = 4u * 1024u * 1024u;
#endif
    nmo_object_id_t spacer2 = fixture_create(&f2, NMO_CID_3DENTITY, "OpaqueSpacer");
    f2.script_id = fixture_add_script(&f2, "OpaqueScript", &f2.script_in);
    ASSERT_TRUE(spacer2 != 0u && f2.script_id != 0u);

    nmo_behavior_state_t *op_beh = (nmo_behavior_state_t *)fixture_state(&f2, f2.script_id);
    nmo_chunk_t *bad_chunk = nmo_chunk_create(nmo_document_internal_arena(f2.document));
    ASSERT_NOT_NULL(bad_chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(bad_chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(bad_chunk, 0x12345678u));
    nmo_chunk_close(bad_chunk);
    op_beh->has_interface = true;
    op_beh->interface_chunk = bad_chunk;
    op_beh->interface_data = NULL;
    op_beh->interface_ids_are_runtime = false;

    fixture_begin_edit(&f2);
    fixture_commit(&f2, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f2.engine, NMO_ENGINE_START_NONE));
    ASSERT_EQ(NMO_OK, eng_destroy_objects(f2.engine, &spacer2, 1, NULL));

    nmo_document_t *rejected_doc = NULL;
    nmo_engine_export_stats_t rej_stats = {0};
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED,
              nmo_engine_export_document(f2.engine, NULL, &rejected_doc, &rej_stats));
    ASSERT_NULL(rejected_doc);
    ASSERT_EQ(1u, rej_stats.unremappable_raw_chunks);

    nmo_engine_export_options_t allow_opts = nmo_engine_export_options_default();
    allow_opts.flags = NMO_ENGINE_EXPORT_ALLOW_OPAQUE_CHUNK_SHIFT;
    nmo_document_t *allow_mem = NULL;
    nmo_document_t *allow_file = NULL;
    nmo_engine_export_stats_t allow_stats = {0};
    export_save_and_reload_ex(
        f2.engine, f2.ctx, &allow_opts, "test_engine_export_graph_opaque.nmo",
        &allow_mem, &allow_file, &allow_stats);
    ASSERT_EQ(1u, allow_stats.unremappable_raw_chunks);

    nmo_object_t *rel_op_script = find_obj(allow_file, "OpaqueScript", NMO_CID_BEHAVIOR);
    ASSERT_NOT_NULL(rel_op_script);
    const nmo_behavior_state_t *rel_op_beh =
        (const nmo_behavior_state_t *)nmo_object_get_state(rel_op_script);
    ASSERT_FALSE(rel_op_beh->has_interface);
    ASSERT_NULL(rel_op_beh->interface_chunk);

    nmo_document_release(allow_file);
    nmo_document_release(allow_mem);
    fixture_end(&f2);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(engine_export_graph, copied_graph_and_deleted_subbehavior_roundtrip);
    REGISTER_TEST(engine_export_graph, interface_chunk_reconciliation_and_readonly_immutability);
TEST_MAIN_END()
