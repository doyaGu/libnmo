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

TEST(engine_particle_evolution, size_color_matches_generic_bytes_and_bounds)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t id = fixture_create(&f, NMO_CID_3DOBJECT, "Emitter");
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    const eng_entity_t *entity = eng_entity_at(f.engine, eng_entity_index(f.engine, id));
    eng_particle_t items[67] = {0}, reference[67];
    for (int i = 0; i < 67; ++i) {
        items[i] = (eng_particle_t){
            .pos = {-0.0f, i * -0.7f, i * 0.31f}, .angle = i * 0.14f,
            .dir = {0, i * 0.97f, -0.37f}, .dangle = -0.6f,
            .color = {-0.0f, 0.3f, 1, 0.8f}, .dcolor = {-0.0f, 1.9f, -1.6f, 0.14f},
            .size = i * 0.3f, .dsize = -0.4f, .life = (i % 9 - 1) * 0.13f,
            .frame = i, .frame_time = 0.2f, .surface = i * 0.7f,
        };
    }
    uint32_t nan_bits = UINT32_C(0x7fc00042);
    memcpy(&items[3].pos[1], &nan_bits, sizeof(nan_bits));
    memcpy(&items[4].dir[1], &nan_bits, sizeof(nan_bits));
    memcpy(&items[5].color[3], &nan_bits, sizeof(nan_bits));
    memcpy(reference, items, sizeof(items));
    eng_emitter_t emitter = {.entity = id, .particles = {.data = items, .count = 67}};
    eng_emitter_t generic = {.entity = id, .particles = {.data = reference, .count = 67}};
    nmo_engine_particle_settings_t settings = {
        .evolutions = NMO_ENGINE_PARTICLE_EVOLVE_SIZE | NMO_ENGINE_PARTICLE_EVOLVE_COLOR,
        .render_mode = NMO_ENGINE_PARTICLE_DRAW_SPRITE,
    };
    /* Zero frame rates make the texture path a scalar reference. */
    nmo_engine_particle_settings_t animated = settings;
    animated.evolutions |= NMO_ENGINE_PARTICLE_EVOLVE_TEXTURE;
    const float steps[] = {0, -0.01f, 0.11f, 0.17f, 0.31f, 1, 1};
    for (size_t i = 0; i < sizeof(steps) / sizeof(steps[0]); ++i) {
        eng_particle_evolve(f.engine, &emitter, &settings, steps[i], false);
        eng_vector_t low = entity->user_min, high = entity->user_max;
        eng_particle_evolve(f.engine, &generic, &animated, steps[i], false);
        ASSERT_EQ(generic.particles.count, emitter.particles.count);
        ASSERT_EQ(0, memcmp(reference, items, sizeof(items)));
        ASSERT_EQ(0, memcmp(&low, &entity->user_min, sizeof(low)));
        ASSERT_EQ(0, memcmp(&high, &entity->user_max, sizeof(high)));
    }
    fixture_end(&f);
}

TEST(engine_particle_evolution, segment_extrema_keep_first_zero_and_finite_start)
{
    eng_particle_t items[] = {
        {.life = 1, .pos = {-0.0f, 3, 7}, .dir = {0, 0, -4}, .angle = 2, .dangle = -3},
        {.life = 1, .pos = {0, 5, 4}, .dir = {0, 1, 1}, .angle = 4, .dangle = 1},
    };
    uint32_t nan_bits = UINT32_C(0x7fc00042);
    memcpy(&items[0].dir[1], &nan_bits, sizeof(nan_bits));
    float lo[4] = {10, 10, 10, 10}, hi[4] = {-10, -10, -10, -10};
    ASSERT_EQ(2u, eng_particle_integrate_size_color(items, 2, 1, lo, hi));
    const float expected_lo[4] = {-0.0f, 3, 3, -1};
    const float expected_hi[4] = {-0.0f, 6, 7, 5};
    ASSERT_EQ(0, memcmp(lo, expected_lo, sizeof(lo)));
    ASSERT_EQ(0, memcmp(hi, expected_hi, sizeof(hi)));
}

