/**
 * @file schedule.c
 * @brief Graph execution and the behavior manager's frame loop.
 *
 * Follows CK2: CKBehaviorManager::Execute, CKBeObject::ExecuteBehaviors,
 * CKBehavior::Execute, CheckIOsActivation, FindNextBehaviorsToExecute,
 * CheckBehaviorActivity, Activate and Reset.
 */

#include "../../engine_internal.h"
#include "../world/world.h"
#include "../ck_sort.h"

#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"

#include <stdlib.h>
#include <string.h>

static inline eng_node_t *eng_node(nmo_engine_t *engine, int32_t index)
{
    return &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[index];
}

static void eng_io_set(nmo_engine_t *engine, int32_t io, bool active)
{
    if (io >= 0) {
        eng_set_io_active(engine, io, active);
    }
}

/* ============================================================================
 * Activation
 * ============================================================================ */

void eng_behavior_reset(nmo_engine_t *engine, int32_t index)
{
    eng_node_t *node = eng_node(engine, index);
    eng_clear_node_waits(engine, index);
    if (node->reset_generation != UINT64_MAX)
        ++node->reset_generation;
    if (!node->uses_function) {
        for (uint32_t i = 0; i < node->link_count; i++) {
            eng_link_t *link = &NMO_ARRAY_DATA(eng_link_t, &engine->links)[node->first_link + i];
            eng_set_link_delay(engine, node->first_link + i, link->initial_delay);
        }
        for (uint32_t i = 0; i < node->delayed_count; i++) {
            eng_link_t *dlink = &NMO_ARRAY_DATA(eng_link_t, &engine->links)[*eng_index(engine, node->first_delayed + i)];
            dlink->in_delayed_list = false;
            dlink->delayed_graph = -1;
        }
        node->delayed_count = 0;
        for (uint32_t i = 0; i < node->child_count; i++) {
            int32_t child = *eng_index(engine, node->first_child + i);
            eng_set_node_active(engine, child, false);
            eng_behavior_reset(engine, child);
        }
    }
    for (uint32_t i = 0; i < node->input_count; i++) {
        eng_io_set(engine, *eng_index(engine, node->first_input + i), false);
    }
    for (uint32_t i = 0; i < node->output_count; i++) {
        eng_io_set(engine, *eng_index(engine, node->first_output + i), false);
    }
    node->flags |= CKBEHAVIOR_LAUNCHEDONCE;
    eng_set_node_wait_msg(engine, index, false);
    eng_clear_script_request(engine, node);
    if ((node->flags & CKBEHAVIOR_SCRIPT) != 0 && node->input_count > 0) {
        eng_io_set(engine, *eng_index(engine, node->first_input), true);
    }
}

void eng_behavior_activate(nmo_engine_t *engine, int32_t index, bool active, bool reset)
{
    eng_node_t *node = eng_node(engine, index);
    if (eng_destroyed(engine, node->id)) return;
    if (reset || eng_node_flags(engine, node) == 0) {
        eng_behavior_reset(engine, index);
    }
    eng_set_node_active(engine, index, active);
}

void eng_object_next_frame(nmo_engine_t *engine, nmo_object_id_t id, int32_t delta)
{
    eng_object_t *object = eng_beobject_held(engine, id);
    if (object != NULL) {
        if (!object->next_frame_asked) {
            nmo_object_id_t *pending = NULL;
            if (!NMO_ARRAY_PUSH(&engine->pending_objects, engine->world_allocator, pending)) {
                engine->failed = true;
                return;
            }
            *pending = id;
        }
        object->next_frame += delta;
        object->next_frame_asked = true;
    }
}

/* ============================================================================
 * Building block functions
 * ============================================================================ */

int eng_block_call(nmo_engine_t *engine, int32_t node, nmo_engine_block_fn fn)
{
    nmo_engine_block_t block = {.engine = engine, .node = node};
    return fn(&block);
}

