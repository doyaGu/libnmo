#include "engine_fixture.h"
#include "engine/motion/animation/animation.h"
#include "engine/kernel/entity3d/transform.h"
#include "engine/motion/animation/animation_character.h"
#include "engine/engine_internal.h"
#include "object/builtin/nmo_character_schemas.h"
#include "object/builtin/nmo_curve_schemas.h"
#include "core/nmo_utils.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/nmo_object_edit.h"
#include "type/nmo_param_guids.h"
#include "format/nmo_chunk_api.h"

#include <float.h>
#include <math.h>

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

static float frame(nmo_engine_t *engine, nmo_object_id_t animation)
{
    float value = NAN;
    eng_animation_frame(engine, animation, &value);
    return value;
}

static float x(const nmo_engine_t *engine, nmo_object_id_t entity)
{
    float matrix[16];
    return nmo_engine_entity_world_matrix(engine, entity, matrix) ? matrix[12] : NAN;
}

static nmo_object_id_t clip(engine_fixture_t *f, const char *name, nmo_object_id_t character,
                            nmo_object_id_t body, float length, float start, float end)
{
    nmo_object_id_t channel = fixture_create(f, NMO_CID_OBJECTANIMATION, "Channel");
    nmo_objectanimation_state_t *part = fixture_state(f, channel);
    nmo_arena_t *arena = nmo_document_internal_arena(f->document);
    float *keys = nmo_arena_alloc(arena, 8*sizeof(float), _Alignof(float));
    nmo_objanim_controller_t *controller = nmo_arena_alloc(arena, sizeof(*controller), _Alignof(nmo_objanim_controller_t));
    nmo_ref_t *reference = nmo_arena_alloc(arena, sizeof(*reference), _Alignof(nmo_ref_t));
    if (part == NULL || keys == NULL || controller == NULL || reference == NULL) return 0;
    const float values[] = {0,start,0,0, length,end,0,0};
    memcpy(keys, values, sizeof(values));
    *controller = (nmo_objanim_controller_t){0x637c4301u,2,sizeof(values),keys};
    part->format = CKOBJANIM_FORMAT_CONTROLLERS;
    part->has_length = 1;
    part->length = length;
    part->entity = nmo_ref_from_id(body);
    part->controller_count = 1;
    part->controllers = controller;
    nmo_object_id_t id = fixture_create(f, NMO_CID_KEYEDANIMATION, name);
    nmo_keyedanimation_state_t *state = fixture_state(f, id);
    if (state == NULL) return 0;
    *reference = nmo_ref_from_id(channel);
    state->animation_count = 1;
    state->animation_ids = reference;
    state->base.has_character = character != 0;
    state->base.character = nmo_ref_from_id(character);
    state->base.has_root_entity = state->base.has_length = state->base.has_data = 1;
    state->base.root_entity = nmo_ref_from_id(body);
    state->base.length = length;
    state->base.flags = CKANIMATION_LINKTOFRAMERATE;
    state->base.frame_rate = 1000;
    return id;
}

static nmo_object_id_t character(engine_fixture_t *f, nmo_object_id_t *body)
{
    nmo_object_id_t id = fixture_create(f, NMO_CID_CHARACTER, "Character");
    *body = fixture_create(f, NMO_CID_BODYPART, "Body");
    nmo_character_state_t *state = fixture_state(f, id);
    nmo_bodypart_state_t *part = fixture_state(f, *body);
    if (state == NULL || part == NULL) return 0;
    state->root_body_part = nmo_ref_from_id(*body);
    ((nmo_3dentity_state_t *)part)->parent = nmo_ref_from_id(id);
    part->has_character = 1;
    part->character = nmo_ref_from_id(id);
    return id;
}

static void prepare(nmo_engine_t *engine, nmo_object_id_t animation)
{
    ASSERT_TRUE(eng_keyed_animation_center(engine, animation, 0));
    ASSERT_TRUE(eng_animation_set_frame(engine, animation, 0));
}

static nmo_object_id_t limb(engine_fixture_t *f, nmo_object_id_t actor)
{
    nmo_object_id_t id = fixture_create(f,NMO_CID_BODYPART,"Limb");
    nmo_bodypart_state_t *part = fixture_state(f,id);
    ((nmo_3dentity_state_t *)part)->parent = nmo_ref_from_id(actor);
    part->has_character = 1;
    part->character = nmo_ref_from_id(actor);
    return id;
}

TEST(engine_character, clocks_restore_saved_cursors_and_separate_cursor_updates_from_pose)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t id = clip(&f, "Clip", 0, f.owner_id, 10, 0,10);
    nmo_keyedanimation_state_t *state = fixture_state(&f, id);
    state->base.length = 20;
    state->base.has_current_step = 1;
    state->base.current_step = 0.25f;
    fixture_begin_edit(&f);
    fixture_commit_bare(&f, NULL);
    ASSERT_FLOAT_EQ(5, frame(f.engine, id), 0);
    ASSERT_FLOAT_EQ(0, x(f.engine, f.owner_id), 0);
    ASSERT_TRUE(eng_animation_set_frame(f.engine, id, 5));
    ASSERT_FLOAT_EQ(2.5f, x(f.engine, f.owner_id), 0);
    ASSERT_TRUE(eng_animation_set_current_step(f.engine, id, 0.75f));
    ASSERT_FLOAT_EQ(15, frame(f.engine, id), 0);
    ASSERT_FLOAT_EQ(2.5f, x(f.engine, f.owner_id), 0);
    nmo_object_id_t copy = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_copy_objects(f.engine, &id, 1, false, &copy));
    ASSERT_FLOAT_EQ(15, frame(f.engine, copy), 0);
    ASSERT_TRUE(eng_animation_set_frame(f.engine, copy, -4));
    ASSERT_FLOAT_EQ(0, frame(f.engine, copy), 0);
    ASSERT_FLOAT_EQ(15, frame(f.engine, id), 0);
    ASSERT_FLOAT_EQ(0.25f, state->base.current_step, 0);
    fixture_end(&f);
}

