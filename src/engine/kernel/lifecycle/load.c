/* Loading: a document opened as a module of the engine, its message and attribute types mapped,
   files loaded into the level, and objects made in it at run time (CKContext::Load). The lookups
   on loaded modules are object/module.c's. */
#include "../../engine_internal.h"
#include "engine/sdk/nmo_engine_curve.h"
#include "engine/sdk/nmo_engine_object.h"
#include "core/nmo_arena.h"
#include "document/nmo_document_load.h"
#include "document/nmo_load_options.h"
#include "format/nmo_file_state.h"
#include "format/nmo_object.h"
#include "format/nmo_chunk_api.h"
#include "format/nmo_data.h"
#include "object/nmo_manager_guids.h"
#include "object/builtin/nmo_timemanager_schemas.h"
#include "object/builtin/nmo_2dentity_schemas.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_beobject_schemas.h"
#include "object/builtin/nmo_attributemanager_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_query.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum file_placement {
    FILE_KEEP_DETACHED,
    FILE_ADD_TO_LEVEL,
    FILE_PLACE_OBJECT_LOAD,
    FILE_MERGE_LEVEL_AS_SCENE,
} file_placement_t;
static nmo_status_t module_map_message_list(nmo_engine_t *engine, eng_module_t *module,
                                            const char *const *names, uint32_t count, bool first)
{
    if (count == 0) return NMO_OK;
    module->message_types = eng_storage_calloc(engine->world_allocator, count, sizeof(int32_t));
    if (module->message_types == NULL) {
        return NMO_ERR_NOMEM;
    }
    nmo_status_t status = NMO_OK;
    for (uint32_t i = 0; i < count; i++) {
        const char *name = names[i] != NULL ? names[i] : "";
        int32_t type = first ? eng_message_type_append(engine, name) : eng_message_type_add(engine, name);
        if (type < 0) {
            status = NMO_ERR_NOMEM;
            break;
        }
        module->message_types[i] = type;
    }
    module->message_type_count = status == NMO_OK ? count : 0u;
    return status;
}
/*
 * The document's message types. The first document's become the engine's
 * types in their order (duplicates too, so its indexes stay); a later one's
 * map to the engine's types of the same name, new names added.
 */
