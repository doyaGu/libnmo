/**
 * @file physics_ivp.c
 * @brief The engine's physics provider on libivp, doing what physics_RT's
 *        CKIpionManager does with IVP (the reference is physics_RT.dll).
 *
 * The environment is opened on Play, with CK's gravity
 * (0, -9.81, 0), ordering two balls' contact by their entities' IDs, not
 * by where their bodies sit in memory. An object takes its entity's world
 * pose (its matrix read as unit axes, as VxQuaternion::FromMatrix reads
 * it), a simple material, the damping, the collision group as IVP's
 * no-collision ident, and a ball
 * or a polygon shape: each convex mesh's points (duplicates left out) as a
 * convex hull, each concave face as a two sided triangle, scaled by the
 * entity's scale and kept by surface name. Constraints are IVP templates
 * (set_constraint_ws, limited axes), springs IVP springs, a constant force
 * a controller pushing the core each PSI. After each step the moving
 * objects' poses are written back with the entities' initial world scale. A
 * listened object reports its collisions and friction contacts. A buoyancy
 * makes its object a phantom and floats the cores in it in a liquid.
 */

#include "physics_ivp_internal.h"
#include "checkpoint.h"
#ifdef NMO_HAS_CHECKPOINTS
#include "geometry_cache.h"
#include "platform/nmo_platform.h"
#endif
#include "core/nmo_rotation.h"
#include "core/nmo_math.h"
#include "core/nmo_allocator_util.h"

#include <ivp/builder/ivp_build_ledge.h>
#include <ivp/builder/ivp_build_ledge_soup.h>
#include <ivp/builder/ivp_build_surface.h>
#include <ivp/controllers/ivp_constraint_types.h>
#include <ivp/dynamics/ivp_core.h>
#include <ivp/dynamics/ivp_phantom.h>
#include <ivp/math/ivp_quat.h>
#include <ivp/math/ivp_transform.h>

#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

size_t nmo_physics_ivp_body_count(const nmo_physics_ivp_t *p)
{
    return p != NULL ? p->body_count : 0;
}

static inline void read_body(const ivp_body_t *body, nmo_physics_ivp_body_state_t *out)
{
#ifdef NMO_IVP_HANDLE_WORLD
    if (body->owner->world) {
        ivp_world_body_state_t state;
        *out = (nmo_physics_ivp_body_state_t){.entity = body->entity};
        if (ivp_world_body_get_state(body->owner->world, body->handle, &state) != IVP_OK) return;
        out->present = true;
        out->fixed = state.unmovable;
        out->movement = (uint32_t)state.movement_state;
        out->orientation[0] = state.orientation.x;
        out->orientation[1] = state.orientation.y;
        out->orientation[2] = state.orientation.z;
        out->orientation[3] = state.orientation.w;
        for (int i = 0; i < 3; ++i) {
            out->position[i] = state.position.k[i];
            out->velocity[i] = state.linear_velocity.k[i];
            out->angular_velocity[i] = state.angular_velocity.k[i];
        }
        return;
    }
#endif
    const ivp_object_t *object = nmo_ivp_legacy_object(body);
    out->entity = body->entity;
    out->present = object != NULL;
    if (object != NULL) {
        ivp_vec3r_t pos, speed;
        ivp_quatr_t q;
        ivp_vec3f_t spin;
        ivp_object_get_position(object, &pos);
        ivp_object_get_orientation(object, &q);
        ivp_object_get_speed(object, &speed);
        ivp_object_get_rot_speed(object, &spin);
        out->movement = (uint32_t)object->object_movement_state;
        out->fixed = ivp_object_is_unmoveable(object);
        out->orientation[0] = q.x;
        out->orientation[1] = q.y;
        out->orientation[2] = q.z;
        out->orientation[3] = q.w;
        for (int i = 0; i < 3; ++i) {
            out->position[i] = pos.k[i];
            out->velocity[i] = speed.k[i];
            out->angular_velocity[i] = spin.k[i];
        }
    } else {
        *out = (nmo_physics_ivp_body_state_t){.entity = body->entity};
    }
}

bool nmo_physics_ivp_reset_clock(nmo_physics_ivp_t *physics, double next_psi_seconds, float delta_ms)
{
    if (!physics || !isfinite(next_psi_seconds) || next_psi_seconds <= 0) return false;
#ifdef NMO_IVP_HANDLE_WORLD
    if (physics->world) {
        if (!physics->world_open || physics->world_failed || physics->in_event) return false;
        if (!nmo_engine_set_physics_delta(physics->engine, physics, delta_ms)) return false;
        ivp_world_reset_replay_clock(physics->world, next_psi_seconds);
        return true;
    }
#endif
    if (!physics->env) return false;
    if (!nmo_engine_set_physics_delta(physics->engine, physics, delta_ms)) return false;
    ivp_environment_reset_replay_clock(physics->env, next_psi_seconds);
    return true;
}

bool nmo_physics_ivp_body_state_at(const nmo_physics_ivp_t *p, size_t index,
                                   nmo_physics_ivp_body_state_t *out)
{
    if (!p || index >= p->body_count || !out) return false;
    read_body(p->bodies[index], out);
    return true;
}

bool nmo_physics_ivp_body_states(const nmo_physics_ivp_t *p, size_t first, size_t count,
                                 nmo_physics_ivp_body_state_t *out)
{
    if (!p || !out || first > p->body_count || count > p->body_count - first) return false;
    for (size_t i = 0; i < count; ++i)
        read_body(p->bodies[first + i], &out[i]);
    return true;
}

bool nmo_physics_ivp_diagnostic(const nmo_physics_ivp_t *p, nmo_physics_ivp_diagnostic_t *out)
{
    if (p == NULL || out == NULL) return false;
    *out = (nmo_physics_ivp_diagnostic_t){0};
#ifdef NMO_IVP_HANDLE_WORLD
    if (p->world) {
        if (!p->world_open) return true;
        out->has_env = true;
        double time = ivp_world_time(p->world), next = ivp_world_next_psi_time(p->world);
        memcpy(&out->time_bits, &time, sizeof(time));
        memcpy(&out->next_psi_time_bits, &next, sizeof(next));
        out->movement_check_countdown = ivp_world_movement_check_countdown(p->world);
        out->joint_count = (uint32_t)ivp_world_joint_count(p->world);
        out->liquid_count = (uint32_t)ivp_world_liquid_count(p->world);
        return !p->world_failed;
    }
#endif
    if (p->env != NULL) {
        out->has_env = true;
        double now = ivp_environment_get_time(p->env);
        double next_psi = ivp_environment_get_next_psi_time(p->env);
        memcpy(&out->time_bits, &now, sizeof(out->time_bits));
        memcpy(&out->next_psi_time_bits, &next_psi, sizeof(out->next_psi_time_bits));
        out->movement_check_countdown = (int32_t)ivp_environment_get_movement_check_countdown(p->env);
    }
    for (size_t i = 0; i < p->joint_count; ++i) {
        if (p->joints[i] != NULL && p->joints[i]->alive) out->joint_count++;
    }
    for (size_t i = 0; i < p->liquid_count; ++i) {
        if (p->liquids[i] != NULL) out->liquid_count++;
    }
    return true;
}

static void *allocate_ivp(size_t size, void *ctx)
{
    nmo_physics_ivp_t *p = ctx;
    void *data = nmo_alloc(&p->host, size, IVP_STORAGE_ALIGNMENT);
#ifdef NMO_HAS_CHECKPOINTS
    if (p->region) p->builder_bytes += nmo_platform_aligned_heap_bytes(data, size, IVP_STORAGE_ALIGNMENT);
#endif
    if (data == NULL) p->allocation_failures++;
    return data;
}

static void *resize_ivp(void *old, size_t old_size, size_t new_size, void *ctx)
{
    nmo_physics_ivp_t *p = ctx;
#ifdef NMO_HAS_CHECKPOINTS
    size_t before = p->region ? nmo_platform_aligned_heap_bytes(old, old_size, IVP_STORAGE_ALIGNMENT) : 0;
#endif
    void *data = nmo_realloc_copy(&p->host, old, old_size, new_size, IVP_STORAGE_ALIGNMENT);
#ifdef NMO_HAS_CHECKPOINTS
    if (p->region && (data || !new_size))
        p->builder_bytes += nmo_platform_aligned_heap_bytes(data, new_size, IVP_STORAGE_ALIGNMENT) - before;
#endif
    if (data == NULL && new_size != 0) p->allocation_failures++;
    return data;
}

static void free_ivp(void *data, size_t size, void *ctx)
{
    (void)size;
    nmo_physics_ivp_t *p = ctx;
#ifdef NMO_HAS_CHECKPOINTS
    if (p->region) p->builder_bytes -= nmo_platform_aligned_heap_bytes(data, size, IVP_STORAGE_ALIGNMENT);
#endif
    nmo_free(&p->host, data);
}

