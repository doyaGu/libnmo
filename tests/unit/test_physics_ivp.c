#include "engine_fixture.h"
#include "../../src/physics_ivp/checkpoint.h"
#ifdef NMO_HAS_CHECKPOINTS
#include "../../src/engine/engine_internal.h"
#include "../../src/engine/io/audio/audio_internal.h"
#endif

#include "engine/nmo_physics_ivp.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/builtin/nmo_group_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/nmo_object_edit.h"
#include "object/nmo_ref.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_guids.h"

#define GUID_PHYSICALIZE NMO_GUID(0x7522370e, 0x37ec15ec)
#define GUID_GLOBALS NMO_GUID(0x72af347c, 0x03da71e1)
#define GUID_HINGE NMO_GUID(0x41cd3653, 0x0de60c1d)
#define GUID_SPRING NMO_GUID(0x24a06a3a, 0x07100fce)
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
#define GUID_WAIT_MESSAGE NMO_GUID(0x4587ffee, 0x4587ffdd)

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
    state->vertices = (nmo_vertex_t *)nmo_arena_alloc(nmo_document_internal_arena(f->document),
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
    if (nmo_object_edit_ensure_attribute_manager_entry(nmo_script_edit_document_edit(f->tx), name,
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

TEST(physics_ivp, removing_a_sector_floor_leaves_its_sleeping_crate_asleep)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t floor = box(&f, "Floor", 0, 0, 0, 10, 0.5f, 10);
    nmo_object_id_t crate = box(&f, "Crate", 0, 1.01f, 0, 0.5f, 0.5f, 0.5f);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    ASSERT_TRUE(physicalize(&f, floor, true, "Floor") != 0);
    ASSERT_TRUE(physicalize(&f, crate, false, "Crate") != 0);
    nmo_object_id_t remove = fixture_block(&f, GUID_PHYSICALIZE, "Remove floor");
    ASSERT_TRUE(remove != 0);
    fixture_input_int(&f, fixture_target(&f, remove), (int32_t)floor);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, remove, 1), 360);
    fixture_commit(&f, NULL);
    nmo_physics_ivp_t *physics = NULL;
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach(f.engine, &physics));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    for (int i = 0; i < 360; ++i)
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1000.0f / 60.0f));
    ASSERT_TRUE(nmo_engine_physics_object(f.engine, floor, NULL));
    nmo_physics_ivp_body_state_t before, after;
    ASSERT_TRUE(nmo_physics_ivp_body_state_at(physics, 0, &before));
    if (before.entity != crate) ASSERT_TRUE(nmo_physics_ivp_body_state_at(physics, 1, &before));
    ASSERT_EQ(crate, before.entity);
    ASSERT_EQ(0x08u, before.movement); /* IVP_MT_NOT_SIM */
    for (int i = 0; i < 4; ++i)
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1000.0f / 60.0f));
    ASSERT_FALSE(nmo_engine_physics_object(f.engine, floor, NULL));
    ASSERT_TRUE(nmo_physics_ivp_body_state_at(physics, 0, &after));
    ASSERT_EQ(crate, after.entity);
    ASSERT_EQ(before.movement, after.movement);
    ASSERT_MEM_EQ(before.position, after.position, sizeof(before.position));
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

static void assert_offset_ball_collisions(int32_t ball_count, bool use_region)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
#ifdef NMO_HAS_CHECKPOINTS
    if (use_region) f.region_capacity = 1024u * 1024u;
#else
    (void)use_region;
#endif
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
#ifdef NMO_HAS_CHECKPOINTS
    nmo_ivp_image_t *image = NULL;
    if (use_region) {
        image = nmo_ivp_capture(physics);
        ASSERT_NOT_NULL(image);
        size_t count = nmo_physics_ivp_body_count(physics);
        ASSERT_TRUE(count > 0);
        /* Removing the provider runs BB teardown, including the compound surface. */
        ASSERT_EQ(NMO_OK, nmo_engine_release_physics_provider(f.engine, physics));
        ASSERT_EQ(0u, nmo_physics_ivp_body_count(physics));
        ASSERT_TRUE(nmo_ivp_restore(physics, image));
        ASSERT_EQ(count, nmo_physics_ivp_body_count(physics));
    }
#endif
    nmo_physics_ivp_detach(physics);
    fixture_end(&f);
#ifdef NMO_HAS_CHECKPOINTS
    nmo_ivp_image_destroy(image);
#endif
}

TEST(physics_ivp, both_offset_balls_collide_at_their_scaled_centers)
{
    assert_offset_ball_collisions(2, false);
}

TEST(physics_ivp, a_single_offset_ball_collides_at_its_scaled_center)
{
    assert_offset_ball_collisions(1, false);
}

#ifdef NMO_HAS_CHECKPOINTS
static const char *resolve_checkpoint_asset(void *path, const char *name)
{
    (void)name;
    return path;
}

typedef struct checkpoint_resolver_test {
    nmo_engine_t *world;
    const nmo_engine_checkpoint_t *image;
    nmo_status_t attempted;
} checkpoint_resolver_test_t;

static const char *try_checkpoint_from_resolver(void *user, const char *name)
{
    (void)name;
    checkpoint_resolver_test_t *test = user;
    test->attempted = nmo_engine_checkpoint_restore(test->world, test->image);
    return NULL;
}

TEST(physics_ivp, checkpoint_rejection_preserves_the_live_frame_and_its_resources)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    f.region_capacity = 4u * 1024u * 1024u;
    nmo_object_id_t id = fixture_create(&f, NMO_CID_TEXTURE, "Branch surface");
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit(&f, NULL);
    nmo_engine_checkpoint_t *root = NULL;
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_checkpoint_capture(f.engine, 0, &root));
    const nmo_engine_physics_provider_t unsupported_physics = {.user_data = &f};
    ASSERT_EQ(NMO_OK, nmo_engine_replace_physics_provider(f.engine, &unsupported_physics, NULL));
    ASSERT_EQ(NMO_ERR_NOT_SUPPORTED, nmo_engine_checkpoint_status(f.engine, 0));
    ASSERT_EQ(NMO_ERR_NOT_SUPPORTED,
              nmo_engine_checkpoint_status(f.engine, NMO_ENGINE_CHECKPOINT_HOST_MANAGED));
    ASSERT_EQ(NMO_ERR_NOT_SUPPORTED, nmo_engine_checkpoint_capture(f.engine, 0, &root));
    nmo_physics_ivp_t *physics = NULL;
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach(f.engine, &physics));
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_checkpoint_status(f.engine, 0));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_engine_checkpoint_capture(f.engine, 2u, &root));
    ASSERT_NULL(root);
    eng_texture_t *texture = eng_texture(f.engine, id);
    ASSERT_NOT_NULL(texture);
    ASSERT_TRUE(eng_texture_create(f.engine, texture, 4, 4, 0));
    eng_surface_t *surface = eng_texture_surface(f.engine, texture, 0);
    ASSERT_NOT_NULL(surface);
    surface->rgba[0] = 37;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, 0, &root));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_TRUE(eng_texture_resize(f.engine, texture, 32, 32));
    surface = eng_texture_surface(f.engine, texture, 0);
    ASSERT_NOT_NULL(surface);
    surface->rgba[0] = 91;

    nmo_engine_set_file_resolver(f.engine, resolve_checkpoint_asset, NULL);
    nmo_engine_checkpoint_timings_t timings = {.available = true, .physics_ns = 13};
    ASSERT_EQ(NMO_ERR_NOT_SUPPORTED, nmo_engine_checkpoint_restore_timed(f.engine, root, NULL,
                                                                        &timings));
    ASSERT_FALSE(timings.available);
    ASSERT_EQ(0u, timings.prepare_ns | timings.physics_ns | timings.commit_ns);
    nmo_engine_set_file_resolver(f.engine, NULL, NULL);
    nmo_engine_checkpoint_t *host_image = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, NMO_ENGINE_CHECKPOINT_HOST_MANAGED, &host_image));
    checkpoint_resolver_test_t resolver = {f.engine, host_image, NMO_OK};
    nmo_engine_set_file_resolver(f.engine, try_checkpoint_from_resolver, &resolver);
    ASSERT_EQ(NMO_ERR_FILE_NOT_FOUND, nmo_engine_load(f.engine, "missing.cmo", false, NULL));
    ASSERT_EQ(NMO_ERR_INVALID_STATE, resolver.attempted);
    nmo_engine_set_file_resolver(f.engine, NULL, NULL);
    nmo_engine_checkpoint_destroy(host_image);
    /* Exhaust the last resource reservation after both regions were captured.
     * Restore also needs a pin before it can commit either region. */
    eng_wave_cache_t *cache =
        eng_sounds_desc.checkpoint_shared(f.engine, eng_manager_slot_state(f.engine, ENG_MANAGER_SLOT_SOUNDS));
    ASSERT_NOT_NULL(cache);
    size_t refs = cache->references;
    cache->references = SIZE_MAX;
    nmo_engine_checkpoint_t *failed = root;
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_engine_checkpoint_capture(f.engine, 0, &failed));
    ASSERT_NULL(failed);
    ASSERT_EQ(NMO_ERR_NOMEM, nmo_engine_checkpoint_restore(f.engine, root));
    cache->references = refs;
    ASSERT_EQ(1u, nmo_engine_frame(f.engine));
    ASSERT_EQ(91, surface->rgba[0]);
    ASSERT_EQ(32, surface->width);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, root));
    ASSERT_EQ(0u, nmo_engine_frame(f.engine));
    surface = eng_texture_surface(f.engine, eng_texture(f.engine, id), 0);
    ASSERT_NOT_NULL(surface);
    ASSERT_EQ(4, surface->width);
    ASSERT_EQ(37, surface->rgba[0]);
    nmo_physics_ivp_detach(physics);
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_checkpoint_restore(f.engine, root));
    fixture_end(&f);
    nmo_engine_checkpoint_destroy(root);
}

