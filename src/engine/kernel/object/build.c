/**
 * @file build.c
 * @brief Build the engine state of a document from its script model.
 *
 * The engine's nodes, IOs, links and operations of a document follow its
 * script model's, after the ones the engine has already; IDs taken from the
 * document become engine IDs (eng_module_id). A build takes the part of a
 * module's model whose IDs are in a range: a file's whole window, or the
 * copies Object Copy made.
 */

#include "../../engine_internal.h"
#include "../ck_sort.h"

#include "behavior/nmo_behavior_query.h"
#include "behavior/nmo_script_model.h"
#include "core/nmo_array.h"
#include "format/nmo_object.h"
#include "format/nmo_chunk_api.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/builtin/nmo_behaviorio_schemas.h"
#include "object/builtin/nmo_beobject_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameterin_schemas.h"
#include "object/builtin/nmo_parameterlocal_schemas.h"
#include "object/builtin/nmo_parameterout_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_manager_guids.h"
#include "object/nmo_object_enum_defs.h"
#include "type/nmo_param_guids.h"
#include "object/nmo_object_repository.h"
#include "document/nmo_document_edit.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_query.h"
#include "type/nmo_type_guids.h"

#include <stdlib.h>
#include <string.h>

/* The flags the engine keeps from a file: runtime bits start cleared, as after a load. */
#define ENG_RUNTIME_FLAGS                                                                   \
    (CKBEHAVIOR_ACTIVE | CKBEHAVIOR_RESERVED0 |                                             \
     CKBEHAVIOR_EXECUTEDLASTFRAME | CKBEHAVIOR_DEACTIVATENEXTFRAME |                        \
     CKBEHAVIOR_RESETNEXTFRAME | CKBEHAVIOR_ACTIVATENEXTFRAME)

/* A build reads the script model of a module's document, in its IDs, the behavior graph's states
   from that document (the world keeps none, eng_graph_state) and the other objects' states from
   the world; a world module's model and states are the world's, in world IDs */
typedef struct eng_builder {
    nmo_engine_t *engine;
    const eng_module_t *module;
    nmo_guid_t behavior_type;    /* the behavior state's type */
    nmo_object_id_t first, last; /* the document IDs built */
    /* The engine's counts before the document: its first node, IO, link, operation, param */
    size_t node_base, io_base, link_base, op_base, param_base;
} eng_builder_t;

/* The engine ID of an ID of the script model (the document being built); a world module's model
   and an ID a world state holds are the engine's already */
#define B_ID(b, id) \
    (((b)->module->flags & ENG_MODULE_WORLD) != 0 ? (id) : eng_module_id((b)->module, (id)))
/* Whether an ID of the document is one the build takes */
#define B_IN(b, id) ((id) >= (b)->first && (id) <= (b)->last)

/* Reserve `count` index slots set to -1 (`bin` header stored at `first - 1`);
   returns 0 for count == 0, or UINT32_MAX on OOM / overflow. */
uint32_t eng_alloc_indexes(nmo_engine_t *engine, size_t count)
{
    if (count == 0) return 0u;
    uint32_t bin = 0;
    size_t slot_cap = 1u;
    while (slot_cap < count) {
        if (++bin >= 31u) return UINT32_MAX;
        slot_cap <<= 1u;
    }
    if (engine->free_index_bins[bin] != 0u) {
        uint32_t first = engine->free_index_bins[bin];
        engine->free_index_bins[bin] = (uint32_t)NMO_ARRAY_DATA(int32_t, &engine->indexes)[first];
        for (size_t i = 0; i < slot_cap; i++) {
            NMO_ARRAY_DATA(int32_t, &engine->indexes)[first + i] = -1;
        }
        return first;
    }
    size_t base = engine->indexes.count;
    if (base >= UINT32_MAX || 1u + slot_cap > (size_t)UINT32_MAX - base) return UINT32_MAX;
    if (!NMO_ARRAY_RESERVE(int32_t, &engine->indexes, base + 1u + slot_cap, engine->world_allocator)) {
        return UINT32_MAX;
    }
    NMO_ARRAY_DATA(int32_t, &engine->indexes)[base] = (int32_t)bin;
    uint32_t first = (uint32_t)(base + 1u);
    for (size_t i = 0; i < slot_cap; i++) {
        NMO_ARRAY_DATA(int32_t, &engine->indexes)[first + i] = -1;
    }
    engine->indexes.count = base + 1u + slot_cap;
    return first;
}

void eng_free_indexes(nmo_engine_t *engine, uint32_t first)
{
    if (engine == NULL || engine->ending || first == 0u || first == UINT32_MAX) return;
    if ((size_t)first > engine->indexes.count) return;
    int32_t bin = NMO_ARRAY_DATA(int32_t, &engine->indexes)[first - 1u];
    if (bin < 0 || bin >= 31) return;
    size_t slot_cap = (size_t)1u << (uint32_t)bin;
    if ((size_t)first + slot_cap == engine->indexes.count) {
        engine->indexes.count = (size_t)first - 1u;
        return;
    }
    NMO_ARRAY_DATA(int32_t, &engine->indexes)[first] = (int32_t)engine->free_index_bins[bin];
    engine->free_index_bins[bin] = first;
}

/* ============================================================================
 * Parameters
 * ============================================================================ */

