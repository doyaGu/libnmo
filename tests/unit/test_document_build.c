/**
 * @file test_document_build.c
 * @brief Unit tests for nmo_document_build.h (core incremental document builder).
 */

#include "../test_framework.h"
#include "core/nmo_allocator.h"
#include "core/nmo_arena.h"
#include "core/nmo_array.h"
#include "document/nmo_document.h"
#include "document/nmo_document_build.h"
#include "document/nmo_document_file_state.h"
#include "document/nmo_document_load.h"
#include "document/nmo_document_objects.h"
#include "document/nmo_document_save.h"
#include "document/nmo_object_state_copy.h"
#include "format/nmo_chunk.h"
#include "format/nmo_chunk_api.h"
#include "format/nmo_data.h"
#include "format/nmo_file_state.h"
#include "format/nmo_header1.h"
#include "format/nmo_id_remap.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_group_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_context.h"
#include "object/nmo_object_repository.h"
#include "object/nmo_ref.h"
#include "../../src/document/document_internal.h"

#include <stdio.h>
#include <string.h>

typedef struct id_remap_pair {
    nmo_object_id_t src;
    nmo_object_id_t dst;
} id_remap_pair_t;

typedef struct id_remap_list {
    const id_remap_pair_t *pairs;
    size_t count;
} id_remap_list_t;

static nmo_object_id_t remap_pair_fn(void *user, nmo_object_id_t id)
{
    if (id == 0u) {
        return 0u;
    }
    const id_remap_list_t *list = (const id_remap_list_t *)user;
    for (size_t i = 0u; i < list->count; ++i) {
        if (list->pairs[i].src == id) {
            return list->pairs[i].dst;
        }
    }
    return 0u;
}

