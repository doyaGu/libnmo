#ifndef TEST_ENGINE_EXPORT_SCENE_FIXTURE_H
#define TEST_ENGINE_EXPORT_SCENE_FIXTURE_H

#include "engine_fixture.h"
#include "document/nmo_document_load.h"
#include "document/nmo_document_objects.h"
#include "engine/nmo_engine_export.h"
#include "format/nmo_chunk_api.h"
#include "object/builtin/nmo_level_schemas.h"
#include "object/builtin/nmo_scene_schemas.h"

static inline void export_save_and_reload(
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

    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, path, NULL, out_file));
    ASSERT_NOT_NULL(*out_file);
    ASSERT_EQ(mem_stats.exported_objects, nmo_document_object_count(*out_file));
    remove(path);

    if (out_stats != NULL) {
        *out_stats = save_stats;
    }
}

static inline nmo_object_t *find_obj(nmo_document_t *doc, const char *name, nmo_class_id_t class_id)
{
    nmo_object_repository_t *repo = nmo_document_internal_repository(doc);
    size_t count = nmo_object_repository_get_count(repo);
    for (size_t i = 0u; i < count; ++i) {
        nmo_object_t *obj = nmo_object_repository_get_by_index(repo, i);
        if (obj != NULL && (class_id == 0u || obj->class_id == class_id) &&
            obj->name != NULL && strcmp(obj->name, name) == 0) {
            return obj;
        }
    }
    return NULL;
}

static inline void make_nonfile_ic(
    engine_fixture_t *f,
    nmo_class_id_t class_id,
    const void *state,
    const nmo_type_vtable_t *vtable,
    nmo_chunk_t **out_chunk)
{
    *out_chunk = NULL;
    nmo_arena_t *arena = nmo_document_internal_arena(f->document);
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = class_id;
    nmo_serialize_context_t sctx =
        nmo_serialize_context_create_nonfile(arena, f->repo, CK_STATESAVE_ALL);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, vtable->serialize(state, chunk, NULL, &sctx));
    nmo_chunk_close(chunk);
    *out_chunk = chunk;
}

static inline void install_level_with_scenes(
    engine_fixture_t *f,
    nmo_object_id_t level_scene_id,
    const nmo_object_id_t *member_ids,
    nmo_chunk_t *const *member_ics,
    const uint32_t *member_flags,
    size_t member_count,
    const nmo_object_id_t *extra_scenes,
    size_t extra_scene_count,
    nmo_object_id_t *out_level_id)
{
    nmo_object_id_t level_id = fixture_create(f, NMO_CID_LEVEL, "MainLevel");
    nmo_level_state_t *lvl = (nmo_level_state_t *)fixture_state(f, level_id);
    ASSERT_NOT_NULL(lvl);
    lvl->level_scene = nmo_ref_from_id(level_scene_id);
    lvl->current_scene = nmo_ref_from_id(level_scene_id);

    if (level_scene_id != 0u) {
        nmo_ref_t r = nmo_ref_from_id(level_scene_id);
        ASSERT_EQ(NMO_OK, nmo_array_append(&lvl->scene_ids, &r));
    }
    for (size_t i = 0u; i < extra_scene_count; ++i) {
        nmo_ref_t r = nmo_ref_from_id(extra_scenes[i]);
        ASSERT_EQ(NMO_OK, nmo_array_append(&lvl->scene_ids, &r));
    }

    nmo_scene_state_t ls;
    memset(&ls, 0, sizeof(ls));
    ASSERT_EQ(NMO_OK, nmo_scene_vtable.create(&ls, NULL, NULL));
    ls.level = nmo_ref_from_id(level_id);
    if (member_count > 0u) {
        nmo_scene_object_desc_t *descs = NULL;
        ASSERT_EQ(NMO_OK, nmo_array_extend(&ls.object_descs, member_count, (void **)&descs));
        for (size_t i = 0u; i < member_count; ++i) {
            descs[i] = (nmo_scene_object_desc_t){
                .ref = nmo_ref_from_id(member_ids[i]),
                .initial_value = member_ics != NULL ? member_ics[i] : NULL,
                .flags = member_flags != NULL ? member_flags[i] : CK_SCENEOBJECT_START_ACTIVATE,
            };
        }
    }
    nmo_arena_t *arena = nmo_document_internal_arena(f->document);
    ASSERT_EQ(NMO_OK, nmo_level_scene_set(lvl, arena, &ls));
    nmo_scene_vtable.destroy(&ls, NULL, NULL);
    if (out_level_id != NULL) {
        *out_level_id = level_id;
    }
}

#endif
