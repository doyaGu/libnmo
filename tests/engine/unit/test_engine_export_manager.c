#include "engine_export_scene_fixture.h"
#include "engine/engine_internal.h"

#include "document/nmo_document_file_state.h"
#include "engine/sdk/nmo_engine_manager_sdk.h"
#include "engine/sdk/nmo_engine_material.h"
#include "engine/sdk/nmo_engine_scene.h"
#include "engine/sdk/nmo_engine_time.h"
#include "object/builtin/nmo_behaviormanager_schemas.h"
#include "object/builtin/nmo_dataarray_schemas.h"
#include "object/builtin/nmo_messagemanager_schemas.h"
#include "object/builtin/nmo_parameterout_schemas.h"
#include "object/nmo_manager_guids.h"
#include "type/nmo_type_guids.h"

#include <math.h>

#define CUSTOM_CHUNK_MGR_GUID_INIT NMO_GUID_INIT(0x7c44a101u, 0x55aa66bbu)
#define CUSTOM_CHUNK_MGR_GUID ((nmo_guid_t)CUSTOM_CHUNK_MGR_GUID_INIT)
#define CUSTOM_CHUNK_MGR_ID 0x7c44a101u

typedef struct custom_save_mgr_state {
    nmo_object_id_t first_engine_id;
    nmo_object_id_t target_engine_id;
    nmo_object_id_t dead_engine_id;
    nmo_object_id_t last_mapped_id;
    nmo_status_t chunk_status;
    nmo_status_t file_mode_reject_status;
    nmo_status_t state_status;
    uint32_t save_data_calls;
    bool abort_save;
    bool unknown_schema;
} custom_save_mgr_state_t;

static void custom_save_mgr_hook(nmo_engine_t *engine, void *raw_state)
{
    custom_save_mgr_state_t *st = (custom_save_mgr_state_t *)raw_state;
    st->save_data_calls++;
    if (st->abort_save) {
        st->chunk_status = nmo_engine_save_abort(engine, NMO_ERR_CANT_WRITE_FILE);
        return;
    }
    if (st->unknown_schema) {
        st->state_status = nmo_engine_save_emit_manager_state(engine, CUSTOM_CHUNK_MGR_GUID, st, 0);
        return;
    }
    st->last_mapped_id = nmo_engine_save_map_object_id(engine, st->target_engine_id);

    nmo_arena_t *arena = nmo_arena_create(nmo_engine_host_allocator(engine), 4096u);
    if (arena == NULL) {
        st->chunk_status = NMO_ERR_NOMEM;
        return;
    }

    /* Emit non-file chunk with 3 engine IDs: first (file index 0), shifted target, and dead. */
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    if (chunk != NULL && nmo_chunk_start_write(chunk) == NMO_OK &&
        nmo_chunk_write_identifier(chunk, CUSTOM_CHUNK_MGR_ID) == NMO_OK &&
        nmo_chunk_write_object_id(chunk, st->first_engine_id) == NMO_OK &&
        nmo_chunk_write_object_id(chunk, st->target_engine_id) == NMO_OK &&
        nmo_chunk_write_object_id(chunk, st->dead_engine_id) == NMO_OK &&
        nmo_chunk_write_dword(chunk, 0x12345678u) == NMO_OK) {
        nmo_chunk_close(chunk);
        st->chunk_status = nmo_engine_save_emit_manager_chunk(
            engine, CUSTOM_CHUNK_MGR_GUID, chunk, 0u, true);
    } else {
        st->chunk_status = NMO_ERR_NOMEM;
    }

    /* Verify file-mode chunk with remap_engine_ids=true is rejected. */
    nmo_chunk_t *bad_chunk = nmo_chunk_create(arena);
    if (bad_chunk != NULL) {
        bad_chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
        st->file_mode_reject_status = nmo_engine_save_emit_manager_chunk(
            engine, CUSTOM_CHUNK_MGR_GUID, bad_chunk, 0u, true);
    }

    /* Replace CKMessageManager via nmo_engine_save_emit_manager_state. */
    const char *msg_names[1] = {"CustomSaveDataMsg"};
    const nmo_messagemanager_state_t mm = {
        .message_type_count = 1u,
        .message_type_names = msg_names,
    };
    st->state_status = nmo_engine_save_emit_manager_state(
        engine, NMO_MANAGER_GUID_MESSAGE, &mm, 0u);

    nmo_arena_destroy(arena);
}