TEST(document_build, synthetic_roundtrip_metadata_and_dedup)
{
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);

    nmo_document_builder_t *builder = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_builder_create(
        ctx, NULL, NMO_DOCUMENT_BUILD_DEFAULT, &builder));
    ASSERT_NOT_NULL(builder);
    ASSERT_NOT_NULL(nmo_document_builder_get_arena(builder));
    ASSERT_EQ(NMO_OK, nmo_document_builder_reserve_objects(builder, 2u));

    nmo_file_info_t info = {
        .file_version = NMO_FILE_VERSION_8,
        .ck_version = 0x13022002u,
    };
    ASSERT_EQ(NMO_OK, nmo_document_builder_set_file_info(builder, &info));

    const nmo_guid_t dep_guid = NMO_GUID(0x11223344u, 0x55667788u);
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_plugin_dep(builder, (nmo_plugin_dep_t){
        .guid = dep_guid,
        .category = NMO_PLUGIN_BEHAVIOR_DLL,
        .version = 0x00010000u,
    }));
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_plugin_dep(builder, (nmo_plugin_dep_t){
        .guid = dep_guid,
        .category = NMO_PLUGIN_BEHAVIOR_DLL,
        .version = 0x00030000u,
    }));
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_plugin_dep(builder, (nmo_plugin_dep_t){
        .guid = dep_guid,
        .category = NMO_PLUGIN_BEHAVIOR_DLL,
        .version = 0x00020000u,
    }));

    void *entity_state_raw = NULL;
    size_t entity_state_size = 0u;
    const nmo_document_build_object_desc_t parent_desc = {
        .id = 1u,
        .class_id = NMO_CID_3DENTITY,
        .name = "BuilderParent",
        .file_id = 1u,
    };
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_object(
        builder, &parent_desc, &entity_state_raw, &entity_state_size));
    ASSERT_NOT_NULL(entity_state_raw);
    ASSERT_TRUE(entity_state_size >= sizeof(nmo_3dentity_state_t));

    nmo_3dentity_state_t *parent_state = (nmo_3dentity_state_t *)entity_state_raw;
    parent_state->world_matrix[12] = 42.5f;

    const nmo_object_id_t owners[] = {1u};
    const char payload[] = "included-payload";
    const nmo_included_file_metadata_t meta = {
        .owner_ids = owners,
        .owner_count = 1u,
        .attributes = NMO_INCLUDED_FILE_ATTR_BORROWED,
    };
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_included_file(
        builder, "sample.txt", payload, (uint32_t)strlen(payload), &meta));

    nmo_document_t *doc = NULL;
    nmo_document_build_stats_t stats = {0};
    ASSERT_EQ(NMO_OK, nmo_document_builder_finish(builder, &doc, &stats));
    ASSERT_NOT_NULL(doc);
    ASSERT_EQ(1u, stats.object_count);
    ASSERT_EQ(1u, stats.state_objects);
    ASSERT_EQ(0u, stats.raw_chunk_objects);
    ASSERT_EQ(1u, stats.plugin_deps);
    ASSERT_EQ(1u, stats.included_files);
    ASSERT_EQ(0u, stats.unremappable_raw_chunks);
    ASSERT_NULL(nmo_document_builder_get_arena(builder));

    /* Post-finish mutations must fail cleanly without losing doc */
    nmo_document_t *dup_doc = NULL;
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_document_builder_set_file_info(builder, &info));
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_document_builder_finish(builder, &dup_doc, NULL));
    ASSERT_NULL(dup_doc);
    nmo_document_builder_destroy(builder);

    const nmo_file_state_t *fstate = nmo_document_get_file_state(doc);
    ASSERT_NOT_NULL(fstate);
    ASSERT_EQ(1u, fstate->plugin_dep_count);
    ASSERT_EQ(0x00030000u, fstate->plugin_deps[0].version);

    uint32_t inc_count = 0u;
    const nmo_included_file_t *inc_files = nmo_document_get_included_files(doc, &inc_count);
    ASSERT_EQ(1u, inc_count);
    ASSERT_EQ(0u, inc_files[0].attributes & NMO_INCLUDED_FILE_ATTR_BORROWED);

    const char *save_path = NMO_TEST_SCRATCH_FILE("test_doc_build_roundtrip.nmo");
    remove(save_path);
    ASSERT_EQ(NMO_OK, nmo_document_save_file(doc, save_path, NULL));
    nmo_document_release(doc);

    nmo_document_t *reloaded = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, save_path, NULL, &reloaded));
    ASSERT_EQ(1u, nmo_document_object_count(reloaded));
    ASSERT_STR_EQ("BuilderParent", nmo_document_object_name(reloaded, 1u));
    const nmo_object_t *reloaded_obj = nmo_object_repository_find_by_id(
        nmo_document_internal_repository(reloaded), 1u);
    ASSERT_NOT_NULL(reloaded_obj);
    const nmo_3dentity_state_t *reloaded_state =
        (const nmo_3dentity_state_t *)nmo_object_get_state(reloaded_obj);
    ASSERT_NOT_NULL(reloaded_state);
    ASSERT_FLOAT_EQ(42.5f, reloaded_state->world_matrix[12], 1e-5f);

    const nmo_file_state_t *reloaded_fs = nmo_document_get_file_state(reloaded);
    ASSERT_NOT_NULL(reloaded_fs);
    ASSERT_EQ(1u, reloaded_fs->plugin_dep_count);
    ASSERT_TRUE(nmo_guid_equals(dep_guid, reloaded_fs->plugin_deps[0].guid));
    ASSERT_EQ(NMO_PLUGIN_BEHAVIOR_DLL, reloaded_fs->plugin_deps[0].category);

    nmo_document_release(reloaded);
    remove(save_path);
    nmo_context_release(ctx);
}

