/**
 * @file engine.c
 * @brief Behavior engine lifecycle, queries and tracing.
 */

#include "platform/nmo_platform.h"
#include "document/nmo_document.h"
#include "../../engine_internal.h"

#include "core/nmo_arena.h"
#include "core/nmo_allocator_util.h"
#include "core/nmo_hash.h"
#include "core/nmo_hash_table.h"

#include "behavior/nmo_script_model.h"
#include "engine/nmo_engine_physics.h"
#include "object/nmo_context.h"
#include "object/nmo_object_enum_defs.h"

#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

_Static_assert(offsetof(struct nmo_engine, manager_states) == 0,
               "manager_states must remain at offset 0 for eng_manager_slot_state()");

/* The lifecycle layer's services to the layers below it (eng_lifecycle_services_t) */
static const eng_lifecycle_services_t lifecycle_services = {
    .destroy_object_now = eng_destroy_object_now,
    .destroy_objects = eng_destroy_objects,
    .should_defer_deletion = eng_should_defer_deletion,
    .check_after_attribute_deletion = eng_check_after_attribute_deletion,
    .finish_shutdown = eng_engine_finish_shutdown,
};



/* ============================================================================
 * Lifecycle
 * ============================================================================ */

nmo_engine_options_t nmo_engine_options_default(void)
{
    nmo_engine_options_t options;
    memset(&options, 0, sizeof(options));
    options.struct_size = sizeof(options);
    options.max_iterations = 0; /* file budget, otherwise CK's initial 8000 */
    options.unknown_block = NMO_ENGINE_UNKNOWN_BLOCK_STOP;
    options.random_seed = 1u;
    return options;
}

nmo_world_t *nmo_engine_world(nmo_engine_t *engine)
{
    return engine != NULL ? engine->world : NULL;
}

nmo_allocator_t *nmo_engine_get_allocator(const nmo_engine_t *engine)
{
    return engine != NULL ? engine->host_allocator : NULL;
}

nmo_allocator_t *nmo_engine_world_allocator(const nmo_engine_t *engine)
{
    return engine != NULL ? engine->world_allocator : NULL;
}

nmo_allocator_t *nmo_engine_host_allocator(const nmo_engine_t *engine)
{
    return engine != NULL ? engine->host_allocator : NULL;
}

static nmo_engine_t *allocate_engine(size_t region_capacity, nmo_allocator_t *host_allocator)
{
#ifdef NMO_HAS_CHECKPOINTS
    if (region_capacity) {
        nmo_memory_region_t *region = nmo_memory_region_create(region_capacity);
        if (!region) return NULL;
        nmo_engine_t *engine = nmo_alloc(nmo_memory_region_get_allocator(region), sizeof(*engine),
                                         _Alignof(nmo_engine_t));
        if (!engine) {
            nmo_memory_region_destroy(region);
            return NULL;
        }
        engine->runtime_region = region;
        return engine;
    }
#else
    (void)region_capacity;
#endif
    return nmo_alloc_zeroed_array(host_allocator, 1, sizeof(nmo_engine_t), _Alignof(nmo_engine_t));
}