/* CKCollectionSaver: identifier 0x50, then an XObjectArray object sequence. */
bool eng_collection_state_bytes(nmo_allocator_t *storage, const eng_module_t *module, const nmo_parameter_state_t *state,
                                  bool saved_ids, bool world_state, uint8_t **out_data, uint32_t *out_size)
{
    nmo_arena_t *arena = NULL;
    nmo_object_id_t *ids = NULL;
    size_t count = 0;
    bool file_ids = false;
    bool already_mapped = false;
    if (state->mode == CKPARAM_MODE_SUBCHUNK && state->subchunk != NULL) {
        nmo_allocator_t *arena_allocator =
            storage != NULL ? storage : (module != NULL ? module->engine->host_allocator : NULL);
        arena = nmo_arena_create(arena_allocator, 4096);
        nmo_chunk_t *chunk = arena != NULL ? nmo_chunk_clone(state->subchunk, arena) : NULL;
        if (chunk == NULL || nmo_chunk_start_read(chunk) != NMO_OK) goto failed;
        /* A custom non-file payload retains the IDs of the file that stored
           the enclosing initial value, just like a non-file object local.
           A subchunk already copied into engine->world via nmo_object_state_copy
           already holds mapped engine IDs. */
        already_mapped = world_state && !saved_ids;
        file_ids = saved_ids && (chunk->chunk_options & NMO_CHUNK_OPTION_FILE) == 0;
        nmo_status_t status = nmo_chunk_seek_identifier(chunk, CK_PARAM_OBJARRAY_ID);
        if (status == NMO_OK) status = nmo_chunk_read_object_id_array(chunk, &ids, &count, arena);
        if (status != NMO_OK && status != NMO_ERR_NOT_FOUND) goto failed;
    } else if (state->mode == CKPARAM_MODE_BUFFER) {
        count = state->buffer_data.count / sizeof(nmo_object_id_t);
    }
    if (count > UINT32_MAX / sizeof(nmo_object_id_t)) goto failed;
    size_t size = count * sizeof(nmo_object_id_t);
    uint8_t *bytes = size != 0 ? eng_storage_calloc(storage, 1, size) : NULL;
    if (size != 0 && bytes == NULL) goto failed;
    for (size_t i = 0; i < count; i++) {
        size_t offset = i * sizeof(nmo_object_id_t);
        nmo_object_id_t local;
        if (ids != NULL) local = ids[i];
        else memcpy(&local, (const uint8_t *)state->buffer_data.data + offset, sizeof(local));
        nmo_object_id_t id = already_mapped
            ? local
            : (file_ids ? eng_module_file_object(module, local) : eng_module_id(module, local));
        memcpy(bytes + offset, &id, sizeof(id));
    }
    nmo_arena_destroy(arena);
    *out_data = bytes;
    *out_size = (uint32_t)size;
    return true;

failed:
    nmo_arena_destroy(arena);
    return false;
}

bool eng_parameter_state_bytes(nmo_allocator_t *storage, const eng_module_t *module, nmo_object_id_t holder,
                               const nmo_parameter_state_t *state, size_t fallback_size,
                               uint8_t **out_data, uint32_t *out_size)
{
    if (nmo_guid_equals(state->type_guid, CKPGUID_OBJECTARRAY)) {
        return eng_collection_state_bytes(storage, module, state, false, holder != 0u, out_data, out_size);
    }
    const void *source = NULL;
    size_t size = fallback_size;
    uint32_t value = 0;
    switch (state->mode) {
    case CKPARAM_MODE_BUFFER:
        if (nmo_guid_equals(state->type_guid, CKPGUID_PARAMETERTYPE) &&
            state->buffer_data.count == sizeof(nmo_guid_t) && module != NULL) {
            nmo_guid_t guid;
            memcpy(&guid, state->buffer_data.data, sizeof(guid));
            const nmo_type_descriptor_t *type = nmo_type_registry_find_by_guid(module->engine->types, guid);
            value = type != NULL ? (uint32_t)type->id : UINT32_MAX;
            source = &value;
            size = sizeof(value);
        } else if (state->buffer_data.count > 0) {
            source = state->buffer_data.data;
            size = state->buffer_data.count;
        }
        break;
    case CKPARAM_MODE_OBJECT:
        value = (uint32_t)(holder != 0 && module != NULL
                               ? nmo_parameter_object_id(state)
                               : eng_module_id(module, nmo_parameter_object_id(state)));
        source = &value;
        size = sizeof(value);
        break;
    case CKPARAM_MODE_MANAGER:
        value = state->manager_value;
        if (nmo_guid_equals(state->manager_guid, NMO_MANAGER_GUID_MESSAGE)) {
            value = (uint32_t)eng_module_message_type(module, (int32_t)value);
        } else if (nmo_guid_equals(state->manager_guid, NMO_MANAGER_GUID_ATTRIBUTE)) {
            value = (uint32_t)eng_module_attribute_type(module, (int32_t)value);
        }
        source = &value;
        size = sizeof(value);
        break;
    default:
        break; /* no flat value saved: zeroes, so blocks can write it */
    }
    uint8_t *data = NULL;
    if (size > 0) {
        data = eng_storage_calloc(storage, 1, size);
        if (data == NULL) {
            return false;
        }
        if (source != NULL) {
            memcpy(data, source, size);
        }
    }
    *out_data = data;
    *out_size = (uint32_t)size;
    return true;
}

/* The value bytes a CKParameter holds in memory, from its saved state. */
/* `holder` is what eng_parameter_state_bytes takes: the parameter for the world's state, 0 for
   its document's (whose IDs are `module`'s) */
