/**
 * @file test_engine_lights.c
 * @brief Graph fixtures for light settings, color progression and sprite lifetime.
 */

#include "engine_fixture.h"
#include "engine/engine_internal.h"

#include "object/builtin/nmo_light_schemas.h"
#include "object/builtin/nmo_targetlight_schemas.h"
#include "engine/sdk/nmo_engine_light.h"
#include "object/builtin/nmo_object_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameteroperation_schemas.h"
#include "type/nmo_param_guids.h"

static void start(engine_fixture_t *f)
{
    fixture_commit_nop(f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f->engine, NMO_ENGINE_START_ALL));
}

/* A light's state is the world's CKLight layer alone: what blocks write is what the world holds,
   and a copy takes it as it is now */
TEST(engine_lights, a_light_is_the_worlds_alone)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t light = fixture_create(&f, NMO_CID_TARGETLIGHT, "Spot");
    nmo_object_id_t aim = fixture_create(&f, NMO_CID_3DENTITY, "Aim");
    ASSERT_TRUE(light != 0 && aim != 0);
    start(&f);

    const float range = 42.0f, color[4] = {0.25f, 0.5f, 0.75f, 1.0f};
    const int32_t on = 1;
    ASSERT_TRUE(nmo_engine_light_write(f.engine, light, NMO_ENGINE_LIGHT_RANGE, &range, sizeof(range)));
    ASSERT_TRUE(nmo_engine_light_write(f.engine, light, NMO_ENGINE_LIGHT_COLOR, color, sizeof(color)));
    ASSERT_TRUE(nmo_engine_light_write(f.engine, light, NMO_ENGINE_LIGHT_SPECULAR, &on, sizeof(on)));
    ASSERT_TRUE(nmo_engine_light_set_target(f.engine, light, aim));

    nmo_world_t *world = nmo_engine_world(f.engine);
    const nmo_light_state_t *state = nmo_world_get(world, light, NMO_CID_LIGHT);
    ASSERT_NOT_NULL(state);
    ASSERT_FLOAT_EQ(42.0f, state->light_data.range, 0.0f);
    ASSERT_FLOAT_EQ(0.75f, state->light_data.diffuse.b, 0.0f);
    ASSERT_TRUE((state->flags & NMO_LIGHT_FLAG_SPECULAR) != 0);
    const nmo_targetlight_state_t *target = nmo_world_get(world, light, NMO_CID_TARGETLIGHT);
    ASSERT_NOT_NULL(target);
    ASSERT_TRUE(target->has_target);
    ASSERT_EQ(aim, nmo_world_ref(world, light, &target->target));
    nmo_engine_light_settings_t settings;
    ASSERT_TRUE(nmo_engine_light_get(f.engine, light, &settings));
    ASSERT_FLOAT_EQ(42.0f, settings.range, 0.0f);
    ASSERT_EQ(aim, settings.target);

    /* A copy without its target keeps the original's, and its settings as they are now */
    nmo_object_id_t copy = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_copy_objects(f.engine, &light, 1, false, &copy));
    ASSERT_TRUE(copy != 0);
    ASSERT_TRUE(nmo_engine_light_get(f.engine, copy, &settings));
    ASSERT_FLOAT_EQ(42.0f, settings.range, 0.0f);
    ASSERT_FLOAT_EQ(0.5f, settings.color.g, 0.0f);
    ASSERT_TRUE(settings.specular);
    ASSERT_EQ(aim, settings.target);

    /* A destroyed light has no settings */
    nmo_engine_destroy_object(f.engine, copy);
    ASSERT_FALSE(nmo_engine_light_get(f.engine, copy, &settings));
    fixture_end(&f);
}

static bool frame_has_light(const nmo_engine_frame_t *frame, nmo_object_id_t id)
{
    for (int32_t i = 0; i < frame->light_count; i++) {
        if (frame->lights[i].id == id) {
            return true;
        }
    }
    return false;
}

TEST(engine_lights, frame_lights_skip_hidden_and_hierarchically_hidden_lights)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t visible = fixture_create(&f, NMO_CID_TARGETLIGHT, "Visible");
    nmo_object_id_t hidden = fixture_create(&f, NMO_CID_TARGETLIGHT, "Hidden");
    nmo_object_id_t parent = fixture_create(&f, NMO_CID_3DENTITY, "Parent");
    nmo_object_id_t child = fixture_create(&f, NMO_CID_LIGHT, "Child");
    ASSERT_TRUE(visible != 0 && hidden != 0 && parent != 0 && child != 0);

    nmo_light_state_t *hidden_state = (nmo_light_state_t *)fixture_state(&f, hidden);
    nmo_light_state_t *child_state = (nmo_light_state_t *)fixture_state(&f, child);
    ASSERT_NOT_NULL(hidden_state);
    ASSERT_NOT_NULL(child_state);
    hidden_state->entity.base.base.base.base.visibility_flags = 0;
    child_state->entity.parent = nmo_ref_from_id(parent);
    child_state->entity.has_parent_chunk = 1;
    start(&f);

    nmo_engine_frame_t frame;
    ASSERT_EQ(NMO_OK, nmo_engine_render_frame(f.engine, &frame));
    ASSERT_EQ(2, frame.light_count);
    ASSERT_TRUE(frame_has_light(&frame, visible));
    ASSERT_TRUE(!frame_has_light(&frame, hidden));
    ASSERT_TRUE(frame_has_light(&frame, child));

    /* Show/Hide toggles a light in the rendered frame, matching CKObject::Show. */
    eng_show(f.engine, hidden, 1);
    ASSERT_EQ(NMO_OK, nmo_engine_render_frame(f.engine, &frame));
    ASSERT_EQ(3, frame.light_count);
    ASSERT_TRUE(frame_has_light(&frame, hidden));

    eng_show(f.engine, hidden, 0);
    ASSERT_EQ(NMO_OK, nmo_engine_render_frame(f.engine, &frame));
    ASSERT_EQ(2, frame.light_count);
    ASSERT_TRUE(!frame_has_light(&frame, hidden));

    /* Hierarchical hide on an ancestor suppresses descendant lights too. */
    eng_show(f.engine, parent, 2);
    ASSERT_EQ(NMO_OK, nmo_engine_render_frame(f.engine, &frame));
    ASSERT_EQ(1, frame.light_count);
    ASSERT_TRUE(frame_has_light(&frame, visible));
    ASSERT_TRUE(!frame_has_light(&frame, child));

    eng_show(f.engine, parent, 1);
    ASSERT_EQ(NMO_OK, nmo_engine_render_frame(f.engine, &frame));
    ASSERT_EQ(2, frame.light_count);
    ASSERT_TRUE(frame_has_light(&frame, child));
    fixture_end(&f);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(engine_lights, a_light_is_the_worlds_alone);
    REGISTER_TEST(engine_lights, frame_lights_skip_hidden_and_hierarchically_hidden_lights);
TEST_MAIN_END()
