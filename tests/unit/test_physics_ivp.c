#include "engine_fixture.h"

#include "engine/nmo_physics_ivp.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/nmo_object_edit.h"
#include "object/nmo_ref.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_guids.h"

#define GUID_PHYSICALIZE NMO_GUID(0x7522370e, 0x37ec15ec)
#define GUID_GLOBALS NMO_GUID(0x72af347c, 0x03da71e1)
#define GUID_BALL_JOINT NMO_GUID(0x5e624f0a, 0x35160450)
#define GUID_FORCE NMO_GUID(0x56e20c57, 0x0b926068)
#define GUID_IMPULSE NMO_GUID(0x0c7e39bb, 0x16db20d5)
#define GUID_WAKE_UP NMO_GUID(0x38b851b5, 0x72ca74ac)
#define GUID_BUOYANCY NMO_GUID(0x2c015f2b, 0x5b147512)
#define GUID_RESET NMO_GUID(0x5714345e, 0x792262ae)
#define GUID_DELETE_SURFACES NMO_GUID(0x53bf75aa, 0x770c7021)
#define GUID_COLL_DETECTION NMO_GUID(0x7435488d, 0x201d1188)
#define GUID_CONTINUOUS_CONTACT NMO_GUID(0x199e4cf1, 0x545a78fe)
#define GUID_NOP NMO_GUID(0x302561c4, 0x0d282980)

/* A 3D object at (x, y, z) whose mesh is a box of half sizes `hx, hy, hz` */
static nmo_object_id_t box(engine_fixture_t *f, const char *name, float x, float y, float z,
                           float hx, float hy, float hz)
{
    nmo_object_id_t id = fixture_create(f, NMO_CID_3DOBJECT, name);
    nmo_object_id_t mesh = fixture_create(f, NMO_CID_MESH, name);
    nmo_3dentity_state_t *entity = (nmo_3dentity_state_t *)fixture_state(f, id);
    nmo_mesh_state_t *state = (nmo_mesh_state_t *)fixture_state(f, mesh);
    if (entity == NULL || state == NULL) {
        return 0;
    }
    memset(entity->world_matrix, 0, sizeof(entity->world_matrix));
    entity->world_matrix[0] = entity->world_matrix[5] = entity->world_matrix[10] = 1.0f;
    entity->world_matrix[15] = 1.0f;
    entity->world_matrix[12] = x;
    entity->world_matrix[13] = y;
    entity->world_matrix[14] = z;
    entity->current_mesh = nmo_ref_from_id(mesh);
    state->vertices = (nmo_vertex_t *)nmo_arena_alloc(nmo_session_get_arena(f->session),
                                                      8u * sizeof(nmo_vertex_t), _Alignof(nmo_vertex_t));
    if (state->vertices == NULL) {
        return 0;
    }
    memset(state->vertices, 0, 8u * sizeof(nmo_vertex_t));
    for (int i = 0; i < 8; i++) {
        state->vertices[i].position = (nmo_vector_t){(i & 1) ? hx : -hx, (i & 2) ? hy : -hy,
                                                     (i & 4) ? hz : -hz};
    }
    state->vertex_count = 8;
    return id;
}

/* Physicalize `target` with its own mesh as its convex shape, kept as `surface` */
static nmo_object_id_t physicalize_after(engine_fixture_t *f, nmo_object_id_t target, bool fixed,
                                         const char *surface, uint32_t delay)
{
    nmo_object_id_t block = fixture_block(f, GUID_PHYSICALIZE, "Physicalize");
    if (block == 0 || fixture_target(f, block) == 0) {
        return 0;
    }
    fixture_input_int(f, fixture_target(f, block), (int32_t)target);
    fixture_link(f, f->script_in, BLOCK_IN(f, block, 0), delay);
    fixture_input_int(f, BLOCK_PIN(f, block, 0), fixed ? 1 : 0);
    fixture_input_value(f, BLOCK_PIN(f, block, 10), surface, strlen(surface) + 1u);
    const nmo_3dentity_state_t *entity = (const nmo_3dentity_state_t *)fixture_state(f, target);
    fixture_input_int(f, BLOCK_PIN(f, block, 11), (int32_t)nmo_ref_runtime_id(&entity->current_mesh));
    return block;
}

static nmo_object_id_t physicalize(engine_fixture_t *f, nmo_object_id_t target, bool fixed,
                                   const char *surface)
{
    return physicalize_after(f, target, fixed, surface, 0);
}

static float position(engine_fixture_t *f, nmo_object_id_t id, int axis)
{
    float m[16];
    return nmo_engine_entity_world_matrix(f->engine, id, m) ? m[12 + axis] : -1000.0f;
}

static bool int_attribute(engine_fixture_t *f, const char *name, nmo_object_id_t object, int32_t value)
{
    nmo_manager_entry_create_options_t create = {
        .enabled = true, .attribute_type_guid = CKPGUID_INT, .category = "Test",
        .has_compatible_class_id = true, .compatible_class_id = NMO_CID_BEOBJECT,
        .has_flags = true, .flags = 0u};
    uint32_t type = UINT32_MAX;
    if (nmo_object_edit_ensure_attribute_manager_entry(nmo_script_edit_workspace_edit(f->tx), name,
                                                       &create, &type) != NMO_OK) {
        return false;
    }
    nmo_object_id_t param = fixture_create(f, NMO_CID_PARAMETEROUT, "Attribute Value");
    nmo_parameter_state_t *state = (nmo_parameter_state_t *)fixture_state(f, param);
    nmo_beobject_state_t *owner = (nmo_beobject_state_t *)fixture_state(f, object);
    if (state == NULL || owner == NULL ||
        nmo_array_alloc(&state->buffer_data, 1u, sizeof(value), NULL) != NMO_OK) {
        return false;
    }
    state->type_guid = CKPGUID_INT;
    state->mode = CKPARAM_MODE_BUFFER;
    state->has_state = true;
    memcpy(state->buffer_data.data, &value, sizeof(value));
    return nmo_beobject_attribute_array_append(&owner->attributes, param, type, NULL) == NMO_OK;
}

