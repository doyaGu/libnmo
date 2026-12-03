/**
 * @file test_engine_export_graph.c
 * @brief M3 round-trip, execution parity, InterfaceChunk, dynamic-filtering,
 *        and read-only tests for live engine behavior graph export.
 */

#include "engine_fixture.h"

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
#define GRAPH_GUID_CUSTOM_PORTS NMO_GUID(0x7a11b001u, 0x33445566u)
#define GRAPH_GUID_CUSTOM_ADDER NMO_GUID(0x7a11b002u, 0x33445567u)
#define GRAPH_GUID_CUSTOM_SIGNAL NMO_GUID(0x7a11b003u, 0x33445568u)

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

static const nmo_behaviorlink_state_t *find_behaviorlink_by_initial_delay(
    nmo_document_t *doc,
    int16_t initial_delay)
{
    nmo_object_repository_t *repo = nmo_document_internal_repository(doc);
    size_t count = nmo_object_repository_get_count(repo);
    for (size_t i = 0u; i < count; ++i) {
        nmo_object_t *obj = nmo_object_repository_get_by_index(repo, i);
        if (obj == NULL || obj->class_id != NMO_CID_BEHAVIORLINK) {
            continue;
        }
        const nmo_behaviorlink_state_t *lst =
            (const nmo_behaviorlink_state_t *)nmo_object_get_state(obj);
        if (lst != NULL && lst->initial_activation_delay == initial_delay) {
            return lst;
        }
    }
    return NULL;
}

static int custom_adder_block_fn(nmo_engine_block_t *block)
{
    if (nmo_engine_block_is_input_active(block, 0)) {
        nmo_engine_block_activate_input(block, 0, false);
        int32_t a = 0;
        int32_t b = 0;
        (void)nmo_engine_block_get_input_value(block, 0, &a, sizeof(a));
        (void)nmo_engine_block_get_input_value(block, 1, &b, sizeof(b));
        int32_t sum = a + b;
        (void)nmo_engine_block_set_output_value(block, 0, &sum, sizeof(sum));
        nmo_engine_block_activate_output(block, 0, true);
    }
    return NMO_ENGINE_BR_OK;
}

static int custom_signal_block_fn(nmo_engine_block_t *block)
{
    if (nmo_engine_block_is_input_active(block, 0)) {
        nmo_engine_block_activate_input(block, 0, false);
        int32_t hits = 0;
        (void)nmo_engine_block_get_output_value(block, 0, &hits, sizeof(hits));
        hits++;
        (void)nmo_engine_block_set_output_value(block, 0, &hits, sizeof(hits));
        nmo_engine_block_activate_output(block, 0, true);
    }
    return NMO_ENGINE_BR_OK;
}

static nmo_object_id_t fixture_create_custom_block(
    engine_fixture_t *f,
    nmo_object_id_t parent_graph,
    nmo_guid_t block_guid,
    const char *name,
    nmo_object_id_t *out_in0,
    nmo_object_id_t *out_out0)
{
    nmo_object_id_t bid = fixture_create(f, NMO_CID_BEHAVIOR, name);
    nmo_object_id_t in0 = fixture_create(f, NMO_CID_BEHAVIORIO, "In0");
    nmo_object_id_t out0 = fixture_create(f, NMO_CID_BEHAVIORIO, "Out0");
    nmo_behavior_state_t *parent = (nmo_behavior_state_t *)fixture_state(f, parent_graph);
    nmo_behavior_state_t *beh = (nmo_behavior_state_t *)fixture_state(f, bid);
    nmo_behaviorio_state_t *io_in = (nmo_behaviorio_state_t *)fixture_state(f, in0);
    nmo_behaviorio_state_t *io_out = (nmo_behaviorio_state_t *)fixture_state(f, out0);
    if (parent == NULL || beh == NULL || io_in == NULL || io_out == NULL) {
        return 0u;
    }
    beh->flags = CKBEHAVIOR_BUILDINGBLOCK | CKBEHAVIOR_USEFUNCTION;
    beh->block_guid = block_guid;
    beh->block_version = 0x00010000u;
    beh->compatible_class_id = NMO_CID_BEOBJECT;
    beh->has_save_flags = true;
    io_in->old_flags = NMO_BEHAVIORIO_OLD_IN;
    io_in->has_flags = true;
    io_out->old_flags = NMO_BEHAVIORIO_OLD_OUT;
    io_out->has_flags = true;
    if (nmo_behavior_ref_array_append(&beh->inputs, in0, NULL) != NMO_OK ||
        nmo_behavior_ref_array_append(&beh->outputs, out0, NULL) != NMO_OK ||
        nmo_behavior_ref_array_append(&parent->sub_behaviors, bid, NULL) != NMO_OK) {
        return 0u;
    }
    if (out_in0 != NULL) {
        *out_in0 = in0;
    }
    if (out_out0 != NULL) {
        *out_out0 = out0;
    }
    return bid;
}

static bool init_buffer_param(
    nmo_parameter_state_t *base, nmo_guid_t type_guid, const void *bytes, size_t size)
{
    base->type_guid = type_guid;
    base->has_state = true;
    base->mode = CKPARAM_MODE_BUFFER;
    if (size > 0u) {
        if (nmo_array_resize(&base->buffer_data, size) != NMO_OK) {
            return false;
        }
        if (bytes != NULL) {
            memcpy(base->buffer_data.data, bytes, size);
        } else {
            memset(base->buffer_data.data, 0, size);
        }
    }
    return true;
}

static nmo_object_id_t fixture_add_local_param(
    engine_fixture_t *f, nmo_object_id_t behavior_id, const char *name, nmo_guid_t type_guid,
    const void *initial_bytes, size_t initial_size, bool is_setting, bool is_myself)
{
    nmo_object_id_t pid = fixture_create(f, NMO_CID_PARAMETERLOCAL, name);
    nmo_behavior_state_t *beh = (nmo_behavior_state_t *)fixture_state(f, behavior_id);
    nmo_parameterlocal_state_t *pl = (nmo_parameterlocal_state_t *)fixture_state(f, pid);
    if (beh == NULL || pl == NULL) {
        return 0u;
    }
    nmo_parameterlocal_set_owner_id(pl, behavior_id);
    pl->is_setting = is_setting ? 1u : 0u;
    pl->is_myself = is_myself ? 1u : 0u;
    if (!is_myself && !init_buffer_param(&pl->base, type_guid, initial_bytes, initial_size)) {
        return 0u;
    }
    if (is_setting) {
        nmo_object_t *obj = nmo_object_repository_find_by_id(f->repo, pid);
        if (obj != NULL) {
            obj->flags |= CK_PARAMETEROUT_SETTINGS;
        }
    }
    return nmo_behavior_ref_array_append(&beh->local_parameters, pid, NULL) == NMO_OK ? pid : 0u;
}

static nmo_object_id_t fixture_add_in_param(
    engine_fixture_t *f, nmo_object_id_t behavior_id, const char *name,
    nmo_guid_t type_guid, nmo_object_id_t source_id, bool is_shared)
{
    nmo_object_id_t pid = fixture_create(f, NMO_CID_PARAMETERIN, name);
    nmo_behavior_state_t *beh = (nmo_behavior_state_t *)fixture_state(f, behavior_id);
    nmo_parameterin_state_t *pin = (nmo_parameterin_state_t *)fixture_state(f, pid);
    if (beh == NULL || pin == NULL) {
        return 0u;
    }
    pin->type_guid = type_guid;
    pin->is_shared = is_shared ? 1u : 0u;
    pin->has_data = 1u;
    pin->has_source = 1u;
    pin->source = nmo_ref_from_id(source_id);
    nmo_parameterin_set_owner_id(pin, behavior_id);
    return nmo_behavior_ref_array_append(&beh->in_parameters, pid, NULL) == NMO_OK ? pid : 0u;
}