TEST(engine_character, linked_unlinked_paused_and_reverse_clocks_follow_native_frame_rules)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t id = fixture_create(&f, NMO_CID_ANIMATION, "Clock");
    nmo_animation_state_t *state = fixture_state(&f, id);
    state->has_length = 1;
    state->length = 10;
    state->flags = CKANIMATION_LINKTOFRAMERATE;
    fixture_begin_edit(&f);
    fixture_commit_bare(&f, NULL);
    state = fixture_engine_state(&f, id); /* the engine's copy */
    ASSERT_NOT_NULL(state);
    ASSERT_TRUE(eng_animation_set_frame(f.engine, id, 5));
    float next;
    state->frame_rate = 30;
    ASSERT_TRUE(eng_animation_next_frame(f.engine, id, 100, &next));
    ASSERT_FLOAT_EQ(8, next, 0);
    state->frame_rate = -1000;
    ASSERT_TRUE(eng_animation_set_current_step(f.engine,id,.8f));
    ASSERT_TRUE(eng_animation_next_frame(f.engine,id,8,&next));
    ASSERT_FLOAT_EQ(0,next,0);
    ASSERT_TRUE(eng_animation_set_frame(f.engine,id,5));
    state->frame_rate = -1000;
    ASSERT_TRUE(eng_animation_next_frame(f.engine, id, 2, &next));
    ASSERT_FLOAT_EQ(3, next, 0);
    state->frame_rate = 0;
    ASSERT_TRUE(eng_animation_next_frame(f.engine, id, 100, &next));
    ASSERT_FLOAT_EQ(5, next, 0);
    state->flags = 0;
    ASSERT_TRUE(eng_animation_next_frame(f.engine, id, 0, &next));
    ASSERT_FLOAT_EQ(6, next, 0);
    ASSERT_TRUE(eng_animation_set_frame(f.engine, id, -4));
    ASSERT_FLOAT_EQ(-4, frame(f.engine, id), 0); /* Plain animations do not clamp. */
    ASSERT_FALSE(eng_animation_next_frame(f.engine, id, NAN, &next));
    ASSERT_FALSE(eng_animation_set_frame(f.engine, id, INFINITY));
    fixture_end(&f);
}

TEST(engine_character, clocks_handle_zero_length_and_recover_a_cancellable_overflow)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t zero = clip(&f, "Zero", 0, f.owner_id, 0,7,7);
    nmo_object_id_t id = fixture_create(&f, NMO_CID_ANIMATION, "Wide Clock");
    nmo_animation_state_t *state = fixture_state(&f, id);
    state->has_length = 1;
    state->length = 2;
    state->flags = CKANIMATION_LINKTOFRAMERATE;
    state->frame_rate = -FLT_MAX;
    fixture_begin_edit(&f);
    fixture_commit_bare(&f, NULL);
    ASSERT_TRUE(eng_animation_set_frame(f.engine, zero, 3));
    ASSERT_FLOAT_EQ(0, frame(f.engine, zero), 0);
    ASSERT_FLOAT_EQ(7, x(f.engine, f.owner_id), 0);
    ASSERT_TRUE(eng_animation_set_current_step(f.engine, id, FLT_MAX));
    float next;
    ASSERT_TRUE(eng_animation_next_frame(f.engine, id, 1000, &next));
    ASSERT_FLOAT_EQ(FLT_MAX, next, 0);
    fixture_end(&f);
}

TEST(engine_character, primary_motion_accumulates_and_unbreakable_end_is_displayed_before_release)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t body, actor = character(&f, &body);
    nmo_object_id_t a = clip(&f, "A", actor, body, 10,0,10);
    fixture_begin_edit(&f);
    fixture_commit_bare(&f, NULL);
    prepare(f.engine, a);
    ASSERT_EQ(NMO_OK, eng_character_set_active_animation(f.engine, actor, a));
    ASSERT_EQ(NMO_OK, eng_character_process(f.engine, actor, 2));
    ASSERT_FLOAT_EQ(2, frame(f.engine,a), 0);
    ASSERT_FLOAT_EQ(2, x(f.engine,actor), 0);
    ASSERT_EQ(NMO_OK, eng_character_process(f.engine, actor, 3));
    ASSERT_FLOAT_EQ(5, x(f.engine,actor), 0);
    ASSERT_FLOAT_EQ(5, x(f.engine,body), 0);
    float local[16];
    ASSERT_TRUE(nmo_engine_entity_local_matrix(f.engine, body, local));
    ASSERT_FLOAT_EQ(0, local[12], 0);
    ASSERT_EQ(NMO_OK, eng_character_process(f.engine, actor, 8));
    ASSERT_EQ(a, eng_character_active_animation(f.engine,actor));
    ASSERT_FLOAT_EQ(10, frame(f.engine,a), 0);
    ASSERT_FLOAT_EQ(10, x(f.engine,actor), 0);
    ASSERT_EQ(NMO_OK, eng_character_process(f.engine, actor, 1));
    ASSERT_EQ(0u, eng_character_active_animation(f.engine,actor));
    ASSERT_FLOAT_EQ(10, x(f.engine,body), 0);
    ASSERT_EQ(0u, nmo_ref_runtime_id(&((const nmo_character_state_t *)fixture_state(&f,actor))->active_animation));
    fixture_end(&f);
}

TEST(engine_character, primary_handoff_carries_time_across_linked_and_mixed_clocks)
{
    for (int mixed = 0; mixed < 2; mixed++) {
        engine_fixture_t f;
        fixture_begin_document(&f);
        nmo_object_id_t body, actor = character(&f,&body);
        nmo_object_id_t a = clip(&f,"A",actor,body,10,0,10), b = clip(&f,"B",actor,body,20,0,mixed ? 20.0f : 40.0f);
        nmo_keyedanimation_state_t *sa = fixture_state(&f,a), *sb = fixture_state(&f,b);
        if (mixed) sa->base.flags = 0;
        else sb->base.frame_rate = 500;
        fixture_begin_edit(&f);
        fixture_commit_bare(&f,NULL);
        prepare(f.engine,a); prepare(f.engine,b);
        ASSERT_TRUE(eng_animation_set_frame(f.engine,a,mixed ? 9.5f : 8));
        ASSERT_TRUE(eng_keyed_animation_center(f.engine,a,mixed ? 9.5f : 8));
        ASSERT_EQ(NMO_OK,eng_character_set_active_animation(f.engine,actor,a));
        ASSERT_EQ(NMO_OK,eng_character_set_next_animation(f.engine,actor,b,CK_TRANSITION_TOSTART));
        ASSERT_EQ(NMO_OK,eng_character_process(f.engine,actor,mixed ? 4.0f : 5.0f));
        ASSERT_EQ(b,eng_character_active_animation(f.engine,actor));
        ASSERT_EQ(0u,eng_character_next_animation(f.engine,actor));
        ASSERT_FLOAT_EQ(mixed ? 2 : 1.5f,frame(f.engine,b),0.000001f);
        ASSERT_FLOAT_EQ(mixed ? 12 : 13,x(f.engine,actor),0.000001f);
        ASSERT_FLOAT_EQ(mixed ? 9.5f : 8,frame(f.engine,a),0);
        fixture_end(&f);
    }
}

