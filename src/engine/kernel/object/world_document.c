/**
 * @file kernel/object/world_document.c
 * @brief The world's backend over the engine's documents: its modules' objects,
 *        found and walked as eng_find_object and eng_objects_of_class do.
 */

#include "../../engine_internal.h"
#include "format/nmo_object.h"

static const nmo_engine_t *engine_of(const nmo_world_t *world)
{
    return (const nmo_engine_t *)world->impl;
}

/* A document object's row: one column, the state, at its start (read the fields directly:
   this runs for every lookup the engine makes) */
static void fill_row(const nmo_world_t *world, nmo_object_t *object, nmo_world_row_t *out)
{
    *out = (nmo_world_row_t){
        .columns = &object->state,
        .strides = nmo_world_one_column_strides,
        .column_of = object->state != NULL ? nmo_world_class_columns(world, object->class_id)
                                           : nmo_world_no_columns,
        .row = 0,
        .class_id = object->class_id,
    };
}

static bool document_resolve(const nmo_world_t *world, nmo_object_id_t id, nmo_world_row_t *out)
{
    nmo_object_t *object = eng_find_object(engine_of(world), id);
    if (object == NULL) return false;
    fill_row(world, object, out);
    return true;
}

static nmo_class_id_t document_class_of(const nmo_world_t *world, nmo_object_id_t id)
{
    const nmo_object_t *object = eng_find_object(engine_of(world), id);
    return object != NULL ? object->class_id : 0;
}

static uint32_t document_flags(const nmo_world_t *world, nmo_object_id_t id)
{
    const nmo_object_t *object = eng_find_object(engine_of(world), id);
    return object != NULL ? object->flags : 0u;
}

static const char *document_name(const nmo_world_t *world, nmo_object_id_t id)
{
    return nmo_engine_object_name(engine_of(world), id);
}

/* Documents hold layers only */
static void *document_get(const nmo_world_t *world, nmo_object_id_t id, nmo_component_id_t c)
{
    nmo_object_t *object = eng_find_object(engine_of(world), id);
    if (object == NULL || object->state == NULL || !nmo_world_class_has(world, object->class_id, c)) {
        return NULL;
    }
    return object->state;
}

static nmo_object_id_t document_ref(const nmo_world_t *world, nmo_object_id_t holder,
                                    const nmo_ref_t *ref)
{
    return eng_object_ref(engine_of(world), holder, ref);
}

/* The next live object after the cursor in engine order, of exactly `class_id` (0: any) and
   with an ID in [first, last] (0, 0: any). cursor[0]: the module, cursor[1]: the next index
   in its repository. A walk over an ID range reads only the modules whose windows meet it, as
   a walk over one loaded range did. */
static nmo_object_t *document_next(const nmo_engine_t *engine, nmo_class_id_t class_id,
                                   nmo_object_id_t first, nmo_object_id_t last, size_t cursor[2],
                                   nmo_object_id_t *out_id)
{
    bool ranged = first != 0 || last != 0;
    for (; cursor[0] < engine->modules.count; cursor[0]++, cursor[1] = 0) {
        const eng_module_t *module = &engine->modules.data[cursor[0]];
        nmo_object_id_t window_first = eng_module_id(module, module->first_local);
        if (ranged && (window_first > last || module->limit < first)) continue;
        size_t total = module->repo != NULL ? nmo_object_repository_get_count(module->repo) : 0u;
        while (cursor[1] < total) {
            nmo_object_t *object = nmo_object_repository_get_by_index(module->repo, cursor[1]++);
            nmo_object_id_t local = object != NULL ? nmo_object_get_id(object) : 0u;
            if (local == 0 || !eng_module_has(module, local) ||
                (class_id != 0 && nmo_object_get_class_id(object) != class_id)) {
                continue;
            }
            nmo_object_id_t id = eng_module_id(module, local);
            if (ranged && (id < first || id > last)) continue;
            if (eng_map_get(&engine->destroyed, id) >= 0) continue;
            *out_id = id;
            return object;
        }
    }
    return NULL;
}

