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
 * The provider is compiled into this test so a run can place the second
 * ball's body below the first one's or register only its world-space hooks.
 */
#include "engine_fixture.h"

#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/nmo_ref.h"

#include <stdlib.h>
#include <string.h>

#define GUID_PHYSICALIZE NMO_GUID(0x7522370e, 0x37ec15ec)
#define GUID_IMPULSE NMO_GUID(0x0c7e39bb, 0x16db20d5)
#define GUID_WAKE_UP NMO_GUID(0x38b851b5, 0x72ca74ac)
#define GUID_DELETE_SURFACES NMO_GUID(0x53bf75aa, 0x770c7021)
#define GUID_NOP NMO_GUID(0x302561c4, 0x0d282980)
#define GUID_SET_POSITION NMO_GUID(0xe456e78a, 0x456789aa)
#define GUID_OBJECT_RENAME NMO_GUID(0x4cae18cc, 0x03520c5a)
#define GUID_FORCE NMO_GUID(0x56e20c57, 0x0b926068)
#define GUID_COLL_DETECTION NMO_GUID(0x7435488d, 0x201d1188)
#define GUID_BUOYANCY NMO_GUID(0x2c015f2b, 0x5b147512)

#include "../../src/physics_ivp/physics_ivp.c"
#include "../../src/physics_ivp/checkpoint.h"
#ifdef NMO_HAS_CHECKPOINTS
#include "engine/nmo_engine_checkpoint_provider.h"
#endif

#ifndef NMO_TEST_BUOYANCY_FALLBACK_ONLY
/* The body records (the floor's, then the two balls'), handed out in `pool_order` */
static ivp_body_t pool[3];
static int pool_order[3];
static int pool_used;
static bool use_body_pool;

static void *order_allocate(void *user, size_t size, size_t alignment)
{
    if (use_body_pool && size == sizeof(ivp_body_t) && pool_used < 3) {
        return &pool[pool_order[pool_used++]];
    }
    return nmo_alloc(user, size, alignment);
}

static void order_free(void *user, void *ptr)
{
    for (size_t i = 0; i < 3; i++) {
        if (ptr == &pool[i]) return;
    }
    nmo_free(user, ptr);
}
#endif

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
        nmo_document_internal_arena(f->document), 8u * sizeof(nmo_vertex_t), _Alignof(nmo_vertex_t));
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

#ifndef NMO_TEST_BUOYANCY_FALLBACK_ONLY
typedef struct environment_test_heap {
    nmo_allocator_t base;
    size_t attempts, reject_at;
    unsigned rejected;
    bool measuring;
} environment_test_heap_t;

static void *allocate_environment_test_memory(void *user, size_t size, size_t alignment)
{
    environment_test_heap_t *heap = user;
    if (heap->measuring && ++heap->attempts == heap->reject_at) {
        ++heap->rejected;
        return NULL;
    }
    return nmo_alloc(&heap->base, size, alignment);
}

static void free_environment_test_memory(void *user, void *ptr)
{
    environment_test_heap_t *heap = user;
    nmo_free(&heap->base, ptr);
}

TEST(physics_ivp_order, a_failed_revival_listener_discards_the_world_and_allows_retry)
{
    nmo_allocator_tracking_t tracking;
    nmo_allocator_stats_t stats = {0};
    environment_test_heap_t heap = {0};
    heap.base = nmo_allocator_tracking_init(&tracking, nmo_allocator_default(), &stats);
    const nmo_allocator_t allocator = {allocate_environment_test_memory, free_environment_test_memory, &heap};
    engine_fixture_t f;
    fixture_begin_document_with_allocator(&f, &allocator);
    nmo_object_id_t id = entity(&f, "Ball", 0, 3, 0, 1, 1, 1, NULL);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit(&f, NULL);
    nmo_physics_ivp_t *physics = NULL;
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach(f.engine, &physics));
    heap.measuring = true;
    ASSERT_NOT_NULL(environment(physics));
    heap.measuring = false;
#ifdef NMO_IVP_HAS_OPTIONAL_COUNTER
    ASSERT_NULL(ivp_environment_get_performance_counter(physics->env));
#endif
    close_world(physics);
    size_t closed_bytes = stats.current_bytes;
    /* Registering the global revival listener is the last allocation in open. */
    ASSERT_TRUE(heap.attempts > 0);
    heap.reject_at = heap.attempts;
    heap.attempts = 0;
    heap.measuring = true;
    nmo_engine_physics_object_t desc = physical(id);
    void *handle = NULL;
    ASSERT_EQ(NMO_ERR_NOMEM, create_object(physics, &desc, &handle));
    heap.measuring = false;
    ASSERT_EQ(1u, heap.rejected);
    ASSERT_NULL(handle);
    ASSERT_NULL(physics->env);
    ASSERT_EQ(0u, nmo_physics_ivp_body_count(physics));
    ASSERT_EQ(closed_bytes, stats.current_bytes);
    ASSERT_EQ(NMO_OK, create_object(physics, &desc, &handle));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    for (int frame = 0; frame < 12; ++frame)
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    nmo_physics_ivp_body_state_t body;
    ASSERT_TRUE(nmo_physics_ivp_body_state_at(physics, 0, &body));
    ASSERT_FALSE(nmo_physics_ivp_body_states(physics, 1, SIZE_MAX, &body));
    ASSERT_TRUE(body.entity == id && body.present && body.position[1] < 3.0);
    float world[16];
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, id, world));
    ASSERT_TRUE(world[13] < 3.0f);
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_try_detach(physics));
    fixture_end(&f);
    ASSERT_EQ(0u, stats.current_bytes);
}

static void check_name_lifetime(bool region)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
#ifdef NMO_HAS_CHECKPOINTS
    if (region) f.region_capacity = 1024u * 1024u;
#else
    (void)region;
#endif
    nmo_object_id_t id = entity(&f, "Original", 0, 3, 0, 1, 1, 1, NULL);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t rename = fixture_block(&f, GUID_OBJECT_RENAME, "Rename");
    ASSERT_TRUE(rename != 0);
    fixture_input_int(&f, fixture_target(&f, rename), (int32_t)id);
    fixture_input_value(&f, BLOCK_PIN(&f, rename, 0), "Renamed", sizeof("Renamed"));
    fixture_link(&f, f.script_in, BLOCK_IN(&f, rename, 0), 0);
    fixture_commit(&f, NULL);

    nmo_physics_ivp_t *physics = NULL;
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach(f.engine, &physics));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    nmo_engine_physics_object_t desc = physical(id);
    void *handle = NULL;
    ASSERT_EQ(NMO_OK, create_object(physics, &desc, &handle));
    ivp_body_t *body = handle;
    ASSERT_NE(nmo_engine_object_name(f.engine, id), body->object->name);
    ASSERT_STR_EQ("Original", body->object->name);
#ifdef NMO_HAS_CHECKPOINTS
    nmo_engine_checkpoint_t *root = NULL;
    if (region) {
        ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture(f.engine, 0, &root));
    }
#endif
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_STR_EQ("Renamed", nmo_engine_object_name(f.engine, id));
    ASSERT_STR_EQ("Original", body->object->name);
#ifdef NMO_HAS_CHECKPOINTS
    if (root) {
        float expected[16], actual[16];
        ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, id, expected));
        /* Simulate a failed reopen while the physics manager expects a world. */
        close_world(physics);
        ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_checkpoint_status(f.engine, 0));
        ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, root));
        ASSERT_TRUE(nmo_engine_checkpoint_matches(f.engine, root));
        ASSERT_STR_EQ("Original", nmo_engine_object_name(f.engine, id));
        ASSERT_STR_EQ("Original", physics->bodies[0]->object->name);
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
        ASSERT_STR_EQ("Renamed", nmo_engine_object_name(f.engine, id));
        ASSERT_STR_EQ("Original", physics->bodies[0]->object->name);
        ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, id, actual));
        ASSERT_MEM_EQ(expected, actual, sizeof(actual));
        nmo_engine_checkpoint_destroy(root);
    }
#endif
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_try_detach(physics));
    fixture_end(&f);
}

