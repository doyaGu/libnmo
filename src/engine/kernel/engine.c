/**
 * @file engine.c
 * @brief Behavior engine lifecycle, queries and tracing.
 */

#include "../../platform/platform.h"
#include "../engine_internal.h"
#include "../engine_subsystem.h"

#include "core/nmo_arena.h"
#include "../../core/allocator_util.h"

#include "behavior/nmo_script_model.h"
#include "engine/nmo_engine_physics.h"
#include "object/nmo_context.h"
#include "object/nmo_object_enum_defs.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Each live thread has its own address. The engine never dereferences it. */
static NMO_THREAD_LOCAL unsigned char engine_thread_token;

bool eng_engine_on_owner_thread(const nmo_engine_t *engine)
{
    return engine->owner_thread == (uintptr_t)&engine_thread_token;
}

/* ============================================================================
 * Containers
 * ============================================================================ */

bool eng_storage_reserve(nmo_allocator_t *storage, void **data, size_t *capacity,
                         size_t needed, size_t item_size)
{
    if (item_size == 0 || needed > SIZE_MAX / item_size) return false;
    if (needed <= *capacity) {
        return true;
    }
    size_t grown = *capacity <= (SIZE_MAX / item_size) / 2u
        ? (*capacity ? *capacity * 2u : 16u) : needed;
    if (grown < needed) {
        grown = needed;
    }
    if (grown > SIZE_MAX / item_size) grown = needed;
    void *resized = storage
        ? nmo_realloc_copy(storage, *data, *capacity * item_size, grown * item_size, 0)
        : realloc(*data, grown * item_size);
    if (resized == NULL) {
        return false;
    }
    *data = resized;
    *capacity = grown;
    return true;
}

bool eng_vec_reserve(void **data, size_t *capacity, size_t needed, size_t item_size)
{
    return eng_storage_reserve(NULL, data, capacity, needed, item_size);
}

static size_t eng_map_hash(nmo_object_id_t key, size_t capacity)
{
    uint32_t h = (uint32_t)key * 2654435761u;
    return (size_t)h & (capacity - 1u);
}

int32_t eng_map_get(const eng_map_t *map, nmo_object_id_t key)
{
    if (map->capacity == 0 || key == 0) {
        return -1;
    }
    for (size_t i = eng_map_hash(key, map->capacity);; i = (i + 1u) & (map->capacity - 1u)) {
        if (map->slots[i].key == key) {
            return map->slots[i].value;
        }
        if (map->slots[i].key == 0) {
            return -1;
        }
    }
}

void eng_map_release(eng_map_t *map)
{
    if (map->allocator != NULL) {
        nmo_free(map->allocator, map->slots);
    } else {
        free(map->slots);
    }
    map->slots = NULL;
    map->count = map->capacity = 0;
}

bool eng_map_reserve(eng_map_t *map, size_t additional)
{
    if (additional > SIZE_MAX / 2u - map->count) return false;
    size_t needed = (map->count + additional) * 2u;
    if (needed <= map->capacity) return true;
    size_t capacity = map->capacity != 0 ? map->capacity : 64u;
    while (capacity < needed) {
        if (capacity > SIZE_MAX / 2u) return false;
        capacity *= 2u;
    }
    if (capacity > SIZE_MAX / sizeof(*map->slots)) return false;
    eng_map_slot_t *slots = map->allocator != NULL
        ? nmo_alloc(map->allocator, capacity * sizeof(*slots), _Alignof(eng_map_slot_t))
        : calloc(capacity, sizeof(*slots));
    if (slots == NULL) return false;
    if (map->allocator != NULL) memset(slots, 0, capacity * sizeof(*slots));
    for (size_t i = 0; i < map->capacity; i++) {
        if (map->slots[i].key == 0) continue;
        size_t j = eng_map_hash(map->slots[i].key, capacity);
        while (slots[j].key != 0) j = (j + 1u) & (capacity - 1u);
        slots[j] = map->slots[i];
    }
    size_t count = map->count;
    eng_map_release(map);
    map->slots = slots;
    map->capacity = capacity;
    map->count = count;
    return true;
}

