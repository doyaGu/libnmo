/**
 * @file kernel/object/world_check.c
 * @brief NMO_ENGINE_CHECK_WORLD: the engine's world answers from its
 *        documents, as without the check, while a world that keeps its objects
 *        itself (kernel/world/storage.c) runs beside them; every answer is asked
 *        of both and compared.
 *
 * The storage world gets every window the engine opens, in the same order, so
 * the IDs agree, and the objects in it: a module's document range when the
 * module opens, then each object made or copied into a window, each object
 * taken out of a document, each rename. Records written through the world are
 * written to both. An object whose state is written through nmo_world_get_mut
 * stays marked until the frame ends, when its state is copied again; until
 * then its state is not compared. Objects the engine destroys or hides stay in
 * the storage world and are filtered by the engine's destroyed map, as the
 * documents' answers are.
 *
 * What the check keeps beside the storage world (the marks, whether the IDs
 * went apart) lives where the storage world does, the engine's runtime storage,
 * so a region restore brings them back together; only the counts of what was
 * compared and found live in host memory and survive restores.
 *
 * Compared: presence, class, flags, name, layers, rows, references held in a
 * state's own bytes (the document's translated ID against the storage's), and
 * every walk's objects in order, at the walk's start. A state's values are the
 * load's copies by construction and are not compared. A difference is written
 * to stderr (the first CHECK_REPORT_LIMIT) and counted, and the run goes on;
 * when the windows go apart, nothing more is compared.
 */

#include "../../engine_internal.h"
#include "format/nmo_object.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK_REPORT_LIMIT 40u

/* Host memory: kept across region restores */
typedef struct check_counts {
    uint64_t compared, differences;
} check_counts_t;

/* The engine's runtime storage, beside the storage world it describes */
struct eng_world_check {
    nmo_world_t *storage;
    nmo_allocator_t *allocator;        /* the engine's runtime allocator */
    nmo_object_id_t *dirty;            /* written through get_mut this frame */
    size_t dirty_count, dirty_capacity;
    bool broken;                       /* the IDs went apart */
    check_counts_t *counts;
};

static const nmo_world_backend_t *const documents = &eng_document_world_backend;

static nmo_engine_t *engine_of(const nmo_world_t *world)
{
    return (nmo_engine_t *)world->impl;
}

static void differ(eng_world_check_t *check, const char *what, nmo_object_id_t id,
                   const char *format, ...)
{
    check->counts->differences++;
    if (check->counts->differences > CHECK_REPORT_LIMIT) return;
    fprintf(stderr, "world check: %s, object %u: ", what, id);
    va_list args;
    va_start(args, format);
    vfprintf(stderr, format, args);
    va_end(args);
    fputc('\n', stderr);
}

/* The check, when answers are compared now */
static eng_world_check_t *checking(const nmo_world_t *world)
{
    const nmo_engine_t *engine = engine_of(world);
    eng_world_check_t *check = engine->world_check;
    return check != NULL && !check->broken && !engine->ending ? check : NULL;
}

/* The check, when the storage world is kept in step now */
static eng_world_check_t *mirroring(const nmo_engine_t *engine)
{
    eng_world_check_t *check = engine->world_check;
    return check != NULL && !check->broken ? check : NULL;
}

static bool hidden(const nmo_engine_t *engine, nmo_object_id_t id)
{
    return eng_map_get(&engine->destroyed, id) >= 0;
}

static bool storage_has(const eng_world_check_t *check, const nmo_engine_t *engine,
                        nmo_object_id_t id)
{
    return !hidden(engine, id) && nmo_world_has(check->storage, id);
}

/* ---- keeping the storage world in step ---- */

/* A module's references: its document's IDs as the engine maps them */
typedef struct module_map {
    const nmo_engine_t *engine;
    int32_t module;
} module_map_t;

static nmo_object_id_t map_local(void *user, nmo_object_id_t local)
{
    const module_map_t *map = user;
    return eng_module_id(&map->engine->modules.data[map->module], local);
}