TEST(physics_ivp_order, body_names_survive_scene_rename_and_checkpoint_restore)
{
    check_name_lifetime(false);
#ifdef NMO_HAS_CHECKPOINTS
    check_name_lifetime(true);
#endif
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
    nmo_allocator_t allocator = nmo_allocator_custom(
        order_allocate, order_free, nmo_engine_get_allocator(f.engine));
    void *handles[3] = {NULL, NULL, NULL};
    use_body_pool = true;
    if (ok) {
        /* Give the adapter's body records the pool without intercepting IVP allocations. */
        p->allocator = &allocator;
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
        ok = ok && pool_used == 3 &&
             (((ivp_body_t *)handles[2] < (ivp_body_t *)handles[1]) == second_below);
    }
    use_body_pool = false;
    if (ok) {
        const float at[3] = {-3.0f, 1.0f, 0.3f}, impulse[3] = {6.0f, 0.0f, 0.0f};
        push(p, handles[2], at, impulse);
        for (int frame = 0; frame < 90; frame++) {
            advance_world(p, f.engine, 1.0f / 60.0f);
            publish_poses(p, f.engine);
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

typedef struct impulse_execution_trace {
    const nmo_physics_ivp_t *adapter;
    nmo_object_id_t impulse;
    double omega;
} impulse_execution_trace_t;

static void trace_impulse_motion(const nmo_engine_event_t *event, void *user)
{
    impulse_execution_trace_t *trace = user;
    if (event->kind != NMO_ENGINE_EVENT_EXECUTE || event->behavior_id != trace->impulse ||
        trace->adapter->body_count != 1) return;
    const ivp_core_t *core = ivp_object_get_core(trace->adapter->bodies[0]->object);
    trace->omega = core->rot_speed.k[2] + core->rot_speed_change.k[2];
}

static void assert_native_impulse_projection(const float scale[3], double expected, double tolerance)
{
    engine_fixture_t f;
    fixture_begin(&f);
    const nmo_object_id_t body = f.owner_id;
    const nmo_object_id_t physicalize = fixture_block(&f, GUID_PHYSICALIZE, "Physicalize");
    const nmo_object_id_t impulse = fixture_block(&f, GUID_IMPULSE, "Near-parallel impulse");
    const nmo_object_id_t done = fixture_block(&f, GUID_NOP, "Done");
    ASSERT_TRUE(physicalize != 0 && impulse != 0 && done != 0);
    fixture_input_int(&f, fixture_target(&f, physicalize), (int32_t)body);
    fixture_input_int(&f, BLOCK_PIN(&f, physicalize, 5), 1);
    fixture_input_int(&f, BLOCK_PIN(&f, physicalize, 7), 0);
    fixture_input_int(&f, fixture_target(&f, impulse), (int32_t)body);
    fixture_input_int(&f, BLOCK_PIN(&f, impulse, 1), (int32_t)body);
    const float c = 0.866025403784f, s = 0.5f;
    fixture_input_value(&f, BLOCK_PIN(&f, impulse, 0), (float[3]){1, 0, 0}, 3u * sizeof(float));
    fixture_input_value(&f, BLOCK_PIN(&f, impulse, 2), (float[3]){c, s, 0}, 3u * sizeof(float));
    fixture_input_value(&f, BLOCK_PIN(&f, impulse, 4), &(float){1000.0f}, sizeof(float));
    fixture_link(&f, f.script_in, BLOCK_IN(&f, physicalize, 0), 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, impulse, 0), 1);
    fixture_link(&f, BLOCK_OUT(&f, impulse, 0), BLOCK_IN(&f, done, 0), 0);
    const nmo_behavior_state_t *state = fixture_state(&f, physicalize);
    ASSERT_NOT_NULL(state);
    const nmo_object_id_t shift = nmo_behavior_ref_array_get_id(&state->local_parameters, 3);
    fixture_commit(&f, NULL);
    const float pose[] = {
        c * scale[0], s * scale[0], 0, 0, -s * scale[1], c * scale[1], 0, 0,
        0, 0, scale[2], 0, 0, 0, 0, 1,
    };
    const float edited[] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 7, 0, 1};
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, body, pose, false));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, shift, (float[3]){0, 1, 0}, 3u * sizeof(float)));
    nmo_physics_ivp_t *adapter = NULL;
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach(f.engine, &adapter));
    impulse_execution_trace_t trace = {.adapter = adapter, .impulse = impulse, .omega = NAN};
    nmo_engine_set_trace(f.engine, trace_impulse_motion, &trace);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 0.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, body, edited, false));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 0.0f));
    ASSERT_EQ(1u, runs(&f, done));
    ASSERT_TRUE(isfinite(trace.omega));
    ASSERT_FLOAT_EQ(expected, trace.omega, tolerance);
    nmo_engine_set_trace(f.engine, NULL, NULL);
    nmo_physics_ivp_detach(adapter);
    fixture_end(&f);
}

TEST(physics_ivp_order, native_core_impulse_projects_before_rounding_the_world_impulse)
{
    if (sizeof(ivp_real_t) == sizeof(float)) TEST_SKIP("Double-precision IVP required");
    assert_native_impulse_projection((float[3]){1, 1, 1}, 8.95268112799e-6, 0.00000001);
    assert_native_impulse_projection((float[3]){2, 3, 2}, -333.4402771, 0.00005);
}

typedef struct impulse_query_reply {
    bool success;
    double point[3];
} impulse_query_reply_t;

typedef enum impulse_pose_reply {
    IMPULSE_POSE_LIVE,
    IMPULSE_POSE_UNAVAILABLE,
    IMPULSE_POSE_INVALID,
} impulse_pose_reply_t;

typedef struct impulse_probe {
    nmo_physics_ivp_t adapter; /* First member, shared with the adapter's hooks. */
    double point[3];
    float linear_x, angular[3];
    bool move_on_creation, suppress_publication;
    bool asleep_at_query, wake_queued_at_query;
    const impulse_query_reply_t *wide_reply, *narrow_reply;
    impulse_pose_reply_t pose_reply;
    unsigned wide_queries, narrow_queries, pose_reads, world_pushes;
} impulse_probe_t;

static nmo_status_t create_impulse_probe_body(void *data, const nmo_engine_physics_object_t *desc, void **handle)
{
    impulse_probe_t *probe = data;
    nmo_status_t status = create_object(data, desc, handle);
    if (status == NMO_OK && probe->move_on_creation) {
        ivp_body_t *body = *handle;
        const ivp_vec3r_t velocity = ivp_vec3r(0, 1, 0);
        ivp_object_async_add_speed_ws(body->object, &velocity);
    }
    return status;
}

static bool sample_core_world_point(impulse_probe_t *probe, ivp_body_t *body, const float point[3],
                                    double world[3])
{
    if (body == NULL || body->object == NULL) return false;
    ivp_transform_r_t core_pose;
    const ivp_core_t *core = ivp_object_get_core(body->object);
    probe->asleep_at_query = ivp_object_is_frozen(body->object);
    probe->wake_queued_at_query = core->is_in_wakeup_vec;
    ivp_core_calc_at_matrix(core, ivp_environment_get_time(probe->adapter.env), &core_pose);
    ivp_vec3r_t at = vec(point), result;
    ivp_transform_point(&result, &core_pose, &at);
    for (int i = 0; i < 3; i++) world[i] = result.k[i];
    return true;
}

static bool query_world_point(void *data, void *handle, const float point[3], double world[3])
{
    impulse_probe_t *probe = data;
    probe->wide_queries++;
    if (probe->wide_reply == NULL) return sample_core_world_point(probe, handle, point, world);
    memcpy(world, probe->wide_reply->point, sizeof(probe->wide_reply->point));
    return probe->wide_reply->success;
}

static bool query_world_point_f32(void *data, void *handle, const float point[3], float world[3])
{
    impulse_probe_t *probe = data;
    probe->narrow_queries++;
    if (probe->narrow_reply != NULL) {
        for (int i = 0; i < 3; i++) world[i] = (float)probe->narrow_reply->point[i];
        return probe->narrow_reply->success;
    }
    double sampled[3];
    if (!sample_core_world_point(probe, handle, point, sampled)) return false;
    for (int i = 0; i < 3; i++) world[i] = (float)sampled[i];
    return true;
}

static void observe_world_push(void *data, void *handle, const double point[3], const float impulse[3])
{
    impulse_probe_t *probe = data;
    ivp_body_t *body = handle;
    probe->world_pushes++;
    memcpy(probe->point, point, sizeof(probe->point));
    if (!isfinite(point[0]) || !isfinite(point[1]) || !isfinite(point[2])) return;
    ivp_vec3r_t at = ivp_vec3r(point[0], point[1], point[2]), by = vec(impulse);
    ivp_object_async_push_ws(body->object, &at, &by);
    const ivp_core_t *core = ivp_object_get_core(body->object);
    probe->linear_x = (float)(core->speed.k[0] + core->speed_change.k[0]);
    for (int i = 0; i < 3; i++) {
        probe->angular[i] = (float)(core->rot_speed.k[i] + core->rot_speed_change.k[i]);
    }
}

static void observe_world_push_f32(void *data, void *handle, const float point[3], const float impulse[3])
{
    const double wide[] = {point[0], point[1], point[2]};
    observe_world_push(data, handle, wide, impulse);
}

static bool observe_core_pose(void *data, void *handle, nmo_engine_physics_core_pose_t *out)
{
    impulse_probe_t *probe = data;
    probe->pose_reads++;
    if (probe->pose_reply == IMPULSE_POSE_UNAVAILABLE || !read_core_pose(data, handle, out)) return false;
    if (probe->pose_reply == IMPULSE_POSE_INVALID) out->axes[0][1] = NAN;
    const ivp_body_t *body = handle;
    probe->asleep_at_query = ivp_object_is_frozen(body->object);
    probe->wake_queued_at_query = ivp_object_get_core(body->object)->is_in_wakeup_vec;
    return true;
}

static void step_impulse_probe(void *data, nmo_engine_t *engine, float seconds)
{
    impulse_probe_t *probe = data;
    advance_world(data, engine, seconds);
    if (!probe->suppress_publication) publish_poses(data, engine);
}

static impulse_probe_t *install_world_impulse_probe(nmo_engine_t *engine, bool wide, bool with_pose)
{
    nmo_allocator_t *allocator = nmo_engine_get_allocator(engine);
    impulse_probe_t *probe = nmo_alloc_zeroed_array(allocator, 1, sizeof(*probe), 16);
    if (probe == NULL) return NULL;
    initialize_adapter(&probe->adapter, engine);
    probe->adapter.gravity = ivp_vec3r(0, 0, 0);
    const nmo_engine_physics_provider_t provider = {
        .user_data = probe, .create_object = create_impulse_probe_body, .destroy_object = destroy_object,
        .wake_up = wake_up, .push = wide ? NULL : observe_world_push_f32,
        .simulate = step_impulse_probe, .delete_surfaces = delete_surfaces,
    };
    const nmo_engine_physics_world_lifecycle_t lifecycle = {close_world, open_world};
    const nmo_engine_physics_provider_extensions_t extensions = {
        .struct_size = with_pose ? offsetof(nmo_engine_physics_provider_extensions_t, apply_impulse) : wide
            ? offsetof(nmo_engine_physics_provider_extensions_t, read_core_pose)
            : offsetof(nmo_engine_physics_provider_extensions_t, core_point_to_world_f64),
        .core_point_to_world = query_world_point_f32,
        .core_point_to_world_f64 = wide ? query_world_point : NULL,
        .push_world_f64 = wide ? observe_world_push : NULL,
        .read_core_pose = observe_core_pose,
    };
    if (nmo_engine_replace_physics_provider_ex(engine, &provider, &lifecycle, &extensions) != NMO_OK) {
        nmo_free(allocator, probe);
        return NULL;
    }
    return probe;
}

