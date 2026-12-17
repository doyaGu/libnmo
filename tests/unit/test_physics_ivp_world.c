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

TEST_MAIN_BEGIN()
    REGISTER_TEST(ivp_world, reject_stale_generation_after_binding_compaction);
    REGISTER_TEST(ivp_world, share_dynamics_without_adapter_pointers);
TEST_MAIN_END()