TEST(engine_export_manager, manager_save_data_behaviormanager_custom_sdk_and_no_save_hooks)
{
    static const nmo_engine_manager_desc_t custom_mgr_desc = {
        .name = "CustomSaveDataMgr",
        .guid = CUSTOM_CHUNK_MGR_GUID_INIT,
        .state_size = sizeof(custom_save_mgr_state_t),
        .save_data = custom_save_mgr_hook,
    };

    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t spacer = fixture_create(&f, NMO_CID_3DENTITY, "MgrSpacer");
    nmo_object_id_t target = fixture_create(&f, NMO_CID_3DENTITY, "MgrTarget");
    nmo_object_id_t level_scene = fixture_create(&f, NMO_CID_SCENE, "LevelScene");
    const nmo_object_id_t members[] = {spacer, target};
    install_level_with_scenes(&f, level_scene, members, NULL, NULL, 2u, NULL, 0u, NULL);

    nmo_engine_options_t eopts = nmo_engine_options_default();
    eopts.max_iterations = 1234;
    fixture_commit_nop(&f, &eopts);

    void *mgr_raw = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_register_manager(f.engine, &custom_mgr_desc, NULL, &mgr_raw));
    ASSERT_NOT_NULL(mgr_raw);
    custom_save_mgr_state_t *mst = (custom_save_mgr_state_t *)mgr_raw;
    mst->first_engine_id = f.owner_id;
    mst->target_engine_id = target;
    mst->dead_engine_id = spacer;

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));

    /* Outside SAVE_DATA, all save_emit / save_map APIs reject or return 0. */
    ASSERT_EQ(NMO_OBJECT_ID_NONE, nmo_engine_save_map_object_id(f.engine, target));
    nmo_arena_t *scratch = nmo_arena_create(NULL, 8192u);
    nmo_chunk_t *dummy = nmo_chunk_create(scratch);
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_save_emit_manager_chunk(
        f.engine, CUSTOM_CHUNK_MGR_GUID, dummy, 0u, false));
    const nmo_behaviormanager_state_t bm_probe = {.max_iterations = 500};
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_save_emit_manager_state(
        f.engine, NMO_MANAGER_GUID_BEHAVIOR, &bm_probe, 0u));

    /* Delete MgrSpacer to force ID shift before export. */
    nmo_engine_destroy_object(f.engine, spacer);

    const nmo_engine_time_settings_update_t update = {
        .has_frame = true, .has_frame_limit = true, .frame_limit = 45,
        .has_behavior = true, .has_behavior_limit = true, .behavior_limit = 30,
        .has_time_scale = true, .time_scale = 0.75f,
        .has_min_delta = true, .min_delta = 3, .has_max_delta = true, .max_delta = 80,
    };
    nmo_engine_apply_time_settings(f.engine, &update);

    /* 1. Normal export invokes custom SAVE_DATA hook and emits CKBehaviorManager. */
    nmo_document_t *mem_doc = NULL, *file_doc = NULL;
    export_save_and_reload(
        f.engine, f.ctx, NULL, "test_engine_export_scene_mgr_hooks.nmo",
        &mem_doc, &file_doc, NULL);

    ASSERT_EQ(2u, mst->save_data_calls); /* once for export_document, once for save_file */
    ASSERT_EQ(NMO_OK, mst->chunk_status);
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, mst->file_mode_reject_status);
    ASSERT_EQ(NMO_OK, mst->state_status);

    nmo_object_t *r_target = find_obj(file_doc, "MgrTarget", NMO_CID_3DENTITY);
    ASSERT_NOT_NULL(r_target);
    ASSERT_EQ(r_target->id, mst->last_mapped_id);

    const nmo_file_state_t *rfs = nmo_document_get_file_state(file_doc);
    ASSERT_NOT_NULL(rfs);
    bool found_bm = false, found_custom = false, found_mm = false;
    for (uint32_t i = 0u; i < rfs->manager_data_count; ++i) {
        const nmo_manager_data_t *md = &rfs->manager_data[i];
        if (nmo_guid_equals(md->guid, NMO_MANAGER_GUID_BEHAVIOR)) {
            nmo_chunk_t *c = nmo_chunk_clone(md->chunk, scratch);
            ASSERT_EQ(NMO_OK, nmo_chunk_start_read(c));
            nmo_behaviormanager_state_t dec_bm = {0};
            ASSERT_EQ(NMO_OK, nmo_behaviormanager_deserialize(&dec_bm, c, NULL, NULL));
            ASSERT_EQ(1234, dec_bm.max_iterations);
            found_bm = true;
        } else if (nmo_guid_equals(md->guid, CUSTOM_CHUNK_MGR_GUID)) {
            nmo_chunk_t *c = nmo_chunk_clone(md->chunk, scratch);
            ASSERT_EQ(NMO_OK, nmo_chunk_start_read(c));
            ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(c, CUSTOM_CHUNK_MGR_ID));
            nmo_object_id_t stored_first = 0u, stored_target = 0u, stored_dead = 99u;
            uint32_t magic = 0u;
            ASSERT_EQ(NMO_OK, nmo_chunk_read_object_id(c, &stored_first));
            ASSERT_EQ(NMO_OK, nmo_chunk_read_object_id(c, &stored_target));
            ASSERT_EQ(NMO_OK, nmo_chunk_read_object_id(c, &stored_dead));
            ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(c, &magic));
            ASSERT_EQ(1u, stored_first);
            ASSERT_EQ(r_target->id, stored_target);
            ASSERT_EQ(NMO_OBJECT_ID_NONE, stored_dead);
            ASSERT_EQ(0x12345678u, magic);
            found_custom = true;
        } else if (nmo_guid_equals(md->guid, NMO_MANAGER_GUID_MESSAGE)) {
            nmo_chunk_t *c = nmo_chunk_clone(md->chunk, scratch);
            ASSERT_EQ(NMO_OK, nmo_chunk_start_read(c));
            nmo_messagemanager_state_t dec_mm = {0};
            nmo_deserialize_context_t dctx = nmo_deserialize_context_create(
                scratch, NULL, NULL, 0u);
            ASSERT_EQ(NMO_OK, nmo_messagemanager_deserialize(&dec_mm, c, NULL, &dctx));
            ASSERT_EQ(1u, dec_mm.message_type_count);
            ASSERT_STR_EQ("CustomSaveDataMsg", dec_mm.message_type_names[0]);
            found_mm = true;
        }
    }
    ASSERT_TRUE(found_bm);
    ASSERT_TRUE(found_custom);
    ASSERT_TRUE(found_mm);

    /* Fresh engine with default max_iterations=0 adopts 1234 from exported file. */
    nmo_engine_t *re = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_create(file_doc, NULL, &re));
    ASSERT_EQ(1234, re->options.max_iterations);
    nmo_engine_time_settings_t saved_time;
    nmo_engine_time_settings(re, &saved_time);
    ASSERT_EQ(0x44u, saved_time.limit_options);
    ASSERT_FLOAT_EQ(45, saved_time.frame_rate_limit, 1e-5f);
    ASSERT_FLOAT_EQ(30, saved_time.behavior_rate_limit, 1e-5f);
    ASSERT_FLOAT_EQ(0.75f, saved_time.time_scale, 1e-5f);
    ASSERT_FLOAT_EQ(3, saved_time.min_delta, 1e-5f);
    ASSERT_FLOAT_EQ(80, saved_time.max_delta, 1e-5f);
    nmo_engine_destroy(re);

    /* 2. NO_SAVE_HOOKS skips custom SAVE_DATA hook but still emits CKBehaviorManager. */
    nmo_engine_export_options_t no_hooks = nmo_engine_export_options_default();
    no_hooks.flags = NMO_ENGINE_EXPORT_NO_SAVE_HOOKS;
    nmo_document_t *nh_mem = NULL, *nh_file = NULL;
    export_save_and_reload(
        f.engine, f.ctx, &no_hooks, "test_engine_export_scene_mgr_nohooks.nmo",
        &nh_mem, &nh_file, NULL);

    ASSERT_EQ(2u, mst->save_data_calls);
    const nmo_file_state_t *nh_fs = nmo_document_get_file_state(nh_file);
    ASSERT_NOT_NULL(nh_fs);
    bool nh_bm = false, nh_custom = false;
    for (uint32_t i = 0u; i < nh_fs->manager_data_count; ++i) {
        if (nmo_guid_equals(nh_fs->manager_data[i].guid, NMO_MANAGER_GUID_BEHAVIOR)) {
            nh_bm = true;
        } else if (nmo_guid_equals(nh_fs->manager_data[i].guid, CUSTOM_CHUNK_MGR_GUID)) {
            nh_custom = true;
        }
    }
    ASSERT_TRUE(nh_bm);
    ASSERT_FALSE(nh_custom);

    const char *path = NMO_TEST_SCRATCH_FILE("export_abort_existing.nmo");
    FILE *fp = fopen(path, "wb");
    ASSERT_NOT_NULL(fp);
    ASSERT_EQ(4u, fwrite("keep", 1, 4, fp));
    fclose(fp);
    mst->abort_save = true;
    ASSERT_EQ(NMO_ERR_CANT_WRITE_FILE, nmo_engine_save_file(f.engine, path, NULL, NULL, NULL));
    ASSERT_EQ(NMO_ERR_CANT_WRITE_FILE, mst->chunk_status);
    fp = fopen(path, "rb");
    ASSERT_NOT_NULL(fp);
    char bytes[5] = {0};
    ASSERT_EQ(4u, fread(bytes, 1, sizeof(bytes), fp));
    fclose(fp);
    ASSERT_STR_EQ("keep", bytes);
    mst->abort_save = false;
    mst->unknown_schema = true;
    nmo_document_t *rejected = NULL;
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_engine_export_document(f.engine, NULL, &rejected, NULL));
    ASSERT_NULL(rejected);
    ASSERT_EQ(NMO_ERR_NOT_FOUND, mst->state_status);
    mst->unknown_schema = false;
    ASSERT_EQ(NMO_OK, nmo_engine_save_file(f.engine, path, NULL, NULL, NULL));
    remove(path);

    nmo_arena_destroy(scratch);
    nmo_document_release(nh_file);
    nmo_document_release(nh_mem);
    nmo_document_release(file_doc);
    nmo_document_release(mem_doc);
    fixture_end(&f);
}

