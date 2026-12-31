/**
 * @file test_engine_export.c
 * @brief Unit tests for nmo_engine_export.h (engine -> document export & save).
 */

#include "engine_fixture.h"
#include "../../src/engine/kernel/entity3d/transform.h"

#include "document/nmo_document_build.h"
#include "document/nmo_document_file_state.h"
#include "document/nmo_document_load.h"
#include "document/nmo_document_objects.h"
#include "document/nmo_document_save.h"
#include "engine/nmo_engine_export.h"
#include "engine/sdk/nmo_engine_material.h"
#include "engine/sdk/nmo_engine_time.h"
#include "object/builtin/nmo_timemanager_schemas.h"
#include "object/nmo_manager_guids.h"
#include "object/builtin/nmo_material_schemas.h"
#include "object/nmo_object_system.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_group_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameterin_schemas.h"
#include "type/nmo_type_guids.h"

#include <stdio.h>
#include <string.h>

#define EXPORT_GUID_NOP NMO_GUID(0x302561c4u, 0x0d282980u)
#define EXPORT_UNMODELED_CID 0x77771234u

static const char *resolve_scratch_file(void *user_data, const char *name)
{
    static char path[512];
    (void)user_data;
    int len = snprintf(path, sizeof(path), "%s/%s", NMO_TEST_SCRATCH_DIR, name);
    return len > 0 && (size_t)len < sizeof(path) ? path : NULL;
}

TEST(engine_export, roundtrip_world_mutations_and_guard_immutability)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t child_id = fixture_create(&f, NMO_CID_3DENTITY, "ChildEntity");
    ASSERT_TRUE(child_id != 0u);
    nmo_object_id_t nop = fixture_block(&f, EXPORT_GUID_NOP, "GraphNode");
    ASSERT_TRUE(nop != 0u);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, nop, 0u), 0u);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    ASSERT_EQ(NMO_OK, eng_set_object_name(f.engine, f.owner_id, "MutatedOwner"));

    float child_matrix[16];
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, child_id, child_matrix));
    child_matrix[12] = 77.25f;
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, child_id, child_matrix, false));
    ASSERT_TRUE(eng_entity_set_parent(
        f.engine, eng_entity_index(f.engine, child_id),
        eng_entity_index(f.engine, f.owner_id), true));

    /* Guard document stays untouched while engine holds live changes */
    ASSERT_STR_EQ("Owner", nmo_document_object_name(f.engine_document, f.owner_id));

    nmo_document_t *exported = NULL;
    nmo_engine_export_stats_t stats = {0};
    ASSERT_EQ(NMO_OK, nmo_engine_export_document(f.engine, NULL, &exported, &stats));
    ASSERT_NOT_NULL(exported);
    ASSERT_TRUE(stats.exported_objects >= 4u);
    ASSERT_EQ(stats.exported_objects, nmo_document_object_count(exported));

    const char *save_path = NMO_TEST_SCRATCH_FILE("test_engine_export_roundtrip.nmo");
    remove(save_path);
    nmo_engine_export_stats_t save_stats = {0};
    ASSERT_EQ(NMO_OK, nmo_engine_save_file(f.engine, save_path, NULL, NULL, &save_stats));
    ASSERT_EQ(stats.exported_objects, save_stats.exported_objects);
    nmo_document_release(exported);

    /* Reload saved file into a fresh document and engine */
    nmo_document_t *reloaded = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_load_file(f.ctx, save_path, NULL, &reloaded));
    ASSERT_EQ(stats.exported_objects, nmo_document_object_count(reloaded));

    nmo_object_t *reloaded_owner = nmo_object_repository_find_by_name(
        nmo_document_internal_repository(reloaded), "MutatedOwner");
    ASSERT_NOT_NULL(reloaded_owner);
    nmo_object_t *reloaded_child = nmo_object_repository_find_by_name(
        nmo_document_internal_repository(reloaded), "ChildEntity");
    ASSERT_NOT_NULL(reloaded_child);
    const nmo_3dentity_state_t *reloaded_state =
        (const nmo_3dentity_state_t *)nmo_object_get_state(reloaded_child);
    ASSERT_NOT_NULL(reloaded_state);
    ASSERT_FLOAT_EQ(77.25f, reloaded_state->world_matrix[12], 1e-5f);
    ASSERT_EQ(reloaded_owner->id, nmo_ref_runtime_id(&reloaded_state->parent));

    nmo_engine_t *reloaded_engine = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_create(reloaded, NULL, &reloaded_engine));
    ASSERT_EQ(NMO_OK, nmo_bb_virtools_register(reloaded_engine));
    ASSERT_EQ(NMO_OK, nmo_engine_start(reloaded_engine, NMO_ENGINE_START_ALL));
    ASSERT_TRUE(nmo_engine_script_count(reloaded_engine) >= 1);

    nmo_engine_destroy(reloaded_engine);
    nmo_document_release(reloaded);
    remove(save_path);
    fixture_end(&f);
}

TEST(engine_export, filters_dynamic_objects_by_default_and_includes_on_flag)
{
    engine_fixture_t f;
    fixture_begin(&f);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));

    nmo_object_id_t dyn_id = eng_create_runtime_object(f.engine, NMO_CID_3DENTITY, "DynamicEntity");
    ASSERT_TRUE(dyn_id != 0u);
    eng_mark_dynamic(f.engine, dyn_id);

    nmo_object_id_t static_id =
        eng_create_runtime_object(f.engine, NMO_CID_3DENTITY, "StaticRuntimeEntity");
    ASSERT_TRUE(static_id != 0u);

    /* Default: dynamic object excluded, IDs compacted cleanly */
    nmo_document_t *doc_default = NULL;
    nmo_engine_export_stats_t stats_default = {0};
    ASSERT_EQ(NMO_OK, nmo_engine_export_document(f.engine, NULL, &doc_default, &stats_default));
    ASSERT_EQ(1u, stats_default.skipped_dynamic);
    nmo_object_repository_t *repo_def = nmo_document_internal_repository(doc_default);
    ASSERT_NULL(nmo_object_repository_find_by_name(repo_def, "DynamicEntity"));
    ASSERT_NOT_NULL(nmo_object_repository_find_by_name(repo_def, "StaticRuntimeEntity"));
    const size_t n_def = nmo_document_object_count(doc_default);
    ASSERT_EQ(stats_default.exported_objects, n_def);
    for (size_t i = 0u; i < n_def; ++i) {
        ASSERT_EQ((nmo_object_id_t)(i + 1u), nmo_document_object_at(doc_default, i));
    }
    nmo_document_release(doc_default);

    /* With NMO_ENGINE_EXPORT_INCLUDE_DYNAMIC: dynamic object included */
    nmo_engine_export_options_t opts = nmo_engine_export_options_default();
    opts.flags = NMO_ENGINE_EXPORT_INCLUDE_DYNAMIC;
    nmo_document_t *doc_inc = NULL;
    nmo_engine_export_stats_t stats_inc = {0};
    ASSERT_EQ(NMO_OK, nmo_engine_export_document(f.engine, &opts, &doc_inc, &stats_inc));
    ASSERT_EQ(0u, stats_inc.skipped_dynamic);
    ASSERT_EQ(n_def + 1u, stats_inc.exported_objects);
    ASSERT_NOT_NULL(nmo_object_repository_find_by_name(
        nmo_document_internal_repository(doc_inc), "DynamicEntity"));
    nmo_document_release(doc_inc);

    fixture_end(&f);
}