static bool eng_param_load_value(nmo_engine_t *engine, const eng_module_t *module, nmo_object_id_t holder, eng_param_t *param,
                                 const nmo_parameter_state_t *state)
{
    uint8_t *data = NULL;
    uint32_t size = 0;
    /* A 2D curve holds a CK2dCurve, read from its sub-chunk */
    bool loaded = nmo_guid_equals(param->type, CKPGUID_2DCURVE)
                      ? eng_curve_value(engine->world_allocator, state, &data, &size)
                      : eng_parameter_state_bytes(
                            engine->world_allocator, module, holder, state,
                            param->type_desc != NULL ? param->type_desc->size : 0u, &data, &size);
    if (!loaded) {
        return false;
    }
    eng_param_release_data(engine, param);
    param->value = (eng_owned_value_t){.data = data, .size = size};
    uint32_t index = (uint32_t)(param - NMO_ARRAY_DATA(eng_param_t, &engine->params));
#ifdef NMO_COW_ENABLED
    /* An uninitialized object parameter can have the class storage size.
     * Keep the allocation when the first assignment writes an object ID. */
    if (engine->runtime_region && !param->array_value && !param->deletion_shortcuts.value &&
        nmo_guid_equals(param->type, CKPGUID_MESH) && size > 16) {
        eng_param_bind(engine, index);
        param->value.reserved_bytes = size;
        return true;
    }
    /* Keep short mutable text in one receiver-owned slot across length changes. */
    enum { TEXT_CAPACITY = 32 };
    if (engine->runtime_region && !param->array_value && !param->deletion_shortcuts.value &&
        nmo_guid_equals(param->type, CKPGUID_STRING) && size <= 128) {
        uint8_t *text = size >= TEXT_CAPACITY ? data :
                        eng_storage_calloc(engine->world_allocator, 1, TEXT_CAPACITY);
        if (text) {
            if (text != data) {
                if (size) memcpy(text, data, size);
                nmo_free(engine->world_allocator, data);
            }
            param->slot_plus_one = index + 1u;
            eng_param_take_payload(engine, param, text);
            param->value.reserved_bytes = size >= TEXT_CAPACITY ? (uint32_t)size : TEXT_CAPACITY;
            eng_param_set_tag(engine, (eng_param_h){index}, ENG_PARAM_TAG_OVERFLOW);
            return true;
        }
    }
#endif
    eng_param_bind(engine, index);
    return true;
}

/* The engine index of parameter `id` (an engine ID), loading it (and what it reads or writes) once. */
static int32_t eng_load_param(eng_builder_t *b, nmo_object_id_t id)
{
    nmo_engine_t *engine = b->engine;
    if (id == 0) {
        return -1;
    }
    int32_t existing = eng_map_get(&engine->param_map, id);
    if (existing >= 0) {
        return existing;
    }
    nmo_class_id_t class_id = nmo_world_class(engine->world, id);
    /* A loaded parameter's state stays in its document (eng_graph_state), whose IDs are its
       module's; one made at run time keeps it in the world, with world IDs */
    const eng_module_t *graph = NULL;
    const void *state = eng_graph_state(engine, id, class_id, &graph);
    if (state == NULL) {
        return -1;
    }
    if (class_id != NMO_CID_PARAMETERIN && class_id != NMO_CID_PARAMETEROUT &&
        class_id != NMO_CID_PARAMETERLOCAL && class_id != NMO_CID_PARAMETER) {
        return -1;
    }

    eng_param_t *param = NULL;
    if (!eng_param_reserve(engine, engine->params.count + 1u) ||
        !NMO_ARRAY_PUSH(&engine->params, engine->world_allocator, param)) {
        return -2;
    }
    int32_t index = (int32_t)(engine->params.count - 1u);
    param->id = id;
    param->source = -1;
    param->owner_node = -1;
    param->operation = -1;
    if (!eng_map_put(&engine->param_map, id, index)) {
        return -2;
    }

    if (class_id == NMO_CID_PARAMETERIN) {
        const nmo_parameterin_state_t *pin = (const nmo_parameterin_state_t *)state;
        eng_param_bind(engine, (uint32_t)index);
        param->kind = ENG_PARAM_INPUT;
        param->type = pin->type_guid;
        param->type_desc = nmo_type_registry_find_by_guid(engine->types, param->type);
        param->shared = pin->is_shared != 0;
        param->disabled = pin->is_disabled != 0;
        int32_t source = eng_load_param(b, eng_module_id(graph, nmo_parameterin_source_id(pin)));
        if (source == -2) {
            return -2;
        }
        NMO_ARRAY_DATA(eng_param_t, &engine->params)[index].source = source;
        return index;
    }

    const nmo_parameter_state_t *base = (const nmo_parameter_state_t *)state;
    param->kind = class_id == NMO_CID_PARAMETEROUT     ? ENG_PARAM_OUTPUT
                  : class_id == NMO_CID_PARAMETERLOCAL ? ENG_PARAM_LOCAL
                                                       : ENG_PARAM_PLAIN;
    param->type = base->type_guid;
    param->type_desc = nmo_type_registry_find_by_guid(engine->types, param->type);
    uint32_t flags = nmo_world_flags(engine->world, id);
    param->disabled = (flags & CK_PARAMETERIN_DISABLED) != 0;
    if (!(graph != NULL ? eng_param_load_value(engine, graph, 0, param, base)
                        : eng_param_load_value(engine, b->module, id, param, base))) {
        return -2;
    }
    if (class_id == NMO_CID_PARAMETERLOCAL) {
        const nmo_parameterlocal_state_t *local = (const nmo_parameterlocal_state_t *)state;
        param->setting = local->is_setting || (flags & CK_PARAMETEROUT_SETTINGS) != 0;
        if (local->is_myself) {
            param->myself = true;
            param->myself_of = eng_module_id(graph, nmo_parameterlocal_owner_id(local));
        }
    }
    if (class_id != NMO_CID_PARAMETEROUT) {
        return index;
    }

    /* An output writes its destinations: load them, then record their indexes */
    const nmo_parameterout_state_t *pout = (const nmo_parameterout_state_t *)state;
    for (uint32_t i = 0; i < pout->destination_count; i++) {
        if (eng_load_param(b, eng_module_id(graph, nmo_parameterout_destination_id(pout, i))) == -2) {
            return -2;
        }
    }
    uint32_t first = eng_alloc_indexes(engine, pout->destination_count);
    if (first == UINT32_MAX) {
        return -2;
    }
    uint32_t count = 0;
    for (uint32_t i = 0; i < pout->destination_count; i++) {
        nmo_object_id_t destination = eng_module_id(graph, nmo_parameterout_destination_id(pout, i));
        int32_t dest = eng_map_get(&engine->param_map, destination);
        if (dest >= 0 && dest != index) {
            NMO_ARRAY_DATA(int32_t, &engine->indexes)[first + count++] = dest;
        }
    }
    param = &NMO_ARRAY_DATA(eng_param_t, &engine->params)[index];
    param->first_destination = first;
    param->destination_count = count;
    return index;
}

