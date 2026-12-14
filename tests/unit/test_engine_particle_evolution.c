#include "engine_fixture.h"
#include "../../src/engine/kernel/entity3d/transform.h"
#include "../../src/engine/services/particles/particles_internal.h"

TEST(engine_particle_evolution, compact_in_order_and_clip_last_step)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t id = fixture_create(&f, NMO_CID_3DOBJECT, "Emitter");
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    int32_t index = eng_entity_index(f.engine, id);
    ASSERT_TRUE(index >= 0);
    const eng_entity_t *entity = eng_entity_at(f.engine, index);
    eng_particle_t items[] = {
        {.pos = {-100}, .life = 0},
        {.pos = {1}, .dir = {-4}, .angle = 1, .dangle = 2, .life = 0.5f},
        {.pos = {100}, .life = -1},
        {.pos = {2}, .dir = {3}, .dangle = 1, .life = 3, .dsize = 2,
         .dcolor = {2, -1}, .frame = 1, .dframe_time = 0.5f},
    };
    eng_emitter_t emitter = {.entity = id, .particles = {.data = items, .count = 4}};
    nmo_engine_particle_settings_t settings = {
        .evolutions = NMO_ENGINE_PARTICLE_EVOLVE_COLOR | NMO_ENGINE_PARTICLE_EVOLVE_SIZE |
                      NMO_ENGINE_PARTICLE_EVOLVE_TEXTURE,
        .render_mode = NMO_ENGINE_PARTICLE_DRAW_SPRITE,
        .frame_count = 2, .frame_loop = NMO_ENGINE_PARTICLE_FRAMES_PING_PONG,
    };
    eng_particle_evolve(f.engine, &emitter, &settings, 1.0f, false);
    ASSERT_EQ(2u, emitter.particles.count);
    ASSERT_TRUE(items[0].life == 0 && items[0].dt == 0.5f);
    ASSERT_TRUE(items[0].pos[0] == -1 && items[0].angle == 2);
    ASSERT_TRUE(items[1].pos[0] == 5 && items[1].angle == 1);
    ASSERT_TRUE(items[1].size == 2 && items[1].color[0] == 1 && items[1].color[1] == 0);
    ASSERT_TRUE(items[1].frame == 0 && items[1].dframe_time == -0.5f);
    ASSERT_TRUE(entity->user_box && entity->user_min.x == -1 && entity->user_max.x == 5);

    /* Waves move without rotating, with bounds taken before movement. */
    settings.render_mode = NMO_ENGINE_PARTICLE_DRAW_OBJECT;
    eng_particle_evolve(f.engine, &emitter, &settings, 1.0f, true);
    ASSERT_EQ(1u, emitter.particles.count);
    ASSERT_TRUE(items[0].pos[0] == 8 && items[0].angle == 1);
    ASSERT_TRUE(items[0].frame == 0 && items[0].frame_time == 0.5f);
    ASSERT_TRUE(entity->user_min.x == 5 && entity->user_max.x == 5);
    fixture_end(&f);
}

TEST(engine_particle_evolution, stable_prefix_and_compacted_survivor_keep_cold_fields)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t id = fixture_create(&f, NMO_CID_3DOBJECT, "Emitter");
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    eng_particle_t items[] = {
        {.life = 2, .dir = {1, 0, -1}, .color = {0.25f}, .dcolor = {0.5f}, .dsize = 2,
         .frame = 7, .dframe_time = 0.125f, .bounce = 3, .surface = 4},
        {.life = 0, .frame = 42},
        {.life = 1, .dir = {3}, .dangle = 2, .frame = 9, .weight = 5, .surface = 6},
    };
    eng_particle_t expected[] = {items[0], items[2]};
    eng_emitter_t emitter = {.entity = id, .particles = {.data = items, .count = 3}};
    nmo_engine_particle_settings_t settings = {
        .evolutions = NMO_ENGINE_PARTICLE_EVOLVE_SIZE | NMO_ENGINE_PARTICLE_EVOLVE_COLOR,
    };
    eng_particle_evolve(f.engine, &emitter, &settings, 0.5f, false);
    ASSERT_EQ(2u, emitter.particles.count);
    expected[0].pos[0] = 0.5f;
    expected[0].pos[2] = -0.5f;
    expected[0].life = 1.5f;
    expected[0].size = 1;
    expected[0].color[0] = 0.5f;
    expected[1].pos[0] = 1.5f;
    expected[1].angle = 1;
    expected[1].life = 0.5f;
    expected[0].dt = expected[1].dt = 0.5f;
    ASSERT_EQ(0, memcmp(items, expected, sizeof(expected)));
    fixture_end(&f);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(engine_particle_evolution, stable_prefix_and_compacted_survivor_keep_cold_fields);
    REGISTER_TEST(engine_particle_evolution, compact_in_order_and_clip_last_step);
TEST_MAIN_END()