#define CUSTOM_FILE_MGR_GUID_INIT NMO_GUID_INIT(0x7c44a202u, 0x11bb22ccu)
#define CUSTOM_FILE_MGR_GUID ((nmo_guid_t)CUSTOM_FILE_MGR_GUID_INIT)
#define CUSTOM_FILE_MGR_ID 0x7c44a202u

typedef struct custom_file_mgr_state {
    nmo_object_id_t first_engine_id;
    nmo_object_id_t target_engine_id;
    nmo_object_id_t dead_engine_id;
    nmo_status_t begin_status;
    nmo_status_t emit_status;
} custom_file_mgr_state_t;

static void custom_file_mgr_save_hook(nmo_engine_t *engine, void *raw_state)
{
    custom_file_mgr_state_t *st = (custom_file_mgr_state_t *)raw_state;
    nmo_arena_t *arena = nmo_arena_create(nmo_engine_host_allocator(engine), 4096u);
    if (arena == NULL) {
        st->begin_status = NMO_ERR_NOMEM;
        return;
    }
    nmo_chunk_t *chunk = NULL;
    st->begin_status = nmo_engine_save_begin_manager_chunk(engine, arena, &chunk);
    if (st->begin_status == NMO_OK && chunk != NULL) {
        if (nmo_chunk_write_identifier(chunk, CUSTOM_FILE_MGR_ID) == NMO_OK &&
            nmo_chunk_write_object_id(
                chunk, nmo_engine_save_map_object_id(engine, st->first_engine_id)) == NMO_OK &&
            nmo_chunk_write_object_id(chunk, NMO_OBJECT_ID_NONE) == NMO_OK &&
            nmo_chunk_write_object_id(
                chunk, nmo_engine_save_map_object_id(engine, st->target_engine_id)) == NMO_OK &&
            nmo_chunk_write_object_id(
                chunk, nmo_engine_save_map_object_id(engine, st->dead_engine_id)) == NMO_OK) {
            nmo_chunk_close(chunk);
            st->emit_status = nmo_engine_save_emit_manager_chunk(
                engine, CUSTOM_FILE_MGR_GUID, chunk, 0u, false);
        } else {
            st->emit_status = NMO_ERR_NOMEM;
        }
    }
    nmo_arena_destroy(arena);
}