static nmo_object_id_t self_impulse(engine_fixture_t *f, nmo_object_id_t body, float point_x,
                                    float point_z)
{
    const nmo_object_id_t impulse = fixture_block(f, GUID_IMPULSE, "Impulse");
    if (impulse == 0 || fixture_target(f, impulse) == 0) return 0;
    fixture_input_int(f, fixture_target(f, impulse), (int32_t)body);
    fixture_input_int(f, BLOCK_PIN(f, impulse, 1), (int32_t)body);
    fixture_input_value(f, BLOCK_PIN(f, impulse, 0), (float[3]){point_x, 1, point_z}, 3u * sizeof(float));
    fixture_input_value(f, BLOCK_PIN(f, impulse, 2), (float[3]){1, 0, 0}, 3u * sizeof(float));
    fixture_input_value(f, BLOCK_PIN(f, impulse, 4), &(float){5.0f}, sizeof(float));
    return impulse;
}

static const float edited_pose[] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 7, 0, 1};

TEST(physics_ivp_order, queried_world_points_preserve_small_lever_arms_at_large_coordinates)
{
    for (int wide = 0; wide <= 1; wide++) {
        engine_fixture_t f;
        fixture_begin(&f);
        const nmo_object_id_t physicalize = fixture_block(&f, GUID_PHYSICALIZE, "Physicalize");
        const nmo_object_id_t impulse = self_impulse(&f, f.owner_id, 0.0f, 0.0f);
        ASSERT_TRUE(physicalize != 0 && impulse != 0);
        fixture_input_int(&f, fixture_target(&f, physicalize), (int32_t)f.owner_id);
        fixture_input_int(&f, BLOCK_PIN(&f, physicalize, 5), 1);
        fixture_link(&f, f.script_in, BLOCK_IN(&f, physicalize, 0), 0);
        fixture_link(&f, f.script_in, BLOCK_IN(&f, impulse, 0), 1);
        fixture_commit(&f, NULL);
        const float body_pose[] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 16777216.0f, 0, 1};
        ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, f.owner_id, body_pose, false));

        impulse_probe_t *probe = install_world_impulse_probe(f.engine, wide != 0, false);
        ASSERT_NOT_NULL(probe);
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        /* The scene can move independently of the frozen body. */
        ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, f.owner_id, edited_pose, false));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        const bool exact = wide != 0 && sizeof(ivp_real_t) > sizeof(float);
        ASSERT_TRUE(probe->point[1] == (exact ? 16777217.0 : 16777216.0));
        ASSERT_FLOAT_EQ(5.0f, probe->linear_x, 0.0001f);
        /* NeMo2's native core impulse yields -12.5. Its float world pin
           rounds the point onto the axis and yields zero instead. */
        ASSERT_FLOAT_EQ(exact ? -12.5f : 0.0f, probe->angular[2], 0.0001f);
        nmo_physics_ivp_detach(&probe->adapter);
        fixture_end(&f);
    }
}

static nmo_object_id_t fixture_rotated_shifted_ball(engine_fixture_t *f, float c, float s, float point_z)
{
    fixture_begin(f);
    const nmo_object_id_t body = f->owner_id;
    const nmo_object_id_t physicalize = fixture_block(f, GUID_PHYSICALIZE, "Physicalize shifted ball");
    const nmo_object_id_t impulse = self_impulse(f, body, 1.0f, point_z);
    const nmo_object_id_t done = fixture_block(f, GUID_NOP, "Done");
    if (physicalize == 0 || impulse == 0 || done == 0) return 0;
    fixture_input_int(f, fixture_target(f, physicalize), (int32_t)body);
    fixture_input_int(f, BLOCK_PIN(f, physicalize, 7), 0);
    fixture_link(f, f->script_in, BLOCK_IN(f, physicalize, 0), 0);
    fixture_link(f, f->script_in, BLOCK_IN(f, impulse, 0), 1);
    fixture_link(f, BLOCK_OUT(f, impulse, 0), BLOCK_IN(f, done, 0), 0);
    const nmo_behavior_state_t *state = fixture_state(f, physicalize);
    if (state == NULL) return 0;
    const nmo_object_id_t shift = nmo_behavior_ref_array_get_id(&state->local_parameters, 3);
    fixture_commit(f, NULL);
    const float pose[] = {c, s, 0, 0, -s, c, 0, 0, 0, 0, 1, 0, 16777216.0f, 16777216.0f, 0, 1};
    if (nmo_engine_set_entity_world_matrix(f->engine, body, pose, false) != NMO_OK ||
        nmo_engine_set_param_value(f->engine, shift, (float[3]){0, 1, 0}, 3u * sizeof(float)) != NMO_OK) {
        return 0;
    }
    return done;
}

TEST(physics_ivp_order, wide_world_queries_match_native_impulses_on_rotated_shifted_bodies)
{
    if (sizeof(ivp_real_t) == sizeof(float)) TEST_SKIP("Double-precision IVP required");
    const struct {
        float c, s, z;
        double point[3];
        float angular[3];
    } cases[] = {
        {0, 1, 0, {16777214.0, 16777217.0, 0}, {0, 0, -12.5f}},
        {0.866025403784f, 0.5f, 0.125f,
         {16777215.8660254, 16777218.2320508, 0.125}, {0.78125f, 1.353164792f, -17.07531738f}},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        engine_fixture_t f;
        const nmo_object_id_t done = fixture_rotated_shifted_ball(&f, cases[i].c, cases[i].s, cases[i].z);
        ASSERT_TRUE(done != 0);
        impulse_probe_t *probe = install_world_impulse_probe(f.engine, true, true);
        ASSERT_NOT_NULL(probe);
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, f.owner_id, edited_pose, false));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(1u, runs(&f, done));
        ASSERT_EQ(1u, probe->wide_queries);
        ASSERT_EQ(0u, probe->narrow_queries);
        ASSERT_EQ(0u, probe->pose_reads);
        ASSERT_EQ(1u, probe->world_pushes);
        ASSERT_FLOAT_EQ(5.0f, probe->linear_x, 0.0001f);
        for (int axis = 0; axis < 3; axis++) {
            ASSERT_TRUE(isfinite(probe->point[axis]) && isfinite(probe->angular[axis]));
            ASSERT_FLOAT_EQ(cases[i].point[axis], probe->point[axis], 0.000001);
            ASSERT_FLOAT_EQ(cases[i].angular[axis], probe->angular[axis], 0.00001f);
        }
        nmo_physics_ivp_detach(&probe->adapter);
        fixture_end(&f);
    }
}

TEST(physics_ivp_order, failed_world_queries_fall_back_without_truncating_the_published_core_point)
{
    const impulse_query_reply_t declined = {false, {41, 42, 43}};
    const impulse_query_reply_t nan = {true, {NAN, 42, 43}};
    const impulse_query_reply_t positive_infinity = {true, {41, INFINITY, 43}};
    const impulse_query_reply_t negative_infinity = {true, {41, 42, -INFINITY}};
    const struct {
        const impulse_query_reply_t *wide, *narrow;
        bool with_pose;
        impulse_pose_reply_t pose_reply;
    } cases[] = {
        {&declined, NULL, false, IMPULSE_POSE_LIVE},
        {&nan, NULL, true, IMPULSE_POSE_LIVE},
        {&declined, NULL, true, IMPULSE_POSE_UNAVAILABLE},
        {&declined, &declined, false, IMPULSE_POSE_LIVE},
        {&positive_infinity, &nan, true, IMPULSE_POSE_INVALID},
        {&negative_infinity, &positive_infinity, false, IMPULSE_POSE_LIVE},
        {&declined, &negative_infinity, false, IMPULSE_POSE_LIVE},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        engine_fixture_t f;
        const nmo_object_id_t done = fixture_rotated_shifted_ball(&f, 0, 1, 0);
        ASSERT_TRUE(done != 0);
        impulse_probe_t *probe = install_world_impulse_probe(f.engine, true, cases[i].with_pose);
        ASSERT_NOT_NULL(probe);
        probe->wide_reply = cases[i].wide;
        probe->narrow_reply = cases[i].narrow;
        probe->pose_reply = cases[i].pose_reply;
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        /* The body published its rigid pose. Only the entity pose changes. */
        ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, f.owner_id, edited_pose, false));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(1u, runs(&f, done));
        ASSERT_EQ(1u, probe->wide_queries);
        const bool live_pose = cases[i].with_pose && cases[i].pose_reply == IMPULSE_POSE_LIVE;
        ASSERT_EQ(live_pose ? 0u : 1u, probe->narrow_queries);
        ASSERT_EQ(cases[i].with_pose ? 1u : 0u, probe->pose_reads);
        ASSERT_EQ(1u, probe->world_pushes);
        const bool exact_point = live_pose || cases[i].narrow != NULL;
        ASSERT_TRUE(probe->point[0] == 16777214.0);
        ASSERT_TRUE(probe->point[1] == (exact_point ? 16777217.0 : 16777216.0));
        ASSERT_TRUE(probe->point[2] == 0.0);
        ASSERT_TRUE(isfinite(probe->angular[2]));
        ASSERT_FLOAT_EQ(5.0f, probe->linear_x, 0.0001f);
        const bool exact = exact_point && sizeof(ivp_real_t) > sizeof(float);
        ASSERT_FLOAT_EQ(exact ? -12.5f : 0.0f, probe->angular[2], 0.0001f);
        nmo_physics_ivp_detach(&probe->adapter);
        fixture_end(&f);
    }
}

