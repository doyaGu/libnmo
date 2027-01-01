#include "engine_fixture.h"
#include "engine/engine_internal.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_character_schemas.h"
#include "object/builtin/nmo_parameterin_schemas.h"
#include "object/builtin/nmo_parameteroperation_schemas.h"
#include "type/nmo_operations.h"

#include <math.h>
#include <stdio.h>

#define COUNT(a) (sizeof(a)/sizeof((a)[0]))

#ifdef NMO_HAS_CHECKPOINTS
static nmo_object_id_t channel(engine_fixture_t *f, const char *name, nmo_object_id_t entity)
{
    nmo_object_id_t id = fixture_create(f,NMO_CID_OBJECTANIMATION,name);
    nmo_objectanimation_state_t *state = fixture_state(f,id);
    nmo_arena_t *arena = nmo_document_internal_arena(f->document);
    const float values[] = {0,0,0,0, 8,8,16,24};
    float *keys = nmo_arena_alloc(arena,sizeof(values),_Alignof(float));
    if (state == NULL || keys == NULL) return 0;
    memcpy(keys,values,sizeof(values));
    state->format = CKOBJANIM_FORMAT_CONTROLLERS; state->has_length = 1; state->length = 8;
    state->entity = nmo_ref_from_id(entity);
    state->controllers = nmo_arena_alloc(arena,sizeof(*state->controllers),_Alignof(nmo_objanim_controller_t));
    if (state->controllers == NULL) return 0;
    state->controller_count = 1;
    *state->controllers = (nmo_objanim_controller_t){0x637c4301u,2,sizeof(values),keys};
    return id;
}

static nmo_object_id_t actor(engine_fixture_t *f, const char *name, nmo_object_id_t *body)
{
    nmo_object_id_t id = fixture_create(f,NMO_CID_CHARACTER,name);
    *body = fixture_create(f,NMO_CID_BODYPART,"Body");
    nmo_character_state_t *state = fixture_state(f,id);
    nmo_bodypart_state_t *part = fixture_state(f,*body);
    if (state == NULL || part == NULL) return 0;
    state->base.has_entityndata_chunk = ((nmo_3dentity_state_t *)part)->has_entityndata_chunk = 1;
    state->root_body_part = nmo_ref_from_id(*body); state->base.world_matrix[12] = 40;
    ((nmo_3dentity_state_t *)part)->parent = nmo_ref_from_id(id);
    ((nmo_3dentity_state_t *)part)->world_matrix[12] = 42;
    part->has_character = 1; part->character = nmo_ref_from_id(id);
    return id;
}

static nmo_object_id_t group(engine_fixture_t *f, const nmo_object_id_t *channels, size_t count)
{
    nmo_object_id_t id = fixture_create(f,NMO_CID_KEYEDANIMATION,"Keyed Animation");
    nmo_keyedanimation_state_t *state = fixture_state(f,id);
    if (state == NULL) return 0;
    state->animation_ids = nmo_arena_alloc(nmo_document_internal_arena(f->document),count*sizeof(nmo_ref_t),_Alignof(nmo_ref_t));
    if (state->animation_ids == NULL) return 0;
    for (size_t i = 0; i < count; i++) state->animation_ids[i] = nmo_ref_from_id(channels[i]);
    state->animation_count = (uint32_t)count;
    state->base.has_length = state->base.has_current_step = 1; state->base.length = 8; state->base.current_step = .125f;
    return id;
}

