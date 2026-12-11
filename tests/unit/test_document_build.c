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
#include "document/nmo_save_options.h"
#include "document/nmo_object_state_copy.h"
#include "format/nmo_chunk.h"
#include "format/nmo_chunk_api.h"
#include "format/nmo_data.h"
#include "format/nmo_file_state.h"
#include "format/nmo_header1.h"
#include "format/nmo_id_remap.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_animation_schemas.h"
#include "object/builtin/nmo_attributemanager_schemas.h"
#include "object/builtin/nmo_behaviormanager_schemas.h"
#include "object/builtin/nmo_beobject_schemas.h"
#include "object/builtin/nmo_bitmap_slots.h"
#include "object/builtin/nmo_group_schemas.h"
#include "object/builtin/nmo_messagemanager_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameterlocal_schemas.h"
#include "object/builtin/nmo_scene_schemas.h"
#include "object/builtin/nmo_texture_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_context.h"
#include "object/nmo_manager_guids.h"
#include "object/nmo_object_enum_defs.h"
#include "object/nmo_object_repository.h"
#include "object/nmo_ref.h"
#include "object/nmo_statesave_ids.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_type_guids.h"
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
    nmo_object_id_t resolved = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(remapped_obj->chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_read_object_id(remapped_obj->chunk, &resolved));
    ASSERT_EQ(remapped_obj->id, resolved);
    ASSERT_EQ(NMO_OK, nmo_chunk_read_object_id(remapped_obj->chunk, &resolved));
    ASSERT_EQ(NMO_OBJECT_ID_NONE, resolved);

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

static void assert_subchunk_param_roundtrip(
    const nmo_document_t *doc,
    nmo_object_id_t first_id,
    nmo_object_id_t second_id)
{
    nmo_arena_t *scratch = nmo_arena_create(NULL, 16u * 1024u);
    ASSERT_NOT_NULL(scratch);
    nmo_object_repository_t *repo = nmo_document_internal_repository((nmo_document_t *)doc);

    /* 1. OBJECTARRAY parameter: [first_id, 0 (null), second_id] */
    nmo_object_t *arr_obj = nmo_object_repository_find_by_name(repo, "ArrParam");
    ASSERT_NOT_NULL(arr_obj);
    const nmo_parameter_state_t *arr_p = nmo_parameter_get_state(arr_obj);
    ASSERT_NOT_NULL(arr_p);
    ASSERT_EQ(CKPARAM_MODE_SUBCHUNK, arr_p->mode);
    ASSERT_NOT_NULL(arr_p->subchunk);

    nmo_chunk_t *arr_c = nmo_chunk_clone(arr_p->subchunk, scratch);
    ASSERT_NOT_NULL(arr_c);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(arr_c));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(arr_c, 0x50u));
    nmo_object_id_t *read_ids = NULL;
    size_t read_count = 0u;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_object_id_array(arr_c, &read_ids, &read_count, scratch));
    ASSERT_EQ(3u, read_count);
    ASSERT_EQ(first_id, read_ids[0]);
    ASSERT_EQ(NMO_OBJECT_ID_NONE, read_ids[1]);
    ASSERT_EQ(second_id, read_ids[2]);

    /* 2. 2DCURVE parameter */
    nmo_object_t *crv_obj = nmo_object_repository_find_by_name(repo, "CurveParam");
    ASSERT_NOT_NULL(crv_obj);
    const nmo_parameter_state_t *crv_p = nmo_parameter_get_state(crv_obj);
    ASSERT_NOT_NULL(crv_p);
    ASSERT_EQ(CKPARAM_MODE_SUBCHUNK, crv_p->mode);
    ASSERT_NOT_NULL(crv_p->subchunk);

    nmo_chunk_t *crv_wrap = nmo_chunk_clone(crv_p->subchunk, scratch);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(crv_wrap));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(crv_wrap, 0x0eu));
    nmo_chunk_t *crv_inner = NULL;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_sub_chunk(crv_wrap, &crv_inner));
    ASSERT_NOT_NULL(crv_inner);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(crv_inner));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(crv_inner, 0x100u));
    int32_t pt_count = 0, dummy = 0;
    float fitting = 0.0f;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_int(crv_inner, &pt_count));
    ASSERT_EQ(2, pt_count);
    for (int i = 0; i < pt_count; ++i) ASSERT_EQ(NMO_OK, nmo_chunk_read_int(crv_inner, &dummy));
    ASSERT_EQ(NMO_OK, nmo_chunk_read_float(crv_inner, &fitting));
    ASSERT_FLOAT_EQ(12.5f, fitting, 1e-5f);
    int32_t flags = 0;
    float px = 0.0f, py = 0.0f;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_int(crv_inner, &flags));
    ASSERT_EQ(NMO_OK, nmo_chunk_read_float(crv_inner, &px));
    ASSERT_EQ(NMO_OK, nmo_chunk_read_float(crv_inner, &py));
    ASSERT_FLOAT_EQ(0.25f, px, 1e-5f);
    ASSERT_FLOAT_EQ(0.75f, py, 1e-5f);

    /* 3. Struct parameter: [buffer(texgen=7), object(first_id), object(0/null), none] */
    nmo_object_t *str_obj = nmo_object_repository_find_by_name(repo, "StructParam");
    ASSERT_NOT_NULL(str_obj);
    const nmo_parameter_state_t *str_p = nmo_parameter_get_state(str_obj);
    ASSERT_NOT_NULL(str_p);
    ASSERT_EQ(CKPARAM_MODE_SUBCHUNK, str_p->mode);
    ASSERT_NOT_NULL(str_p->subchunk);

    nmo_chunk_t *str_c = nmo_chunk_clone(str_p->subchunk, scratch);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(str_c));
    ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(str_c, 0x12348765u));
    int32_t mcount = 0;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_int(str_c, &mcount));
    ASSERT_EQ(4, mcount);

    for (int i = 0; i < mcount; ++i) {
        nmo_chunk_t *mc = NULL;
        ASSERT_EQ(NMO_OK, nmo_chunk_read_sub_chunk(str_c, &mc));
        ASSERT_NOT_NULL(mc);
        ASSERT_EQ(NMO_OK, nmo_chunk_start_read(mc));
        ASSERT_EQ(NMO_OK, nmo_chunk_seek_identifier(mc, 0x40u));
        nmo_guid_t mg = NMO_GUID_NULL;
        uint32_t mstate = 0u;
        ASSERT_EQ(NMO_OK, nmo_chunk_read_guid(mc, &mg));
        ASSERT_EQ(NMO_OK, nmo_chunk_read_dword(mc, &mstate));
        if (i == 0) {
            ASSERT_EQ(1u, mstate);
            void *bptr = NULL;
            size_t bsz = 0u;
            ASSERT_EQ(NMO_OK, nmo_chunk_read_buffer(mc, &bptr, &bsz));
            ASSERT_EQ(sizeof(uint32_t), bsz);
            uint32_t v = 0u;
            memcpy(&v, bptr, sizeof(v));
            ASSERT_EQ(7u, v);
        } else if (i == 1 || i == 2) {
            ASSERT_EQ(2u, mstate);
            nmo_object_id_t oid = 999u;
            ASSERT_EQ(NMO_OK, nmo_chunk_read_object_id(mc, &oid));
            ASSERT_EQ(i == 1 ? first_id : NMO_OBJECT_ID_NONE, oid);
        } else {
            ASSERT_EQ(3u, mstate);
        }
    }

    nmo_arena_destroy(scratch);
}