static nmo_object_id_t fixture_add_out_param(
    engine_fixture_t *f, nmo_object_id_t behavior_id, const char *name,
    nmo_guid_t type_guid, const void *initial_bytes, size_t initial_size)
{
    nmo_object_id_t pid = fixture_create(f, NMO_CID_PARAMETEROUT, name);
    nmo_behavior_state_t *beh = (nmo_behavior_state_t *)fixture_state(f, behavior_id);
    nmo_parameterout_state_t *pout = (nmo_parameterout_state_t *)fixture_state(f, pid);
    if (beh == NULL || pout == NULL ||
        !init_buffer_param(&pout->base, type_guid, initial_bytes, initial_size)) {
        return 0u;
    }
    nmo_parameterout_set_owner_id(pout, behavior_id);
    return nmo_behavior_ref_array_append(&beh->out_parameters, pid, NULL) == NMO_OK ? pid : 0u;
}

static nmo_object_id_t fixture_add_int_op(
    engine_fixture_t *f, nmo_object_id_t parent_behavior, const char *op_name,
    nmo_guid_t op_guid, nmo_object_id_t src1, nmo_object_id_t src2,
    const char *out_name, nmo_object_id_t existing_out, nmo_object_id_t *out_param_id)
{
    nmo_object_id_t op_id = fixture_create(f, NMO_CID_PARAMETEROPERATION, op_name);
    nmo_behavior_state_t *parent = (nmo_behavior_state_t *)fixture_state(f, parent_behavior);
    nmo_parameteroperation_state_t *op =
        (nmo_parameteroperation_state_t *)fixture_state(f, op_id);
    if (parent == NULL || op == NULL) {
        return 0u;
    }
    op->operation_guid = op_guid;
    op->has_new_data = 1u;
    nmo_parameteroperation_set_owner_id(op, parent_behavior);
    if (src1 != 0u) {
        nmo_object_id_t in1 = fixture_create(f, NMO_CID_PARAMETERIN, "OpIn1");
        nmo_parameterin_state_t *s = (nmo_parameterin_state_t *)fixture_state(f, in1);
        s->type_guid = CKPGUID_INT;
        s->source = nmo_ref_from_id(src1);
        nmo_parameterin_set_owner_id(s, op_id);
        op->has_in1 = 1u;
        nmo_parameteroperation_set_in1_id(op, in1);
    }
    if (src2 != 0u) {
        nmo_object_id_t in2 = fixture_create(f, NMO_CID_PARAMETERIN, "OpIn2");
        nmo_parameterin_state_t *s = (nmo_parameterin_state_t *)fixture_state(f, in2);
        s->type_guid = CKPGUID_INT;
        s->source = nmo_ref_from_id(src2);
        nmo_parameterin_set_owner_id(s, op_id);
        op->has_in2 = 1u;
        nmo_parameteroperation_set_in2_id(op, in2);
    }
    nmo_object_id_t out_id = existing_out;
    if (out_id == 0u && out_name != NULL) {
        out_id = fixture_create(f, NMO_CID_PARAMETEROUT, out_name);
        nmo_parameterout_state_t *po = (nmo_parameterout_state_t *)fixture_state(f, out_id);
        if (!init_buffer_param(&po->base, CKPGUID_INT, NULL, sizeof(int32_t))) {
            return 0u;
        }
        nmo_parameterout_set_owner_id(po, op_id);
    }
    if (out_id != 0u) {
        op->has_out = 1u;
        nmo_parameteroperation_set_out_id(op, out_id);
    }
    if (out_param_id != NULL) {
        *out_param_id = out_id;
    }
    return nmo_behavior_ref_array_append(&parent->operations, op_id, NULL) == NMO_OK ? op_id : 0u;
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

TEST(engine_export_graph, dynamic_ports_io_and_parameters_roundtrip)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    f.script_id = fixture_add_script(&f, "PortScript", &f.script_in);
    ASSERT_TRUE(f.script_id != 0u);

    nmo_object_id_t bb_in0 = 0u;
    nmo_object_id_t bb_out0 = 0u;
    nmo_object_id_t bb_id = fixture_create_custom_block(
        &f, f.script_id, GRAPH_GUID_CUSTOM_PORTS, "PortBlock", &bb_in0, &bb_out0);
    ASSERT_TRUE(bb_id != 0u);

    int32_t init_in_val = 11;
    int32_t init_setting_val = 7;
    int32_t init_pout_val = 99;
    nmo_object_id_t parent_local = fixture_add_local_param(
        &f, f.script_id, "ChainLocal", CKPGUID_INT,
        &init_in_val, sizeof(init_in_val), false, false);
    nmo_object_id_t orig_pin0 = fixture_add_in_param(
        &f, bb_id, "OrigIn0", CKPGUID_INT, parent_local, false);
    nmo_object_id_t orig_pout0 = fixture_add_out_param(
        &f, bb_id, "RemovedOut", CKPGUID_INT, &init_pout_val, sizeof(init_pout_val));
    nmo_object_id_t toggle_setting = fixture_add_local_param(
        &f, bb_id, "ToggleSetting", CKPGUID_INT,
        &init_setting_val, sizeof(init_setting_val), true, false);
    ASSERT_TRUE(parent_local != 0u && orig_pin0 != 0u &&
                orig_pout0 != 0u && toggle_setting != 0u);

    fixture_begin_edit(&f);
    fixture_link(&f, f.script_in, bb_in0, 0u);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));

    int32_t bb_node_idx = eng_map_get(&f.engine->node_map, bb_id);
    ASSERT_TRUE(bb_node_idx >= 0);
    nmo_engine_block_t block = {.engine = f.engine, .node = bb_node_idx};

    /* Mutate IOs: append input + output, detach original input 0 (kept alive). */
    ASSERT_TRUE(nmo_engine_block_append_input(&block, "DynIn1"));
    ASSERT_TRUE(nmo_engine_block_append_output(&block, "DynOut1"));
    nmo_engine_block_detach_input(&block, 0u);

    /* Mutate parameters: insert input, insert output + set value, remove old output,
       insert setting local + set value, toggle existing setting off, retype input chain. */
    ASSERT_TRUE(nmo_engine_block_insert_parameter(
        &block, NMO_ENGINE_PARAMETER_INPUT, 1u, CKPGUID_FLOAT, "DynPin1", false));
    ASSERT_TRUE(nmo_engine_block_insert_parameter(
        &block, NMO_ENGINE_PARAMETER_OUTPUT, 0u, CKPGUID_INT, "DynPout0", false));
    int32_t dyn_pout_val = 1234;
    ASSERT_EQ(NMO_OK, nmo_engine_block_set_output_value(
                          &block, 0, &dyn_pout_val, sizeof(dyn_pout_val)));
    nmo_engine_block_remove_parameter(&block, NMO_ENGINE_PARAMETER_OUTPUT, 1u);

    ASSERT_TRUE(nmo_engine_block_insert_parameter(
        &block, NMO_ENGINE_PARAMETER_LOCAL, 0u, CKPGUID_INT, "DynSetting0", true));
    int32_t dyn_setting_val = 42;
    ASSERT_EQ(NMO_OK, nmo_engine_block_set_local_value(
                          &block, 0, &dyn_setting_val, sizeof(dyn_setting_val)));
    nmo_engine_block_set_local_setting(&block, 1, false);

    ASSERT_TRUE(nmo_engine_block_retype_input_chain(
        &block, 0u, CKPGUID_FLOAT, "RetypedIn0"));
    float retyped_val = 3.5f;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(
                          f.engine, parent_local, &retyped_val, sizeof(retyped_val)));

    /* Guard source document stayed untouched. */
    const nmo_behavior_state_t *src_bb =
        (const nmo_behavior_state_t *)nmo_object_get_state(
            nmo_object_repository_find_by_id(
                nmo_document_internal_repository(f.engine_document), bb_id));
    ASSERT_NOT_NULL(src_bb);
    ASSERT_EQ(1u, src_bb->outputs.count);
    ASSERT_EQ(1u, src_bb->in_parameters.count);

    nmo_document_t *mem_doc = NULL;
    nmo_document_t *reloaded = NULL;
    export_save_and_reload_ex(
        f.engine, f.ctx, NULL, "test_engine_export_graph_ports.nmo",
        &mem_doc, &reloaded, NULL);

    /* Verify serialized schema states in reloaded file. */
    nmo_object_t *rel_bb_obj = find_obj(reloaded, "PortBlock", NMO_CID_BEHAVIOR);
    ASSERT_NOT_NULL(rel_bb_obj);
    const nmo_behavior_state_t *rel_bb =
        (const nmo_behavior_state_t *)nmo_object_get_state(rel_bb_obj);
    ASSERT_NOT_NULL(rel_bb);
    ASSERT_EQ(1u, rel_bb->inputs.count);
    ASSERT_EQ(2u, rel_bb->outputs.count);
    ASSERT_EQ(2u, rel_bb->in_parameters.count);
    ASSERT_EQ(1u, rel_bb->out_parameters.count);
    ASSERT_EQ(2u, rel_bb->local_parameters.count);

    /* Detached original In0 still exists as a valid CKBehaviorIO with OLD_IN,
       while PortBlock::inputs[0] is DynIn1. */
    nmo_object_t *rel_detached_in = find_obj(reloaded, "In0", NMO_CID_BEHAVIORIO);
    ASSERT_NOT_NULL(rel_detached_in);
    const nmo_behaviorio_state_t *rel_detached_io =
        (const nmo_behaviorio_state_t *)nmo_object_get_state(rel_detached_in);
    ASSERT_EQ(NMO_BEHAVIORIO_OLD_IN, rel_detached_io->old_flags & NMO_BEHAVIORIO_OLD_IN);

    nmo_object_t *rel_dyn_in = nmo_object_repository_find_by_id(
        nmo_document_internal_repository(reloaded),
        nmo_behavior_ref_array_get_id(&rel_bb->inputs, 0u));
    ASSERT_NOT_NULL(rel_dyn_in);
    ASSERT_STR_EQ("DynIn1", rel_dyn_in->name);
    const nmo_behaviorio_state_t *rel_dyn_in_st =
        (const nmo_behaviorio_state_t *)nmo_object_get_state(rel_dyn_in);
    ASSERT_EQ(NMO_BEHAVIORIO_OLD_IN, rel_dyn_in_st->old_flags & NMO_BEHAVIORIO_OLD_IN);

    nmo_object_t *rel_dyn_out = nmo_object_repository_find_by_id(
        nmo_document_internal_repository(reloaded),
        nmo_behavior_ref_array_get_id(&rel_bb->outputs, 1u));
    ASSERT_NOT_NULL(rel_dyn_out);
    ASSERT_STR_EQ("DynOut1", rel_dyn_out->name);
    const nmo_behaviorio_state_t *rel_dyn_out_st =
        (const nmo_behaviorio_state_t *)nmo_object_get_state(rel_dyn_out);
    ASSERT_EQ(NMO_BEHAVIORIO_OLD_OUT, rel_dyn_out_st->old_flags & NMO_BEHAVIORIO_OLD_OUT);

    ASSERT_NULL(find_obj(reloaded, "RemovedOut", NMO_CID_PARAMETEROUT));

    /* Reload into a fresh engine and verify runtime behavior graph queries match. */
    nmo_engine_t *re_eng = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_create(reloaded, NULL, &re_eng));
    ASSERT_EQ(NMO_OK, nmo_engine_start(re_eng, NMO_ENGINE_START_NONE));

    int32_t re_bb_idx = eng_map_get(&re_eng->node_map, rel_bb_obj->id);
    ASSERT_TRUE(re_bb_idx >= 0);
    nmo_engine_block_t re_block = {.engine = re_eng, .node = re_bb_idx};

    ASSERT_EQ(1, nmo_engine_block_input_count(&re_block));
    ASSERT_EQ(2, nmo_engine_block_output_count(&re_block));
    ASSERT_EQ(2, nmo_engine_block_input_parameter_count(&re_block));
    ASSERT_EQ(1, nmo_engine_block_output_parameter_count(&re_block));
    ASSERT_TRUE(nmo_guid_equals(
        CKPGUID_FLOAT, nmo_engine_block_input_parameter_type(&re_block, 0)));
    ASSERT_TRUE(nmo_guid_equals(
        CKPGUID_FLOAT, nmo_engine_block_input_parameter_type(&re_block, 1)));
    ASSERT_STR_EQ("RetypedIn0", nmo_engine_block_parameter_name(
                                    &re_block, NMO_ENGINE_PARAMETER_INPUT, 0u));
    ASSERT_STR_EQ("DynPin1", nmo_engine_block_parameter_name(
                                 &re_block, NMO_ENGINE_PARAMETER_INPUT, 1u));
    ASSERT_STR_EQ("DynPout0", nmo_engine_block_parameter_name(
                                  &re_block, NMO_ENGINE_PARAMETER_OUTPUT, 0u));

    float got_in0 = 0.0f;
    ASSERT_EQ(NMO_OK, nmo_engine_block_get_input_value(
                          &re_block, 0, &got_in0, sizeof(got_in0)));
    ASSERT_FLOAT_EQ(3.5f, got_in0, 1e-5f);

    int32_t got_pout0 = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_block_get_output_value(
                          &re_block, 0, &got_pout0, sizeof(got_pout0)));
    ASSERT_EQ(1234, got_pout0);

    ASSERT_TRUE(nmo_engine_block_local_is_setting(&re_block, 0));
    ASSERT_FALSE(nmo_engine_block_local_is_setting(&re_block, 1));
    int32_t got_setting0 = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_block_get_local_value(
                          &re_block, 0, &got_setting0, sizeof(got_setting0)));
    ASSERT_EQ(42, got_setting0);

    nmo_engine_destroy(re_eng);
    nmo_document_release(reloaded);
    nmo_document_release(mem_doc);
    fixture_end(&f);
}