TEST(physics_ivp, a_crate_falls_onto_the_floor_and_is_pushed)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t floor = box(&f, "Floor", 0.0f, 0.0f, 0.0f, 10.0f, 0.5f, 10.0f);
    nmo_object_id_t crate = box(&f, "Crate", 0.0f, 5.0f, 0.0f, 0.5f, 0.5f, 0.5f);
    ASSERT_TRUE(floor != 0 && crate != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    ASSERT_TRUE(physicalize(&f, floor, true, "Floor") != 0);
    ASSERT_TRUE(physicalize(&f, crate, false, "Crate") != 0);
    /* A push along X once it has landed (frame 300) */
    nmo_object_id_t impulse = fixture_block(&f, GUID_IMPULSE, "Push");
    ASSERT_TRUE(impulse != 0 && fixture_target(&f, impulse) != 0);
    fixture_input_int(&f, fixture_target(&f, impulse), (int32_t)crate);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, impulse, 0), 300);
    const float direction[3] = {1.0f, 0.0f, 0.0f}, strength = 2.0f;
    fixture_input_int(&f, BLOCK_PIN(&f, impulse, 1), (int32_t)crate); /* at its own center */
    fixture_input_value(&f, BLOCK_PIN(&f, impulse, 2), direction, sizeof(direction));
    fixture_input_value(&f, BLOCK_PIN(&f, impulse, 4), &strength, sizeof(strength));
    fixture_commit(&f, NULL);
    nmo_physics_ivp_t *physics = NULL;
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach(f.engine, &physics));

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    for (int frame = 0; frame < 300; frame++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1000.0f / 60.0f));
    }
    /* On the floor's top (0.5), its half size above it (and IVP's collision gap), near where
     * it fell: the impact turns it a little before it settles, level */
    float m[16];
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, crate, m));
    ASSERT_FLOAT_EQ(1.0f, m[13], 0.05f);
    ASSERT_FLOAT_EQ(0.0f, m[12], 0.3f);
    ASSERT_FLOAT_EQ(1.0f, m[0], 0.001f);
    ASSERT_FLOAT_EQ(0.0f, position(&f, floor, 1), 0.0001f); /* fixed */
    float landed = m[12];
    for (int frame = 0; frame < 60; frame++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1000.0f / 60.0f));
    }
    ASSERT_TRUE(position(&f, crate, 0) > landed + 0.2f); /* 2 along X, against the friction */
    ASSERT_FLOAT_EQ(1.0f, position(&f, crate, 1), 0.05f);
    nmo_physics_ivp_detach(physics);
    fixture_end(&f);
}

TEST(physics_ivp, the_newly_awake_child_publishes_before_its_moving_parent)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    const nmo_object_id_t parent = box(&f, "Parent", 0, 0, 0, 1, 1, 1);
    const nmo_object_id_t child = box(&f, "Child", 10, 0, 0, 1, 1, 1);
    ASSERT_TRUE(parent != 0 && child != 0);
    nmo_3dentity_state_t *child_state = (nmo_3dentity_state_t *)fixture_state(&f, child);
    child_state->parent = nmo_ref_from_id(parent);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    const nmo_object_id_t globals = fixture_block(&f, GUID_GLOBALS, "Zero gravity");
    const nmo_object_id_t sleeping_child = physicalize(&f, child, false, "");
    const nmo_object_id_t moving_parent = physicalize_after(&f, parent, false, "", 1);
    const nmo_object_id_t impulse = fixture_block(&f, GUID_IMPULSE, "Move parent");
    const nmo_object_id_t wake = fixture_block(&f, GUID_WAKE_UP, "Wake child");
    ASSERT_TRUE(globals != 0 && sleeping_child != 0 && moving_parent != 0 && impulse != 0 && wake != 0);
    fixture_input_value(&f, BLOCK_PIN(&f, globals, 0), (float[3]){0, 0, 0}, 3u * sizeof(float));
    fixture_link(&f, f.script_in, BLOCK_IN(&f, globals, 0), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, sleeping_child, 5), 1);
    fixture_input_int(&f, fixture_target(&f, impulse), (int32_t)parent);
    fixture_input_value(&f, BLOCK_PIN(&f, impulse, 2), (float[3]){1, 0, 0}, 3u * sizeof(float));
    fixture_link(&f, BLOCK_OUT(&f, moving_parent, 0), BLOCK_IN(&f, impulse, 0), 0);
    fixture_input_int(&f, fixture_target(&f, wake), (int32_t)child);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, wake, 0), 2);
    fixture_commit(&f, NULL);
    ASSERT_EQ(parent, nmo_engine_entity_parent(f.engine, child));

    nmo_physics_ivp_t *physics = NULL;
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach(f.engine, &physics));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 100.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 100.0f));
    const float parent_before = position(&f, parent, 0);
    ASSERT_TRUE(parent_before > 0.01f);
    ASSERT_FLOAT_EQ(10.0f + parent_before, position(&f, child, 0), 0.0001f);

    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 100.0f));
    const float parent_delta = position(&f, parent, 0) - parent_before;
    ASSERT_TRUE(parent_delta > 0.01f);
    /* NeMo2 publishes the revived child at its simulated X=10, then
       the parent's update carries it for the rest of that frame. */
    ASSERT_FLOAT_EQ(10.0f + parent_delta, position(&f, child, 0), 0.0001f);
    nmo_physics_ivp_detach(physics);
    fixture_end(&f);
}