TEST(engine_export, merges_multiple_modules_preserving_deps_and_included_files)
{
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){.data_dir = NMO_TEST_DATA_DIR});
    ASSERT_NOT_NULL(ctx);

    const char *sec_name = "merge_extra_module.nmo";
    const char *sec_path = NMO_TEST_SCRATCH_FILE("merge_extra_module.nmo");
    const char *out_path = NMO_TEST_SCRATCH_FILE("merge_combined.nmo");
    remove(sec_path);
    remove(out_path);

    const nmo_guid_t shared_dep = NMO_GUID(0x11112222u, 0x33334444u);
    const nmo_guid_t primary_dep = NMO_GUID(0x55556666u, 0x77778888u);

    /* Build secondary file */
    {
        nmo_document_builder_t *b = NULL;
        ASSERT_EQ(NMO_OK, nmo_document_builder_create(ctx, NULL, 0u, &b));
        ASSERT_EQ(NMO_OK, nmo_document_builder_set_file_info(b, &(nmo_file_info_t){
            .file_version = NMO_FILE_VERSION_8,
            .ck_version = 0x13022002u,
        }));
        ASSERT_EQ(NMO_OK, nmo_document_builder_add_plugin_dep(b, (nmo_plugin_dep_t){
            .guid = shared_dep,
            .category = NMO_PLUGIN_BEHAVIOR_DLL,
            .version = 0x00050000u,
        }));
        const nmo_document_build_object_desc_t extra_desc = {
            .id = 1u,
            .class_id = NMO_CID_3DENTITY,
            .name = "SecondaryEntity",
            .file_id = 1u,
        };
        ASSERT_EQ(NMO_OK, nmo_document_builder_add_object(b, &extra_desc, NULL, NULL));
        const nmo_object_id_t owners[] = {1u};
        const char data[] = "secondary-blob";
        ASSERT_EQ(NMO_OK, nmo_document_builder_add_included_file(
            b, "extra.dat", data, (uint32_t)strlen(data), &(nmo_included_file_metadata_t){
                .owner_ids = owners,
                .owner_count = 1u,
            }));
        nmo_document_t *sec_doc = NULL;
        ASSERT_EQ(NMO_OK, nmo_document_builder_finish(b, &sec_doc, NULL));
        nmo_document_builder_destroy(b);
        ASSERT_EQ(NMO_OK, nmo_document_save_file(sec_doc, sec_path, NULL));
        nmo_document_release(sec_doc);
    }

    /* Build primary document */
    nmo_document_t *primary = NULL;
    {
        nmo_document_builder_t *b = NULL;
        ASSERT_EQ(NMO_OK, nmo_document_builder_create(ctx, NULL, 0u, &b));
        ASSERT_EQ(NMO_OK, nmo_document_builder_set_file_info(b, &(nmo_file_info_t){
            .file_version = NMO_FILE_VERSION_8,
            .ck_version = 0x13022002u,
        }));
        ASSERT_EQ(NMO_OK, nmo_document_builder_add_plugin_dep(b, (nmo_plugin_dep_t){
            .guid = shared_dep,
            .category = NMO_PLUGIN_BEHAVIOR_DLL,
            .version = 0x00020000u,
        }));
        ASSERT_EQ(NMO_OK, nmo_document_builder_add_plugin_dep(b, (nmo_plugin_dep_t){
            .guid = primary_dep,
            .category = NMO_PLUGIN_MANAGER_DLL,
            .version = 0x00010000u,
        }));
        const nmo_document_build_object_desc_t prim_desc = {
            .id = 1u,
            .class_id = NMO_CID_3DENTITY,
            .name = "PrimaryEntity",
            .file_id = 1u,
        };
        ASSERT_EQ(NMO_OK, nmo_document_builder_add_object(b, &prim_desc, NULL, NULL));
        const nmo_object_id_t owners[] = {1u};
        const char data[] = "primary-blob";
        ASSERT_EQ(NMO_OK, nmo_document_builder_add_included_file(
            b, "primary.dat", data, (uint32_t)strlen(data), &(nmo_included_file_metadata_t){
                .owner_ids = owners,
                .owner_count = 1u,
            }));
        ASSERT_EQ(NMO_OK, nmo_document_builder_finish(b, &primary, NULL));
        nmo_document_builder_destroy(b);
    }

    nmo_engine_t *engine = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_create(primary, NULL, &engine));
    ASSERT_EQ(NMO_OK, nmo_engine_start(engine, NMO_ENGINE_START_NONE));
    nmo_engine_set_file_resolver(engine, resolve_scratch_file, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_load(engine, sec_name, true, NULL));

    nmo_document_t *exported_mem = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_export_document(engine, NULL, &exported_mem, NULL));
    const nmo_file_state_t *mem_fs = nmo_document_get_file_state(exported_mem);
    ASSERT_NOT_NULL(mem_fs);
    ASSERT_EQ(2u, mem_fs->plugin_dep_count);
    ASSERT_EQ(0x00020000u, mem_fs->plugin_deps[0].version);
    nmo_document_release(exported_mem);

    nmo_engine_export_stats_t stats = {0};
    ASSERT_EQ(NMO_OK, nmo_engine_save_file(engine, out_path, NULL, NULL, &stats));
    ASSERT_EQ(2u, stats.exported_objects);
    ASSERT_EQ(2u, stats.plugin_deps);
    ASSERT_EQ(2u, stats.included_files);

    nmo_document_t *merged = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, out_path, NULL, &merged));
    ASSERT_EQ(2u, nmo_document_object_count(merged));
    nmo_object_repository_t *mrepo = nmo_document_internal_repository(merged);
    ASSERT_NOT_NULL(nmo_object_repository_find_by_name(mrepo, "PrimaryEntity"));
    ASSERT_NOT_NULL(nmo_object_repository_find_by_name(mrepo, "SecondaryEntity"));

    const nmo_file_state_t *mfs = nmo_document_get_file_state(merged);
    ASSERT_EQ(2u, mfs->plugin_dep_count);
    ASSERT_TRUE(nmo_guid_equals(shared_dep, mfs->plugin_deps[0].guid));
    ASSERT_TRUE(nmo_guid_equals(primary_dep, mfs->plugin_deps[1].guid));

    uint32_t inc_count = 0u;
    const nmo_included_file_t *incs = nmo_document_get_included_files(merged, &inc_count);
    ASSERT_EQ(2u, inc_count);
    ASSERT_STR_EQ("primary.dat", incs[0].name);
    ASSERT_STR_EQ("extra.dat", incs[1].name);

    /* Boot merged document in fresh engine */
    nmo_engine_t *fresh = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_create(merged, NULL, &fresh));
    ASSERT_EQ(NMO_OK, nmo_engine_start(fresh, NMO_ENGINE_START_NONE));
    ASSERT_TRUE(nmo_engine_object_named(fresh, "PrimaryEntity", NMO_CID_3DENTITY) != 0u);
    ASSERT_TRUE(nmo_engine_object_named(fresh, "SecondaryEntity", NMO_CID_3DENTITY) != 0u);

    nmo_engine_destroy(fresh);
    nmo_document_release(merged);
    nmo_engine_destroy(engine);
    nmo_document_release(primary);
    remove(sec_path);
    remove(out_path);
    nmo_context_release(ctx);
}