nmo_status_t eng_load_parameter_object(nmo_engine_t *engine, nmo_object_id_t id)
{
    const eng_module_t *module = eng_module_of(engine, id, NULL);
    if (module == NULL) return NMO_ERR_NOT_FOUND;
    eng_builder_t builder = {.engine = engine, .module = module};
    int32_t index = eng_load_param(&builder, id);
    if (index == -2) return NMO_ERR_NOMEM;
    return index >= 0 && eng_live_value_parameter(engine, id) != NULL ? NMO_OK : NMO_ERR_NOT_FOUND;
}

/* Load the parameters of a reference array of a behavior's state (the built document's IDs)
   into index slots; false on OOM. */
static bool eng_load_param_array(eng_builder_t *b, const nmo_array_t *array, uint32_t *out_first,
                                 uint32_t *out_count)
{
    nmo_engine_t *engine = b->engine;
    size_t count = array != NULL ? array->count : 0u;
    for (size_t i = 0; i < count; i++) {
        if (eng_load_param(b, B_ID(b, nmo_behavior_ref_array_get_id(array, i))) == -2) {
            return false;
        }
    }
    uint32_t first = eng_alloc_indexes(engine, count);
    if (first == UINT32_MAX) {
        return false;
    }
    for (size_t i = 0; i < count; i++) {
        nmo_object_id_t id = B_ID(b, nmo_behavior_ref_array_get_id(array, i));
        NMO_ARRAY_DATA(int32_t, &engine->indexes)[first + i] = eng_map_get(&engine->param_map, id);
    }
    *out_first = first;
    *out_count = (uint32_t)count;
    return true;
}

/* ============================================================================
 * Behaviors
 * ============================================================================ */

/* A behavior of the built document as it saved it, or of a world module as the world keeps it;
   the IDs it holds are the model's (B_ID) */
static const nmo_behavior_state_t *eng_behavior_state(eng_builder_t *b, nmo_object_id_t id)
{
    if ((b->module->flags & ENG_MODULE_WORLD) != 0) {
        nmo_world_t *world = b->engine->world;
        return nmo_world_class(world, id) == NMO_CID_BEHAVIOR ? nmo_world_get(world, id, NMO_CID_BEHAVIOR)
                                                              : NULL;
    }
    const nmo_object_t *object = nmo_object_repository_read_by_id(b->module->repo, id);
    return object != NULL && nmo_object_get_class_id(object) == NMO_CID_BEHAVIOR
               ? nmo_type_query_object_read_ancestor_state_by_guid(b->engine->types, object,
                                                                  b->behavior_type)
               : NULL;
}