static nmo_status_t create_engine(nmo_document_t *document, nmo_context_t *ctx,
                                  const nmo_engine_options_t *options,
                                  size_t region_capacity, nmo_engine_t **out_engine)
{
    if (document == NULL || out_engine == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    *out_engine = NULL;
    if (ctx == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    nmo_status_t status = nmo_document_acquire_read(document);
    if (status != NMO_OK) return status;
    nmo_allocator_t *host_allocator = nmo_context_get_allocator(ctx);
    nmo_engine_t *engine = allocate_engine(region_capacity, host_allocator);
    if (engine == NULL) {
        nmo_document_release_read(document);
        return NMO_ERR_NOMEM;
    }
    engine->context = ctx;
    engine->source_document = document;
    eng_engine_take_thread(engine);
    engine->lifecycle = &lifecycle_services;
    engine->reset_pending = true; /* a fresh CKContext starts reset */
    engine->types = nmo_context_get_type_registry(ctx);
    engine->host_allocator = host_allocator;
    engine->world_allocator =
#ifdef NMO_HAS_CHECKPOINTS
        engine->runtime_region ? nmo_memory_region_get_allocator(engine->runtime_region) :
#endif
        engine->host_allocator;
    engine->node_map.allocator = engine->world_allocator;
    engine->io_map.allocator = engine->world_allocator;
    engine->link_map.allocator = engine->world_allocator;
    engine->param_map.allocator = engine->world_allocator;
    engine->operation_map.allocator = engine->world_allocator;
    engine->entity_map.allocator = engine->world_allocator;
    engine->mesh_box_dirty.allocator = engine->world_allocator;
    engine->level_scene.ics.map.allocator = engine->world_allocator;
    engine->level_scene.objects.allocator = engine->world_allocator;
    engine->dynamic.object_map.allocator = engine->world_allocator;
    engine->dynamic.deleting_map.allocator = engine->world_allocator;
    engine->vm_host = nmo_alloc_zeroed_array(host_allocator, 1, sizeof(*engine->vm_host),
                                               _Alignof(eng_vm_host_t));
    if (!engine->vm_host) {
        nmo_engine_destroy(engine);
        return NMO_ERR_NOMEM;
    }
    engine->vm_host->vm_epoch = 1;
    engine->type_retirement = nmo_alloc_zeroed_array(engine->host_allocator, 1,
                                                     sizeof(*engine->type_retirement),
                                                     _Alignof(nmo_type_retirement_listener_t));
    if (engine->type_retirement == NULL) {
        nmo_engine_destroy(engine);
        return NMO_ERR_NOMEM;
    }
    *engine->type_retirement = (nmo_type_retirement_listener_t){
        .retiring = eng_retire_parameter_type, .user_data = engine,
    };
    nmo_type_registry_listen_for_retirement(engine->types, engine->type_retirement);
    engine->operations_registry = nmo_context_get_operation_registry(ctx);
    engine->options = nmo_engine_options_default();
    if (options != NULL) {
        size_t size = options->struct_size;
        if (size == 0 || size > sizeof(engine->options)) {
            size = sizeof(engine->options);
        }
        memcpy(&engine->options, options, size);
        if (size < offsetof(nmo_engine_options_t, exec_flags) + sizeof(options->exec_flags))
            engine->options.exec_flags = 0;
        engine->options.struct_size = sizeof(engine->options);
    }
    engine->iteration_budget_override = engine->options.max_iterations > 0;
    if (!engine->iteration_budget_override) {
        engine->options.max_iterations = NMO_ENGINE_DEFAULT_MAX_ITERATIONS;
    }
    engine->random_state = engine->options.random_seed;
    engine->retired_entity_stub = (eng_entity_t){
        .destroyed = true,
        .parent = -1,
        .first_child = -1,
        .last_child = -1,
        .next_sibling = -1,
        .prev_sibling = -1,
    };
    /* CKTimeManager's constructor */
    engine->time_settings = (nmo_engine_time_settings_t){0x10u | 0x1u, 60.0f, 60.0f, 1.0f, 1.0f,
                                                         200.0f};
    status = eng_world_open(engine);
    if (status == NMO_OK) status = eng_modules_register(engine);
    if (status == NMO_OK) {
        /* The host's document, borrowed as it is: the engine keeps what it changes in its
         * world, so the document is only ever read */
        status = eng_module_open_host(engine, document);
    }
    if (status == NMO_OK) {
        status = eng_load_range(engine, 0, 0u, 0u);
    }
    if (status != NMO_OK) {
        nmo_engine_destroy(engine);
        return status;
    }
    *out_engine = engine;
    return NMO_OK;
}

nmo_status_t nmo_engine_create(nmo_document_t *document, const nmo_engine_options_t *options,
                               nmo_engine_t **out_engine)
{
    return create_engine(document, nmo_document_get_context(document), options, 0, out_engine);
}

#ifdef NMO_HAS_CHECKPOINTS
nmo_status_t nmo_engine_create_with_region(nmo_document_t *document,
                                           const nmo_engine_options_t *options,
                                           size_t capacity, nmo_engine_t **out_engine)
{
    return nmo_engine_create_worker(document, nmo_document_get_context(document),
                                    options, capacity, out_engine);
}

nmo_status_t nmo_engine_create_worker(nmo_document_t *source, nmo_context_t *context,
                                      const nmo_engine_options_t *options, size_t capacity,
                                      nmo_engine_t **out_engine)
{
    if (!capacity || !context) {
        if (out_engine) *out_engine = NULL;
        return NMO_ERR_INVALID_ARGUMENT;
    }
    return create_engine(source, context, options, capacity, out_engine);
}

bool nmo_engine_has_runtime_region(const nmo_engine_t *engine)
{
    return engine && engine->runtime_region;
}
#endif

static bool engine_in_use(const nmo_engine_t *engine)
{
    return engine->callback_depth != 0 || engine->stepping || engine->resetting ||
           engine->owner_change_depth != 0 || engine->dynamic.preparing_delete;
}

#ifdef NMO_HAS_CHECKPOINTS
bool nmo_engine_at_checkpoint_boundary(const nmo_engine_t *engine)
{
    return engine && eng_engine_on_owner_thread(engine) && engine->runtime_region &&
           !engine_in_use(engine) && !engine->saving && !engine->manager_changing &&
           !engine->ending && !engine->shutdown_requested;
}
#endif

static void end_managers(nmo_engine_t *engine)
{
    if (engine->managers_ended) return;
    engine->managers_ended = true;
    engine->playing = false;
    eng_restore_inactive_managers(engine);
    eng_managers_lifecycle(engine, ENG_MANAGER_END);
}

void eng_engine_finish_shutdown(nmo_engine_t *engine)
{
    if (!engine->shutdown_requested || engine->ending || engine->managers_ended || engine_in_use(engine)) return;
    engine->ending = true;
    end_managers(engine);
    engine->ending = false;
}

void nmo_engine_destroy(nmo_engine_t *engine)
{
    if (engine == NULL || !eng_engine_on_owner_thread(engine) || engine->ending) {
        return;
    }
    if (engine_in_use(engine)) {
        engine->shutdown_requested = true;
        return;
    }
    engine->ending = true;
    end_managers(engine);
    eng_finish_parameter_storage_deletions(engine);
    eng_notify_attribute_deletions(engine);
    eng_notify_array_deletions(engine);
    for (size_t i = 0; i < engine->params.count; i++) {
        nmo_object_id_t id = NMO_ARRAY_DATA(eng_param_t, &engine->params)[i].id;
        if (id != 0 && !eng_destroyed(engine, id)) eng_notify_parameter_delete(engine, id);
    }
    if (engine->type_retirement != NULL) {
        nmo_type_registry_stop_listening_for_retirement(engine->types, engine->type_retirement);
        nmo_free(engine->host_allocator, engine->type_retirement);
        engine->type_retirement = NULL;
    }
    for (size_t i = 0; i < engine->params.count; i++) {
        eng_param_release_data(engine, &NMO_ARRAY_DATA(eng_param_t, &engine->params)[i]);
    }
    for (size_t i = 0; i < engine->blocks.count; i++) {
        nmo_free(engine->host_allocator, NMO_ARRAY_DATA(eng_block_entry_t, &engine->blocks)[i].name);
    }
    for (size_t i = 0; i < engine->nodes.count; i++) {
        eng_blob_drop(engine, NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[i].state);
    }
    nmo_array_dispose(&engine->nodes);
    eng_free_managers(engine);
    eng_free_object_kinds(engine);
    nmo_array_dispose(&engine->missing_operations);
    if (engine->vm_host) nmo_array_dispose(&engine->vm_host->op_lookups);
    nmo_array_dispose(&engine->ios);
    nmo_array_dispose(&engine->links);
    nmo_array_dispose(&engine->params);
    nmo_array_dispose(&engine->param_delete_hooks);
    nmo_array_dispose(&engine->operations);
    nmo_array_dispose(&engine->indexes);
    nmo_hash_table_destroy(engine->block_map);
    engine->block_map = NULL;
    nmo_array_dispose(&engine->blocks);
#ifdef NMO_COW_ENABLED
    eng_param_delta_close(engine, false);
#endif
    eng_hot_destroy(engine, &engine->hot);
    eng_paged_destroy(engine, &engine->param_slots);
    eng_paged_destroy(engine, &engine->param_tags);
    nmo_array_dispose(&engine->listed);
    nmo_array_dispose(&engine->pending_objects);
    eng_vm_destroy(engine);
    nmo_free(engine->host_allocator, engine->vm_host);
    nmo_array_dispose(&engine->scratch_io);
    eng_free_messages(engine);
    eng_free_saved_states(engine);
    eng_free_arrays(engine);
    eng_free_attributes(engine);
    nmo_array_dispose(&engine->heap_payloads);
    nmo_array_dispose(&engine->indirect_blobs);
    eng_map_release(&engine->node_map);
    eng_map_release(&engine->io_map);
    eng_map_release(&engine->link_map);
    eng_map_release(&engine->param_map);
    eng_map_release(&engine->operation_map);
    eng_map_release(&engine->mesh_box_dirty);
    eng_free_scene_memberships(engine);
    eng_map_release(&engine->dynamic.object_map);
    eng_map_release(&engine->dynamic.deleting_map);
    nmo_array_dispose(&engine->dynamic.objects);
    eng_free_deferred_deletions(engine);
    eng_free_modules(engine);
#ifdef NMO_HAS_CHECKPOINTS
    /* eng_world_open places all persistent storage in this private region.
       Run every component destructor, then reclaim the rows and name nodes
       with the region instead of repeatedly walking its sorted free list. */
    if (engine->runtime_region && engine->world &&
        engine->world->allocator == nmo_memory_region_get_allocator(engine->runtime_region)) {
        nmo_world_storage_release_components(engine->world);
    } else
#endif
    {
        nmo_world_destroy(engine->world);
    }
    engine->world = NULL;
    nmo_document_t *source = engine->source_document;
    nmo_allocator_t *host_allocator = engine->host_allocator;
#ifdef NMO_HAS_CHECKPOINTS
    if (engine->module_cache != NULL) {
        eng_module_cache_release(engine->module_cache);
        engine->module_cache = NULL;
    }
    if (engine->runtime_region) {
        nmo_memory_region_destroy(engine->runtime_region);
    } else
#endif
    {
        nmo_free(host_allocator, engine);
    }
    nmo_document_release_read(source);
}

const nmo_script_model_t *nmo_engine_script_model(const nmo_engine_t *engine)
{
    return engine != NULL && engine->modules.count > 0 ? NMO_ARRAY_DATA(eng_module_t, &engine->modules)[0].model : NULL;
}

void nmo_engine_set_activity_observer(nmo_engine_t *engine, nmo_engine_trace_fn fn, void *user_data)
{
    if (!engine || !eng_engine_on_owner_thread(engine)) return;
    engine->trace = NULL;
    engine->activity_observer = fn;
    engine->trace_user_data = user_data;
}

void nmo_engine_set_trace(nmo_engine_t *engine, nmo_engine_trace_fn fn, void *user_data)
{
    if (engine != NULL && eng_engine_on_owner_thread(engine)) {
        engine->trace_events = UINT64_MAX & ~(UINT64_C(1) << NMO_ENGINE_EVENT_PARAMETER_WRITE) &
                                                    ~(UINT64_C(1) << NMO_ENGINE_EVENT_PARAMETER_COPY);
        engine->trace = fn;
        engine->activity_observer = NULL;
        engine->trace_user_data = user_data;
    }
}

bool nmo_engine_failure(const nmo_engine_t *engine, nmo_engine_event_t *out_event)
{
    if (engine == NULL || !engine->failed) {
        return false;
    }
    if (out_event != NULL) {
        *out_event = engine->failure;
    }
    return true;
}

uint64_t nmo_engine_frame(const nmo_engine_t *engine)
{
    return engine != NULL ? engine->frame : 0u;
}

void nmo_engine_time_settings(const nmo_engine_t *engine, nmo_engine_time_settings_t *out_settings)
{
    if (engine != NULL && out_settings != NULL) {
        *out_settings = engine->time_settings;
    }
}

float nmo_engine_frame_delta(const nmo_engine_t *engine, float elapsed_ms)
{
    if (engine == NULL) {
        return elapsed_ms;
    }
    const nmo_engine_time_settings_t *t = &engine->time_settings;
    float delta = elapsed_ms < t->min_delta ? t->min_delta : elapsed_ms;
    delta = delta > t->max_delta ? t->max_delta : delta;
    return delta * t->time_scale;
}

double nmo_engine_time(const nmo_engine_t *engine)
{
    return engine != NULL ? engine->time : 0.0;
}

/* ============================================================================
 * Queries
 * ============================================================================ */

static const eng_node_t *eng_find_node(const nmo_engine_t *engine, nmo_object_id_t id)
{
    int32_t index = engine != NULL ? eng_map_get(&engine->node_map, id) : -1;
    return index >= 0 ? &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[index] : NULL;
}

nmo_object_id_t nmo_engine_behavior_parent(const nmo_engine_t *engine, nmo_object_id_t behavior)
{
    const eng_node_t *node = eng_find_node(engine, behavior);
    if (!node || node->parent < 0) return 0;
    return NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node->parent].id;
}

nmo_object_id_t nmo_engine_behavior_child(const nmo_engine_t *engine, nmo_object_id_t graph,
                                          const char *name, int32_t inputs, int32_t outputs)
{
    const eng_node_t *parent = eng_find_node(engine, graph);
    if (!parent || !name) return 0;
    nmo_object_id_t match = 0;
    const eng_node_t *nodes = engine->nodes.data;
    const int32_t *indexes = engine->indexes.data;
    for (uint32_t i = 0; i < parent->child_count; ++i) {
        int32_t index = indexes[parent->first_child + i];
        if (index < 0) continue;
        const eng_node_t *child = &nodes[index];
        if (inputs >= 0 && child->input_count != (uint32_t)inputs) continue;
        if (outputs >= 0 && child->output_count != (uint32_t)outputs) continue;
        const char *actual = nmo_engine_object_name(engine, child->id);
        if (!actual || strcmp(actual, name) != 0) continue;
        if (match) return 0;
        match = child->id;
    }
    return match;
}

nmo_object_id_t nmo_engine_behavior_link(const nmo_engine_t *engine, nmo_object_id_t graph,
                                         const char *source, const char *target)
{
    const eng_node_t *parent = eng_find_node(engine, graph);
    if (!parent || !target) return 0;
    const eng_node_t *nodes = engine->nodes.data;
    const eng_io_t *ports = engine->ios.data;
    const eng_link_t *links = engine->links.data;
    for (uint32_t i = 0; i < parent->link_count; ++i) {
        const eng_link_t *link = &links[parent->first_link + i];
        if (link->source < 0 || link->target < 0) continue;
        int32_t src = ports[link->source].node, dst = ports[link->target].node;
        if (src < 0 || dst < 0) continue;
        const char *from = nmo_engine_object_name(engine, nodes[src].id);
        const char *to = nmo_engine_object_name(engine, nodes[dst].id);
        if (source && (!from || strcmp(from, source) != 0)) continue;
        if (to && strcmp(to, target) == 0) return link->id;
    }
    return 0;
}

bool nmo_engine_behavior_activate_input(nmo_engine_t *engine, nmo_object_id_t behavior,
                                        uint32_t input)
{
    const eng_node_t *node = eng_find_node(engine, behavior);
    if (!node || input >= node->input_count) return false;
    int32_t io = *eng_index(engine, node->first_input + input);
    if (io < 0) return false;
    eng_set_io_active(engine, (uint32_t)io, true);
    eng_behavior_activate(engine, eng_map_get(&engine->node_map, behavior), true, false);
    return true;
}

bool nmo_engine_behavior_exists(const nmo_engine_t *engine, nmo_object_id_t behavior)
{
    return eng_find_node(engine, behavior) != NULL;
}

nmo_object_id_t nmo_engine_behavior_owner(const nmo_engine_t *engine, nmo_object_id_t behavior)
{
    const eng_node_t *node = eng_find_node(engine, behavior);
    return node != NULL ? node->owner : 0;
}

uint32_t nmo_engine_behavior_flags(const nmo_engine_t *engine, nmo_object_id_t behavior_id)
{
    const eng_node_t *node = eng_find_node(engine, behavior_id);
    return node != NULL && !eng_destroyed(engine, behavior_id) ? eng_node_flags(engine, node) : 0u;
}

/* Append text to buffer at *length, snprintf-style: *length counts what is needed */
static void eng_path_append(char *buffer, size_t size, size_t *length, const char *text,
                            size_t text_length)
{
    if (buffer != NULL && *length < size) {
        size_t room = size - *length - 1u;
        size_t copy = text_length < room ? text_length : room;
        memcpy(buffer + *length, text, copy);
        buffer[*length + copy] = '\0';
    }
    *length += text_length;
}

static void eng_behavior_path_append(const nmo_engine_t *engine, int32_t index, char *buffer,
                                     size_t size, size_t *length)
{
    const eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[index];
    const char *name = nmo_engine_object_name(engine, node->id);
    if (name == NULL || name[0] == '\0') {
        name = "(unnamed)";
    }
    uint32_t position = 1;
    if (node->parent >= 0) {
        eng_behavior_path_append(engine, node->parent, buffer, size, length);
        eng_path_append(buffer, size, length, "/", 1u);
        /* the k-th of same-named siblings in document order (node order within a file) */
        const eng_node_t *parent = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node->parent];
        for (uint32_t i = 0; i < parent->child_count; i++) {
            int32_t sibling = *eng_index((nmo_engine_t *)engine, parent->first_child + i);
            const char *other = sibling >= 0 && sibling < index
                ? nmo_engine_object_name(engine, NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[sibling].id) : NULL;
            if (other != NULL && strcmp(other, name) == 0) {
                position++;
            }
        }
    }
    eng_path_append(buffer, size, length, name, strlen(name));
    if (position > 1) {
        char number[16];
        int digits = snprintf(number, sizeof(number), "(%u)", (unsigned)position);
        eng_path_append(buffer, size, length, number, digits > 0 ? (size_t)digits : 0u);
    }
}