TEST(physics_ivp, a_light_crate_floats_in_a_buoyancy_pool)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    /* The pool's water below y = 0; the surface's points ordered so its normal points down */
    nmo_object_id_t pool = box(&f, "Pool", 0.0f, -5.0f, 0.0f, 10.0f, 5.0f, 10.0f);
    nmo_object_id_t crate = box(&f, "Crate", 0.0f, 3.0f, 0.0f, 0.5f, 0.5f, 0.5f);
    nmo_object_id_t p0 = box(&f, "P0", 0.0f, 0.0f, 0.0f, 0.1f, 0.1f, 0.1f);
    nmo_object_id_t p1 = box(&f, "P1", 0.0f, 0.0f, 1.0f, 0.1f, 0.1f, 0.1f);
    nmo_object_id_t p2 = box(&f, "P2", 1.0f, 0.0f, 0.0f, 0.1f, 0.1f, 0.1f);
    ASSERT_TRUE(pool != 0 && crate != 0 && p0 != 0 && p1 != 0 && p2 != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    ASSERT_TRUE(physicalize(&f, pool, true, "Pool") != 0);
    nmo_object_id_t crate_block = physicalize(&f, crate, false, "Crate");
    ASSERT_TRUE(crate_block != 0);
    const float mass = 100.0f; /* a tenth of the water it can push away */
    fixture_input_value(&f, BLOCK_PIN(&f, crate_block, 3), &mass, sizeof(mass));
    nmo_object_id_t buoyancy = fixture_block(&f, GUID_BUOYANCY, "Buoyancy");
    ASSERT_TRUE(buoyancy != 0 && fixture_target(&f, buoyancy) != 0);
    fixture_input_int(&f, fixture_target(&f, buoyancy), (int32_t)pool);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, buoyancy, 0), 0);
    const nmo_object_id_t points[5] = {p0, p1, p2, p0, p2};
    for (size_t i = 0; i < 5; i++) {
        fixture_input_int(&f, BLOCK_PIN(&f, buoyancy, i), (int32_t)points[i]);
    }
    const float still = 0.0f;
    fixture_input_value(&f, BLOCK_PIN(&f, buoyancy, 5), &still, sizeof(still));
    /* Frame 600: the crate leaves the physics while in the water; frame 610: Physics Reset with
       the pool's buoyancy in place */
    nmo_object_id_t unphysicalize = fixture_block(&f, GUID_PHYSICALIZE, "Unphysicalize");
    nmo_object_id_t reset = fixture_block(&f, GUID_RESET, "Reset");
    ASSERT_TRUE(unphysicalize != 0 && fixture_target(&f, unphysicalize) != 0 && reset != 0);
    fixture_input_int(&f, fixture_target(&f, unphysicalize), (int32_t)crate);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, unphysicalize, 1), 600);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, reset, 0), 610);
    fixture_commit(&f, NULL);
    nmo_physics_ivp_t *physics = NULL;
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach(f.engine, &physics));

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    float lowest = 3.0f;
    for (int frame = 0; frame < 600; frame++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1000.0f / 60.0f));
        float y = position(&f, crate, 1);
        lowest = y < lowest ? y : lowest;
    }
    /* It went into the water (the pool is a phantom), then came up: about a tenth under */
    ASSERT_TRUE(lowest < 0.4f);
    ASSERT_FLOAT_EQ(0.4f, position(&f, crate, 1), 0.15f);
    ASSERT_FLOAT_EQ(-5.0f, position(&f, pool, 1), 0.0001f);
    for (int frame = 0; frame < 20; frame++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1000.0f / 60.0f));
    }
    ASSERT_FALSE(nmo_engine_physics_object(f.engine, crate, NULL));
    ASSERT_EQ(0, nmo_engine_physics_object_count(f.engine));
    nmo_physics_ivp_detach(physics);
    fixture_end(&f);
}

TEST(physics_ivp, a_reset_rebuilds_named_collision_shapes_from_new_geometry)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t old_floor = box(&f, "Thin floor", 0, 0, 0, 10, 0.5f, 10);
    nmo_object_id_t new_floor = box(&f, "Thick floor", 0, 0, 0, 10, 2.0f, 10);
    nmo_object_id_t crate = box(&f, "Crate", 0, 5, 0, 0.5f, 0.5f, 0.5f);
    ASSERT_TRUE(old_floor != 0 && new_floor != 0 && crate != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    ASSERT_TRUE(physicalize(&f, old_floor, true, "Floor surface") != 0);
    nmo_object_id_t reset = fixture_block(&f, GUID_RESET, "Reset");
    ASSERT_TRUE(reset != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, reset, 0), 1);
    ASSERT_TRUE(physicalize_after(&f, new_floor, true, "Floor surface", 2) != 0);
    ASSERT_TRUE(physicalize_after(&f, crate, false, "Crate surface", 2) != 0);
    fixture_commit(&f, NULL);
    nmo_physics_ivp_t *physics = NULL;
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach(f.engine, &physics));

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1000.0f / 60.0f));
    ASSERT_TRUE(nmo_engine_physics_object(f.engine, old_floor, NULL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1000.0f / 60.0f));
    ASSERT_EQ(0, nmo_engine_physics_object_count(f.engine));
    for (int frame = 0; frame < 240; frame++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1000.0f / 60.0f));
    }
    ASSERT_TRUE(nmo_engine_physics_object(f.engine, new_floor, NULL));
    ASSERT_FLOAT_EQ(2.5f, position(&f, crate, 1), 0.05f);
    nmo_physics_ivp_detach(physics);
    fixture_end(&f);
}

TEST(physics_ivp, clearing_a_named_surface_rebuilds_its_automatic_mass_center)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    const char *names[] = {"Original", "Cached", "Rebuilt"};
    const uint32_t creation[] = {0, 1, 11}, removal[] = {1, 10};
    nmo_object_id_t bodies[3], blocks[3];
    for (size_t i = 0; i < 3; i++) {
        bodies[i] = box(&f, names[i], 0, 0, 0, 1, 1, 1);
        ASSERT_TRUE(bodies[i] != 0);
        const nmo_3dentity_state_t *entity = fixture_state(&f, bodies[i]);
        nmo_mesh_state_t *mesh = (nmo_mesh_state_t *)fixture_state(&f, nmo_ref_runtime_id(&entity->current_mesh));
        const float center = i == 0 ? 1.0f : 5.0f;
        for (uint32_t v = 0; v < 8; v++) mesh->vertices[v].position.y += center;
    }
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    const nmo_object_id_t globals = fixture_block(&f, GUID_GLOBALS, "Zero gravity");
    const nmo_object_id_t clear = fixture_block(&f, GUID_DELETE_SURFACES, "DeleteCollisionSurfaces");
    ASSERT_TRUE(globals != 0 && clear != 0);
    fixture_input_value(&f, BLOCK_PIN(&f, globals, 0), (float[3]){0, 0, 0}, 3u * sizeof(float));
    fixture_link(&f, f.script_in, BLOCK_IN(&f, globals, 0), 0);
    for (size_t i = 0; i < 3; i++) {
        blocks[i] = physicalize_after(&f, bodies[i], false, "Shared", creation[i]);
        ASSERT_TRUE(blocks[i] != 0);
        fixture_input_int(&f, BLOCK_PIN(&f, blocks[i], 5), 1);
        fixture_input_int(&f, BLOCK_PIN(&f, blocks[i], 6), 0);
        if (i < 2) {
            const nmo_object_id_t remove = fixture_block(&f, GUID_PHYSICALIZE, "Unphysicalize");
            ASSERT_TRUE(remove != 0);
            fixture_input_int(&f, fixture_target(&f, remove), (int32_t)bodies[i]);
            fixture_link(&f, f.script_in, BLOCK_IN(&f, remove, 1), removal[i]);
        }
        if (i == 0) continue;
        const nmo_object_id_t impulse = fixture_block(&f, GUID_IMPULSE, "Push through core");
        ASSERT_TRUE(impulse != 0);
        fixture_input_int(&f, fixture_target(&f, impulse), (int32_t)bodies[i]);
        const float point[3] = {1, i == 1 ? 1.0f : 5.0f, 0};
        fixture_input_value(&f, BLOCK_PIN(&f, impulse, 0), point, sizeof(point));
        fixture_input_value(&f, BLOCK_PIN(&f, impulse, 2), (float[3]){1, 0, 0}, 3u * sizeof(float));
        fixture_link(&f, BLOCK_OUT(&f, blocks[i], 0), BLOCK_IN(&f, impulse, 0), 0);
    }
    fixture_link(&f, BLOCK_OUT(&f, blocks[0], 0), BLOCK_IN(&f, clear, 0), 0);
    fixture_commit(&f, NULL);
    nmo_physics_ivp_t *physics = NULL;
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach(f.engine, &physics));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));

    for (uint32_t frame = 0; frame < removal[1]; frame++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    }
    /* The replacement kept the request waiting, reusing the original center Y=1. */
    float pose[16];
    ASSERT_TRUE(nmo_engine_physics_object(f.engine, bodies[1], NULL));
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, bodies[1], pose));
    ASSERT_TRUE(pose[12] > 0.1f);
    ASSERT_FLOAT_EQ(0.0f, pose[1], 0.0001f);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(0u, nmo_engine_physics_object_count(f.engine));
    for (int frame = 0; frame < 10; frame++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    }
    /* Once the pending clear ran, the same name took the rebuilt center Y=5. */
    ASSERT_TRUE(nmo_engine_physics_object(f.engine, bodies[2], NULL));
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, bodies[2], pose));
    ASSERT_TRUE(pose[12] > 0.1f);
    ASSERT_FLOAT_EQ(0.0f, pose[1], 0.0001f);
    nmo_physics_ivp_detach(physics);
    fixture_end(&f);
}

