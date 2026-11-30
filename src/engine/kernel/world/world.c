/**
 * @file kernel/world/world.c
 * @brief The world's public functions, answered by its backend and its class
 *        tables.
 */

#include "world.h"

#include "type/nmo_type_query.h"

#include <stdlib.h>
#include <string.h>

/* A document-backed row has one column and every component sits at its start */
static const uint32_t no_strides[1] = {0u};

/* The column map of a row with no components, for a lookup without a world */
static const uint8_t no_columns[NMO_WORLD_COMPONENT_MAX] = {
#define NMO_WORLD_NONE_2 NMO_WORLD_NO_COLUMN, NMO_WORLD_NO_COLUMN
#define NMO_WORLD_NONE_8 NMO_WORLD_NONE_2, NMO_WORLD_NONE_2, NMO_WORLD_NONE_2, NMO_WORLD_NONE_2
#define NMO_WORLD_NONE_64 NMO_WORLD_NONE_8, NMO_WORLD_NONE_8, NMO_WORLD_NONE_8, NMO_WORLD_NONE_8, \
                          NMO_WORLD_NONE_8, NMO_WORLD_NONE_8, NMO_WORLD_NONE_8, NMO_WORLD_NONE_8
    NMO_WORLD_NONE_64, NMO_WORLD_NONE_64, NMO_WORLD_NONE_64, NMO_WORLD_NONE_64,
#undef NMO_WORLD_NONE_64
#undef NMO_WORLD_NONE_8
#undef NMO_WORLD_NONE_2
};

nmo_status_t nmo_world_create(const nmo_type_registry_t *types, nmo_allocator_t *allocator,
                              const nmo_world_backend_t *backend, void *impl, nmo_world_t **out)
{
    if (out == NULL) return NMO_ERR_INVALID_ARGUMENT;
    *out = NULL;
    if (types == NULL || backend == NULL) return NMO_ERR_INVALID_ARGUMENT;
    /* The layer components: the classes with a type of their own */
    bool layer[NMO_WORLD_COMPONENT_MAX] = {false};
    for (nmo_class_id_t cid = 1; cid < NMO_WORLD_COMPONENT_MAX; cid++) {
        const nmo_type_descriptor_t *type = nmo_type_query_find_by_class_id(types, cid);
        layer[cid] = type != NULL && type->class_id == cid;
    }
    /* Build every class's row in scratch memory, then keep only the rows in use (row 0: none) */
    const size_t table_bytes = (size_t)NMO_WORLD_COMPONENT_MAX * NMO_WORLD_COMPONENT_MAX;
    uint8_t *scratch = malloc(table_bytes);
    if (scratch == NULL) return NMO_ERR_NOMEM;
    uint8_t row_of[NMO_WORLD_COMPONENT_MAX] = {0};
    memset(scratch, NMO_WORLD_NO_COLUMN, NMO_WORLD_COMPONENT_MAX);
    size_t count = 1;
    for (nmo_class_id_t cid = 1; cid < NMO_WORLD_COMPONENT_MAX; cid++) {
        uint8_t *row = scratch + count * NMO_WORLD_COMPONENT_MAX;
        memset(row, NMO_WORLD_NO_COLUMN, NMO_WORLD_COMPONENT_MAX);
        bool any = false;
        for (nmo_class_id_t base = 1; base < NMO_WORLD_COMPONENT_MAX; base++) {
            if (layer[base] && nmo_type_registry_is_class_derived_from(types, cid, base)) {
                row[base] = 0;
                any = true;
            }
        }
        if (any) row_of[cid] = (uint8_t)count++;
    }
    nmo_world_t *world = nmo_alloc(allocator, sizeof(*world), _Alignof(nmo_world_t));
    uint8_t *rows = nmo_alloc(allocator, count * NMO_WORLD_COMPONENT_MAX, 1);
    if (world == NULL || rows == NULL) {
        free(scratch);
        nmo_free(allocator, world);
        nmo_free(allocator, rows);
        return NMO_ERR_NOMEM;
    }
    memcpy(rows, scratch, count * NMO_WORLD_COMPONENT_MAX);
    free(scratch);
    *world = (nmo_world_t){.backend = backend, .impl = impl, .types = types, .rows = rows};
    memcpy(world->row_of, row_of, sizeof(row_of));
    *out = world;
    return NMO_OK;
}