TEST(document_build, parameter_subchunk_setters_roundtrip_and_double_save)
{
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);

    nmo_document_builder_t *builder = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_builder_create(ctx, NULL, 0u, &builder));
    nmo_arena_t *arena = nmo_document_builder_get_arena(builder);
    ASSERT_NOT_NULL(arena);

    const nmo_document_build_object_desc_t d1 = {.id = 1u, .class_id = NMO_CID_3DENTITY, .name = "FirstObj"};
    const nmo_document_build_object_desc_t d2 = {.id = 2u, .class_id = NMO_CID_3DENTITY, .name = "SecondObj"};
    const nmo_document_build_object_desc_t d3 = {.id = 3u, .class_id = NMO_CID_PARAMETERLOCAL, .name = "ArrParam"};
    const nmo_document_build_object_desc_t d4 = {.id = 4u, .class_id = NMO_CID_PARAMETERLOCAL, .name = "CurveParam"};
    const nmo_document_build_object_desc_t d5 = {.id = 5u, .class_id = NMO_CID_PARAMETERLOCAL, .name = "StructParam"};
    void *s_arr = NULL, *s_crv = NULL, *s_str = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_object(builder, &d1, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_object(builder, &d2, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_object(builder, &d3, &s_arr, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_object(builder, &d4, &s_crv, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_object(builder, &d5, &s_str, NULL));

    const nmo_object_id_t arr_ids[3] = {1u, NMO_OBJECT_ID_NONE, 2u};
    ASSERT_EQ(NMO_OK, nmo_parameter_set_object_array(
        &((nmo_parameterlocal_state_t *)s_arr)->base, arena, arr_ids, 3u));

    const nmo_curve2d_point_t pts[2] = {
        {.x = 0.25f, .y = 0.75f},
        {.x = 1.0f, .y = 0.5f},
    };
    ASSERT_EQ(NMO_OK, nmo_parameter_set_2d_curve(
        &((nmo_parameterlocal_state_t *)s_crv)->base, arena, pts, 2u, 12.5f));

    const uint32_t texgen_val = 7u;
    const nmo_parameter_struct_member_t members[4] = {
        {.type_guid = CKPGUID_TEXGENEFFECT, .mode = CKPARAM_MODE_BUFFER,
         .buffer_data = &texgen_val, .buffer_size = sizeof(texgen_val)},
        {.type_guid = CKPGUID_3DENTITY, .mode = CKPARAM_MODE_OBJECT, .object_id = 1u},
        {.type_guid = CKPGUID_3DENTITY, .mode = CKPARAM_MODE_OBJECT, .object_id = 0u},
        {.type_guid = CKPGUID_INT, .mode = CKPARAM_MODE_NONE},
    };
    ASSERT_EQ(NMO_OK, nmo_parameter_set_struct(
        &((nmo_parameterlocal_state_t *)s_str)->base, arena,
        CKPGUID_TEXGENREFEFFECT, members, 4u));

    nmo_document_t *doc = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_builder_finish(builder, &doc, NULL));
    nmo_document_builder_destroy(builder);

    assert_subchunk_param_roundtrip(doc, 1u, 2u);

    /* Double-save same document to guarantee serialize never mutates in_state->subchunk. */
    const char *save1 = NMO_TEST_SCRATCH_FILE("test_doc_build_subchunk_1.nmo");
    const char *save2 = NMO_TEST_SCRATCH_FILE("test_doc_build_subchunk_2.nmo");
    remove(save1);
    remove(save2);
    ASSERT_EQ(NMO_OK, nmo_document_save_file(doc, save1, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_save_file(doc, save2, NULL));

    nmo_document_t *reloaded = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, save2, NULL, &reloaded));
    nmo_object_repository_t *rrepo = nmo_document_internal_repository(reloaded);
    nmo_object_t *r1 = nmo_object_repository_find_by_name(rrepo, "FirstObj");
    nmo_object_t *r2 = nmo_object_repository_find_by_name(rrepo, "SecondObj");
    ASSERT_NOT_NULL(r1);
    ASSERT_NOT_NULL(r2);
    assert_subchunk_param_roundtrip(reloaded, r1->id, r2->id);

    nmo_document_release(reloaded);
    nmo_document_release(doc);
    remove(save1);
    remove(save2);
    nmo_context_release(ctx);
}

