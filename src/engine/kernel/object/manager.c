/**
 * @file manager.c
 * @brief The managers block packs add to an engine, and the hooks the core
 *        calls them through.
 */

#include "../../engine_internal.h"
#include "core/nmo_allocator_util.h"

#include <stddef.h>
#include <stdlib.h>

/* NeMo2 XHashTable<CKBaseManager *, CKGUID>: d1 hashing, 16 initial buckets,
 * 3/4 load factor, and both insertion and rehash prepend to the bucket. */
static bool reserve_native_manager(nmo_engine_t *engine)
{
    size_t old_count = engine->manager_bucket_count;
    if (engine->native_manager_count < old_count * 3 / 4) return true;
    size_t count = old_count != 0 ? old_count * 2 : 16;
    size_t *buckets = nmo_alloc_zeroed_array(engine->world_allocator, count, sizeof(*buckets), 0);
    if (buckets == NULL) return false;
    for (size_t i = 0; i < old_count; i++) {
        size_t entry = engine->manager_buckets[i];
        while (entry != 0) {
            eng_manager_t *manager = &NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[entry - 1u];
            size_t next = manager->bucket_next;
            size_t bucket = manager->desc->guid.d1 & (count - 1u);
            manager->bucket_next = buckets[bucket];
            buckets[bucket] = entry;
            entry = next;
        }
    }
    eng_storage_free(engine->world_allocator, engine->manager_buckets);
    engine->manager_buckets = buckets;
    engine->manager_bucket_count = count;
    return true;
}

static void rank_native_managers(nmo_engine_t *engine)
{
    size_t rank = 0;
    for (size_t i = 0; i < engine->manager_bucket_count; i++) {
        for (size_t entry = engine->manager_buckets[i]; entry != 0;) {
            eng_manager_t *item = &NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[entry - 1u];
            item->tie_order = rank++;
            entry = item->bucket_next;
        }
    }
}

static void insert_native_manager(nmo_engine_t *engine, size_t index)
{
    eng_manager_t *manager = &NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[index];
    size_t bucket = manager->desc->guid.d1 & (engine->manager_bucket_count - 1u);
    manager->bucket_next = engine->manager_buckets[bucket];
    engine->manager_buckets[bucket] = index + 1u;
    engine->native_manager_count++;
    rank_native_managers(engine);
}

static void remove_native_manager(nmo_engine_t *engine, size_t index)
{
    eng_manager_t *manager = &NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[index];
    size_t bucket = manager->desc->guid.d1 & (engine->manager_bucket_count - 1u);
    size_t *link = &engine->manager_buckets[bucket];
    while (*link != index + 1u) link = &NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[*link - 1u].bucket_next;
    *link = manager->bucket_next;
    manager->bucket_next = 0;
    manager->tie_order = SIZE_MAX;
    engine->native_manager_count--;
    rank_native_managers(engine);
}

static size_t manager_index(const nmo_engine_t *engine, const eng_manager_desc_t *desc)
{
    for (size_t i = 0; i < engine->managers.count; i++) {
        if (NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[i].desc == desc) return i;
    }
    return SIZE_MAX;
}

/* Immutable callback code plus a world-relative displacement. The index is
 * retained because an earlier callback can deactivate a later manager. */
typedef struct eng_frame_call {
    eng_manager_hook_t invoke;
    uintptr_t displacement;
    uint32_t index;
} eng_frame_call_t;

static eng_frame_call_t frame_call(nmo_engine_t *engine, uint32_t index, eng_manager_hook_t hook)
{
    const eng_manager_t *m = &NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[index];
    const void *state = eng_manager_resolve(engine, m->state);
    return (eng_frame_call_t){hook, state ? (uintptr_t)state - (uintptr_t)engine : 0, index};
}

enum { LOCAL_FRAME_CALLS = 64 };

/* Reserve once before input, audio and frame statistics change. Take the
   actual snapshots at each phase so earlier hooks can still register work. */
nmo_status_t eng_prepare_frame_calls(nmo_engine_t *engine, nmo_array_t *scratch)
{
    const nmo_array_t *stages[] = {
        &engine->stage_begin_frame, &engine->ck_pre_process_order, &engine->stage_after_pre,
        &engine->ck_post_process_order, &engine->stage_after_post, &engine->stage_end_frame,
    };
    size_t largest = 0;
    for (size_t i = 0; i < sizeof(stages) / sizeof(*stages); i++) {
        if (stages[i]->count > largest) largest = stages[i]->count;
    }
    if (largest <= LOCAL_FRAME_CALLS) return NMO_OK;
    return nmo_array_init(scratch, sizeof(eng_frame_call_t), largest, engine->host_allocator);
}

/* Snapshot the order across callbacks. Never hold an array borrow across
 * registration, which may grow both the schedule and the manager table. */
