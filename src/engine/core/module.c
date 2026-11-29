/**
 * @file module.c
 * @brief The documents the engine runs: the one it was made for, and each
 *        file loaded into it since (CKContext::Load).
 *
 * Every document numbers its objects from 1, so the engine gives each a
 * range of its own: an object's engine ID is its document ID plus the
 * document's offset, and the first document keeps its IDs. Message and
 * attribute types are indexes into a document's own tables; the engine keeps
 * one table of each and maps every document's types into it by name, as
 * the message and attribute managers do when CK loads a file. Objects that
 * blocks create are in a document of their own, made with the first one.
 */

#include "../engine_internal.h"
#include "../engine_store.h"
#include "engine/nmo_engine_object.h"

#include "core/nmo_arena.h"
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

static nmo_session_t *module_create_session(const nmo_engine_t *engine, nmo_context_t *ctx)
{
    return engine->region_storage ? eng_store_session_borrowing_context(ctx, engine->region_storage)
                                  : nmo_session_create(ctx);
}

static int32_t append_message_type(nmo_engine_t *engine, const char *name)
{
    char *copy = eng_storage_strdup(engine->region_storage, name);
    char **slot = NULL;
    if (!copy || !ENG_RUNTIME_PUSH(engine, engine->messages.names, slot)) {
        eng_storage_free(engine->region_storage, copy);
        return -1;
    }
    *slot = copy;
    return (int32_t)engine->messages.names.count - 1;
}

int32_t eng_message_type_add(nmo_engine_t *engine, const char *name)
{
    int32_t type = nmo_engine_message_type(engine, name);
    return type >= 0 ? type : append_message_type(engine, name);
}

/*
 * The document's message types. The first document's become the engine's
 * types in their order (duplicates too, so its indexes stay); a later one's
 * map to the engine's types of the same name, new names added.
 */
static nmo_status_t module_map_messages(nmo_engine_t *engine, eng_module_t *module, bool first)
{
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096u);
    if (arena == NULL) {
        return NMO_ERR_NOMEM;
    }
    const char **names = NULL;
    uint32_t count = 0;
    nmo_status_t status = NMO_OK;
    /* A file without a message manager declares no message types */
    if (nmo_document_message_names(nmo_workspace_get_document(module->workspace), arena, &names, &count) == NMO_OK &&
        count > 0) {
        module->message_types = eng_storage_calloc(engine->region_storage, count, sizeof(int32_t));
        if (module->message_types == NULL) {
            status = NMO_ERR_NOMEM;
        }
        for (uint32_t i = 0; status == NMO_OK && i < count; i++) {
            const char *name = names[i] != NULL ? names[i] : "";
            int32_t type = first ? append_message_type(engine, name) : eng_message_type_add(engine, name);
            if (type < 0) {
                status = NMO_ERR_NOMEM;
                break;
            }
            module->message_types[i] = type;
        }
        module->message_type_count = status == NMO_OK ? count : 0u;
    }
    nmo_arena_destroy(arena);
    return status;
}

static nmo_status_t module_map_attribute_types(nmo_engine_t *engine, eng_module_t *module, bool first,
                                               nmo_arena_t *arena);

/* The document's attribute types, mapped like its message types. */
static nmo_status_t module_map_attributes(nmo_engine_t *engine, eng_module_t *module, bool first)
{
    /* A scratch arena: the types are copied out below, the document is only read. */
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096u);
    if (arena == NULL) return NMO_ERR_NOMEM;
    nmo_status_t status = module_map_attribute_types(engine, module, first, arena);
    nmo_arena_destroy(arena);
    return status;
}