int eng_block_callback(nmo_engine_t *engine, int32_t node, uint32_t message)
{
    static const uint32_t masks[] = {
        0, 1, 2, 4, 8, 0x10, 0x20, 0x40, 0, 0x1000, 0x100, 0x200,
        0x400, 0x800, 0x1000, 0x2000, 0x4000, 0x8000, 0x10000,
    };
    eng_node_t *n = eng_node(engine, node);
    if (eng_destroyed(engine, n->id) ||
        message >= sizeof(masks) / sizeof(masks[0]) || n->block == NULL ||
        n->block->desc.callback == NULL || (n->block->callback_mask & masks[message]) == 0) {
        return NMO_ENGINE_BR_OK;
    }
    nmo_engine_block_t block = {.engine = engine, .node = node};
    eng_enter_callback_scope(engine);
    int result = n->block->desc.callback(&block, message);
    eng_leave_callback_scope(engine);
    return result;
}

void eng_graph_callback(nmo_engine_t *engine, int32_t node, uint32_t message)
{
    if (eng_node(engine, node)->uses_function) {
        eng_block_callback(engine, node, message);
        return;
    }
    for (uint32_t i = 0; !engine->shutdown_requested && i < eng_node(engine, node)->child_count; i++) {
        eng_graph_callback(engine, *eng_index(engine, eng_node(engine, node)->first_child + i),
                           message);
    }
}

/* A building block without a function, as nmo_engine_options_t.unknown_block says. */
static int eng_execute_unknown(nmo_engine_t *engine, int32_t index)
{
    eng_node_t *node = eng_node(engine, index);
    eng_emit(engine, NMO_ENGINE_EVENT_UNKNOWN_BLOCK, index, 0, 0);
    for (uint32_t i = 0; i < node->input_count; i++) {
        eng_io_set(engine, *eng_index(engine, node->first_input + i), false);
    }
    if (engine->options.unknown_block == NMO_ENGINE_UNKNOWN_BLOCK_PASS && node->output_count > 0) {
        eng_io_set(engine, *eng_index(engine, node->first_output), true);
    }
    eng_set_node_active(engine, index, false);
    return NMO_ENGINE_BR_OK;
}

static int eng_execute_function(nmo_engine_t *engine, int32_t index)
{
    eng_node_t *node = eng_node(engine, index);
    if (node->fn == NULL) {
        if (node->block != NULL) {
            return NMO_ENGINE_BR_GENERICERROR; /* CKBehavior::ExecuteFunction has no function. */
        }
        return eng_execute_unknown(engine, index);
    }
    if (eng_count_executions(engine)) engine->profile.frame.building_blocks_executed++;
    /* Recheck the live binding on every call. LOAD, ATTACH, scene callbacks
     * and port edits can change it even in the middle of a graph. No decision
     * or node pointer survives such a change. Never prune during a callback. */
    nmo_engine_block_fn fn = node->fn;
    if (node->block && node->block->search_flow && fn == node->block->desc.function &&
        !node->pout_count && !node->child_count && engine->stepping && !engine->callback_depth)
        fn = node->block->search_flow;
    int result = eng_block_call(engine, index, fn);
    if ((result & NMO_ENGINE_BR_ACTIVATENEXTFRAME) == 0) {
        eng_set_node_active(engine, index, false);
    }
    return result;
}

/* ============================================================================
 * Graphs
 * ============================================================================ */

bool eng_append_delayed_link(nmo_engine_t *engine, eng_node_t *graph, int32_t link)
{
    if (graph->delayed_count == graph->delayed_capacity) {
        if (graph->delayed_count == UINT32_MAX) return false;
        uint32_t capacity = graph->delayed_capacity;
        capacity = capacity != 0 && capacity <= UINT32_MAX / 2u ? capacity * 2u
                                                                 : graph->delayed_count + 1u;
        uint32_t first = eng_alloc_indexes(engine, capacity);
        if (first == UINT32_MAX) return false;
        if (graph->delayed_count != 0) {
            memcpy(eng_index(engine, first), eng_index(engine, graph->first_delayed),
                   graph->delayed_count * sizeof(int32_t));
        }
        uint32_t old_first = graph->first_delayed;
        graph->first_delayed = first;
        graph->delayed_capacity = capacity;
        eng_free_indexes(engine, old_first);
    }
    *eng_index(engine, graph->first_delayed + graph->delayed_count++) = link;
    int32_t graph_idx = (int32_t)(graph - NMO_ARRAY_DATA(eng_node_t, &engine->nodes));
    NMO_ARRAY_DATA(eng_link_t, &engine->links)[link].delayed_graph = graph_idx;
    return true;
}