typedef struct hook_trace {
    nmo_engine_t *engine;
    uint32_t events[16];
    size_t count;
    bool check_reentrant;
    nmo_status_t reentrant_status;
    bool reentrant_nested_null;
    bool abort_on_id_map;
} hook_trace_t;

static int hook_block_cb(nmo_engine_block_t *block, uint32_t message)
{
    hook_trace_t *tr = (hook_trace_t *)nmo_engine_block_user_data(block);
    if (message == NMO_ENGINE_MSG_PRESAVE) {
        tr->events[tr->count++] = 2u;
    } else if (message == NMO_ENGINE_MSG_POSTSAVE) {
        tr->events[tr->count++] = 4u;
        nmo_engine_apply_time_settings(tr->engine, &(nmo_engine_time_settings_update_t){
            .has_time_scale = true, .time_scale = 2.0f,
        });
    }
    return NMO_ENGINE_BR_OK;
}

static void hook_mgr_pre(nmo_engine_t *engine, void *state)
{
    (void)engine;
    hook_trace_t *tr = *(hook_trace_t **)state;
    tr->events[tr->count++] = 1u;
}

static void hook_mgr_data(nmo_engine_t *engine, void *state)
{
    (void)engine;
    hook_trace_t *tr = *(hook_trace_t **)state;
    tr->events[tr->count++] = 5u;
}

static void hook_mgr_post(nmo_engine_t *engine, void *state)
{
    (void)engine;
    hook_trace_t *tr = *(hook_trace_t **)state;
    tr->events[tr->count++] = 6u;
}

static nmo_status_t hook_id_map_cb(
    void *user_data,
    const nmo_engine_export_id_entry_t *entries,
    size_t count)
{
    hook_trace_t *tr = (hook_trace_t *)user_data;
    tr->events[tr->count++] = 3u;
    if (tr->check_reentrant) {
        nmo_document_t *nested = NULL;
        tr->reentrant_status = nmo_engine_export_document(tr->engine, NULL, &nested, NULL);
        tr->reentrant_nested_null = (nested == NULL);
        if (nested != NULL) {
            nmo_document_release(nested);
        }
    }
    (void)entries;
    (void)count;
    return tr->abort_on_id_map ? NMO_ERR_CANCELLED : NMO_OK;
}

TEST(engine_export, preserves_save_hook_order_on_id_map_and_no_save_hooks_snapshot)
{
    engine_fixture_t f;
    fixture_begin(&f);
    hook_trace_t tr = {0};
    fixture_create(&f, NMO_CID_LEVEL, "Level");
    ASSERT_TRUE(fixture_block(&f, EXPORT_GUID_NOP, "HookBlock") != 0u);
    fixture_commit(&f, NULL);

    tr.engine = f.engine;
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &(nmo_engine_block_desc_t){
        .guid = EXPORT_GUID_NOP,
        .name = "HookBlock",
        .callback = hook_block_cb,
        .user_data = &tr,
    }));
    ASSERT_EQ(NMO_OK, nmo_engine_configure_block_callback(
        f.engine, EXPORT_GUID_NOP,
        NMO_ENGINE_CB_PRESAVE | NMO_ENGINE_CB_POSTSAVE, NULL));

    void *mgr_state = NULL;
    ASSERT_EQ(NMO_OK, eng_add_manager(f.engine, &(eng_manager_desc_t){
        .name = "ExportHookMgr",
        .guid = NMO_GUID_INIT(0x75427b91u, 0x723451c2u),
        .state_size = sizeof(hook_trace_t *),
        .pre_save = hook_mgr_pre,
        .save_data = hook_mgr_data,
        .post_save = hook_mgr_post,
    }, &mgr_state));
    *(hook_trace_t **)mgr_state = &tr;

    /* Before start: default export rejected, NO_SAVE_HOOKS snapshot succeeds without hooks */
    nmo_document_t *doc = NULL;
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_export_document(f.engine, NULL, &doc, NULL));
    ASSERT_NULL(doc);

    nmo_engine_export_options_t snap_opts = nmo_engine_export_options_default();
    snap_opts.flags = NMO_ENGINE_EXPORT_NO_SAVE_HOOKS;
    ASSERT_EQ(NMO_OK, nmo_engine_export_document(f.engine, &snap_opts, &doc, NULL));
    ASSERT_NOT_NULL(doc);
    ASSERT_EQ(0u, tr.count);
    nmo_document_release(doc);
    doc = NULL;

    /* Started: hooks execute in exact Virtools sequence around on_id_map */
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    nmo_engine_export_options_t opts = nmo_engine_export_options_default();
    opts.on_id_map = hook_id_map_cb;
    opts.on_id_map_user_data = &tr;
    tr.check_reentrant = true;
    ASSERT_EQ(NMO_OK, nmo_engine_export_document(f.engine, &opts, &doc, NULL));
    ASSERT_EQ(NMO_ERR_INVALID_STATE, tr.reentrant_status);
    ASSERT_TRUE(tr.reentrant_nested_null);
    ASSERT_NOT_NULL(doc);
    const uint32_t expected[] = {1u, 2u, 3u, 4u, 5u, 6u};
    ASSERT_EQ(sizeof(expected) / sizeof(*expected), tr.count);
    ASSERT_EQ(0, memcmp(expected, tr.events, sizeof(expected)));
    const nmo_file_state_t *fs = nmo_document_get_file_state(doc);
    nmo_chunk_t *time = NULL;
    for (uint32_t i = 0; i < fs->manager_data_count; ++i) {
        if (nmo_guid_equals(fs->manager_data[i].guid, NMO_MANAGER_GUID_TIME)) {
            time = fs->manager_data[i].chunk;
        }
    }
    ASSERT_NOT_NULL(time);
    ASSERT_EQ(NMO_CID_OBJECT, time->class_id);
    nmo_timemanager_state_t settings = {0};
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(time));
    ASSERT_EQ(NMO_OK, nmo_timemanager_read(time, &settings));
    ASSERT_FLOAT_EQ(2.0f, settings.time_scale, 1e-6f);
    nmo_document_release(doc);
    doc = NULL;

    /* Abort inside on_id_map skips SAVE_DATA, cleans up cleanly */
    tr.count = 0u;
    tr.check_reentrant = false;
    tr.abort_on_id_map = true;
    ASSERT_EQ(NMO_ERR_CANCELLED, nmo_engine_export_document(f.engine, &opts, &doc, NULL));
    ASSERT_NULL(doc);
    const uint32_t aborted[] = {1u, 2u, 3u, 4u, 6u};
    ASSERT_EQ(sizeof(aborted) / sizeof(*aborted), tr.count);
    ASSERT_EQ(0, memcmp(aborted, tr.events, sizeof(aborted)));

    /* Failed engine: default export rejected, NO_SAVE_HOOKS snapshot still succeeds */
    f.engine->failed = true;
    tr.count = 0u;
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_export_document(f.engine, NULL, &doc, NULL));
    ASSERT_NULL(doc);
    ASSERT_EQ(NMO_OK, nmo_engine_export_document(f.engine, &snap_opts, &doc, NULL));
    ASSERT_NOT_NULL(doc);
    ASSERT_EQ(0u, tr.count);
    nmo_document_release(doc);

    fixture_end(&f);
}

