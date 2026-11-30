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
    out->name = object->name;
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
static bool document_next(const void *impl, nmo_class_id_t class_id, nmo_object_id_t first, nmo_object_id_t last,
                          size_t cursor[2], nmo_object_id_t *out_id, nmo_world_object_t *out)
{
    const nmo_engine_t *engine = impl;
    bool ranged = first != 0 || last != 0;
    for (; cursor[0] < engine->modules.count; cursor[0]++, cursor[1] = 0) {
        const eng_module_t *module = &engine->modules.data[cursor[0]];
        if (ranged && (eng_module_id(module, module->first_local) > last || module->limit < first)) continue;
        size_t total = module->repo != NULL ? nmo_object_repository_get_count(module->repo) : 0u;
        while (cursor[1] < total) {
            nmo_object_t *object = nmo_object_repository_get_by_index(module->repo, cursor[1]++);
            nmo_object_id_t local = object != NULL ? nmo_object_get_id(object) : 0u;
            if (local == 0 || !eng_module_has(module, local) ||
                (class_id != 0 && nmo_object_get_class_id(object) != class_id)) {
                continue;
            }
            nmo_object_id_t id = eng_module_id(module, local);
            if ((ranged && (id < first || id > last)) || eng_map_get(&engine->destroyed, id) >= 0) continue;
            *out_id = id;
            describe(object, out);
            return true;
        }
    }
    return false;
}

static nmo_status_t document_set_name(const void *impl, nmo_object_id_t id, const char *name)
{
    nmo_object_id_t local = 0;
    const eng_module_t *module = eng_module_of((const nmo_engine_t *)impl, id, &local);
    return module != NULL ? nmo_object_repository_rename(module->repo, local, name) : NMO_ERR_NOT_FOUND;
}

static void document_set_flags(const void *impl, nmo_object_id_t id, uint32_t flags)
{
    nmo_object_t *object = id != 0 ? eng_find_object((const nmo_engine_t *)impl, id) : NULL;
    if (object != NULL) object->flags = flags;
}

const nmo_world_backend_t eng_document_world_backend = {
    .object = document_object,
    .class_of = document_class_of,
    .ref = document_ref,
    .next = document_next,
    .set_name = document_set_name,
    .set_flags = document_set_flags,
};