TEST(engine_character, queued_self_is_consumed_once_and_reverse_playback_finishes_the_source_start)
{
    for (int reverse = 0; reverse < 2; reverse++) {
        engine_fixture_t f;
        fixture_begin_document(&f);
        nmo_object_id_t body, actor = character(&f,&body);
        nmo_object_id_t a = clip(&f,"A",actor,body,10,0,10), b = reverse ? clip(&f,"B",actor,body,20,0,20) : a;
        nmo_keyedanimation_state_t *state = fixture_state(&f,a);
        fixture_begin_edit(&f);
        fixture_commit_bare(&f,NULL);
        state = fixture_engine_state(&f, a); /* the engine's copy */
        ASSERT_NOT_NULL(state);
        prepare(f.engine,a);
        if (reverse) prepare(f.engine,b);
        ASSERT_EQ(NMO_OK,eng_character_set_active_animation(f.engine,actor,a));
        if (reverse) {
            ASSERT_EQ(NMO_OK,eng_character_process(f.engine,actor,2));
            state->base.frame_rate = -1000;
        } else {
            ASSERT_TRUE(eng_animation_set_frame(f.engine,a,8));
            ASSERT_TRUE(eng_keyed_animation_center(f.engine,a,8));
        }
        ASSERT_EQ(NMO_OK,eng_character_set_next_animation(f.engine,actor,b,CK_TRANSITION_TOSTART));
        ASSERT_EQ(NMO_OK,eng_character_process(f.engine,actor,reverse ? 5.0f : 25.0f));
        ASSERT_EQ(b,eng_character_active_animation(f.engine,actor));
        ASSERT_EQ(0u,eng_character_next_animation(f.engine,actor));
        ASSERT_FLOAT_EQ(reverse ? 3 : 10,frame(f.engine,b),0.000001f);
        ASSERT_FLOAT_EQ(reverse ? 3 : 20,x(f.engine,actor),0.000001f);
        fixture_end(&f);
    }
}

TEST(engine_character, queued_entry_promotes_without_advancing_and_immediate_switch_preserves_world_position)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t body, actor = character(&f,&body);
    nmo_object_id_t a = clip(&f,"A",actor,body,10,0,10), b = clip(&f,"B",actor,body,20,100,140);
    nmo_keyedanimation_state_t *state = fixture_state(&f,a);
    state->base.flags |= CKANIMATION_CANBEBREAK;
    fixture_begin_edit(&f);
    fixture_commit_bare(&f,NULL);
    ASSERT_EQ(NMO_OK,eng_character_set_next_animation(f.engine,actor,a,CK_TRANSITION_TOSTART));
    ASSERT_EQ(NMO_OK,eng_character_process(f.engine,actor,99));
    ASSERT_EQ(a,eng_character_active_animation(f.engine,actor));
    ASSERT_FLOAT_EQ(0,frame(f.engine,a),0);
    ASSERT_EQ(NMO_OK,eng_character_process(f.engine,actor,5));
    ASSERT_FLOAT_EQ(5,x(f.engine,actor),0);
    ASSERT_EQ(NMO_OK,eng_character_set_next_animation(f.engine,actor,b,CK_TRANSITION_FROMNOW));
    ASSERT_EQ(b,eng_character_active_animation(f.engine,actor));
    ASSERT_FLOAT_EQ(5,x(f.engine,body),0);
    ASSERT_EQ(NMO_OK,eng_character_process(f.engine,actor,2));
    ASSERT_FLOAT_EQ(9,x(f.engine,actor),0);
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,eng_character_set_next_animation(f.engine,actor,0,0));
    ASSERT_EQ(b,eng_character_active_animation(f.engine,actor)); /* B is unbreakable. */
    ASSERT_EQ(NMO_OK,eng_character_set_next_animation(f.engine,actor,a,CK_TRANSITION_WARPTOSTART));
    ASSERT_EQ(b,eng_character_active_animation(f.engine,actor));
    ASSERT_EQ(0,eng_character_next_animation(f.engine,actor)); /* Retry when B reaches its interruption boundary. */
    fixture_end(&f);
}

TEST(engine_character, terminal_yaw_is_transferred_after_motion_in_the_old_world_basis)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t body, actor = character(&f,&body);
    nmo_object_id_t a = clip(&f,"A",actor,body,10,0,10);
    nmo_keyedanimation_state_t *state = fixture_state(&f,a);
    state->base.flags |= CKANIMATION_CANBEBREAK | CKANIMATION_ALIGNORIENTATION;
    nmo_object_id_t channel = nmo_ref_runtime_id(&state->animation_ids[0]);
    nmo_objectanimation_state_t *part = fixture_state(&f,channel);
    float rotation[] = {0,0,0,0,1, 10,0,0.70710678f,0,0.70710678f};
    nmo_objanim_controller_t controllers[] = {*part->controllers,{0x49ed4002u,2,sizeof(rotation),rotation}};
    part->controllers = controllers; part->controller_count = COUNT(controllers);
    fixture_begin_edit(&f);
    fixture_commit_bare(&f,NULL);
    prepare(f.engine,a);
    ASSERT_EQ(NMO_OK,eng_character_set_active_animation(f.engine,actor,a));
    ASSERT_EQ(NMO_OK,eng_character_process(f.engine,actor,12));
    ASSERT_EQ(0u,eng_character_active_animation(f.engine,actor));
    ASSERT_FLOAT_EQ(10,x(f.engine,actor),0.00001f);
    float matrix[16];
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine,actor,matrix));
    ASSERT_FLOAT_EQ(0,matrix[14],0.00001f);
    ASSERT_FLOAT_EQ(0,matrix[0],0.00001f);
    ASSERT_FLOAT_EQ(1,matrix[2],0.00001f);
    ASSERT_FLOAT_EQ(-1,matrix[8],0.00001f);
    ASSERT_FLOAT_EQ(0,frame(f.engine,a),0); /* The completed source keeps its logical cursor. */
    fixture_end(&f);
}