static void initialize_adapter(nmo_physics_ivp_t *p, nmo_engine_t *engine)
{
    p->engine = engine;
    p->allocator = nmo_engine_get_allocator(engine);
    p->host = *p->allocator;
    p->ivp_allocator = (ivp_allocator_t){allocate_ivp, resize_ivp, free_ivp, p};
    p->gravity = ivp_vec3r(0, -9.81, 0);
}

/* A shape can outlive its creating provider when a checkpoint owns it.
 * Checkpointable worlds build geometry on the independent system allocator. */
static void free_surface_bytes(void *data, size_t size, void *ctx)
{
    (void)size;
    nmo_free(ctx, data);
}

void nmo_ivp_release_shape(nmo_ivp_shape_t *shape)
{
    if (!shape || --shape->references != 0) return;
#ifdef NMO_IVP_HANDLE_WORLD
    if (shape->native) ivp_shape_release(shape->native);
#endif
    nmo_allocator_t allocator = shape->allocator;
    const ivp_allocator_t release = {.free = free_surface_bytes, .ctx = &allocator};
#ifdef NMO_HAS_CHECKPOINTS
    if (shape->shared)
        nmo_ivp_geometry_release(shape->shared);
    else
#endif
    {
#ifdef NMO_IVP_QBVH
        ivp_qbvh_destroy((ivp_qbvh_t *)shape->surman.qbvh, NULL);
#endif
        ivp_compact_surface_free(&release, (ivp_compact_surface_t *)shape->surman.compact_surface);
    }
    nmo_free(&allocator, shape->name);
    nmo_free(&allocator, shape);
}

/* Takes ownership of the builder output, including on failure. */
static nmo_ivp_shape_t *own_surface(nmo_physics_ivp_t *p, ivp_compact_surface_t *surface)
{
    if (!surface) return NULL;
    nmo_ivp_shape_t *shape = nmo_alloc_zeroed_array(&p->host, 1, sizeof(*shape), IVP_STORAGE_ALIGNMENT);
    if (!shape) {
        ivp_compact_surface_free(&p->ivp_allocator, surface);
        return NULL;
    }
    shape->allocator = p->host;
    shape->references = 1;
#ifdef NMO_HAS_CHECKPOINTS
    /* The soup and input ledges have been released. Only the compact surface remains. */
    shape->surface_bytes = p->builder_bytes;
    p->builder_bytes = 0;
    nmo_physics_ivp_geometry_cache_t *cache = nmo_ivp_geometry_cache(p);
    if (cache) {
        shape->shared = nmo_ivp_geometry_retain(cache, &surface, &p->host,
                                                       shape->surface_bytes);
        if (!shape->shared) {
            ivp_allocator_t release = {.free = free_surface_bytes, .ctx = &p->host};
            ivp_compact_surface_free(&release, surface);
            nmo_free(&p->host, shape);
            return NULL;
        }
        shape->surface_bytes = 0; /* charged once to the pool */
    }
#endif
    ivp_surman_polygon_init(&shape->surman, surface);
#ifdef NMO_IVP_QBVH
    if (p->region) nmo_ivp_geometry_bind_qbvh(shape);
#endif
    return shape;
}

/* Which of two balls' bodies comes first in their contact: IVP compares the objects'
 * client_data, and by default (libivp's reference internal state) their addresses. That
 * made a ball hitting a ball depend on the heap's history, so two builds of one source
 * played Ballance differently. Ballanced's CKIpionManager orders them by CK_ID instead
 * (EntityIdentityLess). */
static bool body_order_less(const void *a, const void *b)
{
    nmo_object_id_t first = a != NULL ? ((const ivp_body_t *)a)->entity : 0;
    nmo_object_id_t second = b != NULL ? ((const ivp_body_t *)b)->entity : 0;
    return first < second;
}

static void remove_awake_body(ivp_body_t *body)
{
    ivp_body_t *next = nmo_ivp_legacy_body(body)->next_awake;
    ivp_body_t *previous = nmo_ivp_legacy_body(body)->previous_awake;
    if (next != NULL) nmo_ivp_legacy_body(next)->previous_awake = previous;
    else if (body->owner->last_awake == body) body->owner->last_awake = previous;
    if (previous != NULL) nmo_ivp_legacy_body(previous)->next_awake = next;
    nmo_ivp_legacy_body(body)->previous_awake = nmo_ivp_legacy_body(body)->next_awake = NULL;
}

/* CKIpionManager's movable list follows revival, including waking through
 * contact. Maintain it without allocating from the simulation callbacks. */
static void object_revived(ivp_listener_object_t *listener, ivp_event_object_t *event)
{
    (void)listener;
    ivp_body_t *body = ivp_object_get_client_data(event->real_object);
    if (body == NULL || ivp_object_is_unmoveable(event->real_object)) return;
    nmo_physics_ivp_t *p = body->owner;
    if (nmo_ivp_legacy_body(body)->next_awake != NULL || p->last_awake == body) return;
    nmo_ivp_legacy_body(body)->previous_awake = p->last_awake;
    if (p->last_awake != NULL) nmo_ivp_legacy_body(p->last_awake)->next_awake = body;
    p->last_awake = body;
}

static void object_left_simulation(ivp_listener_object_t *listener, ivp_event_object_t *event)
{
    (void)listener;
    ivp_body_t *body = ivp_object_get_client_data(event->real_object);
    if (body != NULL) remove_awake_body(body);
}

static size_t environment_failures(const nmo_physics_ivp_t *p)
{
#ifdef NMO_HAS_CHECKPOINTS
    if (p->region) return ivp_memory_region_failures(p->region);
#endif
    return p->allocation_failures;
}

/* CKIpionManager::CreateEnvironment */
static ivp_environment_t *environment(nmo_physics_ivp_t *p)
{
    if (p->env != NULL) return p->env;

    ivp_environment_config_t config;
    ivp_environment_config_init(&config);
#ifdef NMO_IVP_HAS_OPTIONAL_COUNTER
    /* This private environment has no reader for IVP's wall-time report.
       CK statistics and provider timings are collected independently. */
    config.disable_performance_counter = true;
#endif
    config.gravity = p->gravity;
    config.allocator = &p->ivp_allocator;
#ifdef NMO_HAS_CHECKPOINTS
    /* IVP recognizes its native vtable; random state stays environment-local. */
    if (p->region) config.allocator = (ivp_allocator_t *)ivp_memory_region_allocator(p->region);
#endif
    ivp_environment_t *env = ivp_environment_create(&config);
    if (env == NULL) return NULL;

    ivp_environment_set_client_data_compare(env, body_order_less);
    ivp_environment_set_gravity(env, &p->gravity);
    p->object_listener = (ivp_listener_object_t){
        .event_object_revived = object_revived,
        .event_object_frozen = object_left_simulation,
        .event_object_deleted = object_left_simulation,
    };
    /* The IVP listener API returns void. Its failed allocation leaves no listener. */
    const size_t failures = environment_failures(p);
    ivp_environment_add_listener_object_global(env, &p->object_listener);
    if (environment_failures(p) != failures) {
        ivp_environment_destroy(env);
        return NULL;
    }
    p->env = env;
    return env;
}

/* The entity's world pose as IVP takes it: its position, and its rotation
 * from the transposed matrix with the axes taken as unit (FillTemplateInfo) */
static void entity_pose(nmo_engine_t *engine, nmo_object_id_t entity, ivp_vec3r_t *position,
                        ivp_quatr_t *orientation, float world_scale[3])
{
    float m[16];
    if (!nmo_engine_entity_world_matrix(engine, entity, m)) {
        *position = ivp_vec3r(0, 0, 0);
        *orientation = ivp_quatr_identity();
        world_scale[0] = world_scale[1] = world_scale[2] = 1.0f;
        return;
    }
    float rotation[3][3];
    for (int r = 0; r < 3; r++) {
        const float *axis = &m[r * 4];
        const nmo_vector_t row = {axis[0], axis[1], axis[2]};
        float scale = nmo_vector_magnitude(&row);
        world_scale[r] = fabsf(scale - 1.0f) <= 2.0f * FLT_EPSILON ? 1.0f : scale;
        for (int c = 0; c < 3; c++) {
            rotation[r][c] = m[c * 4 + r];
        }
    }
    float q[4];
    nmo_quaternion_from_rotation_rows((const float (*)[3])rotation, q);
    *orientation = (ivp_quatr_t){.x = q[0], .y = q[1], .z = q[2], .w = q[3]};
    *position = ivp_vec3r(m[12], m[13], m[14]);
}