TEST(document_build, copy_detaches_array_allocator_even_with_default_desc)
{
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);

    /* Allocate source state and its group array from a transient tracking allocator
     * that is destroyed BEFORE the built document is saved/released. */
    nmo_allocator_stats_t src_stats = {0};
    nmo_allocator_tracking_t tracking;
    nmo_allocator_t src_alloc = nmo_allocator_tracking_init(
        &tracking, nmo_allocator_default(), &src_stats);
    nmo_arena_t *src_arena = nmo_object_state_arena_create(&src_alloc, 4096u);
    ASSERT_NOT_NULL(src_arena);

    struct {
        nmo_group_state_t group;
        uint64_t padding;
    } padded_source;
    memset(&padded_source, 0, sizeof(padded_source));
    ASSERT_EQ(NMO_OK, nmo_object_state_create(
        nmo_context_get_type_registry(ctx), NMO_CID_GROUP, src_arena,
        &padded_source.group, sizeof(padded_source.group)));
    padded_source.group.has_group_data = 1u;

    nmo_ref_t *slot = NULL;
    ASSERT_EQ(NMO_OK, nmo_array_extend(&padded_source.group.object_ids, 2u, (void **)&slot));
    slot[0] = nmo_ref_from_id(50u);
    slot[1] = nmo_ref_from_id(99u);

    const id_remap_pair_t pairs[] = {{50u, 2u}};
    id_remap_list_t remap_ctx = {.pairs = pairs, .count = 1u};

    /* Create builder with desc == NULL (tests unconditional destination allocator setup) */
    nmo_document_builder_t *builder = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_builder_create(ctx, NULL, 0u, &builder));

    /* Undersized source_state_size must fail */
    const nmo_document_build_object_desc_t group_desc = {
        .id = 1u,
        .class_id = NMO_CID_GROUP,
        .name = "CopiedGroup",
        .file_id = 1u,
    };
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_document_builder_add_object_copy(
        builder, &group_desc, &padded_source.group, sizeof(nmo_group_state_t) - 1u,
        remap_pair_fn, &remap_ctx, NULL));

    /* Padded source_state_size is accepted */
    void *copied_group_ptr = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_object_copy(
        builder, &group_desc, &padded_source.group, sizeof(padded_source),
        remap_pair_fn, &remap_ctx, &copied_group_ptr));
    ASSERT_NOT_NULL(copied_group_ptr);

    /* Zero source_state_size (exact schema size) is also accepted */
    void *target_raw = NULL;
    const nmo_document_build_object_desc_t target_desc = {
        .id = 2u,
        .class_id = NMO_CID_3DENTITY,
        .name = "MemberEntity",
        .file_id = 2u,
    };
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_object(
        builder, &target_desc, &target_raw, NULL));
    ASSERT_NOT_NULL(target_raw);

    nmo_document_t *doc = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_builder_finish(builder, &doc, NULL));
    nmo_document_builder_destroy(builder);

    /* Free ALL source allocations before inspecting or saving the exported document */
    nmo_object_t src_dummy = {.class_id = NMO_CID_GROUP, .state = &padded_source.group,
                            .state_size = sizeof(padded_source.group)};
    nmo_object_state_release(nmo_context_get_type_registry(ctx), &src_dummy);
    nmo_arena_destroy(src_arena);
    ASSERT_EQ(0u, src_stats.current_bytes);

    /* Verify built document's group state has its own allocations and remapped IDs */
    const nmo_object_t *copied_obj = nmo_object_repository_find_by_id(
        nmo_document_internal_repository(doc), 1u);
    ASSERT_NOT_NULL(copied_obj);
    const nmo_group_state_t *copied_group =
        (const nmo_group_state_t *)nmo_object_get_state(copied_obj);
    ASSERT_NOT_NULL(copied_group);
    ASSERT_EQ(2u, copied_group->object_ids.count);
    const nmo_ref_t *refs = (const nmo_ref_t *)copied_group->object_ids.data;
    ASSERT_EQ(2u, nmo_ref_runtime_id(&refs[0]));
    ASSERT_EQ(0u, nmo_ref_runtime_id(&refs[1]));

    /* Mutate copied array to prove it does not reference dead source allocator */
    nmo_array_t *mut_arr = &((nmo_group_state_t *)nmo_object_get_state(copied_obj))->object_ids;
    nmo_ref_t *extra = NULL;
    ASSERT_EQ(NMO_OK, nmo_array_extend(mut_arr, 1u, (void **)&extra));
    *extra = nmo_ref_from_id(2u);

    const char *save_path = NMO_TEST_SCRATCH_FILE("test_doc_build_isolated.nmo");
    remove(save_path);
    ASSERT_EQ(NMO_OK, nmo_document_save_file(doc, save_path, NULL));
    nmo_document_release(doc);

    remove(save_path);
    nmo_context_release(ctx);
}

