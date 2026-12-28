#include "test_framework.h"
#include "core/nmo_allocator_util.h"
#include "platform/nmo_threads.h"
#include "../../src/physics_ivp/checkpoint.h"
#include "../../src/physics_ivp/physics_ivp_internal.h"
#include "engine/nmo_engine_checkpoint_provider.h"

typedef struct fork_job {
    ivp_world_snapshot_t *snapshot;
    ivp_body_h_t body;
    uint64_t expected;
    bool ok;
} fork_job_t;

static void fork_world(void *arg)
{
    fork_job_t *job = arg;
    ivp_world_t *world = ivp_world_create(NULL, NULL);
    if (!world) return;
    uint64_t id = 0;
    job->ok = ivp_world_prepare_restore(world, job->snapshot) == IVP_OK &&
              ivp_world_restore(world, job->snapshot) == IVP_OK &&
              ivp_world_matches_snapshot(world, job->snapshot) &&
              ivp_world_body_client_id(world, job->body, &id) == IVP_OK && id == 42 &&
              ivp_world_step_psi(world) == IVP_OK &&
              ivp_world_state_hash(world) == job->expected &&
              ivp_world_destroy_body(world, job->body) == IVP_OK &&
              !ivp_world_body_is_alive(world, job->body) &&
              ivp_world_restore(world, job->snapshot) == IVP_OK &&
              ivp_world_matches_snapshot(world, job->snapshot);
    ivp_world_destroy(world);
}

static nmo_physics_ivp_t *new_adapter(void)
{
    nmo_physics_ivp_t *p = nmo_ivp_region_adapter_create();
    if (!p) return NULL;
    p->gravity = ivp_vec3r(0, -9.81, 0);
    p->allocator = &p->region_allocator;
    if (!nmo_ivp_world_init(p)) {
        nmo_ivp_world_dispose(p);
        nmo_ivp_region_adapter_destroy(p);
        return NULL;
    }
    return p;
}

static void drop_adapter(nmo_physics_ivp_t *p)
{
    nmo_ivp_world_dispose(p);
    nmo_ivp_region_adapter_destroy(p);
}

TEST(ivp_world, share_dynamics_without_adapter_pointers)
{
    nmo_physics_ivp_t *p = new_adapter(), *other = new_adapter();
    ASSERT_NOT_NULL(p);
    ASSERT_NOT_NULL(other);
    ivp_body_t *body = nmo_alloc_zeroed_array(p->allocator, 1, sizeof(*body), IVP_STORAGE_ALIGNMENT);
    ASSERT_NOT_NULL(body);
    body->owner = p;
    body->entity = 42;
    ivp_object_template_t desc;
    ivp_object_template_init(&desc);
    desc.type = IVP_OBJECT_BALL;
    desc.ball_radius = 1;
    ASSERT_TRUE(nmo_ivp_world_add(body, &desc));
    ivp_body_h_t h = body->handle;
    ASSERT_EQ(IVP_OK, ivp_world_body_ensure_in_simulation(p->world, h));
    ASSERT_TRUE(nmo_reserve_items(p->allocator, (void **)&p->bodies, 0,
                                  &p->body_capacity, 1, sizeof(*p->bodies)));
    p->bodies[p->body_count++] = body;
    p->world_open = true;
    nmo_ivp_image_t *parent = nmo_ivp_capture(p);
    ASSERT_NOT_NULL(parent);
    ASSERT_EQ(IVP_OK, ivp_world_step_psi(p->world));
    nmo_ivp_image_t *child = nmo_ivp_checkpoint_ops.capture(p, parent);
    ASSERT_NOT_NULL(child);
    ASSERT_TRUE(nmo_ivp_checkpoint_ops.matches(p, child));
    uint64_t original = ivp_world_state_hash(other->world);
    ASSERT_FALSE(nmo_ivp_restore(other, child));
    ASSERT_TRUE(original == ivp_world_state_hash(other->world));
    drop_adapter(other);
    ivp_world_snapshot_t *snapshot = nmo_ivp_image_share_dynamics(child);
    ASSERT_EQ(IVP_OK, ivp_world_step_psi(p->world));
    uint64_t next = ivp_world_state_hash(p->world);
    nmo_ivp_world_reset(p);
    ASSERT_FALSE(ivp_body_h_is_valid(body->handle));
    ASSERT_TRUE(nmo_ivp_restore(p, parent));
    ASSERT_TRUE(ivp_body_h_eq(body->handle, h) && nmo_ivp_world_lookup(p, h) == body);
    ASSERT_TRUE(nmo_ivp_checkpoint_ops.matches(p, parent));
    ASSERT_TRUE(nmo_ivp_restore(p, child));
    ASSERT_TRUE(nmo_ivp_checkpoint_ops.matches(p, child));
    nmo_ivp_image_destroy(child);
    nmo_ivp_image_destroy(parent);
    drop_adapter(p);
    if (!snapshot) {
        printf("No libivp relocation window, checked owner-only fallback\n");
        return;
    }
    ivp_world_snapshot_stats_t stats;
    ivp_world_snapshot_get_stats(snapshot, &stats);
    printf("Portable dynamics: %zu/%zu pages shared, %zu unique bytes\n",
           stats.shared_pages, stats.total_pages, stats.unique_bytes);
    ASSERT_TRUE(stats.shared_pages > 0 && stats.shared_pages < stats.total_pages);
    nmo_platform_thread_t threads[2];
    fork_job_t jobs[2];
    size_t started = 0;
    for (; started < 2; ++started) {
        jobs[started] = (fork_job_t){snapshot, h, next, false};
        if (!nmo_platform_thread_start(&threads[started], fork_world, &jobs[started])) break;
    }
    for (size_t i = 0; i < started; ++i) nmo_platform_thread_join(&threads[i]);
    ivp_world_snapshot_release(snapshot);
    ASSERT_EQ(2u, started);
    ASSERT_TRUE(jobs[0].ok && jobs[1].ok);
}