TEST(document_build, add_manager_state_policies_and_roundtrip)
{
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);

    nmo_document_builder_t *builder = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_builder_create(ctx, NULL, 0u, &builder));

    nmo_messagemanager_state_t mm1 = {
        .message_type_count = 1u,
        .message_type_names = (const char *[]){"MsgOne"},
    };
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_document_builder_add_manager_state(
        NULL, NMO_MANAGER_GUID_MESSAGE, &mm1, 0u, NMO_DOCUMENT_BUILD_MANAGER_REPLACE));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_document_builder_add_manager_state(
        builder, NMO_GUID_NULL, &mm1, 0u, NMO_DOCUMENT_BUILD_MANAGER_REPLACE));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_document_builder_add_manager_state(
        builder, NMO_MANAGER_GUID_MESSAGE, NULL, 0u, NMO_DOCUMENT_BUILD_MANAGER_REPLACE));
    ASSERT_EQ(NMO_ERR_NOT_FOUND, nmo_document_builder_add_manager_state(
        builder, NMO_GUID(0xDEADBEEFu, 0xCAFEBABEu), &mm1, 0u, NMO_DOCUMENT_BUILD_MANAGER_REPLACE));

    ASSERT_EQ(NMO_OK, nmo_document_builder_add_manager_state(
        builder, NMO_MANAGER_GUID_MESSAGE, &mm1, 0u, NMO_DOCUMENT_BUILD_MANAGER_REPLACE));
    nmo_messagemanager_state_t mm_ignored = {
        .message_type_count = 1u,
        .message_type_names = (const char *[]){"ShouldBeIgnored"},
    };
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_manager_state(
        builder, NMO_MANAGER_GUID_MESSAGE, &mm_ignored, 0u, NMO_DOCUMENT_BUILD_MANAGER_KEEP_EXISTING));

    nmo_attribute_category_t cat1 = {.name = "CatOne", .flags = 1u, .present = true};
    nmo_attribute_descriptor_t attr1 = {
        .name = "AttrOne", .parameter_type_guid = CKPGUID_INT, .category_index = 0, .present = true,
    };
    nmo_attributemanager_state_t am1 = {
        .category_count = 1u, .categories = &cat1,
        .attribute_count = 1u, .attributes = &attr1,
    };
    nmo_attribute_category_t cat2 = {.name = "CatReplaced", .flags = 2u, .present = true};
    nmo_attribute_descriptor_t attr2 = {
        .name = "AttrReplaced", .parameter_type_guid = CKPGUID_FLOAT, .category_index = 0, .present = true,
    };
    nmo_attributemanager_state_t am2 = {
        .category_count = 1u, .categories = &cat2,
        .attribute_count = 1u, .attributes = &attr2,
    };
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_manager_state(
        builder, NMO_MANAGER_GUID_ATTRIBUTE, &am1, 0u, NMO_DOCUMENT_BUILD_MANAGER_REPLACE));
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_manager_state(
        builder, NMO_MANAGER_GUID_ATTRIBUTE, &am2, 0u, NMO_DOCUMENT_BUILD_MANAGER_REPLACE));

    const nmo_document_build_object_desc_t obj = {.id = 1u, .class_id = NMO_CID_3DENTITY, .name = "Anchor"};
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_object(builder, &obj, NULL, NULL));

    nmo_document_t *doc = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_builder_finish(builder, &doc, NULL));
    nmo_document_builder_destroy(builder);

    const char *save_path = NMO_TEST_SCRATCH_FILE("test_doc_build_mgr_state.nmo");
    remove(save_path);
    ASSERT_EQ(NMO_OK, nmo_document_save_file(doc, save_path, NULL));

    nmo_document_t *reloaded = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, save_path, NULL, &reloaded));
    const nmo_file_state_t *rfs = nmo_document_get_file_state(reloaded);
    ASSERT_NOT_NULL(rfs);
    nmo_arena_t *scratch = nmo_arena_create(NULL, 16u * 1024u);
    bool found_am = false, found_mm = false;
    for (uint32_t i = 0u; i < rfs->manager_data_count; ++i) {
        if (nmo_guid_equals(rfs->manager_data[i].guid, NMO_MANAGER_GUID_MESSAGE)) {
            nmo_chunk_t *mc = nmo_chunk_clone(rfs->manager_data[i].chunk, scratch);
            ASSERT_NOT_NULL(mc);
            ASSERT_EQ(NMO_OK, nmo_chunk_start_read(mc));
            nmo_messagemanager_state_t decoded_mm = {0};
            nmo_deserialize_context_t dctx = nmo_deserialize_context_create(scratch, NULL, NULL, 0u);
            ASSERT_EQ(NMO_OK, nmo_messagemanager_deserialize(
                &decoded_mm, mc, NULL, &dctx));
            ASSERT_EQ(1u, decoded_mm.message_type_count);
            ASSERT_STR_EQ("MsgOne", decoded_mm.message_type_names[0]);
            found_mm = true;
        } else if (nmo_guid_equals(rfs->manager_data[i].guid, NMO_MANAGER_GUID_ATTRIBUTE)) {
            nmo_chunk_t *ac = nmo_chunk_clone(rfs->manager_data[i].chunk, scratch);
            ASSERT_NOT_NULL(ac);
            ASSERT_EQ(NMO_OK, nmo_chunk_start_read(ac));
            nmo_attributemanager_state_t decoded_am = {0};
            nmo_deserialize_context_t dctx = nmo_deserialize_context_create(scratch, NULL, NULL, 0u);
            ASSERT_EQ(NMO_OK, nmo_attributemanager_deserialize(
                &decoded_am, ac, NULL, &dctx));
            ASSERT_EQ(1u, decoded_am.category_count);
            ASSERT_STR_EQ("CatReplaced", decoded_am.categories[0].name);
            ASSERT_EQ(1u, decoded_am.attribute_count);
            ASSERT_STR_EQ("AttrReplaced", decoded_am.attributes[0].name);
            found_am = true;
        }
    }
    ASSERT_TRUE(found_mm);
    ASSERT_TRUE(found_am);

    nmo_arena_destroy(scratch);
    nmo_document_release(reloaded);
    nmo_document_release(doc);
    remove(save_path);
    nmo_context_release(ctx);
}