static nmo_status_t eng_build_nodes(eng_builder_t *b)
{
    nmo_engine_t *engine = b->engine;
    size_t node_count = 0, io_count = 0, link_count = 0, op_count = 0, child_count = 0;
    const nmo_script_model_t *model = b->module->model;
    const nmo_script_node_t *nodes = nmo_script_model_nodes(model, &node_count);
    const nmo_script_io_t *ios = nmo_script_model_ios(model, &io_count);
    const nmo_script_link_t *links = nmo_script_model_links(model, &link_count);
    const nmo_script_operation_t *ops = nmo_script_model_operations(model, &op_count);
    const nmo_object_id_t *children = nmo_script_model_children(model, &child_count);

    /* Nodes, IOs, links and operations keep the model's order, after the engine's */
    const uint32_t module_index =
        (uint32_t)(b->module - NMO_ARRAY_DATA(eng_module_t, &engine->modules));
    for (size_t i = 0; i < node_count; i++) {
        eng_node_t *node = NULL;
        if (!B_IN(b, nodes[i].id)) {
            continue;
        }
        if (!eng_hot_nodes(engine, &engine->hot, engine->nodes.count + 1u) ||
            !NMO_ARRAY_PUSH(&engine->nodes, engine->world_allocator, node) ||
            !eng_map_put(&engine->node_map, B_ID(b, nodes[i].id),
                         (int32_t)(engine->nodes.count - 1u))) {
            return NMO_ERR_NOMEM;
        }
        node->id = B_ID(b, nodes[i].id);
        node->depth = nodes[i].depth;
        node->compatible_class_id = nodes[i].compatible_class_id;
        node->parent = -1;
        node->first_owned_io = -1;
        node->script_host = 0u;
        node->model_module = module_index;
        node->model_node_index = (uint32_t)i;
        uint32_t hot = (uint32_t)(engine->nodes.count - 1u);
        eng_set_node_active(engine, hot, false);
        eng_set_node_wait_msg(engine, hot, false);
        eng_set_node_in_stack(engine, hot, false);
        eng_set_node_exec_last(engine, hot, false);
        uint64_t *counter = eng_paged_mut(engine, &engine->hot.node_executions_hot, hot);
        if (counter) *counter = 0;
        node->uses_function = (nodes[i].flags & CKBEHAVIOR_USEFUNCTION) != 0;
        node->prototype = nodes[i].prototype_guid;
        node->op_guid = nodes[i].operation_guid;
    }
    for (size_t i = 0; i < io_count; i++) {
        eng_io_t *io = NULL;
        if (!B_IN(b, ios[i].id)) {
            continue;
        }
        int32_t io_idx = (int32_t)engine->ios.count;
        if (!eng_hot_ios(engine, &engine->hot, engine->ios.count + 1u) ||
            !NMO_ARRAY_PUSH(&engine->ios, engine->world_allocator, io) ||
            !eng_map_put(&engine->io_map, B_ID(b, ios[i].id), io_idx)) {
            return NMO_ERR_NOMEM;
        }
        io->id = B_ID(b, ios[i].id);
        io->node = eng_map_get(&engine->node_map, B_ID(b, ios[i].node_id));
        io->is_output = ios[i].is_output;
        io->first_out_link = -1;
        io->first_in_link = -1;
        io->next_owned_io = -1;
        if (io->node >= 0) {
            eng_node_t *owner_node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[io->node];
            io->next_owned_io = owner_node->first_owned_io;
            owner_node->first_owned_io = io_idx;
        }
        const eng_module_t *graph = NULL;
        const nmo_behaviorio_state_t *state =
            nmo_world_class(engine->world, io->id) == NMO_CID_BEHAVIORIO
                ? eng_graph_state(engine, io->id, NMO_CID_BEHAVIORIO, &graph) : NULL;
        eng_set_io_active(engine, (uint32_t)(io - NMO_ARRAY_DATA(eng_io_t, &engine->ios)),
                          state != NULL && (state->old_flags & NMO_BEHAVIORIO_OLD_ACTIVE) != 0);
    }
    /* The engine index of each model link (a graph's links are built together) */
    int32_t *link_index =
        link_count > 0 ? (int32_t *)eng_storage_alloc(engine->host_allocator, link_count * sizeof(int32_t))
                       : NULL;
    if (link_count > 0 && link_index == NULL) {
        return NMO_ERR_NOMEM;
    }
    for (size_t i = 0; i < link_count; i++) {
        eng_link_t *link = NULL;
        link_index[i] = -1;
        if (!B_IN(b, links[i].id)) {
            continue;
        }
        int32_t li = (int32_t)engine->links.count;
        nmo_object_id_t lid = B_ID(b, links[i].id);
        if (!eng_paged_reserve(engine, &engine->hot.link_delay_hot, engine->links.count + 1u, 4, ENG_BITMAP_PAGE_SHIFT + 1) ||
            !NMO_ARRAY_PUSH(&engine->links, engine->world_allocator, link) ||
            !eng_map_put(&engine->link_map, lid, li)) {
            eng_storage_free(engine->host_allocator, link_index);
            return NMO_ERR_NOMEM;
        }
        link_index[i] = li;
        link->id = lid;
        link->graph = eng_map_get(&engine->node_map, B_ID(b, links[i].graph_id));
        link->source = eng_map_get(&engine->io_map, B_ID(b, links[i].source_io_id));
        link->target = eng_map_get(&engine->io_map, B_ID(b, links[i].target_io_id));
        eng_set_link_delay(engine, (uint32_t)(engine->links.count - 1u), links[i].activation_delay);
        link->initial_delay = links[i].initial_activation_delay;
        link->delayed_graph = -1;
        link->next_out_link = -1;
        link->next_in_link = -1;
        if (link->source >= 0) {
            eng_io_t *src_io = &NMO_ARRAY_DATA(eng_io_t, &engine->ios)[link->source];
            link->next_out_link = src_io->first_out_link;
            src_io->first_out_link = li;
        }
        if (link->target >= 0) {
            eng_io_t *dst_io = &NMO_ARRAY_DATA(eng_io_t, &engine->ios)[link->target];
            link->next_in_link = dst_io->first_in_link;
            dst_io->first_in_link = li;
        }
    }
    nmo_status_t status = NMO_OK;
    for (size_t i = 0; i < op_count && status == NMO_OK; i++) {
        eng_operation_t *op = NULL;
        if (!B_IN(b, ops[i].id)) {
            continue;
        }
        int32_t op_index = (int32_t)engine->operations.count;
        if (!NMO_ARRAY_PUSH(&engine->operations, engine->world_allocator, op) ||
            !eng_map_put(&engine->operation_map, B_ID(b, ops[i].id), op_index)) {
            status = NMO_ERR_NOMEM;
            break;
        }
        op->id = B_ID(b, ops[i].id);
        op->guid = ops[i].operation_guid;
        nmo_object_id_t in1 = ops[i].input1_id, in2 = ops[i].input2_id, out = ops[i].output_id;
        int32_t p1 = eng_load_param(b, B_ID(b, in1)), p2 = eng_load_param(b, B_ID(b, in2));
        int32_t po = eng_load_param(b, B_ID(b, out));
        if (p1 == -2 || p2 == -2 || po == -2) {
            status = NMO_ERR_NOMEM;
            break;
        }
        op = &NMO_ARRAY_DATA(eng_operation_t, &engine->operations)[op_index];
        op->in1 = p1;
        op->in2 = p2;
        op->out = po;
        if (po >= 0) {
            NMO_ARRAY_DATA(eng_param_t, &engine->params)[po].operation = op_index;
        }
    }

    for (size_t i = 0; i < node_count && status == NMO_OK; i++) {
        const nmo_script_node_t *mnode = &nodes[i];
        if (!B_IN(b, mnode->id)) {
            continue;
        }
        const nmo_behavior_state_t *state = eng_behavior_state(b, mnode->id);
        if (state == NULL) {
            status = NMO_ERR_INVALID_STATE;
            break;
        }
        int32_t index = eng_map_get(&engine->node_map, B_ID(b, mnode->id));
        eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[index];
        node->flags = state->flags & ~(uint32_t)(ENG_RUNTIME_FLAGS | CKBEHAVIOR_WAITSFORMESSAGE);
        eng_set_node_wait_msg(engine, index, (state->flags & CKBEHAVIOR_WAITSFORMESSAGE) != 0);
        node->priority = state->priority;
        node->version = state->block_version;
        node->parent = eng_map_get(&engine->node_map, B_ID(b, mnode->parent_id));
        /* The model lists a graph before its sub-behaviors, so the parent's owner is set */
        node->owner = node->parent >= 0 ? NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node->parent].owner
                                        : B_ID(b, mnode->owner_object_id);

        uint32_t first_input = eng_alloc_indexes(engine, state->inputs.count);
        uint32_t first_output = eng_alloc_indexes(engine, state->outputs.count);
        uint32_t first_child = eng_alloc_indexes(engine, mnode->child_count);
        uint32_t first_stack = eng_alloc_indexes(engine, mnode->child_count);
        uint32_t first_delayed = eng_alloc_indexes(engine, mnode->link_count);
        if (first_input == UINT32_MAX || first_output == UINT32_MAX ||
            first_child == UINT32_MAX || first_stack == UINT32_MAX ||
            first_delayed == UINT32_MAX) {
            status = NMO_ERR_NOMEM;
            break;
        }
        uint32_t first_pin = 0, pin_count = 0, first_pout = 0, pout_count = 0;
        uint32_t first_local = 0, local_count = 0;
        nmo_object_id_t target_id = B_ID(b, nmo_behavior_target_parameter_id(state));
        if (!eng_load_param_array(b, &state->in_parameters, &first_pin, &pin_count) ||
            !eng_load_param_array(b, &state->out_parameters, &first_pout, &pout_count) ||
            !eng_load_param_array(b, &state->local_parameters, &first_local, &local_count) ||
            eng_load_param(b, target_id) == -2) {
            status = NMO_ERR_NOMEM;
            break;
        }

        node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[index];
        node->first_input = first_input;
        node->input_count = (uint32_t)state->inputs.count;
        node->first_output = first_output;
        node->output_count = (uint32_t)state->outputs.count;
        for (size_t k = mnode->first_io; k < mnode->first_io + mnode->input_count +
                                                 mnode->output_count; k++) {
            const nmo_script_io_t *mio = &ios[k];
            uint32_t base = mio->is_output ? first_output : first_input;
            uint32_t limit = mio->is_output ? node->output_count : node->input_count;
            if (mio->index < limit) {
                NMO_ARRAY_DATA(int32_t, &engine->indexes)[base + mio->index] =
                    eng_map_get(&engine->io_map, B_ID(b, mio->id));
            }
        }
        node->first_pin = first_pin;
        node->pin_count = pin_count;
        node->first_pout = first_pout;
        node->pout_count = pout_count;
        node->first_local = first_local;
        node->local_count = local_count;
        for (uint32_t k = 0; k < pin_count; k++) {
            int32_t pin = NMO_ARRAY_DATA(int32_t, &engine->indexes)[first_pin + k];
            if (pin >= 0) NMO_ARRAY_DATA(eng_param_t, &engine->params)[pin].owner_node = index;
        }
        /* CKBehavior::SetOwner: the behavior owns the locals it lists, whatever they saved */
        for (uint32_t k = 0; k < local_count; k++) {
            int32_t local = NMO_ARRAY_DATA(int32_t, &engine->indexes)[first_local + k];
            if (local >= 0) {
                NMO_ARRAY_DATA(eng_param_t, &engine->params)[local].owner_node = index;
                if (NMO_ARRAY_DATA(eng_param_t, &engine->params)[local].myself && NMO_ARRAY_DATA(eng_param_t, &engine->params)[local].myself_of == 0) {
                    NMO_ARRAY_DATA(eng_param_t, &engine->params)[local].myself_of = B_ID(b, mnode->id);
                }
            }
        }
        node->target = target_id != 0 ? eng_map_get(&engine->param_map, target_id) : -1;
        if (node->target >= 0) NMO_ARRAY_DATA(eng_param_t, &engine->params)[node->target].owner_node = index;
        node->first_child = first_child;
        node->child_count = (uint32_t)mnode->child_count;
        for (size_t k = 0; k < mnode->child_count; k++) {
            NMO_ARRAY_DATA(int32_t, &engine->indexes)[first_child + k] =
                eng_map_get(&engine->node_map, B_ID(b, children[mnode->first_child + k]));
        }
        node->first_stack = first_stack;
        node->first_link = mnode->link_count > 0 && link_index[mnode->first_link] >= 0
                               ? (uint32_t)link_index[mnode->first_link]
                               : (uint32_t)engine->links.count;
        node->link_count = (uint32_t)mnode->link_count;
        node->first_delayed = first_delayed;
        node->delayed_capacity = node->link_count;
    }
    eng_storage_free(engine->host_allocator, link_index);
    return status;
}