TEST(ivp_world, reject_stale_generation_after_binding_compaction)
{
    nmo_physics_ivp_t *p = new_adapter();
    ASSERT_NOT_NULL(p);
    ASSERT_TRUE(nmo_reserve_items(p->allocator, (void **)&p->bodies, 0,
                                  &p->body_capacity, 3, sizeof(*p->bodies)));
    ivp_body_h_t handles[3];
    for (size_t i = 0; i < 3; ++i) {
        ivp_body_t *b = nmo_alloc_zeroed_array(p->allocator, 1, sizeof(*b), IVP_STORAGE_ALIGNMENT);
        ASSERT_NOT_NULL(b);
        b->owner = p;
        b->entity = (nmo_object_id_t)i + 1;
        ivp_object_template_t desc;
        ivp_object_template_init(&desc);
        desc.type = IVP_OBJECT_BALL;
        desc.ball_radius = 1;
        ASSERT_TRUE(nmo_ivp_world_add(b, &desc));
        handles[i] = b->handle;
        p->bodies[p->body_count++] = b;
    }
    nmo_ivp_image_t *root = nmo_ivp_capture(p);
    ASSERT_NOT_NULL(root);
    ASSERT_EQ(IVP_OK, ivp_world_destroy_body(p->world, handles[0]));
    p->by_slot[handles[0].slot] = UINT32_MAX;
    p->bodies[0] = p->bodies[1];
    p->bodies[1] = p->bodies[2];
    p->body_count--;
    nmo_ivp_world_reindex(p, 0);
    ASSERT_NULL(nmo_ivp_world_lookup(p, handles[0]));
    ASSERT_EQ(2u, nmo_ivp_world_lookup(p, handles[1])->entity);
    ASSERT_EQ(3u, nmo_ivp_world_lookup(p, handles[2])->entity);
    ivp_body_h_t stale = handles[2];
    ++stale.gen;
    ASSERT_NULL(nmo_ivp_world_lookup(p, stale));
    ASSERT_TRUE(nmo_ivp_restore(p, root));
    ASSERT_TRUE(nmo_ivp_checkpoint_ops.matches(p, root));
    for (size_t i = 0; i < 3; ++i)
        ASSERT_TRUE(nmo_ivp_world_lookup(p, handles[i]) == p->bodies[i]);
    nmo_ivp_image_destroy(root);
    drop_adapter(p);
}