/* A landing is heard after the impact, with its speed (event_post_collision): the hit sounds'
   PhysicsCollDetection blocks need it over their Min Speed */
TEST(physics_ivp, a_landing_is_heard_with_its_speed)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t floor = box(&f, "Floor", 0.0f, 0.0f, 0.0f, 10.0f, 0.5f, 10.0f);
    nmo_object_id_t crate = box(&f, "Crate", 0.0f, 5.0f, 0.0f, 0.5f, 0.5f, 0.5f);
    ASSERT_TRUE(floor != 0 && crate != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    ASSERT_TRUE(physicalize(&f, floor, true, "Floor") != 0);
    ASSERT_TRUE(physicalize(&f, crate, false, "Crate") != 0);
    nmo_object_id_t detect = fixture_block(&f, GUID_COLL_DETECTION, "Detect");
    nmo_object_id_t hit = fixture_block(&f, GUID_NOP, "Hit");
    ASSERT_TRUE(detect != 0 && hit != 0 && fixture_target(&f, detect) != 0);
    fixture_input_int(&f, fixture_target(&f, detect), (int32_t)crate);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, detect, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, detect, 0), BLOCK_IN(&f, hit, 0), 0);
    const float min_speed = 1.0f, max_speed = 20.0f, sleep = 0.1f;
    fixture_input_value(&f, BLOCK_PIN(&f, detect, 0), &min_speed, sizeof(min_speed));
    fixture_input_value(&f, BLOCK_PIN(&f, detect, 1), &max_speed, sizeof(max_speed));
    fixture_input_value(&f, BLOCK_PIN(&f, detect, 2), &sleep, sizeof(sleep));
    fixture_commit(&f, NULL);
    nmo_physics_ivp_t *physics = NULL;
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach(f.engine, &physics));

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    for (int frame = 0; frame < 120 && runs(&f, hit) == 0; frame++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1000.0f / 60.0f));
    }
    /* The first impact: falling about 4 under gravity 9.81, about 8.5 m/s, 0.43 of the range */
    ASSERT_EQ(1u, runs(&f, hit));
    uint32_t other = 0;
    float speed = 0.0f;
    read_value(&f, BLOCK_POUT(&f, detect, 0), &other, sizeof(other));
    read_value(&f, BLOCK_POUT(&f, detect, 1), &speed, sizeof(speed));
    ASSERT_EQ(floor, other);
    ASSERT_TRUE(speed > 0.3f && speed < 0.5f);
    nmo_physics_ivp_detach(physics);
    fixture_end(&f);
}

TEST(physics_ivp, removing_the_other_body_ends_a_continuous_contact)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t floor = box(&f, "Floor", 0, 0, 0, 10, 0.5f, 10);
    nmo_object_id_t crate = box(&f, "Crate", 0, 5, 0, 0.5f, 0.5f, 0.5f);
    ASSERT_TRUE(floor != 0 && crate != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    ASSERT_TRUE(int_attribute(&f, "Continuous Contact ID", crate, 1));
    ASSERT_TRUE(physicalize(&f, floor, true, "Floor") != 0);
    ASSERT_TRUE(physicalize(&f, crate, false, "Crate") != 0);
    nmo_object_id_t contact = fixture_block(&f, GUID_CONTINUOUS_CONTACT, "Floor contact");
    nmo_object_id_t remove = fixture_block(&f, GUID_PHYSICALIZE, "Unphysicalize crate");
    nmo_object_id_t on = fixture_block(&f, GUID_NOP, "Contact on");
    nmo_object_id_t off = fixture_block(&f, GUID_NOP, "Contact off");
    ASSERT_TRUE(contact != 0 && remove != 0 && on != 0 && off != 0);
    fixture_input_int(&f, fixture_target(&f, contact), (int32_t)floor);
    fixture_input_int(&f, fixture_target(&f, remove), (int32_t)crate);
    fixture_input_value(&f, BLOCK_PIN(&f, contact, 0), &(float){0.0f}, sizeof(float));
    fixture_input_value(&f, BLOCK_PIN(&f, contact, 1), &(float){0.0f}, sizeof(float));
    fixture_link(&f, f.script_in, BLOCK_IN(&f, contact, 0), 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, remove, 1), 180);
    fixture_link(&f, BLOCK_OUT(&f, contact, 0), BLOCK_IN(&f, on, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, contact, 1), BLOCK_IN(&f, off, 0), 0);
    fixture_commit(&f, NULL);
    nmo_physics_ivp_t *physics = NULL;
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach(f.engine, &physics));

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    for (int frame = 0; frame < 180; frame++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1000.0f / 60.0f));
    }
    ASSERT_TRUE(runs(&f, on) > 0);
    ASSERT_EQ(runs(&f, off) + 1u, runs(&f, on));
    ASSERT_TRUE(nmo_engine_physics_object(f.engine, crate, NULL));
    for (int frame = 0; frame < 10; frame++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1000.0f / 60.0f));
    }
    ASSERT_EQ(runs(&f, on), runs(&f, off));
    ASSERT_TRUE(nmo_engine_physics_object(f.engine, floor, NULL));
    ASSERT_FALSE(nmo_engine_physics_object(f.engine, crate, NULL));
    nmo_physics_ivp_detach(physics);
    fixture_end(&f);
}