static int deactivate_character(nmo_engine_block_t *block)
{
    nmo_object_id_t actor = *(nmo_object_id_t *)nmo_engine_block_user_data(block);
    nmo_engine_block_activate_input(block, 0, false);
    nmo_engine_activate_object(nmo_engine_block_engine(block), actor, false);
    return NMO_ENGINE_BR_OK;
}

TEST(engine_character, same_frame_deactivation_applies_after_listed_automatic_processing)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t body, actor = character(&f, &body);
    nmo_object_id_t animation = clip(&f, "Animation", actor, body, 10, 0, 10);
    nmo_character_state_t *state = fixture_state(&f, actor);
    state->base.entity_flags |= CK_3DENTITY_CHARACTERDOPROCESS;
    state->active_animation = nmo_ref_from_id(animation);
    nmo_beobject_state_t *owner = fixture_state(&f, f.owner_id);
    owner->priority = 10;
    f.script_id = fixture_add_script(&f, "Stop Actor", &f.script_in);
    fixture_begin_edit(&f);
    const nmo_guid_t guid = NMO_GUID(0x302561c4, 0x0d282980);
    nmo_object_id_t stop = fixture_block(&f, guid, "Stop");
    fixture_link(&f, f.script_in, BLOCK_IN(&f, stop, 0), 0);
    fixture_commit_bare(&f, NULL);
    const nmo_engine_block_desc_t desc = {
        .guid = guid, .name = "Stop", .function = deactivate_character, .user_data = &actor,
    };
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(f.engine, &desc));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 2));
    ASSERT_FALSE(nmo_engine_object_is_active(f.engine, actor));
    ASSERT_FLOAT_EQ(2, frame(f.engine, animation), 0);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 3));
    ASSERT_FLOAT_EQ(2, frame(f.engine, animation), 0);
    ASSERT_EQ(NMO_OK, nmo_engine_activate_object(f.engine, actor, true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1));
    ASSERT_FLOAT_EQ(3, frame(f.engine, animation), 0);
    fixture_end(&f);
}

TEST(engine_character, copied_characters_remap_the_live_primary_and_keep_independent_clocks)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t body, actor = character(&f,&body);
    nmo_object_id_t a = clip(&f,"A",actor,body,10,0,10);
    fixture_begin_edit(&f);
    fixture_commit_bare(&f,NULL);
    prepare(f.engine,a);
    ASSERT_EQ(NMO_OK,eng_character_set_active_animation(f.engine,actor,a));
    ASSERT_EQ(NMO_OK,eng_character_process(f.engine,actor,2));
    nmo_object_id_t originals[] = {actor,body,a}, copies[3] = {0};
    ASSERT_EQ(NMO_OK,nmo_engine_copy_objects(f.engine,originals,COUNT(originals),false,copies));
    ASSERT_EQ(copies[2],eng_character_active_animation(f.engine,copies[0]));
    ASSERT_FLOAT_EQ(2,frame(f.engine,copies[2]),0);
    ASSERT_EQ(NMO_OK,eng_character_process(f.engine,copies[0],3));
    ASSERT_FLOAT_EQ(5,x(f.engine,copies[0]),0);
    ASSERT_FLOAT_EQ(5,x(f.engine,copies[1]),0);
    ASSERT_FLOAT_EQ(2,frame(f.engine,a),0);
    ASSERT_FLOAT_EQ(2,x(f.engine,actor),0);
    ASSERT_FLOAT_EQ(2,x(f.engine,body),0);
    ASSERT_EQ(NMO_OK,eng_character_process(f.engine,actor,1));
    ASSERT_FLOAT_EQ(3,x(f.engine,actor),0);
    ASSERT_FLOAT_EQ(5,x(f.engine,copies[1]),0);
    fixture_end(&f);
}

TEST(engine_character, secondary_one_shots_hold_exact_endpoints_and_expire_without_a_forward_terminal_sample)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t root, actor = character(&f,&root), bone = limb(&f,actor);
    nmo_object_id_t a = clip(&f,"Secondary",actor,bone,10,0,10);
    fixture_begin_edit(&f);
    fixture_commit_bare(&f,NULL);
    ASSERT_EQ(NMO_OK,eng_character_play_secondary(f.engine,actor,a,3,CKSECONDARYANIMATION_ONESHOT,0));
    ASSERT_FLOAT_EQ(3,x(f.engine,bone),0);
    ASSERT_EQ(NMO_OK,eng_character_process(f.engine,actor,7));
    ASSERT_EQ(1,eng_character_secondary_count(f.engine,actor));
    ASSERT_FLOAT_EQ(10,x(f.engine,bone),0);
    ASSERT_EQ(NMO_OK,eng_character_process(f.engine,actor,1));
    ASSERT_EQ(0,eng_character_secondary_count(f.engine,actor));
    ASSERT_EQ(NMO_OK,eng_character_play_secondary(f.engine,actor,a,3,0,0));
    ASSERT_EQ(NMO_OK,eng_character_process(f.engine,actor,100));
    ASSERT_EQ(0,eng_character_secondary_count(f.engine,actor));
    ASSERT_FLOAT_EQ(3,frame(f.engine,a),0);
    ASSERT_FLOAT_EQ(3,x(f.engine,bone),0);
    fixture_end(&f);
}