static ivp_body_t *bind_ball(nmo_physics_ivp_t *p, nmo_object_id_t id)
{
    ivp_body_t *b = nmo_alloc_zeroed_array(p->allocator, 1, sizeof(*b), IVP_STORAGE_ALIGNMENT);
    if (!b || !nmo_reserve_items(p->allocator, (void **)&p->bodies, p->body_count,
                                  &p->body_capacity, p->body_count + 1, sizeof(*p->bodies)))
        return NULL;
    b->owner = p;
    b->entity = id;
    b->world_scale[0] = b->world_scale[1] = b->world_scale[2] = 1.0f;
    ivp_object_template_t desc;
    ivp_object_template_init(&desc);
    desc.type = IVP_OBJECT_BALL;
    desc.ball_radius = 1;
    if (!nmo_ivp_world_add(b, &desc)) return NULL;
    p->bodies[p->body_count++] = b;
    p->world_open = true;
    return b;
}

typedef struct motion_job {
    const nmo_ivp_motion_t *motion;
    uint64_t expected;
    bool ok;
} motion_job_t;

static void restore_motion(void *arg)
{
    motion_job_t *job = arg;
    nmo_physics_ivp_t *p = new_adapter();
    if (!p) return;
    ivp_body_t *b = bind_ball(p, 42);
    nmo_ivp_image_t *root = b ? nmo_ivp_capture(p) : NULL;
    if (!root) goto done;
    if (nmo_ivp_motion_restore(p, 8, job->motion) || !nmo_ivp_checkpoint_ops.matches(p, root)) goto done;
    b->world_scale[0] = 2.0f;
    if (nmo_ivp_motion_restore(p, 7, job->motion)) goto done;
    b->world_scale[0] = 1.0f;
    ++b->handle.gen;
    if (nmo_ivp_motion_restore(p, 7, job->motion)) goto done;
    --b->handle.gen;
    if (!nmo_ivp_checkpoint_ops.matches(p, root)) goto done;
    void *token = NULL;
    if (!nmo_ivp_checkpoint_ops.prepare(p, root, &token)) goto done;
    bool accepted = nmo_ivp_motion_restore(p, 7, job->motion);
    nmo_ivp_checkpoint_ops.abort(p, token);
    if (accepted || !nmo_ivp_checkpoint_ops.matches(p, root)) goto done;
    for (int i = 0; i < 2; ++i) {
        if (!nmo_ivp_motion_restore(p, 7, job->motion) ||
            nmo_ivp_world_lookup(p, b->handle) != b || b->owner != p ||
            ivp_world_step_psi(p->world) != IVP_OK ||
            ivp_world_state_hash(p->world) != job->expected ||
            !nmo_ivp_restore(p, root) || !nmo_ivp_checkpoint_ops.matches(p, root)) goto done;
    }
    job->ok = true;
done:
    nmo_ivp_image_destroy(root);
    drop_adapter(p);
}

TEST(ivp_world, restore_motion_into_peer_bindings_after_sender_exit)
{
    nmo_physics_ivp_t *p = new_adapter();
    ASSERT_NOT_NULL(p);
    ivp_body_t *b = bind_ball(p, 42);
    ASSERT_NOT_NULL(b);
    ASSERT_EQ(IVP_OK, ivp_world_body_ensure_in_simulation(p->world, b->handle));
    ASSERT_EQ(IVP_OK, ivp_world_step_psi(p->world));
    nmo_ivp_world_drain(p);
    ASSERT_NULL(nmo_ivp_motion_capture(p, 0));
    p->in_event = true;
    ASSERT_NULL(nmo_ivp_motion_capture(p, 7));
    p->in_event = false;
    ivp_world_snapshot_t *check = ivp_world_capture(p->world, NULL);
    ASSERT_NOT_NULL(check);
    bool portable = ivp_world_snapshot_is_portable(check);
    ivp_world_snapshot_release(check);
    nmo_ivp_image_t *base = nmo_ivp_capture(p);
    ASSERT_NOT_NULL(base);
    nmo_ivp_motion_t *motion = NULL;
    ASSERT_NULL(nmo_ivp_capture_with_motion(p, 0, base, &motion));
    ASSERT_NULL(motion);
    ASSERT_EQ(IVP_OK, ivp_world_step_psi(p->world));
    nmo_ivp_world_drain(p);
    nmo_ivp_image_t *child = nmo_ivp_capture_with_motion(p, 7, base, &motion);
    ASSERT_EQ(portable, motion != NULL);
    ASSERT_EQ(portable, child != NULL);
    if (child) {
        ASSERT_TRUE(nmo_ivp_restore(p, base));
        ASSERT_TRUE(nmo_ivp_restore(p, child));
        nmo_ivp_image_destroy(child);
    }
    nmo_ivp_image_destroy(base);
    ASSERT_EQ(IVP_OK, ivp_world_step_psi(p->world));
    uint64_t expected = ivp_world_state_hash(p->world);
    drop_adapter(p);
    if (!portable) {
        printf("No relocation window, refused cross-thread motion transfer\n");
        return;
    }
    motion_job_t jobs[2] = {{motion, expected, false}, {motion, expected, false}};
    nmo_platform_thread_t threads[2];
    size_t n = 0;
    while (n < 2 && nmo_platform_thread_start(&threads[n], restore_motion, &jobs[n])) ++n;
    for (size_t i = 0; i < n; ++i) nmo_platform_thread_join(&threads[i]);
    nmo_ivp_motion_destroy(motion);
    ASSERT_EQ(2u, n);
    ASSERT_TRUE(jobs[0].ok && jobs[1].ok);
}