TEST(document_build, remaps_trackable_chunks_and_gates_opaque_file_chunks)
{
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);

    nmo_arena_t *chunk_arena = nmo_arena_create(NULL, 4096u);
    ASSERT_NOT_NULL(chunk_arena);

    /* 1. Trackable file-mode chunk: index 2 -> 0, index 9 -> 0xFFFFFFFF */
    nmo_chunk_t *trackable = nmo_chunk_create(chunk_arena);
    ASSERT_NOT_NULL(trackable);
    trackable->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(trackable));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(trackable, 2u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(trackable, 9u));
    nmo_chunk_close(trackable);

    nmo_id_remap_t *file_remap = nmo_id_remap_create(chunk_arena);
    ASSERT_NOT_NULL(file_remap);
    ASSERT_EQ(NMO_OK, nmo_id_remap_add(file_remap, 2u, 0u));

    const nmo_document_build_chunk_remap_t chunk_remap = {
        .file_index_remap = file_remap,
        .object_id_remap = NULL,
    };

    nmo_document_builder_t *builder = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_builder_create(
        ctx, NULL, NMO_DOCUMENT_BUILD_DEFAULT, &builder));
    const nmo_document_build_object_desc_t obj_desc = {
        .id = 1u,
        .class_id = 0x77770001u,
        .name = "TrackableChunkObj",
        .file_id = 1u,
    };
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_object_chunk(
        builder, &obj_desc, trackable, NMO_DOCUMENT_BUILD_CHUNK_SOURCE_SHIFTED,
        &chunk_remap));

    /* Opaque v7 file-mode chunk with no tracked IDs */
    nmo_chunk_t *opaque = nmo_chunk_create(chunk_arena);
    ASSERT_NOT_NULL(opaque);
    opaque->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(opaque));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(opaque, 5u));
    nmo_chunk_close(opaque);

    const nmo_document_build_object_desc_t opaque_desc = {
        .id = 2u,
        .class_id = 0x77770002u,
        .name = "OpaqueChunkObj",
        .file_id = 2u,
    };
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_object_chunk(
        builder, &opaque_desc, opaque, NMO_DOCUMENT_BUILD_CHUNK_SOURCE_SHIFTED, NULL));

    nmo_document_t *doc = NULL;
    nmo_document_build_stats_t stats = {0};
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_document_builder_finish(builder, &doc, &stats));
    ASSERT_NULL(doc);
    ASSERT_EQ(1u, stats.unremappable_raw_chunks);
    nmo_document_builder_destroy(builder);

    /* Trackable remap + ALLOW_OPAQUE_CHUNK_SHIFT succeeds */
    ASSERT_EQ(NMO_OK, nmo_document_builder_create(
        ctx, NULL, NMO_DOCUMENT_BUILD_ALLOW_OPAQUE_CHUNK_SHIFT, &builder));
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_object_chunk(
        builder, &obj_desc, trackable, NMO_DOCUMENT_BUILD_CHUNK_SOURCE_SHIFTED,
        &chunk_remap));
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_object_chunk(
        builder, &opaque_desc, opaque, NMO_DOCUMENT_BUILD_CHUNK_SOURCE_SHIFTED, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_builder_finish(builder, &doc, &stats));
    nmo_document_builder_destroy(builder);
    ASSERT_EQ(1u, stats.unremappable_raw_chunks);
    ASSERT_EQ(2u, stats.raw_chunk_objects);

    nmo_object_t *remapped_obj = nmo_object_repository_find_by_id(
        nmo_document_internal_repository(doc), 1u);
    ASSERT_NOT_NULL(remapped_obj);
    ASSERT_NOT_NULL(remapped_obj->chunk);
    size_t dwords_bytes = 0u;
    const uint32_t *words =
        (const uint32_t *)nmo_chunk_get_data(remapped_obj->chunk, &dwords_bytes);
    ASSERT_NOT_NULL(words);
    ASSERT_EQ(2u * sizeof(uint32_t), dwords_bytes);
    ASSERT_EQ(0u, words[0]);
    ASSERT_EQ(NMO_OBJECT_ID_INVALID, words[1]);

    nmo_document_release(doc);
    nmo_arena_destroy(chunk_arena);
    nmo_context_release(ctx);
}