static void assert_offset_ball_collisions(int32_t ball_count)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t support = box(&f, "Support", 0, 0, 0, 0.1f, 0.1f, 0.1f);
    nmo_object_id_t left = box(&f, "Left", -4, 4, 0, 0.2f, 0.2f, 0.2f);
    nmo_object_id_t right = box(&f, "Right", 4, 4, 0, 0.2f, 0.2f, 0.2f);
    ASSERT_TRUE(support != 0 && left != 0 && right != 0);
    ((nmo_3dentity_state_t *)fixture_state(&f, support))->world_matrix[0] = 2.0f;
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t block = physicalize(&f, support, true, "Support");
    ASSERT_TRUE(block != 0);
    ASSERT_TRUE(physicalize(&f, left, false, "Boxes") != 0);
    ASSERT_TRUE(physicalize(&f, right, false, "Boxes") != 0);
    const float centers[2][3] = {{-2.0f, 0, 0}, {2.0f, 0, 0}};
    const float radii[] = {0.75f, 1.25f};
    for (int32_t i = 0; i < ball_count; i++) {
        nmo_object_id_t center = 0, radius = 0;
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, block, NMO_SCRIPT_EDIT_PARAM_IN,
                                                        CKPGUID_VECTOR, "Ball Position", &center));
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, block, NMO_SCRIPT_EDIT_PARAM_IN,
                                                        CKPGUID_FLOAT, "Ball Radius", &radius));
        fixture_input_value(&f, center, centers[i], sizeof(centers[i]));
        fixture_input_value(&f, radius, &radii[i], sizeof(radii[i]));
    }
    const nmo_object_id_t targets[] = {left, right};
    nmo_object_id_t detection[2], hit[2];
    for (size_t i = 0; i < 2; i++) {
        detection[i] = fixture_block(&f, GUID_COLL_DETECTION, "Observe impact");
        hit[i] = fixture_block(&f, GUID_NOP, "Hit");
        ASSERT_TRUE(detection[i] != 0 && hit[i] != 0);
        fixture_input_int(&f, fixture_target(&f, detection[i]), (int32_t)targets[i]);
        fixture_input_value(&f, BLOCK_PIN(&f, detection[i], 0), &(float){0.0f}, sizeof(float));
        fixture_input_value(&f, BLOCK_PIN(&f, detection[i], 1), &(float){20.0f}, sizeof(float));
        fixture_link(&f, f.script_in, BLOCK_IN(&f, detection[i], 0), 0);
        fixture_link(&f, BLOCK_OUT(&f, detection[i], 0), BLOCK_IN(&f, hit[i], 0), 0);
    }
    fixture_commit(&f, NULL);
    const nmo_behavior_state_t *behavior = fixture_state(&f, block);
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine,
        nmo_behavior_ref_array_get_id(&behavior->local_parameters, 1), &ball_count, sizeof(ball_count)));

    nmo_physics_ivp_t *physics = NULL;
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach(f.engine, &physics));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    for (int frame = 0; frame < 75; frame++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1000.0f / 60.0f));
    }
    nmo_engine_physics_object_t object;
    ASSERT_TRUE(nmo_engine_physics_object(f.engine, support, &object));
    ASSERT_EQ(NMO_ENGINE_PHYSICS_COMPOUND_BALLS, object.shape);
    const nmo_engine_physics_ball_t *balls = NULL;
    ASSERT_EQ(ball_count, nmo_engine_physics_balls(f.engine, support, &balls));
    for (int32_t i = 0; i < ball_count; i++) {
        ASSERT_FLOAT_EQ(centers[i][0], balls[i].center[0], 0.0f);
        ASSERT_FLOAT_EQ(radii[i], balls[i].radius, 0.0f);
        ASSERT_TRUE(runs(&f, hit[i]) > 0);
        uint32_t other = 0;
        float point[3];
        read_value(&f, BLOCK_POUT(&f, detection[i], 0), &other, sizeof(other));
        read_value(&f, BLOCK_POUT(&f, detection[i], 3), point, sizeof(point));
        ASSERT_EQ(support, other);
        ASSERT_FLOAT_EQ(2.0f * centers[i][0], point[0], 0.4f);
        ASSERT_FLOAT_EQ(radii[i], point[1], 0.15f);
    }
    if (ball_count == 1) ASSERT_EQ(0u, runs(&f, hit[1]));
    nmo_physics_ivp_detach(physics);
    fixture_end(&f);
}

TEST(physics_ivp, both_offset_balls_collide_at_their_scaled_centers)
{
    assert_offset_ball_collisions(2);
}

TEST(physics_ivp, a_single_offset_ball_collides_at_its_scaled_center)
{
    assert_offset_ball_collisions(1);
}

TEST(physics_ivp, a_moving_body_retains_its_initial_world_scale)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t parent = box(&f, "Parent", 0, 0, 0, 0.1f, 0.1f, 0.1f);
    nmo_object_id_t body = box(&f, "Falling", 0, 5, 0, 0.1f, 0.1f, 0.1f);
    ASSERT_TRUE(parent != 0 && body != 0);
    ((nmo_3dentity_state_t *)fixture_state(&f, parent))->world_matrix[0] = 2.0f;
    nmo_3dentity_state_t *body_state = fixture_state(&f, body);
    body_state->parent = nmo_ref_from_id(parent);
    body_state->world_matrix[0] = 2.0f;
    body_state->world_matrix[5] = 3.0f;
    body_state->world_matrix[10] = 4.0f;
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    ASSERT_TRUE(physicalize(&f, body, false, "") != 0);
    fixture_commit(&f, NULL);
    nmo_physics_ivp_t *physics = NULL;
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach(f.engine, &physics));

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    for (int frame = 0; frame < 30; frame++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1000.0f / 60.0f));
    }
    float world[16], local[16];
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, body, world));
    ASSERT_TRUE(nmo_engine_entity_local_matrix(f.engine, body, local));
    ASSERT_TRUE(world[13] < 4.5f);
    ASSERT_FLOAT_EQ(2.0f, world[0], 0.0001f);
    ASSERT_FLOAT_EQ(3.0f, world[5], 0.0001f);
    ASSERT_FLOAT_EQ(4.0f, world[10], 0.0001f);
    ASSERT_FLOAT_EQ(1.0f, local[0], 0.0001f);
    nmo_physics_ivp_detach(physics);
    fixture_end(&f);
}