static void assert_nested_5mode_struct(const nmo_parameter_state_t *state,
                                       nmo_arena_t *arena,
                                       nmo_object_id_t expected_outer_obj,
                                       nmo_object_id_t expected_inner_obj)
{
    nmo_parameter_struct_member_t *members = NULL;
    size_t count = 0u;
    ASSERT_EQ(NMO_OK, nmo_parameter_read_struct(state, arena, &members, &count));
    ASSERT_EQ(5u, count);

    ASSERT_EQ(CKPARAM_MODE_BUFFER, members[0].mode);
    ASSERT_EQ(sizeof(uint32_t), members[0].buffer_size);
    uint32_t got_buf = 0u;
    memcpy(&got_buf, members[0].buffer_data, sizeof(got_buf));
    ASSERT_EQ(42u, got_buf);

    ASSERT_EQ(CKPARAM_MODE_OBJECT, members[1].mode);
    ASSERT_EQ(expected_outer_obj, members[1].object_id);

    ASSERT_EQ(CKPARAM_MODE_MANAGER, members[2].mode);
    ASSERT_TRUE(nmo_guid_equals(NMO_MANAGER_GUID_MESSAGE, members[2].manager_guid));
    ASSERT_EQ(7u, members[2].manager_value);

    ASSERT_EQ(CKPARAM_MODE_BUFFER, members[3].mode);
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_PARAMETERTYPE, members[3].type_guid));
    ASSERT_EQ(sizeof(nmo_guid_t), members[3].buffer_size);
    nmo_guid_t got_type_guid = NMO_GUID_NULL;
    memcpy(&got_type_guid, members[3].buffer_data, sizeof(got_type_guid));
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_VECTOR, got_type_guid));

    ASSERT_EQ(CKPARAM_MODE_SUBCHUNK, members[4].mode);
    ASSERT_NOT_NULL(members[4].subchunk);
    const nmo_parameter_state_t inner_view = {
        .type_guid = members[4].type_guid,
        .mode = CKPARAM_MODE_SUBCHUNK,
        .has_state = true,
        .subchunk = nmo_chunk_clone(members[4].subchunk, arena),
    };
    nmo_parameter_struct_member_t *inner = NULL;
    size_t inner_count = 0u;
    ASSERT_EQ(NMO_OK, nmo_parameter_read_struct(&inner_view, arena, &inner, &inner_count));
    ASSERT_EQ(2u, inner_count);
    ASSERT_EQ(CKPARAM_MODE_OBJECT, inner[0].mode);
    ASSERT_EQ(expected_inner_obj, inner[0].object_id);
    ASSERT_EQ(CKPARAM_MODE_BUFFER, inner[1].mode);
    uint32_t got_inner_val = 0u;
    memcpy(&got_inner_val, inner[1].buffer_data, sizeof(got_inner_val));
    ASSERT_EQ(99u, got_inner_val);
}

TEST(document_build, struct_all_modes_nested_and_remap_detaches_source_doc)
{
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);

    nmo_document_builder_t *src_builder = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_builder_create(ctx, NULL, 0u, &src_builder));
    nmo_arena_t *src_arena = nmo_document_builder_get_arena(src_builder);

    const nmo_document_build_object_desc_t e1 = {.id = 1u, .class_id = NMO_CID_3DENTITY, .name = "SrcE1"};
    const nmo_document_build_object_desc_t e2 = {.id = 2u, .class_id = NMO_CID_3DENTITY, .name = "SrcE2"};
    const nmo_document_build_object_desc_t p3 = {.id = 3u, .class_id = NMO_CID_PARAMETERLOCAL, .name = "NestedStruct"};
    void *s_p3 = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_object(src_builder, &e1, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_object(src_builder, &e2, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_object(src_builder, &p3, &s_p3, NULL));

    const uint32_t inner_val = 99u;
    const nmo_parameter_struct_member_t inner_members[2] = {
        {.type_guid = CKPGUID_3DENTITY, .mode = CKPARAM_MODE_OBJECT, .object_id = 2u},
        {.type_guid = CKPGUID_INT, .mode = CKPARAM_MODE_BUFFER,
         .buffer_data = &inner_val, .buffer_size = sizeof(inner_val)},
    };
    nmo_parameter_state_t inner_state = {0};
    ASSERT_EQ(NMO_OK, nmo_parameter_set_struct(
        &inner_state, src_arena, CKPGUID_TEXGENREFEFFECT, inner_members, 2u));

    const uint32_t outer_val = 42u;
    const nmo_guid_t raw_type_guid = CKPGUID_VECTOR;
    const nmo_parameter_struct_member_t outer_members[5] = {
        {.type_guid = CKPGUID_INT, .mode = CKPARAM_MODE_BUFFER,
         .buffer_data = &outer_val, .buffer_size = sizeof(outer_val)},
        {.type_guid = CKPGUID_3DENTITY, .mode = CKPARAM_MODE_OBJECT, .object_id = 1u},
        {.type_guid = CKPGUID_MESSAGE, .mode = CKPARAM_MODE_MANAGER,
         .manager_guid = NMO_MANAGER_GUID_MESSAGE, .manager_value = 7u},
        {.type_guid = CKPGUID_PARAMETERTYPE, .mode = CKPARAM_MODE_BUFFER,
         .buffer_data = &raw_type_guid, .buffer_size = sizeof(raw_type_guid)},
        {.type_guid = CKPGUID_TEXGENREFEFFECT, .mode = CKPARAM_MODE_SUBCHUNK,
         .subchunk = inner_state.subchunk},
    };
    nmo_parameterlocal_state_t *pl = (nmo_parameterlocal_state_t *)s_p3;
    ASSERT_EQ(NMO_OK, nmo_parameter_set_struct(
        &pl->base, src_arena, CKPGUID_TEXGENREFEFFECT, outer_members, 5u));

    nmo_document_t *src_doc = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_builder_finish(src_builder, &src_doc, NULL));
    nmo_document_builder_destroy(src_builder);

    nmo_arena_t *check_arena = nmo_arena_create(NULL, 16u * 1024u);
    assert_nested_5mode_struct(&pl->base, check_arena, 1u, 2u);

    const char *src_path = NMO_TEST_SCRATCH_FILE("test_doc_build_5mode_src.nmo");
    remove(src_path);
    ASSERT_EQ(NMO_OK, nmo_document_save_file(src_doc, src_path, NULL));
    nmo_document_release(src_doc);

    nmo_document_t *loaded_src = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, src_path, NULL, &loaded_src));
    nmo_object_repository_t *lrepo = nmo_document_internal_repository(loaded_src);
    nmo_object_t *l_p3 = nmo_object_repository_find_by_name(lrepo, "NestedStruct");
    ASSERT_NOT_NULL(l_p3);
    const nmo_parameter_state_t *loaded_ps = nmo_parameter_get_state(l_p3);
    ASSERT_NOT_NULL(loaded_ps);
    ASSERT_NOT_NULL(loaded_ps->subchunk);
    ASSERT_NOT_NULL(loaded_ps->subchunk->file_context);

    /* Standalone nmo_parameter_remap_subchunk detaches file_context and remaps nested IDs. */
    nmo_parameter_state_t direct_remapped = *loaded_ps;
    const id_remap_pair_t remap_pairs[3] = {{1u, 11u}, {2u, 22u}, {3u, 33u}};
    const id_remap_list_t remap_list = {remap_pairs, 3u};
    ASSERT_EQ(NMO_OK, nmo_parameter_remap_subchunk(
        &direct_remapped, check_arena, remap_pair_fn, (void *)&remap_list));
    ASSERT_NULL(direct_remapped.subchunk->file_context);

    /* Copy into new builder, release loaded_src before saving dst_doc (ASan checks no UAF). */
    nmo_document_builder_t *dst_builder = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_builder_create(ctx, NULL, 0u, &dst_builder));
    nmo_object_t *l_e1 = nmo_object_repository_find_by_name(lrepo, "SrcE1");
    nmo_object_t *l_e2 = nmo_object_repository_find_by_name(lrepo, "SrcE2");
    ASSERT_NOT_NULL(l_e1);
    ASSERT_NOT_NULL(l_e2);

    const nmo_document_build_object_desc_t d_e1 = {
        .id = 11u, .class_id = NMO_CID_3DENTITY, .name = "SrcE1", .file_id = 11u,
    };
    const nmo_document_build_object_desc_t d_e2 = {
        .id = 22u, .class_id = NMO_CID_3DENTITY, .name = "SrcE2", .file_id = 22u,
    };
    const nmo_document_build_object_desc_t d_p3 = {
        .id = 33u, .class_id = NMO_CID_PARAMETERLOCAL, .name = "NestedStruct", .file_id = 33u,
    };
    const id_remap_pair_t copy_pairs[3] = {
        {l_e1->id, 11u}, {l_e2->id, 22u}, {l_p3->id, 33u},
    };
    const id_remap_list_t copy_list = {copy_pairs, 3u};
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_object_copy(
        dst_builder, &d_e1, nmo_object_get_state(l_e1), l_e1->state_size,
        remap_pair_fn, (void *)&copy_list, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_object_copy(
        dst_builder, &d_e2, nmo_object_get_state(l_e2), l_e2->state_size,
        remap_pair_fn, (void *)&copy_list, NULL));
    void *dst_p3_raw = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_object_copy(
        dst_builder, &d_p3, nmo_object_get_state(l_p3), l_p3->state_size,
        remap_pair_fn, (void *)&copy_list, &dst_p3_raw));
    nmo_document_t *dst_doc = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_builder_finish(dst_builder, &dst_doc, NULL));
    nmo_document_builder_destroy(dst_builder);

    nmo_document_release(loaded_src);
    assert_nested_5mode_struct(&direct_remapped, check_arena, 11u, 22u);
    assert_nested_5mode_struct(
        nmo_parameter_state_from_raw(NMO_CID_PARAMETERLOCAL, dst_p3_raw),
        check_arena, 11u, 22u);

    const char *dst_path1 = NMO_TEST_SCRATCH_FILE("test_doc_build_5mode_dst1.nmo");
    const char *dst_path2 = NMO_TEST_SCRATCH_FILE("test_doc_build_5mode_dst2.nmo");
    remove(dst_path1);
    remove(dst_path2);
    ASSERT_EQ(NMO_OK, nmo_document_save_file(dst_doc, dst_path1, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_save_file(dst_doc, dst_path2, NULL));

    nmo_document_t *reloaded_dst = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, dst_path2, NULL, &reloaded_dst));
    nmo_object_repository_t *rrepo = nmo_document_internal_repository(reloaded_dst);
    nmo_object_t *r_e1 = nmo_object_repository_find_by_name(rrepo, "SrcE1");
    nmo_object_t *r_e2 = nmo_object_repository_find_by_name(rrepo, "SrcE2");
    nmo_object_t *r_p3 = nmo_object_repository_find_by_name(rrepo, "NestedStruct");
    ASSERT_NOT_NULL(r_e1);
    ASSERT_NOT_NULL(r_e2);
    ASSERT_NOT_NULL(r_p3);
    assert_nested_5mode_struct(nmo_parameter_get_state(r_p3), check_arena, r_e1->id, r_e2->id);

    nmo_arena_destroy(check_arena);
    nmo_document_release(reloaded_dst);
    nmo_document_release(dst_doc);
    remove(src_path);
    remove(dst_path1);
    remove(dst_path2);
    nmo_context_release(ctx);
}