TEST(document_build, handles_mixed_1based_ids_and_parsed_embedded_subchunks)
{
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_arena_t *arena = nmo_arena_create(NULL, 8192u);
    ASSERT_NOT_NULL(arena);

    nmo_id_remap_t *file_remap = nmo_id_remap_create(arena);
    nmo_id_remap_t *obj_remap = nmo_id_remap_create(arena);
    ASSERT_NOT_NULL(file_remap);
    ASSERT_NOT_NULL(obj_remap);
    ASSERT_EQ(NMO_OK, nmo_id_remap_add(file_remap, 2u, 0u));
    ASSERT_EQ(NMO_OK, nmo_id_remap_add(obj_remap, 2u, 1u));
    const nmo_document_build_chunk_remap_t mixed_remap = {
        .file_index_remap = file_remap,
        .object_id_remap = obj_remap,
    };

    /* 1. Parsed parent holding an opaque v7 file_flag==1 sub-chunk (chunks.count == 0) */
    nmo_chunk_t *opaque_child = nmo_chunk_create(arena);
    opaque_child->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(opaque_child));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(opaque_child, 0x12345678u));
    nmo_chunk_close(opaque_child);

    nmo_chunk_t *raw_parent_opaque = nmo_chunk_create(arena);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(raw_parent_opaque));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_sub_chunk(raw_parent_opaque, opaque_child));
    nmo_chunk_close(raw_parent_opaque);

    void *opaque_blob = NULL;
    size_t opaque_size = 0u;
    ASSERT_EQ(NMO_OK, nmo_chunk_serialize_version1(
        raw_parent_opaque, &opaque_blob, &opaque_size, arena));
    nmo_chunk_t *parsed_opaque = nmo_chunk_create(arena);
    ASSERT_EQ(NMO_OK, nmo_chunk_parse(parsed_opaque, opaque_blob, opaque_size));
    parsed_opaque->chunks.count = 0u;
    ASSERT_EQ(0u, parsed_opaque->chunks.count);
    ASSERT_EQ(1u, parsed_opaque->chunk_refs.count);

    nmo_document_builder_t *b = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_builder_create(
        ctx, NULL, NMO_DOCUMENT_BUILD_DEFAULT, &b));
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_object_chunk(
        b, &(nmo_document_build_object_desc_t){
            .id = 1u, .class_id = 0x77770010u, .name = "ParsedOpaque", .file_id = 1u,
        }, parsed_opaque, NMO_DOCUMENT_BUILD_CHUNK_SOURCE_SHIFTED, &mixed_remap));
    nmo_document_t *doc = NULL;
    nmo_document_build_stats_t stats = {0};
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_document_builder_finish(b, &doc, &stats));
    ASSERT_NULL(doc);
    ASSERT_EQ(1u, stats.unremappable_raw_chunks);
    nmo_document_builder_destroy(b);

    /* 2. Parsed file-mode parent with file_flag==0 sub-chunk + ORIGINAL_NO_FILE manager
     *    + legacy chunk (< v4): verify 1-based object IDs are remapped cleanly. */
    nmo_chunk_t *nonfile_child = nmo_chunk_create(arena);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(nonfile_child));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(nonfile_child, 2u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(nonfile_child, 9u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(nonfile_child, 0u));
    nmo_chunk_close(nonfile_child);

    nmo_chunk_t *raw_parent_mixed = nmo_chunk_create(arena);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(raw_parent_mixed));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(raw_parent_mixed, 2u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_sub_chunk(raw_parent_mixed, nonfile_child));
    nmo_chunk_close(raw_parent_mixed);

    void *mixed_blob = NULL;
    size_t mixed_size = 0u;
    ASSERT_EQ(NMO_OK, nmo_chunk_serialize_version1(
        raw_parent_mixed, &mixed_blob, &mixed_size, arena));
    nmo_chunk_t *parsed_mixed = nmo_chunk_create(arena);
    ASSERT_EQ(NMO_OK, nmo_chunk_parse(parsed_mixed, mixed_blob, mixed_size));
    parsed_mixed->chunk_options |= NMO_CHUNK_OPTION_FILE;
    parsed_mixed->chunks.count = 0u;
    ASSERT_EQ(0u, parsed_mixed->chunks.count);

    nmo_chunk_t *orig_no_file_mgr = nmo_chunk_create(arena);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(orig_no_file_mgr));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(orig_no_file_mgr, 2u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(orig_no_file_mgr, 9u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id(orig_no_file_mgr, 0u));
    nmo_chunk_close(orig_no_file_mgr);
    orig_no_file_mgr->chunk_options |= NMO_CHUNK_OPTION_FILE;

    nmo_chunk_t *legacy = nmo_chunk_create(arena);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(legacy));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(legacy, 0xE32BC4C9u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(legacy, 0x134212E3u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(legacy, 0xFCBAE9DCu));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(legacy, 2u));
    nmo_chunk_close(legacy);
    legacy->chunk_version = 3u;
    legacy->chunk_options |= NMO_CHUNK_OPTION_FILE;

    ASSERT_EQ(NMO_OK, nmo_document_builder_create(
        ctx, NULL, NMO_DOCUMENT_BUILD_DEFAULT, &b));
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_object_chunk(
        b, &(nmo_document_build_object_desc_t){
            .id = 1u, .class_id = 0x77770011u, .name = "ParsedMixed", .file_id = 1u,
        }, parsed_mixed, NMO_DOCUMENT_BUILD_CHUNK_SOURCE_SHIFTED, &mixed_remap));
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_object_chunk(
        b, &(nmo_document_build_object_desc_t){
            .id = 2u, .class_id = 0x77770012u, .name = "LegacyMarker", .file_id = 2u,
        }, legacy, NMO_DOCUMENT_BUILD_CHUNK_SOURCE_SHIFTED, &mixed_remap));
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_manager_chunk(
        b, NMO_GUID(0x11110001u, 0x22220002u), orig_no_file_mgr,
        NMO_MANAGER_DATA_FLAG_ORIGINAL_NO_FILE, NMO_DOCUMENT_BUILD_MANAGER_REPLACE,
        NMO_DOCUMENT_BUILD_CHUNK_SOURCE_SHIFTED, &mixed_remap));

    ASSERT_EQ(NMO_OK, nmo_document_builder_finish(b, &doc, &stats));
    nmo_document_builder_destroy(b);
    ASSERT_EQ(0u, stats.unremappable_raw_chunks);

    nmo_object_t *mixed_out = nmo_object_repository_find_by_id(
        nmo_document_internal_repository(doc), 1u);
    ASSERT_NOT_NULL(mixed_out);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(mixed_out->chunk));
    uint32_t top_idx = 999u;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(mixed_out->chunk, &top_idx));
    ASSERT_EQ(0u, top_idx);
    nmo_chunk_t *child_out = NULL;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_sub_chunk(mixed_out->chunk, &child_out));
    ASSERT_NOT_NULL(child_out);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(child_out));
    uint32_t c0 = 0u, c1 = 999u, c2 = 999u;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(child_out, &c0));
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(child_out, &c1));
    ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(child_out, &c2));
    ASSERT_EQ(1u, c0);
    ASSERT_EQ(0u, c1);
    ASSERT_EQ(0u, c2);

    nmo_object_t *legacy_out = nmo_object_repository_find_by_id(
        nmo_document_internal_repository(doc), 2u);
    size_t lsz = 0u;
    const uint32_t *lw = (const uint32_t *)nmo_chunk_get_data(legacy_out->chunk, &lsz);
    ASSERT_EQ(4u * sizeof(uint32_t), lsz);
    ASSERT_EQ(1u, lw[3]);

    const nmo_file_state_t *fs = nmo_document_get_file_state(doc);
    ASSERT_EQ(1u, fs->manager_data_count);
    size_t msz = 0u;
    const uint32_t *mw = (const uint32_t *)nmo_chunk_get_data(fs->manager_data[0].chunk, &msz);
    ASSERT_EQ(3u * sizeof(uint32_t), msz);
    ASSERT_EQ(1u, mw[0]);
    ASSERT_EQ(0u, mw[1]);
    ASSERT_EQ(0u, mw[2]);

    nmo_document_release(doc);
    nmo_arena_destroy(arena);
    nmo_context_release(ctx);
}