static void check_parameter_delete_boundary(const nmo_engine_t *engine,
                                            nmo_object_id_t parameter, void *data,
                                            size_t size, void *user) {
    (void)engine;
    (void)parameter;
    (void)data;
    (void)size;
    checkpoint_resolver_test_t *test = user;
    test->attempted = nmo_engine_checkpoint_restore(test->world, test->image);
}

static void check_parameter_copy_boundary(const nmo_engine_t *engine,
                                          nmo_object_id_t destination, void *data,
                                          size_t capacity, nmo_object_id_t source,
                                          const void *value, size_t size, void *user) {
    checkpoint_resolver_test_t *test = user;
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_replace_physics_provider(test->world, NULL, NULL));
    (void)source;
    check_parameter_delete_boundary(engine, destination, data, capacity, user);
    if (size <= capacity) memcpy(data, value, size);
}

static void check_matrix_write_boundary(void *user, nmo_object_id_t id,
                                        const eng_matrix_t *matrix) {
    (void)id;
    (void)matrix;
    checkpoint_resolver_test_t *test = user;
    test->attempted = nmo_engine_checkpoint_restore(test->world, test->image);
}

TEST(physics_ivp, checkpoint_reentry_is_rejected_during_out_of_step_host_callbacks) {
    engine_fixture_t f;
    fixture_begin(&f);
    f.region_capacity = 2u * 1024u * 1024u;
    fixture_commit(&f, NULL);
    checkpoint_resolver_test_t host = {.world = f.engine};
    const nmo_engine_param_delete_hooks_t hooks = {
        .type = CKPGUID_INT, .copy_value = check_parameter_copy_boundary,
        .delete_value = check_parameter_delete_boundary, .user_data = &host
    };
    ASSERT_EQ(NMO_OK, nmo_engine_register_param_delete_hooks(f.engine, &hooks));
    nmo_physics_ivp_t *physics = NULL;
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach(f.engine, &physics));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    nmo_engine_checkpoint_t *root = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(
        f.engine, NMO_ENGINE_CHECKPOINT_HOST_MANAGED, &root));
    host.image = root;
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    int32_t value = 0, expected = 37;
    host.attempted = NMO_OK;
    eng_param_copy_bytes(f.engine, 0, &value, sizeof(value), 0,
                         &expected, sizeof(expected), CKPGUID_INT);
    ASSERT_EQ(NMO_ERR_INVALID_STATE, host.attempted);
    ASSERT_EQ(expected, value);
    host.attempted = NMO_OK;
    eng_notify_value_delete(f.engine, CKPGUID_INT, (uint8_t *)&value, sizeof(value));
    ASSERT_EQ(NMO_ERR_INVALID_STATE, host.attempted);
    float matrix[16];
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, f.owner_id, matrix));
    matrix[12] = 3.0f;
    f.engine->host_world_write_observer =
        (eng_host_world_write_observer_t){check_matrix_write_boundary, &host};
    host.attempted = NMO_OK;
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, f.owner_id, matrix, false));
    ASSERT_EQ(NMO_ERR_INVALID_STATE, host.attempted);
    ASSERT_EQ(1u, nmo_engine_frame(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, root));
    ASSERT_EQ(0u, nmo_engine_frame(f.engine));
    nmo_physics_ivp_detach(physics);
    fixture_end(&f);
    nmo_engine_checkpoint_destroy(root);
}

static int host_checkpoint_block(nmo_engine_block_t *block)
{
    (void)block;
    return NMO_ENGINE_BR_OK;
}

TEST(physics_ivp, sibling_worlds_keep_their_own_portals_waiters_and_registrations)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    f.region_capacity = 4u * 1024u * 1024u;
    nmo_object_id_t first = fixture_create(&f, NMO_CID_PLACE, "First place");
    nmo_object_id_t second = fixture_create(&f, NMO_CID_PLACE, "Second place");
    nmo_object_id_t gate = fixture_create(&f, NMO_CID_SYNCHRO, "Wait for both");
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit(&f, NULL);
    nmo_physics_ivp_t *older = NULL;
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach(f.engine, &older));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));

    nmo_engine_t *world = NULL;
    nmo_physics_ivp_t *physics = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_create_with_region(f.document, NULL, f.region_capacity, &world));
    ASSERT_EQ(NMO_OK, nmo_bb_physics_register(world));
    const nmo_engine_block_desc_t external = {GUID_NOP, "Host callback", host_checkpoint_block, NULL, NULL};
    ASSERT_EQ(NMO_OK, nmo_engine_register_block(world, &external));
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach(world, &physics));
    ASSERT_EQ(NMO_OK, nmo_engine_start(world, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_ERR_NOT_SUPPORTED, nmo_engine_checkpoint_status(world, 0));
    eng_synchro_t *wait = eng_synchro(world, gate);
    ASSERT_NOT_NULL(wait);
    wait->max_waiters = 2;
    ASSERT_FALSE(eng_rendezvous_pass(world, wait, first));
    nmo_engine_checkpoint_t *root = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(world, NMO_ENGINE_CHECKPOINT_HOST_MANAGED, &root));
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_checkpoint_restore(f.engine, root));
    nmo_engine_checkpoint_t *foreign = root;
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_checkpoint_capture_relative(f.engine, root, &foreign));
    ASSERT_NULL(foreign);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));

    /* Both worlds listen to the same type registry. Its intrusive list can
     * change independently of a snapshot when an older sibling goes away. */
    nmo_physics_ivp_detach(older);
    nmo_engine_destroy(f.engine);
    f.engine = NULL;
    for (size_t i = 0; i < 3; ++i) {
        ASSERT_TRUE(eng_place_add_portal(world, first, second, 0));
        ASSERT_EQ(1u, eng_place_portals(world, first)->count);
        ASSERT_TRUE(eng_rendezvous_pass(world, eng_synchro(world, gate), second));
        ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(world, root));
        ASSERT_NULL(world->type_retirement->next);
        ASSERT_EQ(0u, eng_place_portals(world, first)->count);
        wait = eng_synchro(world, gate);
        ASSERT_EQ(1u, wait->arrived.count);
        ASSERT_EQ(first, NMO_ARRAY_DATA(nmo_object_id_t, &wait->arrived)[0]);
        ASSERT_EQ(0u, wait->passed.count);
    }
    nmo_physics_ivp_detach(physics);
    nmo_engine_destroy(world);
    nmo_engine_checkpoint_destroy(root);
    fixture_end(&f);
}