TEST(document_build, texture_raw_slot_copy_aliasing_and_legacy_promotions)
{
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    nmo_arena_t *tmp = nmo_arena_create(NULL, 16u * 1024u);

    /* Self-copy & NULL-plane zeroing on nmo_texture_raw_slot_copy */
    uint8_t px[16] = {10u, 20u, 30u, 255u, 40u, 50u, 60u, 255u, 0};
    nmo_texture_raw_slot_t slot = {0};
    ASSERT_EQ(NMO_OK, nmo_texture_raw_slot_from_rgba32(tmp, px, 2, 2, &slot));
    const uint8_t *orig_blue = slot.blue_data;
    slot.alpha_data = NULL;
    slot.alpha_size = 999u; /* stale nonzero size on NULL plane must be zeroed */
    ASSERT_EQ(NMO_OK, nmo_texture_raw_slot_copy(tmp, &slot, &slot));
    ASSERT_TRUE(slot.blue_data != orig_blue);
    ASSERT_NULL(slot.alpha_data);
    ASSERT_EQ(0u, slot.alpha_size);
    ASSERT_EQ(4u, slot.blue_size);

    /* Invalid-argument check on nmo_texture_set_user_mipmaps */
    nmo_texture_state_t bad_tx = {0};
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_texture_set_user_mipmaps(NULL, NULL, 0u));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_texture_set_user_mipmaps(&bad_tx, NULL, 1u));

    /* Legacy CKObjectAnimation, CKBeObject priority, and CKTexture promotion save/reload */
    nmo_document_builder_t *builder = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_builder_create(ctx, NULL, 0u, &builder));
    const nmo_document_build_object_desc_t oa_desc = {
        .id = 1u, .class_id = NMO_CID_OBJECTANIMATION, .name = "LegacyAnim",
    };
    const nmo_document_build_object_desc_t be_desc = {
        .id = 2u, .class_id = NMO_CID_BEOBJECT, .name = "LegacyBe",
    };
    const nmo_document_build_object_desc_t tx_desc = {
        .id = 3u, .class_id = NMO_CID_TEXTURE, .name = "LegacyTex",
    };
    void *s_oa = NULL, *s_be = NULL, *s_tx = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_object(builder, &oa_desc, &s_oa, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_object(builder, &be_desc, &s_be, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_object(builder, &tx_desc, &s_tx, NULL));

    nmo_objectanimation_state_t *oa = (nmo_objectanimation_state_t *)s_oa;
    oa->format = CKOBJANIM_FORMAT_LEGACY;
    oa->has_root_pos = 1u;
    oa->root_pos = (nmo_vector_t){3.0f, 4.0f, 5.0f};

    nmo_beobject_state_t *be = (nmo_beobject_state_t *)s_be;
    be->has_data_section = 1u;
    be->data_is_legacy = 1u;
    nmo_beobject_set_priority(be, 9);

    nmo_texture_state_t *tx = (nmo_texture_state_t *)s_tx;
    tx->has_oldtexonly = 0u;
    tx->has_legacy_video_format = 1u;
    tx->legacy_use_mipmap = 1;
    tx->mipmap_level = UINT8_MAX;
    tx->is_transparent = 1u;
    tx->transparent_color = 0xFF112233u;
    nmo_texture_promote_for_modern_save(tx);

    nmo_document_t *doc = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_builder_finish(builder, &doc, NULL));
    nmo_document_builder_destroy(builder);

    const char *path = NMO_TEST_SCRATCH_FILE("test_doc_build_legacy_promo.nmo");
    remove(path);
    ASSERT_EQ(NMO_OK, nmo_document_save_file(doc, path, NULL));
    nmo_document_release(doc);

    nmo_document_t *reloaded = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, path, NULL, &reloaded));
    nmo_object_repository_t *repo = nmo_document_internal_repository(reloaded);

    const nmo_objectanimation_state_t *r_oa = (const nmo_objectanimation_state_t *)
        nmo_object_get_state(nmo_object_repository_find_by_name(repo, "LegacyAnim"));
    ASSERT_EQ(CKOBJANIM_FORMAT_LEGACY, r_oa->format);
    ASSERT_FLOAT_EQ(3.0f, r_oa->root_pos.x, 1e-4f);

    const nmo_beobject_state_t *r_be = (const nmo_beobject_state_t *)
        nmo_object_get_state(nmo_object_repository_find_by_name(repo, "LegacyBe"));
    ASSERT_EQ(9, r_be->priority);

    const nmo_texture_state_t *r_tx = (const nmo_texture_state_t *)
        nmo_object_get_state(nmo_object_repository_find_by_name(repo, "LegacyTex"));
    ASSERT_EQ(1u, r_tx->is_transparent);
    ASSERT_EQ(UINT8_MAX, r_tx->mipmap_level);
    ASSERT_EQ(0xFF112233u, r_tx->transparent_color);

    nmo_arena_destroy(tmp);
    nmo_document_release(reloaded);
    remove(path);
    nmo_context_release(ctx);
}

