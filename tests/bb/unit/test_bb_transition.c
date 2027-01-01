#include "bb_fixture.h"
#include "engine/motion/animation/animation.h"
#include "engine/kernel/object/module.h"
#include "engine/kernel/entity3d/transform.h"
#include "engine/motion/animation/animation_character.h"
#include "object/builtin/nmo_character_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "engine/nmo_engine_render.h"
#include "engine/kernel/lifecycle/scene.h"

#include <math.h>
#include <float.h>

#define COUNT(a) (sizeof(a)/sizeof((a)[0]))
#define POSITION 0x637c4301u

static nmo_object_id_t channel(engine_fixture_t *f, nmo_object_id_t entity, float length,
                              uint32_t type, const float *values, uint32_t floats)
{
    nmo_object_id_t id = fixture_create(f,NMO_CID_OBJECTANIMATION,"Channel");
    nmo_objectanimation_state_t *state = fixture_state(f,id);
    nmo_arena_t *arena = nmo_document_internal_arena(f->document);
    state->format = CKOBJANIM_FORMAT_CONTROLLERS;
    state->entity = nmo_ref_from_id(entity);
    state->has_length = 1; state->length = length;
    state->controllers = nmo_arena_alloc(arena,4*sizeof(*state->controllers),_Alignof(nmo_objanim_controller_t));
    float *keys = nmo_arena_alloc(arena,floats*sizeof(float),_Alignof(float));
    if (state->controllers == NULL || keys == NULL) return 0;
    memcpy(keys,values,floats*sizeof(float));
    state->controller_count = 1;
    state->controllers[0] = (nmo_objanim_controller_t){type,2,floats*sizeof(float),keys};
    return id;
}

static nmo_object_id_t curve(engine_fixture_t *f, nmo_object_id_t entity, float length, float start, float end)
{
    float keys[] = {0,start,0,0,length,end,0,0};
    return channel(f,entity,length,POSITION,keys,COUNT(keys));
}

static nmo_object_id_t group(engine_fixture_t *f, nmo_object_id_t character, nmo_object_id_t root,
                             const nmo_object_id_t *parts, size_t count, float length, float fps)
{
    nmo_object_id_t id = fixture_create(f,NMO_CID_KEYEDANIMATION,"Group");
    nmo_keyedanimation_state_t *state = fixture_state(f,id);
    state->base.has_data = state->base.has_length = state->base.has_character = state->base.has_root_entity = 1;
    state->base.length = length; state->base.frame_rate = fps;
    state->base.flags = CKANIMATION_LINKTOFRAMERATE|CKANIMATION_CANBEBREAK;
    state->base.character = nmo_ref_from_id(character); state->base.root_entity = nmo_ref_from_id(root);
    state->animation_count = (uint32_t)count;
    state->animation_ids = nmo_arena_alloc(nmo_document_internal_arena(f->document),count*sizeof(nmo_ref_t),_Alignof(nmo_ref_t));
    if (count != 0 && state->animation_ids == NULL) return 0;
    for (size_t i = 0; i < count; i++) state->animation_ids[i] = nmo_ref_from_id(parts[i]);
    return id;
}

TEST(engine_transition, generated_warps_and_their_channels_follow_dynamic_character_cleanup)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t actor = fixture_create(&f,NMO_CID_CHARACTER,"Actor");
    nmo_object_id_t root = fixture_create(&f,NMO_CID_BODYPART,"Root");
    ((nmo_character_state_t *)fixture_state(&f,actor))->root_body_part = nmo_ref_from_id(root);
    ((nmo_3dentity_state_t *)fixture_state(&f,root))->parent = nmo_ref_from_id(actor);
    nmo_object_id_t a = curve(&f,root,10,0,10), b = curve(&f,root,10,20,30);
    nmo_object_id_t from = group(&f,actor,root,&a,1,10,1000), to = group(&f,actor,root,&b,1,10,1000);
    nmo_object_id_t remove = fixture_block(&f,NMO_GUID(0x0cba3195,0x53440e4c),"Delete Dynamic Objects");
    fixture_link(&f,f.script_in,BLOCK_IN(&f,remove,0),0);
    fixture_commit(&f,NULL);
    eng_mark_dynamic(f.engine,actor);
    ASSERT_TRUE(eng_animation_set_current_step(f.engine,from,.5f));
    ASSERT_EQ(NMO_OK,eng_character_set_active_animation(f.engine,actor,from));
    ASSERT_EQ(NMO_OK,eng_character_set_next_animation_warp(f.engine,actor,to,CK_TRANSITION_WARPSTART,2));
    nmo_object_id_t warper = eng_character_warper(f.engine,actor);
    nmo_object_id_t generated = eng_keyed_animation_root(f.engine,warper);
    nmo_object_id_t kept = eng_create_related_object(f.engine,to,NMO_CID_OBJECTANIMATION);
    ASSERT_TRUE(warper != 0 && generated != 0 && kept != 0);
    ASSERT_EQ(NMO_OK,nmo_engine_start(f.engine,NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK,nmo_engine_step(f.engine,0));
    ASSERT_EQ(0,eng_character_active_animation(f.engine,actor));
    ASSERT_TRUE(eng_animation_state(f.engine,warper) == NULL);
    nmo_object_id_t *live = NULL;
    size_t count = eng_objects_of_class(f.engine,NMO_CID_OBJECTANIMATION,&live);
    bool found_kept = false;
    for (size_t i = 0; i < count; i++) {
        ASSERT_TRUE(live[i] != generated);
        if (live[i] == kept) found_kept = true;
    }
    nmo_free(f.engine->host_allocator, live);
    ASSERT_TRUE(found_kept);
    fixture_end(&f);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(engine_transition, generated_warps_and_their_channels_follow_dynamic_character_cleanup);
TEST_MAIN_END()