TEST(engine_export_graph, rewired_sources_destinations_operations_and_myself_roundtrip)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t entity_b = fixture_create(&f, NMO_CID_3DENTITY, "EntityB");
    ASSERT_TRUE(entity_b != 0u);
    f.script_id = fixture_add_script(&f, "WiringScript", &f.script_in);
    ASSERT_TRUE(f.script_id != 0u);

    /* Sub-graph holding a sub-block so we can exercise shared CKParameterIn chains. */
    nmo_object_id_t subgraph_id = fixture_create(&f, NMO_CID_BEHAVIOR, "SubGraph");
    nmo_behavior_state_t *script_st = (nmo_behavior_state_t *)fixture_state(&f, f.script_id);
    nmo_behavior_state_t *sub_st = (nmo_behavior_state_t *)fixture_state(&f, subgraph_id);
    ASSERT_NOT_NULL(script_st);
    ASSERT_NOT_NULL(sub_st);
    sub_st->has_save_flags = true;
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(
                          &script_st->sub_behaviors, subgraph_id, NULL));

    nmo_object_id_t bb_in0 = 0u;
    nmo_object_id_t bb_out0 = 0u;
    nmo_object_id_t bb_id = fixture_create_custom_block(
        &f, subgraph_id, GRAPH_GUID_CUSTOM_ADDER, "AdderBB", &bb_in0, &bb_out0);
    ASSERT_TRUE(bb_id != 0u);

    int32_t old_val = 10;
    int32_t new_val = 777;
    int32_t op_rhs_val = 23;
    int32_t zero_val = 0;
    nmo_object_id_t old_src = fixture_add_local_param(
        &f, f.script_id, "OldSrc", CKPGUID_INT, &old_val, sizeof(old_val), false, false);
    nmo_object_id_t new_src = fixture_add_local_param(
        &f, f.script_id, "NewSrc", CKPGUID_INT, &new_val, sizeof(new_val), false, false);
    nmo_object_id_t op_rhs = fixture_add_local_param(
        &f, f.script_id, "OpRhs", CKPGUID_INT, &op_rhs_val, sizeof(op_rhs_val), false, false);
    nmo_object_id_t myself_local = fixture_add_local_param(
        &f, f.script_id, "MyselfLocal", NMO_GUID_NULL, NULL, 0u, false, true);
    ASSERT_TRUE(myself_local != 0u);
    nmo_object_id_t dest_a = fixture_add_local_param(
        &f, f.script_id, "DestA", CKPGUID_INT, &zero_val, sizeof(zero_val), false, false);
    nmo_object_id_t dest_b = fixture_add_local_param(
        &f, f.script_id, "DestB", CKPGUID_INT, &zero_val, sizeof(zero_val), false, false);

    /* CKParameterOperation: Int Addition (new_src + op_rhs -> op_out). */
    nmo_object_id_t op_out = 0u;
    nmo_object_id_t op_id = fixture_add_int_op(
        &f, f.script_id, "AddOp", NMO_OP_GUID_ADD, new_src, op_rhs, "OpOut", 0u, &op_out);
    ASSERT_TRUE(op_id != 0u && op_out != 0u);

    /* SubGraph reads OldSrc; AdderBB shares SubGraph's input (shared=true) and reads OpOut;
       AdderBB's output pushes to DestA and DestB. */
    nmo_object_id_t sub_pin = fixture_add_in_param(
        &f, subgraph_id, "SubIn0", CKPGUID_INT, old_src, false);
    nmo_object_id_t bb_pin0 = fixture_add_in_param(
        &f, bb_id, "AdderIn0", CKPGUID_INT, sub_pin, true);
    nmo_object_id_t bb_pin1 = fixture_add_in_param(
        &f, bb_id, "AdderIn1", CKPGUID_INT, op_out, false);
    nmo_object_id_t bb_pout0 = fixture_add_out_param(
        &f, bb_id, "AdderOut0", CKPGUID_INT, &zero_val, sizeof(zero_val));
    ASSERT_TRUE(sub_pin != 0u && bb_pin0 != 0u && bb_pin1 != 0u && bb_pout0 != 0u);

    nmo_parameterout_state_t *bb_pout_st =
        (nmo_parameterout_state_t *)fixture_state(&f, bb_pout0);
    nmo_arena_t *doc_arena = nmo_document_internal_arena(f.document);
    nmo_ref_t *dests = (nmo_ref_t *)nmo_arena_alloc(
        doc_arena, 2u * sizeof(nmo_ref_t), _Alignof(nmo_ref_t));
    ASSERT_NOT_NULL(dests);
    dests[0] = nmo_ref_from_id(dest_a);
    dests[1] = nmo_ref_from_id(dest_b);
    bb_pout_st->destination_ids = dests;
    bb_pout_st->destination_count = 2u;
    bb_pout_st->has_destinations = 1u;

    nmo_object_id_t sub_in0 = fixture_create(&f, NMO_CID_BEHAVIORIO, "SubStart");
    nmo_behaviorio_state_t *sub_in_st = (nmo_behaviorio_state_t *)fixture_state(&f, sub_in0);
    sub_in_st->old_flags = NMO_BEHAVIORIO_OLD_IN;
    sub_in_st->has_flags = true;
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(&sub_st->inputs, sub_in0, NULL));

    fixture_begin_edit(&f);
    fixture_link(&f, f.script_in, sub_in0, 0u);
    fixture_link_in(&f, subgraph_id, sub_in0, bb_in0, 0u);
    fixture_commit(&f, NULL);

    nmo_engine_block_desc_t adder_desc = {
        .guid = GRAPH_GUID_CUSTOM_ADDER,
        .name = "AdderBB",
        .function = custom_adder_block_fn,
    };
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &adder_desc));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));

    /* Runtime mutations:
       1. Rewire SubIn0 from OldSrc -> NewSrc.
       2. Remove DestB (local index 5 on WiringScript).
       3. Transfer WiringScript from Owner -> EntityB. */
    ASSERT_TRUE(nmo_engine_replace_named_input_sources(
        f.engine, f.script_id, "NewSrc", f.script_id, "OldSrc"));

    int32_t script_node_idx = eng_map_get(&f.engine->node_map, f.script_id);
    ASSERT_TRUE(script_node_idx >= 0);
    nmo_engine_block_t script_blk = {.engine = f.engine, .node = script_node_idx};
    nmo_engine_block_remove_parameter(&script_blk, NMO_ENGINE_PARAMETER_LOCAL, 5u);

    ASSERT_TRUE(eng_attach_script(f.engine, f.script_id, entity_b));
    ASSERT_EQ(entity_b, nmo_engine_behavior_owner(f.engine, f.script_id));

    nmo_document_t *mem_doc = NULL;
    nmo_document_t *reloaded = NULL;
    export_save_and_reload_ex(
        f.engine, f.ctx, NULL, "test_engine_export_graph_wiring.nmo",
        &mem_doc, &reloaded, NULL);

    nmo_object_t *rel_entity_b = find_obj(reloaded, "EntityB", NMO_CID_3DENTITY);
    nmo_object_t *rel_script = find_obj(reloaded, "WiringScript", NMO_CID_BEHAVIOR);
    nmo_object_t *rel_new_src = find_obj(reloaded, "NewSrc", NMO_CID_PARAMETERLOCAL);
    nmo_object_t *rel_sub_pin = find_obj(reloaded, "SubIn0", NMO_CID_PARAMETERIN);
    nmo_object_t *rel_bb_pin0 = find_obj(reloaded, "AdderIn0", NMO_CID_PARAMETERIN);
    nmo_object_t *rel_bb_pout0 = find_obj(reloaded, "AdderOut0", NMO_CID_PARAMETEROUT);
    nmo_object_t *rel_dest_a = find_obj(reloaded, "DestA", NMO_CID_PARAMETERLOCAL);
    nmo_object_t *rel_myself = find_obj(reloaded, "MyselfLocal", NMO_CID_PARAMETERLOCAL);
    nmo_object_t *rel_op = find_obj(reloaded, "AddOp", NMO_CID_PARAMETEROPERATION);
    ASSERT_TRUE(rel_entity_b != NULL && rel_script != NULL && rel_new_src != NULL &&
                rel_sub_pin != NULL && rel_bb_pin0 != NULL && rel_bb_pout0 != NULL &&
                rel_dest_a != NULL && rel_myself != NULL && rel_op != NULL);
    ASSERT_NULL(find_obj(reloaded, "DestB", NMO_CID_PARAMETERLOCAL));
    ASSERT_NOT_NULL(find_obj(reloaded, "~* Replaced by: NewSrc *~", NMO_CID_PARAMETERLOCAL));

    const nmo_parameterin_state_t *rel_sub_pin_st =
        (const nmo_parameterin_state_t *)nmo_object_get_state(rel_sub_pin);
    ASSERT_EQ(rel_new_src->id, nmo_parameterin_source_id(rel_sub_pin_st));
    ASSERT_EQ(0u, rel_sub_pin_st->is_shared);

    const nmo_parameterin_state_t *rel_bb_pin0_st =
        (const nmo_parameterin_state_t *)nmo_object_get_state(rel_bb_pin0);
    ASSERT_EQ(rel_sub_pin->id, nmo_parameterin_source_id(rel_bb_pin0_st));
    ASSERT_EQ(1u, rel_bb_pin0_st->is_shared);

    const nmo_parameterout_state_t *rel_pout_st =
        (const nmo_parameterout_state_t *)nmo_object_get_state(rel_bb_pout0);
    ASSERT_EQ(1u, rel_pout_st->destination_count);
    ASSERT_EQ(rel_dest_a->id, nmo_parameterout_destination_id(rel_pout_st, 0u));

    const nmo_parameterlocal_state_t *rel_myself_st =
        (const nmo_parameterlocal_state_t *)nmo_object_get_state(rel_myself);
    ASSERT_EQ(1u, rel_myself_st->is_myself);

    /* Reload into fresh engine, run 1 frame, verify execution parity:
       AdderBB adds NewSrc (777) + OpOut (777 + 23 = 800) = 1577 -> pushed to DestA,
       and MyselfLocal resolves to EntityB. */
    nmo_engine_t *re_eng = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_create(reloaded, NULL, &re_eng));
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(re_eng, &adder_desc));
    ASSERT_EQ(NMO_OK, nmo_engine_start(re_eng, NMO_ENGINE_START_ALL));
    ASSERT_EQ(rel_entity_b->id, nmo_engine_behavior_owner(re_eng, rel_script->id));

    ASSERT_EQ(NMO_OK, nmo_engine_step(re_eng, 16.0f));

    const void *dest_data = NULL;
    size_t dest_size = 0u;
    ASSERT_EQ(NMO_OK, nmo_engine_param_value(
                          re_eng, rel_dest_a->id, &dest_data, &dest_size, NULL));
    ASSERT_EQ(sizeof(int32_t), dest_size);
    int32_t dest_val = 0;
    memcpy(&dest_val, dest_data, sizeof(dest_val));
    ASSERT_EQ(1577, dest_val);

    const void *myself_data = NULL;
    size_t myself_size = 0u;
    ASSERT_EQ(NMO_OK, nmo_engine_param_value(
                          re_eng, rel_myself->id, &myself_data, &myself_size, NULL));
    ASSERT_EQ(sizeof(nmo_object_id_t), myself_size);
    nmo_object_id_t myself_val = 0u;
    memcpy(&myself_val, myself_data, sizeof(myself_val));
    ASSERT_EQ(rel_entity_b->id, myself_val);

    nmo_engine_destroy(re_eng);
    nmo_document_release(reloaded);
    nmo_document_release(mem_doc);
    fixture_end(&f);
}

