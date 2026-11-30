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

/* The engine's name for an object of a document it shares, else its document's */
static const char *object_name(const nmo_engine_t *engine, nmo_object_id_t id,
                               const nmo_object_t *object)
{
    const char *override = NULL;
    return eng_name_override(engine, id, &override) ? override : nmo_object_get_name(object);
}

static const char *document_name(const nmo_world_t *world, nmo_object_id_t id)
{
    const nmo_engine_t *engine = engine_of(world);
    const nmo_object_t *object = eng_find_object(engine, id);
    return object != NULL ? object_name(engine, id, object) : NULL;
}

/* Documents hold layers only */
static void *document_get(const nmo_world_t *world, nmo_object_id_t id, nmo_component_id_t c)
{
    nmo_object_t *object = eng_find_object(engine_of(world), id);
    if (object == NULL || object->state == NULL ||
        !nmo_world_class_has(world, object->class_id, c)) {
        return NULL;
    }
    return object->state;
}

static nmo_object_id_t document_ref(const nmo_world_t *world, nmo_object_id_t holder,
                                    const nmo_ref_t *ref)
{
    return eng_object_ref(engine_of(world), holder, ref);
}

/* A document's states hold its own IDs: through the holder's module window */
static nmo_object_id_t document_ref_id(const nmo_world_t *world, nmo_object_id_t holder,
                                       nmo_object_id_t id)
{
    const eng_module_t *module = eng_module_of(engine_of(world), holder, NULL);
    return module != NULL ? eng_module_id(module, id) : 0;
}