TEST(physics_ivp, ball_joint_aligns_two_anchors_on_rotated_bodies)
{
    for (int32_t two_anchors = 0; two_anchors <= 1; two_anchors++) {
        engine_fixture_t f;
        fixture_begin_document(&f);
        nmo_object_id_t reference = box(&f, "Fixed", 1, 0, 0, 0.1f, 0.1f, 0.1f);
        nmo_object_id_t attached = box(&f, "Attached", 5, 1, 0, 0.1f, 0.1f, 0.1f);
        ASSERT_TRUE(reference != 0 && attached != 0);
        nmo_3dentity_state_t *state = fixture_state(&f, reference);
        state->world_matrix[0] = state->world_matrix[5] = 0.0f;
        state->world_matrix[1] = 1.0f;
        state->world_matrix[4] = -1.0f;
        f.script_id = fixture_add_script(&f, "Script", &f.script_in);
        fixture_begin_edit(&f);
        nmo_object_id_t globals = fixture_block(&f, GUID_GLOBALS, "Zero gravity");
        ASSERT_TRUE(globals != 0);
        const float zero[3] = {0};
        fixture_input_value(&f, BLOCK_PIN(&f, globals, 0), zero, sizeof(zero));
        fixture_link(&f, f.script_in, BLOCK_IN(&f, globals, 0), 0);
        ASSERT_TRUE(physicalize(&f, reference, true, "") != 0);
        ASSERT_TRUE(physicalize(&f, attached, false, "") != 0);
        nmo_object_id_t joint = fixture_block(&f, GUID_BALL_JOINT, "Ball Joint");
        ASSERT_TRUE(joint != 0);
        fixture_input_int(&f, fixture_target(&f, joint), (int32_t)reference);
        fixture_input_int(&f, BLOCK_PIN(&f, joint, 0), (int32_t)attached);
        const float anchor[3] = {1, 0, 0};
        fixture_input_value(&f, BLOCK_PIN(&f, joint, 1), anchor, sizeof(anchor));
        fixture_input_int(&f, BLOCK_PIN(&f, joint, 2), (int32_t)reference);
        nmo_object_id_t point = 0, frame = 0;
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, joint, NMO_SCRIPT_EDIT_PARAM_IN,
                                                       CKPGUID_VECTOR, "Position 2", &point));
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, joint, NMO_SCRIPT_EDIT_PARAM_IN,
                                                       CKPGUID_3DENTITY, "Referential 2", &frame));
        fixture_input_value(&f, point, zero, sizeof(zero));
        fixture_input_int(&f, frame, (int32_t)attached);
        fixture_link(&f, f.script_in, BLOCK_IN(&f, joint, 0), 1);
        fixture_commit(&f, NULL);
        const nmo_behavior_state_t *behavior = fixture_state(&f, joint);
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine,
            nmo_behavior_ref_array_get_id(&behavior->local_parameters, 1), &two_anchors, sizeof(two_anchors)));
        nmo_physics_ivp_t *physics = NULL;
        ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach(f.engine, &physics));
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        for (int step = 0; step < 60; step++) {
            ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1000.0f / 60.0f));
        }
        ASSERT_EQ(1, nmo_engine_physics_constraint_count(f.engine));
        ASSERT_FLOAT_EQ(two_anchors ? 1.0f : 5.0f, position(&f, attached, 0), 0.1f);
        ASSERT_FLOAT_EQ(1.0f, position(&f, attached, 1), 0.1f);
        ASSERT_FLOAT_EQ(0.0f, position(&f, attached, 2), 0.1f);
        nmo_physics_ivp_detach(physics);
        fixture_end(&f);
    }
}

TEST(physics_ivp, recreating_a_body_does_not_restore_its_force)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t body = box(&f, "Crate", 0, 0, 0, 0.1f, 0.1f, 0.1f);
    ASSERT_TRUE(body != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    ASSERT_TRUE(physicalize(&f, body, false, "") != 0);
    ASSERT_TRUE(physicalize_after(&f, body, false, "", 10) != 0);
    nmo_object_id_t force = fixture_block(&f, GUID_FORCE, "Force");
    nmo_object_id_t remove = fixture_block(&f, GUID_PHYSICALIZE, "Unphysicalize");
    ASSERT_TRUE(force != 0 && remove != 0);
    fixture_input_int(&f, fixture_target(&f, force), (int32_t)body);
    fixture_input_int(&f, fixture_target(&f, remove), (int32_t)body);
    const float direction[3] = {1.0f, 0.0f, 0.0f};
    fixture_input_value(&f, BLOCK_PIN(&f, force, 2), direction, sizeof(direction));
    fixture_link(&f, f.script_in, BLOCK_IN(&f, force, 0), 1);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, remove, 1), 9);
    fixture_commit(&f, NULL);

    nmo_physics_ivp_t *physics = NULL;
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach(f.engine, &physics));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    for (int step = 0; step < 9; step++) ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_TRUE(position(&f, body, 0) > 0.01f);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_FALSE(nmo_engine_physics_object(f.engine, body, NULL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_TRUE(nmo_engine_physics_object(f.engine, body, NULL));
    float x = position(&f, body, 0);
    for (int step = 0; step < 30; step++) ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_FLOAT_EQ(x, position(&f, body, 0), 0.001f);
    nmo_physics_ivp_detach(physics);
    fixture_end(&f);
}

static void assert_impulse_uses_the_simulated_core_pose(bool automatic)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t body = box(&f, "Body", 0, 0, 0, 0.5f, 0.5f, 0.5f);
    ASSERT_TRUE(body != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t globals = fixture_block(&f, GUID_GLOBALS, "Zero gravity");
    nmo_object_id_t physical = physicalize(&f, body, false, "Body");
    nmo_object_id_t impulse = fixture_block(&f, GUID_IMPULSE, "Core impulse");
    ASSERT_TRUE(globals != 0 && physical != 0 && impulse != 0);
    fixture_input_value(&f, BLOCK_PIN(&f, globals, 0), (float[3]){0, 0, 0}, 3u * sizeof(float));
    fixture_link(&f, f.script_in, BLOCK_IN(&f, globals, 0), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, physical, 7), automatic);
    if (automatic) {
        nmo_object_id_t center = 0, radius = 0;
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, physical, NMO_SCRIPT_EDIT_PARAM_IN,
                                                        CKPGUID_VECTOR, "Ball Position", &center));
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, physical, NMO_SCRIPT_EDIT_PARAM_IN,
                                                        CKPGUID_FLOAT, "Ball Radius", &radius));
        fixture_input_value(&f, center, (float[3]){0, 1, 0}, 3u * sizeof(float));
        fixture_input_value(&f, radius, &(float){0.5f}, sizeof(float));
    }
    fixture_input_int(&f, fixture_target(&f, impulse), (int32_t)body);
    fixture_input_value(&f, BLOCK_PIN(&f, impulse, 0), (float[3]){1, 0, 0}, 3u * sizeof(float));
    fixture_input_int(&f, BLOCK_PIN(&f, impulse, 1), (int32_t)body);
    const float direction[3] = {automatic ? 6.0f : 1.0f, automatic ? 8.0f : 0.0f, 0};
    fixture_input_value(&f, BLOCK_PIN(&f, impulse, 2), direction, sizeof(direction));
    fixture_input_value(&f, BLOCK_PIN(&f, impulse, 4), &(float){5.0f}, sizeof(float));
    fixture_link(&f, f.script_in, BLOCK_IN(&f, impulse, 0), 1);
    fixture_commit(&f, NULL);
    const nmo_behavior_state_t *state = fixture_state(&f, physical);
    ASSERT_NOT_NULL(state);
    if (automatic) {
        const nmo_object_id_t balls = nmo_behavior_ref_array_get_id(&state->local_parameters, 1);
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, balls, &(int32_t){1}, sizeof(int32_t)));
        const nmo_behavior_state_t *impulse_state = fixture_state(&f, impulse);
        ASSERT_NOT_NULL(impulse_state);
        const nmo_object_id_t two_points = nmo_behavior_ref_array_get_id(&impulse_state->local_parameters, 0);
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, two_points, &(int32_t){1}, sizeof(int32_t)));
    } else {
        const nmo_object_id_t shift = nmo_behavior_ref_array_get_id(&state->local_parameters, 3);
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, shift, (float[3]){0, 1, 0},
                                                     3u * sizeof(float)));
    }
    nmo_physics_ivp_t *physics = NULL;
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach(f.engine, &physics));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    nmo_engine_physics_object_t desc;
    ASSERT_TRUE(nmo_engine_physics_object(f.engine, body, &desc));
    ASSERT_EQ(automatic, desc.automatic_mass_center);
    ASSERT_EQ(automatic ? NMO_ENGINE_PHYSICS_COMPOUND_BALLS : NMO_ENGINE_PHYSICS_POLYGON, desc.shape);
    /* Change the entity transform between steps. The physical object's X
     * axis still lies along world X. In two-point mode, the direction is
     * the entity-space first point in world space (4, 8, 0) toward (6, 8, 0). */
    const float rotated[16] = {0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1, 0, 4, 7, 0, 1};
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, body, rotated, false));
    for (int frame = 1; frame < 30; frame++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    }
    float world[16];
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, body, world));
    ASSERT_TRUE(world[12] > 0.1f);
    ASSERT_FLOAT_EQ(0.0f, world[13], 0.0001f);
    ASSERT_FLOAT_EQ(0.0f, world[1], 0.0001f);
    ASSERT_FLOAT_EQ(0.0f, world[4], 0.0001f);
    nmo_physics_ivp_detach(physics);
    fixture_end(&f);
}

