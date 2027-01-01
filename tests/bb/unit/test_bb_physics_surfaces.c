#include "bb_fixture.h"
#include "engine/sdk/nmo_engine_physics_blocks.h"
#include "engine/sdk/nmo_engine_manager_sdk.h"
#include "platform/platform.h"
#ifdef NMO_COW_ENABLED
#include "engine/nmo_engine_checkpoint_provider.h"
#include "engine/engine_internal.h"
#include "engine/motion/physics/physics_internal.h"
#endif

#include "type/nmo_type_guids.h"

#ifdef NMO_COW_ENABLED
TEST(engine_physics_provider, full_surface_name_table_still_shares_bodies_of_known_surfaces)
{
    engine_fixture_t f;
    fixture_begin(&f);
    f.region_capacity = 8u * 1024u * 1024u;
    fixture_commit(&f, NULL);
    nmo_engine_t *e = f.engine;
    ASSERT_EQ(NMO_OK, nmo_engine_start(e, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(e, 16.0f));
    eng_physics_t *physics = eng_physics_of(e);
    const nmo_object_id_t mesh = 1;
    const nmo_engine_physics_shapes_t shapes = {.concave = &mesh, .concave_count = 1};
    /* A world has bodies before its root, so the body list has room by then. */
    const nmo_engine_physics_object_t floor = {.entity = f.owner_id, .collision_surface = "Surface_0"};
    ASSERT_EQ(NMO_ENGINE_BR_OK, nmo_engine_physics_create_body(e, floor, &shapes));
    ASSERT_TRUE(physics->objects.capacity > 1);
    for (size_t i = 0; i < ENG_PHYSICS_SURFACE_NAMES; ++i)
        snprintf(physics->cached_names[i], sizeof(physics->cached_names[i]), "Surface_%zu", i);
    physics->cached_count = ENG_PHYSICS_SURFACE_NAMES;
    nmo_engine_checkpoint_t *root = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture_sector_root(e, 0, &root));

    const char *names[] = {"Surface_7", "Unseen"};
    for (int unseen = 0; unseen < 2; ++unseen) {
        nmo_engine_transfer_begin(e);
        const nmo_engine_physics_object_t desc = {.entity = f.owner_id, .collision_surface = names[unseen]};
        ASSERT_EQ(NMO_ENGINE_BR_OK, nmo_engine_physics_create_body(e, desc, &shapes));
        ASSERT_EQ(2u, physics->objects.count);
        ASSERT_EQ((size_t)ENG_PHYSICS_SURFACE_NAMES, physics->cached_count);
        ASSERT_TRUE(eng_physics_has_surface(e, names[unseen]));
        size_t bytes = 0;
        nmo_engine_transfer_status_t status;
        nmo_engine_checkpoint_stats_t stats;
        nmo_engine_transfer_t *packet = nmo_engine_transfer_publish(e, root, 5, NULL, &bytes,
                                                                   &status, &stats, NULL);
        ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(e, root));
        ASSERT_EQ(1u, physics->objects.count);
        ASSERT_FALSE(eng_physics_has_surface(e, "Unseen"));
        if (unseen) {
            /* No room to remember it: it allocates, and other workers replay. */
            ASSERT_NULL(packet);
            ASSERT_TRUE(status != NMO_ENGINE_TRANSFER_OK);
            continue;
        }
        ASSERT_EQ(NMO_ENGINE_TRANSFER_OK, status);
        ASSERT_NOT_NULL(packet);
        ASSERT_TRUE(nmo_engine_transfer_apply(e, root, 5, packet));
        nmo_engine_transfer_release(packet);
        ASSERT_EQ(2u, physics->objects.count);
        const eng_physics_object_t *body = NMO_ARRAY_DATA(eng_physics_object_t, &physics->objects) + 1;
        ASSERT_EQ(f.owner_id, body->desc.entity);
        ASSERT_TRUE(body->shape_slot != 0);
        ASSERT_STR_EQ("Surface_7", physics->shape_slots[body->shape_slot - 1].surface);
        ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(e, root));
        ASSERT_TRUE(nmo_engine_checkpoint_matches(e, root));
    }
    nmo_engine_checkpoint_destroy(root);
    fixture_end(&f);
}
#endif

TEST_MAIN_BEGIN()
#ifdef NMO_COW_ENABLED
REGISTER_TEST(engine_physics_provider, full_surface_name_table_still_shares_bodies_of_known_surfaces);
#endif
TEST_MAIN_END()