static void assert_file_mgr_ids(
    nmo_document_t *doc,
    nmo_arena_t *scratch,
    nmo_object_id_t expected_target)
{
    const nmo_file_state_t *fs = nmo_document_get_file_state(doc);
    ASSERT_NOT_NULL(fs);
    bool found = false;
    for (uint32_t i = 0u; i < fs->manager_data_count; ++i) {
        if (!nmo_guid_equals(fs->manager_data[i].guid, CUSTOM_FILE_MGR_GUID)) {
            continue;
        }
        nmo_chunk_t *c = nmo_chunk_clone(fs->manager_data[i].chunk, scratch);
        ASSERT_NOT_NULL(c);
        ASSERT_EQ(NMO_OK, nmo_chunk_start_read(c));
        ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(c, CUSTOM_FILE_MGR_ID));
        nmo_object_id_t got0 = 99u, got_null = 99u, got_tgt = 99u, got_dead = 99u;
        ASSERT_EQ(NMO_OK, nmo_chunk_read_object_id(c, &got0));
        ASSERT_EQ(NMO_OK, nmo_chunk_read_object_id(c, &got_null));
        ASSERT_EQ(NMO_OK, nmo_chunk_read_object_id(c, &got_tgt));
        ASSERT_EQ(NMO_OK, nmo_chunk_read_object_id(c, &got_dead));
        ASSERT_EQ(1u, got0);
        ASSERT_EQ(NMO_OBJECT_ID_NONE, got_null);
        ASSERT_EQ(expected_target, got_tgt);
        ASSERT_EQ(NMO_OBJECT_ID_NONE, got_dead);
        found = true;
    }
    ASSERT_TRUE(found);
}

