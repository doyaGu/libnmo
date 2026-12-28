/**
 * @file block.c
 * @brief Building block registry and the functions a block calls.
 */

#include "../../engine_internal.h"
#include "core/nmo_allocator_util.h"
#include "core/nmo_hash_table.h"

#include "format/nmo_object.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_type_guids.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * Registry
 * ============================================================================ */

static inline bool block_is_checkpoint_unsafe(const eng_block_entry_t *entry)
{
    return !(entry->registration_flags & NMO_ENGINE_BLOCK_CHECKPOINT_SAFE) ||
           entry->callback_arg != NULL;
}

static eng_block_entry_t *eng_find_block(const nmo_engine_t *engine, nmo_guid_t guid)
{
    if (engine->block_map != NULL) {
        size_t idx = 0u;
        if (nmo_hash_table_lookup(engine->block_map, &guid, &idx) && idx < engine->blocks.count) {
            return &NMO_ARRAY_DATA(eng_block_entry_t, &engine->blocks)[idx];
        }
        return NULL;
    }
    for (size_t i = 0; i < engine->blocks.count; i++) {
        if (nmo_guid_equals(NMO_ARRAY_DATA(eng_block_entry_t, &engine->blocks)[i].desc.guid, guid)) {
            return &NMO_ARRAY_DATA(eng_block_entry_t, &engine->blocks)[i];
        }
    }
    return NULL;
}

#define ENG_BLOCK_CAPS (NMO_ENGINE_BLOCK_NO_TOPOLOGY_MUTATION | NMO_ENGINE_BLOCK_NO_GRAPH_STATE_READ | NMO_ENGINE_BLOCK_NO_REENTRY)

nmo_status_t nmo_engine_register_block_intrinsic(nmo_engine_t *engine, const nmo_engine_block_desc_t *desc,
                                   uint32_t flags, nmo_engine_block_intrinsic_t intrinsic)
{
    if (engine == NULL || desc == NULL || (desc->function == NULL && desc->callback == NULL) ||
        nmo_guid_is_null(desc->guid) || (flags & ~(NMO_ENGINE_BLOCK_CHECKPOINT_SAFE | ENG_BLOCK_CAPS)) ||
        (unsigned)intrinsic > NMO_ENGINE_INTRINSIC_INLINE_LISTENER) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (engine->started) {
        return NMO_ERR_INVALID_STATE;
    }
    char *name = NULL;
    if (desc->name != NULL) {
        name = nmo_storage_text(engine->host_allocator, desc->name, strlen(desc->name));
        if (name == NULL) {
            return NMO_ERR_NOMEM;
        }
    }
    /* After index allocation fails, keep using the complete registration array. */
    if (engine->block_map == NULL && engine->blocks.count == 0u) {
        engine->block_map = nmo_hash_table_create(
            engine->host_allocator, sizeof(nmo_guid_t), sizeof(size_t), 64u, NULL, NULL);
    }
    eng_block_entry_t *entry = eng_find_block(engine, desc->guid);
    bool existed = entry != NULL;
    bool was_unsafe = existed && block_is_checkpoint_unsafe(entry);
    if (!existed) {
        if (!NMO_ARRAY_PUSH(&engine->blocks, engine->host_allocator, entry)) {
            nmo_free(engine->host_allocator, name);
            return NMO_ERR_NOMEM;
        }
        size_t idx = engine->blocks.count - 1u;
        if (engine->block_map != NULL &&
            nmo_hash_table_insert(engine->block_map, &desc->guid, &idx) != NMO_OK) {
            nmo_hash_table_destroy(engine->block_map);
            engine->block_map = NULL;
        }
    }
    nmo_free(engine->host_allocator, entry->name);
    entry->search_flow = NULL;
    entry->registration_flags = flags;
    entry->intrinsic = intrinsic;
    eng_bump_vm_epoch(engine);
    entry->desc = *desc;
    entry->name = name;
    entry->desc.name = name;
    entry->callback_mask = NMO_ENGINE_CB_ALL;
    entry->callback_arg = NULL;
    bool now_unsafe = block_is_checkpoint_unsafe(entry);
    if (was_unsafe && !now_unsafe) engine->unsafe_block_count--;
    else if (!was_unsafe && now_unsafe) engine->unsafe_block_count++;
    return NMO_OK;
}

nmo_status_t nmo_engine_register_block(nmo_engine_t *engine, const nmo_engine_block_desc_t *desc)
{
    return nmo_engine_register_block_intrinsic(engine, desc, 0, NMO_ENGINE_INTRINSIC_NONE);
}

nmo_status_t nmo_engine_register_block_ex(nmo_engine_t *engine,
                                          const nmo_engine_block_desc_t *desc,
                                          uint32_t flags)
{
    return nmo_engine_register_block_intrinsic(engine, desc, flags, NMO_ENGINE_INTRINSIC_NONE);
}

nmo_status_t eng_register_builtin_block(nmo_engine_t *engine,
                                        const nmo_engine_block_desc_t *desc)
{
    return nmo_engine_register_block_ex(engine, desc, NMO_ENGINE_BLOCK_CHECKPOINT_SAFE);
}

nmo_status_t nmo_engine_configure_block_callback(nmo_engine_t *engine, nmo_guid_t guid,
    uint32_t mask, void *callback_arg)
{
    if (engine == NULL) return NMO_ERR_INVALID_ARGUMENT;
    if (engine->started) return NMO_ERR_INVALID_STATE;
    eng_block_entry_t *entry = eng_find_block(engine, guid);
    if (entry == NULL) return NMO_ERR_NOT_FOUND;
    bool was_unsafe = block_is_checkpoint_unsafe(entry);
    entry->callback_mask = mask;
    entry->callback_arg = callback_arg;
    bool now_unsafe = block_is_checkpoint_unsafe(entry);
    if (was_unsafe && !now_unsafe) engine->unsafe_block_count--;
    else if (!was_unsafe && now_unsafe) engine->unsafe_block_count++;
    return NMO_OK;
}

void *nmo_engine_block_callback_arg(const nmo_engine_block_t *block)
{
    const eng_block_entry_t *entry = NMO_ARRAY_DATA(eng_node_t, &block->engine->nodes)[block->node].block;
    return entry != NULL ? entry->callback_arg : NULL;
}

nmo_status_t nmo_engine_register_search_leaf(nmo_engine_t *engine, nmo_guid_t guid,
    nmo_engine_block_fn original, nmo_engine_block_fn flow)
{
    if (!engine || !original || !flow) return NMO_ERR_INVALID_ARGUMENT;
    if (engine->started || !eng_engine_on_owner_thread(engine)) return NMO_ERR_INVALID_STATE;
    eng_block_entry_t *entry = eng_find_block(engine, guid);
    if (!entry) return NMO_ERR_NOT_FOUND;
    if (entry->desc.function == original) entry->search_flow = flow;
    return NMO_OK;
}

bool nmo_engine_has_block(const nmo_engine_t *engine, nmo_guid_t guid)
{
    return engine != NULL && eng_find_block(engine, guid) != NULL;
}

static void bind_function(nmo_engine_t *engine, eng_node_t *node)
{
    const eng_block_entry_t *entry = node->block;
    node->fn = entry ? entry->desc.function : NULL;
    node->intrinsic = entry ? entry->intrinsic : NMO_ENGINE_INTRINSIC_NONE;
    node->caps = entry ? entry->registration_flags & ENG_BLOCK_CAPS : 0;
    if (node->intrinsic == NMO_ENGINE_INTRINSIC_STATISTICS)
        engine->options.exec_flags &= ~NMO_ENGINE_EXEC_SKIP_COUNTERS;
}

static nmo_status_t notify_edition(nmo_engine_t *engine,
    nmo_object_id_t behavior_id, uint32_t message, int32_t *out_result)
{
    if (engine == NULL) return NMO_ERR_INVALID_ARGUMENT;
    if (!eng_engine_on_owner_thread(engine) || engine->ending || engine->shutdown_requested) {
        return NMO_ERR_INVALID_STATE;
    }
    int32_t index = eng_map_get(&engine->node_map,behavior_id);
    if (index < 0 || !NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[index].uses_function || eng_destroyed(engine, behavior_id)) return NMO_ERR_NOT_FOUND;
    eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[index];
    if (!engine->started) { node->block = eng_find_block(engine,node->prototype); bind_function(engine, node); }
    if (node->block == NULL) return NMO_ERR_NOT_SUPPORTED;
    eng_bump_vm_epoch(engine);
    int result = eng_block_callback(engine,index,message);
    if (out_result != NULL) *out_result = result;
    return engine->shutdown_requested ? NMO_ERR_INVALID_STATE : NMO_OK;
}

nmo_status_t nmo_engine_notify_behavior_edited(nmo_engine_t *engine,
    nmo_object_id_t behavior_id, int32_t *out_result)
{
    return notify_edition(engine, behavior_id, NMO_ENGINE_MSG_EDITED, out_result);
}