/* Put a link into its graph's delayed list, starting its countdown. */
void eng_delay_link(nmo_engine_t *engine, int32_t graph_index, int32_t link_index)
{
    eng_link_t *link = &NMO_ARRAY_DATA(eng_link_t, &engine->links)[link_index];
    if (eng_link_delay(engine, link_index) == 0) {
        eng_set_link_delay(engine, link_index, link->initial_delay);
    }
    if (!link->in_delayed_list && eng_append_delayed_link(engine, eng_node(engine, graph_index), link_index)) {
        link = &NMO_ARRAY_DATA(eng_link_t, &engine->links)[link_index];
        link->in_delayed_list = true;
        if (eng_count_executions(engine)) engine->profile.frame.links_delayed++;
        eng_emit(engine, NMO_ENGINE_EVENT_LINK_DELAYED, graph_index,
                 link->id, link->initial_delay);
    }
}

/*
 * CheckIOsActivation: the links whose source IO is active fire (an
 * immediate one activates its target, a delayed one starts counting), the
 * sources deactivate, then the active sub-behaviors form the iteration
 * stack with the highest priority on top.
 */
static bool eng_check_ios_activation(nmo_engine_t *engine, int32_t index)
{
    eng_node_t *graph = eng_node(engine, index);
    size_t needed = (size_t)graph->link_count * 2u;
    int32_t local_io[64];
    int32_t *deactivate = local_io;
    bool oom = false;
    if (needed > sizeof(local_io) / sizeof(local_io[0])) {
        if (!NMO_ARRAY_RESERVE(int32_t, &engine->scratch_io, needed, engine->world_allocator)) {
            needed = 0; /* out of memory: no link fires this frame */
            oom = true;
        } else {
            deactivate = engine->scratch_io.data;
        }
    }
    int32_t *activate = needed > 0 ? deactivate + graph->link_count : NULL;
    uint32_t deactivate_count = 0, activate_count = 0;

    for (uint32_t i = 0; needed > 0 && i < eng_node(engine, index)->link_count; i++) {
        int32_t link_index = (int32_t)(eng_node(engine, index)->first_link + i);
        const eng_link_t *link = &NMO_ARRAY_DATA(eng_link_t, &engine->links)[link_index];
        if (eng_count_executions(engine)) engine->profile.frame.links_parsed++;
        if (link->source < 0 || !eng_io_active(engine, link->source)) {
            continue;
        }
        deactivate[deactivate_count++] = link->source;
        if (link->initial_delay != 0) {
            eng_delay_link(engine, index, link_index);
        } else {
            nmo_object_id_t link_id = link->id;
            activate[activate_count++] = link->target;
            eng_emit(engine, NMO_ENGINE_EVENT_LINK, index, link_id, 0);
        }
    }
    for (uint32_t i = 0; i < deactivate_count; i++) {
        eng_io_set(engine, deactivate[i], false);
    }
    for (uint32_t i = 0; i < activate_count; i++) {
        int32_t io = activate[i];
        if (io < 0) {
            continue;
        }
        eng_set_io_active(engine, io, true);
        if (!NMO_ARRAY_DATA(eng_io_t, &engine->ios)[io].is_output && NMO_ARRAY_DATA(eng_io_t, &engine->ios)[io].node >= 0) {
            eng_set_node_active(engine, NMO_ARRAY_DATA(eng_io_t, &engine->ios)[io].node, true);
        }
    }

    graph = eng_node(engine, index);
    graph->stack_count = 0;
    for (uint32_t k = graph->child_count; k-- > 0;) {
        int32_t child = *eng_index(engine, graph->first_child + k);
        if (child != index && eng_node_active(engine, child)) {
            eng_set_node_in_stack(engine, child, true);
            *eng_index(engine, graph->first_stack + graph->stack_count++) = child;
        }
    }
    return !oom;
}