TEST(engine_export_manager, review_regressions_begin_mgr_chunk_level_scene_dedup_and_objarray_ic)
{
    static const nmo_engine_manager_desc_t mgr_desc = {
        .name = "CustomFileMgr",
        .guid = CUSTOM_FILE_MGR_GUID_INIT,
        .state_size = sizeof(custom_file_mgr_state_t),
        .save_data = custom_file_mgr_save_hook,
    };

    engine_fixture_t f;
    fixture_begin(&f);
    nmo_arena_t *doc_arena = nmo_document_internal_arena(f.document);

    nmo_object_id_t spacer = fixture_create(&f, NMO_CID_3DENTITY, "RegSpacer");
    nmo_object_id_t target = fixture_create(&f, NMO_CID_3DENTITY, "RegTarget");
    nmo_object_id_t mat = fixture_create(&f, NMO_CID_MATERIAL, "DedupTexGenMat");
    nmo_object_id_t arr = fixture_create(&f, NMO_CID_DATAARRAY, "ObjArrIC");
    nmo_object_id_t level_scene = fixture_create(&f, NMO_CID_SCENE, "LevelScene");

    /* Give RegTarget a distinct file_id != runtime id to exercise CKPGUID_OBJECTARRAY IC load. */
    nmo_object_t *target_obj = nmo_object_repository_find_by_id(f.repo, target);
    ASSERT_NOT_NULL(target_obj);
    target_obj->file_id = 42u;

    /* Build a non-file DataArray IC whose CKPGUID_OBJECTARRAY parameter cell stores file_id 42. */
    nmo_dataarray_state_t arr_ic = {0};
    ASSERT_EQ(NMO_OK, nmo_dataarray_vtable.create(&arr_ic, NULL, NULL));
    arr_ic.column_count = 1u;
    arr_ic.row_count = 1u;
    arr_ic.column_formats = (nmo_dataarray_column_format_t *)nmo_arena_alloc(
        doc_arena, sizeof(*arr_ic.column_formats), _Alignof(nmo_dataarray_column_format_t));
    arr_ic.column_formats[0] = (nmo_dataarray_column_format_t){
        .name = "Objs", .type = CKARRAYTYPE_PARAMETER, .parameter_type_guid = CKPGUID_OBJECTARRAY,
    };
    arr_ic.rows = (nmo_dataarray_row_t *)nmo_arena_alloc(
        doc_arena, sizeof(*arr_ic.rows), _Alignof(nmo_dataarray_row_t));
    arr_ic.rows[0].column_count = 1u;
    arr_ic.rows[0].cells = (nmo_dataarray_cell_t *)nmo_arena_alloc(
        doc_arena, sizeof(nmo_dataarray_cell_t), _Alignof(nmo_dataarray_cell_t));
    memset(arr_ic.rows[0].cells, 0, sizeof(nmo_dataarray_cell_t));

    nmo_parameterout_state_t cell_p = {0};
    ASSERT_EQ(NMO_OK, nmo_parameterout_vtable.create(&cell_p, NULL, NULL));
    const nmo_object_id_t file_ids[1] = {42u};
    ASSERT_EQ(NMO_OK, nmo_parameter_set_object_array(&cell_p.base, doc_arena, file_ids, 1u));
    nmo_chunk_t *cell_chunk = NULL;
    make_nonfile_ic(&f, NMO_CID_PARAMETEROUT, &cell_p, &nmo_parameterout_vtable, &cell_chunk);
    nmo_parameterout_vtable.destroy(&cell_p, NULL, NULL);
    arr_ic.rows[0].cells[0].parameter.chunk = cell_chunk;

    nmo_chunk_t *arr_ic_chunk = NULL;
    make_nonfile_ic(&f, NMO_CID_DATAARRAY, &arr_ic, &nmo_dataarray_vtable, &arr_ic_chunk);
    nmo_dataarray_vtable.destroy(&arr_ic, NULL, NULL);

    const nmo_object_id_t members[] = {spacer, target, mat, arr};
    nmo_chunk_t *const ics[] = {NULL, NULL, NULL, arr_ic_chunk};
    install_level_with_scenes(&f, level_scene, members, ics, NULL, 4u, NULL, 0u, NULL);

    fixture_commit_nop(&f, NULL);

    void *mgr_raw = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_register_manager(f.engine, &mgr_desc, NULL, &mgr_raw));
    custom_file_mgr_state_t *mst = (custom_file_mgr_state_t *)mgr_raw;
    mst->first_engine_id = f.owner_id;
    mst->target_engine_id = target;
    mst->dead_engine_id = spacer;

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_SCENE_DEFAULT));

    /* Outside SAVE_DATA, nmo_engine_save_begin_manager_chunk returns NMO_ERR_INVALID_STATE. */
    nmo_arena_t *scratch = nmo_arena_create(NULL, 8192u);
    nmo_chunk_t *bad_begin = NULL;
    ASSERT_EQ(NMO_ERR_INVALID_STATE,
              nmo_engine_save_begin_manager_chunk(f.engine, scratch, &bad_begin));

    /* Spec #6: Restore DataArray IC and verify CKPGUID_OBJECTARRAY resolves file_id 42. */
    nmo_engine_restore_initial_condition(f.engine, arr);
    const eng_array_t *live_arr = (const eng_array_t *)nmo_world_get(
        f.engine->world, arr, f.engine->array_cid);
    ASSERT_NOT_NULL(live_arr);
    ASSERT_EQ(1u, live_arr->row_count);
    ASSERT_EQ(sizeof(nmo_object_id_t), live_arr->cells[0].size);
    nmo_object_id_t loaded_ref = 0u;
    memcpy(&loaded_ref, live_arr->cells[0].data, sizeof(loaded_ref));
    ASSERT_EQ(target, loaded_ref);

    /* Spec #5: Capture live texgen IC on DedupTexGenMat, then clear live texgen. */
    ASSERT_TRUE(nmo_engine_material_set_texgen(f.engine, mat, 1, 0u));
    nmo_engine_save_initial_condition(f.engine, mat);
    ASSERT_TRUE(nmo_engine_material_set_texgen(f.engine, mat, 0, 0u));

    /* Delete spacer so target ID shifts before export. */
    nmo_engine_destroy_object(f.engine, spacer);

    nmo_document_t *mem_doc = NULL, *file_doc = NULL;
    export_save_and_reload(
        f.engine, f.ctx, NULL, "test_engine_export_scene_review_regs.nmo",
        &mem_doc, &file_doc, NULL);
    ASSERT_EQ(NMO_OK, mst->begin_status);
    ASSERT_EQ(NMO_OK, mst->emit_status);

    nmo_object_t *r_target = find_obj(file_doc, "RegTarget", NMO_CID_3DENTITY);
    ASSERT_NOT_NULL(r_target);
    assert_file_mgr_ids(mem_doc, scratch, r_target->id);
    assert_file_mgr_ids(file_doc, scratch, r_target->id);

    /* Spec #5: Exactly one synthetic CKParameterLocal for DedupTexGenMat IC (not duplicated). */
    size_t local_param_count = 0u;
    nmo_object_repository_t *rrepo = nmo_document_internal_repository(file_doc);
    for (size_t i = 0u; i < nmo_object_repository_get_count(rrepo); ++i) {
        nmo_object_t *obj = nmo_object_repository_get_by_index(rrepo, i);
        if (obj != NULL && obj->class_id == NMO_CID_PARAMETERLOCAL &&
            obj->name != NULL && strcmp(obj->name, "TexGen Type") == 0) {
            local_param_count++;
        }
    }
    ASSERT_EQ(1u, local_param_count);

    nmo_arena_destroy(scratch);
    nmo_document_release(file_doc);
    nmo_document_release(mem_doc);
    fixture_end(&f);
}