static bool add_ledge(ivp_ledge_soup_t *soup, ivp_compact_ledge_t *ledge)
{
    if (ivp_ledge_soup_add(soup, ledge) == 0) return true;
    ivp_compact_ledge_free(soup->alloc, ledge);
    return false;
}

/* AddConvexSurface: the mesh's points, each once, scaled, as a convex hull */
static bool add_convex(nmo_physics_ivp_t *p, ivp_ledge_soup_t *soup,
                       nmo_object_id_t mesh, const float scale[3])
{
    int32_t count = nmo_engine_mesh_vertex_count(p->engine, mesh);
    if (count <= 0) return true;
    double (*points)[3] = nmo_alloc_zeroed_array(&p->host, (size_t)count,
                                                sizeof(*points), IVP_STORAGE_ALIGNMENT);
    float (*raw)[3] = nmo_alloc_zeroed_array(&p->host, (size_t)count, sizeof(*raw), 0);
    if (points == NULL || raw == NULL) {
        nmo_free(&p->host, points);
        nmo_free(&p->host, raw);
        return false;
    }
    int n = 0;
    for (int32_t i = 0; i < count; i++) {
        float point[3];
        if (!nmo_engine_mesh_vertex(p->engine, mesh, i, point)) continue;
        int k = 0;
        while (k < n && (raw[k][0] != point[0] || raw[k][1] != point[1] || raw[k][2] != point[2])) k++;
        if (k == n) {
            memcpy(raw[n], point, sizeof(point));
            for (int c = 0; c < 3; c++) points[n][c] = (double)point[c] * scale[c];
            n++;
        }
    }
    const size_t failures = p->allocation_failures;
    ivp_compact_ledge_t *ledge = n > 0 ? ivp_build_convex_ledge_d(soup->alloc, points[0], n) : NULL;
    nmo_free(&p->host, points);
    nmo_free(&p->host, raw);
    return ledge != NULL ? add_ledge(soup, ledge) : p->allocation_failures == failures;
}

/* AddConcaveSurface: each face as a two sided triangle */
static bool add_concave(nmo_physics_ivp_t *p, ivp_ledge_soup_t *soup,
                        nmo_object_id_t mesh, const float scale[3])
{
    int32_t faces = nmo_engine_mesh_face_count(p->engine, mesh);
    for (int32_t f = 0; f < faces; f++) {
        int32_t v[3];
        double points[3][3] = {0};
        bool ok = nmo_engine_mesh_face(p->engine, mesh, f, v);
        for (int k = 0; ok && k < 3; k++) {
            float point[3];
            ok = nmo_engine_mesh_vertex(p->engine, mesh, v[k], point);
            for (int c = 0; ok && c < 3; c++) points[k][c] = point[c] * scale[c];
        }
        if (ok) {
            const size_t failures = p->allocation_failures;
            ivp_compact_ledge_t *ledge = ivp_build_triangle_ledge(
                soup->alloc, points[0], points[1], points[2]);
            if (ledge != NULL ? !add_ledge(soup, ledge) : p->allocation_failures != failures) return false;
        }
    }
    return true;
}

static ivp_compact_surface_t *finish_surface(ivp_ledge_soup_t *soup, bool complete)
{
    ivp_ledge_soup_template_t options;
    ivp_ledge_soup_template_init(&options);
    options.free_input_compact_ledges = true;
    ivp_compact_surface_t *surface = complete ? ivp_ledge_soup_compile_ex(soup, &options) : NULL;
    /* On success the builder consumes the ledges; on failure it leaves them. */
    for (int i = 0; i < soup->n_ledges; i++) {
        ivp_compact_ledge_free(soup->alloc, (ivp_compact_ledge_t *)soup->ledges[i]);
    }
    ivp_ledge_soup_destroy(soup);
    return surface;
}

/* The polygon shape of the surface name, made from the meshes the first time */
static nmo_ivp_shape_t *polygon_shape(nmo_physics_ivp_t *p, const nmo_engine_physics_object_t *desc)
{
    for (size_t i = 0; i < p->shape_count; i++) {
        if (strcmp(p->shapes[i]->name, desc->collision_surface) == 0) return p->shapes[i];
    }
#ifdef NMO_HAS_CHECKPOINTS
    p->builder_bytes = 0;
#endif
    ivp_ledge_soup_t soup;
    ivp_ledge_soup_init(&soup, &p->ivp_allocator);
    bool complete = true;
    for (int32_t i = 0; complete && i < desc->convex_count; i++) {
        if (desc->convex[i] != 0) complete = add_convex(p, &soup, desc->convex[i], desc->scale);
    }
    for (int32_t i = 0; complete && i < desc->concave_count; i++) {
        if (desc->concave[i] != 0) complete = add_concave(p, &soup, desc->concave[i], desc->scale);
    }
    nmo_ivp_shape_t *shape = own_surface(p, finish_surface(&soup, complete));
    if (!shape) return NULL;
    shape->name = nmo_strdup(&p->host, desc->collision_surface);
    if (!shape->name ||
        !nmo_reserve_items(p->allocator, (void **)&p->shapes, p->shape_count, &p->shape_capacity,
                           p->shape_count + 1u, sizeof(*p->shapes))) {
        nmo_ivp_release_shape(shape);
        return NULL;
    }
    p->shapes[p->shape_count++] = shape;
    return shape;
}

/* CKIpionManager::AddBallSurface samples axes, face diagonals and body diagonals. */
static ivp_compact_ledge_t *ball_ledge(const ivp_allocator_t *allocator,
                                       const nmo_engine_physics_ball_t *ball, const float scale[3])
{
    static const float directions[26][3] = {
        {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1},
        {1, 1, 0}, {-1, 1, 0}, {1, -1, 0}, {-1, -1, 0},
        {1, 0, 1}, {-1, 0, 1}, {1, 0, -1}, {-1, 0, -1},
        {0, 1, 1}, {0, -1, 1}, {0, 1, -1}, {0, -1, -1},
        {1, 1, 1}, {-1, 1, 1}, {1, -1, 1}, {1, 1, -1},
        {-1, -1, 1}, {-1, 1, -1}, {1, -1, -1}, {-1, -1, -1},
    };
    if (!isfinite(ball->radius) || ball->radius <= 0.0f) return NULL;
    ivp_vec3f_t points[26];
    for (size_t i = 0; i < 26; i++) {
        float unit = i < 6 ? 1.0f : (i < 18 ? 0.707106781f : 0.577350269f);
        for (size_t axis = 0; axis < 3; axis++) {
            points[i].k[axis] = (ball->center[axis] + directions[i][axis] * unit * ball->radius) * scale[axis];
            if (!isfinite(points[i].k[axis])) return NULL;
        }
    }
    return ivp_build_convex_ledge(allocator, points, 26);
}

/* Each composite has its own surface, independent of the named mesh cache. */
static ivp_compact_surface_t *compound_ball_surface(nmo_physics_ivp_t *p,
                                                    const nmo_engine_physics_object_t *desc)
{
    const nmo_engine_physics_ball_t *balls = NULL;
    int32_t count = nmo_engine_physics_balls(p->engine, desc->entity, &balls);
    if (count <= 0) return NULL;
#ifdef NMO_HAS_CHECKPOINTS
    p->builder_bytes = 0;
#endif
    ivp_ledge_soup_t soup;
    ivp_ledge_soup_init(&soup, &p->ivp_allocator);
    bool complete = true;
    for (int32_t i = 0; complete && i < count; i++) {
        const size_t failures = p->allocation_failures;
        ivp_compact_ledge_t *ledge = ball_ledge(&p->ivp_allocator, &balls[i], desc->scale);
        complete = ledge != NULL ? add_ledge(&soup, ledge) : p->allocation_failures == failures;
    }
    return finish_surface(&soup, complete);
}

static void free_body(ivp_body_t *body)
{
    nmo_ivp_release_shape(body->shape);
    if (!nmo_ivp_uses_handles(body->owner)) nmo_free(body->owner->allocator, nmo_ivp_legacy_body(body)->name);
#if defined(NMO_COW_ENABLED) && defined(NMO_IVP_HANDLE_WORLD)
    if ((uintptr_t)body - (uintptr_t)body->owner->body_slots < sizeof(body->owner->body_slots)) {
        memset(body, 0, sizeof(*body));
        return;
    }
#endif
    nmo_free(body->owner->allocator, body);
}