typedef struct child_sort {
    const eng_node_t *nodes;
    int32_t *children;
} child_sort_t;

static int compare_children(void *context, size_t a, size_t b)
{
    const child_sort_t *sort = context;
    int32_t left = sort->nodes[sort->children[a]].priority;
    int32_t right = sort->nodes[sort->children[b]].priority;
    return (left < right) - (left > right);
}

static void swap_children(void *context, size_t a, size_t b)
{
    int32_t *children = ((child_sort_t *)context)->children;
    int32_t tmp = children[a];
    children[a] = children[b];
    children[b] = tmp;
}

/* CKBehavior::SortSubs determines the initial execution stack each frame. */
static void eng_sort_children(nmo_engine_t *engine, size_t first_node, bool post_load)
{
    for (size_t i = first_node; i < engine->nodes.count; i++) {
        eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[i];
        int32_t *children = &NMO_ARRAY_DATA(int32_t, &engine->indexes)[node->first_child];
        uint32_t kept = 0;
        for (uint32_t k = 0; k < node->child_count; k++) {
            if (children[k] >= 0) {
                children[kept++] = children[k];
            }
        }
        node->child_count = kept;
        child_sort_t sort = {engine->nodes.data, children};
        if (post_load) {
            eng_ck_sort(&sort, kept, compare_children, swap_children);
        } else {
            /* An authored graph or an object copy already has its child order.
               Inserting higher priorities must not repeat HierarchyPostLoad. */
            for (size_t k = 1; k < kept; ++k) {
                size_t j = k;
                while (j > 0 && compare_children(&sort, j - 1, j) > 0) {
                    swap_children(&sort, j - 1, j);
                    --j;
                }
            }
        }
    }
}