TEST(physics_ivp, a_loaded_document_and_its_object_ids_follow_the_frame)
{
    const char *path = NMO_TEST_SCRATCH_FILE("probe_module.cmo");
    nmo_allocator_stats_t stats = {0};
    nmo_allocator_tracking_t tracking;
    nmo_allocator_t allocator = nmo_allocator_tracking_init(&tracking, nmo_allocator_default(), &stats);
    engine_fixture_t f;
    fixture_begin_document_with_allocator(&f, &allocator);
    ASSERT_EQ(NMO_OK, nmo_document_internal_save_file(f.document, path, NULL, NULL));
    f.region_capacity = 4u * 1024u * 1024u;
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit(&f, NULL);
    nmo_physics_ivp_t *physics = NULL;
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach(f.engine, &physics));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    nmo_engine_set_file_resolver(f.engine, resolve_checkpoint_asset, (void *)path);
    nmo_engine_checkpoint_t *root = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, NMO_ENGINE_CHECKPOINT_HOST_MANAGED, &root));
    ASSERT_NOT_NULL(root);
    int32_t first_file = -1;
    nmo_object_id_t first_id = 0;
    for (size_t i = 0; i < 3; ++i) {
        int32_t file = -1;
        ASSERT_EQ(NMO_OK, nmo_engine_load(f.engine, "probe_module.cmo", false, &file));
        ASSERT_EQ(1, nmo_engine_loaded_object_count(f.engine, file));
        nmo_object_id_t id = nmo_engine_loaded_object(f.engine, file, 0);
        ASSERT_TRUE(id > f.owner_id);
        ASSERT_STR_EQ("Owner", nmo_engine_object_name(f.engine, id));
        if (!i) { first_file = file; first_id = id; }
        ASSERT_EQ(first_file, file);
        ASSERT_EQ(first_id, id);
        nmo_engine_checkpoint_t *loaded = NULL;
        ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture_relative(f.engine, root, &loaded));
        ASSERT_NOT_NULL(loaded);
        ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, root));
        ASSERT_EQ(0, nmo_engine_loaded_object_count(f.engine, file));
        ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, loaded));
        ASSERT_STR_EQ("Owner", nmo_engine_object_name(f.engine, id));
        ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, root));
        nmo_engine_checkpoint_destroy(loaded);
    }
    nmo_engine_checkpoint_destroy(root);
    nmo_physics_ivp_detach(physics);
    fixture_end(&f);
    ASSERT_EQ(0u, stats.current_bytes);
    ASSERT_EQ(0, remove(path));
}

/* Loading must preserve this allocator across temporary decode/swap operations.
 * Pin the logical owner before exercising a sibling that grows these arrays. */
static void check_world_array(const nmo_engine_t *world, const nmo_array_t *array,
                              size_t count) {
    ASSERT_TRUE(array->allocator.alloc == world->world_allocator->alloc);
    ASSERT_TRUE(array->allocator.free == world->world_allocator->free);
    ASSERT_TRUE(array->allocator.user_data == world->world_allocator->user_data);
    ASSERT_EQ(count, array->count);
}

TEST(physics_ivp, dynamic_schema_arrays_follow_their_world_across_siblings) {
    const char *path = NMO_TEST_SCRATCH_FILE("array_module.cmo");
    nmo_allocator_stats_t stats = {0};
    nmo_allocator_tracking_t tracking;
    nmo_allocator_t allocator =
        nmo_allocator_tracking_init(&tracking, nmo_allocator_default(), &stats);
    engine_fixture_t f;
    fixture_begin_document_with_allocator(&f, &allocator);
    f.script_id = fixture_add_script(&f, "File script", &f.script_in);
    nmo_object_id_t group_id = fixture_create(&f, NMO_CID_GROUP, "File group");
    nmo_object_id_t param_id = fixture_create(&f, NMO_CID_PARAMETEROUT, "File value");
    nmo_group_state_t *source = fixture_state(&f, group_id);
    nmo_parameter_state_t *value = fixture_state(&f, param_id);
    ASSERT_NOT_NULL(source);
    ASSERT_NOT_NULL(value);
    source->has_group_data = 1;
    nmo_ref_t member = nmo_ref_from_id(f.owner_id);
    ASSERT_EQ(NMO_OK, nmo_array_append(&source->object_ids, &member));
    ASSERT_EQ(NMO_OK, nmo_beobject_attribute_array_append(
        &source->base.attributes, param_id, 0, NULL));
    value->type_guid = CKPGUID_INT;
    value->mode = CKPARAM_MODE_BUFFER;
    value->has_state = true;
    uint8_t *bytes = NULL;
    ASSERT_EQ(NMO_OK, nmo_array_extend(&value->buffer_data, 4, (void **)&bytes));
    bytes[0] = 19;
    ASSERT_EQ(NMO_OK, nmo_document_internal_save_file(f.document, path, NULL, NULL));

    f.region_capacity = 4u * 1024u * 1024u;
    fixture_begin_edit(&f);
    fixture_commit(&f, NULL);
    nmo_physics_ivp_t *physics = NULL;
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach(f.engine, &physics));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    nmo_engine_set_file_resolver(f.engine, resolve_checkpoint_asset, (void *)path);
    nmo_engine_checkpoint_t *root = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(
        f.engine, NMO_ENGINE_CHECKPOINT_HOST_MANAGED, &root));

    for (size_t trial = 0; trial < 3; ++trial) {
        int32_t file = -1;
        ASSERT_EQ(NMO_OK, nmo_engine_load(f.engine, "array_module.cmo", false, &file));
        const nmo_object_repository_t *repo = NMO_ARRAY_DATA(eng_module_t, &f.engine->modules)[file].repo;
        nmo_group_state_t *group = nmo_object_get_state(
            nmo_object_repository_find_by_name(repo, "File group"));
        nmo_beobject_state_t *owner = nmo_object_get_state(
            nmo_object_repository_find_by_name(repo, "Owner"));
        nmo_behavior_state_t *script = nmo_object_get_state(
            nmo_object_repository_find_by_name(repo, "File script"));
        value = nmo_parameter_get_mutable_state(
            nmo_object_repository_find_by_name(repo, "File value"));
        ASSERT_NOT_NULL(group);
        ASSERT_NOT_NULL(owner);
        ASSERT_NOT_NULL(script);
        ASSERT_NOT_NULL(value);
        check_world_array(f.engine, &group->object_ids, 1);
        check_world_array(f.engine, &group->base.attributes, 1);
        check_world_array(f.engine, &owner->scripts, 1);
        check_world_array(f.engine, &script->inputs, 1);
        check_world_array(f.engine, &value->buffer_data, 4);

        nmo_object_id_t created = eng_create_runtime_object(f.engine, NMO_CID_GROUP, "New group");
        ASSERT_TRUE(created != 0);
        nmo_group_state_t *live = nmo_world_get_mut(f.engine->world, created, NMO_CID_GROUP);
        ASSERT_NOT_NULL(live);
        check_world_array(f.engine, &live->object_ids, 0);
        ASSERT_EQ(NMO_OK, nmo_array_append(&live->object_ids, &member));
        nmo_engine_checkpoint_t *loaded = NULL;
        ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture_relative(f.engine, root, &loaded));
        ASSERT_EQ(NMO_OK, nmo_array_reserve(&group->object_ids, 128));
        ASSERT_EQ(NMO_OK, nmo_array_reserve(&live->object_ids, 128));
        ASSERT_EQ(NMO_OK, nmo_array_reserve(&value->buffer_data, 1024));
        ((uint8_t *)value->buffer_data.data)[0] = 83;
        ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, root));
        ASSERT_EQ(0, nmo_engine_loaded_object_count(f.engine, file));
        ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, loaded));
        repo = NMO_ARRAY_DATA(eng_module_t, &f.engine->modules)[file].repo;
        group = nmo_object_get_state(nmo_object_repository_find_by_name(repo, "File group"));
        live = nmo_world_get_mut(f.engine->world, created, NMO_CID_GROUP);
        value = nmo_parameter_get_mutable_state(
            nmo_object_repository_find_by_name(repo, "File value"));
        ASSERT_NOT_NULL(group);
        ASSERT_NOT_NULL(live);
        ASSERT_NOT_NULL(value);
        check_world_array(f.engine, &group->object_ids, 1);
        check_world_array(f.engine, &live->object_ids, 1);
        ASSERT_EQ(member.id, ((nmo_ref_t *)live->object_ids.data)->id);
        ASSERT_EQ(19, ((uint8_t *)value->buffer_data.data)[0]);
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
        ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, root));
        ASSERT_TRUE(nmo_engine_checkpoint_matches(f.engine, root));
        nmo_engine_checkpoint_destroy(loaded);
    }
    nmo_engine_checkpoint_destroy(root);
    nmo_physics_ivp_detach(physics);
    fixture_end(&f);
    ASSERT_EQ(0u, stats.current_bytes);
    ASSERT_EQ(0, remove(path));
}