static nmo_status_t module_map_attribute_types(nmo_engine_t *engine, eng_module_t *module, bool first,
                                               nmo_arena_t *arena)
{
    nmo_attributemanager_state_t types;
    if (nmo_document_attribute_types(nmo_workspace_get_document(module->workspace), arena, &types) != NMO_OK ||
        types.attribute_count == 0) {
        return NMO_OK;
    }
    module->attribute_types = eng_storage_calloc(engine->region_storage, types.attribute_count, sizeof(int32_t));
    if (module->attribute_types == NULL) {
        return NMO_ERR_NOMEM;
    }
    module->attribute_type_count = types.attribute_count;
    for (uint32_t i = 0; i < types.attribute_count; i++) {
        const nmo_attribute_descriptor_t *desc = &types.attributes[i];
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

/* The engine ID after every module's: where a new module's IDs start. */
nmo_object_id_t eng_next_engine_id(const nmo_engine_t *engine)
{
    nmo_object_id_t last = 0;
    for (size_t i = 0; i < engine->modules.count; i++) {
        if (engine->modules.data[i].limit > last) {
            last = engine->modules.data[i].limit;
        }
    }
    return last + 1u;
}

/* CKFile calls LoadData only for manager records actually present in the file. */
static nmo_status_t module_load_behavior_budget(nmo_engine_t *engine, nmo_workspace_t *workspace)
{
    if (engine->iteration_budget_override) return NMO_OK;
    const nmo_file_state_t *file = eng_store_file_state(nmo_workspace_get_document(workspace));
    for (uint32_t i = 0; file != NULL && i < file->manager_data_count; i++) {
        const nmo_manager_data_t *manager = &file->manager_data[i];
        if (!nmo_guid_equals(manager->guid, NMO_MANAGER_GUID_BEHAVIOR)) continue;
        int32_t budget = NMO_ENGINE_DEFAULT_MAX_ITERATIONS;
        if (manager->chunk != NULL) {
            nmo_chunk_t chunk = *manager->chunk;
            if (nmo_chunk_start_read(&chunk) != NMO_OK ||
                nmo_chunk_seek_identifier(&chunk, 0x58d621aeu) != NMO_OK ||
                nmo_chunk_read_int(&chunk, &budget) != NMO_OK) return NMO_ERR_INVALID_FORMAT;
        }
        engine->options.max_iterations = budget;
    }
    return NMO_OK;
}

nmo_status_t eng_module_open(nmo_engine_t *engine, nmo_workspace_t *workspace,
                             nmo_session_t *session, nmo_document_t *document,
                             int32_t *out_module)
{
    nmo_object_repository_t *repo = eng_store_workspace_repository(workspace);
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
    module->engine = engine;
    module->workspace = workspace;
    module->repo = repo;
    module->offset = offset;
    module->limit = offset + highest;
    module->first_local = 1;
    module->last_local = highest;
    module->session = session;
    module->document = document;
    int32_t index = (int32_t)engine->modules.count - 1;
    nmo_status_t status = nmo_script_model_build(nmo_workspace_get_document(workspace), engine->region_storage, &module->model);
    if (status == NMO_OK) {
        status = module_map_messages(engine, &engine->modules.data[index], first);
    }
    if (status == NMO_OK) {
        status = module_map_attributes(engine, &engine->modules.data[index], first);
    }
    if (status == NMO_OK) status = module_load_behavior_budget(engine, workspace);
    if (out_module != NULL) {
        *out_module = index;
    }
    return status;
}

void eng_free_modules(nmo_engine_t *engine)
{
    for (size_t i = 0; i < engine->modules.count; i++) {
        eng_module_t *module = &engine->modules.data[i];
        nmo_script_model_destroy(module->model);
        eng_storage_free(engine->region_storage, module->message_types);
        eng_storage_free(engine->region_storage, module->attribute_types);
        eng_storage_free(engine->region_storage, module->name);
        eng_storage_free(engine->region_storage, module->loaded);
        if (module->session != NULL) {
            if (module->workspace != NULL) {
                nmo_workspace_destroy(module->workspace);
                nmo_document_release(module->document);
            }
            nmo_session_destroy(module->session);
        }
    }
    eng_storage_free(engine->region_storage, engine->modules.data);
}

int32_t eng_module_owner_index(const nmo_engine_t *engine, const eng_module_t *module)
{
    int32_t source = (int32_t)(module - engine->modules.data);
    if (module->session != NULL) return source;
    for (size_t i = 0; i < engine->modules.count; i++) {
        const eng_module_t *candidate = &engine->modules.data[i];
        if (candidate->repo == module->repo && candidate->session != NULL) return (int32_t)i;
    }
    return source;
}

/* Preserve the primary document's IDs in a private session. Copies can then
 * share its dependencies without mutating the workspace the host owns. */
nmo_status_t eng_own_module(nmo_engine_t *engine, int32_t index)
{
    eng_module_t *module = &engine->modules.data[index];
    if (module->session != NULL) return NMO_OK;
    nmo_context_t *ctx = engine->context;
    nmo_session_t *session = module_create_session(engine, ctx);
    if (session == NULL) return NMO_ERR_NOMEM;
    nmo_object_repository_t *repo = eng_store_session_repository(session);
    nmo_arena_t *arena = nmo_session_get_arena(session);
    nmo_status_t status = NMO_OK;
    size_t count = nmo_object_repository_get_count(module->repo);
    for (size_t i = 0; i < count && status == NMO_OK; i++) {
        const nmo_object_t *source = nmo_object_repository_get_by_index(module->repo, i);
        if (source == NULL) continue;
        nmo_object_t *copy = nmo_object_create(engine->runtime_allocator, source->id, source->class_id);
        if (copy == NULL) {
            status = NMO_ERR_NOMEM;
            break;
        }
        copy->flags = source->flags;
        copy->creation_flags = source->creation_flags;
        copy->save_flags = source->save_flags;
        copy->type_guid = source->type_guid;
        copy->file_id = source->file_id;
        copy->file_index = source->file_index;
        if (source->name != NULL) status = nmo_object_set_name(copy, source->name);
        if (status == NMO_OK && source->chunk != NULL) {
            copy->chunk = nmo_chunk_clone(source->chunk, arena);
            if (copy->chunk == NULL) status = NMO_ERR_NOMEM;
        }
        const nmo_type_descriptor_t *type = nmo_type_query_find_for_object(engine->types, source);
        bool copied = false;
        if (status == NMO_OK && source->state != NULL && source->state_size > 0) {
            status = nmo_object_alloc_state(copy, source->state_size);
            if (status == NMO_OK) {
                if (type != NULL && type->vtable != NULL && type->vtable->copy != NULL) {
                    status = type->vtable->copy(source->state, copy->state, type, arena);
                    copied = status == NMO_OK;
                } else {
                    memcpy(copy->state, source->state, source->state_size);
                }
            }
        }
        if (status == NMO_OK) status = nmo_object_repository_add(repo, &copy);
        if (copy != NULL) {
            if (copied && type->vtable->destroy != NULL) type->vtable->destroy(copy->state, type, session);
            nmo_object_destroy(copy);
        }
    }
    nmo_document_t *document = NULL;
    nmo_workspace_t *workspace = NULL;
    nmo_script_model_t *model = NULL;
    if (status == NMO_OK) status = eng_store_borrow_document(session, &document);
    if (status == NMO_OK) status = nmo_workspace_create(ctx, document, &workspace);
    if (status == NMO_OK) status = nmo_script_model_build(nmo_workspace_get_document(workspace), engine->region_storage, &model);
    if (status != NMO_OK) {
        nmo_script_model_destroy(model);
        nmo_workspace_destroy(workspace);
        nmo_document_release(document);
        nmo_session_destroy(session);
        return status;
    }
    nmo_script_model_destroy(module->model);
    module->model = model;
    module->repo = repo;
    module->session = session;
    module->document = document;
    module->workspace = workspace;
    return NMO_OK;
}

const eng_module_t *eng_module_of(const nmo_engine_t *engine, nmo_object_id_t id,
                                  nmo_object_id_t *out_local)
{
    for (size_t i = 0; engine != NULL && id != 0 && i < engine->modules.count; i++) {
        const eng_module_t *module = &engine->modules.data[i];
        nmo_object_id_t local = id - module->offset;
        if (eng_module_has(module, local)) {
            if (out_local != NULL) {
                *out_local = local;
            }
            return module;
        }
    }
    return NULL;
}

/* An ID of the session outside the module's window: the module of that session owning it. */
nmo_object_id_t eng_module_file_object(const eng_module_t *module, nmo_object_id_t file_id)
{
    if (module == NULL || file_id == 0) {
        return file_id;
    }
    const nmo_object_t *object =
        module->repo != NULL ? nmo_object_repository_find_by_file_id(module->repo, file_id) : NULL;
    return eng_module_id(module, object != NULL ? object->id : file_id);
}

nmo_object_id_t eng_resolve_saved_ref(const eng_module_t *module, eng_saved_refs_t refs, const nmo_ref_t *ref)
{
    if (refs == ENG_SAVED_REFS_EMBEDDED_FILE_ID) return eng_module_file_object(module, ref->raw_id);
    if (refs == ENG_SAVED_REFS_EMBEDDED_RUNTIME) return eng_module_id(module, ref->raw_id);
    return eng_module_id(module, nmo_ref_runtime_id(ref));
}

nmo_object_id_t eng_module_id_outside(const eng_module_t *module, nmo_object_id_t local)
{
    const nmo_engine_t *engine = module->engine;
    for (size_t i = 0; engine != NULL && i < engine->modules.count; i++) {
        const eng_module_t *other = &engine->modules.data[i];
        if (other->repo == module->repo && eng_module_has(other, local)) {
            return local + other->offset;
        }
    }
    return local + module->offset;
}

eng_range_t eng_module_range(const nmo_engine_t *engine, int32_t module)
{
    const eng_module_t *m = &engine->modules.data[module];
    eng_range_t range = {module, m->first_local, m->last_local};
    return range;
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
        status = eng_load_sounds(engine, &range);
    }
    if (status == NMO_OK) {
        status = eng_load_animations(engine, &range);
    }
    if (status == NMO_OK) {
        status = eng_load_characters(engine, &range);
    }
    if (status == NMO_OK) {
        status = eng_load_attributes(engine, &range);
    }
    if (status == NMO_OK) {
        status = eng_load_scene_memberships(engine, &range);
    }
    return status;
}

static int compare_engine_ids(const void *a, const void *b)
{
    nmo_object_id_t x = *(const nmo_object_id_t *)a, y = *(const nmo_object_id_t *)b;
    return x < y ? -1 : x > y;
}

size_t eng_objects_of_class(nmo_engine_t *engine, uint32_t class_id, nmo_object_id_t **out_ids)
{
    *out_ids = NULL;
    size_t count = 0, capacity = 0;
    nmo_object_id_t *ids = NULL;
    for (size_t m = 0; m < engine->modules.count; m++) {
        const eng_module_t *module = &engine->modules.data[m];
        size_t total = module->repo != NULL ? nmo_object_repository_get_count(module->repo) : 0u;
        for (size_t i = 0; i < total; i++) {
            nmo_object_t *object = nmo_object_repository_get_by_index(module->repo, i);
            nmo_object_id_t local = object != NULL ? nmo_object_get_id(object) : 0u;
            if (local == 0 || !eng_module_has(module, local) ||
                (uint32_t)nmo_object_get_class_id(object) != class_id) {
                continue;
            }
            nmo_object_id_t id = eng_module_id(module, local);
            if (eng_map_get(&engine->destroyed, id) >= 0) {
                continue;
            }
            if (!eng_vec_reserve((void **)&ids, &capacity, count + 1u, sizeof(*ids))) {
                free(ids);
                return 0;
            }
            ids[count++] = id;
        }
    }
    if (count > 1) {
        qsort(ids, count, sizeof(*ids), compare_engine_ids);
    }
    *out_ids = ids;
    return count;
}

nmo_object_t *eng_find_object(const nmo_engine_t *engine, nmo_object_id_t id)
{
    if (engine->ending || eng_map_get(&engine->destroyed, id) >= 0) return NULL;
    nmo_object_id_t local = 0;
    const eng_module_t *module = eng_module_of(engine, id, &local);
    return module != NULL ? nmo_object_repository_find_by_id(module->repo, local) : NULL;
}

const void *eng_object_typed_state(const nmo_engine_t *engine, nmo_object_id_t id, nmo_guid_t type)
{
    nmo_object_t *object = id != 0 ? eng_find_object(engine, id) : NULL;
    return object != NULL
        ? nmo_type_query_object_get_ancestor_state_by_guid(engine->types, object, type) : NULL;
}

static const char *runtime_object_name(const nmo_engine_t *engine, nmo_object_id_t id,
                                       const nmo_object_t *object)
{
    int32_t param = eng_map_get(&engine->param_map, id);
    if (param >= 0 && engine->params.data[param].runtime_name != NULL) {
        return engine->params.data[param].runtime_name;
    }
    return nmo_object_get_name(object);
}

nmo_object_id_t eng_object_named(const nmo_engine_t *engine, const char *name, uint32_t class_id)
{
    for (size_t m = 0; engine != NULL && !engine->ending && name != NULL && m < engine->modules.count; m++) {
        const eng_module_t *module = &engine->modules.data[m];
        size_t count = nmo_object_repository_get_count(module->repo);
        for (size_t i = 0; i < count; i++) {
            const nmo_object_t *object = nmo_object_repository_get_by_index(module->repo, i);
            nmo_object_id_t local = nmo_object_get_id(object);
            if (!eng_module_has(module, local)) continue;
            nmo_object_id_t id = eng_module_id(module, local);
            const char *object_name = runtime_object_name(engine, id, object);
            if (object_name != NULL && strcmp(object_name, name) == 0 &&
                eng_map_get(&engine->destroyed, id) < 0 &&
                (class_id == 0 ||
                 nmo_type_registry_is_class_derived_from(
                     engine->types, (uint32_t)nmo_object_get_class_id(object), class_id))) {
                return id;
            }
        }
    }
    return 0;
}

/* The IDs the module of created objects keeps, after the files loaded before its first object */
#define ENG_CREATED_CAPACITY 0x100000u

/*
 * CKContext::CreateObject and CKLevel::AddObject: a new object of the class
 * and name in the module of created objects; 0 when it cannot be made. A new
 * data array is empty. CK gives IDs from one counter, so its class lists
 * (creation order) are in ID order; a file loaded since the last module of
 * created objects was made therefore starts another one after it, keeping
 * the IDs of later objects above that file's.
 */
nmo_object_id_t eng_create_runtime_object(nmo_engine_t *engine, uint32_t class_id, const char *name)
{
    if (class_id == NMO_CID_WAVESOUND && !eng_audio_reserve_sound(engine)) {
        return 0;
    }
    int32_t index = -1;
    if (engine->modules.count > 0 && engine->modules.data[engine->modules.count - 1u].created) {
        index = (int32_t)engine->modules.count - 1;
    }
    if (index < 0) {
        nmo_context_t *ctx = engine->context;
        nmo_session_t *session = module_create_session(engine, ctx);
        if (session == NULL) return 0;
        nmo_document_t *document = NULL;
        nmo_workspace_t *workspace = NULL;
        eng_module_t *module = NULL;
        if (eng_store_borrow_document(session, &document) != NMO_OK ||
            nmo_workspace_create(ctx, document, &workspace) != NMO_OK ||
            !ENG_RUNTIME_PUSH(engine, engine->modules, module)) {
            nmo_workspace_destroy(workspace);
            nmo_document_release(document);
            nmo_session_destroy(session);
            return 0;
        }
        index = (int32_t)engine->modules.count - 1;
        module->engine = engine;
        module->offset = eng_next_engine_id(engine) - 1u;
        module->limit = module->offset + ENG_CREATED_CAPACITY;
        module->first_local = 1;
        module->last_local = ENG_CREATED_CAPACITY;
        module->repo = eng_store_session_repository(session);
        module->session = session;
        module->created = true;
        module->document = document;
        module->workspace = workspace;
    }
    eng_module_t *module = &engine->modules.data[index];
    nmo_object_id_t local = 0;
    if (eng_store_create_object(module->session, (nmo_class_id_t)class_id,
                                name != NULL ? name : "", &local) != NMO_OK ||
        local == 0 || local > ENG_CREATED_CAPACITY) {
        return 0;
    }
    nmo_object_id_t id = module->offset + local;
    if (class_id == NMO_CID_WAVESOUND) eng_sound(engine, id);
    return id;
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

nmo_object_id_t nmo_engine_object_script(const nmo_engine_t *engine, nmo_object_id_t id, uint32_t index)
{
    int32_t at = engine != NULL && id != 0 ? eng_map_get(&engine->object_map, id) : -1;
    if (at < 0 || index >= engine->objects.data[at].script_count) {
        return 0;
    }
    uint32_t script = engine->objects.data[at].first_script + index;
    return engine->nodes.data[engine->indexes.data[script]].id;
}

nmo_status_t nmo_engine_object_rename(nmo_engine_t *engine, nmo_object_id_t id, const char *name)
{
    nmo_object_t *object = engine != NULL && id != 0 ? eng_find_object(engine, id) : NULL;
    return object != NULL ? nmo_object_set_name(object, name) : NMO_ERR_NOT_FOUND;
}

bool nmo_engine_object_has_root_placement(const nmo_engine_t *engine, nmo_object_id_t id)
{
    if (engine == NULL) return false;
    const nmo_3dentity_state_t *entity = eng_object_typed_state(engine, id, CKPGUID_3DENTITY);
    if (entity != NULL) return nmo_ref_runtime_id(&entity->parent) == 0;
    const nmo_2dentity_state_t *overlay = eng_object_typed_state(engine, id, CKPGUID_2DENTITY);
    return overlay != NULL && (!overlay->has_parent || nmo_ref_runtime_id(&overlay->parent) == 0);
}

void eng_mark_dynamic(nmo_engine_t *engine, nmo_object_id_t id)
{
    nmo_object_id_t *slot = NULL;
    if (id != 0 && ENG_RUNTIME_PUSH(engine, engine->dynamic.objects, slot)) {
        *slot = id;
    }
}

bool eng_is_dynamic(const nmo_engine_t *engine, nmo_object_id_t id)
{
    for (size_t i = 0; i < engine->dynamic.objects.count; i++) {
        if (engine->dynamic.objects.data[i] == id) return true;
    }
    for (size_t i = 0; i < engine->dynamic.deleting_count; i++) {
        if (engine->dynamic.deleting_ids[i] == id) return true;
    }
    return false;
}

int32_t eng_module_message_type(const eng_module_t *module, int32_t type)
{
    return module != NULL && type >= 0 && (uint32_t)type < module->message_type_count
               ? module->message_types[type]
               : type;
}

int32_t eng_module_attribute_type(const eng_module_t *module, int32_t type)
{
    return module != NULL && type >= 0 && (uint32_t)type < module->attribute_type_count
               ? module->attribute_types[type]
               : type;
}

/* ============================================================================
 * Loading files
 * ============================================================================ */

void nmo_engine_set_file_writer(nmo_engine_t *engine, nmo_engine_write_file_fn fn,
                                void *user_data)
{
    if (engine != NULL) {
        engine->host.write_file = fn;
        engine->host.write_file_user_data = user_data;
    }
}

void nmo_engine_set_file_system(nmo_engine_t *engine, const nmo_engine_file_system_t *files)
{
    if (engine == NULL) {
        return;
    }
    if (files != NULL) {
        engine->host.files = *files;
    } else {
        memset(&engine->host.files, 0, sizeof(engine->host.files));
    }
}

void nmo_engine_set_file_resolver(nmo_engine_t *engine, nmo_engine_resolve_file_fn fn,
                                  void *user_data)
{
    if (engine != NULL) {
        engine->host.resolve_file = fn;
        engine->host.resolve_file_user_data = user_data;
    }
}

/* Read the file at `path` into a new document of the engine. */
static nmo_status_t module_load(nmo_engine_t *engine, const char *path, int32_t *out_module)
{
    nmo_context_t *ctx = engine->context;
    nmo_session_t *session = ctx ? module_create_session(engine, ctx) : NULL;
    nmo_load_options_t options = nmo_load_options_default();
    if (!session || eng_store_load_file(session, path, &options) != NMO_OK) {
        nmo_session_destroy(session);
        return NMO_ERR_CANT_READ_FILE;
    }
    nmo_document_t *document = NULL;
    nmo_workspace_t *workspace = NULL;
    if (eng_store_borrow_document(session, &document) != NMO_OK ||
        nmo_workspace_create(ctx, document, &workspace) != NMO_OK) {
        nmo_document_release(document);
        nmo_session_destroy(session);
        return NMO_ERR_INVALID_STATE;
    }
    /* Once published, the module owns all three, including on a later parse
     * failure. An allocation failure before publication still belongs here. */
    size_t before = engine->modules.count;
    nmo_status_t status = eng_module_open(engine, workspace, session, document, out_module);
    if (engine->modules.count == before) {
        nmo_workspace_destroy(workspace);
        nmo_document_release(document);
        nmo_session_destroy(session);
    }
    return status;
}

typedef enum file_placement {
    FILE_KEEP_DETACHED,
    FILE_ADD_TO_LEVEL,
    FILE_PLACE_OBJECT_LOAD,
    FILE_MERGE_LEVEL_AS_SCENE,
} file_placement_t;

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

/* The module's objects in repository order, made again when the repository or window changed */
static const eng_module_t *module_loaded(const nmo_engine_t *engine, int32_t file)
{
    if (engine == NULL || file < 0 || (size_t)file >= engine->modules.count) {
        return NULL;
    }
    eng_module_t *module = (eng_module_t *)&engine->modules.data[file]; /* only the cache changes */
    size_t total = nmo_object_repository_get_count(module->repo);
    if (module->loaded != NULL && module->loaded_repo_count == total &&
        module->loaded_first == module->first_local && module->loaded_last == module->last_local) {
        return module;
    }
    if (!eng_storage_reserve(engine->region_storage, (void **)&module->loaded, &module->loaded_capacity,
                             total > 0 ? total : 1u, sizeof(*module->loaded))) return NULL;
    module->loaded_count = 0;
    for (size_t i = 0; i < total; i++) {
        nmo_object_t *object = nmo_object_repository_get_by_index(module->repo, i);
        if (object != NULL && eng_module_has(module, nmo_object_get_id(object))) {
            module->loaded[module->loaded_count++] = eng_module_id(module, nmo_object_get_id(object));
        }
    }
    module->loaded_repo_count = total;
    module->loaded_first = module->first_local;
    module->loaded_last = module->last_local;
    return module;
}

int32_t nmo_engine_loaded_object_count(const nmo_engine_t *engine, int32_t file)
{
    const eng_module_t *module = module_loaded(engine, file);
    return module != NULL ? module->loaded_count : 0;
}

nmo_object_id_t nmo_engine_loaded_object(const nmo_engine_t *engine, int32_t file, int32_t index)
{
    const eng_module_t *module = module_loaded(engine, file);
    return module != NULL && index >= 0 && index < module->loaded_count ? module->loaded[index] : 0;
}

const char *nmo_engine_object_name(const nmo_engine_t *engine, nmo_object_id_t id)
{
    nmo_object_t *object = eng_find_object(engine, id);
    return object != NULL ? runtime_object_name(engine, id, object) : NULL;
}

nmo_object_id_t nmo_engine_object_named(const nmo_engine_t *engine, const char *name,
                                        nmo_class_id_t class_id)
{
    return eng_object_named(engine, name, (uint32_t)class_id);
}

int32_t nmo_engine_object_class(const nmo_engine_t *engine, nmo_object_id_t id)
{
    nmo_object_t *object = eng_find_object(engine, id);
    return object != NULL ? (int32_t)nmo_object_get_class_id(object) : 0;
}

int32_t nmo_engine_object_priority(const nmo_engine_t *engine, nmo_object_id_t target)
{
    if (engine == NULL) return 0;
    nmo_object_t *object = eng_find_object(engine, target);
    const nmo_beobject_state_t *state = object != NULL
        ? (const nmo_beobject_state_t *)nmo_type_query_object_get_ancestor_state_by_guid(engine->types, object,
                                                                                          CKPGUID_BEOBJECT)
        : NULL;
    int32_t at = eng_map_get(&engine->object_map, target);
    return at >= 0 ? engine->objects.data[at].priority : state != NULL ? state->priority : 0;
}

bool nmo_engine_class_is_derived_from(const nmo_engine_t *engine, nmo_class_id_t type,
    nmo_class_id_t base)
{
    return engine != NULL && nmo_type_registry_is_class_derived_from(engine->types, type, base);
}

bool nmo_engine_object_is_derived_from(const nmo_engine_t *engine, nmo_object_id_t id,
                                       nmo_class_id_t base)
{
    int32_t class_id = nmo_engine_object_class(engine, id);
    return class_id > 0 && base > 0 &&
           ((nmo_class_id_t)class_id == base ||
            nmo_type_registry_is_class_derived_from(engine->types,
                                                    (nmo_class_id_t)class_id, base));
}

const nmo_script_node_t *nmo_engine_script_node(const nmo_engine_t *engine, nmo_object_id_t id)
{
    nmo_object_id_t local = 0;
    const eng_module_t *module = eng_module_of(engine, id, &local);
    return module != NULL ? nmo_script_model_find_node(module->model, local) : NULL;
}

size_t nmo_engine_label(const nmo_engine_t *engine, nmo_object_id_t id, char *buffer,
                        size_t buffer_size)
{
    nmo_object_id_t local = 0;
    const eng_module_t *module = eng_module_of(engine, id, &local);
    if (module == NULL) {
        int length = snprintf(buffer, buffer_size, "(none)#%u", (unsigned)id);
        return length > 0 ? (size_t)length : 0u;
    }
    /* The document's label ends in its ID: give the engine's instead */
    size_t length = nmo_script_model_label(module->model, local, NULL, 0);
    char *label = (char *)malloc(length + 1u);
    if (label == NULL) {
        return 0u;
    }
    nmo_script_model_label(module->model, local, label, length + 1u);
    char *hash = strrchr(label, '#');
    if (hash != NULL) {
        *hash = '\0';
    }
    int written = snprintf(buffer, buffer_size, "%s#%u", label, (unsigned)id);
    free(label);
    return written > 0 ? (size_t)written : 0u;
}

int32_t nmo_engine_script_count(const nmo_engine_t *engine)
{
    int32_t count = 0;
    for (size_t i = 0; engine != NULL && i < engine->nodes.count; i++) {
        count += (engine->nodes.data[i].flags & CKBEHAVIOR_SCRIPT) != 0;
    }
    return count;
}

nmo_object_id_t nmo_engine_script_id(const nmo_engine_t *engine, int32_t index)
{
    for (size_t i = 0; engine != NULL && index >= 0 && i < engine->nodes.count; i++) {
        if ((engine->nodes.data[i].flags & CKBEHAVIOR_SCRIPT) != 0 && index-- == 0) {
            return engine->nodes.data[i].id;
        }
    }
    return 0;
}

const char *nmo_engine_loaded_file_name(const nmo_engine_t *engine, int32_t file)
{
    if (engine == NULL || file <= 0 || (size_t)file >= engine->modules.count) {
        return NULL;
    }
    return engine->modules.data[file].name;
}