TEST(engine_export, handles_unmodeled_passthrough_opaque_shift_and_missing_chunks)
{
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){.data_dir = NMO_TEST_DATA_DIR});
    ASSERT_NOT_NULL(ctx);

    const char *raw_path = NMO_TEST_SCRATCH_FILE("export_unmodeled.nmo");
    remove(raw_path);

    /* Create file containing [0] modeled CK3dEntity and [1] unmodeled opaque file-mode chunk */
    {
        nmo_document_builder_t *b = NULL;
        ASSERT_EQ(NMO_OK, nmo_document_builder_create(ctx, NULL, 0u, &b));
        ASSERT_EQ(NMO_OK, nmo_document_builder_set_file_info(b, &(nmo_file_info_t){
            .file_version = NMO_FILE_VERSION_8,
            .ck_version = 0x13022002u,
        }));
        ASSERT_EQ(NMO_OK, nmo_document_builder_add_object(b, &(nmo_document_build_object_desc_t){
            .id = 1u,
            .class_id = NMO_CID_3DENTITY,
            .name = "ModeledEntity",
            .file_id = 1u,
        }, NULL, NULL));

        nmo_chunk_t *opaque = nmo_chunk_create(nmo_document_builder_get_arena(b));
        ASSERT_NOT_NULL(opaque);
        opaque->class_id = EXPORT_UNMODELED_CID;
        opaque->chunk_options |= NMO_CHUNK_OPTION_FILE;
        ASSERT_EQ(NMO_OK, nmo_chunk_start_write(opaque));
        ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(opaque, 0xCAFEBABEu));
        nmo_chunk_close(opaque);

        const nmo_document_build_object_desc_t raw_desc = {
            .id = 2u,
            .class_id = EXPORT_UNMODELED_CID,
            .name = "UnmodeledOpaque",
            .file_id = 2u,
        };
        ASSERT_EQ(NMO_OK, nmo_document_builder_add_object_chunk(
            b, &raw_desc, opaque, NMO_DOCUMENT_BUILD_CHUNK_SELF_CONTAINED, NULL));

        nmo_document_t *raw_doc = NULL;
        ASSERT_EQ(NMO_OK, nmo_document_builder_finish(b, &raw_doc, NULL));
        nmo_document_builder_destroy(b);
        ASSERT_EQ(NMO_OK, nmo_document_save_file(raw_doc, raw_path, NULL));
        nmo_document_release(raw_doc);
    }

    /* Case 1: chunks kept -> identity OK; shift fails unless ALLOW_OPAQUE_CHUNK_SHIFT */
    nmo_document_t *doc_kept = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, raw_path, NULL, &doc_kept));
    nmo_engine_t *eng_kept = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_create(doc_kept, NULL, &eng_kept));
    ASSERT_EQ(NMO_OK, nmo_engine_start(eng_kept, NMO_ENGINE_START_NONE));

    nmo_document_t *out = NULL;
    nmo_engine_export_stats_t stats = {0};
    ASSERT_EQ(NMO_OK, nmo_engine_export_document(eng_kept, NULL, &out, &stats));
    ASSERT_EQ(1u, stats.raw_chunk_objects);
    ASSERT_EQ(0u, stats.unremappable_raw_chunks);
    nmo_document_release(out);
    out = NULL;

    /* Destroy entity [0] so unmodeled [1] shifts to index 0 */
    nmo_engine_destroy_object(eng_kept, 1u);
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_engine_export_document(eng_kept, NULL, &out, &stats));
    ASSERT_NULL(out);
    ASSERT_EQ(1u, stats.unremappable_raw_chunks);

    nmo_engine_export_options_t allow_opts = nmo_engine_export_options_default();
    allow_opts.flags = NMO_ENGINE_EXPORT_ALLOW_OPAQUE_CHUNK_SHIFT;
    ASSERT_EQ(NMO_OK, nmo_engine_export_document(eng_kept, &allow_opts, &out, &stats));
    ASSERT_NOT_NULL(out);
    ASSERT_EQ(1u, stats.unremappable_raw_chunks);
    ASSERT_EQ(1u, stats.exported_objects);
    nmo_document_release(out);
    out = NULL;

    nmo_engine_destroy(eng_kept);
    nmo_document_release(doc_kept);

    /* Case 2: loaded with NMO_LOAD_DISCARD_CHUNKS -> fails by default, skips with SKIP_UNMODELED */
    nmo_load_options_t discard_opts = nmo_load_options_default();
    discard_opts.flags |= NMO_LOAD_DISCARD_CHUNKS;
    nmo_document_t *doc_discard = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, raw_path, &discard_opts, &doc_discard));
    nmo_engine_t *eng_discard = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_create(doc_discard, NULL, &eng_discard));
    ASSERT_EQ(NMO_OK, nmo_engine_start(eng_discard, NMO_ENGINE_START_NONE));

    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_export_document(eng_discard, NULL, &out, &stats));
    ASSERT_NULL(out);
    ASSERT_EQ(1u, stats.skipped_unmodeled);
    ASSERT_EQ(2u, stats.first_skipped_id);
    ASSERT_EQ(EXPORT_UNMODELED_CID, stats.first_skipped_class_id);

    nmo_engine_export_options_t skip_opts = nmo_engine_export_options_default();
    skip_opts.flags = NMO_ENGINE_EXPORT_SKIP_UNMODELED;
    ASSERT_EQ(NMO_OK, nmo_engine_export_document(eng_discard, &skip_opts, &out, &stats));
    ASSERT_NOT_NULL(out);
    ASSERT_EQ(1u, stats.skipped_unmodeled);
    ASSERT_EQ(1u, stats.exported_objects);
    nmo_document_release(out);

    nmo_engine_destroy(eng_discard);
    nmo_document_release(doc_discard);
    remove(raw_path);
    nmo_context_release(ctx);
}