static bool is_dirty(const eng_world_check_t *check, nmo_object_id_t id)
{
    for (size_t i = 0; i < check->dirty_count; i++) {
        if (check->dirty[i] == id) return true;
    }
    return false;
}

static void mark_dirty(eng_world_check_t *check, nmo_object_id_t id)
{
    if (is_dirty(check, id)) return;
    if (check->dirty_count == check->dirty_capacity) {
        size_t capacity = check->dirty_capacity ? check->dirty_capacity * 2 : 16;
        nmo_object_id_t *grown = nmo_alloc(check->allocator, capacity * sizeof(*grown),
                                           _Alignof(nmo_object_id_t));
        if (grown == NULL) {
            check->broken = true;
            return;
        }
        if (check->dirty_count != 0) {
            memcpy(grown, check->dirty, check->dirty_count * sizeof(*grown));
        }
        if (check->dirty != NULL) nmo_free(check->allocator, check->dirty);
        check->dirty = grown;
        check->dirty_capacity = capacity;
    }
    check->dirty[check->dirty_count++] = id;
}

/* Copy the document's state of a written object again */
static void copy_again(eng_world_check_t *check, const nmo_engine_t *engine, nmo_object_id_t id)
{
    nmo_object_id_t local = 0;
    const eng_module_t *module = eng_module_of(engine, id, &local);
    const nmo_object_t *object =
        module != NULL ? nmo_object_repository_find_by_id(module->repo, local) : NULL;
    if (object == NULL || !nmo_world_has(check->storage, id)) return;
    module_map_t map = {engine, (int32_t)(module - engine->modules.data)};
    nmo_status_t status =
        nmo_world_storage_copy_state(check->storage, id, object, map_local, &map);
    if (status != NMO_OK) differ(check, "state copy", id, "status %d", (int)status);
}

void eng_world_check_frame_end(nmo_engine_t *engine)
{
    eng_world_check_t *check = mirroring(engine);
    if (check == NULL) return;
    for (size_t i = 0; i < check->dirty_count; i++) copy_again(check, engine, check->dirty[i]);
    check->dirty_count = 0;
}

/* Load the module's objects [first, last] into the storage world, `at` as for a load */
static nmo_status_t load_range(eng_world_check_t *check, const nmo_engine_t *engine,
                               int32_t index, nmo_object_id_t first, nmo_object_id_t last,
                               nmo_object_id_t at, nmo_object_id_t *out_first)
{
    const eng_module_t *module = &engine->modules.data[index];
    if (module->repo == NULL) {
        return at == 0 ? nmo_world_reserve(check->storage, last - first + 1u, out_first)
                       : NMO_OK;
    }
    module_map_t map = {engine, index};
    nmo_world_load_desc_t desc = {
        .repository = module->repo, .first = first, .last = last, .at = at,
        .map = map_local, .user = &map,
    };
    return nmo_world_load(check->storage, &desc, out_first);
}

void eng_world_check_module(nmo_engine_t *engine, int32_t index)
{
    eng_world_check_t *check = mirroring(engine);
    const eng_module_t *module = &engine->modules.data[index];
    /* An empty document's module takes no IDs */
    if (check == NULL || module->last_local < module->first_local) return;
    nmo_object_id_t expected = module->offset + module->first_local, first = 0;
    nmo_status_t status = load_range(check, engine, index, module->first_local,
                                     module->last_local, 0, &first);
    if (status != NMO_OK || first != expected) {
        differ(check, "module window", expected, "storage window %u, status %d", first,
               (int)status);
        check->broken = true;
    }
}

void eng_world_check_objects(nmo_engine_t *engine, int32_t index, nmo_object_id_t first,
                             nmo_object_id_t last)
{
    eng_world_check_t *check = mirroring(engine);
    if (check == NULL) return;
    nmo_object_id_t at = eng_module_id(&engine->modules.data[index], first), out = 0;
    nmo_status_t status = load_range(check, engine, index, first, last, at, &out);
    if (status != NMO_OK) differ(check, "new objects", at, "status %d", (int)status);
}