bool eng_map_put(eng_map_t *map, nmo_object_id_t key, int32_t value)
{
    if (key == 0) return true;
    if (map->capacity != 0) {
        size_t i = eng_map_hash(key, map->capacity);
        while (map->slots[i].key != 0) {
            if (map->slots[i].key == key) {
                map->slots[i].value = value;
                return true;
            }
            i = (i + 1u) & (map->capacity - 1u);
        }
    }
    if (!eng_map_reserve(map, 1)) return false;
    size_t i = eng_map_hash(key, map->capacity);
    while (map->slots[i].key != 0 && map->slots[i].key != key) {
        i = (i + 1u) & (map->capacity - 1u);
    }
    if (map->slots[i].key == 0) {
        map->count++;
    }
    map->slots[i].key = key;
    map->slots[i].value = value;
    return true;
}

/* A new heap string from a printf format, sized exactly. */
char *eng_text_printf(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int length = vsnprintf(NULL, 0, format, args);
    va_end(args);
    if (length < 0) {
        return NULL;
    }
    char *text = (char *)malloc((size_t)length + 1u);
    if (text != NULL) {
        va_start(args, format);
        vsnprintf(text, (size_t)length + 1u, format, args);
        va_end(args);
    }
    return text;
}

void eng_emit(nmo_engine_t *engine, nmo_engine_event_kind_t kind, int32_t node,
              nmo_object_id_t object_id, int32_t result)
{
    if (engine->trace == NULL && engine->options.fail_on == 0) {
        return;
    }
    nmo_engine_event_t event = {
        .kind = kind,
        .frame = engine->frame,
        .time = engine->frame_start_time,
        .behavior_id = node >= 0 ? engine->nodes.data[node].id : 0,
        .object_id = object_id,
        .result = result,
        .depth = node >= 0 ? engine->nodes.data[node].depth : 0,
    };
    uint64_t fail_on = 0;
    switch (kind) {
    case NMO_ENGINE_EVENT_UNKNOWN_BLOCK:
        fail_on = NMO_ENGINE_FAIL_UNKNOWN_BLOCK;
        break;
    case NMO_ENGINE_EVENT_INFINITE_LOOP:
        fail_on = NMO_ENGINE_FAIL_INFINITE_LOOP;
        break;
    case NMO_ENGINE_EVENT_OPERATION:
        fail_on = result != NMO_OK ? NMO_ENGINE_FAIL_OPERATION_ERROR : 0;
        break;
    case NMO_ENGINE_EVENT_EXECUTE:
        if (result == NMO_ENGINE_BR_INFINITELOOP) {
            fail_on = NMO_ENGINE_FAIL_INFINITE_LOOP;
        } else if (result != NMO_ENGINE_BR_OK && result != NMO_ENGINE_BR_ACTIVATENEXTFRAME) {
            fail_on = NMO_ENGINE_FAIL_BLOCK_ERROR;
        }
        break;
    default:
        break;
    }
    if (!engine->failed && (engine->options.fail_on & fail_on) != 0) {
        engine->failed = true;
        engine->failure = event;
    }
    if (engine->trace != NULL) {
        eng_enter_callback_scope(engine);
        engine->trace(&event, engine->trace_user_data);
        eng_leave_callback_scope(engine);
    }
}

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

nmo_allocator_t *nmo_engine_get_allocator(const nmo_engine_t *engine)
{
    return engine != NULL ? engine->host_allocator : NULL;
}

static nmo_engine_t *allocate_engine(size_t region_capacity)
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
        engine->region_storage = nmo_memory_region_get_allocator(region);
        return engine;
    }
#else
    (void)region_capacity;