/* CreatePhysicsObjectOnParameters, FillTemplateInfo, CreatePhysicBall / CreatePhysicsPolygon */
static nmo_status_t create_object(void *user_data, const nmo_engine_physics_object_t *desc,
                                  void **out_handle)
{
    nmo_physics_ivp_t *p = (nmo_physics_ivp_t *)user_data;
    *out_handle = NULL;
    ivp_environment_t *env = NULL;
#ifdef NMO_IVP_HANDLE_WORLD
    if (p->world) p->world_open = true;
    else
#endif
    if (!(env = environment(p))) return NMO_ERR_NOMEM;
    size_t bytes = nmo_ivp_uses_handles(p) ? sizeof(ivp_body_t) : sizeof(ivp_legacy_body_t);
    ivp_body_t *body = NULL;
    size_t needed = p->body_count + 1u;
#if defined(NMO_COW_ENABLED) && defined(NMO_IVP_HANDLE_WORLD)
    if (p->world && p->body_count < NMO_IVP_BODY_SLOTS) {
        /* Public enumeration compacts on removal. Keep the remaining
         * proxies stable and reuse the hole, not a heap binding. */
        size_t index = p->body_count;
        if (p->body_slots[index].owner) {
            index = 0;
            while (index < p->body_count && p->body_slots[index].owner) ++index;
        }
        if (!p->body_slots[index].owner) body = &p->body_slots[index];
        needed = NMO_IVP_BODY_SLOTS;
    }
#endif
    if (!nmo_reserve_items(p->allocator, (void **)&p->bodies, p->body_count, &p->body_capacity,
                           needed, sizeof(*p->bodies))) return NMO_ERR_NOMEM;
#if defined(NMO_COW_ENABLED) && defined(NMO_IVP_HANDLE_WORLD)
    if (p->world && !p->body_count)
        memset(p->bodies, 0, needed * sizeof(*p->bodies));
#endif
    if (!body) body = nmo_alloc_zeroed_array(p->allocator, 1, bytes, IVP_STORAGE_ALIGNMENT);
    if (!body) return NMO_ERR_NOMEM;
    body->owner = p;
    body->entity = desc->entity;
    const ivp_surman_t *surman = NULL;
    ivp_object_template_t t;
    ivp_object_template_init(&t);
    if (!nmo_ivp_uses_handles(p)) {
        const char *name = nmo_engine_object_name(p->engine, desc->entity);
        if (name && !(nmo_ivp_legacy_body(body)->name = nmo_strdup(p->allocator, name))) {
            free_body(body);
            return NMO_ERR_NOMEM;
        }
        t.name = nmo_ivp_legacy_body(body)->name;
        t.client_data = body;
    }
    const size_t previous_shapes = p->shape_count;
    if (desc->shape == NMO_ENGINE_PHYSICS_BALL) {
        t.type = IVP_OBJECT_BALL;
        t.ball_radius = desc->ball_radius;
        if (!nmo_ivp_uses_handles(p)) {
            ivp_surman_ball_init(&nmo_ivp_legacy_body(body)->ball, desc->ball_radius);
            surman = &nmo_ivp_legacy_body(body)->ball.base;
        }
    } else if (desc->shape == NMO_ENGINE_PHYSICS_COMPOUND_BALLS) {
        body->shape = own_surface(p, compound_ball_surface(p, desc));
        if (body->shape == NULL) {
            free_body(body);
            return NMO_ERR_INVALID_ARGUMENT;
        }
        t.type = IVP_OBJECT_POLYGON;
        surman = &body->shape->surman.base;
    } else {
        nmo_ivp_shape_t *shape = polygon_shape(p, desc);
        if (shape == NULL) {
            free_body(body);
            return NMO_ERR_INVALID_ARGUMENT;
        }
        t.type = IVP_OBJECT_POLYGON;
        if (shape->references == SIZE_MAX) {
            free_body(body);
            return NMO_ERR_NOMEM;
        }
        body->shape = shape;
        ++shape->references;
        surman = &shape->surman.base;
    }
    t.mass = desc->mass;
    t.material = ivp_material_default();
    t.material.friction = desc->friction;
    t.material.elasticity = desc->elasticity;
    t.physical_unmoveable = desc->fixed;
    t.rot_inertia_is_factor = true;
    t.rot_speed_damp_factor =
        ivp_vec3r(desc->rotation_damping, desc->rotation_damping, desc->rotation_damping);
    t.speed_damp_factor = desc->linear_damping;
    t.nocoll_group_ident = desc->collision_group[0] != '\0' ? desc->collision_group : NULL;
    if (!desc->automatic_mass_center) {
        t.use_mass_center_override = true;
        t.mass_center_override = ivp_vec3r(desc->shift_mass_center[0], desc->shift_mass_center[1],
                                           desc->shift_mass_center[2]);
    }
    entity_pose(p->engine, desc->entity, &t.position, &t.orientation, body->world_scale);
    t.enable_collision_detection = desc->enable_collision;
    t.start_in_simulation = false;
    bool created;
#ifdef NMO_IVP_HANDLE_WORLD
    if (p->world) created = nmo_ivp_world_add(body, &t);
    else
#endif
    {
        nmo_ivp_legacy_body(body)->object = ivp_environment_create_object(env, &t, surman);
        created = nmo_ivp_legacy_object(body) != NULL;
    }
    if (!created) {
        if (p->shape_count > previous_shapes) nmo_ivp_release_shape(p->shapes[--p->shape_count]);
        free_body(body);
        return NMO_ERR_INVALID_ARGUMENT;
    }
    p->bodies[p->body_count++] = body;
    if (!desc->start_frozen) {
#ifdef NMO_IVP_HANDLE_WORLD
        if (p->world) ivp_world_body_ensure_in_simulation(p->world, body->handle);
        else
#endif
        ivp_object_ensure_in_simulation(nmo_ivp_legacy_object(body));
    }
    *out_handle = body;
    return NMO_OK;
}

static void retire_body_object(nmo_physics_ivp_t *p, ivp_body_t *body)
{
#ifdef NMO_IVP_HANDLE_WORLD
    if (p->world) {
        if (!ivp_body_h_is_valid(body->handle)) return;
        p->by_slot[body->handle.slot] = UINT32_MAX;
        ivp_world_body_set_listen_collisions(p->world, body->handle, false);
        ivp_world_destroy_body(p->world, body->handle);
        body->handle = ivp_body_invalid();
        nmo_ivp_world_drain(p);
        return;
    }
#endif
    if (nmo_ivp_legacy_object(body) != NULL && p->env != NULL) {
        if (nmo_ivp_legacy_body(body)->listening) {
            ivp_object_remove_collision_listener(nmo_ivp_legacy_object(body), &nmo_ivp_legacy_body(body)->listener);
            nmo_ivp_legacy_body(body)->listening = false;
        }
        /* Physicalize removes the body without reviving sleeping contact partners. */
        ivp_environment_destroy_object_silently(p->env, nmo_ivp_legacy_object(body));
    }
    remove_awake_body(body);
    nmo_ivp_legacy_body(body)->object = NULL;
}

static void destroy_object(void *user_data, void *handle)
{
    nmo_physics_ivp_t *p = (nmo_physics_ivp_t *)user_data;
    ivp_body_t *body = (ivp_body_t *)handle;
    if (body == NULL) {
        return;
    }
    retire_body_object(p, body);
    for (size_t i = 0; i < p->body_count; i++) {
        if (p->bodies[i] == body) {
            memmove(&p->bodies[i], &p->bodies[i + 1], (p->body_count - i - 1u) * sizeof(*p->bodies));
            p->body_count--;
            p->bodies[p->body_count] = NULL;
#ifdef NMO_IVP_HANDLE_WORLD
            if (p->world) nmo_ivp_world_reindex(p, i);
#endif
            break;
        }
    }
    free_body(body);
}

static ivp_vec3r_t vec(const float v[3])
{
    return ivp_vec3r(v[0], v[1], v[2]);
}

/* A world point in the object's space */
static ivp_vec3r_t object_space(ivp_object_t *object, const float world[3])
{
    ivp_transform_r_t m;
    ivp_object_get_m_world_f_object_AT(object, &m);
    ivp_vec3r_t w = vec(world), out;
    ivp_transform_inv_point(&out, &m, &w);
    return out;
}

/* PhysicsControllerForce::do_simulation_controller: the force at its point each PSI */
static void force_controller(const ivp_event_sim_t *event_sim, ivp_object_t *object, void *ctx)
{
    ivp_legacy_joint_t *joint = ctx;
    (void)object;
    if (joint->body == NULL || nmo_ivp_legacy_object(joint->body) == NULL) {
        return;
    }
    ivp_core_t *core = ivp_object_get_core(nmo_ivp_legacy_object(joint->body));
    ivp_transform_r_t m;
    ivp_core_calc_at_matrix(core, ivp_environment_get_time(event_sim->environment), &m);
    ivp_vec3r_t local;
    ivp_transform_inv_dir(&local, &m, &joint->force_ws);
    /* The authored lever arm is stored directly in core space. A world
     * round trip can erase it before the torque is applied. */
    const ivp_vec3f_t point_cs = ivp_vec3f_from_r(&joint->position_cs);
    const ivp_vec3f_t force_cs = ivp_vec3f_from_r(&local);
    const ivp_vec3f_t force_ws = ivp_vec3f_from_r(&joint->force_ws);
    ivp_core_async_push_core(core, &point_cs, &force_cs, &force_ws);
}