#ifdef NMO_COW_ENABLED
static ivp_body_t *append_sphere(nmo_physics_ivp_t *p, nmo_object_id_t id)
{
    if (!nmo_reserve_items(p->allocator, (void **)&p->bodies, p->body_count,
                           &p->body_capacity, NMO_IVP_BODY_SLOTS, sizeof(*p->bodies))) return NULL;
    size_t index = 0;
    while (index < NMO_IVP_BODY_SLOTS && p->body_slots[index].owner) ++index;
    if (index == NMO_IVP_BODY_SLOTS) return NULL;
    ivp_body_t *b = &p->body_slots[index];
    b->owner = p;
    b->entity = id;
    b->world_scale[0] = b->world_scale[1] = b->world_scale[2] = 1;
    ivp_object_template_t desc;
    ivp_object_template_init(&desc);
    desc.type = IVP_OBJECT_BALL;
    desc.ball_radius = 1;
    if (!nmo_ivp_world_add(b, &desc)) return NULL;
    p->bodies[p->body_count++] = b;
    p->world_open = true;
    return b;
}

/* Named shapes stay for the life of a world, long after their bodies. */
static bool name_shapes(nmo_physics_ivp_t *p, nmo_ivp_shape_t *shape, size_t count)
{
    if (!count) return true;
    if (!nmo_reserve_items(p->allocator, (void **)&p->shapes, 0, &p->shape_capacity,
                           count, sizeof(*p->shapes))) return false;
    shape->references = count + 1; /* the caller owns the storage */
    while (p->shape_count < count) p->shapes[p->shape_count++] = shape;
    return true;
}