static nmo_status_t dispatch_frame(nmo_engine_t *engine, const nmo_array_t *schedule)
{
    if (engine->shutdown_requested) return NMO_ERR_INVALID_STATE;
    size_t count = schedule->count;
    if (!count) return NMO_OK;
    eng_frame_call_t local[LOCAL_FRAME_CALLS];
    nmo_array_t temporary = {0};
    nmo_array_t *scratch = NULL;
    if (count > LOCAL_FRAME_CALLS) {
        scratch = engine->frame_calls && !engine->frame_calls->count ? engine->frame_calls : &temporary;
        if (!NMO_ARRAY_RESERVE(eng_frame_call_t, scratch, count, engine->host_allocator)) return NMO_ERR_NOMEM;
        scratch->count = count;
    }
    memcpy(scratch ? scratch->data : local, schedule->data, count * sizeof(*local));
    for (size_t i = 0; i < count; ++i) {
        if (engine->shutdown_requested) break;
        const eng_frame_call_t call = scratch ? NMO_ARRAY_DATA(eng_frame_call_t, scratch)[i] : local[i];
        uint32_t idx = call.index;
        if (idx >= engine->managers.count ||
            !NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[idx].active) continue;
        uintptr_t offset = call.displacement;
        call.invoke(engine, offset ? (void *)((uintptr_t)engine + offset) : NULL);
    }
    if (scratch) scratch->count = 0;
    if (scratch == &temporary) nmo_array_dispose(&temporary);
    return engine->shutdown_requested ? NMO_ERR_INVALID_STATE : NMO_OK;
}

static bool reserve_manager_schedules(nmo_engine_t *engine, const eng_manager_desc_t *desc)
{
    /* Registration can grow a later phase. Fail registration itself if its
       snapshot would no longer fit, preserving the in-flight call order. */
    if (engine->frame_calls && engine->managers.count >= LOCAL_FRAME_CALLS &&
        !NMO_ARRAY_RESERVE(eng_frame_call_t, engine->frame_calls, engine->managers.count + 1,
                           engine->host_allocator)) return false;
    const eng_engine_hooks_t *hooks = desc->engine_hooks;
    size_t hooks_cap = hooks != NULL ? 1u : 0u;
    size_t begin_cap = hooks != NULL && hooks->begin_frame != NULL ? 1u : 0u;
    size_t after_pre_cap = hooks != NULL && hooks->after_pre_process != NULL ? 1u : 0u;
    size_t after_post_cap = hooks != NULL && hooks->after_post_process != NULL ? 1u : 0u;
    size_t end_cap = hooks != NULL && hooks->end_frame != NULL ? 1u : 0u;
    size_t ck_pre_cap = desc->pre_process != NULL ? 1u : 0u;
    size_t ck_post_cap = desc->post_process != NULL ? 1u : 0u;

    for (size_t i = 0; i < engine->managers.count; i++) {
        const eng_manager_desc_t *d = NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[i].desc;
        if (d->engine_hooks != NULL) {
            hooks_cap++;
            if (d->engine_hooks->begin_frame != NULL) begin_cap++;
            if (d->engine_hooks->after_pre_process != NULL) after_pre_cap++;
            if (d->engine_hooks->after_post_process != NULL) after_post_cap++;
            if (d->engine_hooks->end_frame != NULL) end_cap++;
        }
        if (d->pre_process != NULL) ck_pre_cap++;
        if (d->post_process != NULL) ck_post_cap++;
    }

    if ((hooks_cap && !NMO_ARRAY_RESERVE(uint32_t, &engine->engine_hook_order, hooks_cap, engine->world_allocator)) ||
        (begin_cap && !NMO_ARRAY_RESERVE(eng_frame_call_t, &engine->stage_begin_frame, begin_cap, engine->world_allocator)) ||
        (after_pre_cap && !NMO_ARRAY_RESERVE(eng_frame_call_t, &engine->stage_after_pre, after_pre_cap, engine->world_allocator)) ||
        (after_post_cap && !NMO_ARRAY_RESERVE(eng_frame_call_t, &engine->stage_after_post, after_post_cap, engine->world_allocator)) ||
        (end_cap && !NMO_ARRAY_RESERVE(eng_frame_call_t, &engine->stage_end_frame, end_cap, engine->world_allocator)) ||
        (ck_pre_cap && !NMO_ARRAY_RESERVE(eng_frame_call_t, &engine->ck_pre_process_order, ck_pre_cap, engine->world_allocator)) ||
        (ck_post_cap && !NMO_ARRAY_RESERVE(eng_frame_call_t, &engine->ck_post_process_order, ck_post_cap, engine->world_allocator))) {
        return false;
    }
    return true;
}

static int engine_hook_stage_order(const eng_manager_desc_t *desc)
{
    int order = desc->engine_hooks->order;
    return order != 0 ? order : ENG_STAGE_DEFAULT;
}