#endif
    return calloc(1, sizeof(nmo_engine_t));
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

    nmo_engine_t *engine = allocate_engine(region_capacity);
    if (engine == NULL) {
        return NMO_ERR_NOMEM;
    }
    engine->context = ctx;
    engine->owner_thread = (uintptr_t)&engine_thread_token;
    engine->reset_pending = true; /* a fresh CKContext starts reset */
    engine->types = nmo_context_get_type_registry(ctx);
    engine->host_allocator = nmo_context_get_allocator(ctx);
    engine->runtime_allocator = engine->region_storage ? engine->region_storage : engine->host_allocator;
    engine->destroyed.allocator = engine->runtime_allocator;
    engine->object_name_map.allocator = engine->region_storage;
    engine->node_map.allocator = engine->region_storage;
    engine->io_map.allocator = engine->region_storage;
    engine->param_map.allocator = engine->region_storage;
    engine->operation_map.allocator = engine->region_storage;
    engine->object_map.allocator = engine->region_storage;
    engine->entity_map.allocator = engine->region_storage;
    engine->array_map.allocator = engine->region_storage;
    engine->group_map.allocator = engine->region_storage;
    engine->animations.keyed_map.allocator = engine->region_storage;
    engine->animations.parents.allocator = engine->region_storage;
    engine->animations.consumed.allocator = engine->region_storage;
    engine->animations.clock_map.allocator = engine->region_storage;
    engine->animations.binding_map.allocator = engine->region_storage;
    engine->animations.blend_map.allocator = engine->region_storage;
    engine->animations.key_map.allocator = engine->region_storage;
    engine->synchros.map.allocator = engine->region_storage;
    engine->portals.map.allocator = engine->region_storage;
    engine->characters.map.allocator = engine->region_storage;
    engine->kinematics.map.allocator = engine->region_storage;
    engine->curves.map.allocator = engine->region_storage;
    engine->curves.point_map.allocator = engine->region_storage;
    engine->curves.topology_map.allocator = engine->region_storage;
    engine->level_scene.ics.map.allocator = engine->region_storage;
    engine->level_scene.objects.allocator = engine->region_storage;
    engine->shown.allocator = engine->region_storage;
    engine->render.material_map.allocator = engine->region_storage;
    engine->render.entity_2d_map.allocator = engine->region_storage;
    engine->render.light_map.allocator = engine->region_storage;
    engine->render.sprite_3d_map.allocator = engine->region_storage;
    engine->type_retirement = (nmo_type_retirement_listener_t){
        .retiring = eng_retire_parameter_type, .user_data = engine,
    };
    nmo_type_registry_listen_for_retirement(engine->types, &engine->type_retirement);
    engine->operations_registry = nmo_context_get_operation_registry(ctx);
    engine->options = nmo_engine_options_default();
    if (options != NULL) {
        size_t size = options->struct_size;
        if (size == 0 || size > sizeof(engine->options)) {
            size = sizeof(engine->options);
        }
        memcpy(&engine->options, options, size);
        engine->options.struct_size = sizeof(engine->options);
    }
    engine->iteration_budget_override = engine->options.max_iterations > 0;
    if (!engine->iteration_budget_override) {
        engine->options.max_iterations = NMO_ENGINE_DEFAULT_MAX_ITERATIONS;
    }
    engine->random_state = engine->options.random_seed;
    /* CKTimeManager's constructor */
    engine->time_settings = (nmo_engine_time_settings_t){0x10u | 0x1u, 60.0f, 60.0f, 1.0f, 1.0f,
                                                         200.0f};
    eng_floors_init(engine);
    nmo_status_t status = eng_grids_init(engine) ? eng_register_lifecycle_managers(engine) : NMO_ERR_NOMEM;
    if (status == NMO_OK) {
        status = eng_register_sound_lifecycle(engine);
    }
    if (status == NMO_OK) {
        status = eng_register_input_lifecycle(engine);
    }
    if (status == NMO_OK) {
        /* Blocks edit document-backed object state in place. Every engine runs
         * on a private live clone of the host document, so the host document is
         * only ever read. */
        status = eng_module_open_copy(engine, document);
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
        nmo_object_id_t id = engine->params.data[i].id;
        if (id != 0 && eng_map_get(&engine->destroyed, id) < 0) eng_notify_parameter_delete(engine, id);
    }
    nmo_type_registry_stop_listening_for_retirement(engine->types, &engine->type_retirement);
    for (size_t i = 0; i < engine->params.count; i++) {
        eng_param_release_data(&engine->params.data[i]);
        eng_storage_free(engine->region_storage, engine->params.data[i].runtime_name);
    }
    for (size_t i = 0; i < engine->blocks.count; i++) {
        free(engine->blocks.data[i].name);
    }
    for (size_t i = 0; i < engine->nodes.count; i++) {
        nmo_free(engine->runtime_allocator, engine->nodes.data[i].state);
    }
    eng_storage_free(engine->region_storage, engine->nodes.data);
    eng_free_managers(engine);
    eng_subsystems_free(engine);
    eng_storage_free(engine->region_storage, engine->missing_operations.data);
    eng_storage_free(engine->region_storage, engine->op_lookups.data);
    eng_storage_free(engine->region_storage, engine->ios.data);
    eng_storage_free(engine->region_storage, engine->links.data);
    eng_storage_free(engine->region_storage, engine->params.data);
    eng_storage_free(engine->region_storage, engine->param_delete_hooks.data);
    eng_storage_free(engine->region_storage, engine->operations.data);
    eng_storage_free(engine->region_storage, engine->objects.data);
    eng_storage_free(engine->region_storage, engine->indexes.data);
    free(engine->blocks.data);
    eng_storage_free(engine->region_storage, engine->listed.data);
    eng_storage_free(engine->region_storage, engine->scratch_io.data);
    eng_free_messages(engine);
    eng_free_saved_states(engine);
    eng_free_arrays(engine);
    eng_free_attributes(engine);
    eng_map_release(&engine->shown);
    eng_map_release(&engine->node_map);
    eng_map_release(&engine->io_map);
    eng_map_release(&engine->param_map);
    eng_map_release(&engine->operation_map);
    eng_map_release(&engine->object_map);
    eng_free_scene_memberships(engine);
    eng_map_release(&engine->destroyed);
    for (size_t i = 0; i < engine->object_names.count; i++) {
        eng_storage_free(engine->region_storage, engine->object_names.data[i]);
    }
    eng_storage_free(engine->region_storage, engine->object_names.data);
    eng_map_release(&engine->object_name_map);
    eng_storage_free(engine->region_storage, engine->dynamic.objects.data);
    eng_free_deferred_deletions(engine);
    eng_free_modules(engine);
    if (engine->arena != NULL) {
        nmo_arena_destroy(engine->arena);
    }