TEST(engine_character, secondary_loops_consume_large_overruns_and_finite_counts_hold_the_terminal_pose)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t root, actor = character(&f,&root), bone = limb(&f,actor);
    nmo_object_id_t a = clip(&f,"Loop",actor,bone,10,0,10);
    fixture_begin_edit(&f);
    fixture_commit_bare(&f,NULL);
    ASSERT_EQ(NMO_OK,eng_character_play_secondary(f.engine,actor,a,0,CKSECONDARYANIMATION_LOOP,0));
    ASSERT_EQ(NMO_OK,eng_character_process(f.engine,actor,30));
    ASSERT_FLOAT_EQ(10,frame(f.engine,a),0);
    ASSERT_EQ(NMO_OK,eng_character_process(f.engine,actor,2));
    ASSERT_FLOAT_EQ(2,frame(f.engine,a),1e-6f);
    eng_character_flush_secondary(f.engine,actor);
    ASSERT_EQ(NMO_OK,eng_character_play_secondary(f.engine,actor,a,0,CKSECONDARYANIMATION_LOOPNTIMES|CKSECONDARYANIMATION_LASTFRAME,3));
    ASSERT_EQ(NMO_OK,eng_character_process(f.engine,actor,20));
    ASSERT_FLOAT_EQ(10,frame(f.engine,a),0);
    ASSERT_EQ(NMO_OK,eng_character_process(f.engine,actor,9));
    ASSERT_FLOAT_EQ(9,frame(f.engine,a),1e-6f);
    ASSERT_EQ(NMO_OK,eng_character_process(f.engine,actor,2));
    ASSERT_FLOAT_EQ(10,frame(f.engine,a),0);
    ASSERT_EQ(1,eng_character_secondary_count(f.engine,actor));
    ASSERT_EQ(NMO_OK,eng_character_process(f.engine,actor,FLT_MAX));
    ASSERT_FLOAT_EQ(10,frame(f.engine,a),0);
    eng_character_flush_secondary(f.engine,actor);
    ASSERT_EQ(NMO_OK,eng_character_play_secondary(f.engine,actor,a,2,CKSECONDARYANIMATION_LOOPNTIMES,UINT32_MAX));
    ASSERT_EQ(NMO_OK,eng_character_process(f.engine,actor,FLT_MAX));
    ASSERT_EQ(0,eng_character_secondary_count(f.engine,actor));
    ASSERT_FLOAT_EQ(2,x(f.engine,bone),1e-6f);
    fixture_end(&f);
}

TEST(engine_character, secondary_reverse_unlinked_and_zero_length_playback_keep_strict_boundaries)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t root, actor = character(&f,&root), bone = limb(&f,actor);
    nmo_object_id_t reverse = clip(&f,"Reverse",actor,bone,10,0,10);
    nmo_object_id_t unlinked = clip(&f,"Unlinked",actor,bone,2,20,22);
    nmo_object_id_t zero = clip(&f,"Zero",actor,bone,0,30,30);
    ((nmo_keyedanimation_state_t *)fixture_state(&f,reverse))->base.frame_rate = -1000;
    ((nmo_keyedanimation_state_t *)fixture_state(&f,unlinked))->base.flags = 0;
    fixture_begin_edit(&f);
    fixture_commit_bare(&f,NULL);
    ASSERT_EQ(NMO_OK,eng_character_play_secondary(f.engine,actor,reverse,2,CKSECONDARYANIMATION_LOOP,0));
    ASSERT_EQ(NMO_OK,eng_character_process(f.engine,actor,22));
    ASSERT_FLOAT_EQ(0,frame(f.engine,reverse),0);
    ASSERT_EQ(NMO_OK,eng_character_process(f.engine,actor,1));
    ASSERT_FLOAT_EQ(9,frame(f.engine,reverse),1e-6f);
    ASSERT_EQ(NMO_OK,eng_character_stop_secondary(f.engine,actor,reverse));
    ASSERT_EQ(NMO_OK,eng_character_play_secondary(f.engine,actor,reverse,2,CKSECONDARYANIMATION_ONESHOT,0));
    ASSERT_EQ(NMO_OK,eng_character_process(f.engine,actor,3));
    ASSERT_EQ(0,eng_character_secondary_count(f.engine,actor));
    ASSERT_FLOAT_EQ(0,x(f.engine,bone),0);
    ASSERT_EQ(NMO_OK,eng_character_play_secondary(f.engine,actor,unlinked,0,0,0));
    ASSERT_EQ(NMO_OK,eng_character_process(f.engine,actor,0));
    ASSERT_FLOAT_EQ(1,frame(f.engine,unlinked),0);
    ASSERT_EQ(NMO_OK,eng_character_process(f.engine,actor,0));
    ASSERT_FLOAT_EQ(2,frame(f.engine,unlinked),0);
    ASSERT_EQ(1,eng_character_secondary_count(f.engine,actor));
    ASSERT_EQ(NMO_OK,eng_character_process(f.engine,actor,0));
    ASSERT_EQ(0,eng_character_secondary_count(f.engine,actor));
    ASSERT_EQ(NMO_OK,eng_character_play_secondary(f.engine,actor,zero,0,CKSECONDARYANIMATION_LOOPNTIMES,2));
    ASSERT_EQ(NMO_OK,eng_character_process(f.engine,actor,1));
    ASSERT_EQ(1,eng_character_secondary_count(f.engine,actor));
    ASSERT_EQ(NMO_OK,eng_character_process(f.engine,actor,1));
    ASSERT_EQ(0,eng_character_secondary_count(f.engine,actor));
    fixture_end(&f);
}