void eng_world_check_discard(nmo_engine_t *engine, nmo_object_id_t id)
{
    eng_world_check_t *check = mirroring(engine);
    if (check == NULL) return;
    nmo_status_t status = nmo_world_remove(check->storage, id);
    if (status != NMO_OK) differ(check, "discard", id, "status %d", (int)status);
}

void eng_world_check_rename(nmo_engine_t *engine, nmo_object_id_t id, const char *name)
{
    eng_world_check_t *check = mirroring(engine);
    if (check == NULL) return;
    nmo_status_t status = nmo_world_set_name(check->storage, id, name);
    if (status != NMO_OK) differ(check, "rename", id, "status %d", (int)status);
}

/* ---- comparing answers ---- */

/* A row's state, at its first layer; NULL for none */
static const uint8_t *row_state(const nmo_world_row_t *row)
{
    for (nmo_component_id_t c = 1; c < NMO_WORLD_CLASS_LIMIT; c++) {
        const void *state = nmo_world_row_get(row, c);
        if (state != NULL) return state;
    }
    return NULL;
}

static bool check_resolve(const nmo_world_t *world, nmo_object_id_t id, nmo_world_row_t *out)
{
    bool found = documents->resolve(world, id, out);
    eng_world_check_t *check = checking(world);
    if (check == NULL) return found;
    const nmo_engine_t *engine = engine_of(world);
    nmo_world_row_t row;
    bool stored = storage_has(check, engine, id) && nmo_world_resolve(check->storage, id, &row);
    check->counts->compared++;
    if (found != stored) {
        differ(check, "resolve", id, "documents %d, storage %d", found, stored);
    } else if (found && (out->class_id != row.class_id ||
                         memcmp(out->column_of, row.column_of, NMO_WORLD_CLASS_LIMIT) != 0)) {
        differ(check, "resolve", id, "class %u against %u, or other layers", out->class_id,
               row.class_id);
    }
    return found;
}

static nmo_class_id_t check_class_of(const nmo_world_t *world, nmo_object_id_t id)
{
    nmo_class_id_t class_id = documents->class_of(world, id);
    eng_world_check_t *check = checking(world);
    if (check == NULL) return class_id;
    const nmo_engine_t *engine = engine_of(world);
    nmo_class_id_t stored = storage_has(check, engine, id) ? nmo_world_class(check->storage, id)
                                                           : 0u;
    check->counts->compared++;
    if (class_id != stored) {
        differ(check, "class", id, "documents %u, storage %u", class_id, stored);
    }
    return class_id;
}

static uint32_t check_flags(const nmo_world_t *world, nmo_object_id_t id)
{
    uint32_t flags = documents->flags(world, id);
    eng_world_check_t *check = checking(world);
    if (check == NULL) return flags;
    const nmo_engine_t *engine = engine_of(world);
    uint32_t stored = storage_has(check, engine, id) ? nmo_world_flags(check->storage, id) : 0u;
    check->counts->compared++;
    if (flags != stored) differ(check, "flags", id, "documents %#x, storage %#x", flags, stored);
    return flags;
}

static bool same_name(const char *a, const char *b)
{
    bool a_empty = a == NULL || a[0] == '\0', b_empty = b == NULL || b[0] == '\0';
    return a_empty || b_empty ? a_empty == b_empty : strcmp(a, b) == 0;
}

/* A name read, compared with the storage world's */
static const char *compare_name(const nmo_world_t *world, nmo_object_id_t id, const char *name)
{
    eng_world_check_t *check = checking(world);
    if (check == NULL) return name;
    const nmo_engine_t *engine = engine_of(world);
    const char *stored = storage_has(check, engine, id) ? nmo_world_name(check->storage, id) : NULL;
    check->counts->compared++;
    if (!same_name(name, stored)) {
        differ(check, "name", id, "documents \"%s\", storage \"%s\"", name ? name : "",
               stored ? stored : "");
    }
    return name;
}

