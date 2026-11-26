/*
 * Two balls' contact does not depend on where their bodies sit in memory.
 *
 * IVP orders the two sides of a ball/ball contact by the objects' client_data,
 * which libnmo sets to its body records; libivp's reference internal state
 * compares their addresses. A ball hitting a ball then went one way or the other
 * with the heap's history, and two builds of one source played Ballance's
 * level 1 differently (the player ball hitting P_Ball_Wood_MF). The provider
 * orders them by entity ID, as Ballanced's CKIpionManager does by CK_ID.
 *
 * The provider is compiled into this test with its body records taken from a
 * pool, so a run can place the second ball's body below the first one's.
 */
#include "engine_fixture.h"

#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/nmo_ref.h"

#include <stdlib.h>
#include <string.h>

/* The provider's headers first, so the allocation macros below reach only its own code */
#include "engine/nmo_physics_ivp.h"
#include "bb/nmo_bb_physics.h"
#include <ivp/builder/ivp_build_ledge.h>
#include <ivp/builder/ivp_build_ledge_soup.h>
#include <ivp/builder/ivp_build_surface.h>
#include <ivp/controllers/ivp_actuator_spring.h>
#include <ivp/controllers/ivp_constraint.h>
#include <ivp/controllers/ivp_constraint_types.h>
#include <ivp/controllers/ivp_controller.h>
#include <ivp/controllers/ivp_controller_buoyancy.h>
#include <ivp/controllers/ivp_liquid_surface.h>
#include <ivp/dynamics/ivp_core.h>
#include <ivp/dynamics/ivp_environment.h>
#include <ivp/dynamics/ivp_object.h>
#include <ivp/dynamics/ivp_phantom.h>
#include <ivp/events/ivp_listener_collision.h>
#include <ivp/geometry/ivp_compact_surface.h>
#include <ivp/geometry/ivp_surman.h>
#include <ivp/math/ivp_quat.h>
#include <ivp/math/ivp_transform.h>
#include <math.h>

static void *order_calloc(size_t count, size_t size);
static void order_free(void *ptr);
#define calloc(count, size) order_calloc(count, size)
#define free(ptr) order_free(ptr)
#include "../../src/physics_ivp/physics_ivp.c"
#undef calloc
#undef free

/* The body records (the floor's, then the two balls'), handed out in `pool_order` */
static ivp_body_t pool[3];
static int pool_order[3];
static int pool_used;
static bool use_body_pool;

static void *order_calloc(size_t count, size_t size)
{
    if (use_body_pool && count == 1u && size == sizeof(ivp_body_t) && pool_used < 3) {
        ivp_body_t *body = &pool[pool_order[pool_used++]];
        memset(body, 0, sizeof(*body));
        return body;
    }
    return calloc(count, size);
}

static void order_free(void *ptr)
{
    if ((char *)ptr < (char *)&pool[0] || (char *)ptr > (char *)&pool[2]) {
        free(ptr);
    }
}

/* A 3D object at (x, y, z) whose mesh is a box of half sizes `hx, hy, hz` */
static nmo_object_id_t entity(engine_fixture_t *f, const char *name, float x, float y, float z,
                              float hx, float hy, float hz, nmo_object_id_t *out_mesh)
{
    nmo_object_id_t id = fixture_create(f, NMO_CID_3DOBJECT, name);
    nmo_object_id_t mesh = fixture_create(f, NMO_CID_MESH, name);
    nmo_3dentity_state_t *state = (nmo_3dentity_state_t *)fixture_state(f, id);
    nmo_mesh_state_t *mesh_state = (nmo_mesh_state_t *)fixture_state(f, mesh);
    if (state == NULL || mesh_state == NULL) {
        return 0;
    }
    memset(state->world_matrix, 0, sizeof(state->world_matrix));
    state->world_matrix[0] = state->world_matrix[5] = state->world_matrix[10] = 1.0f;
    state->world_matrix[15] = 1.0f;
    state->world_matrix[12] = x;
    state->world_matrix[13] = y;
    state->world_matrix[14] = z;
    state->current_mesh = nmo_ref_from_id(mesh);
    mesh_state->vertices = (nmo_vertex_t *)nmo_arena_alloc(
        nmo_session_get_arena(f->session), 8u * sizeof(nmo_vertex_t), _Alignof(nmo_vertex_t));
    if (mesh_state->vertices == NULL) {
        return 0;
    }
    memset(mesh_state->vertices, 0, 8u * sizeof(nmo_vertex_t));
    for (int i = 0; i < 8; i++) {
        mesh_state->vertices[i].position =
            (nmo_vector_t){(i & 1) ? hx : -hx, (i & 2) ? hy : -hy, (i & 4) ? hz : -hz};
    }
    mesh_state->vertex_count = 8;
    if (out_mesh != NULL) {
        *out_mesh = mesh;
    }
    return id;
}

