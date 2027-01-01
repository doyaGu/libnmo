#include "bb_fixture.h"
#include "engine/motion/animation/animation.h"
#include "engine/kernel/entity3d/transform.h"
#include "engine/nmo_engine_render.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"

#include <math.h>
#include <stdio.h>
#define POSITION 0x637c4301u

static nmo_object_id_t shared_animation(engine_fixture_t *f, const char *name, nmo_object_id_t owner)
{
    nmo_object_id_t id = fixture_create(f, NMO_CID_OBJECTANIMATION, name);
    nmo_objectanimation_state_t *state = fixture_state(f, id);
    if (state == NULL) return 0;
    state->format = CKOBJANIM_FORMAT_SHARED;
    state->has_shared_anim = 1;
    state->shared_anim = nmo_ref_from_id(owner);
    state->entity = nmo_ref_from_id(f->owner_id);
    return id;
}

static const char *resolve_file(void *data, const char *name)
{
    (void)name;
    return data;
}

TEST(engine_composition, loaded_shared_references_resolve_inside_their_module)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_t *entity = nmo_object_repository_find_by_id(f.repo, f.owner_id);
    ASSERT_EQ(NMO_OK, nmo_object_set_name(entity, "Shared Target"));
    nmo_object_id_t owner = fixture_create(&f, NMO_CID_OBJECTANIMATION, "Keys");
    nmo_object_id_t alias = shared_animation(&f, "Alias", owner);
    float position[] = {0, 0,0,0, 8, 8,16,24};
    nmo_objanim_controller_t controller = {POSITION, 2, sizeof(position), position};
    nmo_objectanimation_state_t *state = fixture_state(&f, owner);
    state->format = CKOBJANIM_FORMAT_CONTROLLERS;
    state->has_length = 1;
    state->length = 8;
    state->flags = CK_OBJECTANIMATION_IGNOREPOS;
    state->controller_count = 1;
    state->controllers = &controller;
    fixture_begin_edit(&f);
    fixture_commit(&f, NULL);
    const char *path = NMO_TEST_SCRATCH_FILE("engine_shared.cmo");
    ASSERT_EQ(NMO_OK, nmo_document_internal_save_file(f.document, path, NULL, NULL));
    engine_fixture_t host;
    fixture_begin_document(&host);
    fixture_begin_edit(&host);
    fixture_commit(&host, NULL);
    nmo_engine_set_file_resolver(host.engine, resolve_file, (void *)path);
    int32_t file = -1;
    ASSERT_EQ(NMO_OK, nmo_engine_load(host.engine, "shared.cmo", false, &file));
    ASSERT_TRUE(file > 0);
    nmo_object_id_t loaded = nmo_engine_object_named(host.engine, "Alias", NMO_CID_OBJECTANIMATION);
    nmo_object_id_t target = nmo_engine_object_named(host.engine, "Shared Target", NMO_CID_3DENTITY);
    ASSERT_TRUE(loaded != 0 && loaded != alias && target != 0 && target != host.owner_id);
    ASSERT_TRUE(eng_object_animation_set_step(host.engine, loaded, 0.5f));
    float matrix[16];
    ASSERT_TRUE(nmo_engine_entity_world_matrix(host.engine, target, matrix));
    ASSERT_FLOAT_EQ(4, matrix[12], 0.000001f);
    ASSERT_FLOAT_EQ(8, matrix[13], 0.000001f);
    ASSERT_FLOAT_EQ(12, matrix[14], 0.000001f);
    ASSERT_TRUE(nmo_engine_entity_world_matrix(host.engine, host.owner_id, matrix));
    ASSERT_FLOAT_EQ(0, matrix[12], 0.000001f);
    fixture_end(&host);
    fixture_end(&f);
    remove(path);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(engine_composition, loaded_shared_references_resolve_inside_their_module);
TEST_MAIN_END()
