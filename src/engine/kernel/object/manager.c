/**
 * @file manager.c
 * @brief The managers block packs add to an engine, and the hooks the core
 *        calls them through.
 */

#include "../../engine_internal.h"
#include "../../../core/allocator_util.h"

#include <stdlib.h>

/* NeMo2 XHashTable<CKBaseManager *, CKGUID>: d1 hashing, 16 initial buckets,
 * 3/4 load factor, and both insertion and rehash prepend to the bucket. */
static bool reserve_native_manager(nmo_engine_t *engine)
{
    size_t old_count = engine->manager_bucket_count;
    if (engine->native_manager_count < old_count * 3 / 4) return true;
    size_t count = old_count != 0 ? old_count * 2 : 16;
    size_t *buckets = engine->region_storage
        ? nmo_alloc_zeroed_array(engine->region_storage, count, sizeof(*buckets), 0)
        : calloc(count, sizeof(*buckets));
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
    eng_storage_free(engine->region_storage, engine->manager_buckets);
    engine->manager_buckets = buckets;
    engine->manager_bucket_count = count;
    return true;
}

static void rank_native_managers(nmo_engine_t *engine)
{
    size_t rank = 0;
    for (size_t i = 0; i < engine->manager_bucket_count; i++) {
        for (size_t entry = engine->manager_buckets[i]; entry != 0;) {
            eng_manager_t *item = &engine->managers.data[entry - 1u];
            item->tie_order = rank++;
            entry = item->bucket_next;
        }
    }
}

static void insert_native_manager(nmo_engine_t *engine, size_t index)
{
    eng_manager_t *manager = &engine->managers.data[index];
    size_t bucket = manager->desc->guid.d1 & (engine->manager_bucket_count - 1u);
    manager->bucket_next = engine->manager_buckets[bucket];
    engine->manager_buckets[bucket] = index + 1u;
    engine->native_manager_count++;
    rank_native_managers(engine);
}

static void remove_native_manager(nmo_engine_t *engine, size_t index)
{
    eng_manager_t *manager = &engine->managers.data[index];
    size_t bucket = manager->desc->guid.d1 & (engine->manager_bucket_count - 1u);
    size_t *link = &engine->manager_buckets[bucket];
    while (*link != index + 1u) link = &engine->managers.data[*link - 1u].bucket_next;
    *link = manager->bucket_next;
    manager->bucket_next = 0;
    manager->tie_order = SIZE_MAX;
    engine->native_manager_count--;
    rank_native_managers(engine);
}

static size_t manager_index(const nmo_engine_t *engine, const eng_manager_desc_t *desc)
{
    for (size_t i = 0; i < engine->managers.count; i++) {
        if (engine->managers.data[i].desc == desc) return i;
    }
    return SIZE_MAX;
}

static size_t active_guid(const nmo_engine_t *engine, nmo_guid_t guid)
{
    if (nmo_guid_is_null(guid) || engine->manager_bucket_count == 0) return SIZE_MAX;
    size_t bucket = guid.d1 & (engine->manager_bucket_count - 1u);
    for (size_t it = engine->manager_buckets[bucket]; it != 0;) {
        const eng_manager_t *manager = &engine->managers.data[it - 1u];
        if (nmo_guid_equals(manager->desc->guid, guid)) return it - 1u;
        it = manager->bucket_next;
    }
    return SIZE_MAX;
}

