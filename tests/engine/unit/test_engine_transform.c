#include "engine_entity_fixture.h"
#include "engine/kernel/object/array.h"
#include "engine/kernel/object/module.h"
#include "engine/kernel/entity3d/transform.h"
#ifdef NMO_HAS_CHECKPOINTS
#include "engine/engine_internal.h"
#endif

#include "engine/nmo_engine_render.h"
#include "engine/sdk/nmo_engine_object.h"
#include "format/nmo_chunk.h"
#include "format/nmo_chunk_api.h"
#include "engine/kernel/entity3d/curve.h"
#include "object/builtin/nmo_camera_schemas.h"
#include "object/builtin/nmo_character_schemas.h"
#include "object/builtin/nmo_group_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_sound_schemas.h"
#include "object/builtin/nmo_parameterin_schemas.h"
#include "object/nmo_object_edit.h"
#include "object/nmo_object_enum_defs.h"
#include "object/nmo_ref.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_param_guids.h"

#include <math.h>
#include <stdio.h>

static void world_matrix(engine_fixture_t *f, nmo_object_id_t id, float m[16])
{
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f->engine, id, m));
}

#define ASSERT_POSITION(f, id, x, y, z)                                                            \
    do {                                                                                           \
        float m_[16];                                                                              \
        world_matrix((f), (id), m_);                                                               \
        ASSERT_FLOAT_EQ((x), m_[12], 0.0001f);                                                     \
        ASSERT_FLOAT_EQ((y), m_[13], 0.0001f);                                                     \
        ASSERT_FLOAT_EQ((z), m_[14], 0.0001f);                                                     \
    } while (0)

TEST(engine_transform, entity_slots_remain_stable_after_deletion)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t first = fixture_create(&f, NMO_CID_3DENTITY, "First");
    nmo_object_id_t second = fixture_create(&f, NMO_CID_3DENTITY, "Second");
    place_entity(&f, first, 1, 2, 3, 0);
    place_entity(&f, second, 4, 5, 6, 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit_nop(&f, NULL);
    ASSERT_EQ(0u, nmo_engine_entity_count(NULL));
    size_t count = nmo_engine_entity_count(f.engine), first_slot = count, second_slot = count;
    for (size_t i = 0; i < count; i++) {
        if (nmo_engine_entity_id(f.engine, i) == first) first_slot = i;
        if (nmo_engine_entity_id(f.engine, i) == second) second_slot = i;
    }
    ASSERT_TRUE(first_slot < count && second_slot < count);
    ASSERT_EQ(0u, nmo_engine_entity_id(f.engine, count));
    nmo_engine_destroy_object(f.engine, first);
    ASSERT_EQ(count, nmo_engine_entity_count(f.engine));
    ASSERT_EQ(0u, nmo_engine_entity_id(f.engine, first_slot));
    ASSERT_EQ(second, nmo_engine_entity_id(f.engine, second_slot));
    fixture_end(&f);
}

TEST(engine_transform, loaded_children_keep_their_place_under_the_parent)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t parent = fixture_create(&f, NMO_CID_3DENTITY, "Parent");
    nmo_object_id_t child = fixture_create(&f, NMO_CID_3DENTITY, "Child");
    ASSERT_TRUE(place_entity(&f, parent, 10.0f, 0.0f, 0.0f, 0) != 0);
    ASSERT_TRUE(place_entity(&f, child, 12.0f, 1.0f, 0.0f, parent) != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit_nop(&f, NULL);

    ASSERT_EQ(parent, nmo_engine_entity_parent(f.engine, child));
    ASSERT_EQ(0u, nmo_engine_entity_parent(f.engine, parent));
    float local[16];
    ASSERT_TRUE(nmo_engine_entity_local_matrix(f.engine, child, local));
    ASSERT_FLOAT_EQ(2.0f, local[12], 0.0001f);
    ASSERT_FLOAT_EQ(1.0f, local[13], 0.0001f);
    /* The host moves the parent: the child moves along, unless kept */
    float m[16];
    world_matrix(&f, parent, m);
    m[12] = 20.0f;
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, parent, m, false));
    ASSERT_POSITION(&f, child, 22.0f, 1.0f, 0.0f);
    m[12] = 0.0f;
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, parent, m, true));
    ASSERT_POSITION(&f, child, 22.0f, 1.0f, 0.0f);
    ASSERT_TRUE(nmo_engine_entity_local_matrix(f.engine, child, local));
    ASSERT_FLOAT_EQ(22.0f, local[12], 0.0001f);
    ASSERT_FALSE(nmo_engine_entity_world_matrix(f.engine, f.script_id, m));
    fixture_end(&f);
}