static nmo_status_t module_map_messages(nmo_engine_t *engine, eng_module_t *module,
                                        const nmo_document_t *file, bool first)
{
    nmo_arena_t *arena = nmo_arena_create(engine->host_allocator, 4096u);
    if (arena == NULL) {
        return NMO_ERR_NOMEM;
    }
    const char **names = NULL;
    uint32_t count = 0;
    nmo_status_t status = NMO_OK;
    /* A file without a message manager declares no message types */
    if (nmo_document_message_names(file, arena, &names, &count) == NMO_OK &&
        count > 0) {
        status = module_map_message_list(engine, module, names, count, first);
    }
    nmo_arena_destroy(arena);
    return status;
}
static nmo_status_t module_map_attribute_state(nmo_engine_t *engine, eng_module_t *module,
                                               const nmo_attributemanager_state_t *types, bool first)
{
    if (types == NULL || types->attribute_count == 0) {
        return NMO_OK;
    }
    module->attribute_types = eng_storage_calloc(engine->world_allocator, types->attribute_count, sizeof(int32_t));
    if (module->attribute_types == NULL) {
        return NMO_ERR_NOMEM;
    }
    module->attribute_type_count = types->attribute_count;
    for (uint32_t i = 0; i < types->attribute_count; i++) {
        const nmo_attribute_descriptor_t *desc = &types->attributes[i];
        int32_t type = -1;
        for (size_t k = 0; !first && desc->present && desc->name != NULL &&
                           k < engine->attributes.types.count;
             k++) {
            const eng_attribute_type_t *known = &NMO_ARRAY_DATA(eng_attribute_type_t, &engine->attributes.types)[k];
            if (known->present && known->name != NULL && strcmp(known->name, desc->name) == 0) {
                type = (int32_t)k;
                break;
            }
        }
        if (type < 0 && (first || desc->present)) {
            eng_attribute_type_t *slot = NULL;
            if (!NMO_ARRAY_PUSH(&engine->attributes.types, engine->world_allocator, slot)) {
                return NMO_ERR_NOMEM;
            }
            slot->present = desc->present;
            slot->flags = desc->flags;
            slot->name = eng_storage_strdup(engine->world_allocator, desc->name);
            slot->parameter_type = desc->parameter_type_guid;
            slot->compatible_class_id = desc->compatible_class_id;
            type = (int32_t)engine->attributes.types.count - 1;
        }
        module->attribute_types[i] = type;
    }
    return NMO_OK;
}
/* The document's attribute types, mapped like its message types. */
static nmo_status_t module_map_attributes(nmo_engine_t *engine, eng_module_t *module,
                                          const nmo_document_t *file, bool first)
{
    /* A scratch arena: the types are copied out below, the document is only read. */
    nmo_arena_t *arena = nmo_arena_create(engine->host_allocator, 4096u);
    if (arena == NULL) return NMO_ERR_NOMEM;
    nmo_attributemanager_state_t types;
    nmo_status_t status = NMO_OK;
    if (nmo_document_attribute_types(file, arena, &types) == NMO_OK &&
        types.attribute_count > 0) {
        status = module_map_attribute_state(engine, module, &types, first);
    }
    nmo_arena_destroy(arena);
    return status;
}
/* CKFile calls LoadData only for manager records actually present in the file. */
nmo_status_t eng_module_read_settings(nmo_allocator_t *allocator, const nmo_document_t *document,
                                      bool read_behavior, eng_module_settings_t *settings)
{
    *settings = (eng_module_settings_t){0};
    const nmo_file_state_t *file = nmo_document_get_file_state(document);
    if (file == NULL || file->manager_data_count == 0) return NMO_OK;
    nmo_arena_t *scratch = nmo_arena_create(allocator, 4096u);
    if (scratch == NULL) return NMO_ERR_NOMEM;
    nmo_status_t status = NMO_OK;
    for (uint32_t i = 0; i < file->manager_data_count; ++i) {
        const nmo_manager_data_t *manager = &file->manager_data[i];
        const bool is_time = nmo_guid_equals(manager->guid, NMO_MANAGER_GUID_TIME);
        if (!is_time && !(read_behavior && nmo_guid_equals(manager->guid, NMO_MANAGER_GUID_BEHAVIOR))) {
            continue;
        }
        nmo_chunk_t *chunk = NULL;
        if (manager->chunk != NULL) {
            nmo_arena_reset(scratch);
            chunk = nmo_chunk_clone(manager->chunk, scratch);
            status = chunk != NULL ? nmo_chunk_start_read(chunk) : NMO_ERR_NOMEM;
            if (status != NMO_OK) break;
        }
        if (is_time) {
            if (chunk == NULL) continue;
            status = nmo_timemanager_read(chunk, &settings->time);
            if (status == NMO_ERR_NOT_FOUND) {
                status = NMO_OK;
                continue;
            }
            if (status != NMO_OK) break;
            settings->has_time = true;
        } else {
            settings->behavior_budget = NMO_ENGINE_DEFAULT_MAX_ITERATIONS;
            if (chunk != NULL && (nmo_chunk_seek_identifier(chunk, 0x58d621aeu) != NMO_OK ||
                                  nmo_chunk_read_int(chunk, &settings->behavior_budget) != NMO_OK)) {
                status = NMO_ERR_INVALID_FORMAT;
                break;
            }
            settings->has_behavior_budget = true;
        }
    }
    nmo_arena_destroy(scratch);
    return status;
}

static void module_apply_settings(nmo_engine_t *engine, const eng_module_settings_t *settings)
{
    if (settings->has_behavior_budget && !engine->iteration_budget_override) {
        engine->options.max_iterations = settings->behavior_budget;
    }
    if (settings->has_time) {
        const nmo_timemanager_state_t *saved = &settings->time;
        nmo_engine_time_settings_t *time = &engine->time_settings;
        if (saved->frame_rate > 0) time->frame_rate_limit = saved->frame_rate;
        if (saved->behavior_rate > 0) time->behavior_rate_limit = saved->behavior_rate;
        if (saved->max_delta_rate > 0) {
            float delta = 1000.0f / saved->max_delta_rate;
            if (delta > 0) time->max_delta = delta;
        }
        time->time_scale = saved->time_scale;
        time->limit_options = saved->limit_options;
        if (saved->has_min_delta && saved->min_delta > 0) time->min_delta = saved->min_delta;
    }
}

/* A document the engine reads, its own (`owned`: freed with the module) or borrowed; nothing
 * writes it */