nmo_status_t eng_add_manager(nmo_engine_t *engine, const eng_manager_desc_t *desc, void **out_state)
{
    if (engine == NULL || desc == NULL) return NMO_ERR_INVALID_ARGUMENT;
    if (engine->ending) return NMO_ERR_INVALID_STATE;
    size_t existing = manager_index(engine, desc);
    if (existing != SIZE_MAX) {
        if (out_state != NULL) *out_state = engine->managers.data[existing].state;
        return engine->managers.data[existing].active ? NMO_OK : NMO_ERR_ALREADY_EXISTS;
    }
    bool native = !nmo_guid_is_null(desc->guid);
    bool active = active_guid(engine, desc->guid) == SIZE_MAX;
    nmo_allocator_t *allocator = engine->runtime_allocator;
    void *state = desc->state_size != 0 ? nmo_alloc_zeroed_array(allocator, 1, desc->state_size, 0) : NULL;
    if (desc->state_size != 0 && state == NULL) return NMO_ERR_NOMEM;
    if (!ENG_RUNTIME_RESERVE(engine, engine->managers, engine->managers.count + 1) ||
        (active && native && !reserve_native_manager(engine))) {
        nmo_free(allocator, state);
        return NMO_ERR_NOMEM;
    }
    size_t index = engine->managers.count++;
    engine->managers.data[index] = (eng_manager_t){.desc = desc, .state = state,
                                                  .tie_order = SIZE_MAX, .active = active,
                                                  .inactive_order = active ? 0 : ++engine->manager_inactive_sequence};
    if (active && native) insert_native_manager(engine, index);
    if (active && desc->init != NULL) desc->init(engine, state);
    if (out_state != NULL) *out_state = state;
    return active ? NMO_OK : NMO_ERR_ALREADY_EXISTS;
}

static nmo_status_t set_manager_active(nmo_engine_t *engine, size_t index, bool active)
{
    if (engine->managers.data[index].active == active) return NMO_OK;

    const eng_manager_desc_t *desc = engine->managers.data[index].desc;
    bool native = !nmo_guid_is_null(desc->guid);
    size_t old = active ? active_guid(engine, desc->guid) : index;
    if (active && native && old == SIZE_MAX && !reserve_native_manager(engine)) return NMO_ERR_NOMEM;
    engine->manager_changing = true;
    if (old != SIZE_MAX) {
        const eng_manager_t *manager = &engine->managers.data[old];
        if (manager->desc->end != NULL) manager->desc->end(engine, manager->state);
        engine->managers.data[old].active = false;
        engine->managers.data[old].inactive_order = ++engine->manager_inactive_sequence;
        if (native) remove_native_manager(engine, old);
    }
    if (active) {
        engine->managers.data[index].active = true;
        engine->managers.data[index].inactive_order = 0;
        if (native) insert_native_manager(engine, index);
        if (desc->init != NULL) desc->init(engine, engine->managers.data[index].state);
    }
    engine->manager_changing = false;
    return NMO_OK;
}

nmo_status_t eng_set_manager_active(nmo_engine_t *engine, const eng_manager_desc_t *desc, bool active)
{
    if (engine == NULL || desc == NULL) return NMO_ERR_INVALID_ARGUMENT;
    if (engine->ending || engine->manager_changing) return NMO_ERR_INVALID_STATE;
    size_t index = manager_index(engine, desc);
    return index != SIZE_MAX ? set_manager_active(engine, index, active) : NMO_ERR_NOT_FOUND;
}