TEST(physics_ivp, a_self_referential_impulse_uses_the_simulated_core_pose)
{
    assert_impulse_uses_the_simulated_core_pose(false);
}

TEST(physics_ivp, a_two_point_impulse_uses_the_simulated_automatic_center)
{
    assert_impulse_uses_the_simulated_core_pose(true);
}

TEST(physics_ivp, an_external_force_anchor_is_installed_against_the_simulated_core_pose)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t body = box(&f, "Body", 0, 0, 0, 0.5f, 0.5f, 0.5f);
    ASSERT_TRUE(body != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t globals = fixture_block(&f, GUID_GLOBALS, "Zero gravity");
    nmo_object_id_t physical = physicalize(&f, body, false, "Body");
    nmo_object_id_t force = fixture_block(&f, GUID_FORCE, "Force at external point");
    ASSERT_TRUE(globals != 0 && physical != 0 && force != 0);
    fixture_input_value(&f, BLOCK_PIN(&f, globals, 0), (float[3]){0, 0, 0}, 3u * sizeof(float));
    fixture_link(&f, f.script_in, BLOCK_IN(&f, globals, 0), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, physical, 7), 0);
    fixture_input_int(&f, fixture_target(&f, force), (int32_t)body);
    fixture_input_value(&f, BLOCK_PIN(&f, force, 0), (float[3]){1, 0, 0}, 3u * sizeof(float));
    fixture_input_int(&f, BLOCK_PIN(&f, force, 1), (int32_t)f.owner_id);
    fixture_input_value(&f, BLOCK_PIN(&f, force, 2), (float[3]){1, 0, 0}, 3u * sizeof(float));
    fixture_link(&f, f.script_in, BLOCK_IN(&f, force, 0), 1);
    fixture_commit(&f, NULL);
    const nmo_behavior_state_t *state = fixture_state(&f, physical);
    const nmo_object_id_t shift = nmo_behavior_ref_array_get_id(&state->local_parameters, 3);
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, shift, (float[3]){0, 1, 0},
                                                 3u * sizeof(float)));
    nmo_physics_ivp_t *physics = NULL;
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach(f.engine, &physics));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    /* The reference resolves to (1, 1, 0), along the simulated core's X axis. */
    const float reference[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 1, 0, 1};
    const float rotated[16] = {0, 2, 0, 0, -3, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, f.owner_id, reference, false));
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, body, rotated, false));
    for (int frame = 1; frame < 30; frame++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    }
    float world[16];
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, body, world));
    ASSERT_TRUE(world[12] > 0.1f);
    ASSERT_FLOAT_EQ(0.0f, world[1], 0.0001f);
    ASSERT_FLOAT_EQ(0.0f, world[4], 0.0001f);
    nmo_physics_ivp_detach(physics);
    fixture_end(&f);
}

TEST(physics_ivp, a_self_referential_force_keeps_its_lever_arm_at_large_coordinates)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t body = box(&f, "Body", 0, 0x1p54f, 0, 0.5f, 0.5f, 0.5f);
    ASSERT_TRUE(body != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t globals = fixture_block(&f, GUID_GLOBALS, "Zero gravity");
    nmo_object_id_t force = fixture_block(&f, GUID_FORCE, "Force at core point");
    ASSERT_TRUE(globals != 0 && force != 0 && physicalize(&f, body, false, "") != 0);
    fixture_input_value(&f, BLOCK_PIN(&f, globals, 0), (float[3]){0, 0, 0}, 3u * sizeof(float));
    fixture_link(&f, f.script_in, BLOCK_IN(&f, globals, 0), 0);
    fixture_input_int(&f, fixture_target(&f, force), (int32_t)body);
    fixture_input_value(&f, BLOCK_PIN(&f, force, 0), (float[3]){0, 1, 0}, 3u * sizeof(float));
    fixture_input_int(&f, BLOCK_PIN(&f, force, 1), (int32_t)body);
    fixture_input_value(&f, BLOCK_PIN(&f, force, 2), (float[3]){1, 0, 0}, 3u * sizeof(float));
    fixture_link(&f, f.script_in, BLOCK_IN(&f, force, 0), 0);
    fixture_commit(&f, NULL);
    nmo_physics_ivp_t *physics = NULL;
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach(f.engine, &physics));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    for (int frame = 0; frame < 4; frame++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    }
    float world[16];
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, body, world));
    ASSERT_TRUE(world[12] > 0.1f);
    ASSERT_TRUE(world[1] < -0.1f);
    nmo_physics_ivp_detach(physics);
    fixture_end(&f);
}