static nmo_status_t module_open(nmo_engine_t *engine, nmo_document_t *document, bool owned,
                                int32_t *out_module)
{
    nmo_object_repository_t *repo = (nmo_object_repository_t *)nmo_document_get_repository(document);
    if (repo == NULL) {
        return NMO_ERR_INVALID_STATE;
    }
    bool first = engine->modules.count == 0;
    nmo_object_id_t offset = first ? 0u : eng_next_engine_id(engine) - 1u;
    nmo_object_id_t highest = 0;
    size_t count = nmo_object_repository_get_count(repo);
    for (size_t i = 0; i < count; i++) {
        nmo_object_t *object = nmo_object_repository_get_by_index(repo, i);
        nmo_object_id_t id = object != NULL ? nmo_object_get_id(object) : 0u;
        if (id > highest) {
            highest = id;
        }
    }

    eng_module_t *module = NULL;
    if (!NMO_ARRAY_PUSH(&engine->modules, engine->world_allocator, module)) {
        return NMO_ERR_NOMEM;
    }
    int32_t index = (int32_t)engine->modules.count - 1;
    module->engine = engine;
    module->owner = index;
    module->shared = NULL;
    module->document = document;
    module->owns_document = owned;
    module->repo = repo;
    module->offset = offset;
    module->limit = offset + highest;
    module->first_local = 1;
    module->last_local = highest;
#ifdef NMO_ENGINE_GUARD_DOCUMENTS
    eng_module_guard_open(engine, &NMO_ARRAY_DATA(eng_module_t, &engine->modules)[index]);
#endif
    nmo_status_t status = eng_world_load_window(engine, index);
#ifdef NMO_ENGINE_GUARD_DOCUMENTS
    eng_module_guard_check(engine, &NMO_ARRAY_DATA(eng_module_t, &engine->modules)[index], (size_t)index);
#endif
    if (status == NMO_OK) {
        status = nmo_script_model_build(document, engine->world_allocator, &NMO_ARRAY_DATA(eng_module_t, &engine->modules)[index].model);
    }
    if (status == NMO_OK) {
        status = module_map_messages(engine, &NMO_ARRAY_DATA(eng_module_t, &engine->modules)[index], document, first);
    }
    if (status == NMO_OK) {
        status = module_map_attributes(engine, &NMO_ARRAY_DATA(eng_module_t, &engine->modules)[index], document, first);
    }
    if (status == NMO_OK) {
        eng_module_settings_t settings;
        status = eng_module_read_settings(engine->host_allocator, document,
                                          !engine->iteration_budget_override, &settings);
        if (status == NMO_OK) module_apply_settings(engine, &settings);
    }
    if (out_module != NULL) {
        *out_module = index;
    }
    return status;
}
nmo_status_t eng_module_open(nmo_engine_t *engine, nmo_document_t *document, int32_t *out_module)
{
    return module_open(engine, document, true, out_module);
}
nmo_status_t eng_module_open_host(nmo_engine_t *engine, nmo_document_t *document)
{
    return module_open(engine, document, false, NULL);
}
/*
 * The engine state of a module's objects with IDs in [first, last] (all of
 * its window for 0, 0): behaviors, arrays, 3D entities and attributes.
 */
nmo_status_t eng_load_range(nmo_engine_t *engine, int32_t module, nmo_object_id_t first,
                            nmo_object_id_t last)
{
    eng_range_t range = eng_module_range(engine, module);
    if (first != 0 || last != 0) {
        range.first = first;
        range.last = last;
    }
    nmo_status_t status = eng_build_module(engine, &range);
    if (status == NMO_OK) {
        status = eng_load_arrays(engine, &range);
    }
    if (status == NMO_OK) {
        status = eng_load_groups(engine, &range);
    }
    if (status == NMO_OK) {
        status = eng_load_entities(engine, &range);
    }
    if (status == NMO_OK) {
        status = eng_managers_objects_loaded(engine, &range); /* sounds, animations, characters */
    }
    if (status == NMO_OK) {
        status = eng_load_attributes(engine, &range);
    }
    if (status == NMO_OK) {
        status = eng_load_scene_memberships(engine, &range);
    }
    return status;
}
nmo_object_id_t eng_create_object(nmo_engine_t *engine, uint32_t class_id, const char *name)
{
    nmo_object_id_t id = eng_create_runtime_object(engine, class_id, name);
    if (id == 0) return 0;
    if ((class_id == NMO_CID_DATAARRAY && eng_add_array(engine, id) != NMO_OK) ||
        (class_id == NMO_CID_GROUP && eng_add_group(engine, id) != NMO_OK) ||
        (nmo_type_registry_is_class_derived_from(engine->types, class_id, NMO_CID_3DENTITY) &&
         eng_add_entity(engine, id) != NMO_OK)) {
        eng_destroy_object_now(engine, id);
        (void)eng_discard_object(engine, id);
        eng_entities_sync(engine);
        return 0;
    }
    eng_add_to_level_scene(engine, id);
    return id;
}
nmo_object_id_t nmo_engine_object_create(nmo_engine_t *engine, nmo_class_id_t type, const char *name,
    bool dynamic)
{
    if (engine == NULL) return 0;
    nmo_object_id_t id = eng_create_object(engine, type, name);
    if (dynamic) eng_mark_dynamic(engine, id);
    return id;
}
/* Read the file at `path` into a new document of the engine, or borrow an
 * immutable cached entry when a shared module cache is attached. */