void eng_restore_inactive_managers(nmo_engine_t *engine)
{
    /* ClearAll takes a snapshot of the inactive list and activates it in
       insertion order. Providers displaced during this pass stay inactive. */
    size_t limit = engine->manager_inactive_sequence;
    size_t previous = 0;
    while (previous < limit) {
        size_t index = SIZE_MAX, next = limit;
        for (size_t i = 0; i < engine->managers.count; i++) {
            size_t order = engine->managers.data[i].inactive_order;
            if (order > previous && order <= next) {
                index = i;
                next = order;
            }
        }
        if (index == SIZE_MAX) break;
        set_manager_active(engine, index, true);
        previous = next;
    }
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

const eng_manager_interface_t *eng_active_manager_interface(const nmo_engine_t *engine,
                                                           nmo_guid_t guid, void **out_state)
{
    if (out_state != NULL) *out_state = NULL;
    if (engine == NULL) return NULL;
    size_t index = active_guid(engine, guid);
    if (index == SIZE_MAX) return NULL;
    const eng_manager_t *manager = &engine->managers.data[index];
    const eng_manager_interface_t *service = manager->desc->service;
    if (service == NULL || !nmo_guid_equals(service->guid, guid)) return NULL;
    if (out_state != NULL) *out_state = manager->state;
    return service;
}

bool eng_font_coordinates(nmo_engine_t *engine, int32_t font, float out[256][6])
{
    for (size_t i = 0; i < engine->managers.count; i++) {
        const eng_manager_t *manager = &engine->managers.data[i];
        if (manager->active && manager->desc->font_coordinates != NULL) {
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
    case ENG_MANAGER_PRE_PROCESS: return desc->pre_process;
    case ENG_MANAGER_POST_PROCESS: return desc->post_process;
    case ENG_MANAGER_PRE_SAVE: return desc->pre_save;
    case ENG_MANAGER_SAVE_DATA: return desc->save_data;
    case ENG_MANAGER_POST_SAVE: return desc->post_save;
    case ENG_MANAGER_END: return desc->end;
    default: return NULL;
    }
}

void eng_managers_lifecycle(nmo_engine_t *engine, eng_manager_phase_t phase)
{
    eng_enter_callback_scope(engine);
    /* Keep this invocation's tie order even if a hook registers another manager. */
    size_t count = engine->managers.count;
    size_t ranks[32];
    size_t *order = count <= sizeof(ranks) / sizeof(*ranks) ? ranks : malloc(count * sizeof(*ranks));
    for (size_t i = 0; order != NULL && i < count; i++) {
        order[i] = engine->managers.data[i].active ? engine->managers.data[i].tie_order : SIZE_MAX - 1;
    }
    size_t previous = count;
    int previous_priority = 0;
    while (!engine->shutdown_requested || phase == ENG_MANAGER_END || phase == ENG_MANAGER_POST_SAVE) {
        size_t next = count;
        int next_priority = 0;
        eng_manager_hook_t hook = NULL;
        for (size_t i = 0; i < count; i++) {
            if (!engine->managers.data[i].active || (order != NULL && order[i] == SIZE_MAX - 1)) continue;
            const eng_manager_desc_t *desc = engine->managers.data[i].desc;
            eng_manager_hook_t candidate = lifecycle_hook(desc, phase);
            if (candidate == NULL) continue;
            int priority = phase != ENG_MANAGER_SAVE_DATA ? desc->lifecycle_priority[phase] : 0;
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
    eng_leave_callback_scope(engine);
}

void eng_managers_reset(nmo_engine_t *engine)
{
    eng_managers_lifecycle(engine, ENG_MANAGER_RESET);
}

void eng_managers_pre_process(nmo_engine_t *engine)
{
    eng_managers_lifecycle(engine, ENG_MANAGER_PRE_PROCESS);
}

void eng_managers_post_process(nmo_engine_t *engine)
{
    eng_managers_lifecycle(engine, ENG_MANAGER_POST_PROCESS);
}

void eng_managers_sequence_to_be_deleted(nmo_engine_t *engine, const nmo_object_id_t *ids, size_t count)
{
    if (count == 0) return;
    const size_t manager_count = engine->managers.count;
    for (size_t i = 0; i < manager_count; i++) {
        const eng_manager_t *manager = &engine->managers.data[i];
        if (manager->active && manager->desc->sequence_to_be_deleted != NULL) {
            manager->desc->sequence_to_be_deleted(engine, manager->state, ids, count);
        }
    }
}

void eng_managers_render(nmo_engine_t *engine, eng_render_stage_t stage, const eng_render_args_t *args)
{
    for (size_t i = 0; i < engine->managers.count; i++) {
        const eng_manager_t *manager = &engine->managers.data[i];
        if (manager->active && manager->desc->render != NULL) {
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
        nmo_free(engine->runtime_allocator, manager->state);
    }
    eng_storage_free(engine->region_storage, engine->managers.data);
    eng_storage_free(engine->region_storage, engine->manager_buckets);
    engine->managers.data = NULL;
    engine->managers.count = 0;
}

/* The engine hooks walk the managers by index: a hook may add a manager. */
#define EACH_ACTIVE_MANAGER(hook)                                                           \
    for (size_t i = 0; i < engine->managers.count; i++)                                     \
        if (engine->managers.data[i].active && engine->managers.data[i].desc->hook != NULL)

void eng_managers_forget_object(nmo_engine_t *engine, nmo_object_id_t id)
{
    EACH_ACTIVE_MANAGER(forget_object) {
        engine->managers.data[i].desc->forget_object(engine, engine->managers.data[i].state, id);
    }
}

void eng_managers_begin_frame(nmo_engine_t *engine)
{
    EACH_ACTIVE_MANAGER(begin_frame) {
        engine->managers.data[i].desc->begin_frame(engine, engine->managers.data[i].state);
    }
}

void eng_managers_after_pre_process(nmo_engine_t *engine)
{
    EACH_ACTIVE_MANAGER(after_pre_process) {
        engine->managers.data[i].desc->after_pre_process(engine, engine->managers.data[i].state);
    }
}

void eng_managers_after_post_process(nmo_engine_t *engine)
{
    EACH_ACTIVE_MANAGER(after_post_process) {
        engine->managers.data[i].desc->after_post_process(engine, engine->managers.data[i].state);
    }
}

nmo_status_t eng_managers_objects_loaded(nmo_engine_t *engine, const eng_range_t *range)
{
    EACH_ACTIVE_MANAGER(objects_loaded) {
        nmo_status_t status =
            engine->managers.data[i].desc->objects_loaded(engine, engine->managers.data[i].state, range);
        if (status != NMO_OK) return status;
    }
    return NMO_OK;
}

nmo_status_t eng_managers_copy_values(nmo_engine_t *engine, nmo_object_id_t original,
                                      nmo_object_id_t copy)
{
    EACH_ACTIVE_MANAGER(copy_values) {
        nmo_status_t status = engine->managers.data[i].desc->copy_values(
            engine, engine->managers.data[i].state, original, copy);
        if (status != NMO_OK) return status;
    }
    return NMO_OK;
}

void eng_managers_copy_state(nmo_engine_t *engine, nmo_object_id_t original, nmo_object_id_t copy,
                             const eng_copy_t *set)
{
    EACH_ACTIVE_MANAGER(copy_state) {
        engine->managers.data[i].desc->copy_state(engine, engine->managers.data[i].state, original,
                                                  copy, set);
    }
}

void eng_managers_post_copy(nmo_engine_t *engine, const eng_copy_t *set)
{
    EACH_ACTIVE_MANAGER(post_copy) {
        engine->managers.data[i].desc->post_copy(engine, engine->managers.data[i].state, set);
    }
}

void eng_managers_end_frame(nmo_engine_t *engine)
{
    EACH_ACTIVE_MANAGER(end_frame) {
        engine->managers.data[i].desc->end_frame(engine, engine->managers.data[i].state);
    }
}

void eng_managers_reset_level(nmo_engine_t *engine)
{
    EACH_ACTIVE_MANAGER(reset_level) {
        engine->managers.data[i].desc->reset_level(engine, engine->managers.data[i].state);
    }
}

void eng_managers_apply_scene_environment(nmo_engine_t *engine, const eng_scene_t *scene)
{
    EACH_ACTIVE_MANAGER(apply_scene_environment) {
        engine->managers.data[i].desc->apply_scene_environment(engine, engine->managers.data[i].state, scene);
    }
}

void eng_managers_diagnose(const nmo_engine_t *engine, nmo_engine_diagnostic_summary_t *out)
{
    EACH_ACTIVE_MANAGER(diagnose) {
        engine->managers.data[i].desc->diagnose(engine, engine->managers.data[i].state, out);
    }
}