/* Insert a sub-behavior into the iteration stack, above those of lower or equal priority. */
static void eng_stack_insert(nmo_engine_t *engine, eng_node_t *graph, int32_t child)
{
    int32_t *stack = eng_index(engine, graph->first_stack);
    int32_t priority = eng_node(engine, child)->priority;
    int32_t pos = (int32_t)graph->stack_count - 1;
    while (pos >= 0 && priority < eng_node(engine, stack[pos])->priority) {
        pos--;
    }
    uint32_t target = (uint32_t)(pos + 1);
    for (uint32_t i = graph->stack_count; i > target; i--) {
        stack[i] = stack[i - 1];
    }
    stack[target] = child;
    graph->stack_count++;
}

/*
 * FindNextBehaviorsToExecute: the active outputs of the sub-behavior that
 * just ran deactivate and fire their links. An immediate link activates its
 * target now, so a sub-behavior it enters runs in this frame.
 */
void eng_find_next(nmo_engine_t *engine, int32_t index, int32_t sub_index)
{
    for (uint32_t o = 0; o < eng_node(engine, sub_index)->output_count; o++) {
        int32_t out = *eng_index(engine, eng_node(engine, sub_index)->first_output + o);
        if (out < 0 || !eng_io_active(engine, out)) {
            continue;
        }
        eng_set_io_active(engine, out, false);
        uint32_t io_link_count = NMO_ARRAY_DATA(eng_io_t, &engine->ios)[out].link_count;
        for (uint32_t l = 0; l < io_link_count; l++) {
            uint32_t first_link = NMO_ARRAY_DATA(eng_io_t, &engine->ios)[out].first_link;
            int32_t link_index = *eng_index(engine, first_link + l);
            const eng_link_t *link = &NMO_ARRAY_DATA(eng_link_t, &engine->links)[link_index];
            if (link->source < 0 || link->target < 0) continue;
            if (link->initial_delay != 0) {
                eng_delay_link(engine, index, link_index);
                continue;
            }
            int32_t target_idx = link->target;
            nmo_object_id_t link_id = link->id;
            eng_set_io_active(engine, target_idx, true);
            eng_emit(engine, NMO_ENGINE_EVENT_LINK, index, link_id, 0);
            const eng_io_t *target = &NMO_ARRAY_DATA(eng_io_t, &engine->ios)[target_idx];
            if (target->is_output || target->node < 0 || target->node == index) {
                continue;
            }
            int32_t next_idx = target->node;
            eng_node_t *next = eng_node(engine, next_idx);
            eng_node_t *graph = eng_node(engine, index);
            eng_set_node_active(engine, next_idx, true);
            if (!eng_node_in_stack(engine, next_idx) && next->parent == index &&
                graph->stack_count < graph->child_count) {
                eng_set_node_in_stack(engine, next_idx, true);
                eng_stack_insert(engine, graph, next_idx);
            }
        }
    }
}

/*
 * CheckBehaviorActivity: delayed links count down and the ones that run out
 * activate their targets; the graph stays active while links wait or a
 * sub-behavior is active or waits for a message.
 */