size_t nmo_engine_behavior_path(const nmo_engine_t *engine, nmo_object_id_t behavior_id,
                                char *buffer, size_t size)
{
    if (buffer != NULL && size > 0u) {
        buffer[0] = '\0';
    }
    const eng_node_t *node = eng_find_node(engine, behavior_id);
    if (node == NULL) {
        return 0u;
    }
    size_t length = 0;
    eng_behavior_path_append(engine, (int32_t)(node - NMO_ARRAY_DATA(eng_node_t, &engine->nodes)),
                             buffer, size, &length);
    return length;
}

nmo_object_id_t nmo_engine_behavior_input_parameter(const nmo_engine_t *engine,
                                                    nmo_object_id_t behavior_id,
                                                    uint32_t index)
{
    const eng_node_t *node = eng_find_node(engine, behavior_id);
    if (node == NULL || index >= node->pin_count) {
        return 0;
    }
    int32_t param = *eng_index((nmo_engine_t *)engine, node->first_pin + index);
    return param >= 0 ? NMO_ARRAY_DATA(eng_param_t, &engine->params)[param].id : 0;
}

nmo_object_id_t nmo_engine_behavior_output_parameter(const nmo_engine_t *engine,
                                                     nmo_object_id_t behavior_id,
                                                     uint32_t index)
{
    const eng_node_t *node = eng_find_node(engine, behavior_id);
    if (node == NULL || index >= node->pout_count) {
        return 0;
    }
    int32_t param = *eng_index((nmo_engine_t *)engine, node->first_pout + index);
    return param >= 0 ? NMO_ARRAY_DATA(eng_param_t, &engine->params)[param].id : 0;
}