TEST(physics_ivp_order, failed_queries_can_use_the_initial_pose_before_the_first_simulation)
{
    for (int mode = 0; mode < 4; mode++) {
        const bool with_wake = (mode & 1) != 0;
        const bool scaled = mode >= 2;
        engine_fixture_t f;
        fixture_begin(&f);
        const nmo_object_id_t body = f.owner_id;
        const nmo_object_id_t physicalize = fixture_block(&f, GUID_PHYSICALIZE, "Physicalize asleep");
        const nmo_object_id_t move = fixture_block(&f, GUID_SET_POSITION, "Move entity only");
        const nmo_object_id_t impulse = self_impulse(&f, body, 0, 0);
        const nmo_object_id_t done = fixture_block(&f, GUID_NOP, "Done");
        ASSERT_TRUE(physicalize != 0 && move != 0 && impulse != 0 && done != 0);
        fixture_input_int(&f, fixture_target(&f, physicalize), (int32_t)body);
        fixture_input_int(&f, BLOCK_PIN(&f, physicalize, 5), 1);
        fixture_input_int(&f, BLOCK_PIN(&f, physicalize, 7), 0);
        fixture_input_int(&f, fixture_target(&f, move), (int32_t)body);
        fixture_input_value(&f, BLOCK_PIN(&f, move, 0), (float[3]){0, 7, 0}, 3u * sizeof(float));
        fixture_link(&f, f.script_in, BLOCK_IN(&f, physicalize, 0), 0);
        fixture_link(&f, BLOCK_OUT(&f, physicalize, 0), BLOCK_IN(&f, move, 0), 0);
        nmo_object_id_t upstream = BLOCK_OUT(&f, move, 0);
        if (with_wake) {
            const nmo_object_id_t wake = fixture_block(&f, GUID_WAKE_UP, "Queue wake");
            ASSERT_TRUE(wake != 0);
            fixture_input_int(&f, fixture_target(&f, wake), (int32_t)body);
            fixture_link(&f, upstream, BLOCK_IN(&f, wake, 0), 0);
            upstream = BLOCK_OUT(&f, wake, 0);
        }
        fixture_link(&f, upstream, BLOCK_IN(&f, impulse, 0), 0);
        fixture_link(&f, BLOCK_OUT(&f, impulse, 0), BLOCK_IN(&f, done, 0), 0);
        const nmo_behavior_state_t *state = fixture_state(&f, physicalize);
        ASSERT_NOT_NULL(state);
        const nmo_object_id_t shift = nmo_behavior_ref_array_get_id(&state->local_parameters, 3);
        fixture_commit(&f, NULL);
        const float identity[] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        const float c = 0.866025403784f;
        const float scaled_pose[] = {2 * c, 1, 0, 0, -1.5f, 3 * c, 0, 0, 0, 0, 2, 0, 0, 0, 0, 1};
        ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, body, scaled ? scaled_pose : identity,
                                                            false));
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, shift, (float[3]){0, 1, 0}, 3u * sizeof(float)));

        impulse_probe_t *probe = install_world_impulse_probe(f.engine, true, false);
        ASSERT_NOT_NULL(probe);
        const impulse_query_reply_t unavailable = {false, {0, 0, 0}};
        probe->wide_reply = probe->narrow_reply = &unavailable;
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(1u, runs(&f, done));
        ASSERT_EQ(1u, probe->wide_queries);
        ASSERT_EQ(1u, probe->narrow_queries);
        ASSERT_EQ(1u, probe->world_pushes);
        /* NeMo2 samples the physicalized matrix before the scene edit.
           Nonuniform scale also affects the initial quaternion conversion. */
        ASSERT_TRUE(isfinite(probe->point[0]) && isfinite(probe->point[1]));
        ASSERT_FLOAT_EQ(scaled ? -1.2220797204 : 0, probe->point[0], 0.000001);
        ASSERT_FLOAT_EQ(scaled ? 1.5831996579 : 2, probe->point[1], 0.000001);
        ASSERT_FLOAT_EQ(5.0f, probe->linear_x, 0.0001f);
        ASSERT_FLOAT_EQ(scaled ? -9.8949985504 : -12.5, probe->angular[2], 0.0001);
        nmo_physics_ivp_detach(&probe->adapter);
        fixture_end(&f);
    }
}

TEST(physics_ivp_order, an_invalid_core_sample_does_not_reuse_an_earlier_impulse_sample)
{
    engine_fixture_t f;
    fixture_begin(&f);
    const nmo_object_id_t body = f.owner_id;
    const nmo_object_id_t physicalize = fixture_block(&f, GUID_PHYSICALIZE, "Physicalize");
    const nmo_object_id_t move = self_impulse(&f, body, 0, 0);
    const nmo_object_id_t turn = self_impulse(&f, body, 0, 0);
    const nmo_object_id_t done = fixture_block(&f, GUID_NOP, "Done");
    ASSERT_TRUE(physicalize != 0 && move != 0 && turn != 0 && done != 0);
    fixture_input_int(&f, fixture_target(&f, physicalize), (int32_t)body);
    fixture_input_int(&f, BLOCK_PIN(&f, physicalize, 7), 0);
    fixture_input_value(&f, BLOCK_PIN(&f, move, 2), (float[3]){0, 1, 0}, 3u * sizeof(float));
    fixture_link(&f, f.script_in, BLOCK_IN(&f, physicalize, 0), 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, move, 0), 1);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, turn, 0), 6);
    fixture_link(&f, BLOCK_OUT(&f, turn, 0), BLOCK_IN(&f, done, 0), 0);
    const nmo_behavior_state_t *state = fixture_state(&f, physicalize);
    ASSERT_NOT_NULL(state);
    const nmo_object_id_t shift = nmo_behavior_ref_array_get_id(&state->local_parameters, 3);
    fixture_commit(&f, NULL);
    const float identity[] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, body, identity, false));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, shift, (float[3]){0, 1, 0}, 3u * sizeof(float)));
    impulse_probe_t *probe = install_world_impulse_probe(f.engine, true, true);
    ASSERT_NOT_NULL(probe);
    const impulse_query_reply_t unavailable = {false, {0, 0, 0}};
    probe->wide_reply = probe->narrow_reply = &unavailable;
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, probe->pose_reads);
    ASSERT_TRUE(probe->point[1] == 2.0);
    ASSERT_FLOAT_EQ(0.0f, probe->angular[2], 0.0001f);
    for (int frame = 2; frame < 6; frame++) ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, body, edited_pose, false));
    probe->pose_reply = IMPULSE_POSE_INVALID;
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));

    /* The latest simulation publication gives the native lever arm after
       motion. The earlier core sample still places the point at Y=2. */
    ASSERT_EQ(1u, runs(&f, done));
    ASSERT_EQ(2u, probe->pose_reads);
    ASSERT_EQ(2u, probe->world_pushes);
    ASSERT_TRUE(isfinite(probe->point[1]) && isfinite(probe->angular[2]));
    ASSERT_FLOAT_EQ(2.27664345, probe->point[1], 0.00001);
    ASSERT_FLOAT_EQ(-12.5f, probe->angular[2], 0.0001f);
    nmo_physics_ivp_detach(&probe->adapter);
    fixture_end(&f);
}

TEST(physics_ivp_order, queried_impulses_follow_the_core_before_and_after_revival)
{
    for (int mode = 0; mode < 8; mode++) {
        const bool revived = (mode & 1) != 0;
        const bool with_pose = mode >= 4;
        const bool wide = mode >= 2 && mode < 6;
        engine_fixture_t f;
        fixture_begin(&f);
        const nmo_object_id_t body = f.owner_id;
        const nmo_object_id_t physicalize = fixture_block(&f, GUID_PHYSICALIZE, "Physicalize");
        const nmo_object_id_t wake = fixture_block(&f, GUID_WAKE_UP, "Wake");
        const nmo_object_id_t impulse = self_impulse(&f, body, 0.0f, 0.0f);
        ASSERT_TRUE(physicalize != 0 && wake != 0 && impulse != 0);
        fixture_input_int(&f, fixture_target(&f, physicalize), (int32_t)body);
        fixture_input_int(&f, fixture_target(&f, wake), (int32_t)body);
        fixture_input_int(&f, BLOCK_PIN(&f, physicalize, 7), 0);
        fixture_input_value(&f, BLOCK_PIN(&f, physicalize, 8), &(float){0.0f}, sizeof(float));
        fixture_link(&f, f.script_in, BLOCK_IN(&f, physicalize, 0), 0);
        fixture_link(&f, f.script_in, BLOCK_IN(&f, wake, 0), 5);
        fixture_link(&f, BLOCK_OUT(&f, wake, 0), BLOCK_IN(&f, impulse, 0), revived ? 1 : 0);
        const nmo_behavior_state_t *state = fixture_state(&f, physicalize);
        ASSERT_NOT_NULL(state);
        const nmo_object_id_t shift = nmo_behavior_ref_array_get_id(&state->local_parameters, 3);
        fixture_commit(&f, NULL);
        const float identity[] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, body, identity, false));
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, shift, (float[3]){0, 1, 0}, 3u * sizeof(float)));
        impulse_probe_t *probe = install_world_impulse_probe(f.engine, wide, with_pose);
        ASSERT_NOT_NULL(probe);
        const impulse_query_reply_t unavailable = {false, {0, 0, 0}};
        if (with_pose) probe->wide_reply = probe->narrow_reply = &unavailable;
        probe->move_on_creation = true;
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 135.0f));
        ASSERT_EQ(1u, probe->adapter.body_count);
        ivp_object_t *physical = probe->adapter.bodies[0]->object;
        ASSERT_FALSE(ivp_object_is_frozen(physical));
        ASSERT_TRUE(ivp_object_disable_simulation(physical));
        probe->suppress_publication = with_pose;
        for (int frame = 0; frame < 4; frame++) ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_TRUE(ivp_object_is_frozen(physical));
        if (revived) {
            ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 60.0f));
            ASSERT_FALSE(ivp_object_is_frozen(physical));
        }
        ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, body, edited_pose, false));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(with_pose ? 1u : 0u, probe->pose_reads);
        if (with_pose) {
            ASSERT_EQ(wide ? 1u : 0u, probe->wide_queries);
            ASSERT_EQ(wide ? 0u : 1u, probe->narrow_queries);
        }
        ASSERT_EQ(!revived, probe->asleep_at_query);
        ASSERT_EQ(!revived, probe->wake_queued_at_query);
        /* NeMo2 stops interpolation at the last PSI when it freezes. */
        ASSERT_FLOAT_EQ(2.030303, probe->point[1], 0.00001);
        ASSERT_FLOAT_EQ(5.0f, probe->linear_x, 0.0001f);
        ASSERT_FLOAT_EQ(-12.5f, probe->angular[2], 0.0001f);
        nmo_physics_ivp_detach(&probe->adapter);
        fixture_end(&f);
    }
}