static const char *check_name(const nmo_world_t *world, nmo_object_id_t id)
{
    return compare_name(world, id, documents->name(world, id));
}

/* The storage world keeps what the engine hid: a lookup there passes over it */
typedef struct visible_names {
    const nmo_engine_t *engine;
    nmo_world_keep_fn keep;
    void *user;
} visible_names_t;

static bool keep_visible(void *user, nmo_object_id_t id)
{
    const visible_names_t *names = user;
    return !hidden(names->engine, id) && (names->keep == NULL || names->keep(names->user, id));
}

static nmo_object_id_t check_named(const nmo_world_t *world, const char *name,
                                   nmo_class_id_t class_id, nmo_world_keep_fn keep, void *user)
{
    nmo_object_id_t id = documents->named(world, name, class_id, keep, user);
    eng_world_check_t *check = checking(world);
    if (check == NULL) return id;
    visible_names_t names = {engine_of(world), keep, user};
    nmo_object_id_t stored = nmo_world_named(check->storage, name, class_id, keep_visible, &names);
    check->counts->compared++;
    if (id != stored) {
        differ(check, "named", id, "\"%s\": documents %u, storage %u", name, id, stored);
    }
    return id;
}

/* The walk is the documents' */
static const char *check_iter_name(const nmo_world_iter_t *it, uint32_t i)
{
    return compare_name(it->world, it->ids[i], documents->iter_name(it, i));
}

static void *check_get(const nmo_world_t *world, nmo_object_id_t id, nmo_component_id_t c)
{
    void *data = documents->get(world, id, c);
    eng_world_check_t *check = checking(world);
    if (check == NULL) return data;
    const nmo_engine_t *engine = engine_of(world);
    bool stored = storage_has(check, engine, id) && nmo_world_get(check->storage, id, c) != NULL;
    check->counts->compared++;
    if ((data != NULL) != stored) {
        differ(check, "component", id, "component %u: documents %d, storage %d", (unsigned)c,
               data != NULL, stored);
    }
    return data;
}

/* A reference in the holder's own state bytes is compared with the same bytes of the
   storage's copy; one in an array the state points to is not, nor one of a state written
   this frame */
static nmo_object_id_t check_ref(const nmo_world_t *world, nmo_object_id_t holder,
                                 const nmo_ref_t *ref)
{
    nmo_object_id_t id = documents->ref(world, holder, ref);
    eng_world_check_t *check = checking(world);
    if (check == NULL) return id;
    const nmo_engine_t *engine = engine_of(world);
    const nmo_object_t *object = eng_find_object(engine, holder);
    const uint8_t *state = object != NULL ? object->state : NULL;
    const uint8_t *at = (const uint8_t *)ref;
    if (state == NULL || at < state || at + sizeof(*ref) > state + object->state_size ||
        is_dirty(check, holder)) {
        return id;
    }
    nmo_world_row_t row;
    const uint8_t *copy = nmo_world_resolve(check->storage, holder, &row) ? row_state(&row) : NULL;
    if (copy == NULL) return id;
    nmo_ref_t mirror;
    memcpy(&mirror, copy + (at - state), sizeof(mirror));
    nmo_object_id_t stored = nmo_ref_runtime_id(&mirror);
    if (stored != 0 && !storage_has(check, engine, stored)) stored = 0;
    check->counts->compared++;
    if (id != stored) {
        differ(check, "reference", holder, "at byte %zu: documents %u, storage %u",
               (size_t)(at - state), id, stored);
    }
    return id;
}

/* The documents' answers: a plain ID comes without its place in the state, so there is no stored
   copy to compare, and a reference made for a write reaches the storage world when the
   frame's written states are copied */
static nmo_object_id_t check_ref_id(const nmo_world_t *world, nmo_object_id_t holder,
                                    nmo_object_id_t id)
{
    return documents->ref_id(world, holder, id);
}

static bool check_ref_to(const nmo_world_t *world, nmo_object_id_t holder,
                         nmo_object_id_t target, nmo_ref_t *out)
{
    return documents->ref_to(world, holder, target, out);
}