#ifdef NMO_HAS_CHECKPOINTS
TEST(engine_export, checkpoint_region_detachment_survives_restore_and_destroy_under_asan)
{
    engine_fixture_t f;
    fixture_begin(&f);
    f.region_capacity = 2u * 1024u * 1024u;
    nmo_object_id_t member_id = fixture_create(&f, NMO_CID_3DENTITY, "GroupMember");
    nmo_object_id_t group_id = fixture_create(&f, NMO_CID_GROUP, "RegionGroup");
    ASSERT_TRUE(member_id != 0u && group_id != 0u);
    nmo_group_state_t *group = (nmo_group_state_t *)fixture_state(&f, group_id);
    ASSERT_NOT_NULL(group);
    group->has_group_data = 1u;
    nmo_ref_t *slot = NULL;
    ASSERT_EQ(NMO_OK, nmo_array_extend(&group->object_ids, 1u, (void **)&slot));
    *slot = nmo_ref_from_id(member_id);

    fixture_commit(&f, NULL);
    fixture_attach_stub_checkpoint_provider(&f);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));

    nmo_engine_checkpoint_t *ckpt = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, 0u, &ckpt));
    ASSERT_NOT_NULL(ckpt);

    /* Export with options == NULL (must default to host_allocator + destination copy allocator) */
    nmo_document_t *exported = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_export_document(f.engine, NULL, &exported, NULL));
    ASSERT_NOT_NULL(exported);

    /* Rollback checkpoint and tear down engine + runtime_region completely */
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, ckpt));
    nmo_engine_checkpoint_destroy(ckpt);
    fixture_end(&f);

    /* Exported document's group and arrays must still be intact and writable under ASan */
    nmo_object_t *exp_group = nmo_object_repository_find_by_name(
        nmo_document_internal_repository(exported), "RegionGroup");
    ASSERT_NOT_NULL(exp_group);
    nmo_group_state_t *exp_state = (nmo_group_state_t *)nmo_object_get_state(exp_group);
    ASSERT_NOT_NULL(exp_state);
    ASSERT_EQ(1u, exp_state->object_ids.count);

    nmo_ref_t *extra = NULL;
    ASSERT_EQ(NMO_OK, nmo_array_extend(&exp_state->object_ids, 1u, (void **)&extra));
    *extra = nmo_ref_from_id(exp_group->id);

    const char *save_path = NMO_TEST_SCRATCH_FILE("test_engine_export_region_detached.nmo");
    remove(save_path);
    ASSERT_EQ(NMO_OK, nmo_document_save_file(exported, save_path, NULL));
    nmo_document_release(exported);
    remove(save_path);
}
#endif

TEST(engine_export, exports_runtime_created_parameters)
{
    engine_fixture_t f;
    fixture_begin(&f);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));

    nmo_object_id_t int_id = eng_create_runtime_object(
        f.engine, NMO_CID_PARAMETERLOCAL, "RuntimeInt");
    nmo_object_id_t str_id = eng_create_runtime_object(
        f.engine, NMO_CID_PARAMETERLOCAL, "RuntimeStr");
    nmo_object_id_t in_id = eng_create_runtime_object(
        f.engine, NMO_CID_PARAMETERIN, "RuntimeIn");
    ASSERT_TRUE(int_id != 0u && str_id != 0u && in_id != 0u);

    nmo_parameter_state_t *int_st =
        (nmo_parameter_state_t *)engine_state_mut(f.engine, int_id);
    ASSERT_NOT_NULL(int_st);
    ASSERT_EQ(1u, int_st->buffer_data.element_size);
    int_st->type_guid = CKPGUID_INT;
    int_st->mode = CKPARAM_MODE_BUFFER;
    int_st->has_state = true;
    void *ibuf = NULL;
    ASSERT_EQ(NMO_OK, nmo_array_extend(&int_st->buffer_data, sizeof(int32_t), &ibuf));
    int32_t ival = 12345;
    memcpy(ibuf, &ival, sizeof(ival));

    nmo_parameter_state_t *str_st =
        (nmo_parameter_state_t *)engine_state_mut(f.engine, str_id);
    ASSERT_NOT_NULL(str_st);
    str_st->type_guid = CKPGUID_STRING;
    str_st->mode = CKPARAM_MODE_BUFFER;
    str_st->has_state = true;
    const char msg[] = "hello-runtime";
    void *sbuf = NULL;
    ASSERT_EQ(NMO_OK, nmo_array_extend(&str_st->buffer_data, sizeof(msg), &sbuf));
    memcpy(sbuf, msg, sizeof(msg));

    nmo_parameterin_state_t *pin_st =
        (nmo_parameterin_state_t *)engine_state_mut(f.engine, in_id);
    ASSERT_NOT_NULL(pin_st);
    pin_st->type_guid = CKPGUID_INT;
    pin_st->has_data = 1u;
    pin_st->has_source = 1u;
    pin_st->source = nmo_ref_from_id(int_id);

    const char *save_path = NMO_TEST_SCRATCH_FILE("test_engine_export_runtime_params.nmo");
    remove(save_path);
    ASSERT_EQ(NMO_OK, nmo_engine_save_file(f.engine, save_path, NULL, NULL, NULL));

    nmo_document_t *reloaded = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_load_file(f.ctx, save_path, NULL, &reloaded));
    nmo_object_repository_t *repo = nmo_document_internal_repository(reloaded);

    nmo_object_t *r_int = nmo_object_repository_find_by_name(repo, "RuntimeInt");
    nmo_object_t *r_str = nmo_object_repository_find_by_name(repo, "RuntimeStr");
    nmo_object_t *r_in = nmo_object_repository_find_by_name(repo, "RuntimeIn");
    ASSERT_NOT_NULL(r_int);
    ASSERT_NOT_NULL(r_str);
    ASSERT_NOT_NULL(r_in);

    const nmo_parameter_state_t *r_int_st =
        (const nmo_parameter_state_t *)nmo_object_get_state(r_int);
    ASSERT_NOT_NULL(r_int_st);
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_INT, r_int_st->type_guid));
    ASSERT_EQ(sizeof(int32_t), r_int_st->buffer_data.count);
    int32_t out_ival = 0;
    memcpy(&out_ival, r_int_st->buffer_data.data, sizeof(out_ival));
    ASSERT_EQ(12345, out_ival);

    const nmo_parameter_state_t *r_str_st =
        (const nmo_parameter_state_t *)nmo_object_get_state(r_str);
    ASSERT_NOT_NULL(r_str_st);
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_STRING, r_str_st->type_guid));
    ASSERT_EQ(sizeof(msg), r_str_st->buffer_data.count);
    ASSERT_STR_EQ(msg, (const char *)r_str_st->buffer_data.data);

    const nmo_parameterin_state_t *r_in_st =
        (const nmo_parameterin_state_t *)nmo_object_get_state(r_in);
    ASSERT_NOT_NULL(r_in_st);
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_INT, r_in_st->type_guid));
    ASSERT_EQ(r_int->id, nmo_ref_runtime_id(&r_in_st->source));

    nmo_document_release(reloaded);
    remove(save_path);
    fixture_end(&f);
}