TEST(engine_character, secondary_bones_exclude_other_clips_and_release_only_their_own_gates)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t root, actor = character(&f,&root), bone = limb(&f,actor);
    nmo_object_id_t a = clip(&f,"Older",actor,bone,10,10,20);
    nmo_object_id_t b = clip(&f,"Newer",actor,bone,10,20,30);
    nmo_object_id_t other = clip(&f,"Other",actor,bone,10,100,110);
    const nmo_keyedanimation_state_t *state = fixture_state(&f,other);
    nmo_object_id_t channel = nmo_ref_runtime_id(&state->animation_ids[0]);
    fixture_begin_edit(&f);
    fixture_commit_bare(&f,NULL);
    ASSERT_EQ(NMO_OK,eng_character_play_secondary(f.engine,actor,a,1,CKSECONDARYANIMATION_LOOP,0));
    ASSERT_FLOAT_EQ(11,x(f.engine,bone),1e-6f);
    ASSERT_TRUE(eng_animation_set_frame(f.engine,other,5));
    ASSERT_TRUE(eng_object_animation_set_step(f.engine,channel,1));
    ASSERT_FLOAT_EQ(11,x(f.engine,bone),1e-6f);
    ASSERT_EQ(NMO_OK,eng_character_play_secondary(f.engine,actor,b,2,CKSECONDARYANIMATION_LOOP,0));
    /* The older gate blocks B's entry pose; B owns the next processed pose. */
    ASSERT_FLOAT_EQ(11,x(f.engine,bone),1e-6f);
    ASSERT_EQ(NMO_OK,eng_character_stop_secondary(f.engine,actor,a));
    ASSERT_TRUE(eng_animation_set_frame(f.engine,other,5));
    ASSERT_FLOAT_EQ(11,x(f.engine,bone),1e-6f);
    ASSERT_EQ(NMO_OK,eng_character_process(f.engine,actor,1));
    ASSERT_FLOAT_EQ(23,x(f.engine,bone),1e-6f);
    ASSERT_EQ(NMO_OK,eng_character_play_secondary(f.engine,actor,b,9,0,0));
    ASSERT_FLOAT_EQ(3,frame(f.engine,b),1e-6f);
    ASSERT_EQ(1,eng_character_secondary_count(f.engine,actor));
    eng_character_flush_secondary(f.engine,actor);
    ASSERT_TRUE(eng_object_animation_set_step(f.engine,channel,1));
    ASSERT_FLOAT_EQ(110,x(f.engine,bone),0);
    fixture_end(&f);
}

TEST(engine_character, secondary_removal_processes_shifted_entries_and_releases_deleted_channels)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t root, actor = character(&f,&root), bone = limb(&f,actor);
    nmo_object_id_t a = clip(&f,"Short",actor,bone,1,0,1);
    nmo_object_id_t b = clip(&f,"Long",actor,bone,10,10,20);
    nmo_object_id_t other = clip(&f,"Other",actor,bone,10,100,110);
    const nmo_keyedanimation_state_t *state = fixture_state(&f,b);
    nmo_object_id_t channel = nmo_ref_runtime_id(&state->animation_ids[0]);
    fixture_begin_edit(&f);
    fixture_commit_bare(&f,NULL);
    ASSERT_EQ(NMO_OK,eng_character_play_secondary(f.engine,actor,a,0,0,0));
    ASSERT_EQ(NMO_OK,eng_character_play_secondary(f.engine,actor,b,0,CKSECONDARYANIMATION_LOOP,0));
    ASSERT_EQ(NMO_OK,eng_character_process(f.engine,actor,2));
    ASSERT_EQ(1,eng_character_secondary_count(f.engine,actor));
    ASSERT_EQ(b,eng_character_secondary_animation(f.engine,actor,0));
    ASSERT_EQ(0,eng_character_secondary_animation(f.engine,actor,1));
    ASSERT_FLOAT_EQ(12,x(f.engine,bone),1e-6f);
    nmo_engine_destroy_object(f.engine,channel);
    ASSERT_EQ(NMO_OK,eng_character_stop_secondary(f.engine,actor,b));
    ASSERT_TRUE(eng_animation_set_frame(f.engine,other,5));
    ASSERT_FLOAT_EQ(105,x(f.engine,bone),0);
    ASSERT_EQ(NMO_OK,eng_character_play_secondary(f.engine,actor,a,0,CKSECONDARYANIMATION_LOOP,0));
    nmo_engine_destroy_object(f.engine,a);
    ASSERT_EQ(NMO_OK,eng_character_process(f.engine,actor,2));
    ASSERT_EQ(0,eng_character_secondary_count(f.engine,actor));
    ASSERT_TRUE(eng_animation_set_frame(f.engine,other,10));
    ASSERT_FLOAT_EQ(110,x(f.engine,bone),0);
    fixture_end(&f);
}

TEST(engine_character, secondary_presets_and_invalid_requests_preserve_existing_playback)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t root, actor = character(&f,&root), bone = limb(&f,actor);
    nmo_object_id_t foreign_root, foreign = character(&f,&foreign_root);
    nmo_object_id_t a = clip(&f,"Preset",actor,bone,10,0,10);
    nmo_object_id_t b = clip(&f,"Warp",actor,bone,10,20,30);
    ((nmo_keyedanimation_state_t *)fixture_state(&f,a))->base.flags |= CKSECONDARYANIMATION_LASTFRAME<<16;
    fixture_begin_edit(&f);
    fixture_commit_bare(&f,NULL);
    ASSERT_EQ(NMO_OK,eng_character_play_secondary(f.engine,actor,a,4,CKSECONDARYANIMATION_FROMANIMATION,0));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,eng_character_play_secondary_warp(f.engine,actor,b,8,CKSECONDARYANIMATION_DOWARP,NAN,0));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,eng_character_play_secondary(f.engine,foreign,a,0,0,0));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,eng_character_stop_secondary(f.engine,foreign,a));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,eng_character_play_secondary(f.engine,actor,b,NAN,0,0));
    ASSERT_FLOAT_EQ(4,x(f.engine,bone),0);
    ASSERT_FLOAT_EQ(0,frame(f.engine,b),0);
    ASSERT_EQ(1,eng_character_secondary_count(f.engine,actor));
    ASSERT_EQ(NMO_OK,eng_character_process(f.engine,actor,100));
    ASSERT_FLOAT_EQ(10,x(f.engine,bone),0);
    ASSERT_EQ(1,eng_character_secondary_count(f.engine,actor));
    fixture_end(&f);
}