static nmo_status_t module_load(nmo_engine_t *engine, const char *path, int32_t *out_module)
{
#ifdef NMO_HAS_CHECKPOINTS
    if (engine->module_cache != NULL) {
        eng_shared_module_t *shared = NULL;
        nmo_status_t status = eng_module_cache_load(engine->module_cache, path, &shared);
        if (status != NMO_OK) return status;
        bool first = engine->modules.count == 0;
        nmo_object_id_t offset = first ? 0u : eng_next_engine_id(engine) - 1u;
        eng_module_t *module = NULL;
        if (!NMO_ARRAY_PUSH(&engine->modules, engine->world_allocator, module)) {
            return NMO_ERR_NOMEM;
        }
        int32_t index = (int32_t)engine->modules.count - 1;
        module->engine = engine;
        module->owner = index;
        module->shared = shared;
        module->document = shared->document;
        module->repo = shared->repo;
        module->model = shared->model;
        module->offset = offset;
        module->limit = offset + shared->highest_id;
        module->first_local = 1;
        module->last_local = shared->highest_id;
#ifdef NMO_ENGINE_GUARD_DOCUMENTS
        eng_module_guard_open(engine, &NMO_ARRAY_DATA(eng_module_t, &engine->modules)[index]);
#endif
        status = eng_world_load_window(engine, index);
#ifdef NMO_ENGINE_GUARD_DOCUMENTS
        eng_module_guard_check(engine, &NMO_ARRAY_DATA(eng_module_t, &engine->modules)[index], (size_t)index);
#endif
        if (status == NMO_OK) {
            status = module_map_message_list(engine, &NMO_ARRAY_DATA(eng_module_t, &engine->modules)[index],
                                             shared->message_names, shared->message_name_count, first);
        }
        if (status == NMO_OK) {
            status = module_map_attribute_state(engine, &NMO_ARRAY_DATA(eng_module_t, &engine->modules)[index],
                                                &shared->attributes, first);
        }
        if (status == NMO_OK) module_apply_settings(engine, &shared->settings);
        if (out_module != NULL) {
            *out_module = index;
        }
        return status;
    }
#endif
    nmo_context_t *ctx = engine->context;
    nmo_document_desc_t desc;
    nmo_load_options_t options;
    eng_file_load_setup(&engine->options.files, engine->world_allocator, &desc, &options);
    nmo_document_t *document = NULL;
    if (ctx == NULL || nmo_document_load_file_ex(ctx, path, &options, &desc, &document) != NMO_OK) {
        return NMO_ERR_CANT_READ_FILE;
    }
    /* Once published, the module owns the document, including on a later parse
     * failure. An allocation failure before publication still belongs here. */
    size_t before = engine->modules.count;
    nmo_status_t status = eng_module_open(engine, document, out_module);
    if (engine->modules.count == before) nmo_document_release(document);
    return status;
}
static nmo_status_t load_file(nmo_engine_t *engine, const char *name, file_placement_t placement,
                              bool dynamic, bool add_to_scene, int32_t *out_file)
{
    if (out_file != NULL) {
        *out_file = -1;
    }
    if (engine == NULL || name == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (placement == FILE_MERGE_LEVEL_AS_SCENE && engine->level_id == 0) {
        return NMO_ERR_INVALID_STATE;
    }
    if (engine->host.resolve_file == NULL) {
        return NMO_ERR_NOT_SUPPORTED;
    }
    const char *path = eng_resolve_file(engine, name);
    if (path == NULL) {
        eng_emit(engine, NMO_ENGINE_EVENT_FILE_LOADED, -1, 0, -1);
        return NMO_ERR_FILE_NOT_FOUND;
    }

    size_t first_node = engine->nodes.count;
    uint32_t first_object = 0;
    (void)eng_beobjects_slice(engine, &first_object);
    int32_t module = -1;
    nmo_status_t status = module_load(engine, path, &module);
    if (status == NMO_OK) {
        NMO_ARRAY_DATA(eng_module_t, &engine->modules)[module].name = eng_storage_strdup(engine->world_allocator, name);
        status = eng_load_range(engine, module, 0u, 0u);
    }
    if (status != NMO_OK) {
        eng_emit(engine, NMO_ENGINE_EVENT_FILE_LOADED, -1, 0, -1);
        return status;
    }

    /* A loaded object is in no scene until it is added to one */
    uint32_t object_count = 0;
    eng_object_t *objects = eng_beobjects_slice(engine, &object_count);
    for (uint32_t o = first_object; o < object_count; o++) {
        objects[o].active = false;
    }
    if (dynamic) {
        int32_t count = nmo_engine_loaded_object_count(engine, module);
        for (int32_t i = 0; i < count; i++) eng_mark_dynamic(engine, nmo_engine_loaded_object(engine, module, i));
    }
    eng_bind_blocks(engine, first_node);
    if (engine->started) {
        /* CKFile sends CKM_BEHAVIORLOAD to the behaviors it loaded */
        for (size_t i = first_node; i < engine->nodes.count; i++) {
            if (NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[i].uses_function) {
                eng_block_callback(engine, (int32_t)i, NMO_ENGINE_MSG_LOAD);
            }
        }
    }
    if (placement == FILE_PLACE_OBJECT_LOAD || placement == FILE_MERGE_LEVEL_AS_SCENE) {
        status = eng_place_loaded_objects(engine, module, add_to_scene, placement == FILE_MERGE_LEVEL_AS_SCENE);
    } else if (placement == FILE_ADD_TO_LEVEL) {
        eng_add_module_to_level(engine, module);
    }
    if (status != NMO_OK) {
        eng_emit(engine, NMO_ENGINE_EVENT_FILE_LOADED, -1, 0, -1);
        return status;
    }
    eng_emit(engine, NMO_ENGINE_EVENT_FILE_LOADED, -1, 0, module);
    if (out_file != NULL) {
        *out_file = module;
    }
    return NMO_OK;
}
nmo_status_t nmo_engine_load(nmo_engine_t *engine, const char *name, bool add_to_level,
                             int32_t *out_file)
{
    return load_file(engine, name, add_to_level ? FILE_ADD_TO_LEVEL : FILE_KEEP_DETACHED,
                     false, false, out_file);
}
nmo_status_t nmo_engine_load_level_as_scene(nmo_engine_t *engine, const char *name, int32_t *out_file)
{
    return load_file(engine, name, FILE_MERGE_LEVEL_AS_SCENE, false, false, out_file);
}
nmo_status_t eng_load_object_file(nmo_engine_t *engine, const char *name, bool dynamic,
                                   bool add_to_scene, int32_t *out_file)
{
    return load_file(engine, name, FILE_PLACE_OBJECT_LOAD, dynamic, add_to_scene, out_file);
}
nmo_status_t nmo_engine_load_objects(nmo_engine_t *engine, const char *name, bool dynamic,
    bool add_to_scene, int32_t *file)
{
    return eng_load_object_file(engine, name, dynamic, add_to_scene, file);
}

nmo_status_t nmo_engine_curve_create_point(
    nmo_engine_t *engine, nmo_object_id_t curve_id,
    const nmo_engine_curve_point_create_t *create,
    nmo_object_id_t *out_point_id)
{
    if (engine == NULL || create == NULL || out_point_id == NULL)
        return NMO_ERR_INVALID_ARGUMENT;
    *out_point_id = 0;
    eng_curve_properties_t properties;
    if (!eng_curve_get_properties(engine,curve_id,&properties)) return NMO_ERR_NOT_FOUND;
    const eng_curve_points_t *points = eng_curve_points(engine,curve_id);
    if (points == NULL) return NMO_ERR_NOMEM;
    if (create->index > (int32_t)points->count) return NMO_ERR_OUT_OF_BOUNDS;
    nmo_object_id_t precursor = create->index >= 0 && (size_t)create->index < points->count
        ? points->ids[create->index] : 0;
    nmo_object_id_t point = eng_create_related_object_with_options(
        engine,curve_id,NMO_CID_CURVEPOINT,create->name,create->dynamic);
    if (point == 0) return NMO_ERR_NOMEM;
    int32_t entity = eng_entity_index(engine,point);
    if (entity < 0) {
        nmo_engine_destroy_object(engine,point);
        return NMO_ERR_INTERNAL;
    }
    const eng_vector_t position = {
        create->position[0],create->position[1],create->position[2]};
    eng_entity_set_position(engine,entity,&position,
                            eng_entity_index(engine,create->reference_id),false);
    eng_entity_set_scale(engine,entity,&(eng_vector_t){.4f,.4f,.4f},false,true);
    if (!eng_curve_insert_point(engine,curve_id,precursor,point)) {
        nmo_engine_destroy_object(engine,point);
        return NMO_ERR_NOMEM;
    }
    *out_point_id = point;
    return NMO_OK;
}