static nmo_status_t create_constraint(void *user_data, const nmo_engine_physics_constraint_t *c,
                                      void *object1, void *object2, void **out_handle)
{
    nmo_physics_ivp_t *p = (nmo_physics_ivp_t *)user_data;
    *out_handle = NULL;
    ivp_body_t *a = (ivp_body_t *)object1, *b = (ivp_body_t *)object2;
    bool force = c->kind == NMO_ENGINE_PHYSICS_FORCE;
#ifdef NMO_IVP_HANDLE_WORLD
    if (p->world) {
        if (!a || !ivp_world_body_is_alive(p->world, a->handle) ||
            (!force && (!b || !ivp_world_body_is_alive(p->world, b->handle)))) return NMO_ERR_INVALID_ARGUMENT;
    } else
#endif
    if (p->env == NULL || !a || !nmo_ivp_legacy_object(a) ||
        (!force && (!b || !nmo_ivp_legacy_object(b)))) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    size_t bytes = nmo_ivp_uses_handles(p) ? sizeof(ivp_joint_t) : sizeof(ivp_legacy_joint_t);
    bool reuse = nmo_ivp_uses_handles(p) && p->joint_count < p->joint_slots;
    ivp_joint_t *joint = reuse ? p->joints[p->joint_count] :
        nmo_alloc_zeroed_array(p->allocator, 1, bytes, IVP_STORAGE_ALIGNMENT);
    if (joint == NULL) {
        return NMO_ERR_NOMEM;
    }
    if (!nmo_reserve_items(p->allocator, (void **)&p->joints, p->joint_count, &p->joint_capacity,
                           p->joint_count + 1u, sizeof(*p->joints))) {
        if (!reuse) nmo_free(p->allocator, joint);
        return NMO_ERR_NOMEM;
    }
    joint->kind = c->kind;
#ifdef NMO_IVP_HANDLE_WORLD
    if (p->world) {
        if (!nmo_ivp_world_join(p, joint, c, a, b)) {
            if (reuse) memset(joint, 0, sizeof(*joint));
            else nmo_free(p->allocator, joint);
            return NMO_ERR_INVALID_ARGUMENT;
        }
        goto publish;
    }
#endif
    ivp_object_t *first = nmo_ivp_legacy_object(a);
    ivp_object_t *second = force ? NULL : nmo_ivp_legacy_object(b);
    ivp_legacy_joint_t *legacy = (ivp_legacy_joint_t *)joint;
    ivp_vec3r_t anchor = vec(c->anchor), axis = vec(c->axis);
    if (c->kind == NMO_ENGINE_PHYSICS_SPRING) {
        /* PhysicsSpringCall: anchors in world space, absolute values */
        ivp_vec3r_t a_os = object_space(first, c->anchor), b_os = object_space(second, c->anchor2);
        ivp_spring_state_init(&legacy->spring);
        ivp_spring_state_setup(&legacy->spring, first, &a_os, second, &b_os, c->constant,
                               c->damping, c->length);
        /* IVP_Template_Spring::rel_pos_damp, taken by the constructor: the setter would wake
           the objects, and a spring between frozen objects leaves them frozen */
        legacy->spring.rel_pos_damp = (ivp_real_t)(float)c->global_damping;
        legacy->controller = ivp_environment_add_controller(p->env, IVP_CP_ACTUATOR,
                                                           ivp_controller_spring, &legacy->spring);
    } else if (force) {
        /* PhysicsForceCall: the point in the core's space at its making */
        if (c->anchor_is_core_space) {
            legacy->position_cs = anchor;
        } else {
            ivp_transform_r_t core_m;
            ivp_core_t *core = ivp_object_get_core(first);
            ivp_core_calc_at_matrix(core, ivp_environment_get_time(p->env), &core_m);
            ivp_vec3r_t ws = vec(c->anchor2);
            ivp_transform_inv_point(&legacy->position_cs, &core_m, &ws);
        }
        legacy->force_ws = axis;
        legacy->body = a;
        legacy->controller = ivp_environment_create_core_controller(p->env, IVP_CP_ACTUATOR,
                                                                   force_controller, legacy);
        ivp_environment_add_controller_to_core(p->env, legacy->controller, first);
    } else {
        /* PhysicsHingeCall, PhysicsSliderCall, PhysicsBallJointCall: set_constraint_ws */
        ivp_constraint_template_t t;
        ivp_constraint_template_init(&t);
        if (c->kind == NMO_ENGINE_PHYSICS_HINGE) {
            ivp_constraint_template_set_constraint_ws(&t, first, &anchor, &axis, 3u, 2u,
                                                      second, NULL);
            if (c->limited) {
                ivp_constraint_template_limit_axis(&t, 3 + 2, c->lower, c->upper);
            }
        } else if (c->kind == NMO_ENGINE_PHYSICS_SLIDER) {
            ivp_constraint_template_set_constraint_ws(&t, first, &anchor, &axis, 2u, 3u,
                                                      second, NULL);
            if (c->limited) {
                ivp_constraint_template_limit_axis(&t, 2, c->lower, c->upper);
            }
        } else if (c->kind == NMO_ENGINE_PHYSICS_BALL_JOINT_TWO_ANCHORS) {
            ivp_transform_r_t reference;
            ivp_object_get_m_world_f_object_AT(first, &reference);
            ivp_vec3r_t anchor_os, delta_os;
            ivp_vec3r_t delta = ivp_vec3r(c->anchor2[0] - c->anchor[0],
                                         c->anchor2[1] - c->anchor[1],
                                         c->anchor2[2] - c->anchor[2]);
            ivp_transform_inv_point(&anchor_os, &reference, &anchor);
            ivp_transform_inv_dir(&delta_os, &reference, &delta);
            ivp_constraint_template_set_ballsocket_tense_Ros(&t, first, &anchor_os, second, &delta_os);
        } else {
            ivp_constraint_template_set_ballsocket_ws(&t, first, &anchor, second);
        }
        ivp_constraint_init_from_template(&legacy->constraint, &t);
        legacy->controller = ivp_environment_add_controller(p->env, IVP_CP_CONSTRAINTS,
                                                           ivp_controller_constraint, &legacy->constraint);
    }
    if (!ivp_controller_handle_is_valid(legacy->controller)) {
        nmo_free(p->allocator, joint);
        return NMO_ERR_INVALID_ARGUMENT;
    }
#ifdef NMO_IVP_HANDLE_WORLD
publish:
#endif
    p->joints[p->joint_count++] = joint;
    if (nmo_ivp_uses_handles(p) && p->joint_slots < p->joint_count) {
        /* Reserve the proxy prefix with the pointer array, while never
         * making an unused spare a prerequisite for publishing a joint. */
        p->joint_slots = p->joint_count;
        while (p->joint_slots < p->joint_capacity) {
            ivp_joint_t *spare = nmo_alloc_zeroed_array(p->allocator, 1, bytes, IVP_STORAGE_ALIGNMENT);
            if (!spare) break;
            p->joints[p->joint_slots++] = spare;
        }
    }
    joint->alive = true;
    *out_handle = joint;
    return NMO_OK;
}

static void destroy_constraint(void *user_data, void *handle)
{
    nmo_physics_ivp_t *p = (nmo_physics_ivp_t *)user_data;
    ivp_joint_t *joint = (ivp_joint_t *)handle;
    if (joint == NULL) {
        return;
    }
#ifdef NMO_IVP_HANDLE_WORLD
    if (joint->alive && p->world) ivp_world_destroy_joint(p->world, joint->handle);
#endif
    if (joint->alive && p->env != NULL) {
        ivp_environment_remove_controller(p->env, ((ivp_legacy_joint_t *)joint)->controller);
    }
    for (size_t i = 0; i < p->joint_count; i++) {
        if (p->joints[i] == joint) {
            memmove(&p->joints[i], &p->joints[i + 1], (p->joint_count - i - 1u) * sizeof(*p->joints));
            p->joint_count--;
            if (nmo_ivp_uses_handles(p)) {
                memset(joint, 0, sizeof(*joint));
                p->joints[p->joint_count] = joint;
                return;
            }
            break;
        }
    }
    nmo_free(p->allocator, joint);
}