TEST(document_build, manager_policies_keep_existing_and_replace)
{
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096u);
    ASSERT_NOT_NULL(arena);

    nmo_chunk_t *opaque = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(opaque);
    opaque->chunk_options |= NMO_CHUNK_OPTION_FILE;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(opaque));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(opaque, 123u));
    nmo_chunk_close(opaque);

    nmo_chunk_t *clean = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(clean);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(clean));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(clean, 456u));
    nmo_chunk_close(clean);

    const nmo_guid_t mgr_guid = NMO_GUID(0xAAAABBBBu, 0xCCCCDDDDu);

    /* Case 1: clean SELF_CONTAINED first, then shifted opaque with KEEP_EXISTING -> kept clean */
    nmo_document_builder_t *builder = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_builder_create(ctx, NULL, 0u, &builder));
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_manager_chunk(
        builder, mgr_guid, clean, 0u, NMO_DOCUMENT_BUILD_MANAGER_KEEP_EXISTING,
        NMO_DOCUMENT_BUILD_CHUNK_SELF_CONTAINED, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_manager_chunk(
        builder, mgr_guid, opaque, 0u, NMO_DOCUMENT_BUILD_MANAGER_KEEP_EXISTING,
        NMO_DOCUMENT_BUILD_CHUNK_SOURCE_SHIFTED, NULL));
    nmo_document_t *doc = NULL;
    nmo_document_build_stats_t stats = {0};
    ASSERT_EQ(NMO_OK, nmo_document_builder_finish(builder, &doc, &stats));
    nmo_document_builder_destroy(builder);
    ASSERT_EQ(0u, stats.unremappable_raw_chunks);
    ASSERT_EQ(1u, stats.manager_chunks);
    const nmo_file_state_t *fs = nmo_document_get_file_state(doc);
    ASSERT_EQ(1u, fs->manager_data_count);
    size_t sz = 0u;
    const uint32_t *w = (const uint32_t *)nmo_chunk_get_data(fs->manager_data[0].chunk, &sz);
    ASSERT_EQ(456u, w[0]);
    nmo_document_release(doc);

    /* Case 2: shifted opaque first, then replaced with clean SELF_CONTAINED -> clears opaque */
    ASSERT_EQ(NMO_OK, nmo_document_builder_create(ctx, NULL, 0u, &builder));
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_manager_chunk(
        builder, mgr_guid, opaque, 0u, NMO_DOCUMENT_BUILD_MANAGER_REPLACE,
        NMO_DOCUMENT_BUILD_CHUNK_SOURCE_SHIFTED, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_manager_chunk(
        builder, mgr_guid, clean, 0u, NMO_DOCUMENT_BUILD_MANAGER_REPLACE,
        NMO_DOCUMENT_BUILD_CHUNK_SELF_CONTAINED, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_builder_finish(builder, &doc, &stats));
    nmo_document_builder_destroy(builder);
    ASSERT_EQ(0u, stats.unremappable_raw_chunks);
    ASSERT_EQ(1u, stats.manager_chunks);
    nmo_document_release(doc);

    nmo_arena_destroy(arena);
    nmo_context_release(ctx);
}