nmo_status_t nmo_engine_notify_behavior_settings_edited(nmo_engine_t *engine,
    nmo_object_id_t behavior_id, int32_t *out_result)
{
    return notify_edition(engine, behavior_id, NMO_ENGINE_MSG_SETTINGSEDITED, out_result);
}

/* Give every building block the function registered for its prototype. */
void eng_bind_blocks(nmo_engine_t *engine, size_t first_node)
{
    for (size_t i = first_node; i < engine->nodes.count; i++) {
        eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[i];
        if (!node->uses_function) {
            continue;
        }
        node->block = eng_find_block(engine, node->prototype);
        bind_function(engine, node);
    }
}

/* ============================================================================
 * The block being executed
 * ============================================================================ */

static inline eng_node_t *eng_block_node(const nmo_engine_block_t *block)
{
    return &NMO_ARRAY_DATA(eng_node_t, &block->engine->nodes)[block->node];
}

nmo_engine_t *nmo_engine_block_engine(const nmo_engine_block_t *block)
{
    return block->engine;
}

typedef struct isolated_input {
    nmo_guid_t type;
    const void *value;
    size_t size;
} isolated_input_t;

static eng_param_t *isolated_storage(nmo_engine_t *engine, const eng_node_t *parent,
                                      int32_t pin_index, nmo_guid_t type, size_t size)
{
    if (pin_index < 0 || (size_t)pin_index >= engine->params.count)
        return NULL;
    const eng_param_t *pin = &NMO_ARRAY_DATA(eng_param_t, &engine->params)[pin_index];
    if (pin->source < 0 || (size_t)pin->source >= engine->params.count || pin->shared ||
        !nmo_guid_equals(pin->type, type))
        return NULL;
    bool owned = false;
    for (uint32_t j = 0; j < parent->local_count; ++j)
        owned |= *eng_index(engine, parent->first_local + j) == pin->source;
    eng_param_t *value = &NMO_ARRAY_DATA(eng_param_t, &engine->params)[pin->source];
    return owned && value->kind == ENG_PARAM_LOCAL && !value->myself && value->operation < 0 &&
                   eng_param_value(engine, value)->size == size && nmo_guid_equals(value->type, type) ? value : NULL;
}

static nmo_status_t call_isolated(nmo_engine_block_t *block, const char *name,
                                  nmo_guid_t prototype, uint32_t version,
                                  const isolated_input_t *args, size_t argc,
                                  nmo_engine_entity_handle_t target)
{
    if (!block || !name || !*name)
        return NMO_ERR_INVALID_ARGUMENT;
    nmo_engine_t *engine = block->engine;
    int32_t owner = eng_block_node(block)->parent, selected = -1;
    if (owner < 0)
        return NMO_ERR_NOT_FOUND;
    const eng_node_t *parent = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[owner];
    for (uint32_t i = 0; i < parent->child_count; ++i) {
        int32_t index = *eng_index(engine, parent->first_child + i);
        const char *candidate = nmo_engine_object_name(engine, NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[index].id);
        if (!candidate || strcmp(name, candidate))
            continue;
        if (index == block->node || selected >= 0)
            return NMO_ERR_VALIDATION_FAILED;
        selected = index;
    }
    if (selected < 0)
        return NMO_ERR_NOT_FOUND;
    eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[selected];
    const uint32_t activity = CKBEHAVIOR_ACTIVE | CKBEHAVIOR_WAITSFORMESSAGE | ENG_NEXT_FRAME_FLAGS;
    if (!node->uses_function || !node->fn || node->version != version ||
        !nmo_guid_equals(node->prototype, prototype) || node->input_count != 1 ||
        node->output_count != 1 || node->pin_count != argc || node->pout_count || node->local_count ||
        (node->target >= 0) != (target.instance != 0) || node->child_count || node->link_count ||
        node->state.value || node->physics_binding || eng_node_in_stack(engine, selected) ||
        (eng_node_flags(engine, node) & activity))
        return NMO_ERR_VALIDATION_FAILED;
    int32_t in = *eng_index(engine, node->first_input), out = *eng_index(engine, node->first_output);
    if (in < 0 || out < 0 || eng_io_active(engine, in) || eng_io_active(engine, out))
        return NMO_ERR_VALIDATION_FAILED;
    if (parent->first_link > engine->links.count ||
        parent->link_count > engine->links.count - parent->first_link)
        return NMO_ERR_VALIDATION_FAILED;
    for (uint32_t i = 0; i < parent->link_count; ++i) {
        const eng_link_t *link = &NMO_ARRAY_DATA(eng_link_t, &engine->links)[parent->first_link + i];
        if (link->source == in || link->source == out || link->target == in || link->target == out)
            return NMO_ERR_VALIDATION_FAILED;
    }
    eng_param_t *storage[3];
    eng_param_t *target_value = NULL;
    nmo_object_id_t target_id = 0, previous = 0;
    if (target.instance) {
        target_id = nmo_engine_entity_resolve(engine, target);
        target_value = isolated_storage(engine, parent, node->target, CKPGUID_3DENTITY,
                                        sizeof(target_id));
        if (!target_id || !target_value)
            return NMO_ERR_VALIDATION_FAILED;
        memcpy(&previous, eng_param_value(engine, target_value)->data, sizeof(previous));
    }
    for (size_t i = 0; i < argc; ++i) {
        int32_t pin = *eng_index(engine, node->first_pin + (uint32_t)i);
        storage[i] = isolated_storage(engine, parent, pin, args[i].type, args[i].size);
        if (!storage[i] || storage[i] == target_value)
            return NMO_ERR_VALIDATION_FAILED;
        for (size_t j = 0; j < i; ++j)
            if (storage[j] == storage[i])
                return NMO_ERR_VALIDATION_FAILED;
    }
    int32_t target_source =
        target_value ? (int32_t)(target_value - NMO_ARRAY_DATA(eng_param_t, &engine->params)) : -1;
    void *values[3];
    for (size_t i = 0; i < argc; ++i) {
        values[i] = eng_param_bytes_mut(engine, storage[i]);
        if (!values[i]) return NMO_ERR_NOMEM;
    }
    void *target_data = target_value ? eng_param_bytes_mut(engine, target_value) : NULL;
    if (target_value && !target_data) return NMO_ERR_NOMEM;
    for (size_t i = 0; i < argc; ++i)
        memcpy(values[i], args[i].value, args[i].size);
    if (target_data) memcpy(target_data, &target_id, sizeof(target_id));
    for (size_t i = 0; i < argc; ++i) eng_trace_param_write(engine, storage[i]->id);
    if (target_value) eng_trace_param_write(engine, target_value->id);
    eng_set_io_active(engine, in, true);
    int result = eng_execute_behavior(engine, selected);
    if (target_source >= 0) {
        target_data = eng_param_bytes_mut(engine, &NMO_ARRAY_DATA(eng_param_t, &engine->params)[target_source]);
        if (target_data) {
            memcpy(target_data, &previous, sizeof(previous));
            eng_trace_param_write(engine, NMO_ARRAY_DATA(eng_param_t, &engine->params)[target_source].id);
        }
    }
    node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[selected];
    bool completed = result == NMO_ENGINE_BR_OK && eng_io_active(engine, out) &&
                     !eng_io_active(engine, in) && !(eng_node_flags(engine, node) & activity) &&
                     !node->state.value && !node->physics_binding;
    eng_set_io_active(engine, in, false);
    eng_set_io_active(engine, out, false);
    node->flags &= ~activity;
    eng_set_node_active(engine, selected, false);
    eng_set_node_wait_msg(engine, selected, false);
    if (target_source >= 0 && !target_data) return NMO_ERR_NOMEM;
    return completed ? NMO_OK : NMO_ERR_VALIDATION_FAILED;
}

nmo_status_t nmo_engine_block_call_isolated(nmo_engine_block_t *block, const char *name,
                                             nmo_guid_t prototype, uint32_t version,
                                             const int32_t *args, size_t argc)
{
    if (argc > 2 || (argc && !args))
        return NMO_ERR_INVALID_ARGUMENT;
    isolated_input_t inputs[2];
    for (size_t i = 0; i < argc; ++i)
        inputs[i] = (isolated_input_t){CKPGUID_INT, &args[i], sizeof(args[i])};
    return call_isolated(block, name, prototype, version, inputs, argc,
                         (nmo_engine_entity_handle_t){0});
}