TEST(physics_ivp_order, queried_impulses_follow_the_rotated_core_of_a_rebuilt_named_surface)
{
    for (int mode = 0; mode < 4; mode++) {
        const bool with_pose = mode >= 2;
        const bool unavailable_after_rebuild = mode == 3;
        engine_fixture_t f;
        fixture_begin_document(&f);
        nmo_object_id_t meshes[2];
        const nmo_object_id_t body = entity(&f, "Body", 0, 0, 0, 1, 1, 1, &meshes[0]);
        const nmo_object_id_t other = entity(&f, "New geometry", 0, 0, 0, 1, 1, 1, &meshes[1]);
        ASSERT_TRUE(body != 0 && other != 0);
        for (int i = 0; i < 2; i++) {
            nmo_mesh_state_t *mesh = fixture_state(&f, meshes[i]);
            ASSERT_NOT_NULL(mesh);
            const float center_y = i == 0 ? 1.0f : unavailable_after_rebuild ? 0.0f : 5.0f;
            for (size_t j = 0; j < 8; j++) mesh->vertices[j].position.y += center_y;
        }
        f.script_id = fixture_add_script(&f, "Script", &f.script_in);
        fixture_begin_edit(&f);
        const nmo_object_id_t blocks[] = {
            fixture_block(&f, GUID_PHYSICALIZE, "Original"),
            fixture_block(&f, GUID_PHYSICALIZE, "Rebuilt"),
        };
        const nmo_object_id_t remove = fixture_block(&f, GUID_PHYSICALIZE, "Unphysicalize");
        const nmo_object_id_t clear = fixture_block(&f, GUID_DELETE_SURFACES, "DeleteCollisionSurfaces");
        const nmo_object_id_t impulse = self_impulse(&f, body, 1.0f, 0.0f);
        ASSERT_TRUE(remove != 0 && clear != 0 && impulse != 0);
        for (int i = 0; i < 2; i++) {
            ASSERT_TRUE(blocks[i] != 0);
            fixture_input_int(&f, fixture_target(&f, blocks[i]), (int32_t)body);
            fixture_input_int(&f, BLOCK_PIN(&f, blocks[i], 5), 1);
            fixture_input_int(&f, BLOCK_PIN(&f, blocks[i], 6), 0);
            fixture_input_value(&f, BLOCK_PIN(&f, blocks[i], 10), "Shared", sizeof("Shared"));
            fixture_input_int(&f, BLOCK_PIN(&f, blocks[i], 11), (int32_t)meshes[i]);
            fixture_link(&f, f.script_in, BLOCK_IN(&f, blocks[i], 0), (uint32_t)(2 * i));
        }
        fixture_input_int(&f, fixture_target(&f, remove), (int32_t)body);
        fixture_link(&f, BLOCK_OUT(&f, blocks[0], 0), BLOCK_IN(&f, clear, 0), 0);
        if (with_pose) {
            const nmo_object_id_t first_impulse = self_impulse(&f, body, 1.0f, 0.0f);
            ASSERT_TRUE(first_impulse != 0);
            fixture_link(&f, BLOCK_OUT(&f, blocks[0], 0), BLOCK_IN(&f, first_impulse, 0), 0);
        }
        fixture_link(&f, f.script_in, BLOCK_IN(&f, remove, 1), 1);
        fixture_link(&f, f.script_in, BLOCK_IN(&f, impulse, 0), 3);
        fixture_commit(&f, NULL);

        impulse_probe_t *probe = install_world_impulse_probe(f.engine, mode != 0, with_pose);
        ASSERT_NOT_NULL(probe);
        const impulse_query_reply_t unavailable = {false, {0, 0, 0}};
        if (with_pose) probe->wide_reply = probe->narrow_reply = &unavailable;
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_TRUE(nmo_engine_physics_object(f.engine, body, NULL));
        if (with_pose) {
            /* NeMo2's original shape centers at world Y=1 and is unrotated. */
            ASSERT_EQ(1u, probe->pose_reads);
            ASSERT_TRUE(isfinite(probe->point[0]) && isfinite(probe->point[1]));
            ASSERT_FLOAT_EQ(1.0, probe->point[0], 0.00001);
            ASSERT_FLOAT_EQ(2.0, probe->point[1], 0.00001);
            ASSERT_FLOAT_EQ(-10.6066017f, probe->angular[2], 0.0001f);
        }
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_FALSE(nmo_engine_physics_object(f.engine, body, NULL));
        const float rotated[] = {0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, body, rotated, false));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_TRUE(nmo_engine_physics_object(f.engine, body, NULL));
        if (unavailable_after_rebuild) {
            /* The centered replacement matches its entity pose. A declined
               read must not recover the sample from the original body. */
            probe->pose_reply = IMPULSE_POSE_UNAVAILABLE;
        } else {
            ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, body, edited_pose, false));
        }
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        if (with_pose) {
            ASSERT_EQ(2u, probe->wide_queries);
            ASSERT_EQ(unavailable_after_rebuild ? 1u : 0u, probe->narrow_queries);
            ASSERT_EQ(2u, probe->pose_reads);
            ASSERT_EQ(2u, probe->world_pushes);
        }
        /* NeMo2's rebuilt rotated hull centers at (-5,0,0) or (0,0,0),
           respectively, after its named surface was cleared. */
        ASSERT_FLOAT_EQ(unavailable_after_rebuild ? -1.0 : -6.0, probe->point[0], 0.00001);
        ASSERT_FLOAT_EQ(1.0, probe->point[1], 0.00001);
        ASSERT_FLOAT_EQ(5.0f, probe->linear_x, 0.0001f);
        ASSERT_FLOAT_EQ(-10.6066017f, probe->angular[2], 0.0001f);
        nmo_physics_ivp_detach(&probe->adapter);
        fixture_end(&f);
    }
}
#endif

typedef struct buoyancy_failure_heap {
    nmo_allocator_t base;
    size_t fail_size;
    size_t fail_at;
    size_t allocation_attempts;
    unsigned failures;
    bool measuring;
    bool sustain_failure;
    bool out_of_memory;
    void *liquid, *attacher;
    char releases[3];
    unsigned release_count;
} buoyancy_failure_heap_t;

static void *allocate_buoyancy_test_memory(void *user, size_t size, size_t alignment)
{
    buoyancy_failure_heap_t *heap = user;
    if (heap->measuring) heap->allocation_attempts++;
    if ((heap->fail_size != 0 && size == heap->fail_size) ||
        (heap->fail_at != 0 && heap->allocation_attempts == heap->fail_at)) {
        heap->fail_size = 0;
        heap->fail_at = 0;
        heap->out_of_memory = heap->sustain_failure;
        heap->failures++;
        return NULL;
    }
    if (heap->out_of_memory) {
        heap->failures++;
        return NULL;
    }
    return nmo_alloc(&heap->base, size, alignment);
}

static void free_buoyancy_test_memory(void *user, void *ptr)
{
    buoyancy_failure_heap_t *heap = user;
    if (ptr != NULL && ptr == heap->attacher) {
        heap->releases[heap->release_count++] = 'a';
        heap->attacher = NULL;
    }
    if (ptr != NULL && ptr == heap->liquid) {
        heap->releases[heap->release_count++] = 'l';
        heap->liquid = NULL;
    }
    nmo_free(&heap->base, ptr);
}

typedef struct {
    nmo_object_id_t buoyancy;
    buoyancy_failure_heap_t *heap;
} buoyancy_failure_trace_t;

static void recover_allocator_after_buoyancy(const nmo_engine_event_t *event, void *user)
{
    buoyancy_failure_trace_t *trace = user;
    if (event->kind == NMO_ENGINE_EVENT_EXECUTE && event->behavior_id == trace->buoyancy) {
        trace->heap->measuring = false;
        trace->heap->out_of_memory = false;
    }
}

