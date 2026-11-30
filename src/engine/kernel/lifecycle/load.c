/* Loading: a document opened as a module of the engine, its message and attribute types mapped,
   files loaded into the level, and objects made in it at run time (CKContext::Load). The lookups
   on loaded modules are object/module.c's. */
#include "../../engine_internal.h"
#include "engine/nmo_engine_curve.h"
#include "engine/nmo_engine_object.h"
#include "core/nmo_arena.h"
#include "document/nmo_document_load.h"
#include "format/nmo_file_state.h"
#include "../../../document/nmo_deserializer.h"
#include "format/nmo_object.h"
#include "format/nmo_chunk_api.h"
#include "format/nmo_data.h"
#include "object/nmo_manager_guids.h"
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
    module->message_types = eng_storage_calloc(engine->region_storage, count, sizeof(int32_t));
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
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096u);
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
    module->attribute_types = eng_storage_calloc(engine->region_storage, types->attribute_count, sizeof(int32_t));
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
            const eng_attribute_type_t *known = &engine->attributes.types.data[k];
            if (known->present && known->name != NULL && strcmp(known->name, desc->name) == 0) {
                type = (int32_t)k;
                break;
            }
        }
        if (type < 0 && (first || desc->present)) {
            eng_attribute_type_t *slot = NULL;
            if (!ENG_RUNTIME_PUSH(engine, engine->attributes.types, slot)) {
                return NMO_ERR_NOMEM;
            }
            slot->present = desc->present;
            slot->flags = desc->flags;
            slot->name = eng_storage_strdup(engine->region_storage, desc->name);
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
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096u);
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
static nmo_status_t module_load_behavior_budget(nmo_engine_t *engine, const nmo_document_t *document)
{
    if (engine->iteration_budget_override) return NMO_OK;
    const nmo_file_state_t *file = nmo_document_get_file_state(document);
    if (file == NULL || file->manager_data_count == 0) return NMO_OK;
    nmo_arena_t *scratch = nmo_arena_create(NULL, 4096u);
    if (scratch == NULL) return NMO_ERR_NOMEM;
    nmo_status_t status = NMO_OK;
    for (uint32_t i = 0; i < file->manager_data_count; i++) {
        const nmo_manager_data_t *manager = &file->manager_data[i];
        if (!nmo_guid_equals(manager->guid, NMO_MANAGER_GUID_BEHAVIOR)) continue;
        int32_t budget = NMO_ENGINE_DEFAULT_MAX_ITERATIONS;
        if (manager->chunk != NULL) {
            nmo_arena_reset(scratch);
            nmo_chunk_t *chunk = nmo_chunk_clone(manager->chunk, scratch);
            if (chunk == NULL) {
                status = NMO_ERR_NOMEM;
                break;
            }
            if (nmo_chunk_start_read(chunk) != NMO_OK ||
                nmo_chunk_seek_identifier(chunk, 0x58d621aeu) != NMO_OK ||
                nmo_chunk_read_int(chunk, &budget) != NMO_OK) {
                status = NMO_ERR_INVALID_FORMAT;
                break;
            }
        }
        engine->options.max_iterations = budget;
    }
    nmo_arena_destroy(scratch);
    return status;
}
/* `file` holds the manager data to read: the document itself, or the source of
 * a clone, which keeps objects but no file state. */