/* async_push_object_ws */
static void push(void *user_data, void *object, const float position[3], const float impulse[3])
{
#ifdef NMO_IVP_HANDLE_WORLD
    nmo_physics_ivp_t *p = user_data;
    if (p->world && object) {
        ivp_vec3r_t at = vec(position), by = vec(impulse);
        ivp_world_body_apply_impulse_ws(p->world, ((ivp_body_t *)object)->handle, &at, &by);
        return;
    }
#endif
    ivp_body_t *body = (ivp_body_t *)object;
    (void)user_data;
    if (body != NULL && nmo_ivp_legacy_object(body) != NULL) {
        ivp_vec3r_t at = vec(position), by = vec(impulse);
        ivp_object_async_push_ws(nmo_ivp_legacy_object(body), &at, &by);
    }
}

static bool read_core_pose(void *user_data, void *object, nmo_engine_physics_core_pose_t *out)
{
    nmo_physics_ivp_t *p = user_data;
    const ivp_body_t *body = object;
    if (!body) return false;
    ivp_transform_r_t core_pose;
#ifdef NMO_IVP_HANDLE_WORLD
    if (p->world) {
        if (ivp_world_body_get_core_transform_at(p->world, body->handle, &core_pose) != IVP_OK) return false;
    } else
#endif
    {
        if (nmo_ivp_legacy_object(body) == NULL || p->env == NULL) return false;
        ivp_core_calc_at_matrix(ivp_object_get_core(nmo_ivp_legacy_object(body)),
                                ivp_environment_get_time(p->env), &core_pose);
    }
    for (int i = 0; i < 3; i++) {
        out->center_of_mass[i] = core_pose.pos.k[i];
        for (int j = 0; j < 3; j++) out->axes[i][j] = core_pose.rot.rows[j].k[i];
    }
    return true;
}

static void push_core_impulse(ivp_body_t *body, const float point_core[3], const ivp_vec3r_t *world)
{
    /* Keep the projection in this translation unit. libivp and the CK
       adapter need not have identical FP contraction settings. */
    ivp_transform_r_t object_to_world;
#ifdef NMO_IVP_HANDLE_WORLD
    if (body->owner->world) {
        if (ivp_world_body_get_transform_at(body->owner->world, body->handle,
                                            &object_to_world) != IVP_OK) return;
    } else
#endif
    ivp_object_get_m_world_f_object_AT(nmo_ivp_legacy_object(body), &object_to_world);
    ivp_vec3r_t object_direction;
    ivp_transform_inv_dir(&object_direction, &object_to_world, world);
    const ivp_vec3f_t point = ivp_vec3f(point_core[0], point_core[1], point_core[2]);
    const ivp_vec3f_t local = ivp_vec3f_from_r(&object_direction), rounded_world = ivp_vec3f_from_r(world);
#ifdef NMO_IVP_HANDLE_WORLD
    if (body->owner->world) {
        ivp_world_body_apply_impulse_core(body->owner->world, body->handle, &point, &local, &rounded_world);
        return;
    }
#endif
    ivp_core_async_push_core(ivp_object_get_core(nmo_ivp_legacy_object(body)), &point, &local, &rounded_world);
}

static void push_core(void *user_data, void *object, const float position_core[3],
                      const float impulse_core[3], const float impulse_world[3])
{
    (void)user_data;
    (void)impulse_core;
    ivp_body_t *body = object;
    if (!body) return;
#ifdef NMO_IVP_HANDLE_WORLD
    if (!body->owner->world)
#endif
    if (!nmo_ivp_legacy_object(body)) return;
    const ivp_vec3r_t world = vec(impulse_world);
    push_core_impulse(body, position_core, &world);
}

static void apply_impulse(void *user_data, void *object, const nmo_engine_physics_impulse_t *impulse)
{
    (void)user_data;
    ivp_body_t *body = object;
    if (!body) return;
#ifdef NMO_IVP_HANDLE_WORLD
    if (!body->owner->world)
#endif
    if (!nmo_ivp_legacy_object(body)) return;
    const double *dir = impulse->world_direction;
    ivp_vec3r_t world = ivp_vec3r(dir[0], dir[1], dir[2]);
    if (ivp_vec3r_dot(&world, &world) <= 0.0001f) world = ivp_vec3r(1, 0, 0);
    else (void)ivp_vec3r_normalize(&world);
    ivp_vec3r_scale(&world, &world, impulse->magnitude);
    if (impulse->point_in_core) {
        push_core_impulse(body, impulse->point, &world);
    } else {
        const ivp_vec3r_t point = vec(impulse->point);
#ifdef NMO_IVP_HANDLE_WORLD
        if (body->owner->world) {
            ivp_world_body_apply_impulse_ws(body->owner->world, body->handle, &point, &world);
            return;
        }
#endif
        ivp_object_async_push_ws(nmo_ivp_legacy_object(body), &point, &world);
    }
}

static void wake_up(void *user_data, void *object)
{
#ifdef NMO_IVP_HANDLE_WORLD
    nmo_physics_ivp_t *p = user_data;
    if (p->world && object) {
        ivp_world_body_ensure_in_simulation(p->world, ((ivp_body_t *)object)->handle);
        return;
    }
#endif
    ivp_body_t *body = (ivp_body_t *)object;
    (void)user_data;
    if (body != NULL && nmo_ivp_legacy_object(body) != NULL) {
        ivp_object_ensure_in_simulation(nmo_ivp_legacy_object(body));
    }
}

static void set_gravity(void *user_data, const float gravity[3])
{
    nmo_physics_ivp_t *p = (nmo_physics_ivp_t *)user_data;
    p->gravity = vec(gravity);
#ifdef NMO_IVP_HANDLE_WORLD
    if (p->world) ivp_world_set_gravity(p->world, &p->gravity);
#endif
    if (p->env != NULL) {
        ivp_environment_set_gravity(p->env, &p->gravity);
    }
}

/* The entity of the other object of a contact; 0 for one not physical through the engine */
static nmo_object_id_t other_entity(const ivp_body_t *body, ivp_object_t *a, ivp_object_t *b)
{
    ivp_object_t *other = a == nmo_ivp_legacy_object(body) ? b : a;
    const ivp_body_t *other_body =
        other != NULL ? (const ivp_body_t *)ivp_object_get_client_data(other) : NULL;
    return other_body != NULL ? other_body->entity : 0;
}

static void copy3(float out[3], const ivp_vec3r_t *v)
{
    for (int k = 0; k < 3; k++) {
        out[k] = (float)v->k[k];
    }
}

/* event_pre_collision */
static void heard_collision(void *ctx, const ivp_collision_event_t *event)
{
    ivp_body_t *body = (ivp_body_t *)ctx;
    nmo_engine_physics_collision_t c;
    memset(&c, 0, sizeof(c));
    c.object = body->entity;
    c.other = other_entity(body, event->obj_a, event->obj_b);
    c.object_first = event->obj_a == nmo_ivp_legacy_object(body);
    copy3(c.speed, &event->speed);
    copy3(c.normal, &event->contact_normal);
    copy3(c.point, &event->contact_point);
    nmo_engine_physics_collision(body->owner->engine, &c);
}

/* event_friction_created / event_friction_deleted */
static void heard_contact_started(void *ctx, const ivp_friction_event_t *event)
{
    ivp_body_t *body = (ivp_body_t *)ctx;
    nmo_engine_physics_contact(body->owner->engine, body->entity,
                               other_entity(body, event->obj_a, event->obj_b), true);
}

static void heard_contact_ended(void *ctx, const ivp_friction_event_t *event)
{
    ivp_body_t *body = (ivp_body_t *)ctx;
    nmo_engine_physics_contact(body->owner->engine, body->entity,
                               other_entity(body, event->obj_a, event->obj_b), false);
}

/* add_listener_collision (pre collision and friction) / remove_listener_collision */
static void listen_object(void *user_data, void *object, bool on)
{
#ifdef NMO_IVP_HANDLE_WORLD
    nmo_physics_ivp_t *p = user_data;
    if (p->world && object) {
        ivp_world_body_set_listen_collisions(p->world, ((ivp_body_t *)object)->handle, on);
        return;
    }
#endif
    ivp_body_t *body = (ivp_body_t *)object;
    (void)user_data;
    ivp_legacy_body_t *legacy = nmo_ivp_legacy_body(body);
    if (body == NULL || legacy->object == NULL || legacy->listening == on) {
        return;
    }
    if (on) {
        ivp_collision_listener_init(&legacy->listener,
                                    IVP_COLLISION_CB_POST_COLLISION | IVP_COLLISION_CB_FRICTION_CREATED |
                                        IVP_COLLISION_CB_FRICTION_DELETED,
                                    body);
        /* PhysicsCollDetectionListener::event_post_collision: the impact's speed is known */
        legacy->listener.post_collision_fn = heard_collision;
        legacy->listener.friction_created_fn = heard_contact_started;
        legacy->listener.friction_deleted_fn = heard_contact_ended;
        legacy->listening = ivp_object_add_collision_listener(legacy->object, &legacy->listener) == 0;
    } else {
        ivp_object_remove_collision_listener(legacy->object, &legacy->listener);
        legacy->listening = false;
    }
}