nmo_status_t nmo_engine_block_call_transform(nmo_engine_block_t *block, const char *name,
                                             bool translate, nmo_engine_entity_handle_t target,
                                             const float vector[3])
{
    if (!target.instance || !vector || !isfinite(vector[0]) || !isfinite(vector[1]) ||
        !isfinite(vector[2]))
        return NMO_ERR_INVALID_ARGUMENT;
    nmo_guid_t guid = translate ? NMO_GUID(0x000d000du, 0x000d000du)
                                : NMO_GUID(0xe456e78au, 0x456789aau);
    const uint32_t version = 0x00010000u; /* Translate and Set Position catalog version 1.0. */
    const nmo_object_id_t world = 0;
    const int32_t hierarchy = 1;
    const isolated_input_t inputs[] = {
        {CKPGUID_VECTOR, vector, 3 * sizeof(*vector)},
        {CKPGUID_3DENTITY, &world, sizeof(world)},
        {CKPGUID_BOOL, &hierarchy, sizeof(hierarchy)}};
    return call_isolated(block, name, guid, version, inputs, 3, target);
}

nmo_object_id_t nmo_engine_block_id(const nmo_engine_block_t *block)
{
    return eng_block_node(block)->id;
}

nmo_guid_t nmo_engine_block_prototype(const nmo_engine_block_t *block)
{
    return block != NULL ? eng_block_node(block)->prototype : NMO_GUID_NULL;
}

nmo_object_id_t nmo_engine_block_owner(const nmo_engine_block_t *block)
{
    return eng_block_node(block)->owner;
}

uint32_t nmo_engine_block_version(const nmo_engine_block_t *block)
{
    return eng_block_node(block)->version;
}

void nmo_engine_block_set_version(nmo_engine_block_t *block, uint32_t version)
{
    if (block != NULL) {
        eng_bump_vm_epoch(block->engine);
        NMO_ARRAY_DATA(eng_node_t, &block->engine->nodes)[block->node].version = version;
    }
}

float nmo_engine_block_raw_delta_time(const nmo_engine_block_t *block)
{
    return block->engine->raw_delta;
}

float nmo_engine_block_delta_time(const nmo_engine_block_t *block)
{
    return block->engine->delta;
}

bool nmo_engine_block_frame_delta_ms(const nmo_engine_block_t *block, float *out)
{
    if (!block || !out || !block->engine->stepping)
        return false;
    *out = block->engine->delta;
    return true;
}

void *nmo_engine_block_user_data(const nmo_engine_block_t *block)
{
    const eng_node_t *node = eng_block_node(block);
    return node->block != NULL ? node->block->desc.user_data : NULL;
}

void nmo_engine_block_set_function(nmo_engine_block_t *block, nmo_engine_block_fn fn)
{
    nmo_engine_block_set_function_intrinsic(block, fn, 0, NMO_ENGINE_INTRINSIC_NONE);
}

void nmo_engine_block_set_function_intrinsic(nmo_engine_block_t *block, nmo_engine_block_fn fn,
                                              uint32_t caps, nmo_engine_block_intrinsic_t intrinsic)
{
    if (!block) return;
    eng_node_t *node = eng_block_node(block);
    node->fn = fn;
    node->intrinsic = fn && (unsigned)intrinsic <= NMO_ENGINE_INTRINSIC_INLINE_LISTENER ?
                      intrinsic : NMO_ENGINE_INTRINSIC_NONE;
    node->caps = fn ? caps & ENG_BLOCK_CAPS : 0;
    if (node->intrinsic == NMO_ENGINE_INTRINSIC_STATISTICS)
        block->engine->options.exec_flags &= ~NMO_ENGINE_EXEC_SKIP_COUNTERS;
    eng_bump_vm_epoch(block->engine);
}

void *nmo_engine_block_state(nmo_engine_block_t *block, size_t size)
{
    eng_node_t *node = eng_block_node(block);
    nmo_engine_t *engine = block->engine;
    if (!node->state.value && size) {
        void *data = nmo_alloc_zeroed_array(engine->world_allocator, 1, size, 0);
        if (!data) return NULL;
        if (!eng_blob_bind(engine, data, &node->state)) {
            nmo_free(engine->world_allocator, data);
            return NULL;
        }
        node->state_size = size;
        return data;
    }
    return size <= node->state_size ? eng_blob_resolve(engine, node->state) : NULL;
}

void *nmo_engine_block_value_state(nmo_engine_block_t *block, size_t size)
{
#ifdef NMO_COW_ENABLED
    bool fresh = !eng_block_node(block)->state.value;
#endif
    void *data = nmo_engine_block_state(block, size);
#ifdef NMO_COW_ENABLED
    if (fresh && data) eng_block_node(block)->state_portable = true;
#endif
    return data;
}

uint64_t nmo_engine_block_reset_generation(const nmo_engine_block_t *block)
{
    return eng_block_node(block)->reset_generation;
}

uint32_t eng_random_u15(nmo_engine_t *engine)
{
    /* ParameterOperations.dll imports MSVCRT.rand. Share its sequence with
     * block draws while keeping each engine's seed independent. */
    engine->random_state = engine->random_state * 214013u + 2531011u;
    return (engine->random_state >> 16) & 0x7fffu;
}

double nmo_engine_block_random(nmo_engine_block_t *block)
{
    return eng_random_u15(block->engine) / 32768.0;
}

void nmo_engine_block_emit_event(nmo_engine_block_t *block, nmo_engine_event_kind_t kind,
                                 nmo_object_id_t object_id, int32_t result)
{
    if (block == NULL) return;
    eng_emit(block->engine, kind, block->node, object_id, result);
}

/* ---- IOs ---- */

int nmo_engine_block_input_count(const nmo_engine_block_t *block)
{
    return (int)eng_block_node(block)->input_count;
}

int nmo_engine_block_output_count(const nmo_engine_block_t *block)
{
    return (int)eng_block_node(block)->output_count;
}

bool nmo_engine_block_is_input_active(const nmo_engine_block_t *block, int pos)
{
    const eng_io_t *io = eng_node_io(block->engine, eng_block_node(block), false, pos);
    return io != NULL && eng_io_active(block->engine, (uint32_t)(io - NMO_ARRAY_DATA(eng_io_t, &block->engine->ios)));
}

bool nmo_engine_block_is_output_active(const nmo_engine_block_t *block, int pos)
{
    const eng_io_t *io = eng_node_io(block->engine, eng_block_node(block), true, pos);
    return io != NULL && eng_io_active(block->engine, (uint32_t)(io - NMO_ARRAY_DATA(eng_io_t, &block->engine->ios)));
}

void nmo_engine_block_activate_input(nmo_engine_block_t *block, int pos, bool active)
{
    eng_io_t *io = eng_node_io(block->engine, eng_block_node(block), false, pos);
    if (io != NULL) {
        eng_set_io_active(block->engine, (uint32_t)(io - NMO_ARRAY_DATA(eng_io_t, &block->engine->ios)), active);
    }
}

void nmo_engine_block_activate_output(nmo_engine_block_t *block, int pos, bool active)
{
    eng_io_t *io = eng_node_io(block->engine, eng_block_node(block), true, pos);
    if (io != NULL) {
        eng_set_io_active(block->engine, (uint32_t)(io - NMO_ARRAY_DATA(eng_io_t, &block->engine->ios)), active);
    }
}

/* ---- Parameters ---- */

static eng_param_t *eng_block_pin(const nmo_engine_block_t *block, int pos)
{
    const eng_node_t *node = eng_block_node(block);
    return eng_node_param(block->engine, node->first_pin, node->pin_count, pos);
}

static eng_param_t *eng_block_pout(const nmo_engine_block_t *block, int pos)
{
    const eng_node_t *node = eng_block_node(block);
    return eng_node_param(block->engine, node->first_pout, node->pout_count, pos);
}

static eng_param_t *eng_block_local(const nmo_engine_block_t *block, int pos)
{
    const eng_node_t *node = eng_block_node(block);
    return eng_node_param(block->engine, node->first_local, node->local_count, pos);
}

size_t nmo_engine_block_output_parameter_size(const nmo_engine_block_t *block, int pos)
{
    const eng_param_t *param = eng_block_pout(block, pos);
    return param != NULL ? eng_param_value(block->engine, param)->size : 0u;
}

int nmo_engine_block_input_parameter_count(const nmo_engine_block_t *block)
{
    return (int)eng_block_node(block)->pin_count;
}

int nmo_engine_block_output_parameter_count(const nmo_engine_block_t *block)
{
    return (int)eng_block_node(block)->pout_count;
}

int nmo_engine_block_local_parameter_count(const nmo_engine_block_t *block)
{
    return (int)eng_block_node(block)->local_count;
}

nmo_guid_t nmo_engine_block_input_parameter_type(const nmo_engine_block_t *block, int pos)
{
    const eng_param_t *param = eng_block_pin(block, pos);
    return param != NULL ? param->type : NMO_GUID(0u, 0u);
}

nmo_guid_t nmo_engine_block_output_parameter_type(const nmo_engine_block_t *block, int pos)
{
    const eng_param_t *param = eng_block_pout(block, pos);
    return param != NULL ? param->type : NMO_GUID(0u, 0u);
}