static bool ck_phase_before(const nmo_engine_t *engine, eng_manager_phase_t phase,
                            uint32_t lhs_idx, uint32_t rhs_idx)
{
    const eng_manager_t *lhs = &NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[lhs_idx];
    const eng_manager_t *rhs = &NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[rhs_idx];
    int lhs_pri = lhs->desc->lifecycle_priority[phase];
    int rhs_pri = rhs->desc->lifecycle_priority[phase];
    if (lhs_pri != rhs_pri) return lhs_pri > rhs_pri;
    if (lhs->tie_order != rhs->tie_order) return lhs->tie_order < rhs->tie_order;
    return lhs_idx < rhs_idx;
}

static void insert_ck_phase_index(nmo_engine_t *engine, eng_manager_phase_t phase,
                                  eng_frame_call_t *out, size_t *count, uint32_t idx)
{
    size_t pos = *count;
    while (pos > 0 && ck_phase_before(engine, phase, idx, out[pos - 1u].index)) {
        out[pos] = out[pos - 1u];
        pos--;
    }
    const eng_manager_desc_t *desc = NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[idx].desc;
    out[pos] = frame_call(engine, idx, phase == ENG_MANAGER_PRE_PROCESS
                                        ? desc->pre_process : desc->post_process);
    (*count)++;
}

static void rebuild_manager_schedules(nmo_engine_t *engine)
{
    engine->engine_hook_order.count = 0;
    engine->stage_begin_frame.count = 0;
    engine->stage_after_pre.count = 0;
    engine->stage_after_post.count = 0;
    engine->stage_end_frame.count = 0;
    engine->ck_pre_process_order.count = 0;
    engine->ck_post_process_order.count = 0;

    for (size_t i = 0; i < engine->managers.count; i++) {
        const eng_manager_t *manager = &NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[i];
        if (!manager->active) continue;
        const eng_manager_desc_t *desc = manager->desc;
        uint32_t idx = (uint32_t)i;

        if (desc->engine_hooks != NULL) {
            int order = engine_hook_stage_order(desc);
            size_t pos = engine->engine_hook_order.count;
            while (pos > 0) {
                uint32_t prev_idx = NMO_ARRAY_DATA(uint32_t, &engine->engine_hook_order)[pos - 1u];
                int prev_order = engine_hook_stage_order(NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[prev_idx].desc);
                if (prev_order < order || (prev_order == order && prev_idx < idx)) break;
                NMO_ARRAY_DATA(uint32_t, &engine->engine_hook_order)[pos] = prev_idx;
                pos--;
            }
            NMO_ARRAY_DATA(uint32_t, &engine->engine_hook_order)[pos] = idx;
            engine->engine_hook_order.count++;
        }

        if (desc->pre_process != NULL) {
            insert_ck_phase_index(engine, ENG_MANAGER_PRE_PROCESS,
                                  engine->ck_pre_process_order.data,
                                  &engine->ck_pre_process_order.count, idx);
        }
        if (desc->post_process != NULL) {
            insert_ck_phase_index(engine, ENG_MANAGER_POST_PROCESS,
                                  engine->ck_post_process_order.data,
                                  &engine->ck_post_process_order.count, idx);
        }
    }

    for (size_t i = 0; i < engine->engine_hook_order.count; i++) {
        uint32_t idx = NMO_ARRAY_DATA(uint32_t, &engine->engine_hook_order)[i];
        const eng_engine_hooks_t *hooks = NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[idx].desc->engine_hooks;
        if (hooks->begin_frame != NULL) {
            NMO_ARRAY_DATA(eng_frame_call_t, &engine->stage_begin_frame)[engine->stage_begin_frame.count++] =
                frame_call(engine, idx, hooks->begin_frame);
        }
        if (hooks->after_pre_process != NULL) {
            NMO_ARRAY_DATA(eng_frame_call_t, &engine->stage_after_pre)[engine->stage_after_pre.count++] =
                frame_call(engine, idx, hooks->after_pre_process);
        }
        if (hooks->after_post_process != NULL) {
            NMO_ARRAY_DATA(eng_frame_call_t, &engine->stage_after_post)[engine->stage_after_post.count++] =
                frame_call(engine, idx, hooks->after_post_process);
        }
        if (hooks->end_frame != NULL) {
            NMO_ARRAY_DATA(eng_frame_call_t, &engine->stage_end_frame)[engine->stage_end_frame.count++] =
                frame_call(engine, idx, hooks->end_frame);
        }
    }
}

static size_t active_guid(const nmo_engine_t *engine, nmo_guid_t guid)
{
    if (nmo_guid_is_null(guid) || engine->manager_bucket_count == 0) return SIZE_MAX;
    size_t bucket = guid.d1 & (engine->manager_bucket_count - 1u);
    for (size_t it = engine->manager_buckets[bucket]; it != 0;) {
        const eng_manager_t *manager = &NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[it - 1u];
        if (nmo_guid_equals(manager->desc->guid, guid)) return it - 1u;
        it = manager->bucket_next;
    }
    return SIZE_MAX;
}