static nmo_engine_physics_object_t physical(nmo_object_id_t id)
{
    nmo_engine_physics_object_t desc;
    memset(&desc, 0, sizeof(desc));
    desc.entity = id;
    desc.shape = NMO_ENGINE_PHYSICS_BALL;
    desc.ball_radius = 0.5f;
    desc.collision_surface = "";
    desc.collision_group = "";
    desc.scale[0] = desc.scale[1] = desc.scale[2] = 1.0f;
    desc.enable_collision = true;
    desc.automatic_mass_center = true;
    desc.friction = 0.4f;
    desc.elasticity = 0.5f;
    desc.mass = 1.0f;
    desc.linear_damping = 0.1f;
    desc.rotation_damping = 0.1f;
    return desc;
}

/* A ball resting on a floor, a second one rolled into it off its center: both balls'
 * world matrices after a second and a half, the second ball's body placed above the
 * first's (`second_below` false) or below it */
static bool run_balls(bool second_below, float out[2][16])
{
    pool_used = 0;
    pool_order[0] = 0;
    pool_order[1] = second_below ? 2 : 1;
    pool_order[2] = second_below ? 1 : 2;
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t floor_mesh = 0;
    nmo_object_id_t floor = entity(&f, "Floor", 0.0f, 0.0f, 0.0f, 10.0f, 0.5f, 10.0f, &floor_mesh);
    nmo_object_id_t resting = entity(&f, "Resting", 0.0f, 1.0f, 0.0f, 0.5f, 0.5f, 0.5f, NULL);
    nmo_object_id_t rolling = entity(&f, "Rolling", -3.0f, 1.0f, 0.3f, 0.5f, 0.5f, 0.5f, NULL);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit(&f, NULL);
    nmo_physics_ivp_t *p = NULL;
    bool ok = floor != 0 && resting != 0 && rolling != 0 && f.engine != NULL &&
              nmo_physics_ivp_attach(f.engine, &p) == NMO_OK;
    void *handles[3] = {NULL, NULL, NULL};
    use_body_pool = true;
    if (ok) {
        nmo_engine_physics_object_t desc = physical(floor);
        desc.shape = NMO_ENGINE_PHYSICS_POLYGON;
        desc.collision_surface = "Floor";
        desc.convex = &floor_mesh;
        desc.convex_count = 1;
        desc.fixed = true;
        ok = create_object(p, &desc, &handles[0]) == NMO_OK;
        desc = physical(resting);
        ok = ok && create_object(p, &desc, &handles[1]) == NMO_OK;
        desc = physical(rolling);
        ok = ok && create_object(p, &desc, &handles[2]) == NMO_OK;
        ok = ok && pool_used == 3 && (((char *)handles[2] < (char *)handles[1]) == second_below);
    }
    use_body_pool = false;
    if (ok) {
        const float at[3] = {-3.0f, 1.0f, 0.3f}, impulse[3] = {6.0f, 0.0f, 0.0f};
        push(p, handles[2], at, impulse);
        for (int frame = 0; frame < 90; frame++) {
            simulate(p, f.engine, 1.0f / 60.0f);
        }
        ok = nmo_engine_entity_world_matrix(f.engine, resting, out[0]) &&
             nmo_engine_entity_world_matrix(f.engine, rolling, out[1]);
    }
    nmo_physics_ivp_detach(p);
    fixture_end(&f);
    return ok;
}

TEST(physics_ivp_order, a_ball_hitting_a_ball_does_not_depend_on_their_addresses)
{
    static float above[2][16], below[2][16];
    ASSERT_TRUE(run_balls(false, above));
    ASSERT_TRUE(run_balls(true, below));
    /* The rolling ball reached the resting one and pushed it along */
    ASSERT_TRUE(above[0][12] > 0.5f);
    for (int ball = 0; ball < 2; ball++) {
        for (int k = 0; k < 16; k++) {
            ASSERT_TRUE(memcmp(&above[ball][k], &below[ball][k], sizeof(float)) == 0);
        }
    }
}

TEST_MAIN_BEGIN()
REGISTER_TEST(physics_ivp_order, a_ball_hitting_a_ball_does_not_depend_on_their_addresses);
TEST_MAIN_END()