TEST(document_build, parameter_remap_sequence_ids_and_compact_embedded_subchunk)
{
    nmo_arena_t *arena = nmo_arena_create(NULL, 16u * 1024u);
    ASSERT_NOT_NULL(arena);

    /* Build a nested child subchunk holding an object-ID sequence with duplicate IDs. */
    nmo_chunk_t *child = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(child);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(child));
    const nmo_object_id_t child_ids[3] = {10u, 20u, 10u};
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id_array(child, child_ids, 3u));
    nmo_chunk_close(child);

    /* Build a top-level generic parameter subchunk with:
     *  - a top-level object-ID sequence (0xFFFFFFFF marker in ids[]) with duplicate IDs
     *  - a regular embedded subchunk (child)
     *  - an old compact embedded subchunk (total_size >= 4 && data[pos + 2] == total_size - 4)
     */
    nmo_chunk_t *outer = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(outer);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(outer));
    const nmo_object_id_t top_ids[3] = {10u, 30u, 10u};
    ASSERT_EQ(NMO_OK, nmo_chunk_write_object_id_array(outer, top_ids, 3u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_sub_chunk(outer, child));

    /* Append an old compact embedded subchunk and record its chunk_ref offset. */
    const uint32_t compact_pos = (uint32_t)outer->data.count;
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(outer, 5u)); /* total_size */
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(outer, 0u)); /* class/header word */
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(outer, 1u)); /* == total_size - 4 => compact */
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(outer, 0u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(outer, 0u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_dword(outer, 0xABCD1234u));
    ASSERT_EQ(NMO_OK, nmo_chunk_array_append(
                          &outer->chunk_refs, outer->arena, sizeof(uint32_t), &compact_pos));
    nmo_chunk_close(outer);

    nmo_parameter_state_t pstate;
    memset(&pstate, 0, sizeof(pstate));
    pstate.has_state = true;
    pstate.mode = CKPARAM_MODE_SUBCHUNK;
    pstate.type_guid = (nmo_guid_t){0xCAFEBABEu, 0x00001234u};
    pstate.subchunk = outer;

    const id_remap_pair_t pairs[3] = {{10u, 101u}, {20u, 202u}, {30u, 303u}};
    const id_remap_list_t list = {pairs, 3u};
    ASSERT_EQ(NMO_OK, nmo_parameter_remap_subchunk(
                          &pstate, arena, remap_pair_fn, (void *)&list));
    ASSERT_NOT_NULL(pstate.subchunk);
    ASSERT_TRUE(pstate.subchunk != outer);

    /* Verify top-level sequence IDs and nested child sequence IDs were remapped,
     * while the compact embedded subchunk stayed untouched. */
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(pstate.subchunk));
    nmo_object_id_t *got_top = NULL;
    size_t got_top_count = 0u;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_object_id_array(
                          pstate.subchunk, &got_top, &got_top_count, arena));
    ASSERT_EQ(3u, got_top_count);
    ASSERT_EQ(101u, got_top[0]);
    ASSERT_EQ(303u, got_top[1]);
    ASSERT_EQ(101u, got_top[2]);

    nmo_chunk_t *got_child = NULL;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_sub_chunk(pstate.subchunk, &got_child));
    ASSERT_NOT_NULL(got_child);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(got_child));
    nmo_object_id_t *got_child_ids = NULL;
    size_t got_child_count = 0u;
    ASSERT_EQ(NMO_OK, nmo_chunk_read_object_id_array(
                          got_child, &got_child_ids, &got_child_count, arena));
    ASSERT_EQ(3u, got_child_count);
    ASSERT_EQ(101u, got_child_ids[0]);
    ASSERT_EQ(202u, got_child_ids[1]);
    ASSERT_EQ(101u, got_child_ids[2]);

    const uint32_t *remapped_dwords = (const uint32_t *)pstate.subchunk->data.data;
    ASSERT_EQ(0xABCD1234u, remapped_dwords[compact_pos + 5u]);

    nmo_arena_destroy(arena);
}

