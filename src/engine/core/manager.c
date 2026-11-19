/**
 * @file manager.c
 * @brief The managers block packs add to an engine, and the hooks the core
 *        calls them through.
 */

#include "../engine_internal.h"

#include <stdlib.h>

/* NeMo2 XHashTable<CKBaseManager *, CKGUID>: d1 hashing, 16 initial buckets,
 * 3/4 load factor, and both insertion and rehash prepend to the bucket. */
static bool reserve_native_manager(nmo_engine_t *engine)
{
    size_t old_count = engine->manager_bucket_count;
    if (engine->native_manager_count < old_count * 3 / 4) return true;
    size_t count = old_count != 0 ? old_count * 2 : 16;
    size_t *buckets = calloc(count, sizeof(*buckets));
    if (buckets == NULL) return false;
    for (size_t i = 0; i < old_count; i++) {
        size_t entry = engine->manager_buckets[i];
        while (entry != 0) {
            eng_manager_t *manager = &engine->managers.data[entry - 1u];
            size_t next = manager->bucket_next;
            size_t bucket = manager->desc->guid.d1 & (count - 1u);
            manager->bucket_next = buckets[bucket];
            buckets[bucket] = entry;
            entry = next;
        }
    }
    free(engine->manager_buckets);
    engine->manager_buckets = buckets;
    engine->manager_bucket_count = count;
    return true;
}

static void insert_native_manager(nmo_engine_t *engine, eng_manager_t *manager)
{
    size_t bucket = manager->desc->guid.d1 & (engine->manager_bucket_count - 1u);
    manager->bucket_next = engine->manager_buckets[bucket];
    engine->manager_buckets[bucket] = engine->managers.count;
    engine->native_manager_count++;
    size_t rank = 0;
    for (size_t i = 0; i < engine->manager_bucket_count; i++) {
        for (size_t entry = engine->manager_buckets[i]; entry != 0;) {
            eng_manager_t *item = &engine->managers.data[entry - 1u];
            item->tie_order = rank++;
            entry = item->bucket_next;
        }
    }
}