TEST(physics_ivp, frame_images_own_their_positive_and_negative_pcm_lookups)
{
    const char *path = NMO_TEST_SCRATCH_FILE("probe_cache.wav");
    unsigned char wav[] = {
        'R','I','F','F',38,0,0,0,'W','A','V','E','f','m','t',' ',16,0,0,0,
        1,0,1,0,0x40,0x1f,0,0,0x40,0x1f,0,0,1,0,8,0,'d','a','t','a',2,0,0,0,19,0
    };
    FILE *out = fopen(path, "wb");
    ASSERT_NOT_NULL(out);
    ASSERT_EQ(sizeof(wav), fwrite(wav, 1, sizeof(wav), out));
    ASSERT_EQ(0, fclose(out));
    engine_fixture_t f;
    fixture_begin(&f);
    f.region_capacity = 1024u * 1024u;
    fixture_commit(&f, NULL);
    nmo_physics_ivp_t *physics = NULL;
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach(f.engine, &physics));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    nmo_engine_set_file_resolver(f.engine, resolve_checkpoint_asset, NULL);
    nmo_engine_checkpoint_t *root = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, NMO_ENGINE_CHECKPOINT_HOST_MANAGED, &root));
    ASSERT_NOT_NULL(root);
    ASSERT_NULL(eng_wave(f.engine, "tone.wav"));
    nmo_engine_checkpoint_t *missing = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, NMO_ENGINE_CHECKPOINT_HOST_MANAGED, &missing));
    ASSERT_NOT_NULL(missing);
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, root));
    nmo_engine_set_file_resolver(f.engine, resolve_checkpoint_asset, (void *)path);
    const eng_wave_t *tone = eng_wave(f.engine, "tone.wav");
    ASSERT_NOT_NULL(tone);
    ASSERT_EQ(19u, tone->data[0]);
    nmo_engine_checkpoint_t *loaded = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture_relative(f.engine, root, &loaded));
    ASSERT_NOT_NULL(loaded);
    ASSERT_EQ(0, remove(path));
    for (size_t i = 0; i < 2; ++i) {
        ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, missing));
        ASSERT_NULL(eng_wave(f.engine, "tone.wav"));
        ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, loaded));
        ASSERT_TRUE(eng_wave(f.engine, "tone.wav") == tone);
    }
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, root));
    ASSERT_NULL(eng_wave(f.engine, "tone.wav"));
    nmo_engine_checkpoint_t *bad = root;
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_checkpoint_capture_relative(f.engine, loaded, &bad));
    ASSERT_NULL(bad);
    nmo_engine_checkpoint_destroy(root);
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, loaded));
    ASSERT_TRUE(eng_wave(f.engine, "tone.wav") == tone);
    nmo_physics_ivp_detach(physics);
    fixture_end(&f);
    nmo_engine_checkpoint_destroy(missing);
    nmo_engine_checkpoint_destroy(loaded);
}

TEST(physics_ivp, decoded_siblings_survive_release_and_switch_roots)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    f.region_capacity = 1024u * 1024u;
    nmo_object_id_t crate = box(&f, "Crate", 0, 5, 0, 0.5f, 0.5f, 0.5f);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    ASSERT_TRUE(physicalize(&f, crate, false, "Crate") != 0);
    fixture_commit(&f, NULL);
    nmo_physics_ivp_t *physics = NULL;
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach(f.engine, &physics));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));

    const uint32_t flags = NMO_ENGINE_CHECKPOINT_HOST_MANAGED;
    nmo_engine_checkpoint_t *empty = NULL, *empty_child = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, flags, &empty));
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture_relative(f.engine, empty, &empty_child));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(1u, nmo_physics_ivp_body_count(physics));
    nmo_engine_checkpoint_t *with_body = NULL, *large = NULL, *smaller = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, flags, &with_body));
    ASSERT_TRUE(nmo_engine_checkpoint_stats(with_body).physics_raw_bytes >
                nmo_engine_checkpoint_stats(empty).physics_raw_bytes);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture_relative(f.engine, with_body, &large));

    /* Make a sibling whose watermark lies below its encoding root, then drop its last
     * handle while its decode is the source for the next, larger sibling. */
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, empty));
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture_relative(f.engine, with_body, &smaller));
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, smaller));
    nmo_engine_checkpoint_destroy(smaller);
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, large));
    ASSERT_TRUE(nmo_engine_checkpoint_matches(f.engine, large));

    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, empty_child));
    ASSERT_TRUE(nmo_engine_checkpoint_matches(f.engine, empty_child));
    nmo_engine_checkpoint_destroy(empty_child);
    nmo_engine_checkpoint_destroy(empty);
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, large));
    ASSERT_TRUE(nmo_engine_checkpoint_matches(f.engine, large));
    nmo_engine_checkpoint_destroy(large);
    nmo_engine_checkpoint_destroy(with_body);
    nmo_physics_ivp_detach(physics);
    fixture_end(&f);
}

TEST(physics_ivp, restoring_queued_forces_preserves_installation_order_and_motion)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    f.region_capacity = 1024u * 1024u;
    nmo_object_id_t body = box(&f, "Body", 0.0f, 5.0f, 0.0f, 0.5f, 0.5f, 0.5f);
    ASSERT_TRUE(body != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    const float magnitudes[] = {2.0f, 3.0f};
    const float direction[] = {1.0f, 0.0f, 0.0f};
    for (uint32_t i = 0; i < 2; ++i) {
        nmo_object_id_t force = fixture_block(&f, GUID_FORCE, i == 0 ? "Older" : "Newer");
        ASSERT_TRUE(force != 0 && fixture_target(&f, force) != 0);
        fixture_input_int(&f, fixture_target(&f, force), (int32_t)body);
        fixture_input_value(&f, BLOCK_PIN(&f, force, 2), direction, sizeof(direction));
        fixture_input_value(&f, BLOCK_PIN(&f, force, 4), &magnitudes[i], sizeof(magnitudes[i]));
        fixture_link(&f, f.script_in, BLOCK_IN(&f, force, 0), i);
    }
    ASSERT_TRUE(physicalize_after(&f, body, false, "", 4) != 0);
    fixture_commit(&f, NULL);

    nmo_physics_ivp_t *physics = NULL;
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach(f.engine, &physics));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));

    /* Both calls are pending and their target has yet to become physical. */
    ASSERT_EQ(0u, nmo_physics_ivp_body_count(physics));
    ASSERT_EQ(0, nmo_engine_physics_constraint_count(f.engine));
    nmo_engine_checkpoint_t *root = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, NMO_ENGINE_CHECKPOINT_HOST_MANAGED, &root));

    float first_pose[16];
    for (int pass = 0; pass < 2; ++pass) {
        if (pass != 0) {
            ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, root));
            ASSERT_EQ(0u, nmo_physics_ivp_body_count(physics));
            ASSERT_EQ(0, nmo_engine_physics_constraint_count(f.engine));
        }
        for (int frame = 0; frame < 2; ++frame) {
            ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
            ASSERT_EQ(0, nmo_engine_physics_constraint_count(f.engine));
        }
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(1u, nmo_physics_ivp_body_count(physics));
        ASSERT_EQ(2, nmo_engine_physics_constraint_count(f.engine));
        for (int i = 0; i < 2; ++i) {
            nmo_engine_physics_constraint_t force;
            ASSERT_TRUE(nmo_engine_physics_constraint(f.engine, i, &force));
            ASSERT_EQ(NMO_ENGINE_PHYSICS_FORCE, force.kind);
            ASSERT_EQ(body, force.object1);
            ASSERT_FLOAT_EQ(magnitudes[1 - i], force.axis[0], 0.0f);
        }
        for (int frame = 0; frame < 8; ++frame) {
            ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        }
        float pose[16];
        ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, body, pose));
        ASSERT_TRUE(pose[12] > 0.0f);
        if (pass == 0) memcpy(first_pose, pose, sizeof(pose));
        else ASSERT_MEM_EQ(first_pose, pose, sizeof(pose));
    }
    nmo_engine_checkpoint_destroy(root);
    nmo_physics_ivp_detach(physics);
    fixture_end(&f);
}