static const char *resolve_manager_fixture(void *data, const char *name)
{
    (void)name;
    return data;
}

TEST(engine_export_manager, malformed_attribute_categories_abort_export)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_arena_t *arena = nmo_document_internal_arena(f.document);
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk, 0x52u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, -1));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 0));
    nmo_chunk_close(chunk);
    nmo_manager_data_t manager = {.guid = NMO_MANAGER_GUID_ATTRIBUTE, .chunk = chunk};
    nmo_document_internal_set_manager_data(f.document, &manager, 1);
    ASSERT_EQ(NMO_OK, nmo_engine_create(f.document, NULL, &f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    nmo_document_t *out = NULL;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_engine_export_document(f.engine, NULL, &out, NULL));
    ASSERT_NULL(out);
    fixture_end(&f);
}

static void check_loaded_time_limits(bool invalid_limits)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_arena_t *arena = nmo_document_internal_arena(f.document);
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk, 0x80u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(chunk, invalid_limits ? 0.0f : 50.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(chunk, invalid_limits ? -20.0f : 20.0f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(chunk, 10));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_float(chunk, 0.5f));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(chunk, 0x44u));
    if (invalid_limits) ASSERT_EQ(NMO_OK, nmo_chunk_write_float(chunk, NAN));
    nmo_chunk_close(chunk);
    nmo_manager_data_t manager = {.guid = NMO_MANAGER_GUID_TIME, .chunk = chunk};
    nmo_document_internal_set_manager_data(f.document, &manager, 1);
    char path[] = NMO_TEST_SCRATCH_FILE("legacy_time_manager.nmo");
    ASSERT_EQ(NMO_OK, nmo_document_internal_save_file(f.document, path, NULL, NULL));
    nmo_document_t *empty = nmo_document_create(f.ctx, NULL);
    ASSERT_NOT_NULL(empty);
    unsigned runs = 1;