TEST(engine_export_graph, runtime_flags_vs_clean_save_and_delayed_links)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    f.script_id = fixture_add_script(&f, "DelayScript", &f.script_in);
    ASSERT_TRUE(f.script_id != 0u);

    int32_t zero_hits = 0;
    nmo_object_id_t sig_in0 = 0u;
    nmo_object_id_t sig_out0 = 0u;
    nmo_object_id_t sig_bb = fixture_create_custom_block(
        &f, f.script_id, GRAPH_GUID_CUSTOM_SIGNAL, "SignalBB", &sig_in0, &sig_out0);
    ASSERT_TRUE(sig_bb != 0u);
    nmo_object_id_t sig_hits = fixture_add_out_param(
        &f, sig_bb, "SignalHits", CKPGUID_INT, &zero_hits, sizeof(zero_hits));
    ASSERT_TRUE(sig_hits != 0u);

    fixture_begin_edit(&f);
    nmo_object_id_t nop_a = fixture_block(&f, GRAPH_GUID_NOP, "NopA");
    nmo_object_id_t flag_bb = fixture_block(&f, GRAPH_GUID_NOP, "FlagBB");
    ASSERT_TRUE(nop_a != 0u && flag_bb != 0u);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, nop_a, 0u), 0u);
    fixture_link(&f, BLOCK_OUT(&f, nop_a, 0u), sig_in0, 5u);
    fixture_commit(&f, NULL);

    nmo_engine_block_desc_t sig_desc = {
        .guid = GRAPH_GUID_CUSTOM_SIGNAL,
        .name = "SignalBB",
        .function = custom_signal_block_fn,
    };
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &sig_desc));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));

    /* Frame 1: NopA runs, activates Out0, delayed link counts 5 -> 4.
       Frame 2: delayed link counts 4 -> 3. */
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));

    int32_t delayed_link_idx = -1;
    for (size_t i = 0u; i < f.engine->links.count; ++i) {
        const eng_link_t *l = &NMO_ARRAY_DATA(eng_link_t, &f.engine->links)[i];
        if (l->initial_delay == 5) {
            delayed_link_idx = (int32_t)i;
            break;
        }
    }
    ASSERT_TRUE(delayed_link_idx >= 0);
    ASSERT_EQ(3, NMO_ARRAY_DATA(eng_link_t, &f.engine->links)[delayed_link_idx].delay);

    /* Simulate live runtime state on FlagBB and its input IO. */
    int32_t flag_idx = eng_map_get(&f.engine->node_map, flag_bb);
    ASSERT_TRUE(flag_idx >= 0);
    NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[flag_idx].flags |=
        (uint32_t)(CKBEHAVIOR_ACTIVE | CKBEHAVIOR_WAITSFORMESSAGE);
    int32_t flag_in_idx = *eng_index(
        f.engine, NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[flag_idx].first_input);
    ASSERT_TRUE(flag_in_idx >= 0);
    NMO_ARRAY_DATA(eng_io_t, &f.engine->ios)[flag_in_idx].active = true;

    /* 1. Clean save: runtime flags, active IO, and mid-countdown delay are stripped/reset. */
    nmo_document_t *clean_mem = NULL;
    nmo_document_t *clean_file = NULL;
    export_save_and_reload_ex(
        f.engine, f.ctx, NULL, "test_engine_export_graph_clean.nmo",
        &clean_mem, &clean_file, NULL);

    nmo_object_t *clean_flag_bb = find_obj(clean_file, "FlagBB", NMO_CID_BEHAVIOR);
    ASSERT_NOT_NULL(clean_flag_bb);
    const nmo_behavior_state_t *clean_beh =
        (const nmo_behavior_state_t *)nmo_object_get_state(clean_flag_bb);
    ASSERT_EQ(0u, clean_beh->runtime_flags);
    ASSERT_EQ(0u, clean_beh->flags &
                      (uint32_t)(CKBEHAVIOR_ACTIVE | CKBEHAVIOR_EXECUTEDLASTFRAME |
                                 CKBEHAVIOR_WAITSFORMESSAGE | CKBEHAVIOR_LAUNCHEDONCE));

    nmo_object_t *clean_in_io = nmo_object_repository_find_by_id(
        nmo_document_internal_repository(clean_file),
        nmo_behavior_ref_array_get_id(&clean_beh->inputs, 0u));
    ASSERT_NOT_NULL(clean_in_io);
    const nmo_behaviorio_state_t *clean_io_st =
        (const nmo_behaviorio_state_t *)nmo_object_get_state(clean_in_io);
    ASSERT_EQ(0u, clean_io_st->old_flags & NMO_BEHAVIORIO_OLD_ACTIVE);
    ASSERT_EQ(NMO_BEHAVIORIO_OLD_IN, clean_io_st->old_flags & NMO_BEHAVIORIO_OLD_IN);

    const nmo_behaviorlink_state_t *clean_link =
        find_behaviorlink_by_initial_delay(clean_file, 5);
    ASSERT_NOT_NULL(clean_link);
    ASSERT_EQ(5, clean_link->activation_delay);

    /* Reload and execute clean_file: SignalBB must NOT fire until after 5 countdown ticks. */
    nmo_engine_t *re_clean = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_create(clean_file, NULL, &re_clean));
    ASSERT_EQ(NMO_OK, nmo_bb_virtools_register(re_clean));
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(re_clean, &sig_desc));
    ASSERT_EQ(NMO_OK, nmo_engine_start(re_clean, NMO_ENGINE_START_ALL));

    nmo_object_t *clean_sig_obj = find_obj(clean_file, "SignalBB", NMO_CID_BEHAVIOR);
    ASSERT_NOT_NULL(clean_sig_obj);
    nmo_engine_block_t clean_sig_blk = {
        .engine = re_clean,
        .node = eng_map_get(&re_clean->node_map, clean_sig_obj->id),
    };
    for (int frame = 0; frame < 5; ++frame) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(re_clean, 16.0f));
        int32_t hits = -1;
        ASSERT_EQ(NMO_OK, nmo_engine_block_get_output_value(
                              &clean_sig_blk, 0, &hits, sizeof(hits)));
        ASSERT_EQ(0, hits);
    }
    ASSERT_EQ(NMO_OK, nmo_engine_step(re_clean, 16.0f));
    int32_t clean_hits = -1;
    ASSERT_EQ(NMO_OK, nmo_engine_block_get_output_value(
                          &clean_sig_blk, 0, &clean_hits, sizeof(clean_hits)));
    ASSERT_EQ(1, clean_hits);
    nmo_engine_destroy(re_clean);

    /* 2. INCLUDE_RUNTIME_FLAGS: active flags, WAITSFORMESSAGE, active IO, delay=3 preserved. */
    nmo_engine_export_options_t rt_opts = nmo_engine_export_options_default();
    rt_opts.flags = NMO_ENGINE_EXPORT_INCLUDE_RUNTIME_FLAGS;
    nmo_document_t *rt_mem = NULL;
    nmo_document_t *rt_file = NULL;
    export_save_and_reload_ex(
        f.engine, f.ctx, &rt_opts, "test_engine_export_graph_rt.nmo",
        &rt_mem, &rt_file, NULL);

    nmo_object_t *rt_flag_bb = find_obj(rt_file, "FlagBB", NMO_CID_BEHAVIOR);
    ASSERT_NOT_NULL(rt_flag_bb);
    const nmo_behavior_state_t *rt_beh =
        (const nmo_behavior_state_t *)nmo_object_get_state(rt_flag_bb);
    ASSERT_TRUE((rt_beh->runtime_flags & CKBEHAVIOR_ACTIVE) != 0u);
    ASSERT_TRUE((rt_beh->flags & CKBEHAVIOR_WAITSFORMESSAGE) != 0u);

    nmo_object_t *rt_in_io = nmo_object_repository_find_by_id(
        nmo_document_internal_repository(rt_file),
        nmo_behavior_ref_array_get_id(&rt_beh->inputs, 0u));
    ASSERT_NOT_NULL(rt_in_io);
    const nmo_behaviorio_state_t *rt_io_st =
        (const nmo_behaviorio_state_t *)nmo_object_get_state(rt_in_io);
    ASSERT_TRUE((rt_io_st->old_flags & NMO_BEHAVIORIO_OLD_ACTIVE) != 0u);

    const nmo_behaviorlink_state_t *rt_link =
        find_behaviorlink_by_initial_delay(rt_file, 5);
    ASSERT_NOT_NULL(rt_link);
    ASSERT_EQ(3, rt_link->activation_delay);

    /* Verify reloaded engine loads delay == 3 directly from rt_file prior to start reset. */
    nmo_engine_t *re_rt = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_create(rt_file, NULL, &re_rt));
    int32_t re_rt_delay = -1;
    for (size_t i = 0u; i < re_rt->links.count; ++i) {
        const eng_link_t *l = &NMO_ARRAY_DATA(eng_link_t, &re_rt->links)[i];
        if (l->initial_delay == 5) {
            re_rt_delay = l->delay;
            break;
        }
    }
    ASSERT_EQ(3, re_rt_delay);

    nmo_engine_destroy(re_rt);
    nmo_document_release(rt_file);
    nmo_document_release(rt_mem);
    nmo_document_release(clean_file);
    nmo_document_release(clean_mem);
    fixture_end(&f);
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