/* The objects and classes of a walk */
typedef struct walked {
    nmo_object_id_t *ids;
    nmo_class_id_t *classes;
    size_t count, capacity;
} walked_t;

static bool walked_push(walked_t *w, nmo_object_id_t id, nmo_class_id_t class_id)
{
    if (w->count == w->capacity) {
        size_t capacity = w->capacity ? w->capacity * 2 : 256;
        nmo_object_id_t *ids = realloc(w->ids, capacity * sizeof(*ids));
        if (ids == NULL) return false;
        w->ids = ids;
        nmo_class_id_t *classes = realloc(w->classes, capacity * sizeof(*classes));
        if (classes == NULL) return false;
        w->classes = classes;
        w->capacity = capacity;
    }
    w->ids[w->count] = id;
    w->classes[w->count++] = class_id;
    return true;
}

static int compare_ids(const void *a, const void *b)
{
    nmo_object_id_t x = *(const nmo_object_id_t *)a, y = *(const nmo_object_id_t *)b;
    return x < y ? -1 : x > y;
}

/* Walk the query in both worlds and compare the objects in order */
static void compare_walk(eng_world_check_t *check, const nmo_world_t *world,
                         const nmo_world_query_desc_t *desc)
{
    const nmo_engine_t *engine = engine_of(world);
    walked_t from_documents = {0}, from_storage = {0};
    bool ok = true;
    nmo_world_iter_t it;
    nmo_world_query_begin(world, desc, &it);
    while (ok && documents->query_next(&it)) {
        for (uint32_t i = 0; ok && i < it.count; i++) {
            ok = walked_push(&from_documents, it.ids[i], it.row.class_id);
        }
    }
    nmo_world_query_begin(check->storage, desc, &it);
    while (ok && nmo_world_query_next(&it)) {
        for (uint32_t i = 0; ok && i < it.count; i++) {
            if (!hidden(engine, it.ids[i])) {
                ok = walked_push(&from_storage, it.ids[i], it.row.class_id);
            }
        }
    }
    check->counts->compared++;
    if (ok) {
        size_t n = from_documents.count < from_storage.count ? from_documents.count
                                                             : from_storage.count;
        size_t at = 0;
        while (at < n && from_documents.ids[at] == from_storage.ids[at] &&
               from_documents.classes[at] == from_storage.classes[at]) {
            at++;
        }
        if (at < n || from_documents.count != from_storage.count) {
            /* The same objects in another order, or other objects */
            bool same_set = from_documents.count == from_storage.count;
            if (same_set) {
                size_t size = sizeof(nmo_object_id_t);
                qsort(from_documents.ids, from_documents.count, size, compare_ids);
                qsort(from_storage.ids, from_storage.count, size, compare_ids);
                same_set = memcmp(from_documents.ids, from_storage.ids,
                                  from_documents.count * sizeof(nmo_object_id_t)) == 0;
            }
            differ(check, same_set ? "walk order" : "walk", desc->class_id,
                   "derived %d, order %d, range %u-%u: %zu and %zu objects, first difference "
                   "at %zu", desc->derived, (int)desc->order, desc->first_id, desc->last_id,
                   from_documents.count, from_storage.count, at);
        }
    }
    free(from_documents.ids);
    free(from_documents.classes);
    free(from_storage.ids);
    free(from_storage.classes);
}

static bool check_query_next(nmo_world_iter_t *it)
{
    eng_world_check_t *check = checking(it->world);
    if (check != NULL && it->cursor[0] == 0 && it->cursor[1] == 0 && it->cursor[2] == 0) {
        compare_walk(check, it->world, &it->desc);
    }
    return documents->query_next(it);
}

static bool check_writable(nmo_world_t *world, nmo_object_id_t id)
{
    bool writable = documents->writable(world, id);
    eng_world_check_t *check = checking(world);
    if (check != NULL && writable) mark_dirty(check, id);
    return writable;
}