nmo_object_id_t nmo_engine_behavior_find_sibling(const nmo_engine_t *engine,
                                                 nmo_object_id_t behavior_id,
                                                 nmo_guid_t prototype)
{
    const eng_node_t *node = eng_find_node(engine, behavior_id);
    if (node == NULL || node->parent < 0) {
        return 0;
    }
    const eng_node_t *nodes = NMO_ARRAY_DATA(eng_node_t, &engine->nodes);
    const eng_node_t *parent = &nodes[node->parent];
    nmo_object_id_t found = 0;
    for (uint32_t i = 0; i < parent->child_count; i++) {
        int32_t index = *eng_index((nmo_engine_t *)engine, parent->first_child + i);
        if (index < 0 || &nodes[index] == node || !nmo_guid_equals(nodes[index].prototype, prototype)) {
            continue;
        }
        if (found != 0) return 0;
        found = nodes[index].id;
    }
    return found;
}

nmo_object_id_t nmo_engine_behavior_target(const nmo_engine_t *engine, nmo_object_id_t behavior_id)
{
    const eng_node_t *node = eng_find_node(engine, behavior_id);
    return node != NULL && node->target >= 0 ? NMO_ARRAY_DATA(eng_param_t, &engine->params)[node->target].id : 0;
}

bool nmo_engine_behavior_is_active(const nmo_engine_t *engine, nmo_object_id_t behavior_id)
{
    return (nmo_engine_behavior_flags(engine, behavior_id) & CKBEHAVIOR_ACTIVE) != 0;
}

