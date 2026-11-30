/**
 * @file kernel/object/world_document.c
 * @brief The world's backend over the engine's documents: its modules' objects,
 *        found and walked as eng_find_object and eng_objects_of_class do.
 */

#include "../../engine_internal.h"
#include "format/nmo_object.h"

/* Read the fields directly: this runs for every lookup the engine makes */
static void describe(nmo_object_t *object, nmo_world_object_t *out)
{
    out->class_id = object->class_id;
    out->flags = object->flags;
    out->state = &object->state;
}

static bool document_object(const void *impl, nmo_object_id_t id, nmo_world_object_t *out)
{
    nmo_object_t *object = id != 0 ? eng_find_object((const nmo_engine_t *)impl, id) : NULL;
    if (object == NULL) return false;
    describe(object, out);
    return true;
}

static nmo_class_id_t document_class_of(const void *impl, nmo_object_id_t id)
{
    const nmo_object_t *object = id != 0 ? eng_find_object((const nmo_engine_t *)impl, id) : NULL;
    return object != NULL ? object->class_id : 0;
}

static nmo_object_id_t document_ref(const void *impl, nmo_object_id_t holder, const nmo_ref_t *ref)
{
    return eng_object_ref((const nmo_engine_t *)impl, holder, ref);
}

/* cursor[0]: the module, cursor[1]: the next index in its repository. A walk over an ID range
   reads only the modules whose windows meet it, as a walk over one loaded range did. */
static bool document_next(const void *impl, nmo_class_id_t class_id, nmo_object_id_t first,
                          nmo_object_id_t last, size_t cursor[2], nmo_object_id_t *out_id,
                          nmo_world_object_t *out)
{
    const nmo_engine_t *engine = impl;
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
            describe(object, out);
            return true;
        }
    }
    return false;
}

static const char *document_name(const void *impl, nmo_object_id_t id)
{
    return id != 0 ? nmo_engine_object_name((const nmo_engine_t *)impl, id) : NULL;
}

static bool document_writable(void *impl, nmo_object_id_t id)
{
    return eng_own_object_module((nmo_engine_t *)impl, id);
}

/* An object of a document the engine owns is renamed in its repository, which keeps the
   repository's name index right; one of a shared document gets the engine's own override
   (eng_set_object_name), so the shared document is never written */
static nmo_status_t document_set_name(void *impl, nmo_object_id_t id, const char *name)
{
    nmo_engine_t *engine = impl;
    nmo_object_id_t local = 0;
    const eng_module_t *module = id != 0 ? eng_module_of(engine, id, &local) : NULL;
    if (module == NULL) return NMO_ERR_NOT_FOUND;
    if (engine->modules.data[module->owner].live == NULL) {
        return eng_set_object_name(engine, id, name);
    }
    return nmo_object_repository_rename(module->repo, local, name);
}

static nmo_status_t document_set_flags(void *impl, nmo_object_id_t id, uint32_t flags)
{
    nmo_engine_t *engine = impl;
    nmo_object_t *object = document_writable(engine, id) ? eng_find_object(engine, id) : NULL;
    if (object == NULL) return NMO_ERR_NOT_FOUND;
    object->flags = flags;
    return NMO_OK;
}

const nmo_world_backend_t eng_document_world_backend = {
    .object = document_object,
    .class_of = document_class_of,
    .name = document_name,
    .writable = document_writable,
    .ref = document_ref,
    .next = document_next,
    .set_name = document_set_name,
    .set_flags = document_set_flags,
};