void eng_tick_links(nmo_engine_t *engine, int32_t index)
{
    uint32_t kept = 0;
    uint32_t delayed_count = eng_node(engine, index)->delayed_count;
    for (uint32_t i = 0; i < delayed_count; i++) {
        uint32_t first_delayed = eng_node(engine, index)->first_delayed;
        int32_t link_index = *eng_index(engine, first_delayed + i);
        eng_link_t *link = &NMO_ARRAY_DATA(eng_link_t, &engine->links)[link_index];
        int32_t remaining = eng_link_delay(engine, link_index);
        if (remaining > 1) {
            eng_set_link_delay(engine, link_index, remaining - 1);
            *eng_index(engine, eng_node(engine, index)->first_delayed + kept++) = link_index;
            continue;
        }
        eng_set_link_delay(engine, link_index, 0);
        link->in_delayed_list = false;
        nmo_object_id_t link_id = link->id;
        int32_t target_idx = link->target;
        if (target_idx >= 0) {
            eng_io_t *target = &NMO_ARRAY_DATA(eng_io_t, &engine->ios)[target_idx];
            if (target->node >= 0) {
                eng_set_node_active(engine, target->node, true);
            }
            eng_set_io_active(engine, target_idx, true);
        }
        eng_emit(engine, NMO_ENGINE_EVENT_LINK_ARRIVED, index, link_id, 0);
    }
    eng_node(engine, index)->delayed_count = kept;
}

void eng_check_activity(nmo_engine_t *engine, int32_t index)
{
    eng_tick_links(engine, index);
    eng_node_t *graph = eng_node(engine, index);
    eng_set_node_active(engine, index, false);
    if (graph->delayed_count > 0) {
        eng_set_node_active(engine, index, true);
        return;
    }
    for (uint32_t i = 0; i < graph->child_count; i++) {
        int32_t child = *eng_index(engine, graph->first_child + i);
        if (eng_node_active(engine, child) || eng_node_wait_msg(engine, child)) {
            eng_set_node_active(engine, index, true);
            return;
        }
    }
    if ((graph->flags & CKBEHAVIOR_SCRIPT) != 0) {
        eng_scene_script_stopped(engine, index);
    }
}

int eng_execute_graph_resume(nmo_engine_t *engine, int32_t index, int32_t iterations, bool io_checked)
{
    int result = NMO_ENGINE_BR_OK;
    eng_node_t *node;
    /* Not `node`: a sub-behavior that loads a file (Object Load) moves the nodes */
    while (!engine->failed && !engine->shutdown_requested && eng_node(engine, index)->stack_count > 0) {
        if (iterations > engine->options.max_iterations) {
            eng_emit(engine, NMO_ENGINE_EVENT_INFINITE_LOOP, index, 0, iterations);
            result = NMO_ENGINE_BR_INFINITELOOP;
            break;
        }
        iterations++;
        node = eng_node(engine, index);
        int32_t sub = *eng_index(engine, node->first_stack + --node->stack_count);
        eng_set_node_in_stack(engine, sub, false);
        eng_execute(engine, sub);
        if (!engine->failed && !engine->shutdown_requested) {
            eng_find_next(engine, index, sub);
        }
    }
    if (!engine->failed && !engine->shutdown_requested && io_checked) {
        eng_check_activity(engine, index);
    } else if ((engine->failed || engine->shutdown_requested) && result == NMO_ENGINE_BR_OK) {
        result = NMO_ENGINE_BR_BEHAVIORERROR;
    }
    return result;
}

int eng_execute(nmo_engine_t *engine, int32_t index)
{
    int result = NMO_ENGINE_BR_OK;
    if (!eng_node(engine, index)->uses_function && !engine->failed &&
        eng_vm_execute(engine, index, &result)) goto done;
    if (eng_destroyed(engine, eng_node(engine, index)->id)) return NMO_ENGINE_BR_GENERICERROR;
    if (engine->failed) {
        return NMO_ENGINE_BR_BEHAVIORERROR;
    }
    eng_node_t *node = eng_node(engine, index);
    eng_set_node_exec_last(engine, index, true);
    if (eng_count_executions(engine)) {
        uint64_t *count = eng_paged_mut(engine, &engine->hot.node_executions_hot, index);
        if (count) ++*count;
    }
    if (eng_count_executions(engine)) engine->profile.frame.behaviors_executed++;

    /* Match the model's role, independent of the execution mode. */
    if ((node->flags & (CKBEHAVIOR_SCRIPT | CKBEHAVIOR_BUILDINGBLOCK)) == CKBEHAVIOR_BUILDINGBLOCK)
        ++engine->block_executions;
    if (node->uses_function) {
        result = eng_execute_function(engine, index);
    } else {
        result = eng_execute_graph_resume(engine, index, 0, eng_check_ios_activation(engine, index));
    }
done:
    if (ENG_UNLIKELY(engine->trace || engine->options.fail_on))
        eng_emit(engine, NMO_ENGINE_EVENT_EXECUTE, index, 0, result);
    return result;
}