nmo_status_t nmo_engine_block_set_input_parameter_type(nmo_engine_block_t *block,
                                                       int pos, nmo_guid_t type)
{
    if (block == NULL || pos < 0) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    return eng_block_retype_parameter(block, ENG_PARAM_INPUT, (uint32_t)pos, type, NULL)
               ? NMO_OK
               : NMO_ERR_NOT_FOUND;
}

bool nmo_engine_block_input_parameter_enabled(const nmo_engine_block_t *block, int pos)
{
    const eng_param_t *pin = block != NULL ? eng_block_pin(block, pos) : NULL;
    return pin == NULL || !pin->disabled;
}

void nmo_engine_block_enable_input_parameter(nmo_engine_block_t *block, int pos, bool enabled)
{
    eng_param_t *pin = block != NULL ? eng_block_pin(block, pos) : NULL;
    if (pin != NULL && pin->disabled == enabled) {
        pin->disabled = !enabled;
        eng_bump_vm_epoch(block->engine);
    }
}

void nmo_engine_block_enable_output_parameter(nmo_engine_block_t *block, int pos, bool enabled)
{
    eng_param_t *param = block != NULL ? eng_block_pout(block, pos) : NULL;
    if (param != NULL && param->disabled == enabled) {
        param->disabled = !enabled;
        eng_bump_vm_epoch(block->engine);
    }
}

/* Resolve the source and run its operation, as in GetRealSource followed by GetValue. */
static eng_param_t *eng_block_read_source(nmo_engine_block_t *block, int pos)
{
    nmo_engine_t *engine = block->engine;
    eng_param_t *source = eng_block_pin(block, pos);
    /* Most pins are one edge from a stored value. Shared input chains and
       array cells still need the cycle and liveness checks in the resolver. */
    if (source && source->kind == ENG_PARAM_INPUT && source->source >= 0) {
        eng_param_t *direct = &NMO_ARRAY_DATA(eng_param_t, &engine->params)[source->source];
        if (direct->kind != ENG_PARAM_INPUT && !direct->array_value && direct->operation < 0)
            return direct;
    }
    source = eng_param_real_source(engine, source);
    eng_param_update(engine, source);
    return source;
}