static double now(void *user_data)
{
    nmo_physics_ivp_t *p = (nmo_physics_ivp_t *)user_data;
#ifdef NMO_IVP_HANDLE_WORLD
    if (p->world) return (double)(p->in_event ? p->event_time : ivp_world_time(p->world));
#endif
    return p->env != NULL ? (double)ivp_environment_get_time(p->env) : 0.0;
}

/* An attacher gone with its phantom's set (the phantom's object deleted) */
static void attacher_deleted(void *ctx, ivp_buoyancy_attacher_t *attacher)
{
    (void)attacher;
    ((ivp_liquid_t *)ctx)->attacher = NULL;
}

static bool rollback_new_phantom(nmo_physics_ivp_t *p, ivp_body_t *body)
{
#ifdef NMO_IVP_HAS_PHANTOM_ROLLBACK
    (void)p;
    ivp_object_rollback_phantom_conversion(nmo_ivp_legacy_object(body));
    return true;
#else
    retire_body_object(p, body);
    return false;
#endif
}

static nmo_status_t fail_buoyancy_after_phantom(nmo_physics_ivp_t *p, ivp_body_t *body,
                                                bool new_phantom, ivp_liquid_t *liquid,
                                                ivp_buoyancy_state_t *t, nmo_status_t cause)
{
    if (liquid->attacher != NULL) {
        ivp_buoyancy_attacher_destroy(liquid->attacher);
        liquid->attacher = NULL;
    }
    nmo_free(p->allocator, t);
    nmo_free(p->allocator, liquid);
    if (new_phantom && !rollback_new_phantom(p, body)) {
        return NMO_ERR_CORRUPT;
    }
    return cause;
}

/*
 * PhysicsBuoyancyCall::Call: the object a phantom keeping the cores in it,
 * the plane through the surface points as IVP_U_Float_Hesse makes it
 * (normal (p2 - p0) x (p1 - p0), normalized; the liquid on its positive
 * side), and a buoyancy attached to those cores with the block's factors
 * and IVP_Template_Buoyancy's other values as the DLL sets them.
 */
static nmo_status_t add_buoyancy(void *user_data, void *object, const nmo_engine_physics_buoyancy_t *b)
{
    nmo_physics_ivp_t *p = (nmo_physics_ivp_t *)user_data;
    ivp_body_t *body = (ivp_body_t *)object;
    if (!p || !body || !b) return NMO_ERR_INVALID_ARGUMENT;
    /* IVP_U_Float_Hesse::calc_hesse and normize, in its float and double steps */
    const float *p0 = b->surface[0], *p1 = b->surface[1], *p2 = b->surface[2];
    double a[3], e[3];
    for (int k = 0; k < 3; k++) {
        a[k] = (double)p1[k] - p0[k];
        e[k] = (double)p2[k] - p0[k];
    }
    float n[3] = {(float)(e[1] * a[2] - a[1] * e[2]), (float)(e[2] * a[0] - a[2] * e[0]),
                  (float)(e[0] * a[1] - a[0] * e[1])};
    float hesse = (float)-((double)n[0] * p0[0] + (double)n[1] * p0[1] + (double)n[2] * p0[2]);
    double length = sqrt((double)n[0] * n[0] + (double)n[1] * n[1] + (double)n[2] * n[2]);
    if (length < 1e-12) {
        n[0] = n[1] = n[2] = 0.0f;
        hesse = 0.0f;
    } else {
        double inv = 1.0 / length;
        for (int k = 0; k < 3; k++) {
            n[k] = (float)(n[k] * inv);
        }
        hesse = (float)(hesse * inv);
    }
    /* libivp's plane: the normal out of the liquid, normal . x = height on it */
    ivp_vec3r_t out_normal = ivp_vec3r(-n[0], -n[1], -n[2]);
#ifdef NMO_IVP_HANDLE_WORLD
    if (p->world) {
        ivp_liquid_desc_t desc;
        ivp_liquid_desc_init(&desc, hesse, b->density);
        desc.phantom_body = body->handle;
        desc.surface_normal = out_normal;
        desc.linear_drag = b->damp_factor;
        desc.friction_damp_factor = b->friction_factor;
        desc.angular_drag = 0.01f;
        desc.viscosity_factor = b->viscosity;
        desc.torque_factor = b->torque_factor;
        desc.viscosity_input_factor = b->suction_factor;
        desc.flow_velocity = vec(b->current);
        ivp_result_t result;
        ivp_world_create_liquid(p->world, &desc, &result);
        nmo_ivp_world_drain(p);
        return result == IVP_OK ? NMO_OK :
            (result == IVP_ERR_OUT_OF_MEMORY ? NMO_ERR_NOMEM : NMO_ERR_INVALID_ARGUMENT);
    }
#endif
    if (p->env == NULL || nmo_ivp_legacy_object(body) == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    ivp_liquid_t *liquid = nmo_alloc_zeroed_array(p->allocator, 1, sizeof(*liquid), IVP_STORAGE_ALIGNMENT);
    ivp_buoyancy_state_t *t = nmo_alloc_zeroed_array(p->allocator, 1, sizeof(*t), IVP_STORAGE_ALIGNMENT);
    if (liquid == NULL || t == NULL ||
        !nmo_reserve_items(p->allocator, (void **)&p->liquids, p->liquid_count, &p->liquid_capacity,
                           p->liquid_count + 1u, sizeof(*p->liquids))) {
        nmo_free(p->allocator, liquid);
        nmo_free(p->allocator, t);
        return NMO_ERR_NOMEM;
    }
    ivp_template_phantom_t phantom_template;
    ivp_template_phantom_init(&phantom_template);
    phantom_template.manage_intruding_cores = true;
    const size_t failures = environment_failures(p);
    ivp_controller_phantom_t *phantom = ivp_object_get_controller_phantom(nmo_ivp_legacy_object(body));
    const bool new_phantom = phantom == NULL;
    if (new_phantom) {
        phantom = ivp_object_convert_to_phantom(nmo_ivp_legacy_object(body), &phantom_template);
    }
    if (phantom == NULL) {
        nmo_free(p->allocator, liquid);
        nmo_free(p->allocator, t);
        return environment_failures(p) != failures ? NMO_ERR_NOMEM : NMO_ERR_INVALID_ARGUMENT;
    }
    if (new_phantom && environment_failures(p) != failures) {
        return fail_buoyancy_after_phantom(p, body, true, liquid, t, NMO_ERR_NOMEM);
    }
    ivp_set_active_t *intruding_cores = ivp_controller_phantom_get_intruding_cores(phantom);
    if (intruding_cores == NULL) {
        return fail_buoyancy_after_phantom(p, body, new_phantom, liquid, t, NMO_ERR_INVALID_STATE);
    }
    ivp_liquid_surface_simple_init_plane(&liquid->surface, &out_normal, hesse, b->density);
    liquid->surface.flow_velocity = vec(b->current);
    ivp_buoyancy_init_plane(t, &out_normal, hesse, b->density);
    ivp_buoyancy_set_liquid_surface(t, &liquid->surface.base);
    t->simulate_wing_behavior = false;
    t->use_interpolation = false;
    t->linear_drag = b->damp_factor;
    t->fluid_density = b->density;
    t->friction_damp_factor = b->friction_factor;
    t->buoyancy_eps = 1.0e-10;
    t->angular_drag = 0.01f;
    t->max_interpolation_tries = 10;
    t->max_tries_nr_of_vectors_involved = 15;
    t->use_stochastic_insertion = true;
    t->insert_extrapol_only = true;
    t->mi_weight_current_speed = 1.0;
    t->mi_weight_surface = 1.0;
    t->mi_weight_rot_speed = 1.0;
    t->max_res = 0.01f;
    t->nr_future_psi_for_extrapolation = 1;
    t->viscosity_factor = b->viscosity;
    t->torque_factor = b->torque_factor;
    t->viscosity_input_factor = b->suction_factor;
    liquid->attacher = ivp_buoyancy_attacher_create(p->env, t, intruding_cores);
    nmo_free(p->allocator, t);
    if (liquid->attacher == NULL || environment_failures(p) != failures) {
        const nmo_status_t cause =
            environment_failures(p) != failures ? NMO_ERR_NOMEM : NMO_ERR_INVALID_ARGUMENT;
        return fail_buoyancy_after_phantom(p, body, new_phantom, liquid, NULL, cause);
    }
    p->liquids[p->liquid_count++] = liquid;
    ivp_buoyancy_attacher_set_deleted_listener(liquid->attacher, attacher_deleted, liquid);
    return NMO_OK;
}

/* The attachers detached before their environment goes: on its deletion an attacher would take
   the cores out of its phantom's set, which the phantom then removes them from again */
static void detach_liquids(nmo_physics_ivp_t *p)
{
    for (size_t i = 0; i < p->liquid_count; i++) {
        if (p->liquids[i]->attacher != NULL) {
            ivp_buoyancy_attacher_destroy(p->liquids[i]->attacher);
            p->liquids[i]->attacher = NULL;
        }
    }
}

/* The liquids' surfaces freed, once no buoyancy reads them */
static void drop_liquids(nmo_physics_ivp_t *p)
{
    for (size_t i = 0; i < p->liquid_count; i++) {
        nmo_free(p->allocator, p->liquids[i]);
    }
    p->liquid_count = 0;
}

/* The environment's objects and controllers gone (their handles stay, inert) */
static void drop_environment(nmo_physics_ivp_t *p)
{
#ifdef NMO_IVP_HANDLE_WORLD
    if (p->world) {
        nmo_ivp_world_reset(p);
        return;
    }
#endif
    while (p->last_awake != NULL) remove_awake_body(p->last_awake);
    for (size_t i = 0; i < p->joint_count; i++) {
        p->joints[i]->alive = false;
    }
    for (size_t i = 0; i < p->body_count; i++) {
        nmo_ivp_legacy_body(p->bodies[i])->object = NULL;
        nmo_ivp_legacy_body(p->bodies[i])->listening = false;
    }
    detach_liquids(p);
    if (p->env != NULL) {
        ivp_environment_destroy(p->env);
        p->env = NULL;
    }
    drop_liquids(p);
}

static void close_world(void *user_data)
{
    nmo_physics_ivp_t *p = (nmo_physics_ivp_t *)user_data;
    drop_environment(p);
    p->gravity = ivp_vec3r(0, -9.81, 0);
}

static void open_world(void *user_data)
{
#ifdef NMO_IVP_HANDLE_WORLD
    nmo_physics_ivp_t *p = user_data;
    if (p->world) {
        p->world_open = true;
        return;
    }
#endif
    environment(user_data);
}

/* CKIpionManager::DeleteCollisionSurface: the polygon shapes freed (no object uses them) */
static void delete_surfaces(void *user_data)
{
    nmo_physics_ivp_t *p = (nmo_physics_ivp_t *)user_data;
    for (size_t i = 0; i < p->shape_count; i++) {
        nmo_ivp_release_shape(p->shapes[i]);
    }
    p->shape_count = 0;
}

static void advance_world(void *user_data, nmo_engine_t *engine, float seconds)
{
#ifdef NMO_IVP_HANDLE_WORLD
    nmo_physics_ivp_t *p = user_data;
    if (p->world) {
        p->world_open = true;
        if (ivp_world_step_dtime(p->world, seconds) != IVP_OK) p->world_failed = true;
        nmo_ivp_world_drain(p);
        return;
    }
#endif
    (void)engine;
    ivp_environment_t *env = environment(user_data);
    if (env != NULL) ivp_environment_simulate_dtime(env, seconds);
}

#ifndef NMO_IVP_HANDLE_WORLD
static
#endif
void nmo_ivp_publish_pose(ivp_body_t *body, const ivp_transform_r_t *m)
{
    float world[16] = {0};
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) {
            world[c * 4 + r] = (float)m->rot.rows[r].k[c] * body->world_scale[c];
        }
    }
    world[12] = (float)m->pos.k[0];
    world[13] = (float)m->pos.k[1];
    world[14] = (float)m->pos.k[2];
    world[15] = 1.0f;
    nmo_engine_set_entity_world_matrix(body->owner->engine, body->entity, world, false);
}