TEST(document_build, validates_duplicate_ids_and_bad_arguments)
{
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);

    nmo_document_builder_t *builder = NULL;
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_document_builder_create(NULL, NULL, 0u, &builder));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_document_builder_create(ctx, NULL, 0x8000u, &builder));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_document_builder_create(ctx, NULL, 0u, NULL));

    ASSERT_EQ(NMO_OK, nmo_document_builder_create(ctx, NULL, 0u, &builder));
    const nmo_document_build_object_desc_t d0 = {.id = 0u, .class_id = NMO_CID_3DENTITY};
    const nmo_document_build_object_desc_t dc = {.id = 1u, .class_id = 0u};
    const nmo_document_build_object_desc_t d1 = {.id = 1u, .class_id = NMO_CID_3DENTITY};
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_document_builder_add_object(builder, &d0, NULL, NULL));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_document_builder_add_object(builder, &dc, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_object(builder, &d1, NULL, NULL));
    ASSERT_EQ(NMO_ERR_ALREADY_EXISTS, nmo_document_builder_add_object(builder, &d1, NULL, NULL));

    /* Destroy unfinished builder cleanly without leaking */
    nmo_document_builder_destroy(builder);
    nmo_context_release(ctx);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(document_build, synthetic_roundtrip_metadata_and_dedup);
    REGISTER_TEST(document_build, copy_detaches_array_allocator_even_with_default_desc);
    REGISTER_TEST(document_build, remaps_trackable_chunks_and_gates_opaque_file_chunks);
    REGISTER_TEST(document_build, handles_mixed_1based_ids_and_parsed_embedded_subchunks);
    REGISTER_TEST(document_build, manager_policies_keep_existing_and_replace);
    REGISTER_TEST(document_build, validates_duplicate_ids_and_bad_arguments);
TEST_MAIN_END()