void nmo_world_destroy(nmo_world_t *world, nmo_allocator_t *allocator)
{
    if (world == NULL) return;
    nmo_free(allocator, world->rows);
    nmo_free(allocator, world);
}

/* Which layer components objects of `class_id` have; none at or above the component limit */
static const uint8_t *class_columns(const nmo_world_t *world, nmo_class_id_t class_id)
{
    size_t row = class_id < NMO_WORLD_COMPONENT_MAX ? world->row_of[class_id] : 0u;
    return world->rows + row * NMO_WORLD_COMPONENT_MAX;
}

/* Whether objects of `class_id` have layer component `c`: the table alone, as a row says */
static bool class_has(const nmo_world_t *world, nmo_class_id_t class_id, nmo_component_id_t c)
{
    return c < NMO_WORLD_COMPONENT_MAX && class_columns(world, class_id)[c] == 0;
}

static void *state_of(const nmo_world_t *world, nmo_object_id_t id, nmo_component_id_t c)
{
    nmo_world_object_t object;
    if (world == NULL || !world->backend->object(world->impl, id, &object) ||
        *object.state == NULL || !class_has(world, object.class_id, c)) {
        return NULL;
    }
    return *object.state;
}

bool nmo_world_has(const nmo_world_t *world, nmo_object_id_t id)
{
    nmo_world_object_t object;
    return world != NULL && world->backend->object(world->impl, id, &object);
}

nmo_class_id_t nmo_world_class(const nmo_world_t *world, nmo_object_id_t id)
{
    return world != NULL ? world->backend->class_of(world->impl, id) : 0;
}

const char *nmo_world_name(const nmo_world_t *world, nmo_object_id_t id)
{
    return world != NULL ? world->backend->name(world->impl, id) : NULL;
}

uint32_t nmo_world_flags(const nmo_world_t *world, nmo_object_id_t id)
{
    nmo_world_object_t object;
    return world != NULL && world->backend->object(world->impl, id, &object) ? object.flags : 0u;
}

nmo_status_t nmo_world_set_flags(nmo_world_t *world, nmo_object_id_t id, uint32_t flags)
{
    if (world == NULL) return NMO_ERR_INVALID_ARGUMENT;
    return world->backend->set_flags(world->impl, id, flags);
}

nmo_status_t nmo_world_set_name(nmo_world_t *world, nmo_object_id_t id, const char *name)
{
    if (world == NULL) return NMO_ERR_INVALID_ARGUMENT;
    return world->backend->set_name(world->impl, id, name);
}

bool nmo_world_is_a(const nmo_world_t *world, nmo_object_id_t id, nmo_class_id_t class_id)
{
    nmo_world_object_t object;
    if (world == NULL || class_id == 0 || !world->backend->object(world->impl, id, &object)) {
        return false;
    }
    /* A layer class and an object class inside the table: the table knows */
    if (object.class_id < NMO_WORLD_COMPONENT_MAX && class_id < NMO_WORLD_COMPONENT_MAX &&
        class_has(world, class_id, (nmo_component_id_t)class_id)) {
        return class_has(world, object.class_id, (nmo_component_id_t)class_id);
    }
    /* Anything else: ask the registry, as a class test always did */
    return nmo_type_registry_is_class_derived_from(world->types, object.class_id, class_id);
}

const void *nmo_world_get(const nmo_world_t *world, nmo_object_id_t id, nmo_component_id_t c)
{
    return state_of(world, id, c);
}

void *nmo_world_get_mut(nmo_world_t *world, nmo_object_id_t id, nmo_component_id_t c)
{
    if (world == NULL || !world->backend->writable(world->impl, id)) return NULL;
    return state_of(world, id, c);
}

nmo_object_id_t nmo_world_ref(const nmo_world_t *world, nmo_object_id_t holder,
                              const nmo_ref_t *ref)
{
    return world != NULL && ref != NULL ? world->backend->ref(world->impl, holder, ref) : 0;
}

static void fill_row(const nmo_world_t *world, const nmo_world_object_t *object,
                     nmo_world_row_t *out)
{
    *out = (nmo_world_row_t){
        .columns = object->state,
        .strides = no_strides,
        .column_of = class_columns(world, *object->state != NULL ? object->class_id : 0u),
        .row = 0,
        .class_id = object->class_id,
    };
}