#ifdef NMO_HAS_CHECKPOINTS
    nmo_engine_module_cache_t *cache = nmo_engine_module_cache_create(f.ctx, NULL);
    ASSERT_NOT_NULL(cache);
    runs++;
#endif
    for (unsigned i = 0; i < runs; ++i) {
        nmo_engine_t *engine = NULL;
        nmo_engine_options_t opts = nmo_engine_options_default();
        opts.max_iterations = 750;
        ASSERT_EQ(NMO_OK, nmo_engine_create(empty, &opts, &engine));
#ifdef NMO_HAS_CHECKPOINTS
        if (i == 1) ASSERT_EQ(NMO_OK, nmo_engine_set_module_cache(engine, cache));
#endif
        nmo_engine_set_file_resolver(engine, resolve_manager_fixture, path);
        nmo_engine_apply_time_settings(engine, &(nmo_engine_time_settings_update_t){
            .has_min_delta = true, .min_delta = 7,
        });
        nmo_engine_time_settings_t before;
        nmo_engine_time_settings(engine, &before);
        ASSERT_EQ(NMO_OK, nmo_engine_load(engine, "time", false, NULL));
        nmo_engine_time_settings_t settings;
        nmo_engine_time_settings(engine, &settings);
        ASSERT_FLOAT_EQ(invalid_limits ? before.frame_rate_limit : 50.0f, settings.frame_rate_limit, 1e-5f);
        ASSERT_FLOAT_EQ(invalid_limits ? before.behavior_rate_limit : 20.0f, settings.behavior_rate_limit, 1e-5f);
        ASSERT_FLOAT_EQ(7, settings.min_delta, 1e-5f);
        ASSERT_FLOAT_EQ(100, settings.max_delta, 1e-5f);
        ASSERT_FLOAT_EQ(0.5f, settings.time_scale, 1e-5f);
        nmo_engine_destroy(engine);
    }
#ifdef NMO_HAS_CHECKPOINTS
    nmo_engine_module_cache_destroy(cache);
#endif
    nmo_document_release(empty);
    remove(path);
    fixture_end(&f);
}

TEST(engine_export_manager, legacy_and_invalid_time_limits_preserve_current_settings)
{
    check_loaded_time_limits(false);
    check_loaded_time_limits(true);
}

#ifdef NMO_HAS_CHECKPOINTS
static nmo_engine_checkpoint_t *init_root;
static nmo_status_t init_capture_status, init_restore_status;