TEST(engine_export, enforces_a1_nottobesaved_and_runtime_flag_stripping)
{
    engine_fixture_t f;
    fixture_begin(&f);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));

    nmo_object_id_t hidden_id = eng_create_runtime_object(
        f.engine, NMO_CID_3DENTITY, "HiddenNotToBeSaved");
    ASSERT_TRUE(hidden_id != 0u);
    nmo_world_set_flags(f.engine->world, hidden_id, CK_OBJECT_NOTTOBELISTEDANDSAVED);

    nmo_object_id_t beh_id = eng_create_runtime_object(
        f.engine, NMO_CID_BEHAVIOR, "FlaggedBehavior");
    nmo_object_id_t io_id = eng_create_runtime_object(
        f.engine, NMO_CID_BEHAVIORIO, "FlaggedIO");
    ASSERT_TRUE(beh_id != 0u && io_id != 0u);

    const uint32_t noisy_obj_flags =
        CK_OBJECT_VISIBLE | CK_OBJECT_UPTODATE | CK_OBJECT_TEMPMARKER | CK_OBJECT_FREEID;
    nmo_world_set_flags(f.engine->world, beh_id, noisy_obj_flags);
    nmo_world_set_flags(f.engine->world, io_id, noisy_obj_flags);

    nmo_behavior_state_t *beh = (nmo_behavior_state_t *)engine_state_mut(f.engine, beh_id);
    ASSERT_NOT_NULL(beh);
    beh->flags = CKBEHAVIOR_BUILDINGBLOCK | CKBEHAVIOR_ACTIVE | CKBEHAVIOR_EXECUTEDLASTFRAME;
    beh->runtime_flags = CKBEHAVIOR_ACTIVE | CKBEHAVIOR_EXECUTEDLASTFRAME;

    nmo_behaviorio_state_t *io = (nmo_behaviorio_state_t *)engine_state_mut(f.engine, io_id);
    ASSERT_NOT_NULL(io);
    io->old_flags = NMO_BEHAVIORIO_OLD_IN | NMO_BEHAVIORIO_OLD_ACTIVE;

    /* Default export excludes NOTTOBESAVED and strips object + state runtime flags */
    nmo_document_t *stripped = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_export_document(f.engine, NULL, &stripped, NULL));
    nmo_object_repository_t *srepo = nmo_document_internal_repository(stripped);
    ASSERT_NULL(nmo_object_repository_find_by_name(srepo, "HiddenNotToBeSaved"));

    nmo_object_t *s_beh_obj = nmo_object_repository_find_by_name(srepo, "FlaggedBehavior");
    nmo_object_t *s_io_obj = nmo_object_repository_find_by_name(srepo, "FlaggedIO");
    ASSERT_NOT_NULL(s_beh_obj);
    ASSERT_NOT_NULL(s_io_obj);
    ASSERT_EQ(CK_OBJECT_VISIBLE, s_beh_obj->flags);
    ASSERT_EQ(CK_OBJECT_VISIBLE, s_io_obj->flags);

    const nmo_behavior_state_t *s_beh =
        (const nmo_behavior_state_t *)nmo_object_get_state(s_beh_obj);
    ASSERT_EQ(CKBEHAVIOR_BUILDINGBLOCK, s_beh->flags);
    ASSERT_EQ(0u, s_beh->runtime_flags);

    const nmo_behaviorio_state_t *s_io =
        (const nmo_behaviorio_state_t *)nmo_object_get_state(s_io_obj);
    ASSERT_EQ(NMO_BEHAVIORIO_OLD_IN, s_io->old_flags);
    nmo_document_release(stripped);

    /* With NMO_ENGINE_EXPORT_INCLUDE_RUNTIME_FLAGS: transient bits are preserved */
    nmo_engine_export_options_t keep_opts = nmo_engine_export_options_default();
    keep_opts.flags = NMO_ENGINE_EXPORT_INCLUDE_RUNTIME_FLAGS;
    nmo_document_t *kept = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_export_document(f.engine, &keep_opts, &kept, NULL));
    nmo_object_repository_t *krepo = nmo_document_internal_repository(kept);
    ASSERT_NULL(nmo_object_repository_find_by_name(krepo, "HiddenNotToBeSaved"));

    nmo_object_t *k_beh_obj = nmo_object_repository_find_by_name(krepo, "FlaggedBehavior");
    nmo_object_t *k_io_obj = nmo_object_repository_find_by_name(krepo, "FlaggedIO");
    ASSERT_EQ(noisy_obj_flags, k_beh_obj->flags);
    ASSERT_EQ(noisy_obj_flags, k_io_obj->flags);

    const nmo_behavior_state_t *k_beh =
        (const nmo_behavior_state_t *)nmo_object_get_state(k_beh_obj);
    ASSERT_EQ(CKBEHAVIOR_BUILDINGBLOCK | CKBEHAVIOR_ACTIVE | CKBEHAVIOR_EXECUTEDLASTFRAME,
              k_beh->flags);
    ASSERT_EQ(CKBEHAVIOR_ACTIVE | CKBEHAVIOR_EXECUTEDLASTFRAME, k_beh->runtime_flags);

    const nmo_behaviorio_state_t *k_io =
        (const nmo_behaviorio_state_t *)nmo_object_get_state(k_io_obj);
    ASSERT_EQ(NMO_BEHAVIORIO_OLD_IN | NMO_BEHAVIORIO_OLD_ACTIVE, k_io->old_flags);
    nmo_document_release(kept);

    fixture_end(&f);
}