TEST(document_build, behaviormanager_schema_and_builder_state_chunk_file_kept)
{
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);

    nmo_document_builder_t *builder = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_builder_create(ctx, NULL, 0u, &builder));

    const nmo_document_build_object_desc_t parent_desc = {
        .id = 1u, .class_id = NMO_CID_3DENTITY, .name = "ParentEnt", .file_id = 1u,
    };
    const nmo_document_build_object_desc_t child_desc = {
        .id = 2u, .class_id = NMO_CID_3DENTITY, .name = "ChildEnt", .file_id = 2u,
    };
    const nmo_document_build_object_desc_t scene_desc = {
        .id = 3u, .class_id = NMO_CID_SCENE, .name = "MainScene", .file_id = 3u,
    };
    void *scene_raw = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_object(builder, &parent_desc, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_object(builder, &child_desc, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_object(builder, &scene_desc, &scene_raw, NULL));

    nmo_3dentity_state_t ic_state;
    memset(&ic_state, 0, sizeof(ic_state));
    ASSERT_EQ(NMO_OK, nmo_3dentity_vtable.create(&ic_state, NULL, NULL));
    ic_state.world_matrix[0] = 1.0f;
    ic_state.world_matrix[5] = 1.0f;
    ic_state.world_matrix[10] = 1.0f;
    ic_state.world_matrix[15] = 1.0f;
    ic_state.world_matrix[12] = 42.5f;
    ic_state.parent = nmo_ref_from_id(1u);
    ic_state.has_entityndata_chunk = 1u;

    nmo_chunk_t *ic_chunk = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_builder_serialize_state_chunk(
        builder, NMO_CID_3DENTITY, &ic_state, CK_STATESAVE_3DENTITYONLY, &ic_chunk));
    ASSERT_NOT_NULL(ic_chunk);
    ASSERT_EQ(0u, ic_chunk->chunk_options & NMO_CHUNK_OPTION_FILE);
    ASSERT_NE(0u, ic_chunk->chunk_options & NMO_CHUNK_OPTION_FILE_KEPT);
    nmo_3dentity_vtable.destroy(&ic_state, NULL, NULL);

    nmo_arena_t *scratch = nmo_arena_create(NULL, 8192u);
    ASSERT_NOT_NULL(scratch);
    nmo_id_remap_t *remap = nmo_id_remap_create(scratch);
    ASSERT_NOT_NULL(remap);
    ASSERT_EQ(NMO_OK, nmo_id_remap_add(remap, 1u, 2u));

    nmo_chunk_t *remapped_ic = NULL;
    bool opaque = true;
    const nmo_document_build_chunk_remap_t chunk_remap = {.object_id_remap = remap};
    ASSERT_EQ(NMO_OK, nmo_document_builder_clone_chunk(
        builder, ic_chunk, NMO_DOCUMENT_BUILD_CHUNK_SOURCE_SHIFTED,
        &chunk_remap, &remapped_ic, &opaque));
    ASSERT_NOT_NULL(remapped_ic);
    ASSERT_FALSE(opaque);
    ASSERT_EQ(0u, remapped_ic->chunk_options & NMO_CHUNK_OPTION_FILE);
    ASSERT_NE(0u, remapped_ic->chunk_options & NMO_CHUNK_OPTION_FILE_KEPT);

    nmo_scene_state_t *scene = (nmo_scene_state_t *)scene_raw;
    nmo_scene_object_desc_t *descs = NULL;
    ASSERT_EQ(NMO_OK, nmo_array_extend(&scene->object_descs, 2u, (void **)&descs));
    descs[0] = (nmo_scene_object_desc_t){
        .ref = nmo_ref_from_id(2u), .initial_value = ic_chunk,
        .flags = CK_SCENEOBJECT_START_ACTIVATE | CK_SCENEOBJECT_START_RESET,
    };
    descs[1] = (nmo_scene_object_desc_t){
        .ref = nmo_ref_from_id(1u), .initial_value = remapped_ic,
        .flags = CK_SCENEOBJECT_START_ACTIVATE,
    };

    const nmo_behaviormanager_state_t bm = {.max_iterations = 4321};
    ASSERT_EQ(NMO_OK, nmo_document_builder_add_manager_state(
        builder, NMO_MANAGER_GUID_BEHAVIOR, &bm, 0u, NMO_DOCUMENT_BUILD_MANAGER_REPLACE));

    nmo_document_t *doc = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_builder_finish(builder, &doc, NULL));
    nmo_document_builder_destroy(builder);

    const char *save_path = NMO_TEST_SCRATCH_FILE("test_doc_build_bm_ic.nmo");
    remove(save_path);
    ASSERT_EQ(NMO_OK, nmo_document_save_file(doc, save_path, NULL));

    nmo_document_t *reloaded = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, save_path, NULL, &reloaded));
    const nmo_file_state_t *rfs = nmo_document_get_file_state(reloaded);
    ASSERT_NOT_NULL(rfs);
    bool found_bm = false;
    for (uint32_t i = 0u; i < rfs->manager_data_count; ++i) {
        if (nmo_guid_equals(rfs->manager_data[i].guid, NMO_MANAGER_GUID_BEHAVIOR)) {
            nmo_chunk_t *mc = nmo_chunk_clone(rfs->manager_data[i].chunk, scratch);
            ASSERT_NOT_NULL(mc);
            ASSERT_EQ(NMO_OK, nmo_chunk_start_read(mc));
            nmo_behaviormanager_state_t decoded_bm = {0};
            ASSERT_EQ(NMO_OK, nmo_behaviormanager_deserialize(&decoded_bm, mc, NULL, NULL));
            ASSERT_EQ(4321, decoded_bm.max_iterations);
            found_bm = true;
        }
    }
    ASSERT_TRUE(found_bm);

    nmo_object_repository_t *rrepo = nmo_document_internal_repository(reloaded);
    nmo_object_t *rparent = nmo_object_repository_find_by_name(rrepo, "ParentEnt");
    nmo_object_t *rchild = nmo_object_repository_find_by_name(rrepo, "ChildEnt");
    nmo_object_t *rscene_obj = nmo_object_repository_find_by_name(rrepo, "MainScene");
    ASSERT_NOT_NULL(rparent);
    ASSERT_NOT_NULL(rchild);
    ASSERT_NOT_NULL(rscene_obj);
    const nmo_scene_state_t *rscene = (const nmo_scene_state_t *)nmo_object_get_state(rscene_obj);
    ASSERT_NOT_NULL(rscene);
    ASSERT_EQ(2u, rscene->object_descs.count);
    const nmo_scene_object_desc_t *rdescs =
        NMO_ARRAY_DATA(nmo_scene_object_desc_t, &rscene->object_descs);
    ASSERT_NOT_NULL(rdescs[0].initial_value);
    ASSERT_EQ(0u, rdescs[0].initial_value->chunk_options & NMO_CHUNK_OPTION_FILE);
    ASSERT_NOT_NULL(rdescs[1].initial_value);
    ASSERT_EQ(0u, rdescs[1].initial_value->chunk_options & NMO_CHUNK_OPTION_FILE);

    nmo_chunk_t *ic0 = nmo_chunk_clone(rdescs[0].initial_value, scratch);
    nmo_chunk_t *ic1 = nmo_chunk_clone(rdescs[1].initial_value, scratch);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(ic0));
    ASSERT_EQ(NMO_OK, nmo_chunk_start_read(ic1));
    nmo_3dentity_state_t dec0 = {0}, dec1 = {0};
    ASSERT_EQ(NMO_OK, nmo_3dentity_vtable.create(&dec0, NULL, NULL));
    ASSERT_EQ(NMO_OK, nmo_3dentity_vtable.create(&dec1, NULL, NULL));
    nmo_deserialize_context_t dctx = nmo_deserialize_context_create(scratch, NULL, NULL, 0u);
    ASSERT_EQ(NMO_OK, nmo_3dentity_deserialize(&dec0, ic0, NULL, &dctx));
    ASSERT_EQ(NMO_OK, nmo_3dentity_deserialize(&dec1, ic1, NULL, &dctx));
    ASSERT_FLOAT_EQ(42.5f, dec0.world_matrix[12], 1e-5f);
    ASSERT_EQ(rparent->id, nmo_ref_runtime_id(&dec0.parent));
    ASSERT_EQ(rchild->id, nmo_ref_runtime_id(&dec1.parent));
    nmo_3dentity_vtable.destroy(&dec0, NULL, NULL);
    nmo_3dentity_vtable.destroy(&dec1, NULL, NULL);

    nmo_arena_destroy(scratch);
    nmo_document_release(reloaded);
    nmo_document_release(doc);
    remove(save_path);
    nmo_context_release(ctx);
}