static void check_body_order(size_t initial, bool replace, size_t shapes)
{
    nmo_ivp_shape_t named[2] = {{.name = "Floor"}, {.name = "Floor"}};
    nmo_physics_ivp_t *a = new_adapter(), *b = new_adapter();
    ASSERT_NOT_NULL(a);
    ASSERT_NOT_NULL(b);
    ASSERT_TRUE(name_shapes(a, &named[0], shapes) && name_shapes(b, &named[1], shapes));
    for (size_t i = 0; i < initial; ++i) {
        ASSERT_NOT_NULL(append_sphere(a, (nmo_object_id_t)(7 + i)));
        ASSERT_NOT_NULL(append_sphere(b, (nmo_object_id_t)(7 + i)));
    }
    const nmo_engine_transfer_codec_t *codec = nmo_physics_ivp_transfer_codec();
    nmo_ivp_image_t *base = nmo_ivp_capture(a), *root = nmo_ivp_capture(b);
    ASSERT_NOT_NULL(base);
    ASSERT_NOT_NULL(root);
    if (replace) {
        ivp_body_h_t old = a->bodies[0]->handle;
        ASSERT_EQ(IVP_OK, ivp_world_destroy_body(a->world, old));
        ivp_world_clear_events(a->world);
        a->by_slot[old.slot] = UINT32_MAX;
        memset(a->bodies[0], 0, sizeof(*a->bodies[0]));
        --a->body_count;
        memmove(a->bodies, a->bodies + 1, a->body_count * sizeof(*a->bodies));
        a->bodies[a->body_count] = NULL;
        nmo_ivp_world_reindex(a, 0);
    }
    ivp_body_t *body = append_sphere(a, 23);
    ASSERT_NOT_NULL(body);
    uint32_t key = codec->constraint_key(a, body);
    ASSERT_TRUE(key != 0);
    ivp_body_h_t h = body->handle;
    nmo_ivp_image_t *child = nmo_ivp_checkpoint_ops.capture(a, base);
    ASSERT_NOT_NULL(child);
    size_t bytes = 0;
    ivp_world_snapshot_t *snapshot = nmo_ivp_image_share_dynamics(child);
    void *packet = codec->capture(a, base, child, 42, &bytes);
    ASSERT_EQ(snapshot != NULL, packet != NULL);
    if (snapshot) ivp_world_snapshot_release(snapshot);
    ASSERT_EQ(IVP_OK, ivp_world_step_psi(a->world));
    uint64_t expected = ivp_world_state_hash(a->world);
    nmo_ivp_image_destroy(child);
    nmo_ivp_image_destroy(base);
    drop_adapter(a);
    if (packet) {
        ++b->bodies[0]->handle.gen;
        ASSERT_FALSE(codec->apply(b, 42, packet));
        --b->bodies[0]->handle.gen;
        ASSERT_TRUE(nmo_ivp_checkpoint_ops.matches(b, root));
        for (int i = 0; i < 2; ++i) {
            ASSERT_TRUE(codec->apply(b, 42, packet));
            ivp_body_t *local = nmo_ivp_world_lookup(b, h);
            ASSERT_NOT_NULL(local);
            ASSERT_TRUE(local == codec->constraint_at(b, packet, key));
            ASSERT_TRUE(local->owner == b);
            ASSERT_EQ(23u, local->entity);
            ASSERT_TRUE(local == b->bodies[b->body_count - 1]);
            if (initial > 1) {
                ASSERT_EQ(8u, b->bodies[0]->entity);
                ASSERT_TRUE(b->bodies[0] == &b->body_slots[1]);
                ASSERT_TRUE(local == &b->body_slots[0]);
            }
            ASSERT_EQ(IVP_OK, ivp_world_step_psi(b->world));
            ASSERT_EQ(expected, ivp_world_state_hash(b->world));
            ASSERT_TRUE(nmo_ivp_restore(b, root));
            ASSERT_NULL(nmo_ivp_world_lookup(b, h));
            ASSERT_TRUE(nmo_ivp_checkpoint_ops.matches(b, root));
        }
        codec->release(packet);
    }
    nmo_ivp_image_destroy(root);
    drop_adapter(b);
}

TEST(ivp_world, append_bindings_after_publisher_exit)
{
    check_body_order(1, false, 0);
}

TEST(ivp_world, replace_body_generation_after_publisher_exit)
{
    check_body_order(1, true, 0);
}

TEST(ivp_world, retain_creation_order_when_reusing_a_compacted_proxy)
{
    check_body_order(3, true, 0);
}

TEST(ivp_world, append_body_with_more_named_shapes_than_body_slots)
{
    check_body_order(1, false, NMO_IVP_BODY_SLOTS + 2);
    check_body_order(3, true, NMO_IVP_SHAPE_LIMIT);
}

static bool prepare_joint_slots(nmo_physics_ivp_t *p)
{
    if (!bind_ball(p, 71)) return false;
    p->joints = nmo_alloc_zeroed_array(p->allocator, 2, sizeof(*p->joints), IVP_STORAGE_ALIGNMENT);
    if (!p->joints) return false;
    p->joint_slots = p->joint_capacity = 2;
    for (size_t i = 0; i < 2; ++i) {
        p->joints[i] = nmo_alloc_zeroed_array(p->allocator, 1, sizeof(ivp_joint_t), IVP_STORAGE_ALIGNMENT);
        if (!p->joints[i]) return false;
    }
    return true;
}