TEST(engine_character, secondary_gates_are_copied_and_remapped_without_copying_playback_slots)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t root, actor = character(&f,&root), bone = limb(&f,actor);
    nmo_object_id_t a = clip(&f,"Secondary",actor,bone,10,0,10);
    nmo_object_id_t other = clip(&f,"Other",actor,bone,10,100,110);
    fixture_begin_edit(&f);
    fixture_commit_bare(&f,NULL);
    ASSERT_EQ(NMO_OK,eng_character_play_secondary(f.engine,actor,a,2,CKSECONDARYANIMATION_LOOP,0));
    nmo_object_id_t originals[] = {actor,bone,a,other}, copies[COUNT(originals)] = {0};
    ASSERT_EQ(NMO_OK,nmo_engine_copy_objects(f.engine,originals,COUNT(originals),false,copies));
    ASSERT_EQ(0,eng_character_secondary_count(f.engine,copies[0]));
    ASSERT_TRUE(eng_animation_set_frame(f.engine,copies[3],5));
    ASSERT_FLOAT_EQ(2,x(f.engine,copies[1]),1e-6f);
    ASSERT_EQ(NMO_OK,eng_character_stop_secondary(f.engine,actor,a));
    ASSERT_TRUE(eng_animation_set_frame(f.engine,other,5));
    ASSERT_FLOAT_EQ(105,x(f.engine,bone),0);
    ASSERT_TRUE(eng_animation_set_frame(f.engine,copies[3],5));
    ASSERT_FLOAT_EQ(2,x(f.engine,copies[1]),1e-6f);
    nmo_engine_destroy_object(f.engine,copies[2]);
    ASSERT_TRUE(eng_animation_set_frame(f.engine,copies[3],5));
    ASSERT_FLOAT_EQ(105,x(f.engine,copies[1]),0);
    fixture_end(&f);
}

TEST(engine_character, linear_body_rotation_matches_native_float_samples)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t body, actor = character(&f,&body);
    nmo_object_id_t animation = clip(&f,"Rotation",actor,body,10,0,0);
    nmo_keyedanimation_state_t *keyed = fixture_state(&f,animation);
    nmo_object_id_t channel = nmo_ref_runtime_id(&keyed->animation_ids[0]);
    nmo_objectanimation_state_t *part = fixture_state(&f,channel);
    float rotation[] = {0,0,0,0,1, 10,0,0.70710678f,0,0.70710678f};
    nmo_objanim_controller_t controllers[] = {*part->controllers,{0x49ed4002u,2,sizeof(rotation),rotation}};
    part->controllers = controllers;
    part->controller_count = COUNT(controllers);
    fixture_begin_edit(&f);
    fixture_commit_bare(&f,NULL);
    const struct { float frame,y,w; } samples[] = {
        {0.125f,0x1.41b1a4p-7f,0x1.fff9aep-1f},
        {3.125f,0x1.f19f98p-3f,0x1.f0a7fp-1f},
        {5.0f,0x1.87de2ap-2f,0x1.d906bcp-1f},
        {6.5f,0x1.f4592p-2f,0x1.beb7ccp-1f},
        {9.875f,0x1.66778cp-1f,0x1.6d9352p-1f},
    };
    for (size_t i = 0; i < COUNT(samples); ++i) {
        eng_animation_pose_t pose = eng_animation_sample_pose(f.engine,channel,samples[i].frame);
        ASSERT_TRUE(pose.present & ENG_ANIM_ROTATION);
        ASSERT_EQ(0,memcmp(&samples[i].y,&pose.rotation.y,sizeof(float)));
        ASSERT_EQ(0,memcmp(&samples[i].w,&pose.rotation.w,sizeof(float)));
    }
    fixture_end(&f);
}

TEST(engine_character, tcb_body_pose_matches_native_float_samples)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t body, actor = character(&f,&body);
    nmo_object_id_t animation = clip(&f,"TCB",actor,body,10,0,0);
    nmo_keyedanimation_state_t *keyed = fixture_state(&f,animation);
    nmo_object_id_t channel = nmo_ref_runtime_id(&keyed->animation_ids[0]);
    nmo_objectanimation_state_t *part = fixture_state(&f,channel);
    float position[][9] = {
        {0,123.125f,-0.125f,8.625f, 0.15f,0,0,0,0.65f},
        {2.75f,-17.25f,2.5f,0.125f, -0.2f,0.35f,-0.28f,0.75f,0.29f},
        {10,0.75f,1.125f,-16.25f, 0.81f,0,0,0.4f,0},
    };
    float rotation[][10] = {
        {0,0,0,0,1, 0.15f,0,0,0,0.65f},
        {2.75f,-0.5f,-0.5f,-0.5f,-0.5f, -0.2f,0.35f,-0.28f,0.75f,0.29f},
        {10,0,0.70710678f,0,0.70710678f, 0.81f,0,0,0.4f,0},
    };
    nmo_objanim_controller_t controllers[] = {
        {0x347e4a01u,COUNT(position),sizeof(position),position},
        {0x45b52a02u,COUNT(rotation),sizeof(rotation),rotation},
    };
    part->controllers = controllers;
    part->controller_count = COUNT(controllers);
    fixture_begin_edit(&f);
    fixture_commit_bare(&f,NULL);
    /* NeMo2 character_tcb_samples, including the interior key with opposite sign. */
    const struct { float frame, position[3], rotation[4]; } samples[] = {
        {0x1p-3f,{0x1.e96bap+6f,-0x1.bf1ebap-4f,0x1.1348e4p+3f},
         {0x1.241fa6p-9f,0x1.26206p-9f,0x1.241fa6p-9f,0x1.fffa6cp-1f}},
        {0x1.4p+0f,{0x1.5340c2p+5f,0x1.83343ap+0f,0x1.79112cp+2f},
         {-0x1.7e64p-4f,0x1.260b72p-9f,-0x1.7e64p-4f,0x1.fb8448p-1f}},
        {0x1.4p+1f,{-0x1.0f8c06p+4f,0x1.40cd36p+1f,0x1.56bf92p-2f},
         {0x1.01e7e8p-1f,0x1.facfc6p-2f,0x1.01e7e8p-1f,0x1.fd8114p-2f}},
        {0x1.6p+1f,{-0x1.14p+4f,0x1.4p+1f,0x1p-3f},
         {0x1p-1f,0x1p-1f,0x1p-1f,0x1p-1f}},
        {0x1.9p+1f,{-0x1.1e6ce8p+4f,0x1.40f262p+1f,0x1.48f92cp-8f},
         {-0x1.ffc126p-2f,-0x1.01bf1cp-1f,-0x1.ffc126p-2f,-0x1.fcfa1ep-2f}},
        {0x1.a8p+2f,{-0x1.eee33cp+3f,0x1.ca033ap+0f,-0x1.652fa8p+3f},
         {-0x1.9e4308p-3f,-0x1.786c4ap-1f,-0x1.9e4306p-3f,-0x1.3aa3cp-1f}},
        {0x1.3cp+3f,{0x1.7ee458p-1f,0x1.201062p+0f,-0x1.03f21ap+4f},
         {-0x1.f9c2d6p-15f,-0x1.6a09eep-1f,-0x1.f9c2d6p-15f,-0x1.6a09ep-1f}},
    };
    size_t mismatches = 0;
    for (size_t i = 0; i < COUNT(samples); ++i) {
        eng_animation_pose_t pose = eng_animation_sample_pose(f.engine,channel,samples[i].frame);
        ASSERT_EQ(ENG_ANIM_POSITION | ENG_ANIM_ROTATION,pose.present);
        const float actual[] = {pose.position.x,pose.position.y,pose.position.z,
                                pose.rotation.x,pose.rotation.y,pose.rotation.z,pose.rotation.w};
        const float *expected = samples[i].position;
        for (size_t j = 0; j < COUNT(actual); ++j) {
            if (j == 3) expected = samples[i].rotation;
            if (memcmp(expected,&actual[j],sizeof(float)) != 0) {
                fprintf(stderr,"TCB frame %a component %zu: expected %a, got %a\n",
                        (double)samples[i].frame,j,(double)*expected,(double)actual[j]);
                ++mismatches;
            }
            ++expected;
        }
    }
    fixture_end(&f);
    ASSERT_EQ(0u,mismatches);
}