int eng_execute_behavior(nmo_engine_t *engine, int32_t node)
{
    ++engine->vm_host->reentries;
    return eng_execute(engine, node);
}

void nmo_engine_reset_behavior_for_call(nmo_engine_t *engine, nmo_object_id_t behavior)
{
    int32_t index = engine != NULL ? eng_map_get(&engine->node_map, behavior) : -1;
    if (index >= 0) eng_behavior_activate(engine, index, false, true);
}

static void call_behavior(nmo_engine_t *engine, int32_t index, bool wait)
{
    if (!wait) {
        eng_execute_behavior(engine, index);
        if (!engine->shutdown_requested) eng_behavior_activate(engine, index, false, false);
        return;
    }
    for (int32_t loop = 0;; ++loop) {
        if (loop > engine->options.max_iterations) {
            eng_emit(engine, NMO_ENGINE_EVENT_INFINITE_LOOP, index, 0, loop);
            break;
        }
        int result = eng_execute_behavior(engine, index);
        if (engine->shutdown_requested) return;
        if (engine->failed || result == NMO_ENGINE_BR_INFINITELOOP) break;
        if (!eng_node_active(engine, index)) return;
    }
    eng_behavior_activate(engine, index, false, false);
}

void nmo_engine_call_behavior(nmo_engine_t *engine, nmo_object_id_t behavior, bool wait)
{
    int32_t index = engine != NULL ? eng_map_get(&engine->node_map, behavior) : -1;
    if (index < 0 || engine->shutdown_requested) return;
    eng_enter_callback_scope(engine);
    call_behavior(engine, index, wait);
    eng_leave_callback_scope(engine);
}

/* ============================================================================
 * Behavior manager
 * ============================================================================ */

static int compare_listed(void *context, size_t a, size_t b)
{
    const nmo_engine_t *engine = context;
    const eng_listed_t *listed = engine->listed.data;
    int32_t left = eng_beobject_held(engine, listed[a].id)->priority;
    int32_t right = eng_beobject_held(engine, listed[b].id)->priority;
    return (left < right) - (left > right);
}

static void swap_listed(void *context, size_t a, size_t b)
{
    nmo_engine_t *engine = context;
    eng_listed_t *listed = engine->listed.data;
    eng_listed_t tmp = listed[a];
    listed[a] = listed[b];
    listed[b] = tmp;
}

static int compare_listed_by_id(void *context, size_t a, size_t b)
{
    int priority = compare_listed(context, a, b);
    if (priority) return priority;
    const nmo_engine_t *engine = context;
    const eng_listed_t *listed = engine->listed.data;
    return (listed[a].id > listed[b].id) - (listed[a].id < listed[b].id);
}

void nmo_engine_order_owners_by_id(nmo_engine_t *engine)
{
    if (engine) eng_ck_sort(engine, engine->listed.count, compare_listed_by_id, swap_listed);
}

void eng_sort_listed(nmo_engine_t *engine)
{
    eng_ck_sort(engine, engine->listed.count, compare_listed, swap_listed);
}

/* Local to one scheduler pass. A sparse grow publishes its add hook
   before returning, and swap-removal invalidates the view before moving
   the last row. Never retain the listed array or script indexes here. */
typedef struct listed_view {
    eng_object_t *base;
    uint32_t count, generation;
} listed_view_t;

