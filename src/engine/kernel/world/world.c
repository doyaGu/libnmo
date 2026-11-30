/**
 * @file kernel/world/world.c
 * @brief The world's public functions, answered by its backend and its class
 *        tables.
 */

#include "world.h"

#include "type/nmo_reflection.h"
#include "type/nmo_type_query.h"

#include <stdlib.h>
#include <string.h>

#define NMO_WORLD_NONE_2 NMO_WORLD_NO_COLUMN, NMO_WORLD_NO_COLUMN
#define NMO_WORLD_NONE_8 NMO_WORLD_NONE_2, NMO_WORLD_NONE_2, NMO_WORLD_NONE_2, NMO_WORLD_NONE_2
#define NMO_WORLD_NONE_64 NMO_WORLD_NONE_8, NMO_WORLD_NONE_8, NMO_WORLD_NONE_8, NMO_WORLD_NONE_8, \
                          NMO_WORLD_NONE_8, NMO_WORLD_NONE_8, NMO_WORLD_NONE_8, NMO_WORLD_NONE_8
const uint8_t nmo_world_no_columns[NMO_WORLD_COMPONENT_MAX] = {
    NMO_WORLD_NONE_64, NMO_WORLD_NONE_64, NMO_WORLD_NONE_64, NMO_WORLD_NONE_64,
    NMO_WORLD_NONE_64, NMO_WORLD_NONE_64, NMO_WORLD_NONE_64, NMO_WORLD_NONE_64,
};
#undef NMO_WORLD_NONE_64
#undef NMO_WORLD_NONE_8
#undef NMO_WORLD_NONE_2

const uint32_t nmo_world_one_column_strides[1] = {0u};

nmo_status_t nmo_world_create_backed(const nmo_type_registry_t *types, nmo_allocator_t *allocator,
                                     const nmo_world_backend_t *backend, void *impl,
                                     nmo_world_t **out)
{
    if (out == NULL) return NMO_ERR_INVALID_ARGUMENT;
    *out = NULL;
    if (types == NULL || backend == NULL) return NMO_ERR_INVALID_ARGUMENT;
    /* The layer components: the classes with a type of their own */
    bool layer[NMO_WORLD_CLASS_LIMIT] = {false};
    for (nmo_class_id_t cid = 1; cid < NMO_WORLD_CLASS_LIMIT; cid++) {
        const nmo_type_descriptor_t *type = nmo_type_query_find_by_class_id(types, cid);
        layer[cid] = type != NULL && type->class_id == cid;
    }
    /* Build every class's row in scratch memory, then keep only the rows in use (row 0: none) */
    const size_t row_bytes = NMO_WORLD_COMPONENT_MAX;
    uint8_t *scratch = malloc((size_t)NMO_WORLD_CLASS_LIMIT * row_bytes);
    if (scratch == NULL) return NMO_ERR_NOMEM;
    uint8_t row_of[NMO_WORLD_CLASS_LIMIT] = {0};
    memset(scratch, NMO_WORLD_NO_COLUMN, row_bytes);
    size_t count = 1;
    for (nmo_class_id_t cid = 1; cid < NMO_WORLD_CLASS_LIMIT; cid++) {
        uint8_t *row = scratch + count * row_bytes;
        memset(row, NMO_WORLD_NO_COLUMN, row_bytes);
        bool any = false;
        for (nmo_class_id_t base = 1; base < NMO_WORLD_CLASS_LIMIT; base++) {
            if (layer[base] && nmo_type_registry_is_class_derived_from(types, cid, base)) {
                row[base] = 0;
                any = true;
            }
        }
        if (any) row_of[cid] = (uint8_t)count++;
    }
    nmo_world_t *world = nmo_alloc(allocator, sizeof(*world), _Alignof(nmo_world_t));
    uint8_t *rows = nmo_alloc(allocator, count * row_bytes, 1);
    if (world == NULL || rows == NULL) {
        free(scratch);
        nmo_free(allocator, world);
        nmo_free(allocator, rows);
        return NMO_ERR_NOMEM;
    }
    memcpy(rows, scratch, count * row_bytes);
    free(scratch);
    *world = (nmo_world_t){
        .backend = backend, .impl = impl, .types = types, .allocator = allocator, .rows = rows,
    };
    memcpy(world->row_of, row_of, sizeof(row_of));
    *out = world;
    return NMO_OK;
}

