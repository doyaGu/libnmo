#include "engine_entity_fixture.h"
#include "../../src/engine/kernel/entity3d/transform.h"

#include "engine/nmo_engine_render.h"

/* RCK3dEntity::SetPosition: the parent-relative position follows from the rounded world one */
TEST(engine_entity_pose, set_position_in_the_parent_derives_the_local_position)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t parent = fixture_create(&f, NMO_CID_3DENTITY, "Parent");
    nmo_object_id_t child = fixture_create(&f, NMO_CID_3DENTITY, "Child");
    ASSERT_TRUE(place_entity(&f, parent, 16777216.0f, 0.0f, 0.0f, 0) != 0);
    ASSERT_TRUE(place_entity(&f, child, 16777216.0f, 0.0f, 0.0f, parent) != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    static const float cases[][2] = {{0.75f, 0.0f}, {3.0f, 4.0f}, {6.0f, 6.0f}};
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        const int32_t index = eng_entity_index(f.engine, child), over = eng_entity_index(f.engine, parent);
        eng_entity_set_position(f.engine, index, &(eng_vector_t){cases[i][0], 0.0f, 0.0f}, over, false);
        ASSERT_FLOAT_EQ(cases[i][1], eng_entity_position(f.engine, index, over).x, 0.0f);
        ASSERT_FLOAT_EQ(16777216.0f + cases[i][1], eng_entity_position(f.engine, index, -1).x, 0.0f);
    }
    fixture_end(&f);
}

/* RCK3dEntity::SetOrientation without a right axis: Vx3DCrossProduct rounds each component once */
TEST(engine_entity_pose, set_orientation_rounds_the_derived_right_axis_once)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t id = fixture_create(&f, NMO_CID_3DENTITY, "Entity");
    ASSERT_TRUE(place_entity(&f, id, 0.0f, 0.0f, 0.0f, 0) != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    const int32_t index = eng_entity_index(f.engine, id);
    uint32_t seed = 1u;
    int pairwise = 0; /* poses where rounding each product first gives another axis */
    for (int pose = 0; pose < 256; pose++) {
        float v[6];
        for (int i = 0; i < 6; i++) {
            seed = seed * 1664525u + 1013904223u;
            v[i] = (float)((double)seed / 2147483648.0 - 1.0);
        }
        const eng_vector_t dir = {v[0], v[1], v[2]}, up = {v[3], v[4], v[5]};
        const eng_vector_t once = {(float)((double)up.y * dir.z - (double)up.z * dir.y),
                                   (float)((double)up.z * dir.x - (double)up.x * dir.z),
                                   (float)((double)up.x * dir.y - (double)up.y * dir.x)};
        const eng_vector_t each = eng_vector_cross(&up, &dir);
        pairwise += memcmp(&once, &each, sizeof(once)) != 0;
        eng_matrix_t identity;
        eng_matrix_identity(&identity);
        eng_entity_set_world_matrix(f.engine, index, &identity, false);
        eng_entity_set_orientation(f.engine, index, &dir, &up, NULL, -1, false);
        eng_vector_t expected = once;
        eng_vector_normalize(&expected);
        float m[16];
        ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, id, m));
        ASSERT_EQ(0, memcmp(&expected, m, sizeof(expected)));
    }
    ASSERT_TRUE(pairwise > 0);
    fixture_end(&f);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(engine_entity_pose, set_position_in_the_parent_derives_the_local_position);
REGISTER_TEST(engine_entity_pose, set_orientation_rounds_the_derived_right_axis_once);
TEST_MAIN_END()