static nmo_status_t eng_copy_out(const nmo_engine_t *engine, const eng_param_t *param, void *buffer, size_t size)
{
    if (param == NULL || buffer == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    eng_value_t value = eng_param_view(engine, param);
    size_t n = value.size < size ? value.size : size;
    if (n == 4) memcpy(buffer, value.data, 4);
    else if (n == 16) memcpy(buffer, value.data, 16);
    else if (n) memcpy(buffer, value.data, n);
    return NMO_OK;
}

/* The dependency list and the decoded bytes share a host allocation.
   A decoder subscribes to the resolved slot, so writes through another
   pin invalidate all readers of the same source and no unrelated block. */
typedef struct eng_vm_decoded {
    nmo_engine_block_decode_fn decode;
    uint64_t inputs, locals, epoch;
    size_t size;
    uint32_t count;
    bool dirty;
    uint32_t control;
    uint64_t pulses;
    eng_vm_reader_t readers[];
} eng_vm_decoded_t;

bool eng_vm_reserve_readers(nmo_engine_t *e)
{
    eng_vm_host_t *h = e->vm_host;
    if (h->watched_count < e->params.count) {
        eng_vm_reader_t **next = nmo_alloc_zeroed_array(e->host_allocator, e->params.count,
                                                       sizeof(*next), _Alignof(eng_vm_reader_t *));
        if (!next) return false;
        if (h->watched_count) memcpy(next, h->watched, h->watched_count * sizeof(*next));
        nmo_free(e->host_allocator, h->watched);
        h->watched = next;
        h->watched_count = e->params.count;
    }
    return true;
}

void eng_vm_unwatch(nmo_engine_t *engine, eng_vm_reader_t *readers, uint32_t count)
{
    for (uint32_t i = 0; i < count; ++i) {
        eng_vm_reader_t *r = &readers[i];
        eng_vm_reader_t **head = &engine->vm_host->watched[r->slot];
        while (*head != r) head = &(*head)->next;
        *head = r->next;
    }
}

void eng_vm_release_decoder(nmo_engine_t *engine, eng_vm_inputs_t *map)
{
    eng_vm_decoded_t *d = map->decoded;
    if (!d) return;
    eng_vm_unwatch(engine, d->readers, d->count);
    map->decoded = NULL;
    nmo_free(engine->host_allocator, d);
}

static bool watch_parameters(const nmo_engine_block_t *b, const eng_vm_inputs_t *map,
                             uint64_t bits, bool local, uint32_t *slots, uint32_t *count)
{
    nmo_engine_t *e = b->engine;
    for (uint32_t i = 0; bits; bits >>= 1, ++i) {
        if (!(bits & 1)) continue;
        eng_param_h source;
        if (local) {
            const eng_param_t *p = eng_block_local(b, (int)i);
            if (!p || !p->slot_plus_one || p->value.payload) return false;
            source.idx = p->slot_plus_one - 1;
        } else {
            if (i >= map->count) return false;
            source = map->source[i];
            if (source.idx == ENG_HANDLE_NULL) {
                /* An unconnected input has no slot to watch. Its default
                   stays valid until a topology change drops this binding.
                   A failed fast binding alone is not enough: computed
                   inputs, arrays and shared chains still need resolution. */
                const eng_param_t *pin = eng_block_pin(b, (int)i);
                if (pin && pin->kind == ENG_PARAM_INPUT && pin->source < 0) continue;
                return false;
            }
        }
        if (source.idx >= e->params.count ||
            eng_param_size_tag(e, source) > sizeof(eng_param_hot_slot_t)) return false;
        slots[(*count)++] = source.idx;
    }
    return true;
}

static bool try_decode(nmo_engine_block_t *block, bool check_target, uint64_t inputs,
    uint64_t locals, nmo_engine_block_decode_fn decode, void *result, size_t size)
{
    if (!block || !decode || !result) return false;
    nmo_engine_t *e = block->engine;
    eng_vm_host_t *h = e->vm_host;
    eng_vm_inputs_t *map = h && h->vm_regs.sp && (uint32_t)block->node < h->slot_count
        ? h->vm_cache[block->node].inputs : NULL;
    if (!map || map->topology != h->topology_epoch || size > 256 || !size) return false;
    if (check_target && eng_block_node(block)->target >= 0 && map->target.idx == ENG_HANDLE_NULL) return false;
    eng_vm_decoded_t *d = map->decoded;
    uint64_t epoch = h->vm_epoch;
    if (d && d->epoch == epoch && d->inputs == inputs && d->locals == locals &&
        d->decode == decode && d->size == size) {
        if (ENG_UNLIKELY(d->dirty)) goto refresh;
        memcpy(result, d->readers + d->count, size);
        return true;
    }
    uint32_t slots[128], count = 0; /* two 64-bit masks */
    if (!watch_parameters(block, map, inputs, false, slots, &count) ||
        !watch_parameters(block, map, locals, true, slots, &count)) return false;
    if (!eng_vm_reserve_readers(e)) return false;
    d = nmo_alloc(e->host_allocator, sizeof(*d) + count * sizeof(*d->readers) + size,
                  _Alignof(eng_vm_decoded_t));
    if (!d) return false;
    eng_vm_release_decoder(e, map);
    map->decoded = d;
    *d = (eng_vm_decoded_t){.inputs = inputs, .locals = locals, .epoch = epoch, .size = size, .count = count};
    /* The control ports share the decoder's topology lifetime. Compile
       their membership once, but sample the world word on every resume. */
    const eng_node_t *node = eng_block_node(block);
    for (uint32_t i = 0; i < node->input_count; ++i) {
        uint32_t io = (uint32_t)*eng_index(e, node->first_input + i);
        if (i == 0) d->control = io;
        if (io >= e->ios.count || (io >> 6) != (d->control >> 6)) {
            d->pulses = 0;
            break;
        }
        d->pulses |= UINT64_C(1) << (io & 63);
    }
    for (uint32_t i = 0; i < count; ++i) {
        eng_vm_reader_t **head = &h->watched[slots[i]];
        d->readers[i] = (eng_vm_reader_t){*head, &d->dirty, slots[i]};
        *head = &d->readers[i];
    }
refresh:
    d->decode = NULL;
    d->dirty = false;
    decode(block, result);
    if (h->vm_epoch != epoch || map->decoded != d) return true;
    d->decode = decode;
    memcpy(d->readers + d->count, result, size);
    return true;
}

bool nmo_engine_block_try_decode_parameters(nmo_engine_block_t *block, uint64_t inputs,
    uint64_t locals, nmo_engine_block_decode_fn decode, void *result, size_t size)
{
    return try_decode(block, true, inputs, locals, decode, result, size);
}

bool nmo_engine_block_resume_parameters(const nmo_engine_block_t *block, uint64_t inputs,
    uint64_t locals, nmo_engine_block_decode_fn decode, void *result, size_t size)
{
    if (!block || !decode || !result) return false;
    nmo_engine_t *e = block->engine;
    const eng_vm_host_t *host = e->vm_host;
    if (!host || !host->vm_regs.sp || (uint32_t)block->node >= host->slot_count) return false;
    const eng_vm_inputs_t *map = host->vm_cache[block->node].inputs;
    if (!map || map->topology != host->topology_epoch) return false;
    const eng_vm_decoded_t *d = map->decoded;
    if (!d || d->epoch != host->vm_epoch || d->dirty || d->decode != decode ||
        d->size != size || d->inputs != inputs || d->locals != locals) return false;
    const eng_node_t *n = eng_block_node(block);
    if (n->target >= 0 && map->target.idx == ENG_HANDLE_NULL) return false;
    if (d->pulses) {
        if (eng_bitmap_word(&e->hot.io_active_bits, d->control) & d->pulses) return false;
    } else {
        for (uint32_t i = 0; i < n->input_count; ++i) {
            uint32_t id = (uint32_t)*eng_index(e, n->first_input + i);
            if (id >= e->ios.count || eng_io_active(e, id)) return false;
        }
    }
    memcpy(result, d->readers + d->count, size);
    return true;
}

void nmo_engine_block_decode_parameters(nmo_engine_block_t *block, uint64_t inputs,
    uint64_t locals, nmo_engine_block_decode_fn decode, void *result, size_t size)
{
    if (block && decode && result &&
        !try_decode(block, false, inputs, locals, decode, result, size))
        decode(block, result);
}

bool nmo_engine_block_try_read_inputs(const nmo_engine_block_t *block, uint32_t first,
                                      uint32_t count, size_t width, void *scratch)
{
    if (!block || !scratch || (width != 4 && width != 16)) return false;
    const nmo_engine_t *e = block->engine;
    const eng_vm_host_t *h = e->vm_host;
    if (!h || !h->vm_regs.sp || (uint32_t)block->node >= h->slot_count) return false;
    eng_vm_inputs_t *map = h->vm_cache[block->node].inputs;
    if (!map || map->topology != h->topology_epoch || first >= map->count ||
        count > map->count - first) return false;
    /* Resize and restore invalidate these derived masks. The slots themselves
       are read from the live world on every call, including repeated sources. */
    _Static_assert(ENG_VM_MAX_BOUND_INPUTS <= 64, "bound input mask capacity");
    if (ENG_UNLIKELY(map->widths_epoch != h->vm_epoch)) {
        map->words = map->vectors = 0;
        for (uint32_t j = 0; j < map->count; ++j) {
            eng_param_h src = map->source[j];
            if (src.idx == ENG_HANDLE_NULL) continue;
            uint8_t size = eng_param_size_tag(e, src);
            if (size == 4) map->words |= UINT64_C(1) << j;
            if (size == 16) map->vectors |= UINT64_C(1) << j;
        }
        map->widths_epoch = h->vm_epoch;
    }
    uint64_t bits = width == 4 ? map->words : map->vectors;
    uint64_t need = count == 64 ? UINT64_MAX : ((UINT64_C(1) << count) - 1) << first;
    if ((bits & need) != need) return false;
    /* Only the gaps after the first pin matter. Split linear spans at page
       boundaries so no borrow can cross a world allocation. */
    if (width == 4 && count >= 8 &&
#ifdef NMO_COW_ENABLED
        !e->param_delta &&
#endif
        ((map->contiguous | (UINT64_C(1) << first)) & need) == need) {
        uint32_t slot = map->source[first].idx;
        size_t page_size = 1u << ENG_HOT_PAGE_SHIFT;
        uint8_t *dst = scratch;
        while (count) {
            uint32_t n = (uint32_t)(page_size - (slot & (page_size - 1)));
            if (n > count) n = count;
            const eng_param_hot_slot_t *page = eng_param_slot_ro(e, slot);
            for (uint32_t j = 0; j < n; ++j) memcpy(dst + j * 4, &page[j], 4);
            dst += n * 4;
            slot += n;
            count -= n;
        }
        return true;
    }
    for (uint32_t i = 0; i < count; ++i) {
        eng_param_h src = map->source[first + i];
        const void *value = eng_param_slot_ro(e, src.idx);
        if (width == 4) memcpy((uint8_t *)scratch + i * 4, value, 4);
        else memcpy((uint8_t *)scratch + i * 16, value, 16);
    }
    return true;
}

nmo_status_t nmo_engine_block_get_input_value(nmo_engine_block_t *block, int pos, void *buffer,
                                              size_t size)
{
    nmo_engine_t *e = block->engine;
    eng_vm_host_t *h = e->vm_host;
    /* Direct region restores are reconciled on VM entry. Reads made outside
       a running program always go through the ordinary source resolver. */
    if (h && (uint32_t)block->node < h->slot_count) {
        const eng_vm_inputs_t *map = h->vm_cache[block->node].inputs;
        if (map && h->vm_regs.sp && (uint32_t)pos < map->count && map->topology == h->topology_epoch && buffer) {
            eng_param_h src = map->source[pos];
            if (src.idx != ENG_HANDLE_NULL && (size == 4 || size == 16) && eng_param_size_tag(e, src) == size) {
                if (size == 4) memcpy(buffer, eng_param_slot_ro(e, src.idx), 4);
                else memcpy(buffer, eng_param_slot_ro(e, src.idx), 16);
                return NMO_OK;
            }
        }
    }
    return eng_copy_out(block->engine, eng_block_read_source(block, pos), buffer, size);
}

const void *nmo_engine_block_input_data(nmo_engine_block_t *block, int pos, size_t *out_size)
{
    eng_param_t *source = eng_block_read_source(block, pos);
    if (out_size != NULL) {
        *out_size = source != NULL ? eng_param_value(block->engine, source)->size : 0u;
    }
    return source != NULL ? eng_param_value(block->engine, source)->data : NULL;
}

nmo_object_id_t nmo_engine_block_input_source(nmo_engine_block_t *block, int pos)
{
    if (block == NULL) return 0;
    const eng_param_t *source = eng_param_real_source(block->engine, eng_block_pin(block, pos));
    return source != NULL ? source->id : 0;
}

nmo_status_t nmo_engine_block_set_input_source_value(nmo_engine_block_t *block, int pos,
    const void *value, size_t size)
{
    if (block == NULL || (size != 0 && value == NULL)) return NMO_ERR_INVALID_ARGUMENT;
    eng_param_t *source = eng_param_real_source(block->engine, eng_block_pin(block, pos));
    return source != NULL ? eng_param_write(block->engine, source, value, size) : NMO_ERR_NOT_FOUND;
}

nmo_object_id_t nmo_engine_block_read_input_source(nmo_engine_block_t *block, int pos)
{
    if (block == NULL) return 0;
    eng_param_t *source = eng_param_real_source(block->engine, eng_block_pin(block, pos));
    if (source == NULL) return 0;
    nmo_object_id_t id = source->id;
    eng_param_update(block->engine, source);
    return id;
}

nmo_status_t nmo_engine_block_get_output_value(const nmo_engine_block_t *block, int pos,
                                               void *buffer, size_t size)
{
    return eng_copy_out(block->engine, eng_block_pout(block, pos), buffer, size);
}

const void *nmo_engine_block_output_data(const nmo_engine_block_t *block, int pos, size_t *size)
{
    const eng_param_t *param = block != NULL ? eng_block_pout(block, pos) : NULL;
    if (size != NULL) *size = param != NULL ? eng_param_value(block->engine, param)->size : 0;
    return param != NULL ? eng_param_value(block->engine, param)->data : NULL;
}

nmo_status_t nmo_engine_block_clear_output(nmo_engine_block_t *block, int pos)
{
    if (block == NULL) return NMO_ERR_INVALID_ARGUMENT;
    return eng_param_clear(block->engine, eng_block_pout(block, pos));
}

bool nmo_engine_block_match_output_parameter(nmo_engine_block_t *block, int output, int input)
{
    if (block == NULL || output < 0) return false;
    const eng_param_t *pin = eng_block_pin(block, input);
    if (pin == NULL) return true;
    const eng_param_t *out = eng_block_pout(block, output);
    if (out != NULL && nmo_guid_equals(out->type, pin->type)) return true;
    const char *name = nmo_engine_object_name(block->engine, pin->id);
    return out != NULL ? eng_block_retype_parameter(block, ENG_PARAM_OUTPUT, (uint32_t)output, pin->type, name)
                       : eng_block_append_parameter(block, ENG_PARAM_OUTPUT, pin->type, name);
}

nmo_status_t nmo_engine_block_set_output_value(nmo_engine_block_t *block, int pos,
                                               const void *data, size_t size)
{
    eng_param_t *param = eng_block_pout(block, pos);
    return param != NULL ? eng_param_write(block->engine, param, data, size) : NMO_ERR_NOT_FOUND;
}

nmo_status_t nmo_engine_block_copy_input_to_output(nmo_engine_block_t *block, int in_pos,
                                                   int out_pos)
{
    eng_param_t *dest = eng_block_pout(block, out_pos);
    eng_param_t *source = eng_param_real_source(block->engine, eng_block_pin(block, in_pos));
    if (dest == NULL || source == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    return eng_param_copy(block->engine, dest, source, true);
}

bool nmo_engine_block_local_is_setting(const nmo_engine_block_t *block, int pos)
{
    const eng_param_t *param = eng_block_local(block, pos);
    return param != NULL && param->setting;
}

nmo_status_t nmo_engine_block_get_local_value(const nmo_engine_block_t *block, int pos,
                                              void *buffer, size_t size)
{
    const eng_param_t *param = eng_block_local(block, pos);
    if (size == 4 && buffer && param && param->value.size == 4 && param->slot_plus_one && !param->value.payload) {
        memcpy(buffer, eng_param_slot_ro(block->engine, param->slot_plus_one - 1u), 4);
        return NMO_OK;
    }
    return eng_copy_out(block->engine, param, buffer, size);
}

nmo_object_id_t nmo_engine_block_local_parameter_id(const nmo_engine_block_t *block, int pos)
{
    const eng_param_t *local = block != NULL ? eng_block_local(block, pos) : NULL;
    return local != NULL ? local->id : 0;
}

nmo_status_t nmo_engine_block_read_input_fields_checked(
    nmo_engine_block_t *block, int pos, nmo_guid_t type, int32_t *fields, uint32_t count)
{
    if (!block || !fields) return NMO_ERR_INVALID_ARGUMENT;
    if (pos < 0 || pos >= nmo_engine_block_input_parameter_count(block)) return NMO_ERR_NOT_FOUND;
    eng_param_t *source = eng_block_read_source(block, pos);
    if (!source || !eng_param_value(block->engine, source)->data) return NMO_ERR_NOT_FOUND;
    if (!nmo_guid_is_null(type) && !nmo_guid_equals(type, source->type)) return NMO_ERR_INVALID_ARGUMENT;
    bool handled;
    nmo_status_t status = eng_read_struct_words(block->engine, source, fields, count, &handled);
    if (handled || status != NMO_OK) return status;
    for (uint32_t i = 0; i < count; ++i) {
        eng_struct_field(block->engine, source->id, eng_param_value(block->engine, source)->data,
                         eng_param_value(block->engine, source)->size, i, &fields[i]);
    }
    return NMO_OK;
}

void nmo_engine_block_read_input_fields(nmo_engine_block_t *block, int pos, nmo_guid_t type,
                                       int32_t *fields, uint32_t count)
{
    (void)nmo_engine_block_read_input_fields_checked(block, pos, type, fields, count);
}

const void *nmo_engine_block_local_data(const nmo_engine_block_t *block, int pos, size_t *size,
                                       nmo_guid_t *type)
{
    const eng_param_t *param = eng_block_local(block, pos);
    if (size)
        *size = param ? eng_param_value(block->engine, param)->size : 0;
    if (type)
        *type = param ? param->type : NMO_GUID_NULL;
    return param && param->kind == ENG_PARAM_LOCAL && !param->myself ? eng_param_value(block->engine, param)->data : NULL;
}

nmo_status_t nmo_engine_block_set_local_bytes(nmo_engine_block_t *block, int pos,
                                              size_t offset, const void *data, size_t size)
{
    eng_param_t *param = eng_block_local(block, pos);
    if (param == NULL || param->kind != ENG_PARAM_LOCAL || param->myself)
        return NMO_ERR_NOT_FOUND;
    if ((data == NULL && size != 0) || offset > eng_param_value(block->engine, param)->size || size > eng_param_value(block->engine, param)->size - offset)
        return NMO_ERR_INVALID_ARGUMENT;
    if (size != 0) {
        uint8_t *dst = eng_param_bytes_mut(block->engine, param);
        if (!dst) return NMO_ERR_NOMEM;
        memmove(dst + offset, data, size);
    }
    eng_trace_param_write(block->engine, param->id);
    return NMO_OK;
}

nmo_status_t nmo_engine_block_clear_local(nmo_engine_block_t *block, int pos)
{
    return block ? eng_param_clear(block->engine, eng_block_local(block, pos)) : NMO_ERR_INVALID_ARGUMENT;
}

nmo_status_t nmo_engine_block_set_local_value(nmo_engine_block_t *block, int pos,
                                              const void *data, size_t size)
{
    eng_param_t *param = eng_block_local(block, pos);
    /* An ordinary local has no DataChanged fan-out. An identical store
       must not dirty its readers. Keep output and variable-size writes
       on the publishing path, even if their source bytes are unchanged. */
    if (param && param->kind == ENG_PARAM_LOCAL && !param->myself && data &&
        (size == 4 || size == 12) && param->value.size == size &&
        param->slot_plus_one && !param->value.payload && !param->array_value && !param->deletion_shortcuts.value) {
        eng_param_h slot = {param->slot_plus_one - 1u};
        nmo_engine_t *e = block->engine;
        if (size == 4) {
            uint32_t word;
            memcpy(&word, data, 4);
            if (eng_param_load_u32_fast(e, slot) != word) {
                void *dst = eng_param_slot_mut(e, slot.idx);
                if (!dst) return NMO_ERR_NOMEM;
                memcpy(dst, &word, 4);
            }
        } else if (memcmp(data, eng_param_slot_ro(e, slot.idx), 12)) {
            void *dst = eng_param_slot_mut(e, slot.idx);
            if (!dst) return NMO_ERR_NOMEM;
            memmove(dst, data, 12);
        }
        eng_trace_param_write(e, param->id);
        return NMO_OK;
    }
    return param != NULL ? eng_param_write(block->engine, param, data, size) : NMO_ERR_NOT_FOUND;
}

nmo_object_id_t nmo_engine_block_get_input_object(nmo_engine_block_t *block, int pos)
{
    uint32_t id = 0;
    nmo_engine_block_get_input_value(block, pos, &id, sizeof(id));
    return (nmo_object_id_t)id;
}

nmo_object_id_t nmo_engine_block_target(nmo_engine_block_t *block)
{
    const eng_node_t *node = eng_block_node(block);
    if (node->target < 0) {
        return node->owner;
    }
    nmo_engine_t *e = block->engine;
    eng_vm_host_t *h = e->vm_host;
    eng_vm_inputs_t *map = h && h->vm_regs.sp && (uint32_t)block->node < h->slot_count
        ? h->vm_cache[block->node].inputs : NULL;
    if (map && map->topology == h->topology_epoch && map->target.idx != ENG_HANDLE_NULL &&
        eng_param_size_tag(e, map->target) == sizeof(uint32_t)) {
        uint32_t id = eng_param_load_u32_fast(e, map->target);
        const eng_param_t *pin = &NMO_ARRAY_DATA(eng_param_t, &e->params)[node->target];
        int32_t required = pin->type_desc ? (int32_t)pin->type_desc->object_class_id : 0;
        if (required <= 0) return id;
        /* Only cache the subclass relation. Destruction, restore and writes
           through aliases can change the object without changing the plan. */
        nmo_class_id_t actual = nmo_world_class(e->world, id);
        if (!actual) return 0;
        if (map->accepted != actual || map->required != (nmo_class_id_t)required ||
            map->registry_version != e->types->registry_version) {
            if (!nmo_type_registry_is_class_derived_from(e->types, actual, (uint32_t)required)) return 0;
            map->accepted = actual;
            map->required = (nmo_class_id_t)required;
            map->registry_version = e->types->registry_version;
        }
        return id;
    }
    eng_param_t *source =
        eng_param_real_source(block->engine, &NMO_ARRAY_DATA(eng_param_t, &block->engine->params)[node->target]);
    eng_param_update(block->engine, source);
    uint32_t id = 0;
    if (source != NULL && eng_param_value(block->engine, source)->size >= sizeof(id)) {
        memcpy(&id, eng_param_value(block->engine, source)->data, sizeof(id));
    }
    /* CKBehavior::GetTarget: none when the object is not of the target parameter's class */
    const eng_param_t *param = &NMO_ARRAY_DATA(eng_param_t, &block->engine->params)[node->target];
    int32_t class_id = param->type_desc != NULL ? (int32_t)param->type_desc->object_class_id : 0;
    if (class_id > 0) {
        nmo_class_id_t actual = nmo_world_class(block->engine->world, (nmo_object_id_t)id);
        if (!actual || !nmo_type_registry_is_class_derived_from(block->engine->types, actual, (uint32_t)class_id)) {
            return 0;
        }
    }
    return (nmo_object_id_t)id;
}

static int32_t eng_block_entity(const nmo_engine_block_t *block, nmo_object_id_t entity_id)
{
    return block != NULL ? eng_entity_index(block->engine, entity_id) : -1;
}

static int32_t eng_block_reference(const nmo_engine_block_t *block,
                                   nmo_object_id_t reference_id)
{
    return reference_id != 0 ? eng_block_entity(block, reference_id) : -1;
}

nmo_status_t nmo_engine_block_entity_position(nmo_engine_block_t *block,
                                              nmo_object_id_t entity_id,
                                              nmo_object_id_t reference_id,
                                              float out_position[3])
{
    if (block == NULL || out_position == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    int32_t entity = eng_block_entity(block, entity_id);
    if (entity < 0) {
        return NMO_ERR_NOT_FOUND;
    }
    eng_vector_t position = eng_entity_position(block->engine, entity,
                                                eng_block_reference(block, reference_id));
    out_position[0] = position.x;
    out_position[1] = position.y;
    out_position[2] = position.z;
    return NMO_OK;
}

nmo_status_t nmo_engine_block_entity_point_to_world(nmo_engine_block_t *block,
                                                    nmo_object_id_t entity_id,
                                                    const float point[3],
                                                    float out_position[3])
{
    if (block == NULL || point == NULL || out_position == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    int32_t entity = eng_block_entity(block, entity_id);
    if (entity < 0) {
        memcpy(out_position, point, 3u * sizeof(float));
        return NMO_OK;
    }
    const eng_vector_t source = {point[0], point[1], point[2]};
    eng_vector_t position;
    eng_entity_transform(block->engine, entity, &position, &source, -1);
    out_position[0] = position.x;
    out_position[1] = position.y;
    out_position[2] = position.z;
    return NMO_OK;
}

nmo_status_t nmo_engine_block_entity_quaternion(nmo_engine_block_t *block,
                                                nmo_object_id_t entity_id,
                                                nmo_object_id_t reference_id,
                                                nmo_quaternion_t *out_quaternion)
{
    if (block == NULL || out_quaternion == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    int32_t entity = eng_block_entity(block, entity_id);
    if (entity < 0) {
        return NMO_ERR_NOT_FOUND;
    }
    return eng_entity_quaternion(block->engine, entity, out_quaternion,
                                 eng_block_reference(block, reference_id))
               ? NMO_OK
               : NMO_ERR_INVALID_STATE;
}

nmo_status_t nmo_engine_block_entity_scale(nmo_engine_block_t *block,
                                           nmo_object_id_t entity_id,
                                           bool local_space,
                                           float out_scale[3])
{
    if (block == NULL || out_scale == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    int32_t entity = eng_block_entity(block, entity_id);
    if (entity < 0) {
        return NMO_ERR_NOT_FOUND;
    }
    eng_vector_t scale = eng_entity_scale(block->engine, entity, local_space);
    out_scale[0] = scale.x;
    out_scale[1] = scale.y;
    out_scale[2] = scale.z;
    return NMO_OK;
}

nmo_status_t nmo_engine_block_set_entity_position(nmo_engine_block_t *block,
                                                  nmo_object_id_t entity_id,
                                                  nmo_object_id_t reference_id,
                                                  const float position[3],
                                                  bool keep_children)
{
    if (block == NULL || position == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    int32_t entity = eng_block_entity(block, entity_id);
    if (entity < 0) {
        return NMO_ERR_NOT_FOUND;
    }
    const eng_vector_t value = {position[0], position[1], position[2]};
    eng_entity_set_position(block->engine, entity, &value,
                            eng_block_reference(block, reference_id), keep_children);
    return NMO_OK;
}

nmo_status_t nmo_engine_block_translate_entity(nmo_engine_block_t *block,
                                               nmo_object_id_t entity_id,
                                               nmo_object_id_t reference_id,
                                               const float vector[3],
                                               bool keep_children)
{
    if (block == NULL || vector == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    int32_t entity = eng_block_entity(block, entity_id);
    if (entity < 0) {
        return NMO_ERR_NOT_FOUND;
    }
    const eng_vector_t value = {vector[0], vector[1], vector[2]};
    eng_entity_translate(block->engine, entity, &value,
                         eng_block_reference(block, reference_id), keep_children);
    return NMO_OK;
}

nmo_status_t nmo_engine_block_set_entity_quaternion(nmo_engine_block_t *block,
                                                    nmo_object_id_t entity_id,
                                                    nmo_object_id_t reference_id,
                                                    const nmo_quaternion_t *quaternion,
                                                    bool keep_children,
                                                    bool keep_scale)
{
    if (block == NULL || quaternion == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    int32_t entity = eng_block_entity(block, entity_id);
    if (entity < 0) {
        return NMO_ERR_NOT_FOUND;
    }
    return eng_entity_set_quaternion(block->engine, entity, quaternion,
                                     eng_block_reference(block, reference_id), keep_children,
                                     keep_scale)
               ? NMO_OK
               : NMO_ERR_INVALID_STATE;
}

nmo_status_t nmo_engine_block_set_entity_scale(nmo_engine_block_t *block,
                                               nmo_object_id_t entity_id,
                                               const float scale[3],
                                               bool keep_children,
                                               bool local_space)
{
    if (block == NULL || scale == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    int32_t entity = eng_block_entity(block, entity_id);
    if (entity < 0) {
        return NMO_ERR_NOT_FOUND;
    }
    const eng_vector_t value = {scale[0], scale[1], scale[2]};
    eng_entity_set_scale(block->engine, entity, &value, keep_children, local_space);
    return NMO_OK;
}

nmo_status_t nmo_engine_block_set_entity_matrix(nmo_engine_block_t *block,
                                                nmo_object_id_t entity_id,
                                                const float matrix[16],
                                                bool keep_children,
                                                bool local_space)
{
    if (block == NULL || matrix == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    int32_t entity = eng_block_entity(block, entity_id);
    if (entity < 0) {
        return NMO_ERR_NOT_FOUND;
    }
    eng_matrix_t value;
    memcpy(value.m, matrix, sizeof(value.m));
    if (local_space) {
        eng_entity_set_local_matrix(block->engine, entity, &value, keep_children);
    } else {
        eng_entity_set_world_matrix(block->engine, entity, &value, keep_children);
    }
    return NMO_OK;
}

nmo_status_t nmo_engine_block_set_entity_parent(nmo_engine_block_t *block,
    nmo_object_id_t entity, nmo_object_id_t parent)
{
    int32_t index = eng_block_entity(block, entity);
    if (index < 0) return NMO_ERR_NOT_FOUND;
    return eng_entity_set_parent(block->engine, index, eng_block_reference(block, parent), true)
        ? NMO_OK : NMO_ERR_INVALID_STATE;
}

nmo_status_t nmo_engine_block_scale_entity(nmo_engine_block_t *block,
    nmo_object_id_t entity, const nmo_vector_t *factors, bool keep_children)
{
    if (factors == NULL) return NMO_ERR_INVALID_ARGUMENT;
    int32_t index = eng_block_entity(block, entity);
    if (index < 0) return NMO_ERR_NOT_FOUND;
    eng_entity_add_scale(block->engine, index, factors, keep_children, true);
    return NMO_OK;
}

nmo_status_t nmo_engine_block_rotate_entity(nmo_engine_block_t *block,
    nmo_object_id_t entity, nmo_object_id_t reference, const nmo_vector_t *axis,
    float angle, bool keep_children)
{
    if (axis == NULL) return NMO_ERR_INVALID_ARGUMENT;
    int32_t index = eng_block_entity(block, entity);
    if (index < 0) return NMO_ERR_NOT_FOUND;
    eng_entity_rotate(block->engine, index, axis, angle, eng_block_reference(block, reference),
                      keep_children);
    return NMO_OK;
}

nmo_status_t nmo_engine_block_entity_orientation(nmo_engine_block_t *block,
    nmo_object_id_t entity, nmo_vector_t axes[3])
{
    if (axes == NULL) return NMO_ERR_INVALID_ARGUMENT;
    int32_t index = eng_block_entity(block, entity);
    if (index < 0) return NMO_ERR_NOT_FOUND;
    eng_entity_orientation(block->engine, index, &axes[2], &axes[1], &axes[0], -1);
    return NMO_OK;
}

nmo_status_t nmo_engine_block_set_entity_orientation(nmo_engine_block_t *block,
    nmo_object_id_t entity, nmo_object_id_t reference, const nmo_vector_t axes[3],
    bool keep_children)
{
    if (axes == NULL) return NMO_ERR_INVALID_ARGUMENT;
    int32_t index = eng_block_entity(block, entity);
    if (index < 0) return NMO_ERR_NOT_FOUND;
    eng_entity_set_orientation(block->engine, index, &axes[2], &axes[1], &axes[0],
                               eng_block_reference(block, reference), keep_children);
    return NMO_OK;
}

nmo_status_t nmo_engine_block_set_entity_direction_up(nmo_engine_block_t *block,
    nmo_object_id_t entity, nmo_object_id_t reference, const nmo_vector_t *direction,
    const nmo_vector_t *up, bool keep_children)
{
    if (direction == NULL || up == NULL) return NMO_ERR_INVALID_ARGUMENT;
    int32_t index = eng_block_entity(block, entity);
    if (index < 0) return NMO_ERR_NOT_FOUND;
    eng_entity_set_orientation(block->engine, index, direction, up, NULL,
                               eng_block_reference(block, reference), keep_children);
    return NMO_OK;
}

nmo_status_t nmo_engine_block_look_at(nmo_engine_block_t *block,
    nmo_object_id_t entity, nmo_object_id_t reference, const nmo_vector_t *point,
    bool keep_children)
{
    if (point == NULL) return NMO_ERR_INVALID_ARGUMENT;
    int32_t index = eng_block_entity(block, entity);
    if (index < 0) return NMO_ERR_NOT_FOUND;
    eng_entity_look_at(block->engine, index, point, eng_block_reference(block, reference),
                       keep_children);
    return NMO_OK;
}

nmo_status_t nmo_engine_block_set_entity_quaternion_unchecked(nmo_engine_block_t *block,
    nmo_object_id_t entity, nmo_object_id_t reference, const nmo_quaternion_t *quaternion,
    bool keep_children, bool keep_scale)
{
    if (quaternion == NULL) return NMO_ERR_INVALID_ARGUMENT;
    int32_t index = eng_block_entity(block, entity);
    if (index < 0) return NMO_ERR_NOT_FOUND;
    eng_entity_set_quaternion_unchecked(block->engine, index, quaternion,
        eng_block_reference(block, reference), keep_children, keep_scale);
    return NMO_OK;
}

/* ---- Messages ---- */

nmo_status_t nmo_engine_block_register_wait(nmo_engine_block_t *block, int32_t type,
                                            int output_pos, nmo_object_id_t object)
{
    return eng_register_wait(block->engine, type, block->node, output_pos, object);
}

void nmo_engine_block_unregister_wait(nmo_engine_block_t *block, int32_t type, int output_pos)
{
    eng_unregister_wait(block->engine, type, block->node, output_pos);
}

nmo_status_t nmo_engine_block_send_message(nmo_engine_block_t *block, int32_t type,
                                           nmo_object_id_t recipient, nmo_object_id_t sender)
{
    eng_message_t message = {.type = type, .sending = ENG_MESSAGE_SINGLE, .sender = sender,
                             .recipient = recipient, .sent_by = block->node};
    return eng_send(block->engine, &message);
}

nmo_status_t nmo_engine_block_broadcast_message(nmo_engine_block_t *block, int32_t type,
                                                nmo_class_id_t class_id, nmo_object_id_t sender)
{
    eng_message_t message = {.type = type, .sending = ENG_MESSAGE_BROADCAST, .sender = sender,
                             .broadcast_cid = class_id, .sent_by = block->node};
    return eng_send(block->engine, &message);
}

int nmo_engine_block_last_frame_message_count(const nmo_engine_block_t *block,
                                              nmo_object_id_t object)
{
    int count = 0;
    for (size_t i = 0; i < block->engine->messages.received.count; i++) {
        count += NMO_ARRAY_DATA(eng_received_t, &block->engine->messages.received)[i].object == object;
    }
    return count;
}

int32_t nmo_engine_block_last_frame_message_type(const nmo_engine_block_t *block,
                                                 nmo_object_id_t object, int pos)
{
    for (size_t i = 0; pos >= 0 && i < block->engine->messages.received.count; i++) {
        const eng_received_t *r = &NMO_ARRAY_DATA(eng_received_t, &block->engine->messages.received)[i];
        if (r->object == object && pos-- == 0) {
            return r->type;
        }
    }
    return -1;
}

nmo_status_t nmo_engine_block_execute_operation(nmo_engine_block_t *block)
{
    if (block == NULL) return NMO_ERR_INVALID_ARGUMENT;
    nmo_guid_t operation = eng_block_node(block)->op_guid;
    if (nmo_guid_is_null(operation)) return NMO_ERR_NOT_FOUND;
    /* A block invokes the bound function without prechecking operand sources. */
    return eng_operation_execute(block->engine, operation, eng_block_pin(block, 0),
        eng_block_pin(block, 1), eng_block_pout(block, 0), false);
}

nmo_guid_t nmo_engine_block_read_parameter_type(nmo_engine_block_t *block, int pos)
{
    if (block == NULL) return NMO_GUID_NULL;
    nmo_guid_t type = nmo_engine_block_input_parameter_type(block, pos);
    if (!nmo_guid_equals(type, CKPGUID_PARAMETERTYPE)) return type;
    size_t size = 0;
    const void *data = nmo_engine_block_input_data(block, pos, &size);
    type = NMO_GUID_NULL;
    if (data != NULL && size == sizeof(nmo_type_id_t)) {
        nmo_type_id_t id;
        memcpy(&id, data, sizeof(id));
        const nmo_type_descriptor_t *descriptor = nmo_type_registry_get_by_id(block->engine->types, id);
        if (descriptor != NULL) type = descriptor->guid;
    } else if (data != NULL && size == sizeof(type)) {
        /* Hosts may set a stable GUID directly. */
        memcpy(&type, data, sizeof(type));
    }
    return type;
}

static nmo_vector_t vector_toward(const nmo_vector_t *from, const nmo_vector_t *to, float speed)
{
    nmo_vector_t v = {from->x + speed * (to->x - from->x), from->y + speed * (to->y - from->y),
                      from->z + speed * (to->z - from->z)};
    return v;
}

nmo_vector_t nmo_engine_block_orient_entity(nmo_engine_block_t *b, nmo_object_id_t entity,
                                   nmo_vector_t dir, int32_t dir_mode, float roll,
                                   nmo_vector_t up, float speed, bool keep)
{
    float scale[3];
    if (nmo_engine_block_entity_scale(b, entity, true, scale) != NMO_OK) return up;
    if ((dir_mode & 1) == 0) {
        dir.x = -dir.x, dir.y = -dir.y, dir.z = -dir.z;
    }
    up.x *= 0.5f;
    up.z *= 0.5f;
    nmo_vector_t current[3] = {0};
    nmo_engine_block_entity_orientation(b, entity, current);
    nmo_vector_t right;
    switch (dir_mode) {
    case 5: /* Z */
    case 6: /* -Z */
        if (up.x > 1.5f) {
            up = current[1];
        }
        dir = vector_toward(&current[2], &dir, speed);
        right = nmo_vector_cross(&up, &dir);
        up = nmo_vector_cross(&dir, &right);
        nmo_vector_normalize(&dir);
        nmo_vector_normalize(&right);
        nmo_vector_normalize(&up);
        nmo_engine_block_set_entity_orientation(b, entity, 0,
            (nmo_vector_t[]){right, up, dir}, keep);
        if (roll != 0.0f) {
            const nmo_vector_t axis = {0.0f, 0.0f, 1.0f};
            nmo_engine_block_rotate_entity(b, entity, entity, &axis, roll, keep);
        }
        break;
    case 1: /* X */
    case 2: /* -X */
        if (up.x > 1.5f) {
            up = current[1];
        }
        dir = vector_toward(&current[0], &dir, speed);
        right = nmo_vector_cross(&dir, &up);
        up = nmo_vector_cross(&right, &dir);
        nmo_vector_normalize(&dir);
        nmo_vector_normalize(&right);
        nmo_vector_normalize(&up);
        nmo_engine_block_set_entity_orientation(b, entity, 0,
            (nmo_vector_t[]){dir, up, right}, keep);
        if (roll != 0.0f) {
            const nmo_vector_t axis = {1.0f, 0.0f, 0.0f};
            nmo_engine_block_rotate_entity(b, entity, entity, &axis, roll, keep);
        }
        break;
    case 3: /* Y */
    case 4: /* -Y */
        if (up.x > 1.5f) {
            up = current[2];
        }
        dir = vector_toward(&current[1], &dir, speed);
        right = nmo_vector_cross(&dir, &up);
        up = nmo_vector_cross(&dir, &right);
        nmo_vector_normalize(&dir);
        nmo_vector_normalize(&right);
        nmo_vector_normalize(&up);
        nmo_engine_block_set_entity_orientation(b, entity, 0,
            (nmo_vector_t[]){up, dir, right}, keep);
        if (roll != 0.0f) {
            const nmo_vector_t axis = {0.0f, 1.0f, 0.0f};
            nmo_engine_block_rotate_entity(b, entity, entity, &axis, roll, keep);
        }
        break;
    default:
        break;
    }
    nmo_engine_block_set_entity_scale(b, entity, scale, false, true);
    return up;
}