nmo_status_t nmo_world_create(const nmo_world_desc_t *desc, nmo_world_t **out)
{
    if (out != NULL) *out = NULL;
    if (desc == NULL || desc->allocator == NULL || desc->types == NULL || out == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_world_t *world = NULL;
    nmo_status_t status = nmo_world_create_backed(desc->types, desc->allocator,
                                                  &nmo_world_storage_backend, NULL, &world);
    if (status == NMO_OK) status = nmo_world_storage_open(world);
    if (status != NMO_OK) {
        nmo_world_destroy(world);
        return status;
    }
    *out = world;
    return NMO_OK;
}

void nmo_world_destroy(nmo_world_t *world)
{
    if (world == NULL) return;
    if (world->impl != NULL && world->backend->destroy != NULL) world->backend->destroy(world);
    nmo_allocator_t *allocator = world->allocator;
    nmo_free(allocator, world->rows);
    nmo_free(allocator, world);
}

bool nmo_world_class_is_a(const nmo_world_t *world, nmo_class_id_t class_id, nmo_class_id_t base)
{
    if (class_id == 0 || base == 0) return false;
    /* A layer class and a class inside the table: the table knows */
    if (class_id < NMO_WORLD_CLASS_LIMIT && base < NMO_WORLD_CLASS_LIMIT &&
        nmo_world_class_has(world, base, (nmo_component_id_t)base)) {
        return nmo_world_class_has(world, class_id, (nmo_component_id_t)base);
    }
    /* Anything else: ask the registry, as a class test always did */
    return nmo_type_registry_is_class_derived_from(world->types, class_id, base);
}

/* ---- reads ---- */

bool nmo_world_has(const nmo_world_t *world, nmo_object_id_t id)
{
    return world != NULL && id != 0 && world->backend->class_of(world, id) != 0;
}

nmo_class_id_t nmo_world_class(const nmo_world_t *world, nmo_object_id_t id)
{
    return world != NULL && id != 0 ? world->backend->class_of(world, id) : 0;
}

const char *nmo_world_name(const nmo_world_t *world, nmo_object_id_t id)
{
    return world != NULL && id != 0 ? world->backend->name(world, id) : NULL;
}

uint32_t nmo_world_flags(const nmo_world_t *world, nmo_object_id_t id)
{
    return world != NULL && id != 0 ? world->backend->flags(world, id) : 0u;
}

bool nmo_world_is_a(const nmo_world_t *world, nmo_object_id_t id, nmo_class_id_t class_id)
{
    nmo_class_id_t own = nmo_world_class(world, id);
    return own != 0 && nmo_world_class_is_a(world, own, class_id);
}

const void *nmo_world_get(const nmo_world_t *world, nmo_object_id_t id, nmo_component_id_t c)
{
    return world != NULL && id != 0 ? world->backend->get(world, id, c) : NULL;
}

void *nmo_world_get_mut(nmo_world_t *world, nmo_object_id_t id, nmo_component_id_t c)
{
    if (world == NULL || id == 0 || !world->backend->writable(world, id)) return NULL;
    return world->backend->get(world, id, c);
}

nmo_object_id_t nmo_world_ref(const nmo_world_t *world, nmo_object_id_t holder,
                              const nmo_ref_t *ref)
{
    return world != NULL && ref != NULL ? world->backend->ref(world, holder, ref) : 0;
}

nmo_status_t nmo_world_set_hidden(nmo_world_t *world, nmo_object_id_t id, bool hidden)
{
    if (world == NULL) return NMO_ERR_INVALID_ARGUMENT;
    return id != 0 ? world->backend->set_hidden(world, id, hidden) : NMO_ERR_NOT_FOUND;
}

nmo_status_t nmo_world_copy_state(nmo_world_t *world, nmo_object_id_t copy, nmo_object_id_t original,
                                  nmo_object_id_map_fn map, void *user)
{
    if (world == NULL || copy == 0 || original == 0 || map == NULL) return NMO_ERR_INVALID_ARGUMENT;
    if (world->backend->copy_state == NULL) return NMO_ERR_NOT_SUPPORTED;
    return world->backend->copy_state(world, copy, original, map, user);
}

nmo_object_id_t nmo_world_named(const nmo_world_t *world, const char *name, nmo_class_id_t class_id,
                                nmo_world_keep_fn keep, void *user)
{
    return world != NULL && name != NULL ? world->backend->named(world, name, class_id, keep, user) : 0;
}

const char *nmo_world_iter_name(const nmo_world_iter_t *it, uint32_t i)
{
    return it != NULL && it->world != NULL && i < it->count ? it->world->backend->iter_name(it, i)
                                                             : NULL;
}

nmo_arena_t *nmo_world_arena(nmo_world_t *world, nmo_object_id_t id)
{
    return world != NULL && id != 0 ? world->backend->arena(world, id) : NULL;
}

void *nmo_world_get_mut_in_place(nmo_world_t *world, nmo_object_id_t id, nmo_component_id_t c)
{
    if (world == NULL || id == 0 || !world->backend->writable_in_place(world, id)) return NULL;
    return world->backend->get(world, id, c);
}

nmo_object_id_t nmo_world_ref_id(const nmo_world_t *world, nmo_object_id_t holder,
                                 nmo_object_id_t id)
{
    return world != NULL && id != 0 ? world->backend->ref_id(world, holder, id) : 0;
}

bool nmo_world_ref_to(const nmo_world_t *world, nmo_object_id_t holder, nmo_object_id_t target,
                      nmo_ref_t *out)
{
    if (world == NULL || out == NULL) return false;
    return world->backend->ref_to(world, holder, target, out);
}

bool nmo_world_resolve(const nmo_world_t *world, nmo_object_id_t id, nmo_world_row_t *out)
{
    if (out == NULL) return false;
    if (world != NULL && id != 0 && world->backend->resolve(world, id, out)) return true;
    /* A row with no components, so reading one gives NULL */
    static void *const no_state = NULL;
    *out = (nmo_world_row_t){
        .columns = &no_state, .strides = nmo_world_one_column_strides,
        .column_of = nmo_world_no_columns,
    };
    return false;
}

/* ---- writes ---- */

nmo_status_t nmo_world_set_flags(nmo_world_t *world, nmo_object_id_t id, uint32_t flags)
{
    if (world == NULL) return NMO_ERR_INVALID_ARGUMENT;
    if (id == 0) return NMO_ERR_NOT_FOUND;
    return world->backend->set_flags(world, id, flags);
}

nmo_status_t nmo_world_set_name(nmo_world_t *world, nmo_object_id_t id, const char *name)
{
    if (world == NULL) return NMO_ERR_INVALID_ARGUMENT;
    if (id == 0) return NMO_ERR_NOT_FOUND;
    return world->backend->set_name(world, id, name);
}

/* ---- structure ---- */

nmo_status_t nmo_world_register_component(nmo_world_t *world, const nmo_component_desc_t *desc,
                                          nmo_component_id_t *out)
{
    if (world == NULL || desc == NULL || out == NULL) return NMO_ERR_INVALID_ARGUMENT;
    if (world->backend->register_component == NULL) return NMO_ERR_NOT_SUPPORTED;
    return world->backend->register_component(world, desc, out);
}

nmo_status_t nmo_world_reserve(nmo_world_t *world, nmo_object_id_t count,
                               nmo_object_id_t *out_first)
{
    if (world == NULL || count == 0 || out_first == NULL) return NMO_ERR_INVALID_ARGUMENT;
    if (world->backend->reserve == NULL) return NMO_ERR_NOT_SUPPORTED;
    return world->backend->reserve(world, count, out_first);
}

nmo_status_t nmo_world_add(nmo_world_t *world, nmo_object_id_t id, nmo_class_id_t class_id,
                           const char *name)
{
    if (world == NULL || id == 0 || class_id == 0) return NMO_ERR_INVALID_ARGUMENT;
    if (world->backend->add == NULL) return NMO_ERR_NOT_SUPPORTED;
    return world->backend->add(world, id, class_id, name);
}

nmo_status_t nmo_world_remove(nmo_world_t *world, nmo_object_id_t id)
{
    if (world == NULL) return NMO_ERR_INVALID_ARGUMENT;
    if (world->backend->remove == NULL) return NMO_ERR_NOT_SUPPORTED;
    return id != 0 ? world->backend->remove(world, id) : NMO_ERR_NOT_FOUND;
}

nmo_status_t nmo_world_load(nmo_world_t *world, const nmo_world_load_desc_t *desc,
                            nmo_object_id_t *out_first)
{
    if (world == NULL || desc == NULL || desc->repository == NULL || out_first == NULL ||
        desc->first == 0 || desc->last < desc->first) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (world->backend->load == NULL) return NMO_ERR_NOT_SUPPORTED;
    return world->backend->load(world, desc, out_first);
}

/* The byte length of the buffer a reflected pointer field of `state` points to */
static bool buffer_bytes(const nmo_world_t *world, const nmo_type_descriptor_t *layer,
                         const nmo_type_field_t *field, const void *state, const void *data,
                         size_t *out_bytes)
{
    const char *name = nmo_field_type_name(world->types, field->type_guid);
    if (name != NULL && strstr(name, "string") != NULL) {
        *out_bytes = strlen(data) + 1u;
        return true;
    }
    uint32_t count = 0;
    if (nmo_field_resolve_count(layer, field, state, &count) != NMO_OK) return false;
    const nmo_type_descriptor_t *element = nmo_type_query_find_by_guid(world->types,
                                                                      field->type_guid);
    *out_bytes = (size_t)count * nmo_field_resolve_element_size(field, element);
    return true;
}

void *nmo_world_buffer_mut(nmo_world_t *world, nmo_object_id_t id, nmo_component_id_t c,
                           uint16_t field)
{
    if (world == NULL || id == 0 || c == 0 || c >= NMO_WORLD_CLASS_LIMIT) return NULL;
    const nmo_type_descriptor_t *layer = nmo_type_query_find_by_class_id(world->types, c);
    if (layer == NULL || layer->class_id != c || field >= layer->field_count) return NULL;
    const nmo_type_field_t *descriptor = &layer->fields[field];
    if (!(descriptor->flags & (NMO_FIELD_POINTER | NMO_FIELD_REPEATED)) ||
        descriptor->size != sizeof(void *) || nmo_field_is_base_embedding(layer, descriptor)) {
        return NULL;
    }
    uint8_t *state = nmo_world_get_mut(world, id, c);
    if (state == NULL) return NULL;
    void *data = NULL; /* the field holds a typed pointer: read and write it as bytes */
    memcpy(&data, state + descriptor->offset, sizeof(data));
    if (data == NULL || world->backend->buffer_mut == NULL) return data;
    /* A size the reflection cannot give is 0: the backend hands out only buffers of its own */
    size_t bytes = 0;
    if (!buffer_bytes(world, layer, descriptor, state, data, &bytes)) bytes = 0;
    return world->backend->buffer_mut(world, state + descriptor->offset, bytes);
}

void *nmo_world_sparse_ensure(nmo_world_t *world, nmo_object_id_t id, nmo_component_id_t c)
{
    if (world == NULL || id == 0 || world->backend->sparse_ensure == NULL) return NULL;
    return world->backend->sparse_ensure(world, id, c);
}

nmo_status_t nmo_world_sparse_remove(nmo_world_t *world, nmo_object_id_t id, nmo_component_id_t c)
{
    if (world == NULL) return NMO_ERR_INVALID_ARGUMENT;
    if (world->backend->sparse_remove == NULL) return NMO_ERR_NOT_SUPPORTED;
    return id != 0 ? world->backend->sparse_remove(world, id, c) : NMO_ERR_NOT_FOUND;
}

/* ---- the world as an object source ---- */

static const nmo_world_t *source_world(void *user)
{
    return ((const nmo_world_source_t *)user)->world;
}

static nmo_class_id_t source_class(void *user, nmo_object_id_t id)
{
    return nmo_world_class(source_world(user), id);
}

/* The state at the row's first layer: while states nest, every layer starts at the state */
static const void *source_state(void *user, nmo_object_id_t id)
{
    nmo_world_row_t row;
    if (!nmo_world_resolve(source_world(user), id, &row)) return NULL;
    for (nmo_component_id_t c = 1; c < NMO_WORLD_CLASS_LIMIT; c++) {
        if (row.column_of[c] != NMO_WORLD_NO_COLUMN) return nmo_world_row_get(&row, c);
    }
    return NULL;
}

/* A layer is a component: the object has it when its class is or derives from the layer's */
static const void *source_layer(void *user, nmo_object_id_t id, const nmo_type_descriptor_t *layer)
{
    if (layer == NULL || layer->class_id == 0 || layer->class_id >= NMO_WORLD_CLASS_LIMIT) {
        return NULL;
    }
    return nmo_world_get(source_world(user), id, (nmo_component_id_t)layer->class_id);
}

static const char *source_name(void *user, nmo_object_id_t id)
{
    return nmo_world_name(source_world(user), id);
}

/* *cursor: the last ID given (0 before the first). The next one is usually right after it; a
   gap is crossed with one walk */
static bool source_next(void *user, size_t *cursor, nmo_object_id_t *out_id)
{
    const nmo_world_source_t *holder = user;
    bool ranged = holder->first_id != 0 || holder->last_id != 0;
    nmo_object_id_t last = ranged ? holder->last_id : UINT32_MAX;
    uint64_t after = *cursor == 0 && ranged ? (uint64_t)holder->first_id - 1u : (uint64_t)*cursor;
    if (after >= last) return false;
    nmo_object_id_t next = (nmo_object_id_t)(after + 1u);
    if (!nmo_world_has(holder->world, next)) {
        nmo_world_query_desc_t rest = {
            .order = NMO_WORLD_ORDER_ENGINE, .first_id = next, .last_id = last,
        };
        nmo_world_iter_t it;
        nmo_world_query_begin(holder->world, &rest, &it);
        if (!nmo_world_query_next(&it) || it.count == 0) return false;
        next = it.ids[0];
    }
    *out_id = next;
    *cursor = next;
    return true;
}

nmo_status_t nmo_world_object_source(const nmo_world_t *world, nmo_object_id_t first_id,
                                     nmo_object_id_t last_id, nmo_world_source_t *out)
{
    if (world == NULL || out == NULL || (first_id != 0 && last_id < first_id) ||
        (first_id == 0 && last_id != 0)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (world->backend != &nmo_world_storage_backend) return NMO_ERR_NOT_SUPPORTED;
    *out = (nmo_world_source_t){
        .source = {
            .user = out,
            .types = world->types,
            .class_of = source_class,
            .state = source_state,
            .layer = source_layer,
            .name = source_name,
            .next = source_next,
        },
        .world = world,
        .first_id = first_id,
        .last_id = last_id,
    };
    return NMO_OK;
}

/* ---- queries ---- */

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
}

bool nmo_world_query_next(nmo_world_iter_t *it)
{
    it->count = 0;
    return it->world != NULL && it->world->backend->query_next(it);
}