static bool cancel_on_completion(void *user, nmo_save_phase_t phase, float progress,
                                 const char *text)
{
    (void)text;
    return phase != *(nmo_save_phase_t *)user || progress < 1.0f;
}

TEST(document_build, late_save_cancellation_preserves_destination)
{
    nmo_context_t *ctx = nmo_context_create(NULL);
    nmo_document_t *doc = nmo_document_create(ctx, NULL);
    nmo_object_id_t id;
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        doc, NMO_CID_OBJECT, "saved", (nmo_guid_t){0}, &id, NULL));
    const char *path = NMO_TEST_SCRATCH_FILE("cancel-save.nmo");
    ASSERT_EQ(NMO_OK, nmo_document_save_file(doc, path, NULL));
    ASSERT_EQ(NMO_OK, nmo_document_internal_create_object(
        doc, NMO_CID_OBJECT, "pending", (nmo_guid_t){0}, &id, NULL));

    nmo_save_options_t opts = nmo_save_options_default();
    opts.progress_fn = cancel_on_completion;
    opts.allow_cancel = true;
    nmo_save_phase_t phases[] = {NMO_SAVE_PHASE_CRC, NMO_SAVE_PHASE_WRITE, NMO_SAVE_PHASE_POST_HOOKS};
    for (size_t i = 0; i < sizeof(phases) / sizeof(phases[0]); ++i) {
        opts.progress_user_data = &phases[i];
        ASSERT_EQ(NMO_ERR_CANCELLED, nmo_document_save_file(doc, path, &opts));
        nmo_document_t *loaded = NULL;
        ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, path, NULL, &loaded));
        ASSERT_EQ(1u, nmo_document_object_count(loaded));
        ASSERT_NOT_NULL(nmo_object_repository_find_by_name(nmo_document_get_repository(loaded), "saved"));
        nmo_document_release(loaded);
    }
    remove(path);
    ASSERT_EQ(NMO_ERR_CANCELLED, nmo_document_save_file(doc, path, &opts));
    ASSERT_NULL(fopen(path, "rb"));
    opts.allow_cancel = false;
    ASSERT_EQ(NMO_OK, nmo_document_save_file(doc, path, &opts));
    remove(path);
    nmo_document_release(doc);
    nmo_context_release(ctx);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(document_build, late_save_cancellation_preserves_destination);
    REGISTER_TEST(document_build, synthetic_roundtrip_metadata_and_dedup);
    REGISTER_TEST(document_build, copy_detaches_array_allocator_even_with_default_desc);
    REGISTER_TEST(document_build, remaps_trackable_chunks_and_gates_opaque_file_chunks);
    REGISTER_TEST(document_build, handles_mixed_1based_ids_and_parsed_embedded_subchunks);
    REGISTER_TEST(document_build, manager_policies_keep_existing_and_replace);
    REGISTER_TEST(document_build, validates_duplicate_ids_and_bad_arguments);
    REGISTER_TEST(document_build, parameter_subchunk_setters_roundtrip_and_double_save);
    REGISTER_TEST(document_build, add_manager_state_policies_and_roundtrip);
    REGISTER_TEST(document_build, struct_all_modes_nested_and_remap_detaches_source_doc);
    REGISTER_TEST(document_build, texture_raw_slot_copy_aliasing_and_legacy_promotions);
    REGISTER_TEST(document_build, parameter_remap_sequence_ids_and_compact_embedded_subchunk);
    REGISTER_TEST(document_build, behaviormanager_schema_and_builder_state_chunk_file_kept);
TEST_MAIN_END()