#ifdef NMO_HAS_CHECKPOINTS
    if (engine->module_cache != NULL) {
        eng_module_cache_release(engine->module_cache);
        engine->module_cache = NULL;
    }
    if (engine->runtime_region) {
        nmo_memory_region_destroy(engine->runtime_region);
        return;
    }
#endif
    free(engine);
}

const nmo_script_model_t *nmo_engine_script_model(const nmo_engine_t *engine)
{
    return engine != NULL && engine->modules.count > 0 ? engine->modules.data[0].model : NULL;
}

void nmo_engine_set_trace(nmo_engine_t *engine, nmo_engine_trace_fn fn, void *user_data)
{
    if (engine != NULL) {
        engine->trace = fn;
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
    return index >= 0 ? &engine->nodes.data[index] : NULL;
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
    return node != NULL && eng_map_get(&engine->destroyed, behavior_id) < 0 ? node->flags : 0u;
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
    const eng_node_t *node = &engine->nodes.data[index];
    const char *name = nmo_engine_object_name(engine, node->id);
    if (name == NULL || name[0] == '\0') {
        name = "(unnamed)";
    }
    uint32_t position = 1;
    if (node->parent >= 0) {
        eng_behavior_path_append(engine, node->parent, buffer, size, length);
        eng_path_append(buffer, size, length, "/", 1u);
        /* the k-th of same-named siblings in document order (node order within a file) */
        const eng_node_t *parent = &engine->nodes.data[node->parent];
        for (uint32_t i = 0; i < parent->child_count; i++) {
            int32_t sibling = *eng_index((nmo_engine_t *)engine, parent->first_child + i);
            const char *other = sibling >= 0 && sibling < index
                ? nmo_engine_object_name(engine, engine->nodes.data[sibling].id) : NULL;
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
    eng_behavior_path_append(engine, (int32_t)(node - engine->nodes.data), buffer, size, &length);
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
    return param >= 0 ? engine->params.data[param].id : 0;
}

nmo_object_id_t nmo_engine_behavior_target(const nmo_engine_t *engine, nmo_object_id_t behavior_id)
{
    const eng_node_t *node = eng_find_node(engine, behavior_id);
    return node != NULL && node->target >= 0 ? engine->params.data[node->target].id : 0;
}

bool nmo_engine_behavior_is_active(const nmo_engine_t *engine, nmo_object_id_t behavior_id)
{
    return (nmo_engine_behavior_flags(engine, behavior_id) & CKBEHAVIOR_ACTIVE) != 0;
}

uint64_t nmo_engine_behavior_execution_count(const nmo_engine_t *engine,
                                             nmo_object_id_t behavior_id)
{
    const eng_node_t *node = eng_find_node(engine, behavior_id);
    return node != NULL ? node->executions : 0u;
}

bool nmo_engine_io_is_active(const nmo_engine_t *engine, nmo_object_id_t io_id)
{
    int32_t index = engine != NULL ? eng_map_get(&engine->io_map, io_id) : -1;
    return index >= 0 && engine->ios.data[index].active;
}

nmo_status_t nmo_engine_move_io_link(nmo_engine_t *engine, nmo_object_id_t io_id,
                                     uint32_t from, uint32_t to)
{
    if (engine == NULL) return NMO_ERR_INVALID_ARGUMENT;
    int32_t index = eng_map_get(&engine->io_map, io_id);
    if (index < 0 || eng_map_get(&engine->destroyed, io_id) >= 0) return NMO_ERR_NOT_FOUND;
    const eng_io_t *io = &engine->ios.data[index];
    if (from >= io->link_count || to >= io->link_count) return NMO_ERR_OUT_OF_BOUNDS;
    int32_t *links = &engine->indexes.data[io->first_link];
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
                                               &engine->params.data[index]);
    if (param == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    *out_data = param->data;
    if (out_size != NULL) {
        *out_size = param->size;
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
    eng_param_t *param = &engine->params.data[index];
    if (param->array_value && eng_map_get(&engine->destroyed, param_id) >= 0) return NMO_ERR_NOT_FOUND;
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
    }
    return "?";
}

static uint64_t diag_fnv_u64(uint64_t h, uint64_t v)
{
    for (int i = 0; i < 8; ++i) {
        h ^= (v >> (i * 8)) & 0xffu;
        h *= 1099511628211ULL;
    }
    return h;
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
    for (size_t m = 0; m < engine->modules.count; ++m) {
        const eng_module_t *module = &engine->modules.data[m];
        if (module->repo == NULL) continue;
        size_t count = nmo_object_repository_get_count(module->repo);
        for (size_t i = 0; i < count; ++i) {
            const nmo_object_t *object = nmo_object_repository_get_by_index(module->repo, i);
            if (object == NULL) continue;
            nmo_object_id_t local = nmo_object_get_id(object);
            if (!eng_module_has(module, local)) continue;
            nmo_object_id_t id = eng_module_id(module, local);
            if (eng_map_get(&engine->destroyed, id) < 0) {
                live_objects++;
            }
        }
    }
    out->live_object_count = live_objects;

    const uint64_t fnv_offset = 14695981039346656037ULL;
    uint64_t pending_hash = fnv_offset;
    out->pending_message_count = (uint32_t)engine->messages.sent.count;
    for (size_t i = 0; i < engine->messages.sent.count; ++i) {
        const nmo_engine_message_t *msg = engine->messages.sent.data[i];
        if (msg == NULL) continue;
        nmo_object_id_t sender_node = (msg->header.sent_by >= 0 &&
            (size_t)msg->header.sent_by < engine->nodes.count)
            ? engine->nodes.data[msg->header.sent_by].id : 0u;
        pending_hash = diag_fnv_u64(pending_hash, (uint32_t)msg->header.type);
        pending_hash = diag_fnv_u64(pending_hash, (uint32_t)msg->header.sending);
        pending_hash = diag_fnv_u64(pending_hash, msg->header.sender);
        pending_hash = diag_fnv_u64(pending_hash, msg->header.recipient);
        pending_hash = diag_fnv_u64(pending_hash, msg->header.broadcast_cid);
        pending_hash = diag_fnv_u64(pending_hash, sender_node);
        pending_hash = diag_fnv_u64(pending_hash, (uint64_t)msg->parameter_count);
        for (size_t p = 0; p < msg->parameter_count; ++p) {
            pending_hash = diag_fnv_u64(pending_hash, msg->parameters[p]);
        }
    }
    out->pending_message_hash = pending_hash;

    uint64_t received_hash = fnv_offset;
    out->received_message_count = (uint32_t)engine->messages.received.count;
    for (size_t i = 0; i < engine->messages.received.count; ++i) {
        const eng_received_t *rec = &engine->messages.received.data[i];
        received_hash = diag_fnv_u64(received_hash, rec->object);
        received_hash = diag_fnv_u64(received_hash, (uint32_t)rec->type);
        received_hash = diag_fnv_u64(received_hash, rec->sender);
    }
    out->received_message_hash = received_hash;

    uint64_t wait_hash = fnv_offset;
    out->wait_count = (uint32_t)engine->messages.waits.count;
    for (size_t i = 0; i < engine->messages.waits.count; ++i) {
        const eng_wait_t *w = &engine->messages.waits.data[i];
        nmo_object_id_t node_id = (w->node >= 0 && (size_t)w->node < engine->nodes.count)
            ? engine->nodes.data[w->node].id : 0u;
        wait_hash = diag_fnv_u64(wait_hash, (uint32_t)w->type);
        wait_hash = diag_fnv_u64(wait_hash, node_id);
        wait_hash = diag_fnv_u64(wait_hash, (uint32_t)w->output);
        wait_hash = diag_fnv_u64(wait_hash, w->object);
        wait_hash = diag_fnv_u64(wait_hash, w->ticket);
        wait_hash = diag_fnv_u64(wait_hash, w->frame);
        wait_hash = diag_fnv_u64(wait_hash, w->position);
        wait_hash = diag_fnv_u64(wait_hash, w->ready ? 1u : 0u);
    }
    out->wait_hash = wait_hash;

    uint64_t delayed_hash = fnv_offset;
    uint32_t delayed_count = 0;
    uint32_t active_scripts = 0;
    uint32_t active_behaviors = 0;
    for (size_t i = 0; i < engine->nodes.count; ++i) {
        const eng_node_t *node = &engine->nodes.data[i];
        if (eng_map_get(&engine->destroyed, node->id) >= 0) continue;
        if ((node->flags & CKBEHAVIOR_ACTIVE) != 0) {
            active_behaviors++;
            if ((node->flags & CKBEHAVIOR_SCRIPT) != 0) {
                active_scripts++;
            }
        }
        for (uint32_t j = 0; j < node->delayed_count; ++j) {
            int32_t li = engine->indexes.data[node->first_delayed + j];
            if (li < 0 || (size_t)li >= engine->links.count) continue;
            const eng_link_t *link = &engine->links.data[li];
            delayed_count++;
            delayed_hash = diag_fnv_u64(delayed_hash, node->id);
            delayed_hash = diag_fnv_u64(delayed_hash, link->id);
            delayed_hash = diag_fnv_u64(delayed_hash, (uint32_t)link->delay);
            delayed_hash = diag_fnv_u64(delayed_hash, (uint32_t)link->initial_delay);
        }
    }
    out->delayed_link_count = delayed_count;
    out->delayed_link_hash = delayed_hash;
    out->active_script_count = active_scripts;
    out->active_behavior_count = active_behaviors;

    int32_t joints = nmo_engine_physics_constraint_count(engine);
    out->joint_count = joints > 0 ? (uint32_t)joints : 0u;
    return true;
}