typedef struct physics_test_heap {
    nmo_allocator_t base;
    int before_failure;
    int failures;
} physics_test_heap_t;

static void *allocate_physics_test_memory(void *data, size_t size, size_t alignment)
{
    physics_test_heap_t *heap = data;
    if (heap->before_failure == 0) {
        heap->before_failure = -1;
        heap->failures++;
        return NULL;
    }
    if (heap->before_failure > 0) heap->before_failure--;
    return nmo_alloc(&heap->base, size, alignment);
}

static void free_physics_test_memory(void *data, void *ptr)
{
    physics_test_heap_t *heap = data;
    nmo_free(&heap->base, ptr);
}

TEST(physics_ivp, context_allocator_owns_the_adapter_world_and_cached_mesh)
{
    nmo_allocator_stats_t stats = {0};
    nmo_allocator_tracking_t tracking;
    physics_test_heap_t heap = {
        .base = nmo_allocator_tracking_init(&tracking, nmo_allocator_default(), &stats), .before_failure = -1,
    };
    const nmo_allocator_t allocator = {allocate_physics_test_memory, free_physics_test_memory, &heap};
    engine_fixture_t f;
    fixture_begin_document_with_allocator(&f, &allocator);
    nmo_object_id_t body = box(&f, "Body", 0, 4, 0, 0.5f, 0.5f, 0.5f);
    ASSERT_TRUE(body != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t block = physicalize(&f, body, false, "Cached mesh");
    ASSERT_TRUE(block != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, block, 0), 1);
    fixture_commit(&f, NULL);
    size_t before = stats.total_allocations;
    nmo_physics_ivp_t *physics = NULL;
    heap.before_failure = 0;
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_physics_ivp_attach(f.engine, &physics));
    ASSERT_TRUE(physics == NULL);
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach(f.engine, &physics));
    ASSERT_TRUE(stats.total_allocations > before);
    before = stats.total_allocations;
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_TRUE(stats.total_allocations > before);
    /* Six behavior-layer allocations, then the wrapper and body list,
     * then the first mesh buffer allocated by the IVP adapter. */
    heap.before_failure = 8;
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(2, heap.failures);
    ASSERT_FALSE(nmo_engine_physics_object(f.engine, body, NULL));
    for (int frame = 0; frame < 4; frame++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    }
    ASSERT_TRUE(nmo_engine_physics_object(f.engine, body, NULL));
    ASSERT_TRUE(position(&f, body, 1) < 4.0f);
    before = stats.total_frees;
    nmo_physics_ivp_detach(physics);
    ASSERT_TRUE(stats.total_frees > before);
    ASSERT_FALSE(nmo_engine_physics_object(f.engine, body, NULL));
    fixture_end(&f);
    ASSERT_EQ(0u, stats.current_bytes);
}

TEST(physics_ivp, detaching_a_replaced_adapter_keeps_the_new_world_running)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t body = box(&f, "Crate", 0, 5, 0, 0.1f, 0.1f, 0.1f);
    ASSERT_TRUE(body != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    ASSERT_TRUE(physicalize(&f, body, false, "") != 0);
    fixture_commit(&f, NULL);

    nmo_physics_ivp_t *old = NULL, *replacement = NULL;
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach(f.engine, &old));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    for (int step = 0; step < 10; step++) ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_TRUE(nmo_engine_physics_object(f.engine, body, NULL));
    ASSERT_TRUE(position(&f, body, 1) < 5.0f);

    ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach(f.engine, &replacement));
    ASSERT_FALSE(nmo_engine_physics_object(f.engine, body, NULL));
    nmo_physics_ivp_detach(old);
    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, true, true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_TRUE(nmo_engine_physics_object(f.engine, body, NULL));
    const float y = position(&f, body, 1);
    for (int step = 0; step < 10; step++) ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_TRUE(position(&f, body, 1) < y);

    ASSERT_EQ(NMO_OK, nmo_physics_ivp_try_detach(replacement));
    ASSERT_FALSE(nmo_engine_physics_object(f.engine, body, NULL));
    fixture_end(&f);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(physics_ivp, a_crate_falls_onto_the_floor_and_is_pushed);
REGISTER_TEST(physics_ivp, the_newly_awake_child_publishes_before_its_moving_parent);
REGISTER_TEST(physics_ivp, a_light_crate_floats_in_a_buoyancy_pool);
REGISTER_TEST(physics_ivp, a_reset_rebuilds_named_collision_shapes_from_new_geometry);
REGISTER_TEST(physics_ivp, clearing_a_named_surface_rebuilds_its_automatic_mass_center);
REGISTER_TEST(physics_ivp, a_landing_is_heard_with_its_speed);
REGISTER_TEST(physics_ivp, removing_the_other_body_ends_a_continuous_contact);
REGISTER_TEST(physics_ivp, both_offset_balls_collide_at_their_scaled_centers);
REGISTER_TEST(physics_ivp, a_single_offset_ball_collides_at_its_scaled_center);
REGISTER_TEST(physics_ivp, a_moving_body_retains_its_initial_world_scale);
REGISTER_TEST(physics_ivp, ball_joint_aligns_two_anchors_on_rotated_bodies);
REGISTER_TEST(physics_ivp, recreating_a_body_does_not_restore_its_force);
REGISTER_TEST(physics_ivp, a_self_referential_impulse_uses_the_simulated_core_pose);
REGISTER_TEST(physics_ivp, a_two_point_impulse_uses_the_simulated_automatic_center);
REGISTER_TEST(physics_ivp, an_external_force_anchor_is_installed_against_the_simulated_core_pose);
REGISTER_TEST(physics_ivp, a_self_referential_force_keeps_its_lever_arm_at_large_coordinates);
REGISTER_TEST(physics_ivp, context_allocator_owns_the_adapter_world_and_cached_mesh);
REGISTER_TEST(physics_ivp, detaching_a_replaced_adapter_keeps_the_new_world_running);
TEST_MAIN_END()