TEST(engine_export_graph, target_priority_disabled_link_retire_and_op_prune_roundtrip)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t target_entity = fixture_create(&f, NMO_CID_3DENTITY, "TargetEntity");
    ASSERT_TRUE(target_entity != 0u);
    f.script_id = fixture_add_script(&f, "EdgeCasesScript", &f.script_in);
    ASSERT_TRUE(f.script_id != 0u);

    nmo_object_id_t lo_in0 = 0u, lo_out0 = 0u;
    nmo_object_id_t hi_in0 = 0u, hi_out0 = 0u;
    nmo_object_id_t lo_bb = fixture_create_custom_block(
        &f, f.script_id, GRAPH_GUID_CUSTOM_PORTS, "LowPrioBB", &lo_in0, &lo_out0);
    nmo_object_id_t hi_bb = fixture_create_custom_block(
        &f, f.script_id, GRAPH_GUID_CUSTOM_PORTS, "HighPrioBB", &hi_in0, &hi_out0);
    ASSERT_TRUE(lo_bb != 0u && hi_bb != 0u);

    nmo_behavior_state_t *hi_st = (nmo_behavior_state_t *)fixture_state(&f, hi_bb);
    hi_st->priority = 25;
    hi_st->flags |= CKBEHAVIOR_TARGETABLE;

    nmo_object_id_t target_local = fixture_create(&f, NMO_CID_PARAMETERLOCAL, "TargetLocal");
    nmo_parameterlocal_state_t *tl_st =
        (nmo_parameterlocal_state_t *)fixture_state(&f, target_local);
    tl_st->base.type_guid = CKPGUID_3DENTITY;
    tl_st->base.has_state = true;
    tl_st->base.mode = CKPARAM_MODE_OBJECT;
    tl_st->base.object_ref = nmo_ref_from_id(target_entity);
    nmo_parameterlocal_set_owner_id(tl_st, f.script_id);
    nmo_behavior_state_t *script_st = (nmo_behavior_state_t *)fixture_state(&f, f.script_id);
    ASSERT_EQ(NMO_OK, nmo_behavior_ref_array_append(
                          &script_st->local_parameters, target_local, NULL));

    nmo_object_id_t target_pin = fixture_create(&f, NMO_CID_PARAMETERIN, "TargetPin");
    nmo_parameterin_state_t *tpin_st =
        (nmo_parameterin_state_t *)fixture_state(&f, target_pin);
    tpin_st->type_guid = CKPGUID_3DENTITY;
    tpin_st->source = nmo_ref_from_id(target_local);
    nmo_parameterin_set_owner_id(tpin_st, hi_bb);
    nmo_behavior_set_target_parameter_id(hi_st, target_pin);

    int32_t v5 = 5;
    nmo_object_id_t dis_local = fixture_add_local_param(
        &f, f.script_id, "DisLocal", CKPGUID_INT, &v5, sizeof(v5), false, false);
    nmo_object_id_t dis_pin = fixture_add_in_param(
        &f, hi_bb, "DisabledPin", CKPGUID_INT, dis_local, false);
    nmo_parameterin_state_t *dpin_st =
        (nmo_parameterin_state_t *)fixture_state(&f, dis_pin);
    dpin_st->is_disabled = 1u;

    /* Operation whose output is on LowPrioBB's removed output, plus a second op to destroy. */
    nmo_object_id_t op_out = fixture_add_out_param(
        &f, lo_bb, "PrunedOpOut", CKPGUID_INT, &v5, sizeof(v5));
    nmo_object_id_t op_keep = fixture_add_int_op(
        &f, f.script_id, "OpKeep", NMO_OP_GUID_ADD, dis_local, dis_local, NULL, op_out, NULL);
    nmo_object_id_t op_doom = fixture_add_int_op(
        &f, f.script_id, "OpDoom", NMO_OP_GUID_SUBTRACT, 0u, 0u, NULL, 0u, NULL);
    ASSERT_TRUE(op_out != 0u && op_keep != 0u && op_doom != 0u);

    fixture_begin_edit(&f);
    fixture_link(&f, f.script_in, lo_in0, 0u);
    fixture_link(&f, lo_out0, hi_in0, 2u);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));

    /* Remove lo_out0 (retires link endpoints), remove PrunedOpOut (prunes op_keep->out),
       and destroy op_doom (prunes script->operations). */
    int32_t lo_idx = eng_map_get(&f.engine->node_map, lo_bb);
    ASSERT_TRUE(lo_idx >= 0);
    nmo_engine_block_t lo_blk = {.engine = f.engine, .node = lo_idx};
    nmo_engine_block_remove_output(&lo_blk, 0u);
    nmo_engine_block_remove_parameter(&lo_blk, NMO_ENGINE_PARAMETER_OUTPUT, 0u);
    ASSERT_EQ(NMO_OK, eng_destroy_objects(f.engine, &op_doom, 1, NULL));

    nmo_document_t *mem_doc = NULL;
    nmo_document_t *reloaded = NULL;
    export_save_and_reload_ex(
        f.engine, f.ctx, NULL, "test_engine_export_graph_edges.nmo",
        &mem_doc, &reloaded, NULL);

    nmo_object_t *rel_script = find_obj(reloaded, "EdgeCasesScript", NMO_CID_BEHAVIOR);
    nmo_object_t *rel_hi = find_obj(reloaded, "HighPrioBB", NMO_CID_BEHAVIOR);
    nmo_object_t *rel_lo = find_obj(reloaded, "LowPrioBB", NMO_CID_BEHAVIOR);
    nmo_object_t *rel_tpin = find_obj(reloaded, "TargetPin", NMO_CID_PARAMETERIN);
    nmo_object_t *rel_dpin = find_obj(reloaded, "DisabledPin", NMO_CID_PARAMETERIN);
    nmo_object_t *rel_op_keep = find_obj(reloaded, "OpKeep", NMO_CID_PARAMETEROPERATION);
    ASSERT_TRUE(rel_script != NULL && rel_hi != NULL && rel_lo != NULL &&
                rel_tpin != NULL && rel_dpin != NULL && rel_op_keep != NULL);
    ASSERT_NULL(find_obj(reloaded, "OpDoom", NMO_CID_PARAMETEROPERATION));

    const nmo_behavior_state_t *rel_script_st =
        (const nmo_behavior_state_t *)nmo_object_get_state(rel_script);
    ASSERT_EQ(2u, rel_script_st->sub_behaviors.count);
    ASSERT_EQ(rel_hi->id, nmo_behavior_ref_array_get_id(&rel_script_st->sub_behaviors, 0u));
    ASSERT_EQ(rel_lo->id, nmo_behavior_ref_array_get_id(&rel_script_st->sub_behaviors, 1u));
    ASSERT_EQ(1u, rel_script_st->operations.count);
    ASSERT_EQ(rel_op_keep->id, nmo_behavior_ref_array_get_id(&rel_script_st->operations, 0u));

    const nmo_behavior_state_t *rel_hi_st =
        (const nmo_behavior_state_t *)nmo_object_get_state(rel_hi);
    ASSERT_EQ(25, rel_hi_st->priority);
    ASSERT_EQ(rel_tpin->id, nmo_behavior_target_parameter_id(rel_hi_st));

    const nmo_parameterin_state_t *rel_dpin_st =
        (const nmo_parameterin_state_t *)nmo_object_get_state(rel_dpin);
    ASSERT_EQ(1u, rel_dpin_st->is_disabled);

    const nmo_parameteroperation_state_t *rel_op_st =
        (const nmo_parameteroperation_state_t *)nmo_object_get_state(rel_op_keep);
    ASSERT_TRUE(nmo_guid_equals(NMO_OP_GUID_ADD, rel_op_st->operation_guid));
    ASSERT_EQ(NMO_OBJECT_ID_NONE, nmo_parameteroperation_out_id(rel_op_st));

    const nmo_behaviorlink_state_t *retired_link =
        find_behaviorlink_by_initial_delay(reloaded, 2);
    ASSERT_NOT_NULL(retired_link);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, nmo_behaviorlink_in_io_id(retired_link));
    ASSERT_EQ(NMO_OBJECT_ID_NONE, nmo_behaviorlink_out_io_id(retired_link));

    nmo_document_release(reloaded);
    nmo_document_release(mem_doc);
    fixture_end(&f);
}