/* For a derived walk in class order: the next class at or after `from` that derives from
   `base`, or NMO_WORLD_CLASS_LIMIT for none */
static nmo_class_id_t next_derived_class(const nmo_world_t *world, nmo_class_id_t base, size_t from)
{
    for (size_t cid = from; base < NMO_WORLD_CLASS_LIMIT && cid < NMO_WORLD_CLASS_LIMIT; cid++) {
        if (nmo_world_class_has(world, (nmo_class_id_t)cid, (nmo_component_id_t)base)) {
            return (nmo_class_id_t)cid;
        }
    }
    return NMO_WORLD_CLASS_LIMIT;
}

/* One object per range. cursor[2]: the class a derived walk in class order is at */
static bool document_query_next(nmo_world_iter_t *it)
{
    const nmo_world_t *world = it->world;
    const nmo_engine_t *engine = engine_of(world);
    const nmo_world_query_desc_t *desc = &it->desc;
    nmo_object_t *object = NULL;
    nmo_object_id_t id = 0;
    if (desc->derived && desc->order == NMO_WORLD_ORDER_CLASS) {
        for (;;) {
            nmo_class_id_t cid = next_derived_class(world, desc->class_id, it->cursor[2]);
            if (cid >= NMO_WORLD_CLASS_LIMIT) return false;
            it->cursor[2] = cid;
            object = document_next(engine, cid, desc->first_id, desc->last_id, it->cursor, &id);
            if (object != NULL) break;
            it->cursor[0] = it->cursor[1] = 0;
            it->cursor[2] = (size_t)cid + 1u;
        }
    } else if (desc->derived) {
        do {
            object = document_next(engine, 0, desc->first_id, desc->last_id, it->cursor, &id);
            if (object == NULL) return false;
        } while (desc->class_id >= NMO_WORLD_CLASS_LIMIT ||
                 !nmo_world_class_has(world, object->class_id, (nmo_component_id_t)desc->class_id));
    } else {
        object = document_next(engine, desc->class_id, desc->first_id, desc->last_id, it->cursor,
                               &id);
        if (object == NULL) return false;
    }
    it->id = id;
    it->ids = &it->id;
    it->count = 1;
    fill_row(world, object, &it->row);
    return true;
}

static bool document_writable(nmo_world_t *world, nmo_object_id_t id)
{
    return eng_own_object_module((nmo_engine_t *)world->impl, id);
}

/* An object of a document the engine owns is renamed in its repository, which keeps the
   repository's name index right; one of a shared document gets the engine's own override
   (eng_set_object_name), so the shared document is never written */
static nmo_status_t document_set_name(nmo_world_t *world, nmo_object_id_t id, const char *name)
{
    nmo_engine_t *engine = world->impl;
    nmo_object_id_t local = 0;
    const eng_module_t *module = eng_module_of(engine, id, &local);
    if (module == NULL) return NMO_ERR_NOT_FOUND;
    if (engine->modules.data[module->owner].live == NULL) {
        return eng_set_object_name(engine, id, name);
    }
    return nmo_object_repository_rename(module->repo, local, name);
}

static nmo_status_t document_set_flags(nmo_world_t *world, nmo_object_id_t id, uint32_t flags)
{
    nmo_engine_t *engine = world->impl;
    nmo_object_t *object = document_writable(world, id) ? eng_find_object(engine, id) : NULL;
    if (object == NULL) return NMO_ERR_NOT_FOUND;
    object->flags = flags;
    return NMO_OK;
}

const nmo_world_backend_t eng_document_world_backend = {
    .resolve = document_resolve,
    .class_of = document_class_of,
    .flags = document_flags,
    .name = document_name,
    .get = document_get,
    .ref = document_ref,
    .query_next = document_query_next,
    .writable = document_writable,
    .set_name = document_set_name,
    .set_flags = document_set_flags,
};