uint64_t nmo_engine_behavior_execution_count(const nmo_engine_t *engine,
                                             nmo_object_id_t behavior_id)
{
    const eng_node_t *node = eng_find_node(engine, behavior_id);
    if (!node) return 0;
    uint32_t i = (uint32_t)(node - NMO_ARRAY_DATA(eng_node_t, &engine->nodes));
    return *(const uint64_t *)eng_paged_ro(&engine->hot.node_executions_hot, i);
}

bool nmo_engine_io_is_active(const nmo_engine_t *engine, nmo_object_id_t io_id)
{
    int32_t index = engine != NULL ? eng_map_get(&engine->io_map, io_id) : -1;
    return index >= 0 && eng_io_active(engine, index);
}

nmo_status_t nmo_engine_set_io_active(nmo_engine_t *engine, nmo_object_id_t io_id, bool active)
{
    if (engine == NULL) return NMO_ERR_INVALID_ARGUMENT;
    int32_t index = eng_map_get(&engine->io_map, io_id);
    if (index < 0 || eng_destroyed(engine, io_id)) return NMO_ERR_NOT_FOUND;
    eng_set_io_active(engine, index, active);
    return NMO_OK;
}

nmo_status_t nmo_engine_move_io_link(nmo_engine_t *engine, nmo_object_id_t io_id,
                                     uint32_t from, uint32_t to)
{
    eng_bump_vm_epoch(engine);
    if (engine == NULL) return NMO_ERR_INVALID_ARGUMENT;
    int32_t index = eng_map_get(&engine->io_map, io_id);
    if (index < 0 || eng_destroyed(engine, io_id)) return NMO_ERR_NOT_FOUND;
    const eng_io_t *io = &NMO_ARRAY_DATA(eng_io_t, &engine->ios)[index];
    if (from >= io->link_count || to >= io->link_count) return NMO_ERR_OUT_OF_BOUNDS;
    int32_t *links = &NMO_ARRAY_DATA(int32_t, &engine->indexes)[io->first_link];
    int32_t link = links[from];
    if (from < to) {
        memmove(links + from, links + from + 1, (to - from) * sizeof(*links));
    } else if (from > to) {
        memmove(links + to + 1, links + to, (from - to) * sizeof(*links));
    }
    links[to] = link;
    return NMO_OK;
}