TEST(engine_particle_evolution, compact_multiple_holes_without_overwriting_unread_survivors)
{
    eng_particle_t items[6] = {0};
    float lo[4] = {20, 20, 20, 20}, hi[4] = {-20, -20, -20, -20};
    ASSERT_EQ(0u, eng_particle_integrate_size_color(NULL, 0, 1, lo, hi));
    for (int i = 0; i < 6; ++i) {
        const float value = (float)i;
        items[i] = (eng_particle_t){
            .life = i == 1 || i == 4 || i == 5 ? 2.0f : 0.0f,
            .pos = {value, 0, 0}, .dir = {1, 0, 0}, .size = 1, .dsize = value,
            .dcolor = {0.25f}, .frame = i, .frame_time = value, .dframe_time = (float)-i,
            .bounce = value, .weight = value, .surface = value,
        };
    }
    eng_particle_t expected[] = {items[1], items[4], items[5]};
    for (int i = 0; i < 3; ++i) {
        expected[i].pos[0] += 1;
        expected[i].size += expected[i].dsize;
        expected[i].color[0] = 0.25f;
        expected[i].life = expected[i].dt = 1;
    }
    ASSERT_EQ(3u, eng_particle_integrate_size_color(items, 6, 1, lo, hi));
    ASSERT_EQ(0, memcmp(expected, items, sizeof(expected)));
    ASSERT_TRUE(lo[0] == 1 && hi[0] == 6);
}

TEST(engine_particle_evolution, full_steps_then_clip_before_compaction)
{
    eng_particle_t items[] = {
        {.life = 2, .dir = {2}, .frame = 10},
        {.life = 1, .dir = {-1}, .frame = 11},
        {.life = 0.25f, .dir = {12}, .frame = 12},
        {.life = 2, .dir = {2}, .frame = 15},
        {.life = 0.5f, .dir = {4}, .frame = 16},
        {.life = 0, .pos = {99}, .frame = 13},
        {.life = 3, .dir = {1}, .frame = 14},
    };
    float lo[4] = {20, 20, 20, 20}, hi[4] = {-20, -20, -20, -20};
    ASSERT_EQ(6u, eng_particle_integrate_size_color(items, 7, 1, lo, hi));
    ASSERT_TRUE(lo[0] == -1 && hi[0] == 3);
    ASSERT_TRUE(items[1].life == 0 && items[1].dt == 1);
    ASSERT_TRUE(items[2].life == 0 && items[2].dt == 0.25f);
    ASSERT_TRUE(items[3].life == 1 && items[3].dt == 1);
    ASSERT_TRUE(items[4].life == 0 && items[4].dt == 0.5f);
    ASSERT_EQ(14, items[5].frame);
    ASSERT_EQ(3u, eng_particle_integrate_size_color(items, 6, 1, lo, hi));
    ASSERT_TRUE(items[0].pos[0] == 4 && items[1].pos[0] == 4 && items[2].pos[0] == 2);
    ASSERT_EQ(15, items[1].frame);
    ASSERT_EQ(14, items[2].frame);
}

TEST(engine_particle_evolution, cohort_clipping_retirement_and_scalar_fallback)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t id = fixture_create(&f, NMO_CID_3DOBJECT, "Emitter");
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    const eng_entity_t *entity = eng_entity_at(f.engine, eng_entity_index(f.engine, id));
    eng_particle_t items[23], reference[23];
    for (int i = 0; i < 23; ++i) {
        items[i] = (eng_particle_t){
            .pos = {-0.0f, i * 0.125f, 3}, .dir = {0, i * -0.1f, 0.13f}, .angle = 1, .dangle = -0.3f,
            .size = (float)i, .life = i < 4 ? 9.25f : 64, .dsize = 0.3f, .dcolor = {0.02f, 0, 0.3f, -0.05f},
            .color = {0.5f, -0.0f, 0.25f, 1}, .frame = i, .weight = (float)i, .bounce = (float)-i,
        };
    }
    uint32_t nan = 0x7fc00123u;
    memcpy(&items[3].dir[1], &nan, sizeof(nan));
    memcpy(&items[7].color[2], &nan, sizeof(nan));
    memcpy(reference, items, sizeof(items));
    eng_emitter_t fast = {.entity = id, .particles = {.data = items, .count = 23}};
    eng_emitter_t slow = {.entity = id, .particles = {.data = reference, .count = 23}};
    nmo_engine_particle_settings_t settings = {
        .evolutions = NMO_ENGINE_PARTICLE_EVOLVE_COLOR | NMO_ENGINE_PARTICLE_EVOLVE_SIZE,
        .render_mode = NMO_ENGINE_PARTICLE_DRAW_SPRITE,
    };
    nmo_engine_particle_settings_t animated = settings;
    animated.evolutions |= NMO_ENGINE_PARTICLE_EVOLVE_TEXTURE;
    const float steps[] = {1, 1, 8, 1, 1, -0.25f, 0, 1, 60, 1};
    for (size_t k = 0; k < sizeof(steps) / sizeof(*steps); ++k) {
        eng_particle_evolve(f.engine, &fast, &settings, steps[k], false);
#ifdef NMO_PARTICLE_SOA
        if (!k) ASSERT_EQ(20u, fast.packed);
#endif
        eng_vector_t low = entity->user_min, high = entity->user_max;
        eng_particle_evolve(f.engine, &slow, &animated, steps[k], false);
        ASSERT_EQ(slow.particles.count, fast.particles.count);
        for (size_t j = 0; j < fast.particles.count; ++j) {
            eng_particle_t tmp;
            ASSERT_MEM_EQ(reference + j, eng_particle_read(&fast, j, &tmp), sizeof(tmp));
        }
        ASSERT_MEM_EQ(&low, &entity->user_min, sizeof(low));
        ASSERT_MEM_EQ(&high, &entity->user_max, sizeof(high));
    }
    fixture_end(&f);
}