TEST(engine_export, rejects_invalid_struct_size_and_busy_engine_states)
{
    engine_fixture_t f;
    fixture_begin(&f);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));

    nmo_document_t *doc = NULL;
    nmo_engine_export_options_t small_opts = nmo_engine_export_options_default();
    small_opts.struct_size = 20u;
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_engine_export_document(f.engine, &small_opts, &doc, NULL));
    ASSERT_NULL(doc);

    nmo_engine_export_options_t large_opts = nmo_engine_export_options_default();
    large_opts.struct_size = sizeof(large_opts) + 8u;
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_engine_export_document(f.engine, &large_opts, &doc, NULL));
    ASSERT_NULL(doc);

    nmo_engine_export_options_t snap_opts = nmo_engine_export_options_default();
    snap_opts.flags = NMO_ENGINE_EXPORT_NO_SAVE_HOOKS;

    f.engine->dynamic.preparing_delete = true;
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_export_document(f.engine, NULL, &doc, NULL));
    ASSERT_EQ(NMO_ERR_INVALID_STATE,
              nmo_engine_export_document(f.engine, &snap_opts, &doc, NULL));
    f.engine->dynamic.preparing_delete = false;

    f.engine->manager_changing = true;
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_export_document(f.engine, NULL, &doc, NULL));
    ASSERT_EQ(NMO_ERR_INVALID_STATE,
              nmo_engine_export_document(f.engine, &snap_opts, &doc, NULL));
    f.engine->manager_changing = false;

    fixture_end(&f);
}

TEST(engine_export, deduplicates_included_files_by_basename_across_modules)
{
    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){.data_dir = NMO_TEST_DATA_DIR});
    ASSERT_NOT_NULL(ctx);

    const char *sec_name = "basename_dedup_extra.nmo";
    const char *sec_path = NMO_TEST_SCRATCH_FILE("basename_dedup_extra.nmo");
    const char *out_path = NMO_TEST_SCRATCH_FILE("basename_dedup_out.nmo");
    remove(sec_path);
    remove(out_path);

    {
        nmo_document_builder_t *b = NULL;
        ASSERT_EQ(NMO_OK, nmo_document_builder_create(ctx, NULL, 0u, &b));
        ASSERT_EQ(NMO_OK, nmo_document_builder_set_file_info(b, &(nmo_file_info_t){
            .file_version = NMO_FILE_VERSION_8,
            .ck_version = 0x13022002u,
        }));
        const nmo_document_build_object_desc_t obj = {
            .id = 1u, .class_id = NMO_CID_3DENTITY, .name = "SecObj", .file_id = 1u,
        };
        ASSERT_EQ(NMO_OK, nmo_document_builder_add_object(b, &obj, NULL, NULL));
        const char blob[] = "sec-shared";
        ASSERT_EQ(NMO_OK, nmo_document_builder_add_included_file(
            b, "dirB/shared.dat", blob, (uint32_t)strlen(blob), NULL));
        nmo_document_t *sec_doc = NULL;
        ASSERT_EQ(NMO_OK, nmo_document_builder_finish(b, &sec_doc, NULL));
        nmo_document_builder_destroy(b);
        ASSERT_EQ(NMO_OK, nmo_document_save_file(sec_doc, sec_path, NULL));
        nmo_document_release(sec_doc);
    }

    nmo_document_t *primary = NULL;
    {
        nmo_document_builder_t *b = NULL;
        ASSERT_EQ(NMO_OK, nmo_document_builder_create(ctx, NULL, 0u, &b));
        ASSERT_EQ(NMO_OK, nmo_document_builder_set_file_info(b, &(nmo_file_info_t){
            .file_version = NMO_FILE_VERSION_8,
            .ck_version = 0x13022002u,
        }));
        const nmo_document_build_object_desc_t obj = {
            .id = 1u, .class_id = NMO_CID_3DENTITY, .name = "PrimObj", .file_id = 1u,
        };
        ASSERT_EQ(NMO_OK, nmo_document_builder_add_object(b, &obj, NULL, NULL));
        const char blob[] = "prim-shared";
        ASSERT_EQ(NMO_OK, nmo_document_builder_add_included_file(
            b, "dirA/shared.dat", blob, (uint32_t)strlen(blob), NULL));
        ASSERT_EQ(NMO_OK, nmo_document_builder_finish(b, &primary, NULL));
        nmo_document_builder_destroy(b);
    }

    nmo_engine_t *engine = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_create(primary, NULL, &engine));
    ASSERT_EQ(NMO_OK, nmo_engine_start(engine, NMO_ENGINE_START_NONE));
    nmo_engine_set_file_resolver(engine, resolve_scratch_file, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_load(engine, sec_name, true, NULL));

    nmo_engine_export_stats_t stats = {0};
    ASSERT_EQ(NMO_OK, nmo_engine_save_file(engine, out_path, NULL, NULL, &stats));
    ASSERT_EQ(1u, stats.included_files);

    nmo_document_t *reloaded = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, out_path, NULL, &reloaded));
    uint32_t inc_count = 0u;
    const nmo_included_file_t *incs = nmo_document_get_included_files(reloaded, &inc_count);
    ASSERT_EQ(1u, inc_count);
    ASSERT_STR_EQ("shared.dat", incs[0].name);

    nmo_document_release(reloaded);
    nmo_engine_destroy(engine);
    nmo_document_release(primary);
    remove(sec_path);
    remove(out_path);
    nmo_context_release(ctx);
}

static void *reject_world_query_alloc(void *user, size_t size, size_t align)
{
    (void)user;
    (void)size;
    (void)align;
    return NULL;
}

