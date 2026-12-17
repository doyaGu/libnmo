/* World-space impulse hooks for the in-process IVP test adapter. */
#ifndef NMO_TEST_PHYSICS_IVP_IMPULSE_PROBE_H
#define NMO_TEST_PHYSICS_IVP_IMPULSE_PROBE_H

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
        ivp_object_async_add_speed_ws(nmo_ivp_legacy_object(body), &velocity);
    }
    return status;
}

static bool sample_core_world_point(impulse_probe_t *probe, ivp_body_t *body, const float point[3],
                                    double world[3])
{
    if (body == NULL || nmo_ivp_legacy_object(body) == NULL) return false;
    ivp_transform_r_t core_pose;
    const ivp_core_t *core = ivp_object_get_core(nmo_ivp_legacy_object(body));
    probe->asleep_at_query = ivp_object_is_frozen(nmo_ivp_legacy_object(body));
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
    ivp_object_async_push_ws(nmo_ivp_legacy_object(body), &at, &by);
    const ivp_core_t *core = ivp_object_get_core(nmo_ivp_legacy_object(body));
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
    probe->asleep_at_query = ivp_object_is_frozen(nmo_ivp_legacy_object(body));
    probe->wake_queued_at_query = ivp_object_get_core(nmo_ivp_legacy_object(body))->is_in_wakeup_vec;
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

#endif