static void check_buoyancy_installation(bool initial_overlap, bool sustain_failure,
                                        size_t fail_at, size_t fail_size_override,
                                        size_t *measure_attempts)
{
    const bool measure_installation = measure_attempts != NULL;
    nmo_allocator_stats_t stats = {0};
    nmo_allocator_tracking_t tracking;
    buoyancy_failure_heap_t heap = {
        .base = nmo_allocator_tracking_init(&tracking, nmo_allocator_default(), &stats),
    };
    const nmo_allocator_t allocator = {allocate_buoyancy_test_memory, free_buoyancy_test_memory, &heap};
    engine_fixture_t f;
    fixture_begin_document_with_allocator(&f, &allocator);
    nmo_object_id_t pool_mesh = 0, crate_mesh = 0, later_mesh = 0;
    nmo_object_id_t pool_body = entity(&f, "Pool", 0, 0, 0, 5, 0.5f, 5, &pool_mesh);
    nmo_object_id_t crate = entity(&f, "Crate", 0, initial_overlap ? 0.75f : 2.0f, 0,
                                  0.5f, 0.5f, 0.5f, &crate_mesh);
    const bool separate_later_body = initial_overlap && sustain_failure;
    nmo_object_id_t later_body = separate_later_body
        ? entity(&f, "Later crate", 3.0f, 2.0f, 0, 0.5f, 0.5f, 0.5f, &later_mesh) : crate;
    nmo_object_id_t x = entity(&f, "Surface X", 1, 0, 0, 0.1f, 0.1f, 0.1f, NULL);
    nmo_object_id_t z = entity(&f, "Surface Z", 0, 0, 1, 0.1f, 0.1f, 0.1f, NULL);
    ASSERT_TRUE(pool_body != 0 && crate != 0 && later_body != 0 && x != 0 && z != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    const nmo_object_id_t bodies[] = {pool_body, crate, later_body};
    const nmo_object_id_t meshes[] = {pool_mesh, crate_mesh, later_mesh};
    const char *names[] = {"Pool", "Crate", "Later crate"};
    const int body_count = separate_later_body ? 3 : 2;
    nmo_object_id_t physical_pool = 0;
    for (int i = 0; i < body_count; i++) {
        nmo_object_id_t physical = fixture_block(&f, GUID_PHYSICALIZE, "Physicalize");
        ASSERT_TRUE(physical != 0);
        if (i == 0) physical_pool = physical;
        fixture_input_int(&f, fixture_target(&f, physical), (int32_t)bodies[i]);
        fixture_input_int(&f, BLOCK_PIN(&f, physical, 11), (int32_t)meshes[i]);
        const char *name = names[i];
        fixture_input_value(&f, BLOCK_PIN(&f, physical, 10), name, strlen(name) + 1u);
        fixture_input_int(&f, BLOCK_PIN(&f, physical, 0), i == 0);
        fixture_input_int(&f, BLOCK_PIN(&f, physical, 5), i == 1 && initial_overlap);
        const bool later = sustain_failure && bodies[i] == later_body;
        fixture_link(&f, f.script_in, BLOCK_IN(&f, physical, 0), later ? 2 : 0);
    }
#ifndef NMO_IVP_HAS_PHANTOM_ROLLBACK
    nmo_object_id_t pool_force = fixture_block(&f, GUID_FORCE, "Pool Force");
    nmo_object_id_t pool_listen = fixture_block(&f, GUID_COLL_DETECTION, "Pool Listen");
    ASSERT_TRUE(pool_force != 0 && pool_listen != 0);
    fixture_input_int(&f, fixture_target(&f, pool_force), (int32_t)pool_body);
    fixture_input_int(&f, fixture_target(&f, pool_listen), (int32_t)pool_body);
    const float force_vec[3] = {0.0f, 1.0f, 0.0f};
    fixture_input_value(&f, BLOCK_PIN(&f, pool_force, 2), force_vec, sizeof(force_vec));
    fixture_link(&f, f.script_in, BLOCK_IN(&f, pool_force, 0), 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, pool_listen, 0), 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, physical_pool, 0), 100);
#else
    (void)physical_pool;
#endif
    if (initial_overlap) {
        nmo_object_id_t wake = fixture_block(&f, GUID_WAKE_UP, "Wake crate");
        ASSERT_TRUE(wake != 0);
        fixture_input_int(&f, fixture_target(&f, wake), (int32_t)crate);
        fixture_link(&f, f.script_in, BLOCK_IN(&f, wake, 0), 2);
    }
    nmo_object_id_t buoyancy = fixture_block(&f, GUID_BUOYANCY, "Buoyancy");
    nmo_object_id_t duplicate = fixture_block(&f, GUID_BUOYANCY, "Second Buoyancy");
    nmo_object_id_t remove = fixture_block(&f, GUID_PHYSICALIZE, "Unphysicalize pool");
    nmo_object_id_t out = fixture_block(&f, GUID_NOP, "After Buoyancy");
    ASSERT_TRUE(buoyancy != 0 && duplicate != 0 && remove != 0 && out != 0);
    fixture_input_int(&f, fixture_target(&f, buoyancy), (int32_t)pool_body);
    fixture_input_int(&f, fixture_target(&f, duplicate), (int32_t)pool_body);
    fixture_input_int(&f, fixture_target(&f, remove), (int32_t)pool_body);
    const nmo_object_id_t points[] = {pool_body, z, x, pool_body, pool_body};
    for (size_t i = 0; i < 5; i++) {
        fixture_input_int(&f, BLOCK_PIN(&f, buoyancy, i), (int32_t)points[i]);
        fixture_input_int(&f, BLOCK_PIN(&f, duplicate, i), (int32_t)points[i]);
    }
    fixture_link(&f, f.script_in, BLOCK_IN(&f, buoyancy, 0), 1);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, buoyancy, 0), 101);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, duplicate, 0), 102);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, remove, 1), 103);
    fixture_link(&f, BLOCK_OUT(&f, buoyancy, 0), BLOCK_IN(&f, out, 0), 0);
    nmo_object_id_t installed = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, buoyancy, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_BOOL, "Installed", &installed));
    fixture_commit(&f, NULL);
    nmo_physics_ivp_t *physics = NULL;
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach(f.engine, &physics));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    buoyancy_failure_trace_t trace = {.buoyancy = buoyancy, .heap = &heap};
    if (sustain_failure || measure_installation) {
        nmo_engine_set_trace(f.engine, recover_allocator_after_buoyancy, &trace);
    }
    heap.sustain_failure = sustain_failure;
    heap.measuring = measure_installation || fail_at != 0;
    heap.fail_at = fail_at;
    if (fail_size_override != 0) {
        heap.fail_size = fail_size_override;
    } else if (!heap.measuring) {
        heap.fail_size = initial_overlap
            ? sizeof(ivp_buoyancy_core_data_t) : sizeof(ivp_buoyancy_attacher_t);
    }
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_FALSE(heap.measuring);
    ASSERT_EQ(1u, runs(&f, out));
    int32_t value = 0;
    read_value(&f, installed, &value, sizeof(value));
    if (measure_installation) {
        ASSERT_EQ(1, value);
        *measure_attempts = heap.allocation_attempts;
        nmo_physics_ivp_detach(physics);
        fixture_end(&f);
        ASSERT_EQ(0u, stats.current_bytes);
        return;
    }
    ASSERT_TRUE(heap.failures >= 1u);
    ASSERT_FALSE(heap.out_of_memory);
    if (sustain_failure) {
        nmo_engine_set_trace(f.engine, NULL, NULL);
        ASSERT_FALSE(nmo_engine_physics_object(f.engine, later_body, NULL));
    } else {
        ASSERT_EQ(1u, heap.failures);
    }
    heap.sustain_failure = false;
    ASSERT_EQ(0, value);
    const bool pool_alive = nmo_engine_physics_object(f.engine, pool_body, NULL);
#ifdef NMO_IVP_HAS_PHANTOM_ROLLBACK
    ASSERT_TRUE(pool_alive);
#else
    if (fail_size_override == sizeof(ivp_liquid_t)) {
        ASSERT_TRUE(pool_alive);
    }
    if (!pool_alive) {
        nmo_physics_ivp_diagnostic_t diag;
        ASSERT_TRUE(nmo_physics_ivp_diagnostic(physics, &diag));
        ASSERT_EQ(0u, diag.liquid_count);
        ASSERT_EQ(0u, diag.joint_count);
        ASSERT_EQ(0u, physics->liquid_count);
        ASSERT_EQ(0u, physics->joint_count);
        for (size_t i = 0; i < physics->body_count; i++) {
            ASSERT_NE(pool_body, physics->bodies[i]->entity);
        }
    } else {
        ASSERT_EQ(1u, physics->joint_count);
    }