TEST(engine_export, world_query_failure_cannot_publish_partial_document)
{
    engine_fixture_t f;
    fixture_begin(&f);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    ASSERT_NE(0u, eng_create_runtime_object(f.engine, NMO_CID_3DENTITY, "NewEntity"));
    nmo_engine_export_options_t options = nmo_engine_export_options_default();
    options.flags = NMO_ENGINE_EXPORT_NO_SAVE_HOOKS;
    nmo_allocator_t *previous = f.engine->world->scratch_allocator;
    nmo_allocator_t failing = *previous;
    failing.alloc = reject_world_query_alloc;
    f.engine->world->scratch_allocator = &failing;
    nmo_document_t *doc = NULL;
    nmo_status_t status = nmo_engine_export_document(f.engine, &options, &doc, NULL);
    f.engine->world->scratch_allocator = previous;
    ASSERT_EQ(NMO_ERR_NOMEM, status);
    ASSERT_NULL(doc);
    ASSERT_EQ(NMO_OK, nmo_engine_export_document(f.engine, &options, &doc, NULL));
    ASSERT_NOT_NULL(nmo_object_repository_find_by_name(nmo_document_internal_repository(doc), "NewEntity"));
    nmo_document_release(doc);
    fixture_end(&f);
}

TEST(engine_export, modeled_material_keeps_source_tail_across_live_edits)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    fixture_create(&f, NMO_CID_MATERIAL, "Coated");
    fixture_create(&f, NMO_CID_GROUP, "Last");
    const char *path = NMO_TEST_SCRATCH_FILE("engine_fidelity_material.nmo");
    ASSERT_EQ(NMO_OK, nmo_document_internal_save_file(f.document, path, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_load_file(f.ctx, path, NULL, &f.engine_document));
    nmo_object_repository_t *repo = nmo_document_internal_repository(f.engine_document);
    nmo_object_t *material = nmo_object_repository_find_by_name(repo, "Coated");
    ASSERT_NOT_NULL(material);
    nmo_object_t *last = nmo_object_repository_find_by_name(repo, "Last");
    ASSERT_NOT_NULL(last);
    const uint32_t tail = last->fidelity_load_index;
    ASSERT_EQ(NMO_OK, nmo_chunk_array_append(&material->chunk->data, material->chunk->arena,
                                             sizeof(tail), &tail));
    ASSERT_EQ(NMO_OK, nmo_object_system_capture_fidelity(
        repo, nmo_context_get_type_runtime(f.ctx), NULL, NULL));
    ASSERT_NOT_NULL(material->fidelity_canonical);
    ASSERT_EQ(NMO_OK, nmo_engine_create(f.engine_document, NULL, &f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    nmo_engine_material_set_power(f.engine, material->id, 12.5f);
    nmo_save_options_t strict = nmo_save_options_default();
    strict.flags |= NMO_SAVE_STRICT_FIDELITY | NMO_SAVE_STRIP_INCLUDED_FILES;
    ASSERT_EQ(NMO_OK, nmo_engine_save_file(f.engine, path, NULL, &strict, NULL));

    /* Moving the material to slot zero makes its opaque tail ambiguous. */
    nmo_engine_export_options_t subset = nmo_engine_export_options_default();
    subset.include_ids = &material->id;
    subset.include_count = 1;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_engine_save_file(f.engine, path, &subset, &strict, NULL));
    const nmo_object_id_t prefix[] = {f.owner_id, material->id};
    strict.include_ids = prefix;
    strict.include_count = 2;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_engine_save_file(f.engine, path, NULL, &strict, NULL));
    /* A best-effort subset must not change the file indices used by subsequent strict saves. */
    nmo_save_options_t compatible = strict;
    compatible.flags &= ~(uint32_t)NMO_SAVE_STRICT_FIDELITY;
    const char *partial_path = NMO_TEST_SCRATCH_FILE("engine_fidelity_subset.nmo");
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_document_save_file(f.engine_document, partial_path, &compatible));
    nmo_engine_destroy(f.engine);
    f.engine = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_save_file(f.engine_document, partial_path, &compatible));
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_document_save_file(f.engine_document, partial_path, &strict));
    strict.include_ids = NULL;
    strict.include_count = 0;
    /* Appending a new object leaves every original slot in place on both saves. */
    nmo_object_id_t appended;
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(f.engine_document, NMO_CID_GROUP,
        "Appended", NMO_GUID_NULL, &appended, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_save_file(f.engine_document, partial_path, &strict));
    ASSERT_EQ(NMO_OK, nmo_document_save_file(f.engine_document, partial_path, &strict));
    remove(partial_path);
    ASSERT_EQ(NMO_OK, nmo_object_repository_remove(repo, last->id));
    ASSERT_EQ(NMO_OK, nmo_engine_create(f.engine_document, NULL, &f.engine));
    subset = nmo_engine_export_options_default();
    subset.flags = NMO_ENGINE_EXPORT_NO_SAVE_HOOKS;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_engine_save_file(f.engine, path, &subset, &strict, NULL));
    nmo_document_t *saved = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_load_file(f.ctx, path, NULL, &saved));
    repo = nmo_document_internal_repository(saved);
    ASSERT_NOT_NULL(nmo_object_repository_find_by_name(repo, "Owner"));
    nmo_object_t *output = nmo_object_repository_find_by_name(repo, "Coated");
    ASSERT_NOT_NULL(output);
    ASSERT_FLOAT_EQ(12.5f, ((nmo_material_state_t *)output->state)->power, 1e-6f);
    ASSERT_EQ(material->chunk->data.count, output->chunk->data.count);
    const uint32_t *words = output->chunk->data.data;
    ASSERT_EQ(tail, words[output->chunk->data.count - 1]);
    nmo_document_release(saved);
    remove(path);
    fixture_end(&f);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(engine_export, world_query_failure_cannot_publish_partial_document);
    REGISTER_TEST(engine_export, modeled_material_keeps_source_tail_across_live_edits);
    REGISTER_TEST(engine_export, roundtrip_world_mutations_and_guard_immutability);
    REGISTER_TEST(engine_export, filters_dynamic_objects_by_default_and_includes_on_flag);
    REGISTER_TEST(engine_export, merges_multiple_modules_preserving_deps_and_included_files);
    REGISTER_TEST(engine_export, preserves_save_hook_order_on_id_map_and_no_save_hooks_snapshot);
    REGISTER_TEST(engine_export, handles_unmodeled_passthrough_opaque_shift_and_missing_chunks);
    REGISTER_TEST(engine_export, exports_runtime_created_parameters);
    REGISTER_TEST(engine_export, enforces_a1_nottobesaved_and_runtime_flag_stripping);
    REGISTER_TEST(engine_export, rejects_invalid_struct_size_and_busy_engine_states);
    REGISTER_TEST(engine_export, deduplicates_included_files_by_basename_across_modules);
#ifdef NMO_HAS_CHECKPOINTS
    REGISTER_TEST(engine_export,
                  checkpoint_region_detachment_survives_restore_and_destroy_under_asan);
#endif
TEST_MAIN_END()