TEST(engine_character, runtime_playback_settings_drive_clocks_interrupts_and_copies_without_editing_sources)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t body, actor = character(&f,&body);
    nmo_object_id_t a = clip(&f,"A",actor,body,10,0,10), b = clip(&f,"B",actor,body,10,100,110);
    fixture_begin_edit(&f); fixture_commit_bare(&f,NULL);
    ASSERT_TRUE(eng_animation_set_playback(f.engine,a,CKANIMATION_LINKTOFRAMERATE | CKANIMATION_CANBEBREAK,
        CKANIMATION_LINKTOFRAMERATE,500));
    ASSERT_EQ(NMO_OK,eng_character_set_active_animation(f.engine,actor,a));
    ASSERT_EQ(NMO_OK,eng_character_process(f.engine,actor,4));
    ASSERT_FLOAT_EQ(2,frame(f.engine,a),0);
    ASSERT_EQ(NMO_OK,eng_character_set_next_animation(f.engine,actor,b,CK_TRANSITION_FROMNOW));
    ASSERT_EQ(a,eng_character_active_animation(f.engine,actor));
    ASSERT_EQ(b,eng_character_next_animation(f.engine,actor));
    ASSERT_TRUE(eng_animation_set_playback(f.engine,a,CKANIMATION_CANBEBREAK,CKANIMATION_CANBEBREAK,500));
    ASSERT_EQ(NMO_OK,eng_character_set_next_animation(f.engine,actor,b,CK_TRANSITION_FROMNOW));
    ASSERT_EQ(b,eng_character_active_animation(f.engine,actor));
    const nmo_animation_state_t *saved = (const nmo_animation_state_t *)fixture_file_state(f.engine,a); /* the file's */
    ASSERT_FLOAT_EQ(1000,saved->frame_rate,0);
    ASSERT_EQ(0u,saved->flags & CKANIMATION_CANBEBREAK);
    nmo_object_id_t copy = 0;
    ASSERT_EQ(NMO_OK,nmo_engine_copy_objects(f.engine,&a,1,false,&copy));
    ASSERT_FLOAT_EQ(500,eng_animation_playback_state(f.engine,copy)->frame_rate,0);
    ASSERT_TRUE(eng_animation_set_playback(f.engine,copy,CKANIMATION_LINKTOFRAMERATE,0,30));
    float next = 0;
    ASSERT_TRUE(eng_animation_next_frame(f.engine,copy,4000,&next));
    ASSERT_FLOAT_EQ(3,next,0);
    ASSERT_FLOAT_EQ(500,eng_animation_playback_state(f.engine,a)->frame_rate,0);
    ASSERT_FALSE(eng_animation_set_playback(f.engine,a,0,0,NAN));
    fixture_end(&f);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(engine_character, clocks_restore_saved_cursors_and_separate_cursor_updates_from_pose);
REGISTER_TEST(engine_character, linked_unlinked_paused_and_reverse_clocks_follow_native_frame_rules);
REGISTER_TEST(engine_character, clocks_handle_zero_length_and_recover_a_cancellable_overflow);
REGISTER_TEST(engine_character, primary_motion_accumulates_and_unbreakable_end_is_displayed_before_release);
REGISTER_TEST(engine_character, primary_handoff_carries_time_across_linked_and_mixed_clocks);
REGISTER_TEST(engine_character, queued_self_is_consumed_once_and_reverse_playback_finishes_the_source_start);
REGISTER_TEST(engine_character, queued_entry_promotes_without_advancing_and_immediate_switch_preserves_world_position);
REGISTER_TEST(engine_character, terminal_yaw_is_transferred_after_motion_in_the_old_world_basis);
REGISTER_TEST(engine_character, same_frame_deactivation_applies_after_listed_automatic_processing);
REGISTER_TEST(engine_character, copied_characters_remap_the_live_primary_and_keep_independent_clocks);
REGISTER_TEST(engine_character, secondary_one_shots_hold_exact_endpoints_and_expire_without_a_forward_terminal_sample);
REGISTER_TEST(engine_character, secondary_loops_consume_large_overruns_and_finite_counts_hold_the_terminal_pose);
REGISTER_TEST(engine_character, secondary_reverse_unlinked_and_zero_length_playback_keep_strict_boundaries);
REGISTER_TEST(engine_character, secondary_bones_exclude_other_clips_and_release_only_their_own_gates);
REGISTER_TEST(engine_character, secondary_removal_processes_shifted_entries_and_releases_deleted_channels);
REGISTER_TEST(engine_character, secondary_presets_and_invalid_requests_preserve_existing_playback);
REGISTER_TEST(engine_character, secondary_gates_are_copied_and_remapped_without_copying_playback_slots);
REGISTER_TEST(engine_character, linear_body_rotation_matches_native_float_samples);
REGISTER_TEST(engine_character, tcb_body_pose_matches_native_float_samples);
REGISTER_TEST(engine_character, runtime_playback_settings_drive_clocks_interrupts_and_copies_without_editing_sources);
TEST_MAIN_END()