TEST(engine_animation_step, checkpoints_restore_character_playback_bindings_and_shared_keys)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    f.region_capacity = 4u * 1024u * 1024u;
    nmo_object_id_t first_body, second_body;
    nmo_object_id_t first = actor(&f, "First", &first_body);
    nmo_object_id_t second = actor(&f, "Second", &second_body);
    nmo_object_id_t source = channel(&f, "Source", first_body);
    nmo_object_id_t part = channel(&f, "Shared channel", first_body);
    nmo_object_id_t keyed = group(&f, &part, 1);
    nmo_object_id_t chain = fixture_create(&f, NMO_CID_KINEMATICCHAIN, "Chain");
    nmo_object_id_t extra[32];
    for (size_t i = 0; i < COUNT(extra); i++)
        extra[i] = fixture_create(&f, NMO_CID_ANIMATION, "Extra");
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit_nop(&f, NULL);
    nmo_engine_t *engine = f.engine;
    ASSERT_EQ(NMO_OK, nmo_engine_start(engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, eng_character_add_animation(engine, first, keyed));
    ASSERT_TRUE(eng_object_animation_share(engine, part, source));
    ASSERT_TRUE(eng_object_animation_set_entity(engine, part, first_body));
    ASSERT_TRUE(eng_kinematic_set_effectors(engine, chain, first_body, second_body));
    ASSERT_TRUE(eng_animation_set_playback(engine, keyed, CKANIMATION_LINKTOFRAMERATE, CKANIMATION_LINKTOFRAMERATE, 8));
    ASSERT_TRUE(eng_animation_set_merge_factor(engine, keyed, .25f));
    ASSERT_TRUE(eng_animation_set_frame(engine, keyed, 2));
    nmo_region_image_t *root = nmo_region_image_create(engine->runtime_region);
    ASSERT_NOT_NULL(root);

    ASSERT_EQ(NMO_OK, eng_character_add_animation(engine, second, keyed));
    ASSERT_TRUE(eng_object_animation_share(engine, part, 0));
    ASSERT_TRUE(eng_object_animation_set_entity(engine, part, second_body));
    ASSERT_TRUE(eng_kinematic_set_effectors(engine, chain, second_body, first_body));
    ASSERT_TRUE(eng_animation_set_playback(engine, keyed, 0, 0, 16));
    ASSERT_TRUE(eng_animation_set_merge_factor(engine, keyed, .75f));
    ASSERT_TRUE(eng_animation_set_frame(engine, keyed, 4));
    nmo_region_image_t *branch = nmo_region_image_create(engine->runtime_region);
    ASSERT_NOT_NULL(branch);

    for (unsigned pass = 0; pass < 4; pass++) {
        bool child = (pass % 2) != 0;
        ASSERT_EQ(NMO_OK, nmo_memory_region_restore(engine->runtime_region, child ? branch : root));
        float next_frame = 0;
        ASSERT_TRUE(eng_animation_next_frame(engine, keyed, 125, &next_frame));
        ASSERT_FLOAT_EQ(child ? 6 : 3, next_frame, 0);
        ASSERT_EQ(child ? second : first, eng_animation_character(engine, keyed));
        ASSERT_EQ(keyed, eng_character_animation(engine, child ? second : first, 0));
        ASSERT_EQ(0u, eng_character_animation_count(engine, child ? first : second));
        ASSERT_EQ(child ? second_body : first_body, eng_object_animation_entity(engine, part));
        ASSERT_FLOAT_EQ(child ? .75f : .25f, eng_animation_merge_factor(engine, part), 0);
        ASSERT_TRUE((eng_animation_shared_keys(engine, part) == eng_animation_shared_keys(engine, source)) == !child);
        nmo_object_id_t start, end;
        ASSERT_TRUE(eng_kinematic_effectors(engine, chain, &start, &end));
        ASSERT_EQ(child ? second_body : first_body, start);
        ASSERT_EQ(child ? first_body : second_body, end);
        for (size_t i = 0; i < COUNT(extra); i++) {
            ASSERT_TRUE(eng_animation_set_current_step(engine, extra[i], .5f));
            ASSERT_EQ(NMO_OK, eng_character_add_animation(engine, first, extra[i]));
        }
        ASSERT_TRUE(eng_animation_set_frame(engine, keyed, next_frame));
        ASSERT_EQ(NMO_OK, nmo_engine_step(engine, 125));
    }
    nmo_region_image_destroy(branch);
    nmo_region_image_destroy(root);
    fixture_end(&f);
}
#endif

TEST_MAIN_BEGIN()
#ifdef NMO_HAS_CHECKPOINTS
REGISTER_TEST(engine_animation_step, checkpoints_restore_character_playback_bindings_and_shared_keys);
#endif
TEST_MAIN_END()