#endif
    for (int frame = 2; frame < 100; frame++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    }
    float pose[16];
    ASSERT_TRUE(nmo_engine_physics_object(f.engine, crate, NULL));
    if (pool_alive) {
        ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, crate, pose));
        ASSERT_TRUE(pose[13] > 0.9f && pose[13] < 1.2f);
    }
    if (separate_later_body) {
        ASSERT_TRUE(nmo_engine_physics_object(f.engine, later_body, NULL));
        if (pool_alive) {
            ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, later_body, pose));
            ASSERT_TRUE(pose[13] > 0.9f && pose[13] < 1.2f);
        }
    }
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_TRUE(nmo_engine_physics_object(f.engine, pool_body, NULL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(2u, runs(&f, out));
    read_value(&f, installed, &value, sizeof(value));
    ASSERT_EQ(1, value);
    ASSERT_EQ(1u, physics->liquid_count);
    ivp_liquid_t *liquid = physics->liquids[0];
    ASSERT_NOT_NULL(liquid);
    heap.liquid = liquid;
    heap.attacher = liquid->attacher;
    ASSERT_NOT_NULL(heap.attacher);
    unsigned failures = heap.failures;
    heap.fail_size = sizeof(ivp_buoyancy_attacher_t);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(failures + 1u, heap.failures);
    ASSERT_NOT_NULL(heap.attacher); /* The failed install did not touch the existing phantom. */
    ASSERT_TRUE(nmo_engine_physics_object(f.engine, pool_body, NULL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_FALSE(nmo_engine_physics_object(f.engine, pool_body, NULL));
    read_value(&f, installed, &value, sizeof(value));
    ASSERT_EQ(0, value);
    ASSERT_STR_EQ("a", heap.releases);
    ASSERT_NOT_NULL(heap.liquid);
    nmo_physics_ivp_detach(physics);
    ASSERT_STR_EQ("al", heap.releases);
    fixture_end(&f);
    ASSERT_EQ(0u, stats.current_bytes);
}

TEST(physics_ivp_order, buoyancy_rejects_null_desc_and_coreless_phantom_without_leaking)
{
    nmo_allocator_stats_t stats = {0};
    nmo_allocator_tracking_t tracking;
    buoyancy_failure_heap_t heap = {
        .base = nmo_allocator_tracking_init(&tracking, nmo_allocator_default(), &stats),
    };
    const nmo_allocator_t allocator = {allocate_buoyancy_test_memory, free_buoyancy_test_memory, &heap};
    engine_fixture_t f;
    fixture_begin_document_with_allocator(&f, &allocator);
    nmo_object_id_t pool_id = entity(&f, "Pool", 0, 0, 0, 1, 1, 1, NULL);
    nmo_object_id_t second_id = entity(&f, "Pool2", 10, 0, 0, 1, 1, 1, NULL);
    ASSERT_TRUE(pool_id != 0 && second_id != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit(&f, NULL);

    nmo_physics_ivp_t *physics = NULL;
    ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach(f.engine, &physics));

    nmo_engine_physics_object_t desc = physical(pool_id);
    desc.fixed = true;
    void *handle1 = NULL;
    ASSERT_EQ(NMO_OK, create_object(physics, &desc, &handle1));
    ivp_body_t *body1 = handle1;

    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, add_buoyancy(physics, handle1, NULL));
    ASSERT_NOT_NULL(body1->object);
    ASSERT_NULL(ivp_object_get_controller_phantom(body1->object));
    ASSERT_EQ(0u, physics->liquid_count);

    ivp_template_phantom_t tmpl;
    ivp_template_phantom_init(&tmpl);
    ivp_controller_phantom_t *existing = ivp_object_convert_to_phantom(body1->object, &tmpl);
    ASSERT_NOT_NULL(existing);
    ASSERT_NULL(ivp_controller_phantom_get_intruding_cores(existing));

    const nmo_engine_physics_buoyancy_t buoyancy_desc = {
        .object = pool_id,
        .surface = {{0, 0, 0}, {0, 0, 1}, {1, 0, 0}},
        .density = 998.0f,
    };
    ASSERT_EQ(NMO_ERR_INVALID_STATE, add_buoyancy(physics, handle1, &buoyancy_desc));
    ASSERT_NOT_NULL(body1->object);
    ASSERT_EQ(existing, ivp_object_get_controller_phantom(body1->object));
    ASSERT_EQ(0u, physics->liquid_count);

    desc = physical(second_id);
    desc.fixed = true;
    void *handle2 = NULL;
    ASSERT_EQ(NMO_OK, create_object(physics, &desc, &handle2));
    ivp_body_t *body2 = handle2;
    heap.fail_size = sizeof(ivp_buoyancy_attacher_t);
    nmo_engine_physics_buoyancy_t buoyancy_desc2 = buoyancy_desc;
    buoyancy_desc2.object = second_id;
    const nmo_status_t status = add_buoyancy(physics, handle2, &buoyancy_desc2);
    ASSERT_EQ(1u, heap.failures);
    ASSERT_EQ(0u, physics->liquid_count);
#ifdef NMO_IVP_HAS_PHANTOM_ROLLBACK
    ASSERT_EQ(NMO_ERR_NOMEM, status);
    ASSERT_NOT_NULL(body2->object);
    ASSERT_NULL(ivp_object_get_controller_phantom(body2->object));
#else
    ASSERT_EQ(NMO_ERR_CORRUPT, status);
    ASSERT_NULL(body2->object);
#endif

    nmo_physics_ivp_detach(physics);
    fixture_end(&f);
    ASSERT_EQ(0u, stats.current_bytes);
}

static void check_buoyancy_allocation_attempts(bool initial_overlap)
{
    size_t allocation_attempts = 0;
    check_buoyancy_installation(initial_overlap, true, 0, 0, &allocation_attempts);
    ASSERT_TRUE(allocation_attempts > 0);
    for (size_t attempt = 1; attempt <= allocation_attempts; attempt++) {
        check_buoyancy_installation(initial_overlap, true, attempt, 0, NULL);
    }
}

#ifdef NMO_IVP_HAS_PHANTOM_ROLLBACK
TEST(physics_ivp_order, a_failed_buoyancy_installation_leaves_the_pool_solid)
{
    check_buoyancy_installation(false, false, 0, 0, NULL);
}

TEST(physics_ivp_order, a_failed_initial_buoyancy_attachment_restores_solid_contacts)
{
    check_buoyancy_installation(true, false, 0, 0, NULL);
}

TEST(physics_ivp_order, the_pool_stays_solid_for_later_bodies_after_sustained_allocation_failure)
{
    check_buoyancy_installation(false, true, 0, 0, NULL);
}

TEST(physics_ivp_order, any_failed_installation_allocation_allows_later_contacts_and_retry)
{
    check_buoyancy_allocation_attempts(false);
}

TEST(physics_ivp_order, any_failed_attachment_keeps_existing_and_later_contacts)
{
    check_buoyancy_allocation_attempts(true);
}
#else
TEST(physics_ivp_order, a_preconversion_buoyancy_failure_leaves_the_pool_solid)
{
    check_buoyancy_installation(false, false, 0, sizeof(ivp_liquid_t), NULL);
}

TEST(physics_ivp_order, a_failed_buoyancy_attacher_without_rollback_retires_the_pool)
{
    check_buoyancy_installation(false, false, 0, 0, NULL);
}

TEST(physics_ivp_order, a_failed_initial_buoyancy_attachment_without_rollback_retires_the_pool)
{
    check_buoyancy_installation(true, false, 0, 0, NULL);
}

TEST(physics_ivp_order, the_pool_handles_sustained_allocation_failure_without_rollback)
{
    check_buoyancy_installation(false, true, 0, 0, NULL);
}

TEST(physics_ivp_order, any_failed_installation_allocation_recovers_without_rollback)
{
    check_buoyancy_allocation_attempts(false);
}

TEST(physics_ivp_order, any_failed_attachment_allocation_recovers_without_rollback)
{
    check_buoyancy_allocation_attempts(true);
}
#endif

#if defined(NMO_HAS_CHECKPOINTS) && !defined(NMO_TEST_BUOYANCY_FALLBACK_ONLY)
typedef struct branch_world {
    engine_fixture_t fixture;
    nmo_physics_ivp_t *physics;
    nmo_engine_physics_object_t floor;
    nmo_object_id_t mesh;
    void *ball;
} branch_world_t;

static void open_branch_world(branch_world_t *world, bool region, nmo_physics_ivp_geometry_cache_t *cache)
{
    engine_fixture_t *f = &world->fixture;
    fixture_begin_document(f);
    if (region) f->region_capacity = 1024u * 1024u;
    world->floor = physical(entity(f, "Floor", 0, 0, 0, 5, 0.5f, 5, &world->mesh));
    world->floor.shape = NMO_ENGINE_PHYSICS_POLYGON;
    world->floor.fixed = true;
    world->floor.collision_surface = "Floor";
    world->floor.convex = &world->mesh;
    world->floor.convex_count = 1;
    nmo_engine_physics_object_t ball = physical(entity(f, "Ball", 0, 3, 0, 1, 1, 1, NULL));
    ball.start_frozen = true;
    f->script_id = fixture_add_script(f, "Script", &f->script_in);
    fixture_begin_edit(f);
    fixture_commit(f, NULL);
    if (cache) {
        ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach_shared(f->engine, cache, &world->physics));
    } else {
        ASSERT_EQ(NMO_OK, nmo_physics_ivp_attach(f->engine, &world->physics));
    }
    void *floor;
    ASSERT_EQ(NMO_OK, create_object(world->physics, &world->floor, &floor));
    ASSERT_EQ(NMO_OK, create_object(world->physics, &ball, &world->ball));
}

static void compare_bodies(branch_world_t *world, nmo_physics_ivp_body_state_t expected[90][2],
                           bool record)
{
    wake_up(world->physics, world->ball);
    for (size_t frame = 0; frame < 90; ++frame) {
        advance_world(world->physics, world->fixture.engine, 1.0f / 60.0f);
        if (record) {
            ASSERT_TRUE(nmo_physics_ivp_body_states(world->physics, 0, 2, expected[frame]));
            continue;
        }
        for (size_t i = 0; i < 2; ++i) {
            nmo_physics_ivp_body_state_t actual, *ref = &expected[frame][i];
            ASSERT_TRUE(nmo_physics_ivp_body_state_at(world->physics, i, &actual));
            ASSERT_EQ(actual.entity, ref->entity);
            ASSERT_EQ(actual.movement, ref->movement);
            ASSERT_EQ(actual.fixed, ref->fixed);
            ASSERT_EQ(actual.present, ref->present);
            ASSERT_EQ(memcmp(actual.position, ref->position, sizeof(actual.position)), 0);
            ASSERT_EQ(memcmp(actual.orientation, ref->orientation, sizeof(actual.orientation)), 0);
            ASSERT_EQ(memcmp(actual.velocity, ref->velocity, sizeof(actual.velocity)), 0);
            ASSERT_EQ(memcmp(actual.angular_velocity, ref->angular_velocity, sizeof(actual.angular_velocity)), 0);
        }
    }
}

#ifdef NMO_IVP_QBVH
static nmo_ivp_shape_t *two_triangle_shape(nmo_physics_ivp_t *p)
{
    ivp_ledge_soup_t soup;
    ivp_ledge_soup_init(&soup, &p->ivp_allocator);
    for (int i = 0; i < 2; ++i) {
        float x = (float)i * 3.0f;
        ivp_vec3f_t points[] = {ivp_vec3f(x, 0, 0), ivp_vec3f(x + 1, 0, 0), ivp_vec3f(x, 0, 1)};
        ivp_compact_ledge_t *ledge = ivp_build_convex_ledge(soup.alloc, points, 3);
        if (!ledge || !add_ledge(&soup, ledge)) {
            finish_surface(&soup, false);
            return NULL;
        }
    }
    return own_surface(p, finish_surface(&soup, true));
}

typedef struct ledge_pair {
    size_t count;
    const ivp_compact_ledge_t *ledges[2];
} ledge_pair_t;

static void collect_ledge(void *ctx, const ivp_compact_ledge_t *ledge)
{
    ledge_pair_t *pair = ctx;
    if (pair->count < 2) pair->ledges[pair->count] = ledge;
    ++pair->count;
}

TEST(physics_ivp_order, qbvh_follows_the_canonical_surface_and_preserves_query_order)
{
    for (int shared = 0; shared <= 1; ++shared) {
        nmo_physics_ivp_geometry_cache_t *cache = shared ? nmo_physics_ivp_geometry_cache_create() : NULL;
        if (shared) ASSERT_NOT_NULL(cache);
        branch_world_t world;
        open_branch_world(&world, true, cache);
        ASSERT_TRUE(world.physics->shapes[0]->surman.qbvh == NULL); /* single convex */
        size_t start = nmo_physics_ivp_geometry_cache_bytes(cache);
        nmo_ivp_shape_t *a = two_triangle_shape(world.physics);
        ASSERT_NOT_NULL(a);
        ASSERT_NOT_NULL(a->surman.qbvh);
        size_t bytes = ivp_qbvh_memory_bytes(a->surman.qbvh);
        ASSERT_TRUE(bytes > 0);
        size_t used = nmo_physics_ivp_geometry_cache_bytes(cache);
        if (shared) {
            ASSERT_TRUE(used >= start + bytes);
            nmo_ivp_shape_t *b = two_triangle_shape(world.physics);
            ASSERT_NOT_NULL(b);
            ASSERT_EQ(a->surman.qbvh, b->surman.qbvh);
            ASSERT_EQ(used, nmo_physics_ivp_geometry_cache_bytes(cache));
            nmo_ivp_release_shape(a);
            a = b;
        } else {
            ASSERT_TRUE(a->surface_bytes >= bytes);
        }
        const double center[3] = {0, 0, 0};
        ledge_pair_t expected = {0}, actual = {0};
        ivp_surman_polygon_surface_ledges_within_radius(a->surman.compact_surface,
                center, 10, NULL, collect_ledge, &expected);
        ivp_surman_get_all_ledges_within_radius(&a->surman.base, center, 10, NULL, NULL,
                                               collect_ledge, &actual);
        ASSERT_EQ(2u, actual.count);
        ASSERT_EQ(expected.count, actual.count);
        ASSERT_EQ(expected.ledges[0], actual.ledges[0]);
        ASSERT_EQ(expected.ledges[1], actual.ledges[1]);
        nmo_ivp_release_shape(a);
        ASSERT_EQ(start, nmo_physics_ivp_geometry_cache_bytes(cache));
        nmo_physics_ivp_detach(world.physics);
        fixture_end(&world.fixture);
        nmo_physics_ivp_geometry_cache_destroy(cache);
    }
}
#endif

TEST(physics_ivp_order, siblings_keep_geometry_and_replay_the_independent_contact_trajectory)
{
    branch_world_t legacy, world, foreign;
    nmo_physics_ivp_body_state_t expected[90][2];
    open_branch_world(&legacy, false, NULL);
    compare_bodies(&legacy, expected, true);
    bool bounced = false;
    for (size_t i = 1; i < 90; ++i) {
        if (expected[i - 1][1].velocity[1] < 0 && expected[i][1].velocity[1] > 0) bounced = true;
    }
    ASSERT_TRUE(bounced);
    nmo_physics_ivp_detach(legacy.physics);
    fixture_end(&legacy.fixture);

    nmo_physics_ivp_geometry_cache_t *cache = nmo_physics_ivp_geometry_cache_create();
    ASSERT_NOT_NULL(cache);
    size_t empty = nmo_physics_ivp_geometry_cache_bytes(cache);
    open_branch_world(&world, true, cache);
    size_t occupied = nmo_physics_ivp_geometry_cache_bytes(cache);
    ASSERT_TRUE(occupied > empty);
    open_branch_world(&foreign, true, cache);
    ASSERT_EQ(occupied, nmo_physics_ivp_geometry_cache_bytes(cache));
    ASSERT_NE(world.physics->shapes[0], foreign.physics->shapes[0]);
    ASSERT_EQ(world.physics->shapes[0]->shared, foreign.physics->shapes[0]->shared);
    nmo_physics_ivp_t *p = world.physics;
    ASSERT_TRUE(ivp_memory_region_is_allocator(p->env->allocator));
    nmo_ivp_image_t *root = nmo_ivp_capture(p);
    ASSERT_NOT_NULL(root);
    ASSERT_FALSE(nmo_ivp_restore(foreign.physics, root));
    nmo_ivp_image_t *delta = nmo_ivp_checkpoint_ops.capture(p, root);
    ASSERT_NOT_NULL(delta);
    ASSERT_FALSE(nmo_ivp_restore(foreign.physics, delta));
    ASSERT_TRUE(nmo_ivp_restore(p, delta));
    nmo_ivp_image_destroy(delta);
    compare_bodies(&foreign, expected, false);
    nmo_physics_ivp_detach(foreign.physics);
    fixture_end(&foreign.fixture);

    compare_bodies(&world, expected, false);
    nmo_ivp_shape_t *old_floor = p->shapes[0];
    destroy_object(p, world.ball);
    destroy_object(p, p->bodies[0]);
    delete_surfaces(p);
    void *floor;
    world.floor.scale[0] *= 2; /* same display name, different compiled geometry */
    ASSERT_EQ(NMO_OK, create_object(p, &world.floor, &floor));
    ASSERT_NE(p->shapes[0]->shared, old_floor->shared);
    ASSERT_NE(p->shapes[0], old_floor);
    nmo_ivp_shape_t *new_floor = p->shapes[0];
    nmo_ivp_image_t *sibling = nmo_ivp_capture(p);
    ASSERT_NOT_NULL(sibling);
    /* Both the cache and a body pin the old floor. Fail its second retain and
     * check the first retain was undone before touching the new world's pins. */
    size_t old_references = old_floor->references;
    size_t new_references = new_floor->references;
    old_floor->references = SIZE_MAX - 1;
    ASSERT_FALSE(nmo_ivp_restore(p, root));
    ASSERT_EQ(SIZE_MAX - 1, old_floor->references);
    ASSERT_EQ(new_references, new_floor->references);
    ASSERT_EQ(new_floor, p->shapes[0]);
    ASSERT_EQ(1u, p->body_count);
    old_floor->references = old_references;
    for (unsigned pass = 0; pass < 3; ++pass) {
        ASSERT_TRUE(nmo_ivp_restore(p, root));
        ASSERT_EQ(p->bodies[1], world.ball);
        ASSERT_EQ(p->shapes[0], old_floor);
        compare_bodies(&world, expected, false);
        ASSERT_TRUE(nmo_ivp_restore(p, sibling));
        ASSERT_EQ(p->body_count, 1u);
        ASSERT_EQ(p->shapes[0], new_floor);
    }
    nmo_ivp_image_destroy(root);
    nmo_physics_ivp_detach(p);
    fixture_end(&world.fixture);
    ASSERT_TRUE(nmo_physics_ivp_geometry_cache_bytes(cache) > empty);
    nmo_ivp_image_destroy(sibling);
    ASSERT_EQ(empty, nmo_physics_ivp_geometry_cache_bytes(cache));
    nmo_physics_ivp_geometry_cache_destroy(cache);
}
#endif

TEST_MAIN_BEGIN()
#ifndef NMO_TEST_BUOYANCY_FALLBACK_ONLY
REGISTER_TEST(physics_ivp_order, a_failed_revival_listener_discards_the_world_and_allows_retry);
REGISTER_TEST(physics_ivp_order, body_names_survive_scene_rename_and_checkpoint_restore);
#ifdef NMO_HAS_CHECKPOINTS
#ifdef NMO_IVP_QBVH
REGISTER_TEST(physics_ivp_order, qbvh_follows_the_canonical_surface_and_preserves_query_order);
#endif
REGISTER_TEST(physics_ivp_order, siblings_keep_geometry_and_replay_the_independent_contact_trajectory);
#endif
REGISTER_TEST(physics_ivp_order, a_ball_hitting_a_ball_does_not_depend_on_their_addresses);
REGISTER_TEST(physics_ivp_order, native_core_impulse_projects_before_rounding_the_world_impulse);
REGISTER_TEST(physics_ivp_order, queried_world_points_preserve_small_lever_arms_at_large_coordinates);
REGISTER_TEST(physics_ivp_order, wide_world_queries_match_native_impulses_on_rotated_shifted_bodies);
REGISTER_TEST(physics_ivp_order, failed_world_queries_fall_back_without_truncating_the_published_core_point);
REGISTER_TEST(physics_ivp_order, failed_queries_can_use_the_initial_pose_before_the_first_simulation);
REGISTER_TEST(physics_ivp_order, an_invalid_core_sample_does_not_reuse_an_earlier_impulse_sample);
REGISTER_TEST(physics_ivp_order, queried_impulses_follow_the_core_before_and_after_revival);
REGISTER_TEST(physics_ivp_order, queried_impulses_follow_the_rotated_core_of_a_rebuilt_named_surface);
#endif
REGISTER_TEST(physics_ivp_order, buoyancy_rejects_null_desc_and_coreless_phantom_without_leaking);
#ifdef NMO_IVP_HAS_PHANTOM_ROLLBACK
REGISTER_TEST(physics_ivp_order, a_failed_buoyancy_installation_leaves_the_pool_solid);
REGISTER_TEST(physics_ivp_order, a_failed_initial_buoyancy_attachment_restores_solid_contacts);
REGISTER_TEST(physics_ivp_order, the_pool_stays_solid_for_later_bodies_after_sustained_allocation_failure);
REGISTER_TEST(physics_ivp_order, any_failed_installation_allocation_allows_later_contacts_and_retry);
REGISTER_TEST(physics_ivp_order, any_failed_attachment_keeps_existing_and_later_contacts);
#else
REGISTER_TEST(physics_ivp_order, a_preconversion_buoyancy_failure_leaves_the_pool_solid);
REGISTER_TEST(physics_ivp_order, a_failed_buoyancy_attacher_without_rollback_retires_the_pool);
REGISTER_TEST(physics_ivp_order, a_failed_initial_buoyancy_attachment_without_rollback_retires_the_pool);
REGISTER_TEST(physics_ivp_order, the_pool_handles_sustained_allocation_failure_without_rollback);
REGISTER_TEST(physics_ivp_order, any_failed_installation_allocation_recovers_without_rollback);
REGISTER_TEST(physics_ivp_order, any_failed_attachment_allocation_recovers_without_rollback);
#endif
TEST_MAIN_END()
