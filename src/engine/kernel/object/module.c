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
 * the message and attribute managers do when CK loads a file. Objects made
 * at run time (created by blocks, copied, or related to a model) are only
 * the world's, in windows of world IDs (world modules).
 */

#include "../../engine_internal.h"
#include "../world/world.h"
#include "engine/sdk/nmo_engine_object.h"

#include "core/nmo_arena.h"
#include "document/nmo_document_load.h"
#include "document/nmo_load_options.h"
#include "document/nmo_object_source.h"
#include "format/nmo_file_state.h"
#include "format/nmo_object.h"
#include "format/nmo_chunk_api.h"
#include "format/nmo_data.h"
#include "object/nmo_manager_guids.h"
#include "object/builtin/nmo_2dentity_schemas.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_beobject_schemas.h"
#include "object/builtin/nmo_timemanager_schemas.h"
#include "object/builtin/nmo_attributemanager_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_context.h"
#include "object/nmo_object_enum_defs.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_query.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* A document's arena grows with its content from blocks this small, so a small file does not take
   a full block of the document default (1 MiB) */
#define ENG_FILE_ARENA_BLOCK 16384u

void eng_file_load_setup(const nmo_engine_file_options_t *files, const nmo_allocator_t *storage,
                         nmo_document_desc_t *out_desc, nmo_load_options_t *out_options)
{
    *out_desc = (nmo_document_desc_t){
        .allocator = storage,
        .arena_block_size = files->arena_block_size != 0 ? files->arena_block_size
                                                         : ENG_FILE_ARENA_BLOCK,
        .borrow_context = storage != NULL,
    };
    *out_options = nmo_load_options_default();
    /* Nothing reads the chunks once their states are decoded */
    if (!files->keep_chunks) out_options->flags |= NMO_LOAD_DISCARD_CHUNKS;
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

#ifdef NMO_ENGINE_GUARD_DOCUMENTS
static uint64_t guard_mix(uint64_t hash, uint64_t value)
{
    return (hash ^ value) * 1099511628211ull;
}

/* Every object of the document: its ID, class, flags, name and its type's hash of its state */
static uint64_t document_fingerprint(const nmo_type_registry_t *types, const nmo_document_t *document)
{
    const nmo_object_repository_t *repo = nmo_document_get_repository(document);
    size_t count = repo != NULL ? nmo_object_repository_get_count(repo) : 0u;
    uint64_t hash = guard_mix(14695981039346656037ull, count);
    for (size_t i = 0; i < count; i++) {
        const nmo_object_t *object = nmo_object_repository_read_at(repo, i);
        if (object == NULL) continue;
        hash = guard_mix(hash, nmo_object_get_id(object));
        hash = guard_mix(hash, (uint64_t)nmo_object_get_class_id(object));
        hash = guard_mix(hash, nmo_object_get_flags(object));
        for (const char *name = nmo_object_get_name(object); name != NULL && *name != 0; name++) {
            hash = guard_mix(hash, (unsigned char)*name);
        }
        const nmo_type_descriptor_t *type =
            nmo_type_registry_find_by_class_id_inherited(types, nmo_object_get_class_id(object));
        const void *state = nmo_object_read_state(object);
        if (state != NULL && type != NULL && type->vtable != NULL && type->vtable->hash != NULL) {
            hash = guard_mix(hash, type->vtable->hash(state));
        }
    }
    return hash;
}

void eng_module_guard_open(nmo_engine_t *engine, eng_module_t *module)
{
    module->guard = module->document != NULL ? document_fingerprint(engine->types, module->document) : 0u;
}

/* The engine never writes a document it reads: one that changed while it ran aborts */
void eng_module_guard_check(const nmo_engine_t *engine, const eng_module_t *module, size_t index)
{
    if (module->document == NULL || document_fingerprint(engine->types, module->document) == module->guard) {
        return;
    }
    fprintf(stderr, "NMO_ENGINE_GUARD_DOCUMENTS: the document of module %zu changed while the engine ran\n",
            index);
    abort();
}
#endif

/* The engine ID after every module's: where a new module's IDs start.
 * Modules are appended with non-decreasing `limit`, so the last entry holds the high-water mark. */
nmo_object_id_t eng_next_engine_id(const nmo_engine_t *engine)
{
    if (engine == NULL || engine->modules.count == 0u) {
        return 1u;
    }
    const eng_module_t *modules = NMO_ARRAY_DATA(eng_module_t, &engine->modules);
    return modules[engine->modules.count - 1u].limit + 1u;
}

static void free_world_model(nmo_engine_t *engine, eng_module_t *module);

void eng_free_modules(nmo_engine_t *engine)
{
    for (size_t i = 0; i < engine->modules.count; i++) {
        eng_module_t *module = &NMO_ARRAY_DATA(eng_module_t, &engine->modules)[i];
        if (module->shared == NULL) {
            nmo_script_model_destroy(module->model);
        }
#ifdef NMO_ENGINE_GUARD_DOCUMENTS
        eng_module_guard_check(engine, module, i);
#endif
        free_world_model(engine, module);
        eng_storage_free(engine->world_allocator, module->message_types);
        eng_storage_free(engine->world_allocator, module->attribute_types);
        eng_storage_free(engine->world_allocator, module->name);
        eng_storage_free(engine->world_allocator, module->loaded);
        if (module->owns_document) nmo_document_release(module->document);
    }
    nmo_array_dispose(&engine->modules);
}

int32_t eng_module_owner_index(const nmo_engine_t *engine, const eng_module_t *module)
{
    (void)engine;
    return module->owner;
}

const eng_module_t *eng_module_of(const nmo_engine_t *engine, nmo_object_id_t id,
                                  nmo_object_id_t *out_local)
{
    if (engine == NULL || id == 0u || engine->modules.count == 0u) {
        return NULL;
    }
    /* Modules are appended with monotonically non-decreasing `limit` and disjoint
     * non-empty windows [offset + first_local, limit]. Lower bound on `limit >= id`
     * lands directly on the first module that can own `id` (skipping any trailing
     * empty modules that share the previous module's limit). */
    const eng_module_t *modules = NMO_ARRAY_DATA(eng_module_t, &engine->modules);
    size_t lo = 0u;
    size_t hi = engine->modules.count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2u;
        if (modules[mid].limit < id) {
            lo = mid + 1u;
        } else {
            hi = mid;
        }
    }
    if (lo < engine->modules.count) {
        const eng_module_t *module = &modules[lo];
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

const eng_module_t *eng_module_document(const eng_module_t *module)
{
    if (module == NULL || (module->flags & ENG_MODULE_WORLD) == 0) return module;
    return module->origin >= 0 ? &NMO_ARRAY_DATA(eng_module_t, &module->engine->modules)[module->origin] : NULL;
}

/* An ID of the document outside the module's window: the module of that document owning it. */
nmo_object_id_t eng_module_file_object(const eng_module_t *module, nmo_object_id_t file_id)
{
    module = eng_module_document(module);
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
    return eng_find_object(engine, id) != NULL ? id : 0;
}

nmo_object_id_t eng_module_id_outside(const eng_module_t *module, nmo_object_id_t local)
{
    if ((module->flags & ENG_MODULE_WORLD) != 0) {
        const eng_module_t *document = eng_module_document(module);
        return document != NULL ? eng_module_id(document, local) : local;
    }
    const nmo_engine_t *engine = module->engine;
    for (size_t i = 0; engine != NULL && i < engine->modules.count; i++) {
        const eng_module_t *other = &NMO_ARRAY_DATA(eng_module_t, &engine->modules)[i];
        if (other->owner == module->owner && (other->flags & ENG_MODULE_WORLD) == 0 &&
            eng_module_has(other, local)) {
            return local + other->offset;
        }
    }
    return local + module->offset;
}

nmo_object_id_t eng_module_map_id(void *user, nmo_object_id_t local)
{
    const eng_module_map_t *map = user;
    return eng_module_id(&NMO_ARRAY_DATA(eng_module_t, &map->engine->modules)[map->module], local);
}

nmo_status_t eng_world_load_window(nmo_engine_t *engine, int32_t module)
{
    const eng_module_t *m = &NMO_ARRAY_DATA(eng_module_t, &engine->modules)[module];
    /* An empty document's module takes no IDs */
    if (m->repo == NULL || m->first_local == 0 || m->last_local < m->first_local) return NMO_OK;
    eng_module_map_t map = {engine, module};
    nmo_world_load_desc_t desc = {
        .repository = m->repo, .first = m->first_local, .last = m->last_local,
        .map = eng_module_map_id, .user = &map,
    };
    nmo_object_id_t at = 0;
    nmo_status_t status = nmo_world_load(engine->world, &desc, &at);
    return status == NMO_OK && at != eng_module_id(m, m->first_local) ? NMO_ERR_INVALID_STATE : status;
}

static int32_t *duplicate_types(nmo_allocator_t *storage, const int32_t *types, uint32_t count)
{
    int32_t *copy = count > 0 ? eng_storage_calloc(storage, count, sizeof(int32_t)) : NULL;
    if (copy != NULL) {
        memcpy(copy, types, count * sizeof(int32_t));
    }
    return copy;
}

int32_t eng_world_module_open(nmo_engine_t *engine, int32_t owner, nmo_object_id_t count)
{
    const eng_module_t *origin = &NMO_ARRAY_DATA(eng_module_t, &engine->modules)[owner];
    eng_module_t module = {
        .engine = engine, .owner = origin->owner, .flags = ENG_MODULE_WORLD,
        /* a copy of created objects names no document */
        .origin = (origin->flags & ENG_MODULE_WORLD) != 0 ? -1 : owner,
    };
    module.message_types = duplicate_types(engine->world_allocator, origin->message_types, origin->message_type_count);
    module.message_type_count = module.message_types != NULL ? origin->message_type_count : 0u;
    module.attribute_types = duplicate_types(engine->world_allocator, origin->attribute_types, origin->attribute_type_count);
    module.attribute_type_count = module.attribute_types != NULL ? origin->attribute_type_count : 0u;
    /* The slot first, so that nothing fails once the world gave the IDs */
    nmo_object_id_t first = 0, expected = eng_next_engine_id(engine);
    eng_module_t *slot = NULL;
    if (module.message_type_count != origin->message_type_count ||
        module.attribute_type_count != origin->attribute_type_count ||
        !NMO_ARRAY_RESERVE(eng_module_t, &engine->modules, engine->modules.count + 1u, engine->world_allocator) ||
        nmo_world_reserve(engine->world, count, &first) != NMO_OK || first != expected ||
        !NMO_ARRAY_PUSH(&engine->modules, engine->world_allocator, slot)) {
        eng_storage_free(engine->world_allocator, module.message_types);
        eng_storage_free(engine->world_allocator, module.attribute_types);
        return -1;
    }
    module.first_local = first;
    module.last_local = module.limit = first + count - 1u;
    module.taken = count;
    *slot = module;
    return (int32_t)engine->modules.count - 1;
}

int32_t eng_world_module_take(nmo_engine_t *engine, int32_t owner, nmo_object_id_t count,
                              nmo_object_id_t *out_first)
{
    eng_module_t *origin = &NMO_ARRAY_DATA(eng_module_t, &engine->modules)[owner];
    /* The created objects' window gives its next IDs while they fit; IDs it cannot give are
       taken all the same, as the counter of a document's IDs runs on */
    if (origin->created) {
        nmo_object_id_t room = origin->last_local - origin->first_local + 1u;
        bool fits = origin->taken <= room && count <= room - origin->taken;
        nmo_object_id_t first = origin->first_local + origin->taken;
        origin->taken = count <= UINT32_MAX - origin->taken ? origin->taken + count : UINT32_MAX;
        if (fits) {
            *out_first = first;
            return owner;
        }
    }
    int32_t index = eng_world_module_open(engine, owner, count);
    if (index >= 0) *out_first = NMO_ARRAY_DATA(eng_module_t, &engine->modules)[index].first_local;
    return index;
}

eng_range_t eng_module_range(const nmo_engine_t *engine, int32_t module)
{
    const eng_module_t *m = &NMO_ARRAY_DATA(eng_module_t, &engine->modules)[module];
    eng_range_t range = {module, m->first_local, m->last_local};
    return range;
}

static int compare_engine_ids(const void *a, const void *b)
{
    nmo_object_id_t x = *(const nmo_object_id_t *)a, y = *(const nmo_object_id_t *)b;
    return x < y ? -1 : x > y;
}

/* The objects of a world module's window, of class `class_id` exactly (0: any), in ID order;
   malloc'd, the count or 0 */
static size_t world_module_objects(const nmo_engine_t *engine, const eng_module_t *module,
                                   uint32_t class_id, nmo_object_id_t **out_ids)
{
    nmo_world_query_desc_t window = {
        .class_id = (nmo_class_id_t)class_id, .order = NMO_WORLD_ORDER_ENGINE,
        .first_id = module->first_local, .last_id = module->last_local,
    };
    return nmo_world_collect(engine->world, &window, out_ids);
}

size_t eng_objects_of_class(nmo_engine_t *engine, uint32_t class_id, nmo_object_id_t **out_ids)
{
    *out_ids = NULL;
    size_t count = 0, capacity = 0;
    nmo_object_id_t *ids = NULL;
    for (size_t m = 0; m < engine->modules.count; m++) {
        const eng_module_t *module = &NMO_ARRAY_DATA(eng_module_t, &engine->modules)[m];
        if ((module->flags & ENG_MODULE_WORLD) != 0) {
            nmo_object_id_t *made = NULL;
            size_t n = world_module_objects(engine, module, class_id, &made);
            for (size_t i = 0; i < n; i++) {
                if (!eng_storage_reserve(engine->host_allocator, (void **)&ids, &capacity, count + 1u,
                                         sizeof(*ids))) {
                    eng_storage_free(engine->host_allocator, made);
                    eng_storage_free(engine->host_allocator, ids);
                    return 0;
                }
                ids[count++] = made[i];
            }
            eng_storage_free(engine->host_allocator, made);
            continue;
        }
        size_t total = module->repo != NULL ? nmo_object_repository_get_count(module->repo) : 0u;
        for (size_t i = 0; i < total; i++) {
            const nmo_object_t *object = nmo_object_repository_read_at(module->repo, i);
            nmo_object_id_t local = object != NULL ? nmo_object_get_id(object) : 0u;
            if (local == 0 || !eng_module_has(module, local) ||
                (uint32_t)nmo_object_get_class_id(object) != class_id) {
                continue;
            }
            /* the world says which are there: a document keeps what was destroyed or discarded */
            nmo_object_id_t id = eng_module_id(module, local);
            if (!nmo_world_has(engine->world, id)) {
                continue;
            }
            if (!eng_storage_reserve(engine->host_allocator, (void **)&ids, &capacity, count + 1u,
                                     sizeof(*ids))) {
                eng_storage_free(engine->host_allocator, ids);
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

const nmo_object_t *eng_find_object(const nmo_engine_t *engine, nmo_object_id_t id)
{
    /* The world says whether it is there: a document keeps what the engine destroyed or
       discarded */
    if (engine->ending || !nmo_world_has(engine->world, id)) return NULL;
    nmo_object_id_t local = 0;
    const eng_module_t *module = eng_module_of(engine, id, &local);
    return module != NULL && module->repo != NULL ? nmo_object_repository_read_by_id(module->repo, local)
                                                  : NULL;
}

/* The behavior graph's classes: the engine runs it from the nodes, IOs, links, operations and
   parameters it builds at load (a behavior's locals among them), so for the rows a file loads the
   world keeps their records and not their states */
/* The classes whose loaded rows keep no state in the world: the behavior graph's and the
   parameters', whose values the engine keeps in their eng_param_t (eng_graph_state reads a loaded
   one's state in its document) */
static const nmo_class_id_t graph_classes[] = {
    NMO_CID_BEHAVIOR, NMO_CID_BEHAVIORIO, NMO_CID_BEHAVIORLINK, NMO_CID_PARAMETERIN,
    NMO_CID_PARAMETEROPERATION, NMO_CID_PARAMETERLOCAL, NMO_CID_PARAMETEROUT, NMO_CID_PARAMETER,
};

static void beobject_add(void *user, nmo_world_t *world, nmo_object_id_t id, void *data)
{
    (void)world;
    nmo_engine_t *engine = (nmo_engine_t *)user;
    eng_object_t *object = (eng_object_t *)data;
    object->id = id;
    object->order = engine->next_object_order++;
    ++engine->beobject_generation;
}

static void beobject_remove(void *user, nmo_world_t *world, nmo_object_id_t id, void *data)
{
    (void)world;
    nmo_engine_t *engine = (nmo_engine_t *)user;
    if (engine->ending) return;
    eng_object_t *object = (eng_object_t *)data;
    ++engine->beobject_generation;
    uint32_t first_script = object->first_script;
    for (uint32_t s = 0; s < object->script_count; s++) {
        int32_t script = NMO_ARRAY_DATA(int32_t, &engine->indexes)[first_script + s];
        eng_node_t *snode = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[script];
        if (snode->script_host == id) {
            snode->script_host = 0u;
        }
    }
    object->first_script = 0u;
    object->script_count = 0u;
    eng_free_indexes(engine, first_script);
    for (size_t k = 0; k < engine->listed.count; k++) {
        if (NMO_ARRAY_DATA(eng_listed_t, &engine->listed)[k].id == id) {
            memmove(&NMO_ARRAY_DATA(eng_listed_t, &engine->listed)[k], &NMO_ARRAY_DATA(eng_listed_t, &engine->listed)[k + 1],
                    (engine->listed.count - k - 1u) * sizeof(eng_listed_t));
            engine->listed.count--;
            break;
        }
    }
}

nmo_status_t eng_world_open(nmo_engine_t *engine)
{
    nmo_world_desc_t desc = {
        .allocator = engine->world_allocator,
        .types = engine->types,
        .scratch_allocator = engine->host_allocator,
    };
    nmo_status_t status = nmo_world_create(&desc, &engine->world);
    if (status == NMO_OK) {
        engine->world->engine_owned = true;
        status = nmo_world_storage_leave_states(engine->world, graph_classes,
                                                sizeof(graph_classes) / sizeof(graph_classes[0]));
    }
    if (status == NMO_OK) {
        const nmo_component_desc_t vis_desc = {
            .kind = NMO_COMPONENT_SPARSE,
            .size = sizeof(uint8_t),
            .align = 1u,
        };
        status = nmo_world_register_component(engine->world, &vis_desc, &engine->visibility_cid);
    }
    if (status == NMO_OK) {
        const nmo_component_desc_t beobject_desc = {
            .kind = NMO_COMPONENT_SPARSE,
            .size = sizeof(eng_object_t),
            .align = _Alignof(eng_object_t),
            .hooks = {.user = engine, .add = beobject_add, .remove = beobject_remove},
        };
        status = nmo_world_register_component(engine->world, &beobject_desc, &engine->beobject_cid);
    }
    if (status == NMO_OK) {
        status = eng_register_array_components(engine);
    }
    if (status == NMO_OK) {
        status = eng_register_attribute_components(engine);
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
    const nmo_object_t *object = module != NULL && module->repo != NULL
                               ? nmo_object_repository_read_by_id(module->repo, local) : NULL;
    const nmo_type_descriptor_t *type = nmo_type_query_find_by_class_id(engine->types, layer);
    const void *state = object != NULL && type != NULL
        ? nmo_type_query_object_read_ancestor_state_by_guid(engine->types, object, type->guid)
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
    const nmo_object_t *object = id != 0 ? eng_find_object(engine, id) : NULL;
    return object != NULL
        ? nmo_type_query_object_read_ancestor_state_by_guid(engine->types, object, type) : NULL;
}

const char *eng_walk_object_name(const nmo_engine_t *engine, const nmo_world_iter_t *it, uint32_t i)
{
    (void)engine;
    return nmo_world_iter_name(it, i);
}

nmo_object_id_t eng_object_named(const nmo_engine_t *engine, const char *name, uint32_t class_id)
{
    if (engine == NULL || engine->ending || name == NULL) return 0;
    return nmo_world_named(engine->world, name, (nmo_class_id_t)class_id, NULL, NULL);
}

/* The IDs the module of created objects keeps, after the files loaded before its first object */
#define ENG_CREATED_CAPACITY 0x100000u

/* What a world module's script model reads: the world over the module's window, with the names
   copied (the world's can be renamed or go) and the origin document's message names */
struct eng_world_model {
    nmo_object_source_t source;
    nmo_world_source_t window;
    nmo_object_source_t origin; /* message names; `origin.message_name` NULL for none */
    nmo_arena_t *names;
};

static void free_world_model(nmo_engine_t *engine, eng_module_t *module)
{
    if (module->world_model == NULL) return;
    nmo_arena_destroy(module->world_model->names);
    eng_storage_free(engine->world_allocator, module->world_model);
    module->world_model = NULL;
}

static nmo_class_id_t world_model_class(void *user, nmo_object_id_t id)
{
    const eng_world_model_t *model = user;
    return model->window.source.class_of(model->window.source.user, id);
}

static const void *world_model_state(void *user, nmo_object_id_t id)
{
    const eng_world_model_t *model = user;
    return model->window.source.state(model->window.source.user, id);
}

static const void *world_model_layer(void *user, nmo_object_id_t id, const nmo_type_descriptor_t *layer)
{
    const eng_world_model_t *model = user;
    return model->window.source.layer(model->window.source.user, id, layer);
}

static const char *world_model_name(void *user, nmo_object_id_t id)
{
    eng_world_model_t *model = user;
    const char *name = model->window.source.name(model->window.source.user, id);
    if (name == NULL) return NULL;
    size_t size = strlen(name) + 1u;
    char *kept = nmo_arena_alloc(model->names, size, 1u);
    if (kept != NULL) memcpy(kept, name, size);
    return kept;
}

static bool world_model_next(void *user, size_t *cursor, nmo_object_id_t *out_id)
{
    const eng_world_model_t *model = user;
    return model->window.source.next(model->window.source.user, cursor, out_id);
}

static nmo_status_t world_model_message_name(void *user, uint32_t index, char *buffer, size_t size)
{
    const eng_world_model_t *model = user;
    return model->origin.message_name != NULL
        ? model->origin.message_name(model->origin.user, index, buffer, size) : NMO_ERR_NOT_FOUND;
}

nmo_status_t eng_world_module_model(nmo_engine_t *engine, int32_t index)
{
    eng_module_t *module = &NMO_ARRAY_DATA(eng_module_t, &engine->modules)[index];
    nmo_object_id_t given = module->taken < module->last_local - module->first_local + 1u
                                ? module->taken : module->last_local - module->first_local + 1u;
    nmo_script_model_destroy(module->model);
    module->model = NULL;
    free_world_model(engine, module);
    if (given == 0) return NMO_OK;
    eng_world_model_t *model = eng_storage_calloc(engine->world_allocator, 1, sizeof(*model));
    if (model == NULL) return NMO_ERR_NOMEM;
    module->world_model = model;
    model->names = nmo_arena_create(engine->world_allocator, 4096u);
    nmo_status_t status = model->names != NULL ? NMO_OK : NMO_ERR_NOMEM;
    if (status == NMO_OK) {
        status = nmo_world_object_source(engine->world, module->first_local,
                                         module->first_local + given - 1u, &model->window);
    }
    const eng_module_t *document = eng_module_document(module);
    if (status == NMO_OK && document != NULL && document->document != NULL &&
        nmo_document_object_source(document->document, &model->origin) != NMO_OK) {
        model->origin.message_name = NULL;
    }
    if (status != NMO_OK) {
        free_world_model(engine, module);
        return status;
    }
    model->source = (nmo_object_source_t){
        .user = model,
        .types = engine->types,
        .behaviors = nmo_context_get_bb_registry(engine->context),
        .class_of = world_model_class,
        .state = world_model_state,
        .layer = world_model_layer,
        .name = world_model_name,
        .next = world_model_next,
        .message_name = world_model_message_name,
    };
    status = nmo_script_model_build_from(&model->source, engine->world_allocator, &module->model);
    if (status != NMO_OK) free_world_model(engine, module);
    return status;
}

/* The module of created objects, a world module: the last module when it is one, else a new
   one after every module's IDs; -1 on failure */
static int32_t created_module(nmo_engine_t *engine)
{
    if (engine->modules.count > 0 &&
        NMO_ARRAY_DATA(eng_module_t, &engine->modules)[engine->modules.count - 1u].created &&
        NMO_ARRAY_DATA(eng_module_t, &engine->modules)[engine->modules.count - 1u].taken < ENG_CREATED_CAPACITY) {
        return (int32_t)engine->modules.count - 1;
    }
    nmo_object_id_t first = 0, expected = eng_next_engine_id(engine);
    eng_module_t *module = NULL;
    if (!NMO_ARRAY_RESERVE(eng_module_t, &engine->modules, engine->modules.count + 1u, engine->world_allocator) ||
        nmo_world_reserve(engine->world, ENG_CREATED_CAPACITY, &first) != NMO_OK ||
        first != expected || !NMO_ARRAY_PUSH(&engine->modules, engine->world_allocator, module)) {
        return -1;
    }
    int32_t index = (int32_t)engine->modules.count - 1;
    module->engine = engine;
    module->owner = index;
    module->flags = ENG_MODULE_WORLD;
    module->origin = -1;
    module->first_local = first;
    module->last_local = module->limit = first + ENG_CREATED_CAPACITY - 1u;
    module->created = true;
    return index;
}

bool eng_add_new_object(nmo_engine_t *engine, nmo_object_id_t id, uint32_t class_id,
                        const char *name)
{
    if (nmo_world_add(engine->world, id, (nmo_class_id_t)class_id, name != NULL ? name : "") != NMO_OK) {
        return false;
    }
    if (nmo_world_storage_create_state(engine->world, id) != NMO_OK) {
        (void)nmo_world_remove(engine->world, id);
        return false;
    }
    return true;
}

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
    int32_t index = created_module(engine);
    if (index < 0) return 0;
    eng_module_t *module = &NMO_ARRAY_DATA(eng_module_t, &engine->modules)[index];
    /* An ID past the window is taken all the same */
    nmo_object_id_t taken = module->taken++;
    if (taken >= ENG_CREATED_CAPACITY) return 0;
    nmo_object_id_t id = module->first_local + taken;
    if (!eng_add_new_object(engine, id, class_id, name)) return 0;
    eng_object_kinds_created(engine, class_id, id);
    return id;
}

nmo_object_id_t nmo_engine_object_script(const nmo_engine_t *engine, nmo_object_id_t id, uint32_t index)
{
    const eng_object_t *object = eng_beobject_find(engine, id);
    if (object == NULL || index >= object->script_count) {
        return 0;
    }
    uint32_t script = object->first_script + index;
    return NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[NMO_ARRAY_DATA(int32_t, &engine->indexes)[script]].id;
}

bool eng_discard_object(nmo_engine_t *engine, nmo_object_id_t id)
{
    bool dynamic = eng_is_dynamic(engine, id);
    if (eng_world_unregister(engine->world, id, dynamic) != NMO_OK) return false;
    eng_unmark_dynamic(engine, id);
    if (engine->mesh_box_dirty.count != 0u) {
        eng_map_remove(&engine->mesh_box_dirty, id);
    }
    engine->entity_membership_version++;
    return true;
}

bool eng_destroyed(const nmo_engine_t *engine, nmo_object_id_t id)
{
    return nmo_world_class(engine->world, id) == 0;
}

void eng_set_hidden(nmo_engine_t *engine, nmo_object_id_t id, bool hidden)
{
    if (nmo_world_set_hidden(engine->world, id, hidden) == NMO_OK) {
        int32_t eidx = eng_map_get(&engine->entity_map, id);
        if (eidx >= 0 && (size_t)eidx < eng_entity_count(engine)) {
            eng_entity_t *entity = eng_entity_at(engine, (size_t)eidx);
            if (!entity->destroyed) {
                entity->hidden = hidden;
            }
        }
        engine->entity_membership_version++;
        engine->attributes.version++;
    }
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

static void dynamic_compact(nmo_engine_t *engine)
{
    nmo_object_id_t *ids = NMO_ARRAY_DATA(nmo_object_id_t, &engine->dynamic.objects);
    size_t count = engine->dynamic.objects.count;
    size_t write = 0u;
    for (size_t i = 0u; i < count; i++) {
        nmo_object_id_t id = ids[i];
        if (id == 0u) continue;
        ids[write] = id;
        (void)eng_map_put(&engine->dynamic.object_map, id, (int32_t)write);
        write++;
    }
    engine->dynamic.objects.count = write;
    engine->dynamic.dead_count = 0u;
}

void eng_mark_dynamic(nmo_engine_t *engine, nmo_object_id_t id)
{
    if (engine == NULL || id == 0u) {
        return;
    }
    if (eng_map_get(&engine->dynamic.object_map, id) >= 0) {
        return;
    }
    if (engine->dynamic.objects.count > (size_t)INT32_MAX) {
        return;
    }
    nmo_object_id_t *slot = NULL;
    if (!NMO_ARRAY_PUSH(&engine->dynamic.objects, engine->world_allocator, slot)) {
        return;
    }
    *slot = id;
    int32_t idx = (int32_t)(engine->dynamic.objects.count - 1u);
    if (!eng_map_put(&engine->dynamic.object_map, id, idx)) {
        engine->dynamic.objects.count--;
    }
}

void eng_unmark_dynamic(nmo_engine_t *engine, nmo_object_id_t id)
{
    if (engine == NULL || id == 0u) {
        return;
    }
    int32_t pos = eng_map_get(&engine->dynamic.object_map, id);
    if (pos < 0) {
        return;
    }
    nmo_object_id_t *ids = NMO_ARRAY_DATA(nmo_object_id_t, &engine->dynamic.objects);
    if ((size_t)pos < engine->dynamic.objects.count && ids[pos] == id) {
        ids[pos] = 0u;
        engine->dynamic.dead_count++;
    }
    eng_map_remove(&engine->dynamic.object_map, id);
    if (engine->dynamic.objects.count >= 64u &&
        engine->dynamic.dead_count * 2u >= engine->dynamic.objects.count) {
        dynamic_compact(engine);
    }
}

bool eng_is_dynamic(const nmo_engine_t *engine, nmo_object_id_t id)
{
    if (engine == NULL || id == 0u) {
        return false;
    }
    return eng_map_get(&engine->dynamic.object_map, id) >= 0 ||
           eng_map_get(&engine->dynamic.deleting_map, id) >= 0;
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
    eng_module_t *module = (eng_module_t *)&NMO_ARRAY_DATA(eng_module_t, &engine->modules)[file]; /* only the cache changes */
    if ((module->flags & ENG_MODULE_WORLD) != 0) {
        /* Its objects now, in ID order (made again each time: no file asks for one) */
        nmo_object_id_t *ids = NULL;
        size_t count = world_module_objects(engine, module, 0, &ids);
        bool kept = eng_storage_reserve(engine->world_allocator, (void **)&module->loaded,
                                        &module->loaded_capacity, count > 0 ? count : 1u,
                                        sizeof(*module->loaded));
        if (kept && count != 0) memcpy(module->loaded, ids, count * sizeof(*ids));
        module->loaded_count = kept ? (int32_t)count : 0;
        eng_storage_free(engine->host_allocator, ids);
        return kept ? module : NULL;
    }
    size_t total = nmo_object_repository_get_count(module->repo);
    if (module->loaded != NULL && module->loaded_repo_count == total &&
        module->loaded_first == module->first_local && module->loaded_last == module->last_local) {
        return module;
    }
    if (!eng_storage_reserve(engine->world_allocator, (void **)&module->loaded, &module->loaded_capacity,
                             total > 0 ? total : 1u, sizeof(*module->loaded))) return NULL;
    module->loaded_count = 0;
    for (size_t i = 0; i < total; i++) {
        const nmo_object_t *object = nmo_object_repository_read_at(module->repo, i);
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
    const eng_module_t *module = &NMO_ARRAY_DATA(eng_module_t, &engine->modules)[range->module];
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
    const eng_object_t *object = eng_beobject_find(engine, target);
    return object != NULL ? object->priority : state != NULL ? state->priority : 0;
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
    if (engine == NULL || id == 0u) {
        return NULL;
    }
    int32_t idx = eng_map_get(&engine->node_map, id);
    if (idx >= 0 && (size_t)idx < engine->nodes.count) {
        const eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[idx];
        if (node->model_module < engine->modules.count) {
            const eng_module_t *mod = &NMO_ARRAY_DATA(eng_module_t, &engine->modules)[node->model_module];
            size_t count = 0u;
            const nmo_script_node_t *nodes =
                mod->model != NULL ? nmo_script_model_nodes(mod->model, &count) : NULL;
            /* Created modules rebuild their model when their object window changes. */
            if (nodes != NULL && node->model_node_index < count &&
                nodes[node->model_node_index].id == id - mod->offset) {
                return &nodes[node->model_node_index];
            }
        }
    }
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
    char *label = (char *)eng_storage_alloc(engine->host_allocator, length + 1u);
    if (label == NULL) {
        return 0u;
    }
    nmo_script_model_label(module->model, local, label, length + 1u);
    char *hash = strrchr(label, '#');
    if (hash != NULL) {
        *hash = '\0';
    }
    int written = snprintf(buffer, buffer_size, "%s#%u", label, (unsigned)id);
    eng_storage_free(engine->host_allocator, label);
    return written > 0 ? (size_t)written : 0u;
}

int32_t nmo_engine_script_count(const nmo_engine_t *engine)
{
    int32_t count = 0;
    for (size_t i = 0; engine != NULL && i < engine->nodes.count; i++) {
        count += (NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[i].flags & CKBEHAVIOR_SCRIPT) != 0;
    }
    return count;
}

nmo_object_id_t nmo_engine_script_id(const nmo_engine_t *engine, int32_t index)
{
    for (size_t i = 0; engine != NULL && index >= 0 && i < engine->nodes.count; i++) {
        if ((NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[i].flags & CKBEHAVIOR_SCRIPT) != 0 && index-- == 0) {
            return NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[i].id;
        }
    }
    return 0;
}

const char *nmo_engine_loaded_file_name(const nmo_engine_t *engine, int32_t file)
{
    if (engine == NULL || file <= 0 || (size_t)file >= engine->modules.count) {
        return NULL;
    }
    return NMO_ARRAY_DATA(eng_module_t, &engine->modules)[file].name;
}