static inline eng_object_t *listed_object(nmo_engine_t *engine, listed_view_t *view,
                                          size_t k, nmo_object_id_t id)
{
    /* Callbacks can remove an earlier entry, move the sparse slice or reuse a row. */
    if (k >= engine->listed.count) return eng_beobject_held(engine, id);
    eng_listed_t *slot = &NMO_ARRAY_DATA(eng_listed_t, &engine->listed)[k];
    if (slot->id != id) return eng_beobject_held(engine, id);
    if (view->generation != engine->beobject_generation || !view->base) {
        view->base = eng_beobjects_slice(engine, &view->count);
        view->generation = engine->beobject_generation;
    }
    if (slot->generation == view->generation && slot->row < view->count &&
        view->base[slot->row].id == id) return &view->base[slot->row];
    eng_object_t *object = eng_beobject_held(engine, id);
    if (object != NULL) {
        slot->row = (uint32_t)(object - view->base);
        slot->generation = engine->beobject_generation;
    }
    return object;
}

/* CKBehaviorManager stores one request per owner in an XSHashTable. Linear probing
   and enumeration by bucket determine the input order of the priority sort. */
static bool order_activity_requests(nmo_engine_t *engine)
{
    size_t count = engine->pending_objects.count;
    if (count < 2) return true;
    size_t capacity = engine->activity_capacity ? engine->activity_capacity : 8;
    size_t needed = capacity;
    while (count >= needed - needed / 4) {
        if (needed > SIZE_MAX / 2) return false;
        needed *= 2;
    }
    nmo_object_id_t local[128];
    nmo_object_id_t *table = needed <= sizeof(local) / sizeof(local[0]) ? local :
        nmo_alloc_zeroed_array(engine->host_allocator, needed, sizeof(*table), _Alignof(nmo_object_id_t));
    if (!table) return false;
    nmo_object_id_t *ids = engine->pending_objects.data;
    for (;;) {
        memset(table, 0, capacity * sizeof(*table));
        size_t limit = capacity - capacity / 4;
        size_t entries = count < limit ? count : limit;
        for (size_t i = 0; i < entries; ++i) {
            size_t bucket = eng_world_registration(engine->world, ids[i]) & (capacity - 1);
            while (table[bucket]) bucket = (bucket + 1) & (capacity - 1);
            table[bucket] = ids[i];
        }
        /* On growth the old buckets are reinserted in traversal order before
           processing the remaining requests. Only rewrite the consumed prefix. */
        size_t next = 0;
        for (size_t i = 0; i < capacity; ++i) {
            if (table[i]) ids[next++] = table[i];
        }
        if (capacity == needed) break;
        capacity *= 2;
    }
    engine->activity_capacity = capacity;
    if (table != local) nmo_free(engine->host_allocator, table);
    return true;
}

/* ManageObjectsActivity: apply the additions and removals asked for last frame. */
static nmo_status_t eng_manage_objects(nmo_engine_t *engine)
{
    if (!engine->pending_objects.count) return NMO_OK;
    /* Reserve before applying requests so allocation failure leaves the queue intact. */
    if (!NMO_ARRAY_RESERVE(eng_listed_t, &engine->listed,
                           engine->listed.count + engine->pending_objects.count,
                           engine->world_allocator)) return NMO_ERR_NOMEM;
    if (!order_activity_requests(engine)) return NMO_ERR_NOMEM;
    bool added = false, removed = false;
    for (size_t i = 0; i < engine->pending_objects.count; ++i) {
        nmo_object_id_t id = NMO_ARRAY_DATA(nmo_object_id_t, &engine->pending_objects)[i];
        eng_object_t *object = eng_beobject_held(engine, id);
        if (!object || !object->next_frame_asked) continue;
        if (object->next_frame < 0 && object->listed) {
            object->listed = false;
            removed = true;
        } else if (object->next_frame >= 0 && !object->listed) {
            eng_listed_t *slot = NULL;
            if (!NMO_ARRAY_PUSH(&engine->listed, engine->world_allocator, slot))
                return NMO_ERR_NOMEM;
            *slot = (eng_listed_t){.id = id};
            object->listed = true;
            added = true;
        }
        object->next_frame = 0;
        object->next_frame_asked = false;
    }
    engine->pending_objects.count = 0;
    if (removed) {
        listed_view_t view = {0};
        eng_listed_t *list = engine->listed.data;
        size_t kept = 0;
        for (size_t k = 0; k < engine->listed.count; ++k) {
            const eng_object_t *object = listed_object(engine, &view, k, list[k].id);
            if (object && object->listed) list[kept++] = list[k];
        }
        engine->listed.count = kept;
    }
    if (added) eng_sort_listed(engine);
    return NMO_OK;
}