bool nmo_world_resolve(const nmo_world_t *world, nmo_object_id_t id, nmo_world_row_t *out)
{
    if (out == NULL) return false;
    nmo_world_object_t object;
    if (world == NULL || !world->backend->object(world->impl, id, &object)) {
        /* A row with no components, so reading one gives NULL */
        static void *const no_state = NULL;
        *out = (nmo_world_row_t){
            .columns = &no_state, .strides = no_strides, .column_of = no_columns,
        };
        return false;
    }
    fill_row(world, &object, out);
    return true;
}

static int compare_ids(const void *a, const void *b)
{
    nmo_object_id_t x = *(const nmo_object_id_t *)a, y = *(const nmo_object_id_t *)b;
    return x < y ? -1 : x > y;
}

size_t nmo_world_collect(const nmo_world_t *world, const nmo_world_query_desc_t *desc,
                         nmo_object_id_t **out_ids)
{
    *out_ids = NULL;
    size_t count = 0, capacity = 0;
    nmo_object_id_t *ids = NULL;
    nmo_world_iter_t it;
    nmo_world_query_begin(world, desc, &it);
    while (nmo_world_query_next(&it)) {
        if (count + it.count > capacity) {
            size_t grown = capacity ? capacity * 2 : 16;
            while (grown < count + it.count) grown *= 2;
            nmo_object_id_t *bigger = realloc(ids, grown * sizeof(*ids));
            if (bigger == NULL) {
                free(ids);
                return 0;
            }
            ids = bigger;
            capacity = grown;
        }
        memcpy(ids + count, it.ids, it.count * sizeof(*ids));
        count += it.count;
    }
    if (count > 1) qsort(ids, count, sizeof(*ids), compare_ids);
    *out_ids = ids;
    return count;
}

void nmo_world_query_begin(const nmo_world_t *world, const nmo_world_query_desc_t *desc,
                           nmo_world_iter_t *it)
{
    memset(it, 0, sizeof(*it));
    it->world = world;
    if (desc != NULL) it->desc = *desc;
    it->ids = &it->id;
    /* cursor[2]: the class being walked, for a derived query in class order */
    bool by_class = it->desc.derived && it->desc.order == NMO_WORLD_ORDER_CLASS;
    it->cursor[2] = by_class ? 0u : it->desc.class_id;
}

/* For a derived query in class order: the next class at or after `from` that derives from the
   query's class, or NMO_WORLD_COMPONENT_MAX for none */
static nmo_class_id_t next_derived_class(const nmo_world_t *world, nmo_class_id_t base, size_t from)
{
    for (size_t cid = from; cid < NMO_WORLD_COMPONENT_MAX; cid++) {
        if (base < NMO_WORLD_COMPONENT_MAX &&
            class_has(world, (nmo_class_id_t)cid, (nmo_component_id_t)base)) {
            return (nmo_class_id_t)cid;
        }
    }
    return NMO_WORLD_COMPONENT_MAX;
}

bool nmo_world_query_next(nmo_world_iter_t *it)
{
    const nmo_world_t *world = it->world;
    if (world == NULL) return false;
    const nmo_world_query_desc_t *desc = &it->desc;
    nmo_world_object_t object;
    nmo_object_id_t id = 0;
    it->count = 0;
    if (desc->derived && desc->order == NMO_WORLD_ORDER_CLASS) {
        for (;;) {
            nmo_class_id_t cid = next_derived_class(world, desc->class_id, it->cursor[2]);
            if (cid >= NMO_WORLD_COMPONENT_MAX) return false;
            it->cursor[2] = cid;
            if (world->backend->next(world->impl, cid, desc->first_id, desc->last_id, it->cursor,
                                     &id, &object)) {
                break;
            }
            it->cursor[0] = it->cursor[1] = 0;
            it->cursor[2] = (size_t)cid + 1u;
        }
    } else if (desc->derived) {
        do {
            if (!world->backend->next(world->impl, 0, desc->first_id, desc->last_id, it->cursor,
                                      &id, &object)) {
                return false;
            }
        } while (desc->class_id >= NMO_WORLD_COMPONENT_MAX ||
                 !class_has(world, object.class_id, (nmo_component_id_t)desc->class_id));
    } else if (!world->backend->next(world->impl, desc->class_id, desc->first_id, desc->last_id,
                                     it->cursor, &id, &object)) {
        return false;
    }
    it->id = id;
    it->count = 1;
    fill_row(world, &object, &it->row);
    return true;
}
