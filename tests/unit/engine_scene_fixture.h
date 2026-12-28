#ifndef NMO_TEST_ENGINE_SCENE_FIXTURE_H
#define NMO_TEST_ENGINE_SCENE_FIXTURE_H

#include "engine_fixture.h"
#include "document/nmo_document_save.h"
#include "object/builtin/nmo_level_schemas.h"
#include "object/builtin/nmo_scene_schemas.h"

static inline void install_scene_with_flags(engine_fixture_t *f, const nmo_object_id_t *ids,
    nmo_chunk_t *const *ics, size_t count, nmo_object_id_t *out_level, uint32_t flags)
{
    nmo_object_id_t level_id = fixture_create(f, NMO_CID_LEVEL, "Level");
    nmo_level_state_t *level = fixture_state(f, level_id);
    ASSERT_NOT_NULL(level);
    nmo_scene_state_t scene;
    memset(&scene, 0, sizeof(scene));
    ASSERT_EQ(NMO_OK, nmo_scene_vtable.create(&scene, NULL, NULL));
    scene.level = nmo_ref_from_id(level_id);
    nmo_scene_object_desc_t *descs = NULL;
    ASSERT_EQ(NMO_OK, nmo_array_extend(&scene.object_descs, count, (void **)&descs));
    for (size_t i = 0; i < count; i++) {
        descs[i].ref = nmo_ref_from_id(ids[i]);
        descs[i].flags = flags;
        descs[i].initial_value = ics[i];
        nmo_object_t *object = nmo_object_repository_find_by_id(f->repo, ids[i]);
        if (object != NULL && object->class_id == NMO_CID_CAMERA) scene.starting_camera = descs[i].ref;
    }
    nmo_arena_t *arena = nmo_document_internal_arena(f->document);
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = NMO_CID_SCENE;
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_serialize_context_t context = nmo_serialize_context_create(arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_scene_serialize(&scene, chunk, NULL, &context));
    nmo_chunk_close(chunk);
    level->level_scene_chunk = chunk;
    nmo_scene_vtable.destroy(&scene, NULL, NULL);
    if (out_level != NULL) *out_level = level_id;
}

static inline void install_scene(engine_fixture_t *f, const nmo_object_id_t *ids,
    nmo_chunk_t *const *ics, size_t count, nmo_object_id_t *out_level)
{
    install_scene_with_flags(f, ids, ics, count, out_level, CK_SCENEOBJECT_START_ACTIVATE);
}

static inline int finish_function(nmo_engine_block_t *block)
{
    nmo_engine_block_activate_input(block, 0, false);
    return NMO_ENGINE_BR_OK;
}

static inline void make_other_scene(engine_fixture_t *f, const nmo_object_id_t *ids, size_t count,
                                    uint32_t flags, nmo_chunk_t *ic, nmo_object_id_t *out)
{
    *out = 0;
    nmo_object_id_t id = fixture_create(f, NMO_CID_SCENE, "Other Scene");
    nmo_scene_state_t *state = fixture_state(f, id);
    ASSERT_NOT_NULL(state);
    nmo_scene_object_desc_t *descs = NULL;
    ASSERT_EQ(NMO_OK, nmo_array_extend(&state->object_descs, count, (void **)&descs));
    for (size_t i = 0; i < count; i++) {
        descs[i].ref = nmo_ref_from_id(ids[i]);
        descs[i].flags = flags;
        descs[i].initial_value = i == count - 1 ? ic : NULL;
    }
    *out = id;
}

#endif