nmo_status_t eng_manager_execute(nmo_engine_t *engine)
{
    eng_paged_table_t *last = &engine->hot.node_exec_last_bits;
    const uint32_t page_words = 1u << ENG_BITMAP_PAGE_SHIFT;
    for (uint32_t start = 0; start < last->count; start += page_words) {
        uint32_t count = last->count - start;
        if (count > page_words) count = page_words;
        const uint64_t *words = eng_paged_ro(last, start);
        for (uint32_t j = 0; j < count; ++j) {
            if (!words[j]) continue;
            uint64_t *page = eng_paged_mut(engine, last, start);
            if (page) memset(page, 0, count * sizeof(*page));
            break;
        }
    }
    nmo_status_t status = eng_manage_objects(engine);
    if (status != NMO_OK) {
        return status;
    }

    listed_view_t view = {0};
    /* Scripts asked to (de)activate take the change before anything executes */
    for (size_t k = 0; engine->pending_scripts && k < engine->listed.count; k++) {
        nmo_object_id_t owner_id = NMO_ARRAY_DATA(eng_listed_t, &engine->listed)[k].id;
        const eng_object_t *object = listed_object(engine, &view, k, owner_id);
        for (uint32_t s = 0; object != NULL && s < object->script_count; s++) {
            int32_t script = *eng_index(engine, object->first_script + s);
            eng_node_t *node = eng_node(engine, script);
            if ((node->flags & (CKBEHAVIOR_ACTIVATENEXTFRAME | CKBEHAVIOR_DEACTIVATENEXTFRAME)) ==
                0) {
                continue;
            }
            bool active = (node->flags & CKBEHAVIOR_ACTIVATENEXTFRAME) != 0;
            bool reset = (node->flags & CKBEHAVIOR_RESETNEXTFRAME) != 0;
            eng_behavior_activate(engine, script, active, reset);
            eng_clear_script_request(engine, eng_node(engine, script));
            eng_emit(engine, NMO_ENGINE_EVENT_ACTIVATE, script, 0, active ? 1 : 0);
            object = listed_object(engine, &view, k, owner_id);
        }
    }

    for (size_t k = 0; k < engine->listed.count; k++) {
        nmo_object_id_t owner = NMO_ARRAY_DATA(eng_listed_t, &engine->listed)[k].id;
        const eng_object_t *cur = listed_object(engine, &view, k, owner);
        if (cur == NULL || cur->destroyed) continue;
        bool executed = false;
        if (engine->profile.enabled) {
            engine->profile.frame.active_objects_executed++; /* CKBeObject::ExecuteBehaviors */
        }
        if (eng_object_kinds_automatic(engine, owner)) { /* a character's automatic processing */
            status = eng_object_kinds_process(engine, owner, engine->delta);
            if (status != NMO_OK) return status;
            executed = true;
            cur = listed_object(engine, &view, k, owner);
        }
        for (uint32_t s = 0; cur != NULL && s < cur->script_count; s++) {
            int32_t script = *eng_index(engine, cur->first_script + s);
            if (eng_node_active(engine, script)) {
                executed = true;
                eng_execute(engine, script);
                if (engine->shutdown_requested) return NMO_ERR_INVALID_STATE;
                if (engine->failed) {
                    return NMO_ERR_VALIDATION_FAILED;
                }
                cur = listed_object(engine, &view, k, owner);
            }
        }
        if (!executed && eng_object_class(engine, owner) != NMO_CID_CHARACTER) {
            eng_object_next_frame(engine, owner, -1);
        }
    }
    return NMO_OK;
}