TEST(physics_ivp, restoring_both_regions_replays_the_falling_body_each_frame)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    f.region_capacity = 1024u * 1024u;
    nmo_object_id_t floor = box(&f, "Floor", 0, 0, 0, 10, 0.5f, 10);
    nmo_object_id_t crate = box(&f, "Crate", 0, 5, 0, 0.5f, 0.5f, 0.5f);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    ASSERT_TRUE(physicalize(&f, floor, true, "Floor") != 0);
    ASSERT_TRUE(physicalize(&f, crate, false, "Crate") != 0);
    fixture_commit(&f, NULL);
    nmo_physics_ivp_t *physics = NULL;
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach(f.engine, &physics));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
    ASSERT_EQ(2u, nmo_physics_ivp_body_count(physics));
    nmo_engine_checkpoint_t *root = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, NMO_ENGINE_CHECKPOINT_HOST_MANAGED, &root));
    ASSERT_NOT_NULL(root);
    enum { frames = 90 };
    float pose[frames][16];
    nmo_physics_ivp_body_state_t baseline[frames];
    uint64_t root_frame = nmo_engine_frame(f.engine);
    for (int pass = 0; pass < 2; ++pass) {
        if (pass) {
            ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, root));
        }
        ASSERT_EQ(root_frame, nmo_engine_frame(f.engine));
        for (size_t i = 0; i < frames; ++i) {
            ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
            float matrix[16];
            ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, crate, matrix));
            nmo_physics_ivp_body_state_t body;
            ASSERT_TRUE(nmo_physics_ivp_body_state_at(physics, 0, &body));
            if (body.entity != crate) ASSERT_TRUE(nmo_physics_ivp_body_state_at(physics, 1, &body));
            ASSERT_EQ(crate, body.entity);
            if (pass == 0) {
                memcpy(pose[i], matrix, sizeof(matrix));
                baseline[i] = body;
            } else {
                ASSERT_MEM_EQ(pose[i], matrix, sizeof(matrix));
                ASSERT_EQ(baseline[i].movement, body.movement);
                ASSERT_MEM_EQ(baseline[i].position, body.position, sizeof(body.position));
                ASSERT_MEM_EQ(baseline[i].orientation, body.orientation, sizeof(body.orientation));
                ASSERT_MEM_EQ(baseline[i].velocity, body.velocity, sizeof(body.velocity));
                ASSERT_MEM_EQ(baseline[i].angular_velocity, body.angular_velocity, sizeof(body.angular_velocity));
            }
        }
    }
    ASSERT_TRUE(pose[0][13] - pose[frames - 1][13] > 2.0f);
    /* A replacement provider leaves the engine half valid, but its IVP
     * identity differs. Reject the pair without rewinding either region. */
    nmo_physics_ivp_t *old = physics;
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach(f.engine, &physics));
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_checkpoint_restore(f.engine, root));
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_try_detach(old));
    size_t before = nmo_physics_ivp_body_count(physics);
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_checkpoint_restore(f.engine, root));
    ASSERT_EQ(root_frame + frames, nmo_engine_frame(f.engine));
    ASSERT_EQ(before, nmo_physics_ivp_body_count(physics));
    nmo_physics_ivp_detach(physics);
    fixture_end(&f);
    nmo_engine_checkpoint_destroy(root);
}

static void stop_during_frame_begin(const nmo_engine_event_t *event, void *user)
{
    if (event->kind == NMO_ENGINE_EVENT_FRAME_BEGIN)
        nmo_engine_destroy(user);
}

TEST(physics_ivp, deferred_shutdown_retires_checkpoint_access_before_detach)
{
    engine_fixture_t f;
    fixture_begin(&f);
    f.region_capacity = 1024u * 1024u;
    fixture_commit(&f, NULL);
    size_t engine_bytes = nmo_engine_checkpoint_workspace_bytes(f.engine);
    nmo_physics_ivp_t *physics = NULL;
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach(f.engine, &physics));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_TRUE(nmo_engine_checkpoint_workspace_bytes(f.engine) > engine_bytes);
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_status(f.engine, 0));

    nmo_engine_set_trace(f.engine, stop_during_frame_begin, f.engine);
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(engine_bytes, nmo_engine_checkpoint_workspace_bytes(f.engine));
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_try_detach(physics));
    ASSERT_EQ(engine_bytes, nmo_engine_checkpoint_workspace_bytes(f.engine));
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_checkpoint_status(f.engine, NMO_ENGINE_CHECKPOINT_HOST_MANAGED));
    fixture_end(&f);
}

TEST(physics_ivp, a_checkpoint_pins_compound_geometry_across_world_teardown)
{
    assert_offset_ball_collisions(2, true);
}