static nmo_status_t module_open(nmo_engine_t *engine, nmo_document_t *document,
                                nmo_document_live_t *live, const nmo_document_t *file,
                                int32_t *out_module)
{
    nmo_object_repository_t *repo = nmo_document_live_repository(live);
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
    if (!ENG_RUNTIME_PUSH(engine, engine->modules, module)) {
        return NMO_ERR_NOMEM;
    }
    int32_t index = (int32_t)engine->modules.count - 1;
    module->engine = engine;
    module->owner = index;
    module->shared = NULL;
    module->document = document;
    module->live = live;
    module->repo = repo;
    module->offset = offset;
    module->limit = offset + highest;
    module->first_local = 1;
    module->last_local = highest;
    nmo_status_t status = eng_world_load_range(engine, index, 1, highest, true, false);
    if (status == NMO_OK) {
        status = nmo_script_model_build(document, engine->region_storage, &engine->modules.data[index].model);
    }
    if (status == NMO_OK) {
        status = module_map_messages(engine, &engine->modules.data[index], file, first);
    }
    if (status == NMO_OK) {
        status = module_map_attributes(engine, &engine->modules.data[index], file, first);
    }
    if (status == NMO_OK) status = module_load_behavior_budget(engine, file);
    if (out_module != NULL) {
        *out_module = index;
    }
    return status;
}
nmo_status_t eng_module_open(nmo_engine_t *engine, nmo_document_t *document,
                             nmo_document_live_t *live, int32_t *out_module)
{
    return module_open(engine, document, live, document, out_module);
}
nmo_status_t eng_module_open_copy(nmo_engine_t *engine, const nmo_document_t *source)
{
    const nmo_document_desc_t desc = eng_module_document_desc(engine);
    nmo_document_t *document = NULL;
    nmo_status_t status = nmo_document_clone(engine->context, source, &desc, &document);
    if (status != NMO_OK) return status;
    nmo_document_live_t *live = eng_module_go_live(document);
    if (live == NULL) return NMO_ERR_INVALID_STATE;
    size_t before = engine->modules.count;
    status = module_open(engine, document, live, source, NULL);
    if (engine->modules.count == before) eng_module_release_document(document, live);
    return status;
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
    if (class_id == NMO_CID_DATAARRAY && eng_add_array(engine, id) != NMO_OK) {
        return 0;
    }
    if (class_id == NMO_CID_GROUP && eng_add_group(engine, id) != NMO_OK) {
        return 0;
    }
    if (nmo_type_registry_is_class_derived_from(engine->types, class_id, NMO_CID_3DENTITY) &&
        eng_add_entity(engine, id) != NMO_OK) {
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
        if (!ENG_RUNTIME_PUSH(engine, engine->modules, module)) {
            return NMO_ERR_NOMEM;
        }
        int32_t index = (int32_t)engine->modules.count - 1;
        module->engine = engine;
        module->owner = index;
        module->shared = shared;
        module->document = shared->document;
        module->live = NULL;
        module->repo = shared->repo;
        module->model = shared->model;
        module->offset = offset;
        module->limit = offset + shared->highest_id;
        module->first_local = 1;
        module->last_local = shared->highest_id;
        status = eng_world_load_range(engine, index, 1, shared->highest_id, true, false);
        if (status == NMO_OK) {
            status = module_map_message_list(engine, &engine->modules.data[index],
                                             shared->message_names, shared->message_name_count, first);
        }
        if (status == NMO_OK) {
            status = module_map_attribute_state(engine, &engine->modules.data[index],
                                                &shared->attributes, first);
        }
        if (status == NMO_OK && shared->has_behavior_budget && !engine->iteration_budget_override) {
            engine->options.max_iterations = shared->behavior_budget;
        }
        if (out_module != NULL) {
            *out_module = index;
        }
        return status;
    }
#endif
    nmo_context_t *ctx = engine->context;
    const nmo_document_desc_t desc = eng_module_document_desc(engine);
    nmo_load_options_t options = nmo_load_options_default();
    nmo_document_t *document = NULL;
    if (ctx == NULL || nmo_document_load_file(ctx, path, &options, &desc, &document) != NMO_OK) {
        return NMO_ERR_CANT_READ_FILE;
    }
    nmo_document_live_t *live = eng_module_go_live(document);
    if (live == NULL) return NMO_ERR_INVALID_STATE;
    /* Once published, the module owns the document, including on a later parse
     * failure. An allocation failure before publication still belongs here. */
    size_t before = engine->modules.count;
    nmo_status_t status = eng_module_open(engine, document, live, out_module);
    if (engine->modules.count == before) eng_module_release_document(document, live);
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
    size_t first_object = engine->objects.count;
    int32_t module = -1;
    nmo_status_t status = module_load(engine, path, &module);
    if (status == NMO_OK) {
        engine->modules.data[module].name = eng_storage_strdup(engine->region_storage, name);
        status = eng_load_range(engine, module, 0u, 0u);
    }
    if (status != NMO_OK) {
        eng_emit(engine, NMO_ENGINE_EVENT_FILE_LOADED, -1, 0, -1);
        return status;
    }

    /* A loaded object is in no scene until it is added to one */
    for (size_t o = first_object; o < engine->objects.count; o++) {
        engine->objects.data[o].active = false;
    }
    if (dynamic) {
        int32_t count = nmo_engine_loaded_object_count(engine, module);
        for (int32_t i = 0; i < count; i++) eng_mark_dynamic(engine, nmo_engine_loaded_object(engine, module, i));
    }
    eng_bind_blocks(engine, first_node);
    if (engine->started) {
        /* CKFile sends CKM_BEHAVIORLOAD to the behaviors it loaded */
        for (size_t i = first_node; i < engine->nodes.count; i++) {
            if (engine->nodes.data[i].uses_function) {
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