TEST(engine_particle_evolution, world_bounds_follow_reference_edits_and_restore)
{
    engine_fixture_t f;
    fixture_begin(&f);
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 8u * 1024u * 1024u;
#endif
    nmo_object_id_t id = fixture_create(&f, NMO_CID_3DOBJECT, "Emitter");
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    int32_t index = eng_entity_index(f.engine, id);
    ASSERT_TRUE(index >= 0);
    float m[16] = {2,0,0,0, 0,1,0,0, 0,0,1,0, 8,0,0,1};
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, id, m, false));
    eng_vector_t low = {4, 1, -2}, high = {12, 3, 2};
    eng_entity_set_user_box(f.engine, index, &low, &high, false);
    ASSERT_TRUE(eng_entity_at(f.engine, index)->user_min.x == -2);
#ifdef NMO_HAS_CHECKPOINTS
    nmo_engine_checkpoint_t *saved = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, 0, &saved));
#endif
    m[12] = -4;
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, id, m, false));
    eng_entity_set_user_box(f.engine, index, &low, &high, false);
    ASSERT_TRUE(eng_entity_at(f.engine, index)->user_min.x == 4);
    m[0] = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, id, m, false));
    eng_entity_set_user_box(f.engine, index, &low, &high, false);
    ASSERT_TRUE(eng_entity_at(f.engine, index)->user_min.x == -4);
#ifdef NMO_HAS_CHECKPOINTS
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, saved));
    nmo_engine_checkpoint_destroy(saved);
    low.x = 6;
    eng_entity_set_user_box(f.engine, index, &low, &high, false);
    ASSERT_TRUE(eng_entity_at(f.engine, index)->user_min.x == -1);
#endif
    fixture_end(&f);
}

TEST(engine_particle_evolution, batch_matches_ordered_single_steps)
{
    for (int split = 0; split < 18; ++split) {
        eng_particle_t batch[18], single[18];
        float lo[4] = {100, 100, 100, 100}, hi[4] = {-100, -100, -100, -100};
        float a[4], b[4];
        memcpy(a, lo, sizeof(a));
        memcpy(b, hi, sizeof(b));
        for (int j = 0; j < 18; ++j) {
            batch[j] = (eng_particle_t){
                .life = j == split ? 0.25f : j == 15 ? 0 : 1.5f,
                .pos = {j ? 0.0f : -0.0f, (float)j, (float)-j}, .dir = {0, -2, 3},
                .color = {0, 0.5f, 1, 0}, .dcolor = {-1, 0.25f, 2, 1},
                .dsize = 0.25f, .frame = j, .dangle = 1, .bounce = (float)j
            };
        }
        uint32_t nan = UINT32_C(0x7fc00042);
        memcpy(&batch[3].dir[2], &nan, sizeof(nan));
        memcpy(single, batch, sizeof(batch));
        size_t count = eng_particle_integrate_size_color(batch, 18, 1, lo, hi);
        size_t kept = 0;
        for (int j = 0; j < 18; ++j) {
            if (eng_particle_integrate_size_color(single + j, 1, 1, a, b))
                single[kept++] = single[j];
        }
        ASSERT_EQ(kept, count);
        ASSERT_MEM_EQ(single, batch, kept * sizeof(*single));
        ASSERT_MEM_EQ(a, lo, sizeof(a));
        ASSERT_MEM_EQ(b, hi, sizeof(b));
    }
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(engine_particle_evolution, batch_matches_ordered_single_steps);
    REGISTER_TEST(engine_particle_evolution, world_bounds_follow_reference_edits_and_restore);
    REGISTER_TEST(engine_particle_evolution, cohort_clipping_retirement_and_scalar_fallback);
    REGISTER_TEST(engine_particle_evolution, full_steps_then_clip_before_compaction);
    REGISTER_TEST(engine_particle_evolution, compact_multiple_holes_without_overwriting_unread_survivors);
    REGISTER_TEST(engine_particle_evolution, segment_extrema_keep_first_zero_and_finite_start);
    REGISTER_TEST(engine_particle_evolution, size_color_matches_generic_bytes_and_bounds);
    REGISTER_TEST(engine_particle_evolution, stable_prefix_and_compacted_survivor_keep_cold_fields);
    REGISTER_TEST(engine_particle_evolution, compact_in_order_and_clip_last_step);
TEST_MAIN_END()