TEST(physics_ivp, shared_module_cache_dedups_renames_and_rolls_back)
{
    const char *path = NMO_TEST_SCRATCH_FILE("shared_module.cmo");
    engine_fixture_t source;
    fixture_begin_document(&source);
    ASSERT_EQ(NMO_OK, nmo_document_internal_save_file(source.document, path, NULL, NULL));

    nmo_engine_module_cache_t *cache = nmo_engine_module_cache_create(source.ctx, NULL);
    ASSERT_NOT_NULL(cache);
    size_t empty_bytes = nmo_engine_module_cache_bytes(cache);
    ASSERT_TRUE(empty_bytes > 0u);

    engine_fixture_t a, b;
    fixture_begin_document(&a);
    a.region_capacity = 4u * 1024u * 1024u;
    a.script_id = fixture_add_script(&a, "ScriptA", &a.script_in);
    fixture_begin_edit(&a);
    fixture_commit(&a, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_set_module_cache(a.engine, cache));
    nmo_physics_ivp_t *phys_a = NULL;
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach(a.engine, &phys_a));
    ASSERT_EQ(NMO_OK, nmo_engine_start(a.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_set_module_cache(a.engine, NULL));
    nmo_engine_set_file_resolver(a.engine, resolve_checkpoint_asset, (void *)path);

    fixture_begin_document(&b);
    b.region_capacity = 4u * 1024u * 1024u;
    b.script_id = fixture_add_script(&b, "ScriptB", &b.script_in);
    fixture_begin_edit(&b);
    fixture_commit(&b, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_set_module_cache(b.engine, cache));
    nmo_physics_ivp_t *phys_b = NULL;
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach(b.engine, &phys_b));
    ASSERT_EQ(NMO_OK, nmo_engine_start(b.engine, NMO_ENGINE_START_ALL));
    nmo_engine_set_file_resolver(b.engine, resolve_checkpoint_asset, (void *)path);

    int32_t file1 = -1, file2 = -1, file_b = -1;
    ASSERT_EQ(NMO_OK, nmo_engine_load(a.engine, "shared_module.cmo", false, &file1));
    size_t after_first = nmo_engine_module_cache_bytes(cache);
    ASSERT_TRUE(after_first > empty_bytes);
    ASSERT_EQ(NMO_OK, nmo_engine_load(a.engine, "shared_module.cmo", false, &file2));
    ASSERT_EQ(NMO_OK, nmo_engine_load(b.engine, "shared_module.cmo", false, &file_b));
    ASSERT_EQ(after_first, nmo_engine_module_cache_bytes(cache));

    ASSERT_NOT_NULL(NMO_ARRAY_DATA(eng_module_t, &a.engine->modules)[file1].shared);
    ASSERT_TRUE(NMO_ARRAY_DATA(eng_module_t, &a.engine->modules)[file1].shared == NMO_ARRAY_DATA(eng_module_t, &a.engine->modules)[file2].shared);
    ASSERT_TRUE(NMO_ARRAY_DATA(eng_module_t, &a.engine->modules)[file1].shared == NMO_ARRAY_DATA(eng_module_t, &b.engine->modules)[file_b].shared);
    ASSERT_TRUE(NMO_ARRAY_DATA(eng_module_t, &a.engine->modules)[file1].owner != NMO_ARRAY_DATA(eng_module_t, &a.engine->modules)[file2].owner);

    nmo_object_id_t id1 = nmo_engine_loaded_object(a.engine, file1, 0);
    nmo_object_id_t id2 = nmo_engine_loaded_object(a.engine, file2, 0);
    nmo_object_id_t id_b = nmo_engine_loaded_object(b.engine, file_b, 0);
    ASSERT_TRUE(id1 != 0 && id2 != 0 && id1 != id2 && id_b != 0);
    ASSERT_STR_EQ("Owner", nmo_engine_object_name(a.engine, id1));
    ASSERT_STR_EQ("Owner", nmo_engine_object_name(a.engine, id2));
    ASSERT_STR_EQ("Owner", nmo_engine_object_name(b.engine, id_b));

    nmo_engine_checkpoint_t *snap = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(a.engine, NMO_ENGINE_CHECKPOINT_HOST_MANAGED, &snap));
    ASSERT_NOT_NULL(snap);
    /* Caller drops its handle early; engines and checkpoint must keep the cache alive. */
    nmo_engine_module_cache_destroy(cache);

    /* Renaming a shared-module object overrides the engine name table without COW. */
    ASSERT_EQ(NMO_OK, eng_set_object_name(a.engine, id1, "Renamed"));
    ASSERT_STR_EQ("Renamed", nmo_engine_object_name(a.engine, id1));
    ASSERT_STR_EQ("Owner", nmo_engine_object_name(a.engine, id2));
    ASSERT_STR_EQ("Owner", nmo_engine_object_name(b.engine, id_b));
    ASSERT_NOT_NULL(NMO_ARRAY_DATA(eng_module_t, &a.engine->modules)[file1].shared);

    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(a.engine, snap));
    ASSERT_STR_EQ("Owner", nmo_engine_object_name(a.engine, id1));

    /* The engines only read the shared module: it stays shared through the restore */
    ASSERT_NOT_NULL(NMO_ARRAY_DATA(eng_module_t, &a.engine->modules)[file1].shared);
    ASSERT_FALSE(NMO_ARRAY_DATA(eng_module_t, &a.engine->modules)[file1].owns_document);
    ASSERT_TRUE(NMO_ARRAY_DATA(eng_module_t, &a.engine->modules)[file1].shared == NMO_ARRAY_DATA(eng_module_t, &b.engine->modules)[file_b].shared);

    nmo_physics_ivp_detach(phys_a);
    nmo_physics_ivp_detach(phys_b);
    fixture_end(&a);
    fixture_end(&b);
    nmo_engine_checkpoint_destroy(snap);
    fixture_end(&source);
    ASSERT_EQ(0, remove(path));
}

static bool find_ivp_body(const nmo_physics_ivp_t *physics, nmo_object_id_t entity,
                          nmo_physics_ivp_body_state_t *out)
{
    for (size_t i = 0; i < nmo_physics_ivp_body_count(physics); ++i) {
        if (nmo_physics_ivp_body_state_at(physics, i, out) && out->entity == entity) {
            return true;
        }
    }
    return false;
}

static void assert_engine_diag_eq(const nmo_engine_diagnostic_summary_t *a,
                                  const nmo_engine_diagnostic_summary_t *b)
{
    ASSERT_EQ(a->time_bits, b->time_bits);
    ASSERT_EQ(a->random_state, b->random_state);
    ASSERT_EQ(a->next_engine_id, b->next_engine_id);
    ASSERT_EQ(a->live_object_count, b->live_object_count);
    ASSERT_EQ(a->pending_message_count, b->pending_message_count);
    ASSERT_EQ(a->pending_message_hash, b->pending_message_hash);
    ASSERT_EQ(a->received_message_count, b->received_message_count);
    ASSERT_EQ(a->received_message_hash, b->received_message_hash);
    ASSERT_EQ(a->delayed_link_count, b->delayed_link_count);
    ASSERT_EQ(a->delayed_link_hash, b->delayed_link_hash);
    ASSERT_EQ(a->wait_count, b->wait_count);
    ASSERT_EQ(a->wait_hash, b->wait_hash);
    ASSERT_EQ(a->active_script_count, b->active_script_count);
    ASSERT_EQ(a->active_behavior_count, b->active_behavior_count);
    ASSERT_EQ(a->joint_count, b->joint_count);
}

static void assert_ivp_diag_eq(const nmo_physics_ivp_diagnostic_t *a,
                               const nmo_physics_ivp_diagnostic_t *b)
{
    ASSERT_EQ(a->time_bits, b->time_bits);
    ASSERT_EQ(a->next_psi_time_bits, b->next_psi_time_bits);
    ASSERT_EQ(a->movement_check_countdown, b->movement_check_countdown);
    ASSERT_EQ(a->joint_count, b->joint_count);
    ASSERT_EQ(a->liquid_count, b->liquid_count);
    ASSERT_EQ(a->has_env, b->has_env);
}

static void assert_ivp_body_eq(const nmo_physics_ivp_body_state_t *a,
                               const nmo_physics_ivp_body_state_t *b)
{
    ASSERT_EQ(a->entity, b->entity);
    ASSERT_EQ(a->present, b->present);
    ASSERT_EQ(a->fixed, b->fixed);
    ASSERT_EQ(a->movement, b->movement);
    ASSERT_MEM_EQ(a->position, b->position, sizeof(a->position));
    ASSERT_MEM_EQ(a->orientation, b->orientation, sizeof(a->orientation));
    ASSERT_MEM_EQ(a->velocity, b->velocity, sizeof(a->velocity));
    ASSERT_MEM_EQ(a->angular_velocity, b->angular_velocity, sizeof(a->angular_velocity));
}