static size_t sdk_manager_index(const nmo_engine_t *engine, const nmo_engine_manager_desc_t *desc)
{
    for (size_t i = 0; i < engine->managers.count; i++) {
        if (NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[i].sdk_desc == desc) return i;
    }
    return SIZE_MAX;
}

static inline void *hook_state(const nmo_engine_t *engine, const eng_manager_t *m)
{
    if (m->slot) return eng_manager_slot_state(engine, m->slot);
    return eng_manager_resolve(engine, m->state);
}

static void *manager_state_at(const nmo_engine_t *engine, size_t index)
{
    const eng_manager_t *managers = NMO_ARRAY_DATA(eng_manager_t, &engine->managers);
    return hook_state(engine, &managers[index]);
}

static bool bind_manager_state(nmo_engine_t *engine, void *state, eng_manager_state_h *out)
{
    if (!state) return true;
#ifdef NMO_HAS_CHECKPOINTS
    uintptr_t offset = (uintptr_t)state - (uintptr_t)engine;
    if (engine->runtime_region && offset && offset < ENG_MANAGER_INDIRECT) {
        out->value = (uint32_t)offset;
        return true;
    }
#endif
    nmo_array_t *table = &engine->manager_states.indirect;
    if (table->count >= ENG_MANAGER_INDIRECT ||
        !NMO_ARRAY_RESERVE(void *, table, table->count + 1, engine->world_allocator)) return false;
    out->value = ENG_MANAGER_INDIRECT | (uint32_t)table->count;
    NMO_ARRAY_DATA(void *, table)[table->count++] = state;
    return true;
}

/* Dispatch borrows the live order until a callback changes it. A failed
 * snapshot rejects the mutation, never a notification (including End). */
typedef struct eng_lifecycle_order {
    size_t count;
    size_t *ranks;
    struct eng_lifecycle_order *outer;
} eng_lifecycle_order_t;

static bool preserve_lifecycle_order(nmo_engine_t *engine)
{
    for (eng_lifecycle_order_t *order = engine->lifecycle_order; order; order = order->outer) {
        if (order->ranks) continue;
        order->ranks = nmo_alloc(engine->host_allocator, order->count * sizeof(size_t), _Alignof(size_t));
        if (!order->ranks) return false;
        const eng_manager_t *managers = engine->managers.data;
        for (size_t i = 0; i < order->count; ++i) {
            order->ranks[i] = managers[i].active ? managers[i].tie_order : SIZE_MAX - 1;
        }
    }
    return true;
}

static nmo_status_t add_manager_entry(nmo_engine_t *engine, const eng_manager_desc_t *desc,
                                      const nmo_engine_manager_desc_t *sdk_desc,
                                      eng_manager_desc_t *sdk_adapter_desc,
                                      eng_engine_hooks_t *sdk_adapter_hooks,
                                      void **out_state, uint32_t *out_slot)
{
    if (out_slot != NULL) *out_slot = ENG_MANAGER_SLOT_NONE;
    if (engine == NULL || desc == NULL) return NMO_ERR_INVALID_ARGUMENT;
    if (engine->ending) return NMO_ERR_INVALID_STATE;
    size_t existing = sdk_desc != NULL ? sdk_manager_index(engine, sdk_desc) : manager_index(engine, desc);
    if (existing != SIZE_MAX) {
        if (out_state != NULL) *out_state = manager_state_at(engine, existing);
        if (out_slot != NULL) *out_slot = NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[existing].slot;
        return NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[existing].active ? NMO_OK : NMO_ERR_ALREADY_EXISTS;
    }
    uint32_t slot = ENG_MANAGER_SLOT_NONE;
    if (desc->slot != ENG_MANAGER_SLOT_NONE &&
        (uint32_t)desc->slot < ENG_MANAGER_BUILTIN_SLOT_COUNT &&
        engine->manager_slot_descs[desc->slot] == NULL) {
        slot = (uint32_t)desc->slot;
    } else {
        if (engine->next_dynamic_slot < ENG_MANAGER_BUILTIN_SLOT_COUNT) {
            engine->next_dynamic_slot = ENG_MANAGER_BUILTIN_SLOT_COUNT;
        }
        if (engine->next_dynamic_slot < ENG_MANAGER_MAX_SLOTS) {
            slot = engine->next_dynamic_slot;
        } else if (out_slot != NULL) {
            return NMO_ERR_LIMIT_EXCEEDED;
        }
    }
    bool native = !nmo_guid_is_null(desc->guid);
    bool active = active_guid(engine, desc->guid) == SIZE_MAX;
    nmo_allocator_t *allocator = engine->world_allocator;
    void *state = desc->state_size != 0
        ? nmo_alloc_zeroed_array(allocator, 1, desc->state_size, NMO_MAX_ALIGN)
        : NULL;
    if (desc->state_size != 0 && state == NULL) return NMO_ERR_NOMEM;
    eng_manager_state_h handle = {0};
    if (!NMO_ARRAY_RESERVE(eng_manager_t, &engine->managers, engine->managers.count + 1, engine->world_allocator) ||
        !reserve_manager_schedules(engine, desc) ||
        (active && native && (!preserve_lifecycle_order(engine) || !reserve_native_manager(engine))) ||
        !bind_manager_state(engine, state, &handle)) {
        nmo_free(allocator, state);
        return NMO_ERR_NOMEM;
    }
    size_t index = engine->managers.count++;
    NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[index] = (eng_manager_t){
        .desc = desc,
        .sdk_desc = sdk_desc,
        .sdk_adapter_desc = sdk_adapter_desc,
        .sdk_adapter_hooks = sdk_adapter_hooks,
        .state = handle,
        .tie_order = SIZE_MAX,
        .slot = slot,
        .active = active,
        .inactive_order = active ? 0 : ++engine->manager_inactive_sequence};
    if (slot != ENG_MANAGER_SLOT_NONE) {
        if (slot >= ENG_MANAGER_BUILTIN_SLOT_COUNT) engine->next_dynamic_slot = slot + 1u;
        engine->manager_states.offsets[slot] = state ? (uintptr_t)state - (uintptr_t)engine : 0;
        engine->manager_slot_descs[slot] = desc;
    }
    if (active && native) insert_native_manager(engine, index);
    rebuild_manager_schedules(engine);
    if (active && desc->init != NULL) {
        eng_enter_callback_scope(engine);
        desc->init(engine, state);
        eng_leave_callback_scope(engine);
    }
    if (out_state != NULL) *out_state = state;
    if (out_slot != NULL) *out_slot = slot;
    return active ? NMO_OK : NMO_ERR_ALREADY_EXISTS;
}