nmo_status_t eng_add_manager(nmo_engine_t *engine, const eng_manager_desc_t *desc, void **out_state)
{
    if (engine == NULL || desc == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (engine->ending) return NMO_ERR_INVALID_STATE;
    void *state = eng_manager_state(engine, desc);
    if (state == NULL) {
        bool native = !nmo_guid_is_null(desc->guid);
        for (size_t i = 0; i < engine->managers.count; i++) {
            if (engine->managers.data[i].desc == desc) {
                if (out_state != NULL) {
                    *out_state = NULL;
                }
                return NMO_OK; /* added before, without state */
            }
            if (native && nmo_guid_equals(engine->managers.data[i].desc->guid, desc->guid)) {
                return NMO_ERR_ALREADY_EXISTS;
            }
        }
        if (desc->state_size > 0) {
            state = calloc(1, desc->state_size);
            if (state == NULL) {
                return NMO_ERR_NOMEM;
            }
        }
        if (!eng_vec_reserve((void **)&engine->managers.data, &engine->managers.capacity,
                             engine->managers.count + 1, sizeof(*engine->managers.data)) ||
            (native && !reserve_native_manager(engine))) {
            free(state);
            return NMO_ERR_NOMEM;
        }
        eng_manager_t *manager = NULL;
        if (!ENG_VEC_PUSH(engine->managers, manager)) {
            free(state);
            return NMO_ERR_NOMEM;
        }
        manager->desc = desc;
        manager->state = state;
        manager->tie_order = SIZE_MAX;
        if (native) insert_native_manager(engine, manager);
        if (desc->init != NULL) desc->init(engine, state);
    }
    if (out_state != NULL) {
        *out_state = state;
    }
    return NMO_OK;
}

void *eng_manager_state(const nmo_engine_t *engine, const eng_manager_desc_t *desc)
{
    for (size_t i = 0; engine != NULL && i < engine->managers.count; i++) {
        if (engine->managers.data[i].desc == desc) {
            return engine->managers.data[i].state;
        }
    }
    return NULL;
}

bool eng_font_coordinates(nmo_engine_t *engine, int32_t font, float out[256][6])
{
    for (size_t i = 0; i < engine->managers.count; i++) {
        const eng_manager_t *manager = &engine->managers.data[i];
        if (manager->desc->font_coordinates != NULL) {
            return manager->desc->font_coordinates(engine, manager->state, font, out);
        }
    }
    return false;
}

static eng_manager_hook_t lifecycle_hook(const eng_manager_desc_t *desc, eng_manager_phase_t phase)
{
    switch (phase) {
    case ENG_MANAGER_RESET: return desc->reset;
    case ENG_MANAGER_POST_RESET: return desc->post_reset;
    case ENG_MANAGER_PAUSE: return desc->pause;
    case ENG_MANAGER_PLAY: return desc->play;
    case ENG_MANAGER_PRE_LAUNCH_SCENE: return desc->pre_launch_scene;
    case ENG_MANAGER_POST_LAUNCH_SCENE: return desc->post_launch_scene;
    case ENG_MANAGER_END: return desc->end;
    default: return NULL;
    }
}

void eng_managers_lifecycle(nmo_engine_t *engine, eng_manager_phase_t phase)
{
    /* Keep this invocation's tie order even if a hook registers another manager. */
    size_t count = engine->managers.count;
    size_t ranks[32];
    size_t *order = count <= sizeof(ranks) / sizeof(*ranks) ? ranks : malloc(count * sizeof(*ranks));
    for (size_t i = 0; order != NULL && i < count; i++) order[i] = engine->managers.data[i].tie_order;
    size_t previous = count;
    int previous_priority = 0;
    for (;;) {
        size_t next = count;
        int next_priority = 0;
        eng_manager_hook_t hook = NULL;
        for (size_t i = 0; i < count; i++) {
            const eng_manager_desc_t *desc = engine->managers.data[i].desc;
            eng_manager_hook_t candidate = lifecycle_hook(desc, phase);
            if (candidate == NULL) continue;
            int priority = desc->lifecycle_priority[phase];
            size_t rank = order != NULL ? order[i] : i;
            size_t previous_rank = order != NULL && previous != count ? order[previous] : previous;
            if (previous != count && (priority > previous_priority ||
                (priority == previous_priority && (rank < previous_rank ||
                 (rank == previous_rank && i <= previous))))) {
                continue;
            }
            if (next == count || priority > next_priority ||
                (priority == next_priority && order != NULL && rank < order[next])) {
                next = i;
                next_priority = priority;
                hook = candidate;
            }
        }
        if (next == count) break;
        previous = next;
        previous_priority = next_priority;
        hook(engine, engine->managers.data[next].state);
    }
    if (order != ranks) free(order);
}

void eng_managers_reset(nmo_engine_t *engine)
{
    eng_managers_lifecycle(engine, ENG_MANAGER_RESET);
}

void eng_managers_pre_process(nmo_engine_t *engine)
{
    for (size_t i = 0; i < engine->managers.count; i++) {
        const eng_manager_t *manager = &engine->managers.data[i];
        if (manager->desc->pre_process != NULL) {
            manager->desc->pre_process(engine, manager->state);
        }
    }
}

void eng_managers_post_process(nmo_engine_t *engine)
{
    for (size_t i = 0; i < engine->managers.count; i++) {
        const eng_manager_t *manager = &engine->managers.data[i];
        if (manager->desc->post_process != NULL) {
            manager->desc->post_process(engine, manager->state);
        }
    }
}

void eng_managers_render(nmo_engine_t *engine, eng_render_stage_t stage, const eng_render_args_t *args)
{
    for (size_t i = 0; i < engine->managers.count; i++) {
        const eng_manager_t *manager = &engine->managers.data[i];
        if (manager->desc->render != NULL) {
            manager->desc->render(engine, manager->state, stage, args);
        }
    }
}

void eng_free_managers(nmo_engine_t *engine)
{
    for (size_t i = engine->managers.count; i-- > 0;) {
        const eng_manager_t *manager = &engine->managers.data[i];
        if (manager->desc->destroy != NULL) {
            manager->desc->destroy(engine, manager->state);
        }
        free(manager->state);
    }
    free(engine->managers.data);
    free(engine->manager_buckets);
    engine->managers.data = NULL;
    engine->managers.count = 0;
}