TEST(engine_transform, entity_slot_recycling_and_order_preservation)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 4u * 1024u * 1024u;
#endif
    nmo_object_id_t a = fixture_create(&f, NMO_CID_3DENTITY, "A");
    nmo_object_id_t b = fixture_create(&f, NMO_CID_3DENTITY, "B");
    nmo_object_id_t c = fixture_create(&f, NMO_CID_3DENTITY, "C");
    place_entity(&f, a, 1, 0, 0, 0);
    place_entity(&f, b, 2, 0, 0, 0);
    place_entity(&f, c, 3, 0, 0, 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit_nop(&f, NULL);

    int32_t b_slot = eng_entity_index(f.engine, b);
    ASSERT_GE(b_slot, 0);
    nmo_engine_entity_handle_t hb = {0};
    ASSERT_TRUE(nmo_engine_entity_handle(f.engine, b, &hb));
    ASSERT_EQ(b, nmo_engine_entity_resolve(f.engine, hb));

    size_t initial_count = nmo_engine_entity_count(f.engine);
    nmo_engine_destroy_object(f.engine, b);
    ASSERT_EQ(0u, nmo_engine_entity_resolve(f.engine, hb));
    ASSERT_EQ(initial_count, nmo_engine_entity_count(f.engine));

    /* New runtime entity reuses B's execution slot while minting a higher instance counter. */
    nmo_object_id_t d = nmo_engine_object_create(f.engine, NMO_CID_3DENTITY, "D", false);
    ASSERT_NE(0u, d);
    ASSERT_EQ(b_slot, eng_entity_index(f.engine, d));
    ASSERT_EQ(initial_count, nmo_engine_entity_count(f.engine));
    ASSERT_EQ(0u, nmo_engine_entity_resolve(f.engine, hb));
    nmo_engine_entity_handle_t hd = {0};
    ASSERT_TRUE(nmo_engine_entity_handle(f.engine, d, &hd));
    ASSERT_EQ(d, nmo_engine_entity_resolve(f.engine, hd));
    ASSERT_GT(eng_entity_const_at(f.engine, b_slot)->instance,
              eng_entity_const_at(f.engine, eng_entity_index(f.engine, c))->instance);

    /* Steady count across repeated create/destroy churn. */
    for (int i = 0; i < 64; i++) {
        nmo_object_id_t tmp = nmo_engine_object_create(f.engine, NMO_CID_3DENTITY, "Tmp", false);
        ASSERT_NE(0u, tmp);
        nmo_engine_destroy_object(f.engine, tmp);
        ASSERT_EQ(initial_count, nmo_engine_entity_count(f.engine));
    }

#ifdef NMO_HAS_CHECKPOINTS
    nmo_region_image_t *snap = nmo_region_image_create(f.engine->runtime_region);
    ASSERT_NOT_NULL(snap);
#endif
    nmo_engine_destroy_object(f.engine, d);
    nmo_engine_destroy_object(f.engine, c);
    ASSERT_LT(nmo_engine_entity_count(f.engine), initial_count);
    ASSERT_EQ(0u, nmo_engine_entity_resolve(f.engine, hd));
#ifdef NMO_HAS_CHECKPOINTS
    ASSERT_EQ(NMO_OK, nmo_memory_region_restore(f.engine->runtime_region, snap));
    ASSERT_EQ(d, nmo_engine_entity_resolve(f.engine, hd));
    ASSERT_EQ(0u, nmo_engine_entity_resolve(f.engine, hb));
    nmo_region_image_destroy(snap);
#endif

    fixture_end(&f);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(engine_transform, entity_slot_recycling_and_order_preservation);
REGISTER_TEST(engine_transform, entity_slots_remain_stable_after_deletion);
REGISTER_TEST(engine_transform, loaded_children_keep_their_place_under_the_parent);
TEST_MAIN_END()