nmo_status_t eng_add_manager_ex(nmo_engine_t *engine, const eng_manager_desc_t *desc,
                                void **out_state, uint32_t *out_slot)
{
    return add_manager_entry(engine, desc, NULL, NULL, NULL, out_state, out_slot);
}

nmo_status_t nmo_engine_register_manager(nmo_engine_t *engine,
                                         const nmo_engine_manager_desc_t *desc,
                                         uint32_t *out_slot,
                                         void **out_state)
{
    if (out_slot != NULL) *out_slot = ENG_MANAGER_SLOT_NONE;
    if (out_state != NULL) *out_state = NULL;
    if (engine == NULL || desc == NULL) return NMO_ERR_INVALID_ARGUMENT;
    if (engine->ending) return NMO_ERR_INVALID_STATE;
    size_t existing = sdk_manager_index(engine, desc);
    if (existing != SIZE_MAX) {
        if (out_state != NULL) *out_state = manager_state_at(engine, existing);
        if (out_slot != NULL) *out_slot = NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[existing].slot;
        return NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[existing].active ? NMO_OK : NMO_ERR_ALREADY_EXISTS;
    }

    nmo_allocator_t *allocator = engine->world_allocator;
    eng_engine_hooks_t *hooks = NULL;
    bool has_hooks = desc->stage_order != 0 || desc->forget_object != NULL ||
                     desc->begin_frame != NULL || desc->after_pre_process != NULL ||
                     desc->after_post_process != NULL || desc->end_frame != NULL;
    if (has_hooks) {
        hooks = nmo_alloc_zeroed_array(allocator, 1, sizeof(*hooks), _Alignof(eng_engine_hooks_t));
        if (hooks == NULL) return NMO_ERR_NOMEM;
        hooks->order = desc->stage_order;
        hooks->forget_object = desc->forget_object;
        hooks->begin_frame = desc->begin_frame;
        hooks->after_pre_process = desc->after_pre_process;
        hooks->after_post_process = desc->after_post_process;
        hooks->end_frame = desc->end_frame;
    }

    eng_manager_desc_t *adapter = nmo_alloc_zeroed_array(allocator, 1, sizeof(*adapter),
                                                         _Alignof(eng_manager_desc_t));
    if (adapter == NULL) {
        nmo_free(allocator, hooks);
        return NMO_ERR_NOMEM;
    }
    adapter->name = desc->name;
    adapter->guid = desc->guid;
    adapter->state_size = desc->state_size;
#ifdef NMO_COW_ENABLED
    if (desc->transfer_value) adapter->transfer_fields[0].size = desc->state_size;
#endif
    adapter->slot = ENG_MANAGER_SLOT_NONE;
    adapter->init = desc->init;
    adapter->end = desc->end;
    adapter->destroy = desc->destroy;
    adapter->pre_process = desc->pre_process;
    adapter->post_process = desc->post_process;
    adapter->render = desc->render;
    adapter->reset = desc->reset;
    adapter->post_reset = desc->post_reset;
    adapter->pause = desc->pause;
    adapter->play = desc->play;
    adapter->pre_launch_scene = desc->pre_launch_scene;
    adapter->post_launch_scene = desc->post_launch_scene;
    adapter->pre_save = desc->pre_save;
    adapter->save_data = desc->save_data;
    adapter->post_save = desc->post_save;
    memcpy(adapter->lifecycle_priority, desc->lifecycle_priority, sizeof(adapter->lifecycle_priority));
    adapter->sequence_to_be_deleted = desc->sequence_to_be_deleted;
    adapter->service = desc->service;
#ifdef NMO_HAS_CHECKPOINTS
    adapter->checkpoint_shared = desc->checkpoint_shared;
    adapter->retain_shared = desc->retain_shared;
    adapter->release_shared = desc->release_shared;
    adapter->shared_stats = desc->shared_stats;
#endif
    adapter->engine_hooks = hooks;

    nmo_status_t status = add_manager_entry(engine, adapter, desc, adapter, hooks, out_state, out_slot);
    if (status != NMO_OK && status != NMO_ERR_ALREADY_EXISTS) {
        nmo_free(allocator, hooks);
        nmo_free(allocator, adapter);
    }
    return status;
}