TEST(ivp_world, transfer_rebinds_permuted_joint_slots_after_sender_exit)
{
    nmo_physics_ivp_t *from = new_adapter(), *to = new_adapter();
    ASSERT_NOT_NULL(from);
    ASSERT_NOT_NULL(to);
    ASSERT_TRUE(prepare_joint_slots(from) && prepare_joint_slots(to));
    const nmo_engine_transfer_codec_t *codec = nmo_physics_ivp_transfer_codec();
    ASSERT_NOT_NULL(codec);
    nmo_ivp_image_t *base = nmo_ivp_capture(from), *root = nmo_ivp_capture(to);
    ASSERT_NOT_NULL(base);
    ASSERT_NOT_NULL(root);
    ivp_joint_t *first = from->joints[0];
    from->joints[0] = from->joints[1];
    from->joints[1] = first;
    nmo_engine_physics_constraint_t force = {.kind = NMO_ENGINE_PHYSICS_FORCE, .axis = {1, 0, 0}};
    ivp_joint_t *active = from->joints[0];
    ASSERT_TRUE(nmo_ivp_world_join(from, active, &force, from->bodies[0], NULL));
    active->kind = force.kind;
    active->alive = true;
    from->joint_count = 1;
    nmo_ivp_image_t *child = nmo_ivp_checkpoint_ops.capture(from, base);
    ASSERT_NOT_NULL(child);
    size_t bytes = 0;
    uint32_t key = codec->constraint_key(from, active);
    ASSERT_EQ(1u, key);
    ivp_world_snapshot_t *snapshot = nmo_ivp_image_share_dynamics(child);
    void *packet = codec->capture(from, base, child, 5, &bytes);
    ASSERT_EQ(snapshot != NULL, packet != NULL);
    if (snapshot) ivp_world_snapshot_release(snapshot);
    /* An extra, unregistered adapter mutation invalidates the whole projection. */
    from->bodies[0]->world_scale[0] = 2;
    nmo_ivp_image_t *changed = nmo_ivp_checkpoint_ops.capture(from, base);
    ASSERT_NOT_NULL(changed);
    ASSERT_NULL(codec->capture(from, base, changed, 5, &bytes));
    nmo_ivp_image_destroy(changed);
    nmo_ivp_image_destroy(child);
    nmo_ivp_image_destroy(base);
    drop_adapter(from);
    if (packet) {
        ivp_joint_t *local = to->joints[1];
        ASSERT_TRUE(codec->constraint_at(to, packet, key) == local);
        ASSERT_NULL(codec->constraint_at(to, packet, 2));
        ASSERT_FALSE(codec->apply(to, 6, packet));
        ASSERT_TRUE(nmo_ivp_checkpoint_ops.matches(to, root));
        for (int i = 0; i < 2; ++i) {
            ASSERT_TRUE(codec->apply(to, 5, packet));
            ASSERT_EQ(1u, to->joint_count);
            ASSERT_TRUE(to->joints[0] == local && local->alive);
            ASSERT_EQ(1u, ivp_world_joint_count(to->world));
            ASSERT_TRUE(nmo_ivp_restore(to, root));
            ASSERT_TRUE(nmo_ivp_checkpoint_ops.matches(to, root));
            ASSERT_TRUE(to->joints[1] == local && !local->alive);
        }
        codec->release(packet);
    }
    nmo_ivp_image_destroy(root);
    drop_adapter(to);
}
#endif

TEST_MAIN_BEGIN()
#ifdef NMO_COW_ENABLED
    REGISTER_TEST(ivp_world, append_bindings_after_publisher_exit);
    REGISTER_TEST(ivp_world, replace_body_generation_after_publisher_exit);
    REGISTER_TEST(ivp_world, retain_creation_order_when_reusing_a_compacted_proxy);
    REGISTER_TEST(ivp_world, append_body_with_more_named_shapes_than_body_slots);
    REGISTER_TEST(ivp_world, transfer_rebinds_permuted_joint_slots_after_sender_exit);
#endif
    REGISTER_TEST(ivp_world, restore_motion_into_peer_bindings_after_sender_exit);
    REGISTER_TEST(ivp_world, reject_stale_generation_after_binding_compaction);
    REGISTER_TEST(ivp_world, share_dynamics_without_adapter_pointers);
TEST_MAIN_END()