/* The links leaving each new IO, in the order of their graphs' link lists. */
static nmo_status_t eng_build_io_links(const eng_builder_t *b)
{
    nmo_engine_t *engine = b->engine;
    eng_map_t links = {.allocator = engine->host_allocator};
    nmo_status_t status = NMO_OK;
    for (size_t i = b->link_base; i < engine->links.count; i++) {
        const eng_link_t *link = &NMO_ARRAY_DATA(eng_link_t, &engine->links)[i];
        if (link->source < 0 || (size_t)link->source < b->io_base) continue;
        if (!eng_map_put(&links, link->id, (int32_t)i)) {
            status = NMO_ERR_NOMEM;
            goto done;
        }
        NMO_ARRAY_DATA(eng_io_t, &engine->ios)[link->source].link_count++;
    }
    for (size_t i = b->io_base; i < engine->ios.count; i++) {
        eng_io_t *io = &NMO_ARRAY_DATA(eng_io_t, &engine->ios)[i];
        uint32_t first = eng_alloc_indexes(engine, io->link_count);
        if (first == UINT32_MAX) {
            status = NMO_ERR_NOMEM;
            goto done;
        }
        io->first_link = first;
        io->link_count = 0;
    }
    /* CKBehaviorLink::PostLoad registers each link in file object order.
       A graph's own link array is still used for its entry scan. */
    nmo_world_query_desc_t built = {
        .order = NMO_WORLD_ORDER_ENGINE, .first_id = B_ID(b, b->first), .last_id = B_ID(b, b->last),
    };
    nmo_world_iter_t it;
    nmo_world_query_begin(engine->world, &built, &it);
    while (nmo_world_query_next(&it)) {
        for (uint32_t i = 0; i < it.count; i++) {
            int32_t link = eng_map_get(&links, it.ids[i]);
            if (link < 0) continue;
            eng_io_t *io = &NMO_ARRAY_DATA(eng_io_t, &engine->ios)[NMO_ARRAY_DATA(eng_link_t, &engine->links)[link].source];
            NMO_ARRAY_DATA(int32_t, &engine->indexes)[io->first_link + io->link_count++] = link;
        }
    }
done:
    eng_map_release(&links);
    return status;
}

/*
 * "Myself" locals hold the object whose script their behavior is in; one
 * saved without a type takes the owner's (CKParameterLocal::SetAsMyselfParameter).
 */
static void eng_resolve_myself(nmo_engine_t *engine, size_t first_param)
{
    for (size_t i = first_param; i < engine->params.count; i++) {
        eng_param_t *param = &NMO_ARRAY_DATA(eng_param_t, &engine->params)[i];
        int32_t node = param->myself_of != 0 ? eng_map_get(&engine->node_map, param->myself_of)
                                             : -1;
        if (node < 0) {
            continue;
        }
        eng_set_myself(engine, param, NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node].owner);
    }
}

/* ============================================================================
 * Script owners: the objects the behavior manager executes
 * ============================================================================ */

/* A world module's script owners as nmo_behavior_query_collect_scripts lists a document's: each
   BeObject of the window in ID order, with each script it lists */
static nmo_status_t world_scripts(const eng_builder_t *b, nmo_array_t *views)
{
    nmo_world_t *world = b->engine->world;
    nmo_world_query_desc_t window = {
        .class_id = NMO_CID_BEOBJECT, .derived = true, .order = NMO_WORLD_ORDER_ENGINE,
        .first_id = b->module->first_local, .last_id = b->module->last_local,
    };
    nmo_world_iter_t it;
    nmo_world_query_begin(world, &window, &it);
    while (nmo_world_query_next(&it)) {
        for (uint32_t i = 0; i < it.count; i++) {
            const nmo_beobject_state_t *be = nmo_world_get(world, it.ids[i], NMO_CID_BEOBJECT);
            for (size_t s = 0; be != NULL && s < be->scripts.count; s++) {
                nmo_behavior_script_view_t view = {
                    .script_id = nmo_beobject_script_array_get_id(&be->scripts, s),
                    .owner_id = it.ids[i],
                };
                if (view.script_id == 0) continue;
                nmo_status_t status = nmo_array_append(views, &view);
                if (status != NMO_OK) return status;
            }
        }
    }
    return NMO_OK;
}