static bool check_writable_in_place(nmo_world_t *world, nmo_object_id_t id)
{
    bool writable = documents->writable_in_place(world, id);
    eng_world_check_t *check = checking(world);
    if (check != NULL && writable) mark_dirty(check, id);
    return writable;
}

static nmo_arena_t *check_arena(nmo_world_t *world, nmo_object_id_t id)
{
    nmo_arena_t *arena = documents->arena(world, id);
    eng_world_check_t *check = checking(world);
    if (check != NULL && arena != NULL) mark_dirty(check, id);
    return arena;
}

static nmo_status_t check_set_name(nmo_world_t *world, nmo_object_id_t id, const char *name)
{
    nmo_status_t status = documents->set_name(world, id, name);
    if (status == NMO_OK) eng_world_check_rename(engine_of(world), id, name);
    return status;
}

static nmo_status_t check_set_flags(nmo_world_t *world, nmo_object_id_t id, uint32_t flags)
{
    nmo_status_t status = documents->set_flags(world, id, flags);
    eng_world_check_t *check = mirroring(engine_of(world));
    nmo_status_t mirrored = check != NULL && status == NMO_OK
                                ? nmo_world_set_flags(check->storage, id, flags) : NMO_OK;
    if (mirrored != NMO_OK) differ(check, "flags", id, "storage write status %d", (int)mirrored);
    return status;
}

static void check_destroy(nmo_world_t *world)
{
    nmo_engine_t *engine = engine_of(world);
    eng_world_check_t *check = engine->world_check;
    if (check == NULL) return;
    nmo_world_destroy(check->storage);
    if (check->dirty != NULL) nmo_free(check->allocator, check->dirty);
    free(check->counts);
    nmo_free(check->allocator, check);
    engine->world_check = NULL;
}

static const nmo_world_backend_t check_backend = {
    .resolve = check_resolve,
    .class_of = check_class_of,
    .flags = check_flags,
    .name = check_name,
    .get = check_get,
    .ref = check_ref,
    .ref_id = check_ref_id,
    .ref_to = check_ref_to,
    .query_next = check_query_next,
    .iter_name = check_iter_name,
    .named = check_named,
    .writable = check_writable,
    .writable_in_place = check_writable_in_place,
    .arena = check_arena,
    .set_name = check_set_name,
    .set_flags = check_set_flags,
    .destroy = check_destroy,
};

nmo_status_t eng_world_open(nmo_engine_t *engine)
{
    if (!(engine->options.checks & NMO_ENGINE_CHECK_WORLD)) {
        return nmo_world_create_backed(engine->types, engine->runtime_allocator,
                                       &eng_document_world_backend, engine, &engine->world);
    }
    eng_world_check_t *check = nmo_alloc(engine->runtime_allocator, sizeof(*check),
                                         _Alignof(eng_world_check_t));
    check_counts_t *counts = calloc(1, sizeof(*counts));
    if (check == NULL || counts == NULL) {
        if (check != NULL) nmo_free(engine->runtime_allocator, check);
        free(counts);
        return NMO_ERR_NOMEM;
    }
    *check = (eng_world_check_t){.allocator = engine->runtime_allocator, .counts = counts};
    nmo_world_desc_t desc = {.allocator = engine->runtime_allocator, .types = engine->types};
    nmo_status_t status = nmo_world_create(&desc, &check->storage);
    if (status == NMO_OK) {
        engine->world_check = check;
        status = nmo_world_create_backed(engine->types, engine->runtime_allocator, &check_backend,
                                         engine, &engine->world);
    }
    if (status != NMO_OK) {
        nmo_world_destroy(check->storage);
        free(counts);
        nmo_free(engine->runtime_allocator, check);
        engine->world_check = NULL;
    }
    return status;
}

uint64_t nmo_engine_world_check_differences(const nmo_engine_t *engine, uint64_t *out_compared)
{
    const eng_world_check_t *check = engine != NULL ? engine->world_check : NULL;
    if (out_compared != NULL) *out_compared = check != NULL ? check->counts->compared : 0u;
    return check != NULL ? check->counts->differences : 0u;
}