TEST(physics_ivp, restoring_springs_and_hinge_constraints_replays_exact_motion)
{
    static const char *const msg_names[] = {"OnClick", "Cut"};
    engine_fixture_t f;
    fixture_begin_document(&f);
    f.region_capacity = 4u * 1024u * 1024u;
    fixture_install_messages(&f, msg_names, 2);

    nmo_object_id_t anchor = box(&f, "Anchor", 0.0f, 10.0f, 0.0f, 0.5f, 0.5f, 0.5f);
    nmo_object_id_t axis = box(&f, "HingeAxis", 0.0f, 10.0f, 0.0f, 0.1f, 0.1f, 0.1f);
    nmo_object_id_t pendulum = box(&f, "Pendulum", 2.0f, 10.0f, 0.0f, 0.4f, 0.4f, 0.4f);
    nmo_object_id_t spring_bob = box(&f, "SpringBob", 0.0f, 6.0f, 0.0f, 0.4f, 0.4f, 0.4f);
    ASSERT_TRUE(anchor != 0 && axis != 0 && pendulum != 0 && spring_bob != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    ASSERT_TRUE(physicalize(&f, anchor, true, "Anchor") != 0);
    ASSERT_TRUE(physicalize(&f, pendulum, false, "Pendulum") != 0);
    ASSERT_TRUE(physicalize(&f, spring_bob, false, "SpringBob") != 0);

    nmo_object_id_t hinge = fixture_block(&f, GUID_HINGE, "Hinge");
    ASSERT_TRUE(hinge != 0 && fixture_target(&f, hinge) != 0);
    fixture_input_int(&f, fixture_target(&f, hinge), (int32_t)anchor);
    fixture_input_int(&f, BLOCK_PIN(&f, hinge, 0), (int32_t)pendulum);
    fixture_input_int(&f, BLOCK_PIN(&f, hinge, 1), (int32_t)axis);
    fixture_input_int(&f, BLOCK_PIN(&f, hinge, 2), 1);
    const float lo = -60.0f, hi = 60.0f;
    fixture_input_value(&f, BLOCK_PIN(&f, hinge, 3), &lo, sizeof(lo));
    fixture_input_value(&f, BLOCK_PIN(&f, hinge, 4), &hi, sizeof(hi));
    fixture_link(&f, f.script_in, BLOCK_IN(&f, hinge, 0), 0);

    nmo_object_id_t spring = fixture_block(&f, GUID_SPRING, "Spring");
    ASSERT_TRUE(spring != 0 && fixture_target(&f, spring) != 0);
    const float zero3[3] = {0.0f, 0.0f, 0.0f};
    const float rest_len = 2.0f, stiffness = 25.0f, damp = 0.5f, gdamp = 0.1f;
    fixture_input_int(&f, fixture_target(&f, spring), (int32_t)anchor);
    fixture_input_int(&f, BLOCK_PIN(&f, spring, 0), (int32_t)spring_bob);
    fixture_input_value(&f, BLOCK_PIN(&f, spring, 1), zero3, sizeof(zero3));
    fixture_input_int(&f, BLOCK_PIN(&f, spring, 2), (int32_t)anchor);
    fixture_input_value(&f, BLOCK_PIN(&f, spring, 3), zero3, sizeof(zero3));
    fixture_input_int(&f, BLOCK_PIN(&f, spring, 4), (int32_t)spring_bob);
    fixture_input_value(&f, BLOCK_PIN(&f, spring, 5), &rest_len, sizeof(rest_len));
    fixture_input_value(&f, BLOCK_PIN(&f, spring, 6), &stiffness, sizeof(stiffness));
    fixture_input_value(&f, BLOCK_PIN(&f, spring, 7), &damp, sizeof(damp));
    fixture_input_value(&f, BLOCK_PIN(&f, spring, 8), &gdamp, sizeof(gdamp));
    fixture_link(&f, f.script_in, BLOCK_IN(&f, spring, 0), 0);

    /* Message 1 ("Cut") tears down both constraints inside the destructive branch. */
    nmo_object_id_t wait_cut = fixture_block(&f, GUID_WAIT_MESSAGE, "Wait Cut");
    ASSERT_TRUE(wait_cut != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, wait_cut, 0), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, wait_cut, 0), 1);
    if (fixture_target(&f, wait_cut) != 0) {
        fixture_input_int(&f, fixture_target(&f, wait_cut), (int32_t)f.owner_id);
    }
    fixture_link(&f, BLOCK_OUT(&f, wait_cut, 0), BLOCK_IN(&f, hinge, 1), 0);
    fixture_link(&f, BLOCK_OUT(&f, wait_cut, 0), BLOCK_IN(&f, spring, 1), 0);
    fixture_commit(&f, NULL);

    nmo_physics_ivp_t *physics = NULL;
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach(f.engine, &physics));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    for (int frame = 0; frame < 20; ++frame) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1000.0f / 60.0f));
    }
    nmo_engine_diagnostic_summary_t mid_eng;
    nmo_physics_ivp_diagnostic_t mid_ivp;
    ASSERT_TRUE(nmo_engine_diagnostic_summary(f.engine, &mid_eng));
    ASSERT_TRUE(nmo_physics_ivp_diagnostic(physics, &mid_ivp));
    ASSERT_EQ(2u, mid_eng.joint_count);
    ASSERT_EQ(2u, mid_ivp.joint_count);

    nmo_engine_checkpoint_t *mid = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(
        f.engine, NMO_ENGINE_CHECKPOINT_HOST_MANAGED, &mid));
    ASSERT_NOT_NULL(mid);

    enum { replay_frames = 45 };
    nmo_physics_ivp_body_state_t baseline[replay_frames][2];
    const nmo_object_id_t tracked[2] = {pendulum, spring_bob};
    for (int pass = 0; pass < 3; ++pass) {
        if (pass > 0) {
            ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, mid));
            nmo_engine_diagnostic_summary_t cur_eng;
            nmo_physics_ivp_diagnostic_t cur_ivp;
            ASSERT_TRUE(nmo_engine_diagnostic_summary(f.engine, &cur_eng));
            ASSERT_TRUE(nmo_physics_ivp_diagnostic(physics, &cur_ivp));
            assert_engine_diag_eq(&mid_eng, &cur_eng);
            assert_ivp_diag_eq(&mid_ivp, &cur_ivp);
        }
        if (pass == 1) {
            /* Destructive branch: cut both hinge and spring and let both crates fall freely. */
            ASSERT_EQ(NMO_OK, nmo_engine_send_message(f.engine, 1, f.owner_id, 0));
            for (int frame = 0; frame < 30; ++frame) {
                ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1000.0f / 60.0f));
            }
            nmo_physics_ivp_diagnostic_t cut_ivp;
            ASSERT_TRUE(nmo_physics_ivp_diagnostic(physics, &cut_ivp));
            ASSERT_EQ(0u, cut_ivp.joint_count);
            continue;
        }
        for (int frame = 0; frame < replay_frames; ++frame) {
            ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1000.0f / 60.0f));
            for (int b = 0; b < 2; ++b) {
                nmo_physics_ivp_body_state_t st;
                ASSERT_TRUE(find_ivp_body(physics, tracked[b], &st));
                if (pass == 0) {
                    baseline[frame][b] = st;
                } else {
                    assert_ivp_body_eq(&baseline[frame][b], &st);
                }
            }
        }
    }
    /* Confirm both constrained bodies actually moved during the replayed window. */
    ASSERT_TRUE(memcmp(baseline[0][0].position, baseline[replay_frames - 1][0].position,
                       sizeof(baseline[0][0].position)) != 0);
    ASSERT_TRUE(memcmp(baseline[0][1].position, baseline[replay_frames - 1][1].position,
                       sizeof(baseline[0][1].position)) != 0);

    nmo_engine_checkpoint_destroy(mid);
    nmo_physics_ivp_detach(physics);
    fixture_end(&f);
}