static nmo_status_t eng_build_objects(eng_builder_t *b)
{
    nmo_engine_t *engine = b->engine;
    nmo_array_t views;
    nmo_status_t status =
        nmo_array_init(&views, sizeof(nmo_behavior_script_view_t), 32, engine->host_allocator);
    if (status != NMO_OK) {
        return status;
    }
    status = (b->module->flags & ENG_MODULE_WORLD) != 0
                 ? world_scripts(b, &views)
                 : nmo_behavior_query_collect_scripts(b->module->document, &views);
    if (status != NMO_OK) {
        nmo_array_dispose(&views);
        return NMO_OK; /* no script owners: nothing runs, the model is still queryable */
    }
    const nmo_behavior_script_view_t *list = (const nmo_behavior_script_view_t *)views.data;

    /* Objects in the order they first own a script; their scripts follow in order */
    uint32_t first_object = 0;
    (void)eng_beobjects_slice(engine, &first_object);
    bool contiguous = true;
    for (size_t i = 0; i < views.count; i++) {
        /* Check excluded runs too. An imported owner could remap onto
           a later included run and make the forward cursor stop early. */
        if (!(b->module->flags & ENG_MODULE_WORLD) && !eng_module_has(b->module, list[i].owner_id))
            contiguous = false;
        nmo_object_id_t owner_id = B_ID(b, list[i].owner_id);
        if (!B_IN(b, list[i].script_id) || eng_beobject_find(engine, owner_id) != NULL) continue;
        eng_object_t *object = eng_beobject_ensure(engine, owner_id);
        if (object == NULL) {
            nmo_array_dispose(&views);
            return NMO_ERR_NOMEM;
        }
        object->active = true;
        const nmo_beobject_state_t *be = nmo_world_get(engine->world, owner_id, NMO_CID_BEOBJECT);
        object->priority = be != NULL ? be->priority : 0;
    }
    uint32_t object_count = 0;
    eng_object_t *objects = eng_beobjects_slice(engine, &object_count);
    size_t cursor = 0;
    for (uint32_t o = first_object; o < object_count; o++) {
        nmo_object_id_t owner_id = objects[o].id;
        size_t begin = 0, end = views.count;
        if (contiguous) {
            while (cursor < views.count && B_ID(b, list[cursor].owner_id) != owner_id) ++cursor;
            begin = cursor;
            while (cursor < views.count && B_ID(b, list[cursor].owner_id) == owner_id) ++cursor;
            end = cursor;
        }
        uint32_t count = 0;
        for (size_t i = begin; i < end; i++) {
            count += B_IN(b, list[i].script_id) && B_ID(b, list[i].owner_id) == owner_id;
        }
        uint32_t first = eng_alloc_indexes(engine, count);
        if (first == UINT32_MAX) {
            nmo_array_dispose(&views);
            return NMO_ERR_NOMEM;
        }
        objects = eng_beobjects_slice(engine, &object_count);
        eng_object_t *object = &objects[o];
        object->first_script = first;
        for (size_t i = begin; i < end; i++) {
            if (!B_IN(b, list[i].script_id)) continue;
            int32_t node = eng_map_get(&engine->node_map, B_ID(b, list[i].script_id));
            if (B_ID(b, list[i].owner_id) != owner_id || node < 0) {
                continue;
            }
            NMO_ARRAY_DATA(int32_t, &engine->indexes)[first + object->script_count++] = node;
            eng_node_t *script_node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node];
            script_node->owner = owner_id;
            if (script_node->script_host == 0u || script_node->script_host == owner_id) {
                script_node->script_host = owner_id;
            } else {
                script_node->script_host = UINT32_MAX;
            }
        }
    }
    nmo_array_dispose(&views);

    /* A script's sub-behaviors share its owner */
    for (size_t i = b->node_base; i < engine->nodes.count; i++) {
        eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[i];
        if (node->parent >= 0) {
            node->owner = NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node->parent].owner;
        }
    }
    return NMO_OK;
}


nmo_status_t eng_build_module(nmo_engine_t *engine, const eng_range_t *range)
{
    eng_builder_t b = {
        .engine = engine,
        .module = &NMO_ARRAY_DATA(eng_module_t, &engine->modules)[range->module],
        .first = range->first,
        .last = range->last,
        .node_base = engine->nodes.count,
        .io_base = engine->ios.count,
        .link_base = engine->links.count,
        .op_base = engine->operations.count,
        .param_base = engine->params.count,
    };
    const nmo_type_descriptor_t *behavior =
        engine->types != NULL ? nmo_type_query_find_by_class_id(engine->types, NMO_CID_BEHAVIOR) : NULL;
    if ((b.module->repo == NULL && (b.module->flags & ENG_MODULE_WORLD) == 0) || behavior == NULL) {
        return NMO_ERR_INVALID_STATE;
    }
    b.behavior_type = behavior->guid;
    nmo_status_t status = eng_build_nodes(&b);
    if (status == NMO_OK) {
        status = eng_build_io_links(&b);
    }
    if (status == NMO_OK) {
        status = eng_build_objects(&b);
    }
    if (status == NMO_OK) {
        bool post_load = b.module->document != NULL &&
                         nmo_document_get_file_info(b.module->document).file_size != 0;
        eng_sort_children(engine, b.node_base, post_load);
        eng_resolve_myself(engine, b.param_base);
    }
    return status;
}
