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

#include "../../engine_internal.h"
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

/* How the engine makes its own documents. Runtime modules share a bounded
 * world region: their arena grows with their content, so a small module does
 * not take a full MiB, and they borrow the context the world already pins. */
nmo_document_desc_t eng_module_document_desc(const nmo_engine_t *engine)
{
    return engine->region_storage
        ? (nmo_document_desc_t){.allocator = engine->region_storage, .arena_block_size = 16384u,
                                .borrow_context = true}
        : (nmo_document_desc_t){0};
}

/* Hold a document the engine made live; NULL, the document released, on failure */
nmo_document_live_t *eng_module_go_live(nmo_document_t *document)
{
    nmo_document_live_t *live = NULL;
    if (document != NULL && nmo_document_live_begin(document, &live) != NMO_OK) {
        nmo_document_release(document);
        return NULL;
    }
    return live;
}

void eng_module_release_document(nmo_document_t *document, nmo_document_live_t *live)
{
    nmo_document_live_end(live);
    nmo_document_release(document);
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

void eng_free_modules(nmo_engine_t *engine)
{
    for (size_t i = 0; i < engine->modules.count; i++) {
        eng_module_t *module = &engine->modules.data[i];
        if (module->shared == NULL) {
            nmo_script_model_destroy(module->model);
        }
        eng_storage_free(engine->region_storage, module->message_types);
        eng_storage_free(engine->region_storage, module->attribute_types);
        eng_storage_free(engine->region_storage, module->name);
        eng_storage_free(engine->region_storage, module->loaded);
        if (module->live != NULL) eng_module_release_document(module->document, module->live);
    }
    eng_storage_free(engine->region_storage, engine->modules.data);
}

int32_t eng_module_owner_index(const nmo_engine_t *engine, const eng_module_t *module)
{
    (void)engine;
    return module->owner;
}

/* Preserve the primary document's IDs in a private live clone. Copies can then
 * share its dependencies without mutating the document the host owns. */
nmo_status_t eng_own_module(nmo_engine_t *engine, int32_t index)
{
    eng_module_t *module = &engine->modules.data[index];
    if (module->live != NULL) return NMO_OK;
    const nmo_document_desc_t desc = eng_module_document_desc(engine);
    nmo_document_t *document = NULL;
    nmo_status_t status = nmo_document_clone(engine->context, module->document, &desc, &document);
    if (status != NMO_OK) return status;
    nmo_document_live_t *live = eng_module_go_live(document);
    if (live == NULL) return NMO_ERR_INVALID_STATE;
    nmo_script_model_t *model = NULL;
    status = nmo_script_model_build(document, engine->region_storage, &model);
    if (status != NMO_OK) {
        eng_module_release_document(document, live);
        return status;
    }
    if (module->shared == NULL) {
        nmo_script_model_destroy(module->model);
    }
    module->shared = NULL;
    module->model = model;
    module->repo = nmo_document_live_repository(live);
    module->document = document;
    module->live = live;
    return NMO_OK;
}

bool eng_own_object_module(nmo_engine_t *engine, nmo_object_id_t id)
{
    if (engine == NULL || id == 0) return false;
    const eng_module_t *module = eng_module_of(engine, id, NULL);
    if (module == NULL) return false;
    return eng_own_module(engine, eng_module_owner_index(engine, module)) == NMO_OK;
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

/* An ID of the document outside the module's window: the module of that document owning it. */
nmo_object_id_t eng_module_file_object(const eng_module_t *module, nmo_object_id_t file_id)
{
    if (module == NULL || file_id == 0) {
        return file_id;
    }
    const nmo_object_t *object =
        module->repo != NULL ? nmo_object_repository_find_by_file_id(module->repo, file_id) : NULL;
    return eng_module_id(module, object != NULL ? object->id : file_id);
}

nmo_object_id_t eng_resolve_saved_ref(const eng_module_t *module, eng_saved_refs_t refs,
                                      const nmo_ref_t *ref)
{
    switch (refs) {
    case ENG_SAVED_REFS_LIVE:
        return module != NULL ? nmo_ref_runtime_id(ref) : 0;
    case ENG_SAVED_REFS_EMBEDDED_FILE_ID:
        return eng_module_file_object(module, ref->raw_id);
    case ENG_SAVED_REFS_EMBEDDED_RUNTIME:
        return eng_module_id(module, ref->raw_id);
    case ENG_SAVED_REFS_DOCUMENT:
    default:
        return eng_module_id(module, nmo_ref_runtime_id(ref));
    }
}

nmo_object_id_t eng_object_ref(const nmo_engine_t *engine, nmo_object_id_t owner,
                               const nmo_ref_t *ref)
{
    nmo_object_id_t local = nmo_ref_runtime_id(ref);
    if (local == 0) {
        return 0;
    }
    nmo_object_id_t id = eng_module_id(eng_module_of(engine, owner, NULL), local);
    return eng_find_object(engine, id) != NULL && eng_map_get(&engine->destroyed, id) < 0 ? id : 0;
}

nmo_object_id_t eng_module_id_outside(const eng_module_t *module, nmo_object_id_t local)
{
    const nmo_engine_t *engine = module->engine;
    for (size_t i = 0; engine != NULL && i < engine->modules.count; i++) {
        const eng_module_t *other = &engine->modules.data[i];
        if (other->owner == module->owner && eng_module_has(other, local)) {
            return local + other->offset;
        }
    }
    return local + module->offset;
}

nmo_object_id_t eng_module_map_id(void *user, nmo_object_id_t local)
{
    const eng_module_map_t *map = user;
    return eng_module_id(&map->engine->modules.data[map->module], local);
}

nmo_status_t eng_world_load_range(nmo_engine_t *engine, int32_t module, nmo_object_id_t first,
                                  nmo_object_id_t last, bool window, bool states)
{
    const eng_module_t *m = &engine->modules.data[module];
    /* An empty document's module takes no IDs */
    if (m->repo == NULL || first == 0 || last < first) return NMO_OK;
    eng_module_map_t map = {engine, module};
    nmo_world_load_desc_t desc = {
        .repository = m->repo, .first = first, .last = last,
        .at = window ? 0u : eng_module_id(m, first), .map = eng_module_map_id, .user = &map,
    };
    nmo_object_id_t at = 0;
    nmo_status_t status = states ? nmo_world_storage_load_states(engine->world, &desc, &at)
                                 : nmo_world_load(engine->world, &desc, &at);
    return status == NMO_OK && at != eng_module_id(m, first) ? NMO_ERR_INVALID_STATE : status;
}

eng_range_t eng_module_range(const nmo_engine_t *engine, int32_t module)
{
    const eng_module_t *m = &engine->modules.data[module];
    eng_range_t range = {module, m->first_local, m->last_local};
    return range;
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

/* The behavior graph's classes: the engine runs it from the nodes, IOs, links, operations and
   parameters it builds at load (a behavior's locals among them), so the world keeps their records
   and not their states */
static const nmo_class_id_t graph_classes[] = {
    NMO_CID_BEHAVIOR, NMO_CID_BEHAVIORIO, NMO_CID_BEHAVIORLINK, NMO_CID_PARAMETERIN,
    NMO_CID_PARAMETEROPERATION, NMO_CID_PARAMETERLOCAL,
};

nmo_status_t eng_world_open(nmo_engine_t *engine)
{
    nmo_world_desc_t desc = {.allocator = engine->runtime_allocator, .types = engine->types};
    nmo_status_t status = nmo_world_create(&desc, &engine->world);
    if (status == NMO_OK) {
        status = nmo_world_storage_leave_states(engine->world, graph_classes,
                                                sizeof(graph_classes) / sizeof(graph_classes[0]));
    }
    return status;
}

const void *eng_graph_state(const nmo_engine_t *engine, nmo_object_id_t id, nmo_class_id_t layer,
                            const eng_module_t **out_module)
{
    *out_module = NULL;
    nmo_class_id_t class_id = nmo_world_class(engine->world, id);
    bool graph = false;
    for (size_t i = 0; i < sizeof(graph_classes) / sizeof(graph_classes[0]); i++) {
        graph = graph || graph_classes[i] == class_id;
    }
    if (!graph) return NULL;
    /* An object made or copied at run time keeps its state in the world, with world IDs */
    const void *kept = nmo_world_get(engine->world, id, layer);
    if (kept != NULL) return kept;
    nmo_object_id_t local = 0;
    const eng_module_t *module = eng_module_of(engine, id, &local);
    nmo_object_t *object =
        module != NULL ? nmo_object_repository_find_by_id(module->repo, local) : NULL;
    const nmo_type_descriptor_t *type = nmo_type_query_find_by_class_id(engine->types, layer);
    const void *state = object != NULL && type != NULL
        ? nmo_type_query_object_get_ancestor_state_by_guid(engine->types, object, type->guid)
        : NULL;
    if (state != NULL) *out_module = module;
    return state;
}

const nmo_parameter_state_t *eng_parameter_saved_state(const nmo_engine_t *engine, nmo_object_id_t id,
                                                       const eng_module_t **io_module,
                                                       nmo_object_id_t *out_holder)
{
    *out_holder = id;
    const nmo_parameter_state_t *state = nmo_world_get(engine->world, id, NMO_CID_PARAMETER);
    if (state != NULL) return state;
    const eng_module_t *graph = NULL;
    state = eng_graph_state(engine, id, NMO_CID_PARAMETER, &graph);
    if (state != NULL) {
        *io_module = graph;
        *out_holder = 0;
    }
    return state;
}

const void *eng_object_typed_state(const nmo_engine_t *engine, nmo_object_id_t id, nmo_guid_t type)
{
    nmo_object_t *object = id != 0 ? eng_find_object(engine, id) : NULL;
    return object != NULL
        ? nmo_type_query_object_get_ancestor_state_by_guid(engine->types, object, type) : NULL;
}

/* A parameter a behavior renamed keeps that name */
static const char *runtime_name(const nmo_engine_t *engine, nmo_object_id_t id)
{
    int32_t param = eng_map_get(&engine->param_map, id);
    return param >= 0 ? engine->params.data[param].runtime_name : NULL;
}

const char *eng_walk_object_name(const nmo_engine_t *engine, const nmo_world_iter_t *it, uint32_t i)
{
    const char *renamed = runtime_name(engine, it->ids[i]);
    return renamed != NULL ? renamed : nmo_world_iter_name(it, i);
}

/* An object goes by its world name unless it is a parameter a behavior renamed */
static bool not_renamed(void *user, nmo_object_id_t id)
{
    return runtime_name(user, id) == NULL;
}

nmo_object_id_t eng_object_named(const nmo_engine_t *engine, const char *name, uint32_t class_id)
{
    if (engine == NULL || engine->ending || name == NULL) return 0;
    bool renamed = false;
    for (size_t i = 0; i < engine->params.count && !renamed; i++) {
        const char *given = engine->params.data[i].runtime_name;
        renamed = given != NULL && strcmp(given, name) == 0;
    }
    if (!renamed) {
        return nmo_world_named(engine->world, name, class_id, not_renamed, (void *)(uintptr_t)engine);
    }
    /* A parameter a behavior renamed goes by `name` (rare): every object's own name, in order */
    nmo_world_query_desc_t all = {.order = NMO_WORLD_ORDER_ENGINE};
    nmo_world_iter_t it;
    nmo_world_query_begin(engine->world, &all, &it);
    while (nmo_world_query_next(&it)) {
        for (uint32_t i = 0; i < it.count; i++) {
            const char *own = eng_walk_object_name(engine, &it, i);
            if (own == NULL || strcmp(own, name) != 0) continue;
            nmo_world_row_t row = nmo_world_iter_row(&it, i);
            if (class_id == 0 || nmo_world_class_is_a(engine->world, row.class_id, class_id)) return it.ids[i];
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
    if (!eng_object_kinds_prepare_create(engine, class_id)) { /* a wave sound's slot */
        return 0;
    }
    int32_t index = -1;
    if (engine->modules.count > 0 && engine->modules.data[engine->modules.count - 1u].created) {
        index = (int32_t)engine->modules.count - 1;
    }
    if (index < 0) {
        const nmo_document_desc_t desc = eng_module_document_desc(engine);
        nmo_document_t *document = nmo_document_create(engine->context, &desc);
        nmo_document_live_t *live = eng_module_go_live(document);
        if (live == NULL) return 0;
        eng_module_t *module = NULL;
        if (!ENG_RUNTIME_PUSH(engine, engine->modules, module)) {
            eng_module_release_document(document, live);
            return 0;
        }
        index = (int32_t)engine->modules.count - 1;
        module->engine = engine;
        module->owner = index;
        module->shared = NULL;
        module->offset = eng_next_engine_id(engine) - 1u;
        module->limit = module->offset + ENG_CREATED_CAPACITY;
        module->first_local = 1;
        module->last_local = ENG_CREATED_CAPACITY;
        module->repo = nmo_document_live_repository(live);
        module->created = true;
        module->document = document;
        module->live = live;
        if (eng_world_load_range(engine, index, module->first_local, module->last_local, true,
                                 true) != NMO_OK) {
            return 0;
        }
    }
    eng_module_t *module = &engine->modules.data[index];
    nmo_object_id_t local = 0;
    if (nmo_document_live_create_object(module->live, (nmo_class_id_t)class_id,
                                        name != NULL ? name : "", NMO_GUID(0u, 0u), &local) != NMO_OK ||
        local == 0 || local > ENG_CREATED_CAPACITY) {
        return 0;
    }
    nmo_object_id_t id = module->offset + local;
    if (eng_world_load_range(engine, index, local, local, false, true) != NMO_OK) {
        (void)nmo_document_live_discard_object(module->live, local); /* none half made */
        return 0;
    }
    eng_object_kinds_created(engine, class_id, id);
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

nmo_status_t eng_document_discard(nmo_engine_t *engine, nmo_object_id_t id)
{
    nmo_object_id_t local = 0;
    const eng_module_t *module = eng_module_of(engine, id, &local);
    if (module == NULL) return NMO_ERR_NOT_FOUND;
    nmo_document_live_t *live = engine->modules.data[eng_module_owner_index(engine, module)].live;
    if (live != NULL) return nmo_document_live_discard_object(live, local);
    if (module->shared != NULL) return NMO_ERR_NOT_SUPPORTED;
    nmo_object_t *object = NULL;
    nmo_status_t status = nmo_object_repository_take(module->repo, local, &object);
    if (status == NMO_OK) nmo_object_destroy(object);
    return status;
}

bool eng_discard_object(nmo_engine_t *engine, nmo_object_id_t id)
{
    (void)eng_document_discard(engine, id);
    return nmo_world_remove(engine->world, id) == NMO_OK;
}

void eng_set_hidden(nmo_engine_t *engine, nmo_object_id_t id, bool hidden)
{
    (void)eng_map_put(&engine->destroyed, id, hidden ? 1 : -1);
    (void)nmo_world_set_hidden(engine->world, id, hidden);
}

nmo_status_t eng_set_object_name(nmo_engine_t *engine, nmo_object_id_t id, const char *name)
{
    return engine != NULL ? nmo_world_set_name(engine->world, id, name) : NMO_ERR_NOT_FOUND;
}

nmo_status_t nmo_engine_object_rename(nmo_engine_t *engine, nmo_object_id_t id, const char *name)
{
    return eng_set_object_name(engine, id, name);
}

bool nmo_engine_object_has_root_placement(const nmo_engine_t *engine, nmo_object_id_t id)
{
    if (engine == NULL) return false;
    const nmo_3dentity_state_t *entity = nmo_world_get(engine->world, id, NMO_CID_3DENTITY);
    if (entity != NULL) return nmo_ref_runtime_id(&entity->parent) == 0;
    const nmo_2dentity_state_t *overlay = nmo_world_get(engine->world, id, NMO_CID_2DENTITY);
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

/* While the engine ends its objects are gone, as for CK's managers ending: lookups of an object's
   name or class find nothing */
const char *nmo_engine_object_name(const nmo_engine_t *engine, nmo_object_id_t id)
{
    if (engine == NULL || engine->ending) return NULL;
    const char *renamed = runtime_name(engine, id);
    if (renamed != NULL) return nmo_world_has(engine->world, id) ? renamed : NULL;
    return nmo_world_name(engine->world, id);
}

nmo_object_id_t nmo_engine_object_named(const nmo_engine_t *engine, const char *name,
                                        nmo_class_id_t class_id)
{
    return eng_object_named(engine, name, (uint32_t)class_id);
}

nmo_world_query_desc_t eng_range_query(const nmo_engine_t *engine, const eng_range_t *range,
                                       nmo_class_id_t class_id, bool derived)
{
    const eng_module_t *module = &engine->modules.data[range->module];
    return (nmo_world_query_desc_t){
        .class_id = class_id,
        .derived = derived,
        .order = NMO_WORLD_ORDER_ENGINE,
        .first_id = eng_module_id(module, range->first),
        .last_id = eng_module_id(module, range->last),
    };
}

int32_t nmo_engine_object_class(const nmo_engine_t *engine, nmo_object_id_t id)
{
    return engine != NULL && !engine->ending ? (int32_t)nmo_world_class(engine->world, id) : 0;
}

int32_t nmo_engine_object_priority(const nmo_engine_t *engine, nmo_object_id_t target)
{
    if (engine == NULL) return 0;
    const nmo_beobject_state_t *state = nmo_world_get(engine->world, target, NMO_CID_BEOBJECT);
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
    nmo_class_id_t class_id = nmo_world_class(engine->world, id);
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