nmo_status_t nmo_engine_param_value(const nmo_engine_t *engine,
                                    nmo_object_id_t param_id,
                                    const void **out_data,
                                    size_t *out_size,
                                    nmo_guid_t *out_type)
{
    if (engine == NULL || out_data == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    *out_data = NULL;
    if (out_size != NULL) {
        *out_size = 0;
    }
    int32_t index = eng_map_get(&engine->param_map, param_id);
    if (index < 0) {
        return NMO_ERR_NOT_FOUND;
    }
    eng_param_t *param = eng_param_real_source((nmo_engine_t *)engine,
                                               &NMO_ARRAY_DATA(eng_param_t, &engine->params)[index]);
    if (param == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    *out_data = eng_param_value(engine, param)->data;
    if (out_size != NULL) {
        *out_size = eng_param_value(engine, param)->size;
    }
    if (out_type != NULL) {
        *out_type = param->type;
    }
    return NMO_OK;
}

nmo_status_t nmo_engine_set_param_value(nmo_engine_t *engine,
                                        nmo_object_id_t param_id,
                                        const void *data,
                                        size_t size)
{
    if (engine == NULL || (data == NULL && size != 0)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    int32_t index = eng_map_get(&engine->param_map, param_id);
    if (index < 0) {
        return NMO_ERR_NOT_FOUND;
    }
    eng_param_t *param = &NMO_ARRAY_DATA(eng_param_t, &engine->params)[index];
    if (param->array_value && eng_destroyed(engine, param_id)) return NMO_ERR_NOT_FOUND;
    if (param->kind == ENG_PARAM_INPUT) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    return eng_param_write(engine, param, data, size);
}

const char *nmo_engine_event_kind_name(nmo_engine_event_kind_t kind)
{
    switch (kind) {
    case NMO_ENGINE_EVENT_FRAME_BEGIN: return "frame";
    case NMO_ENGINE_EVENT_FRAME_END: return "frame end";
    case NMO_ENGINE_EVENT_ACTIVATE: return "activate";
    case NMO_ENGINE_EVENT_EXECUTE: return "execute";
    case NMO_ENGINE_EVENT_LINK: return "link";
    case NMO_ENGINE_EVENT_LINK_DELAYED: return "link delayed";
    case NMO_ENGINE_EVENT_LINK_ARRIVED: return "link arrived";
    case NMO_ENGINE_EVENT_OPERATION: return "operation";
    case NMO_ENGINE_EVENT_UNKNOWN_BLOCK: return "unknown block";
    case NMO_ENGINE_EVENT_INFINITE_LOOP: return "infinite loop";
    case NMO_ENGINE_EVENT_MESSAGE_SENT: return "message sent";
    case NMO_ENGINE_EVENT_MESSAGE_RECEIVED: return "message received";
    case NMO_ENGINE_EVENT_EFFECT: return "effect";
    case NMO_ENGINE_EVENT_FILE_LOADED: return "file loaded";
    case NMO_ENGINE_EVENT_PARAMETER_WRITE: return "parameter write";
    case NMO_ENGINE_EVENT_PARAMETER_COPY: return "parameter copy";
    case NMO_ENGINE_EVENT_VM_DISPATCH: return "VM dispatch";
    }
    return "?";
}

bool nmo_engine_diagnostic_summary(const nmo_engine_t *engine,
                                   nmo_engine_diagnostic_summary_t *out)
{
    if (engine == NULL || out == NULL) {
        return false;
    }
    *out = (nmo_engine_diagnostic_summary_t){0};
    memcpy(&out->time_bits, &engine->time, sizeof(out->time_bits));
    out->random_state = engine->random_state;
    out->next_engine_id = eng_next_engine_id(engine);

    uint32_t live_objects = 0;
    nmo_world_iter_t it;
    nmo_world_query_begin(engine->world, &(nmo_world_query_desc_t){0}, &it);
    while (nmo_world_query_next(&it)) live_objects += it.count;
    out->live_object_count = live_objects;

    uint64_t pending_hash = NMO_FNV1A64_OFFSET_BASIS;
    out->pending_message_count = (uint32_t)engine->messages.sent.count;
    for (size_t i = 0; i < engine->messages.sent.count; ++i) {
        uint32_t slot = NMO_ARRAY_DATA(uint32_t, &engine->messages.sent)[i];
        const nmo_engine_message_t *msg = eng_message_at(&engine->messages, slot);
        nmo_object_id_t sender_node = (msg->header.sent_by >= 0 &&
            (size_t)msg->header.sent_by < engine->nodes.count)
            ? NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[msg->header.sent_by].id : 0u;
        pending_hash = nmo_hash_fnv1a64_u64(pending_hash, (uint32_t)msg->header.type);
        pending_hash = nmo_hash_fnv1a64_u64(pending_hash, (uint32_t)msg->header.sending);
        pending_hash = nmo_hash_fnv1a64_u64(pending_hash, msg->header.sender);
        pending_hash = nmo_hash_fnv1a64_u64(pending_hash, msg->header.recipient);
        pending_hash = nmo_hash_fnv1a64_u64(pending_hash, msg->header.broadcast_cid);
        pending_hash = nmo_hash_fnv1a64_u64(pending_hash, sender_node);
        pending_hash = nmo_hash_fnv1a64_u64(pending_hash, (uint64_t)msg->parameter_count);
        for (size_t p = 0; p < msg->parameter_count; ++p) {
            pending_hash = nmo_hash_fnv1a64_u64(pending_hash, msg->parameters[p]);
        }
    }
    out->pending_message_hash = pending_hash;

    uint64_t received_hash = NMO_FNV1A64_OFFSET_BASIS;
    out->received_message_count = (uint32_t)engine->messages.received.count;
    for (size_t i = 0; i < engine->messages.received.count; ++i) {
        const eng_received_t *rec = &NMO_ARRAY_DATA(eng_received_t, &engine->messages.received)[i];
        received_hash = nmo_hash_fnv1a64_u64(received_hash, rec->object);
        received_hash = nmo_hash_fnv1a64_u64(received_hash, (uint32_t)rec->type);
        received_hash = nmo_hash_fnv1a64_u64(received_hash, rec->sender);
    }
    out->received_message_hash = received_hash;

    uint64_t wait_hash = NMO_FNV1A64_OFFSET_BASIS;
    out->wait_count = (uint32_t)engine->messages.waits.count;
    for (size_t i = 0; i < engine->messages.waits.count; ++i) {
        const eng_wait_t *w = &NMO_ARRAY_DATA(eng_wait_t, &engine->messages.waits)[i];
        nmo_object_id_t node_id = (w->node >= 0 && (size_t)w->node < engine->nodes.count)
            ? NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[w->node].id : 0u;
        wait_hash = nmo_hash_fnv1a64_u64(wait_hash, (uint32_t)w->type);
        wait_hash = nmo_hash_fnv1a64_u64(wait_hash, node_id);
        wait_hash = nmo_hash_fnv1a64_u64(wait_hash, (uint32_t)w->output);
        wait_hash = nmo_hash_fnv1a64_u64(wait_hash, w->object);
        wait_hash = nmo_hash_fnv1a64_u64(wait_hash, w->ticket);
        wait_hash = nmo_hash_fnv1a64_u64(wait_hash, w->frame);
        wait_hash = nmo_hash_fnv1a64_u64(wait_hash, w->position);
        wait_hash = nmo_hash_fnv1a64_u64(wait_hash, w->ready ? 1u : 0u);
    }
    out->wait_hash = wait_hash;

    uint64_t delayed_hash = NMO_FNV1A64_OFFSET_BASIS;
    uint32_t delayed_count = 0;
    uint32_t active_scripts = 0;
    uint32_t active_behaviors = 0;
    for (size_t i = 0; i < engine->nodes.count; ++i) {
        const eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[i];
        if (eng_destroyed(engine, node->id)) continue;
        if (eng_node_active(engine, (uint32_t)i)) {
            active_behaviors++;
            if ((node->flags & CKBEHAVIOR_SCRIPT) != 0) {
                active_scripts++;
            }
        }
        for (uint32_t j = 0; j < node->delayed_count; ++j) {
            int32_t li = NMO_ARRAY_DATA(int32_t, &engine->indexes)[node->first_delayed + j];
            if (li < 0 || (size_t)li >= engine->links.count) continue;
            const eng_link_t *link = &NMO_ARRAY_DATA(eng_link_t, &engine->links)[li];
            delayed_count++;
            delayed_hash = nmo_hash_fnv1a64_u64(delayed_hash, node->id);
            delayed_hash = nmo_hash_fnv1a64_u64(delayed_hash, link->id);
            delayed_hash = nmo_hash_fnv1a64_u64(delayed_hash, (uint32_t)eng_link_delay(engine, li));
            delayed_hash = nmo_hash_fnv1a64_u64(delayed_hash, (uint32_t)link->initial_delay);
        }
    }
    out->delayed_link_count = delayed_count;
    out->delayed_link_hash = delayed_hash;
    out->active_script_count = active_scripts;
    out->active_behavior_count = active_behaviors;

    out->joint_count = 0;
    eng_managers_diagnose(engine, out); /* the physics manager's joints */
    return true;
}