/* The target's ID in the holder's document; none in another document */
static bool document_ref_to(const nmo_world_t *world, nmo_object_id_t holder,
                            nmo_object_id_t target, nmo_ref_t *out)
{
    const nmo_engine_t *engine = engine_of(world);
    const eng_module_t *from = eng_module_of(engine, holder, NULL);
    if (from == NULL) return false;
    if (target == 0) {
        *out = nmo_ref_from_id(0);
        return true;
    }
    nmo_object_id_t local = 0;
    const eng_module_t *to = eng_module_of(engine, target, &local);
    if (to == NULL || to->owner != from->owner) return false;
    *out = nmo_ref_from_id(local);
    return true;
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

/* For a derived walk in class order: the first class at or after `from` that derives from
   the walk's class, 0 for none. Classes below NMO_WORLD_CLASS_LIMIT are tried in turn; the
   ones above it, which the class table does not list, are found among the live objects. */
static nmo_class_id_t next_derived_class(const nmo_world_t *world,
                                         const nmo_world_query_desc_t *desc, size_t from)
{
    for (size_t cid = from; cid < NMO_WORLD_CLASS_LIMIT; cid++) {
        if (nmo_world_class_is_a(world, (nmo_class_id_t)cid, desc->class_id)) {
            return (nmo_class_id_t)cid;
        }
    }
    nmo_class_id_t best = 0;
    size_t cursor[2] = {0, 0};
    nmo_object_id_t id = 0;
    const nmo_object_t *object;
    while ((object = document_next(engine_of(world), 0, desc->first_id, desc->last_id, cursor,
                                   &id)) != NULL) {
        nmo_class_id_t cid = object->class_id;
        if (cid >= NMO_WORLD_CLASS_LIMIT && cid >= from && (best == 0 || cid < best) &&
            nmo_world_class_is_a(world, cid, desc->class_id)) {
            best = cid;
        }
    }
    return best;
}

/* One object per range. A derived walk takes the classes nmo_world_class_is_a puts under its
   class; every class (class 0) has nothing to derive and goes in engine order. cursor[2]: the
   class a derived walk in class order is at. */
static bool document_query_next(nmo_world_iter_t *it)
{
    const nmo_world_t *world = it->world;
    const nmo_engine_t *engine = engine_of(world);
    const nmo_world_query_desc_t *desc = &it->desc;
    bool derived = desc->derived && desc->class_id != 0;
    nmo_object_t *object = NULL;
    nmo_object_id_t id = 0;
    if (derived && desc->order == NMO_WORLD_ORDER_CLASS) {
        for (;;) {
            nmo_class_id_t cid = next_derived_class(world, desc, it->cursor[2]);
            if (cid == 0) return false;
            it->cursor[2] = cid;
            object = document_next(engine, cid, desc->first_id, desc->last_id, it->cursor, &id);
            if (object != NULL) break;
            it->cursor[0] = it->cursor[1] = 0;
            it->cursor[2] = (size_t)cid + 1u;
        }
    } else if (derived) {
        do {
            object = document_next(engine, 0, desc->first_id, desc->last_id, it->cursor, &id);
            if (object == NULL) return false;
        } while (!nmo_world_class_is_a(world, object->class_id, desc->class_id));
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

/* The repositories in engine order, as the walks go, with each object in hand. Only an object whose
   document name matches is asked for the engine's own name; when one of those goes by `name`
   (rare), every object is */
static nmo_object_id_t document_named(const nmo_world_t *world, const char *name,
                                      nmo_class_id_t class_id, nmo_world_keep_fn keep, void *user)
{
    const nmo_engine_t *engine = engine_of(world);
    bool renamed = false;
    for (size_t i = 0; i < engine->object_names.count && !renamed; i++) {
        const char *given = engine->object_names.data[i];
        renamed = given != NULL && strcmp(given, name) == 0;
    }
    for (size_t m = 0; m < engine->modules.count; m++) {
        const eng_module_t *module = &engine->modules.data[m];
        size_t count = module->repo != NULL ? nmo_object_repository_get_count(module->repo) : 0u;
        for (size_t i = 0; i < count; i++) {
            const nmo_object_t *object = nmo_object_repository_get_by_index(module->repo, i);
            nmo_object_id_t local = object != NULL ? nmo_object_get_id(object) : 0u;
            if (local == 0) continue;
            const char *own = renamed ? NULL : nmo_object_get_name(object);
            if (!renamed && (own == NULL || strcmp(own, name) != 0)) continue;
            if (!eng_module_has(module, local)) continue;
            nmo_object_id_t id = eng_module_id(module, local);
            own = object_name(engine, id, object);
            if (own == NULL || strcmp(own, name) != 0 || eng_map_get(&engine->destroyed, id) >= 0) {
                continue;
            }
            if ((class_id == 0 || nmo_world_class_is_a(world, object->class_id, class_id)) &&
                (keep == NULL || keep(user, id))) {
                return id;
            }
        }
    }
    return 0;
}

/* The walk's one object is the one before the cursor in its module's repository */
static const char *document_iter_name(const nmo_world_iter_t *it, uint32_t i)
{
    (void)i;
    const nmo_engine_t *engine = engine_of(it->world);
    const eng_module_t *module = &engine->modules.data[it->cursor[0]];
    const nmo_object_t *object = nmo_object_repository_get_by_index(module->repo, it->cursor[1] - 1u);
    return object_name(engine, it->id, object);
}

static bool document_writable(nmo_world_t *world, nmo_object_id_t id)
{
    return eng_own_object_module((nmo_engine_t *)world->impl, id);
}

/* The engine's destroyed map hides objects from every lookup over the documents already */
static nmo_status_t document_set_hidden(nmo_world_t *world, nmo_object_id_t id, bool hidden)
{
    (void)hidden;
    return eng_module_of(engine_of(world), id, NULL) != NULL ? NMO_OK : NMO_ERR_NOT_FOUND;
}

/* Already the engine's own: a document of its own or one it copied */
static bool document_writable_in_place(nmo_world_t *world, nmo_object_id_t id)
{
    const nmo_engine_t *engine = engine_of(world);
    const eng_module_t *module = eng_module_of(engine, id, NULL);
    return module != NULL && engine->modules.data[eng_module_owner_index(engine, module)].live != NULL;
}

/* The live arena of the document that holds the object (a range made at run time borrows its
   owner's), owning the document first */
static nmo_arena_t *document_arena(nmo_world_t *world, nmo_object_id_t id)
{
    nmo_engine_t *engine = (nmo_engine_t *)world->impl;
    const eng_module_t *module = eng_module_of(engine, id, NULL);
    if (module == NULL) return NULL;
    int32_t owner = eng_module_owner_index(engine, module);
    if (eng_own_module(engine, owner) != NMO_OK) return NULL;
    return nmo_document_live_arena(engine->modules.data[owner].live);
}

/* An object of a document the engine owns is renamed in its repository, which keeps the
   repository's name index right (and a name given while the document was shared follows); one
   of a shared document gets the engine's own name, so the shared document is never written */
static nmo_status_t document_set_name(nmo_world_t *world, nmo_object_id_t id, const char *name)
{
    nmo_engine_t *engine = world->impl;
    nmo_object_id_t local = 0;
    const eng_module_t *module = eng_module_of(engine, id, &local);
    if (module == NULL || eng_find_object(engine, id) == NULL) return NMO_ERR_NOT_FOUND;
    if (engine->modules.data[module->owner].live == NULL) {
        return eng_override_name(engine, id, name, true);
    }
    nmo_object_repository_t *repo = module->repo;
    nmo_status_t status = eng_override_name(engine, id, name, false);
    return status == NMO_OK ? nmo_object_repository_rename(repo, local, name) : status;
}

/* The documents hold the objects already, in the windows the engine gave their modules: a load
   answers where the first one is. A new window (`at` 0) is the one the engine opened last over
   the repository: a document loaded twice has two */
static nmo_status_t document_load(nmo_world_t *world, const nmo_world_load_desc_t *desc,
                                  nmo_object_id_t *out_first)
{
    const nmo_engine_t *engine = engine_of(world);
    if (desc->at != 0) {
        *out_first = desc->at;
        return NMO_OK;
    }
    for (size_t i = engine->modules.count; i-- > 0;) {
        const eng_module_t *module = &engine->modules.data[i];
        if (module->repo == desc->repository && eng_module_has(module, desc->first)) {
            *out_first = eng_module_id(module, desc->first);
            return NMO_OK;
        }
    }
    return NMO_ERR_NOT_FOUND;
}

/* Out of its document: one the engine owns discards it, one the engine alone holds gives it up; a
   shared document keeps it (NMO_ERR_NOT_SUPPORTED: the engine hides it instead) */
static nmo_status_t document_remove(nmo_world_t *world, nmo_object_id_t id)
{
    nmo_engine_t *engine = world->impl;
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

/* Object Copy's session copied the documents' states, which are current there */
static nmo_status_t document_copy_state(nmo_world_t *world, nmo_object_id_t copy,
                                        nmo_object_id_t original, nmo_object_id_map_fn map,
                                        void *user)
{
    (void)map;
    (void)user;
    const nmo_engine_t *engine = engine_of(world);
    return eng_find_object(engine, copy) != NULL && eng_find_object(engine, original) != NULL
               ? NMO_OK : NMO_ERR_NOT_FOUND;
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
    .ref_id = document_ref_id,
    .ref_to = document_ref_to,
    .query_next = document_query_next,
    .iter_name = document_iter_name,
    .named = document_named,
    .writable = document_writable,
    .writable_in_place = document_writable_in_place,
    .set_hidden = document_set_hidden,
    .arena = document_arena,
    .set_name = document_set_name,
    .set_flags = document_set_flags,
    .load = document_load,
    .copy_state = document_copy_state,
    .remove = document_remove,
};