/* The manager processes contact delays before publishing in reverse revival order. */
static void publish_poses(void *user_data, nmo_engine_t *engine)
{
#ifdef NMO_IVP_HANDLE_WORLD
    if (((nmo_physics_ivp_t *)user_data)->world) {
        nmo_ivp_world_publish(user_data);
        return;
    }
#endif
    (void)engine;
    nmo_physics_ivp_t *p = (nmo_physics_ivp_t *)user_data;
    if (p->env == NULL) {
        return;
    }
    for (ivp_body_t *body = p->last_awake; body != NULL; body = nmo_ivp_legacy_body(body)->previous_awake) {
        ivp_object_t *object = nmo_ivp_legacy_object(body);
        if (object == NULL || ivp_object_is_unmoveable(object) || ivp_object_is_frozen(object)) {
            continue;
        }
        ivp_transform_r_t m;
        ivp_object_get_m_world_f_object_AT(object, &m);
        nmo_ivp_publish_pose(body, &m);
    }
}

static void free_adapter(nmo_physics_ivp_t *p)
{
#ifdef NMO_HAS_CHECKPOINTS
    if (p->region) {
#ifdef NMO_IVP_HANDLE_WORLD
        nmo_ivp_world_dispose(p);
#endif
        nmo_ivp_region_adapter_destroy(p);
        return;
    }
#endif
    nmo_free(p->allocator, p);
}

nmo_status_t nmo_physics_ivp_attach(nmo_engine_t *engine, nmo_physics_ivp_t **out_physics)
{
    if (engine == NULL || out_physics == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    *out_physics = NULL;
    nmo_physics_ivp_t *p;
#ifdef NMO_HAS_CHECKPOINTS
    if (nmo_engine_has_runtime_region(engine)) {
        p = nmo_ivp_region_adapter_create();
        if (!p) return NMO_ERR_NOMEM;
        initialize_adapter(p, engine);
        p->allocator = &p->region_allocator;
        p->host = nmo_allocator_default();
#ifdef NMO_IVP_HANDLE_WORLD
        if (!nmo_ivp_world_init(p)) {
            free_adapter(p);
            return NMO_ERR_NOMEM;
        }
#endif
    } else
#endif
    {
        p = nmo_alloc_zeroed_array(nmo_engine_get_allocator(engine), 1, sizeof(*p), IVP_STORAGE_ALIGNMENT);
        if (!p) return NMO_ERR_NOMEM;
        initialize_adapter(p, engine);
    }
    nmo_engine_physics_provider_t provider = {
        .user_data = p,
        .create_object = create_object,
        .destroy_object = destroy_object,
        .create_constraint = create_constraint,
        .destroy_constraint = destroy_constraint,
        .push = push,
        .wake_up = wake_up,
        .set_gravity = set_gravity,
        .simulate = advance_world,
        .listen = listen_object,
        .time = now,
        .delete_surfaces = delete_surfaces,
        .add_buoyancy = add_buoyancy,
    };
    const nmo_engine_physics_world_lifecycle_t lifecycle = {close_world, open_world};
    const nmo_engine_physics_provider_extensions_t extensions = {
        .struct_size = sizeof(extensions), .push_core = push_core,
        .read_core_pose = read_core_pose,
        .apply_impulse = sizeof(ivp_real_t) == sizeof(double) ? apply_impulse : NULL,
        .publish_poses = publish_poses,
    };
#ifdef NMO_HAS_CHECKPOINTS
    nmo_status_t status = nmo_engine_replace_physics_checkpoint_provider(
        engine, &provider, &lifecycle, &extensions, p->region ? &nmo_ivp_checkpoint_ops : NULL);
#else
    nmo_status_t status = nmo_engine_replace_physics_provider_ex(
        engine, &provider, &lifecycle, &extensions);
#endif
    if (status != NMO_OK) {
        free_adapter(p);
        return status;
    }
    *out_physics = p;
    return NMO_OK;
}

void nmo_physics_ivp_detach(nmo_physics_ivp_t *p)
{
    (void)nmo_physics_ivp_try_detach(p);
}

nmo_status_t nmo_physics_ivp_try_detach(nmo_physics_ivp_t *p)
{
    if (p == NULL) return NMO_OK;
    nmo_status_t status = nmo_engine_release_physics_provider(p->engine, p);
    if (status != NMO_OK && status != NMO_ERR_NOT_FOUND) return status;
    drop_environment(p);
    for (size_t i = 0; i < p->body_count; i++) {
        free_body(p->bodies[i]);
    }
    size_t slots = p->joint_slots ? p->joint_slots : p->joint_count;
    for (size_t i = 0; i < slots; i++) {
        nmo_free(p->allocator, p->joints[i]);
    }
    delete_surfaces(p);
    nmo_free(p->allocator, p->bodies);
    nmo_free(p->allocator, p->joints);
    nmo_free(p->allocator, p->shapes);
    nmo_free(p->allocator, p->liquids);
    free_adapter(p);
    return NMO_OK;
}