static void try_checkpoint_in_init(nmo_engine_t *e, void *state)
{
    nmo_engine_checkpoint_t *image = NULL;
    init_capture_status = nmo_engine_checkpoint_capture(e, 0, &image);
    nmo_engine_checkpoint_destroy(image);
    init_restore_status = nmo_engine_checkpoint_restore(e, init_root);
    (void)state;
}

TEST(engine_export_manager, registration_is_not_a_checkpoint_boundary)
{
    static const nmo_engine_manager_desc_t desc = {
        .name = "Register", .state_size = sizeof(int), .init = try_checkpoint_in_init
    };
    engine_fixture_t f;
    fixture_begin(&f);
    f.region_capacity = 8u * 1024u * 1024u;
    fixture_commit_nop(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, 0, &init_root));
    void *state = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_register_manager(f.engine, &desc, NULL, &state));
    bool registered = state && state == nmo_engine_manager_state(f.engine, &desc);
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, init_root));
    nmo_engine_checkpoint_destroy(init_root);
    init_root = NULL;
    fixture_end(&f);
    ASSERT_EQ(NMO_ERR_INVALID_STATE, init_capture_status);
    ASSERT_EQ(NMO_ERR_INVALID_STATE, init_restore_status);
    ASSERT_TRUE(registered);
}

static int manager_refs;

static void init_reference(nmo_engine_t *e, void *state)
{
    (void)e;
    (void)state;
    ++manager_refs;
}

static void destroy_reference(nmo_engine_t *e, void *state)
{
    (void)e;
    (void)state;
    --manager_refs;
}

static void *manager_reference(const nmo_engine_t *e, const void *state)
{
    (void)e;
    (void)state;
    return &manager_refs;
}

static bool retain_reference(void *data)
{
    ++*(int *)data;
    return true;
}

static void release_reference(void *data)
{
    --*(int *)data;
}

TEST(engine_export_manager, restore_across_shared_manager_registration)
{
    static const nmo_engine_manager_desc_t desc = {
        .name = "Reference", .state_size = sizeof(int), .init = init_reference,
        .destroy = destroy_reference, .checkpoint_shared = manager_reference,
        .retain_shared = retain_reference, .release_shared = release_reference
    };
    static const nmo_engine_manager_desc_t other = {.name = "Other", .state_size = sizeof(int)};
    engine_fixture_t f;
    fixture_begin(&f);
    f.region_capacity = 8u * 1024u * 1024u;
    fixture_commit_nop(&f, NULL);
    nmo_engine_t *e = f.engine;
    ASSERT_EQ(NMO_OK, nmo_engine_start(e, NMO_ENGINE_START_ALL));
    nmo_engine_checkpoint_t *a = NULL, *b = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(e, 0, &a));
    ASSERT_EQ(NMO_OK, nmo_engine_register_manager(e, &desc, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(e, 0, &b));
    ASSERT_EQ(2, manager_refs);
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(e, a));
    ASSERT_EQ(1, manager_refs);
    /* Reuse the rolled-back adapter's storage before reading the newer image. */
    ASSERT_EQ(NMO_OK, nmo_engine_register_manager(e, &other, NULL, NULL));
    (void)nmo_engine_checkpoint_stats(b);
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(e, b));
    ASSERT_NOT_NULL(nmo_engine_manager_state(e, &desc));
    ASSERT_EQ(2, manager_refs);
    nmo_engine_checkpoint_destroy(b);
    nmo_engine_checkpoint_destroy(a);
    ASSERT_EQ(1, manager_refs);
    ASSERT_EQ(NMO_OK, nmo_engine_step(e, 16.0f));
    fixture_end(&f);
    ASSERT_EQ(0, manager_refs);
}
#endif

TEST_MAIN_BEGIN()
#ifdef NMO_HAS_CHECKPOINTS
    REGISTER_TEST(engine_export_manager, registration_is_not_a_checkpoint_boundary);
    REGISTER_TEST(engine_export_manager, restore_across_shared_manager_registration);
#endif
    REGISTER_TEST(engine_export_manager, manager_save_data_behaviormanager_custom_sdk_and_no_save_hooks);
    REGISTER_TEST(engine_export_manager, review_regressions_begin_mgr_chunk_level_scene_dedup_and_objarray_ic);
    REGISTER_TEST(engine_export_manager, malformed_attribute_categories_abort_export);
    REGISTER_TEST(engine_export_manager, legacy_and_invalid_time_limits_preserve_current_settings);
TEST_MAIN_END()