nmo_status_t eng_add_manager(nmo_engine_t *engine, const eng_manager_desc_t *desc, void **out_state)
{
    return eng_add_manager_ex(engine, desc, out_state, NULL);
}

static nmo_status_t set_manager_active(nmo_engine_t *engine, size_t index, bool active)
{
    if (NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[index].active == active) return NMO_OK;
    if (!preserve_lifecycle_order(engine)) return NMO_ERR_NOMEM;

    const eng_manager_desc_t *desc = NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[index].desc;
    bool native = !nmo_guid_is_null(desc->guid);
    size_t old = active ? active_guid(engine, desc->guid) : index;
    if (active && native && old == SIZE_MAX && !reserve_native_manager(engine)) return NMO_ERR_NOMEM;
    engine->manager_changing = true;
    if (old != SIZE_MAX) {
        const eng_manager_t *manager = &NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[old];
        if (manager->desc->end != NULL) manager->desc->end(engine, eng_manager_resolve(engine, manager->state));
        NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[old].active = false;
        NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[old].inactive_order = ++engine->manager_inactive_sequence;
        if (native) remove_native_manager(engine, old);
    }
    if (active) {
        NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[index].active = true;
        NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[index].inactive_order = 0;
        if (native) insert_native_manager(engine, index);
        rebuild_manager_schedules(engine);
        if (desc->init != NULL) desc->init(engine, manager_state_at(engine, index));
    } else {
        rebuild_manager_schedules(engine);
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
            size_t order = NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[i].inactive_order;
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
    if (engine == NULL || desc == NULL) return NULL;
    if (desc->slot != ENG_MANAGER_SLOT_NONE &&
        (uint32_t)desc->slot < ENG_MANAGER_MAX_SLOTS &&
        engine->manager_slot_descs[desc->slot] == desc) {
        return eng_manager_slot_state(engine, desc->slot);
    }
    for (size_t i = 0; i < engine->managers.count; i++) {
        if (NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[i].desc == desc) {
            return manager_state_at(engine, i);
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
    const eng_manager_t *manager = &NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[index];
    const eng_manager_interface_t *service = manager->desc->service;
    if (service == NULL || !nmo_guid_equals(service->guid, guid)) return NULL;
    if (out_state != NULL) *out_state = eng_manager_resolve(engine, manager->state);
    return service;
}

void *nmo_engine_manager_state(const nmo_engine_t *engine,
                               const nmo_engine_manager_desc_t *desc)
{
    if (engine == NULL || desc == NULL) return NULL;
    size_t index = sdk_manager_index(engine, desc);
    return index != SIZE_MAX ? manager_state_at(engine, index) : NULL;
}

void *nmo_engine_manager_slot_state(const nmo_engine_t *engine, uint32_t slot)
{
    return eng_manager_slot_state(engine, slot);
}

const nmo_engine_manager_service_t *nmo_engine_active_manager_service(
    const nmo_engine_t *engine, nmo_guid_t guid, void **out_state)
{
    return eng_active_manager_interface(engine, guid, out_state);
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
    const size_t count = engine->managers.count;
    eng_lifecycle_order_t order = {.count = count, .outer = engine->lifecycle_order};
    engine->lifecycle_order = &order;
    size_t previous = count;
    size_t previous_rank = 0;
    int previous_priority = 0;
    while (!engine->shutdown_requested || phase == ENG_MANAGER_END || phase == ENG_MANAGER_POST_SAVE) {
        size_t next = count;
        size_t next_rank = 0;
        int next_priority = 0;
        eng_manager_hook_t hook = NULL;
        const eng_manager_t *managers = engine->managers.data;
        for (size_t i = 0; i < count; i++) {
            if (!managers[i].active) continue;
            size_t rank = order.ranks ? order.ranks[i] : managers[i].tie_order;
            if (rank == SIZE_MAX - 1) continue; /* inactive at entry */
            const eng_manager_desc_t *desc = managers[i].desc;
            eng_manager_hook_t candidate = lifecycle_hook(desc, phase);
            if (candidate == NULL) continue;
            int priority = phase != ENG_MANAGER_SAVE_DATA ? desc->lifecycle_priority[phase] : 0;
            if (previous != count && (priority > previous_priority ||
                (priority == previous_priority && (rank < previous_rank ||
                 (rank == previous_rank && i <= previous))))) {
                continue;
            }
            if (next == count || priority > next_priority ||
                (priority == next_priority && rank < next_rank)) {
                next = i;
                next_rank = rank;
                next_priority = priority;
                hook = candidate;
            }
        }
        if (next == count) break;
        previous = next;
        previous_rank = next_rank;
        previous_priority = next_priority;
        hook(engine, manager_state_at(engine, next));
    }
    engine->lifecycle_order = order.outer;
    if (order.ranks) nmo_free(engine->host_allocator, order.ranks);
    eng_leave_callback_scope(engine);
}

void eng_managers_reset(nmo_engine_t *engine)
{
    eng_managers_lifecycle(engine, ENG_MANAGER_RESET);
}

static nmo_status_t process_managers(nmo_engine_t *engine, const nmo_array_t *schedule)
{
    eng_enter_callback_scope(engine);
    nmo_status_t status = dispatch_frame(engine, schedule);
    eng_leave_callback_scope(engine);
    return status;
}

nmo_status_t eng_managers_pre_process(nmo_engine_t *engine)
{
    return process_managers(engine, &engine->ck_pre_process_order);
}

nmo_status_t eng_managers_post_process(nmo_engine_t *engine)
{
    return process_managers(engine, &engine->ck_post_process_order);
}

void eng_managers_sequence_to_be_deleted(nmo_engine_t *engine, const nmo_object_id_t *ids, size_t count)
{
    if (count == 0) return;
    const size_t manager_count = engine->managers.count;
    for (size_t i = 0; i < manager_count; i++) {
        const eng_manager_t *manager = &NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[i];
        if (manager->active && manager->desc->sequence_to_be_deleted != NULL) {
            manager->desc->sequence_to_be_deleted(engine, eng_manager_resolve(engine, manager->state), ids, count);
        }
    }
}

void eng_managers_render(nmo_engine_t *engine, eng_render_stage_t stage, const eng_render_args_t *args)
{
    for (size_t i = 0; !engine->shutdown_requested && i < engine->managers.count; i++) {
        const eng_manager_t *manager = &NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[i];
        if (manager->active && manager->desc->render != NULL) {
            manager->desc->render(engine, eng_manager_resolve(engine, manager->state), stage, args);
        }
    }
}

void eng_free_managers(nmo_engine_t *engine)
{
    for (size_t i = engine->managers.count; i-- > 0;) {
        const eng_manager_t *manager = &NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[i];
        if (manager->desc->destroy != NULL) {
            manager->desc->destroy(engine, eng_manager_resolve(engine, manager->state));
        }
        nmo_free(engine->world_allocator, eng_manager_resolve(engine, manager->state));
        nmo_free(engine->world_allocator, manager->sdk_adapter_hooks);
        nmo_free(engine->world_allocator, manager->sdk_adapter_desc);
    }
    nmo_array_dispose(&engine->managers);
    eng_storage_free(engine->world_allocator, engine->manager_buckets);
    nmo_array_dispose(&engine->engine_hook_order);
    nmo_array_dispose(&engine->stage_begin_frame);
    nmo_array_dispose(&engine->stage_after_pre);
    nmo_array_dispose(&engine->stage_after_post);
    nmo_array_dispose(&engine->stage_end_frame);
    nmo_array_dispose(&engine->ck_pre_process_order);
    nmo_array_dispose(&engine->ck_post_process_order);
    nmo_array_dispose(&engine->manager_states.indirect);
    engine->manager_states = (eng_manager_states_t){0};
    for (size_t slot = 0; slot < ENG_MANAGER_MAX_SLOTS; ++slot) {
        engine->manager_slot_descs[slot] = NULL;
    }
    engine->next_dynamic_slot = 0;
    engine->managers.data = NULL;
    engine->managers.count = 0;
}

static const uint32_t *snapshot_stage_indices(const nmo_engine_t *engine,
                                            const uint32_t *scheduled, size_t count,
                                            uint32_t local_buf[64])
{
    if (count == 0) return NULL;
    uint32_t *copy = count <= 64u
        ? local_buf
        : nmo_alloc(engine->host_allocator, count * sizeof(*local_buf), _Alignof(uint32_t));
    if (copy != NULL) memcpy(copy, scheduled, count * sizeof(*copy));
    return copy;
}

static void release_stage_snapshot(const nmo_engine_t *engine, const uint32_t *snapshot,
                                   const uint32_t local_buf[64])
{
    if (snapshot != NULL && snapshot != local_buf) {
        nmo_free(engine->host_allocator, (void *)snapshot);
    }
}

#define EACH_SCHEDULED_HOOK(eng_ptr, list_member, hook_field)                                      \
    uint32_t local_stage_ids_[64];                                                                 \
    size_t stage_count_ = (eng_ptr)->list_member.count;                                            \
    const uint32_t *stage_ids_ = snapshot_stage_indices(                                           \
        (eng_ptr), (eng_ptr)->list_member.data, stage_count_, local_stage_ids_);                   \
    for (size_t stage_k_ = 0;                                                                      \
         (stage_ids_ != NULL && stage_k_ < stage_count_) ||                                        \
         (release_stage_snapshot((eng_ptr), stage_ids_, local_stage_ids_), false);                 \
         stage_k_++)                                                                               \
        if (stage_ids_[stage_k_] < (eng_ptr)->managers.count &&                                    \
            NMO_ARRAY_DATA(eng_manager_t, &(eng_ptr)->managers)[stage_ids_[stage_k_]].active &&                               \
            NMO_ARRAY_DATA(eng_manager_t, &(eng_ptr)->managers)[stage_ids_[stage_k_]].desc->engine_hooks != NULL &&           \
            NMO_ARRAY_DATA(eng_manager_t, &(eng_ptr)->managers)[stage_ids_[stage_k_]].desc->engine_hooks->hook_field != NULL)

void eng_managers_forget_object(nmo_engine_t *engine, nmo_object_id_t id)
{
    EACH_SCHEDULED_HOOK(engine, engine_hook_order, forget_object) {
        const eng_manager_t *m = &NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[stage_ids_[stage_k_]];
        m->desc->engine_hooks->forget_object(engine, hook_state(engine, m), id);
    }
}

nmo_status_t eng_managers_begin_frame(nmo_engine_t *engine)
{
    return dispatch_frame(engine, &engine->stage_begin_frame);
}

nmo_status_t eng_managers_after_pre_process(nmo_engine_t *engine)
{
    return dispatch_frame(engine, &engine->stage_after_pre);
}

nmo_status_t eng_managers_after_post_process(nmo_engine_t *engine)
{
    return dispatch_frame(engine, &engine->stage_after_post);
}

nmo_status_t eng_managers_objects_loaded(nmo_engine_t *engine, const eng_range_t *range)
{
    nmo_status_t status = NMO_OK;
    EACH_SCHEDULED_HOOK(engine, engine_hook_order, objects_loaded) {
        const eng_manager_t *m = &NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[stage_ids_[stage_k_]];
        status = m->desc->engine_hooks->objects_loaded(engine, hook_state(engine, m), range);
        if (status != NMO_OK) {
            release_stage_snapshot(engine, stage_ids_, local_stage_ids_);
            return status;
        }
    }
    return status;
}

void eng_managers_post_copy(nmo_engine_t *engine, const eng_copy_t *set)
{
    EACH_SCHEDULED_HOOK(engine, engine_hook_order, post_copy) {
        const eng_manager_t *m = &NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[stage_ids_[stage_k_]];
        m->desc->engine_hooks->post_copy(engine, hook_state(engine, m), set);
    }
}

nmo_status_t eng_managers_end_frame(nmo_engine_t *engine)
{
    return dispatch_frame(engine, &engine->stage_end_frame);
}

void eng_managers_reset_level(nmo_engine_t *engine)
{
    EACH_SCHEDULED_HOOK(engine, engine_hook_order, reset_level) {
        const eng_manager_t *m = &NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[stage_ids_[stage_k_]];
        m->desc->engine_hooks->reset_level(engine, hook_state(engine, m));
    }
}

void eng_managers_apply_scene_environment(nmo_engine_t *engine, const eng_scene_t *scene)
{
    EACH_SCHEDULED_HOOK(engine, engine_hook_order, apply_scene_environment) {
        const eng_manager_t *m = &NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[stage_ids_[stage_k_]];
        m->desc->engine_hooks->apply_scene_environment(engine, hook_state(engine, m), scene);
    }
}

void eng_managers_diagnose(const nmo_engine_t *engine, nmo_engine_diagnostic_summary_t *out)
{
    EACH_SCHEDULED_HOOK(engine, engine_hook_order, diagnose) {
        const eng_manager_t *m = &NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[stage_ids_[stage_k_]];
        m->desc->engine_hooks->diagnose(engine, hook_state(engine, m), out);
    }
}