TEST(engine_export_graph, dynamic_graph_filtering_orphan_link_and_flag_consistency)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    f.script_id = fixture_add_script(&f, "DynFilterScript", &f.script_in);
    ASSERT_TRUE(f.script_id != 0u);

    nmo_object_id_t static_in0 = 0u, static_out0 = 0u;
    nmo_object_id_t dyn_in0 = 0u, dyn_out0 = 0u;
    nmo_object_id_t static_bb = fixture_create_custom_block(
        &f, f.script_id, GRAPH_GUID_CUSTOM_PORTS, "StaticBB", &static_in0, &static_out0);
    nmo_object_id_t dyn_bb = fixture_create_custom_block(
        &f, f.script_id, GRAPH_GUID_CUSTOM_PORTS, "DynSubBB", &dyn_in0, &dyn_out0);
    ASSERT_TRUE(static_bb != 0u && dyn_bb != 0u);

    int32_t v7 = 7;
    /* Dynamic shared CKParameterIn referenced by a static CKParameterIn. */
    nmo_object_id_t dyn_src = fixture_add_in_param(
        &f, f.script_id, "DynSharedSrc", CKPGUID_INT, 0u, false);
    nmo_object_id_t shared_pin = fixture_add_in_param(
        &f, static_bb, "SharedFromDyn", CKPGUID_INT, dyn_src, true);

    /* Dynamic op and soon-destroyed dynamic op, each owning a static CKParameterOut
       (destroying a dynamic op leaves its non-dynamic output alive with dangling op index). */
    nmo_object_id_t out_dyn_op = 0u;
    nmo_object_id_t out_dead_op = 0u;
    nmo_object_id_t dyn_op = fixture_add_int_op(
        &f, f.script_id, "DynOp", NMO_OP_GUID_ADD, 0u, 0u, "OutOfDynOp", 0u, &out_dyn_op);
    nmo_object_id_t dead_op = fixture_add_int_op(
        &f, f.script_id, "DeadOp", NMO_OP_GUID_SUBTRACT,
        0u, 0u, "OutOfDeadOp", 0u, &out_dead_op);
    ASSERT_TRUE(dyn_op != 0u && dead_op != 0u && out_dyn_op != 0u && out_dead_op != 0u);

    /* Plain CKParameter with disabled flag, and an orphaned CKBehaviorLink not in any graph. */
    nmo_object_id_t plain_param = fixture_create(&f, NMO_CID_PARAMETER, "PlainDisabled");
    ASSERT_TRUE(init_buffer_param(
        (nmo_parameter_state_t *)fixture_state(&f, plain_param),
        CKPGUID_INT, &v7, sizeof(v7)));

    nmo_object_id_t orphan_link = fixture_create(&f, NMO_CID_BEHAVIORLINK, "OrphanLink");
    nmo_behaviorlink_state_t *ol_st =
        (nmo_behaviorlink_state_t *)fixture_state(&f, orphan_link);
    ol_st->initial_activation_delay = 4;
    ol_st->activation_delay = 1;
    ol_st->has_format = true;
    ol_st->use_new_format = true;

    /* Mark DynSubBB, DynSharedSrc, DynOp, and DeadOp as CK_OBJECT_DYNAMIC. */
    nmo_object_repository_find_by_id(f.repo, dyn_bb)->flags |= CK_OBJECT_DYNAMIC;
    nmo_object_repository_find_by_id(f.repo, dyn_src)->flags |= CK_OBJECT_DYNAMIC;
    nmo_object_repository_find_by_id(f.repo, dyn_op)->flags |= CK_OBJECT_DYNAMIC;
    nmo_object_repository_find_by_id(f.repo, dead_op)->flags |= CK_OBJECT_DYNAMIC;
    nmo_object_repository_find_by_id(f.repo, shared_pin)->flags |= CK_PARAMETERIN_SHARED;
    nmo_object_repository_find_by_id(f.repo, out_dyn_op)->flags |= CK_PARAMETEROUT_PARAMOP;
    nmo_object_repository_find_by_id(f.repo, out_dead_op)->flags |= CK_PARAMETEROUT_PARAMOP;

    fixture_begin_edit(&f);
    fixture_link(&f, f.script_in, static_in0, 0u);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));

    /* Load plain_param into engine->params and toggle disabled = true at runtime. */
    ASSERT_EQ(NMO_OK, eng_load_parameter_object(f.engine, plain_param));
    int32_t plain_idx = eng_map_get(&f.engine->param_map, plain_param);
    ASSERT_TRUE(plain_idx >= 0);
    NMO_ARRAY_DATA(eng_param_t, &f.engine->params)[plain_idx].disabled = true;

    /* Destroy dynamic DeadOp at runtime: non-dynamic OutOfDeadOp stays alive with dangling op. */
    eng_mark_dynamic(f.engine, dead_op);
    ASSERT_EQ(NMO_OK, eng_destroy_objects(f.engine, &dead_op, 1, NULL));

    /* 1. Default export (INCLUDE_DYNAMIC off, clean save). */
    nmo_document_t *def_mem = NULL;
    nmo_document_t *def_file = NULL;
    nmo_engine_export_stats_t def_stats = {0};
    export_save_and_reload_ex(
        f.engine, f.ctx, NULL, "test_engine_export_graph_dyn_off.nmo",
        &def_mem, &def_file, &def_stats);
    ASSERT_TRUE(def_stats.skipped_dynamic >= 3u);
    ASSERT_NULL(find_obj(def_file, "DynSubBB", NMO_CID_BEHAVIOR));
    ASSERT_NULL(find_obj(def_file, "DynSharedSrc", NMO_CID_PARAMETERIN));
    ASSERT_NULL(find_obj(def_file, "DynOp", NMO_CID_PARAMETEROPERATION));

    nmo_object_t *def_script = find_obj(def_file, "DynFilterScript", NMO_CID_BEHAVIOR);
    ASSERT_NOT_NULL(def_script);
    const nmo_behavior_state_t *def_script_st =
        (const nmo_behavior_state_t *)nmo_object_get_state(def_script);
    ASSERT_EQ(1u, def_script_st->sub_behaviors.count);
    ASSERT_EQ(0u, def_script_st->operations.count);

    /* In-memory exported object flags MUST match projected states (Header1 omits obj->flags). */
    nmo_object_t *def_mem_shared = find_obj(def_mem, "SharedFromDyn", NMO_CID_PARAMETERIN);
    nmo_object_t *def_mem_od = find_obj(def_mem, "OutOfDynOp", NMO_CID_PARAMETEROUT);
    nmo_object_t *def_mem_ox = find_obj(def_mem, "OutOfDeadOp", NMO_CID_PARAMETEROUT);
    nmo_object_t *def_mem_plain = find_obj(def_mem, "PlainDisabled", NMO_CID_PARAMETER);
    ASSERT_TRUE(def_mem_shared != NULL && def_mem_od != NULL &&
                def_mem_ox != NULL && def_mem_plain != NULL);
    ASSERT_EQ(0u, def_mem_shared->flags & CK_PARAMETERIN_SHARED);
    ASSERT_EQ(0u, def_mem_od->flags & CK_PARAMETEROUT_PARAMOP);
    ASSERT_EQ(0u, def_mem_ox->flags & CK_PARAMETEROUT_PARAMOP);
    ASSERT_TRUE((def_mem_plain->flags & CK_PARAMETERIN_DISABLED) != 0u);

    /* Serialized schema states in reloaded .nmo agree with those cleared refs. */
    nmo_object_t *def_shared = find_obj(def_file, "SharedFromDyn", NMO_CID_PARAMETERIN);
    nmo_object_t *def_od = find_obj(def_file, "OutOfDynOp", NMO_CID_PARAMETEROUT);
    nmo_object_t *def_ox = find_obj(def_file, "OutOfDeadOp", NMO_CID_PARAMETEROUT);
    ASSERT_TRUE(def_shared != NULL && def_od != NULL && def_ox != NULL);
    const nmo_parameterin_state_t *def_shared_st =
        (const nmo_parameterin_state_t *)nmo_object_get_state(def_shared);
    ASSERT_EQ(0u, def_shared_st->is_shared);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, nmo_parameterin_source_id(def_shared_st));
    ASSERT_EQ(NMO_OBJECT_ID_NONE, nmo_parameterout_owner_id(
        (const nmo_parameterout_state_t *)nmo_object_get_state(def_od)));
    ASSERT_EQ(NMO_OBJECT_ID_NONE, nmo_parameterout_owner_id(
        (const nmo_parameterout_state_t *)nmo_object_get_state(def_ox)));

    const nmo_behaviorlink_state_t *def_orphan =
        find_behaviorlink_by_initial_delay(def_file, 4);
    ASSERT_NOT_NULL(def_orphan);
    ASSERT_EQ(4, def_orphan->activation_delay);

    /* 2. INCLUDE_DYNAMIC | INCLUDE_RUNTIME_FLAGS: dynamic objects and orphan delay preserved. */
    nmo_engine_export_options_t dyn_opts = nmo_engine_export_options_default();
    dyn_opts.flags = NMO_ENGINE_EXPORT_INCLUDE_DYNAMIC | NMO_ENGINE_EXPORT_INCLUDE_RUNTIME_FLAGS;
    nmo_document_t *dyn_mem = NULL;
    nmo_document_t *dyn_file = NULL;
    nmo_engine_export_stats_t dyn_stats = {0};
    export_save_and_reload_ex(
        f.engine, f.ctx, &dyn_opts, "test_engine_export_graph_dyn_on.nmo",
        &dyn_mem, &dyn_file, &dyn_stats);
    ASSERT_EQ(0u, dyn_stats.skipped_dynamic);

    nmo_object_t *dyn_mem_op = find_obj(dyn_mem, "DynOp", NMO_CID_PARAMETEROPERATION);
    nmo_object_t *dyn_mem_od = find_obj(dyn_mem, "OutOfDynOp", NMO_CID_PARAMETEROUT);
    nmo_object_t *dyn_mem_ox = find_obj(dyn_mem, "OutOfDeadOp", NMO_CID_PARAMETEROUT);
    ASSERT_TRUE(dyn_mem_op != NULL && dyn_mem_od != NULL && dyn_mem_ox != NULL);
    ASSERT_TRUE((find_obj(dyn_mem, "SharedFromDyn", NMO_CID_PARAMETERIN)->flags &
                 CK_PARAMETERIN_SHARED) != 0u);
    ASSERT_TRUE((dyn_mem_od->flags & CK_PARAMETEROUT_PARAMOP) != 0u);
    ASSERT_EQ(dyn_mem_op->id, nmo_parameterout_owner_id(
        (const nmo_parameterout_state_t *)nmo_object_get_state(dyn_mem_od)));
    ASSERT_EQ(0u, dyn_mem_ox->flags & CK_PARAMETEROUT_PARAMOP);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, nmo_parameterout_owner_id(
        (const nmo_parameterout_state_t *)nmo_object_get_state(dyn_mem_ox)));

    nmo_object_t *inc_dyn_src = find_obj(dyn_file, "DynSharedSrc", NMO_CID_PARAMETERIN);
    nmo_object_t *inc_dyn_op = find_obj(dyn_file, "DynOp", NMO_CID_PARAMETEROPERATION);
    nmo_object_t *inc_shared = find_obj(dyn_file, "SharedFromDyn", NMO_CID_PARAMETERIN);
    nmo_object_t *inc_od = find_obj(dyn_file, "OutOfDynOp", NMO_CID_PARAMETEROUT);
    nmo_object_t *inc_ox = find_obj(dyn_file, "OutOfDeadOp", NMO_CID_PARAMETEROUT);
    ASSERT_TRUE(inc_dyn_src != NULL && inc_dyn_op != NULL &&
                inc_shared != NULL && inc_od != NULL && inc_ox != NULL);

    const nmo_parameterin_state_t *inc_shared_st =
        (const nmo_parameterin_state_t *)nmo_object_get_state(inc_shared);
    ASSERT_EQ(1u, inc_shared_st->is_shared);
    ASSERT_EQ(inc_dyn_src->id, nmo_parameterin_source_id(inc_shared_st));
    ASSERT_EQ(inc_od->id, nmo_parameteroperation_out_id(
        (const nmo_parameteroperation_state_t *)nmo_object_get_state(inc_dyn_op)));

    const nmo_behaviorlink_state_t *inc_orphan =
        find_behaviorlink_by_initial_delay(dyn_file, 4);
    ASSERT_NOT_NULL(inc_orphan);
    ASSERT_EQ(1, inc_orphan->activation_delay);

    nmo_document_release(dyn_file);
    nmo_document_release(dyn_mem);
    nmo_document_release(def_file);
    nmo_document_release(def_mem);
    fixture_end(&f);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(engine_export_graph, dynamic_ports_io_and_parameters_roundtrip);
    REGISTER_TEST(engine_export_graph,
                  rewired_sources_destinations_operations_and_myself_roundtrip);
    REGISTER_TEST(engine_export_graph, runtime_flags_vs_clean_save_and_delayed_links);
    REGISTER_TEST(engine_export_graph, copied_graph_and_deleted_subbehavior_roundtrip);
    REGISTER_TEST(engine_export_graph, interface_chunk_reconciliation_and_readonly_immutability);
    REGISTER_TEST(engine_export_graph, target_priority_disabled_link_retire_and_op_prune_roundtrip);
    REGISTER_TEST(engine_export_graph, dynamic_graph_filtering_orphan_link_and_flag_consistency);
TEST_MAIN_END()