TEST(physics_ivp, restoring_buoyancy_and_sleeping_body_wake_edge_replays_exact_motion)
{
    static const char *const msg_names[] = {"OnClick", "WakeSleeper"};
    engine_fixture_t f;
    fixture_begin_document(&f);
    f.region_capacity = 4u * 1024u * 1024u;
    fixture_install_messages(&f, msg_names, 2);

    /* Buoyancy pool + bobbing crate around x=0, plus isolated floor + resting crate at x=30. */
    nmo_object_id_t pool = box(&f, "Pool", 0.0f, -5.0f, 0.0f, 8.0f, 5.0f, 8.0f);
    nmo_object_id_t floater = box(&f, "Floater", 0.0f, 2.0f, 0.0f, 0.5f, 0.5f, 0.5f);
    nmo_object_id_t p0 = box(&f, "P0", 0.0f, 0.0f, 0.0f, 0.1f, 0.1f, 0.1f);
    nmo_object_id_t p1 = box(&f, "P1", 0.0f, 0.0f, 1.0f, 0.1f, 0.1f, 0.1f);
    nmo_object_id_t p2 = box(&f, "P2", 1.0f, 0.0f, 0.0f, 0.1f, 0.1f, 0.1f);
    nmo_object_id_t floor = box(&f, "RestFloor", 30.0f, 0.0f, 0.0f, 5.0f, 0.5f, 5.0f);
    nmo_object_id_t sleeper = box(&f, "Sleeper", 30.0f, 1.01f, 0.0f, 0.5f, 0.5f, 0.5f);
    ASSERT_TRUE(pool != 0 && floater != 0 && p0 != 0 && p1 != 0 && p2 != 0 &&
                floor != 0 && sleeper != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    ASSERT_TRUE(physicalize(&f, pool, true, "Pool") != 0);
    nmo_object_id_t floater_blk = physicalize(&f, floater, false, "Floater");
    ASSERT_TRUE(floater_blk != 0);
    const float float_mass = 100.0f;
    fixture_input_value(&f, BLOCK_PIN(&f, floater_blk, 3), &float_mass, sizeof(float_mass));
    ASSERT_TRUE(physicalize(&f, floor, true, "RestFloor") != 0);
    ASSERT_TRUE(physicalize(&f, sleeper, false, "Sleeper") != 0);

    nmo_object_id_t buoyancy = fixture_block(&f, GUID_BUOYANCY, "Buoyancy");
    ASSERT_TRUE(buoyancy != 0 && fixture_target(&f, buoyancy) != 0);
    fixture_input_int(&f, fixture_target(&f, buoyancy), (int32_t)pool);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, buoyancy, 0), 0);
    const nmo_object_id_t pts[5] = {p0, p1, p2, p0, p2};
    for (size_t i = 0; i < 5; ++i) {
        fixture_input_int(&f, BLOCK_PIN(&f, buoyancy, i), (int32_t)pts[i]);
    }
    const float still = 0.0f;
    fixture_input_value(&f, BLOCK_PIN(&f, buoyancy, 5), &still, sizeof(still));

    nmo_object_id_t wait_wake = fixture_block(&f, GUID_WAIT_MESSAGE, "Wait Wake");
    nmo_object_id_t impulse = fixture_block(&f, GUID_IMPULSE, "Wake Push");
    ASSERT_TRUE(wait_wake != 0 && impulse != 0 && fixture_target(&f, impulse) != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, wait_wake, 0), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, wait_wake, 0), 1);
    if (fixture_target(&f, wait_wake) != 0) {
        fixture_input_int(&f, fixture_target(&f, wait_wake), (int32_t)f.owner_id);
    }
    fixture_input_int(&f, fixture_target(&f, impulse), (int32_t)sleeper);
    const float origin3[3] = {0.0f, 0.0f, 0.0f};
    const float dir3[3] = {1.0f, 0.2f, 0.0f};
    const float mag = 12.0f;
    fixture_input_value(&f, BLOCK_PIN(&f, impulse, 0), origin3, sizeof(origin3));
    fixture_input_int(&f, BLOCK_PIN(&f, impulse, 1), (int32_t)sleeper);
    fixture_input_value(&f, BLOCK_PIN(&f, impulse, 2), dir3, sizeof(dir3));
    fixture_input_value(&f, BLOCK_PIN(&f, impulse, 4), &mag, sizeof(mag));
    fixture_link(&f, BLOCK_OUT(&f, wait_wake, 0), BLOCK_IN(&f, impulse, 0), 0);
    fixture_commit(&f, NULL);

    nmo_physics_ivp_t *physics = NULL;
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach(f.engine, &physics));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));

    /* Advance until Sleeper settles into IVP_MT_NOT_SIM (0x08) while Floater bobs in water. */
    bool asleep = false;
    for (int frame = 0; frame < 360; ++frame) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1000.0f / 60.0f));
        nmo_physics_ivp_body_state_t st;
        if (find_ivp_body(physics, sleeper, &st) && st.movement >= 0x08u) {
            asleep = true;
            break;
        }
    }
    ASSERT_TRUE(asleep);

    nmo_physics_ivp_diagnostic_t mid_ivp;
    ASSERT_TRUE(nmo_physics_ivp_diagnostic(physics, &mid_ivp));
    ASSERT_EQ(1u, mid_ivp.liquid_count);
    nmo_engine_checkpoint_t *mid = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(
        f.engine, NMO_ENGINE_CHECKPOINT_HOST_MANAGED, &mid));
    ASSERT_NOT_NULL(mid);

    enum { sleep_wait = 10, wake_frames = 40, total_frames = sleep_wait + wake_frames };
    nmo_physics_ivp_body_state_t baseline[total_frames][2];
    const nmo_object_id_t tracked[2] = {floater, sleeper};
    for (int pass = 0; pass < 3; ++pass) {
        if (pass > 0) {
            ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, mid));
            nmo_physics_ivp_diagnostic_t cur_ivp;
            ASSERT_TRUE(nmo_physics_ivp_diagnostic(physics, &cur_ivp));
            assert_ivp_diag_eq(&mid_ivp, &cur_ivp);
            nmo_physics_ivp_body_state_t restored_sleeper;
            ASSERT_TRUE(find_ivp_body(physics, sleeper, &restored_sleeper));
            ASSERT_TRUE(restored_sleeper.movement >= 0x08u);
        }
        if (pass == 1) {
            /* Destructive branch: wake Sleeper immediately and push it away. */
            ASSERT_EQ(NMO_OK, nmo_engine_send_message(f.engine, 1, f.owner_id, 0));
            for (int frame = 0; frame < 35; ++frame) {
                ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1000.0f / 60.0f));
            }
            nmo_physics_ivp_body_state_t moved;
            ASSERT_TRUE(find_ivp_body(physics, sleeper, &moved));
            ASSERT_TRUE(moved.position[0] > 30.5);
            continue;
        }
        for (int frame = 0; frame < total_frames; ++frame) {
            if (frame == sleep_wait) {
                ASSERT_EQ(NMO_OK, nmo_engine_send_message(f.engine, 1, f.owner_id, 0));
            }
            ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1000.0f / 60.0f));
            for (int b = 0; b < 2; ++b) {
                nmo_physics_ivp_body_state_t st;
                ASSERT_TRUE(find_ivp_body(physics, tracked[b], &st));
                if (pass == 0) {
                    baseline[frame][b] = st;
                } else {
                    assert_ivp_body_eq(&baseline[frame][b], &st);
                }
            }
        }
    }
    /* Sleeper stayed asleep before the wake edge, then moved after it; Floater kept bobbing. */
    ASSERT_TRUE(baseline[sleep_wait - 1][1].movement >= 0x08u);
    ASSERT_TRUE(baseline[total_frames - 1][1].position[0] > 30.5);
    ASSERT_TRUE(memcmp(baseline[0][0].position, baseline[total_frames - 1][0].position,
                       sizeof(baseline[0][0].position)) != 0);

    nmo_engine_checkpoint_destroy(mid);
    nmo_physics_ivp_detach(physics);
    fixture_end(&f);
}
#endif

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
    /* Six behavior-layer allocations, then the wrapper, body list and name,
     * then the first mesh buffer allocated by the IVP adapter. */
    heap.before_failure = 9;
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
REGISTER_TEST(physics_ivp, removing_a_sector_floor_leaves_its_sleeping_crate_asleep);
REGISTER_TEST(physics_ivp, a_crate_falls_onto_the_floor_and_is_pushed);
REGISTER_TEST(physics_ivp, the_newly_awake_child_publishes_before_its_moving_parent);
REGISTER_TEST(physics_ivp, a_light_crate_floats_in_a_buoyancy_pool);
REGISTER_TEST(physics_ivp, a_reset_rebuilds_named_collision_shapes_from_new_geometry);
REGISTER_TEST(physics_ivp, clearing_a_named_surface_rebuilds_its_automatic_mass_center);
REGISTER_TEST(physics_ivp, a_landing_is_heard_with_its_speed);
REGISTER_TEST(physics_ivp, removing_the_other_body_ends_a_continuous_contact);
#ifdef NMO_HAS_CHECKPOINTS
    REGISTER_TEST(physics_ivp, a_checkpoint_pins_compound_geometry_across_world_teardown);
    REGISTER_TEST(physics_ivp, sibling_worlds_keep_their_own_portals_waiters_and_registrations);
    REGISTER_TEST(physics_ivp, checkpoint_rejection_preserves_the_live_frame_and_its_resources);
    REGISTER_TEST(physics_ivp, checkpoint_reentry_is_rejected_during_out_of_step_host_callbacks);
    REGISTER_TEST(physics_ivp, a_loaded_document_and_its_object_ids_follow_the_frame);
    REGISTER_TEST(physics_ivp, dynamic_schema_arrays_follow_their_world_across_siblings);
    REGISTER_TEST(physics_ivp, frame_images_own_their_positive_and_negative_pcm_lookups);
    REGISTER_TEST(physics_ivp, decoded_siblings_survive_release_and_switch_roots);
    REGISTER_TEST(physics_ivp, restoring_queued_forces_preserves_installation_order_and_motion);
    REGISTER_TEST(physics_ivp, restoring_both_regions_replays_the_falling_body_each_frame);
    REGISTER_TEST(physics_ivp, deferred_shutdown_retires_checkpoint_access_before_detach);
    REGISTER_TEST(physics_ivp, shared_module_cache_dedups_renames_and_rolls_back);
    REGISTER_TEST(physics_ivp, restoring_springs_and_hinge_constraints_replays_exact_motion);
    REGISTER_TEST(physics_ivp, restoring_buoyancy_and_sleeping_body_wake_edge_replays_exact_motion);
#endif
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
