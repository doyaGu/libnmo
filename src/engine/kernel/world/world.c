/**
 * @file kernel/world/world.c
 * @brief The world's public functions, answered by its backend and its class
 *        tables.
 */

#include "world.h"

#include "core/nmo_allocator_util.h"
#include "object/nmo_class_ids.h"
#include "type/nmo_reflection.h"
#include "type/nmo_type_query.h"
#include "type/nmo_type_system.h"

#include <stdlib.h>
#include <string.h>

static void fill_no_columns(uint16_t *dst, uint32_t count)
{
    for (uint32_t i = 0; i < count; i++) dst[i] = NMO_WORLD_NO_COLUMN;
}

nmo_status_t nmo_world_create(const nmo_world_desc_t *desc, nmo_world_t **out)
{
    if (out != NULL) *out = NULL;
    if (desc == NULL || desc->allocator == NULL || desc->types == NULL || out == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    const nmo_type_registry_t *types = desc->types;
    nmo_allocator_t *allocator = desc->allocator;
    nmo_allocator_t default_scratch = nmo_allocator_default();
    nmo_allocator_t *tmp_alloc =
        desc->scratch_allocator != NULL ? desc->scratch_allocator : &default_scratch;
    size_t type_count = types->types.count;
    uint32_t max_cid = 0;
    for (size_t i = 0; i < type_count; i++) {
        const nmo_type_descriptor_t *type = nmo_type_registry_get_by_id(types, (nmo_type_id_t)i);
        if (type != NULL && type->class_id < 65536u && type->class_id > max_cid) {
            max_cid = type->class_id;
        }
    }
    uint32_t class_limit = max_cid + 1u;
    bool *seen_layer = nmo_alloc_zeroed_array(tmp_alloc, class_limit, sizeof(bool), _Alignof(bool));
    nmo_class_id_t *layers = type_count != 0
        ? nmo_alloc(tmp_alloc, type_count * sizeof(*layers), _Alignof(nmo_class_id_t)) : NULL;
    uint32_t *row_of =
        nmo_alloc_zeroed_array(tmp_alloc, class_limit, sizeof(uint32_t), _Alignof(uint32_t));
    uint16_t *tmp_row =
        nmo_alloc(tmp_alloc, (size_t)class_limit * sizeof(uint16_t), _Alignof(uint16_t));
    uint16_t *scratch = nmo_alloc(
        tmp_alloc, (type_count + 1u) * (size_t)class_limit * sizeof(uint16_t), _Alignof(uint16_t));
    if (seen_layer == NULL || (type_count != 0 && layers == NULL) || row_of == NULL ||
        tmp_row == NULL || scratch == NULL) {
        nmo_free(tmp_alloc, seen_layer);
        nmo_free(tmp_alloc, layers);
        nmo_free(tmp_alloc, row_of);
        nmo_free(tmp_alloc, tmp_row);
        nmo_free(tmp_alloc, scratch);
        return NMO_ERR_NOMEM;
    }
    size_t layer_count = 0;
    for (size_t i = 0; i < type_count; i++) {
        const nmo_type_descriptor_t *type = nmo_type_registry_get_by_id(types, (nmo_type_id_t)i);
        if (type == NULL || type->class_id == 0 || type->class_id >= class_limit ||
            seen_layer[type->class_id]) {
            continue;
        }
        const nmo_type_descriptor_t *by_cid = nmo_type_query_find_by_class_id(types, type->class_id);
        if (by_cid != NULL && by_cid->class_id == type->class_id) {
            seen_layer[type->class_id] = true;
            layers[layer_count++] = type->class_id;
        }
    }
    fill_no_columns(scratch, class_limit); /* row 0: no layers */
    size_t row_count = 1u;
    size_t row_bytes = (size_t)class_limit * sizeof(uint16_t);
    for (size_t i = 0; i < type_count; i++) {
        const nmo_type_descriptor_t *type = nmo_type_registry_get_by_id(types, (nmo_type_id_t)i);
        if (type == NULL || type->class_id == 0 || type->class_id >= class_limit ||
            row_of[type->class_id] != 0) {
            continue;
        }
        fill_no_columns(tmp_row, class_limit);
        bool any = false;
        for (size_t j = 0; j < layer_count; j++) {
            nmo_class_id_t base = layers[j];
            if (nmo_type_registry_is_class_derived_from(types, type->class_id, base)) {
                tmp_row[base] = 0u;
                any = true;
            }
        }
        if (!any) continue;
        size_t match = 0;
        for (size_t r = 1u; r < row_count; r++) {
            if (memcmp(scratch + r * class_limit, tmp_row, row_bytes) == 0) {
                match = r;
                break;
            }
        }
        if (match == 0) {
            match = row_count++;
            memcpy(scratch + match * class_limit, tmp_row, row_bytes);
        }
        row_of[type->class_id] = (uint32_t)match;
    }
    nmo_world_t *world = nmo_alloc(allocator, sizeof(*world), _Alignof(nmo_world_t));
    uint32_t *world_row_of =
        nmo_alloc(allocator, (size_t)class_limit * sizeof(uint32_t), _Alignof(uint32_t));
    uint16_t *world_rows = nmo_alloc(allocator, row_count * row_bytes, _Alignof(uint16_t));
    if (world == NULL || world_row_of == NULL || world_rows == NULL) {
        nmo_free(tmp_alloc, seen_layer);
        nmo_free(tmp_alloc, layers);
        nmo_free(tmp_alloc, row_of);
        nmo_free(tmp_alloc, tmp_row);
        nmo_free(tmp_alloc, scratch);
        nmo_free(allocator, world);
        nmo_free(allocator, world_row_of);
        nmo_free(allocator, world_rows);
        return NMO_ERR_NOMEM;
    }
    memcpy(world_row_of, row_of, (size_t)class_limit * sizeof(uint32_t));
    memcpy(world_rows, scratch, row_count * row_bytes);
    nmo_free(tmp_alloc, seen_layer);
    nmo_free(tmp_alloc, layers);
    nmo_free(tmp_alloc, row_of);
    nmo_free(tmp_alloc, tmp_row);
    nmo_free(tmp_alloc, scratch);
    *world = (nmo_world_t){
        .types = types,
        .allocator = allocator,
        .scratch_storage = default_scratch,
        .scratch_allocator = desc->scratch_allocator,
        .class_limit = class_limit,
        .row_of = world_row_of,
        .rows = world_rows,
    };
    if (world->scratch_allocator == NULL) {
        world->scratch_allocator = &world->scratch_storage;
    }
    nmo_status_t status = nmo_world_storage_open(world);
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
    if (world->impl != NULL) nmo_world_storage_destroy(world);
    nmo_allocator_t *allocator = world->allocator;
    nmo_free(allocator, world->row_of);
    nmo_free(allocator, world->rows);
    nmo_free(allocator, world);
}

bool nmo_world_class_is_a(const nmo_world_t *world, nmo_class_id_t class_id, nmo_class_id_t base)
{
    if (class_id == 0 || base == 0) return false;
    /* A layer class and a class inside the table: the table knows */
    if (class_id < world->class_limit && base < world->class_limit &&
        nmo_world_class_has(world, base, (nmo_component_id_t)base)) {
        return nmo_world_class_has(world, class_id, (nmo_component_id_t)base);
    }
    /* Anything else: ask the registry, as a class test always did */
    return nmo_type_registry_is_class_derived_from(world->types, class_id, base);
}

/* ---- reads ---- */

bool nmo_world_has(const nmo_world_t *world, nmo_object_id_t id)
{
    return world != NULL && id != 0 && nmo_world_storage_class_of(world, id) != 0;
}

nmo_class_id_t nmo_world_class(const nmo_world_t *world, nmo_object_id_t id)
{
    return world != NULL && id != 0 ? nmo_world_storage_class_of(world, id) : 0;
}

const char *nmo_world_name(const nmo_world_t *world, nmo_object_id_t id)
{
    return world != NULL && id != 0 ? nmo_world_storage_name(world, id) : NULL;
}

uint32_t nmo_world_flags(const nmo_world_t *world, nmo_object_id_t id)
{
    return world != NULL && id != 0 ? nmo_world_storage_flags(world, id) : 0u;
}

bool nmo_world_is_a(const nmo_world_t *world, nmo_object_id_t id, nmo_class_id_t class_id)
{
    nmo_class_id_t own = nmo_world_class(world, id);
    return own != 0 && nmo_world_class_is_a(world, own, class_id);
}

const void *nmo_world_get(const nmo_world_t *world, nmo_object_id_t id, nmo_component_id_t c)
{
    return world != NULL && id != 0 ? nmo_world_storage_get(world, id, c) : NULL;
}

void *nmo_world_get_mut(nmo_world_t *world, nmo_object_id_t id, nmo_component_id_t c)
{
    /* Derived layers embed the same transform as their 3D entity base. */
    if (world && world->engine_owned && c < world->class_limit &&
        nmo_world_class_has(world, c, NMO_CID_3DENTITY)) return NULL;
    return world != NULL && id != 0 ? nmo_world_storage_get(world, id, c) : NULL;
}

nmo_object_id_t nmo_world_ref(const nmo_world_t *world, nmo_object_id_t holder,
                              const nmo_ref_t *ref)
{
    return world != NULL && ref != NULL ? nmo_world_storage_ref(world, holder, ref) : 0;
}

bool nmo_world_hidden(const nmo_world_t *world, nmo_object_id_t id)
{
    return world != NULL && id != 0 && nmo_world_storage_hidden(world, id);
}

nmo_status_t nmo_world_set_hidden(nmo_world_t *world, nmo_object_id_t id, bool hidden)
{
    if (world == NULL) return NMO_ERR_INVALID_ARGUMENT;
    return id != 0 ? nmo_world_storage_set_hidden(world, id, hidden) : NMO_ERR_NOT_FOUND;
}

nmo_status_t nmo_world_copy_state(nmo_world_t *world, nmo_object_id_t copy, nmo_object_id_t original,
                                  nmo_object_id_map_fn map, void *user)
{
    if (world == NULL || copy == 0 || original == 0 || map == NULL) return NMO_ERR_INVALID_ARGUMENT;
    return nmo_world_storage_copy(world, copy, original, map, user);
}

nmo_object_id_t nmo_world_named(const nmo_world_t *world, const char *name, nmo_class_id_t class_id,
                                nmo_world_keep_fn keep, void *user)
{
    return world != NULL && name != NULL ? nmo_world_storage_named(world, name, class_id, keep, user) : 0;
}

const char *nmo_world_iter_name(const nmo_world_iter_t *it, uint32_t i)
{
    return it != NULL && it->world != NULL && i < it->count ? nmo_world_storage_name(it->world, it->ids[i])
                                                             : NULL;
}

nmo_arena_t *nmo_world_arena(nmo_world_t *world, nmo_object_id_t id)
{
    return world != NULL && id != 0 ? nmo_world_storage_arena(world, id) : NULL;
}

bool nmo_world_ref_to(const nmo_world_t *world, nmo_object_id_t holder, nmo_object_id_t target,
                      nmo_ref_t *out)
{
    if (world == NULL || out == NULL) return false;
    return nmo_world_storage_ref_to(world, holder, target, out);
}

bool nmo_world_resolve(const nmo_world_t *world, nmo_object_id_t id, nmo_world_row_t *out)
{
    if (out == NULL) return false;
    if (world != NULL && id != 0 && nmo_world_storage_resolve(world, id, out)) return true;
    *out = (nmo_world_row_t){0};
    return false;
}

/* ---- writes ---- */

nmo_status_t nmo_world_set_flags(nmo_world_t *world, nmo_object_id_t id, uint32_t flags)
{
    if (world == NULL) return NMO_ERR_INVALID_ARGUMENT;
    if (id == 0) return NMO_ERR_NOT_FOUND;
    return nmo_world_storage_set_flags(world, id, flags);
}

nmo_status_t nmo_world_set_name(nmo_world_t *world, nmo_object_id_t id, const char *name)
{
    if (world == NULL) return NMO_ERR_INVALID_ARGUMENT;
    if (id == 0) return NMO_ERR_NOT_FOUND;
    return nmo_world_storage_set_name(world, id, name);
}

/* ---- structure ---- */

nmo_status_t nmo_world_register_component(nmo_world_t *world, const nmo_component_desc_t *desc,
                                          nmo_component_id_t *out)
{
    if (world == NULL || desc == NULL || out == NULL) return NMO_ERR_INVALID_ARGUMENT;
    return nmo_world_storage_register_component(world, desc, out);
}

nmo_status_t nmo_world_reserve(nmo_world_t *world, nmo_object_id_t count,
                               nmo_object_id_t *out_first)
{
    if (world == NULL || count == 0 || out_first == NULL) return NMO_ERR_INVALID_ARGUMENT;
    return nmo_world_storage_reserve(world, count, out_first);
}

nmo_status_t nmo_world_add(nmo_world_t *world, nmo_object_id_t id, nmo_class_id_t class_id,
                           const char *name)
{
    if (world == NULL || id == 0 || class_id == 0) return NMO_ERR_INVALID_ARGUMENT;
    return nmo_world_storage_add(world, id, class_id, name);
}

nmo_status_t nmo_world_remove(nmo_world_t *world, nmo_object_id_t id)
{
    if (world == NULL) return NMO_ERR_INVALID_ARGUMENT;
    return id != 0 ? nmo_world_storage_remove(world, id) : NMO_ERR_NOT_FOUND;
}

nmo_status_t nmo_world_load(nmo_world_t *world, const nmo_world_load_desc_t *desc,
                            nmo_object_id_t *out_first)
{
    if (world == NULL || desc == NULL || desc->repository == NULL || out_first == NULL ||
        desc->first == 0 || desc->last < desc->first) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    return nmo_world_storage_load(world, desc, out_first);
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
    if (world == NULL || id == 0 || c == 0 || (c & NMO_WORLD_REGISTERED_COMPONENT_BIT) != 0u) {
        return NULL;
    }
    const nmo_type_descriptor_t *layer = nmo_type_query_find_by_class_id(world->types, c);
    if (layer == NULL || layer->class_id != c || field >= layer->field_count) return NULL;
    const nmo_type_field_t *descriptor = &layer->fields[field];
    if (!(descriptor->flags & (NMO_FIELD_POINTER | NMO_FIELD_REPEATED)) ||
        descriptor->size != sizeof(void *) || nmo_field_is_base_embedding(layer, descriptor)) {
        return NULL;
    }
    uint8_t *state = nmo_world_storage_get(world, id, c);
    if (state == NULL) return NULL;
    void *data = NULL; /* the field holds a typed pointer: read and write it as bytes */
    memcpy(&data, state + descriptor->offset, sizeof(data));
    if (data == NULL) return data;
    /* A size the reflection cannot give is 0: the backend hands out only buffers of its own */
    size_t bytes = 0;
    if (!buffer_bytes(world, layer, descriptor, state, data, &bytes)) bytes = 0;
    return nmo_world_storage_buffer_mut(world, id, state + descriptor->offset, bytes);
}

void *nmo_world_sparse_ensure(nmo_world_t *world, nmo_object_id_t id, nmo_component_id_t c)
{
    if (world == NULL || id == 0) return NULL;
    return nmo_world_storage_sparse_ensure(world, id, c);
}

nmo_status_t nmo_world_sparse_remove(nmo_world_t *world, nmo_object_id_t id, nmo_component_id_t c)
{
    if (world == NULL) return NMO_ERR_INVALID_ARGUMENT;
    return id != 0 ? nmo_world_storage_sparse_remove(world, id, c) : NMO_ERR_NOT_FOUND;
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
    for (nmo_component_id_t c = 1; c < row.layer_limit; c++) {
        if (row.layer_column_of[c] != NMO_WORLD_NO_COLUMN) return nmo_world_row_get(&row, c);
    }
    return NULL;
}

/* A layer is a component: the object has it when its class is or derives from the layer's */
static const void *source_layer(void *user, nmo_object_id_t id, const nmo_type_descriptor_t *layer)
{
    if (layer == NULL || layer->class_id == 0 ||
        (layer->class_id & NMO_WORLD_REGISTERED_COMPONENT_BIT) != 0u) {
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

nmo_status_t nmo_world_collect_checked(const nmo_world_t *world, const nmo_world_query_desc_t *desc,
                                       nmo_object_id_t **out_ids, size_t *out_count)
{
    if (out_ids == NULL || out_count == NULL) return NMO_ERR_INVALID_ARGUMENT;
    *out_ids = NULL;
    *out_count = 0;
    if (world == NULL) return NMO_ERR_INVALID_ARGUMENT;
    nmo_allocator_t *scratch = world->scratch_allocator;
    size_t count = 0, capacity = 0;
    nmo_object_id_t *ids = NULL;
    nmo_world_iter_t it;
    nmo_world_query_begin(world, desc, &it);
    while (nmo_world_query_next(&it)) {
        size_t needed;
        if (!nmo_array_checked_count(count, it.count, sizeof(*ids), &needed)) {
            nmo_free(scratch, ids);
            return NMO_ERR_LIMIT_EXCEEDED;
        }
        if (!nmo_reserve_items(scratch, (void **)&ids, count, &capacity, needed, sizeof(*ids))) {
            nmo_free(scratch, ids);
            return NMO_ERR_NOMEM;
        }
        memcpy(ids + count, it.ids, it.count * sizeof(*ids));
        count += it.count;
    }
    if (count > 1) qsort(ids, count, sizeof(*ids), compare_ids);
    *out_ids = ids;
    *out_count = count;
    return NMO_OK;
}

size_t nmo_world_collect(const nmo_world_t *world, const nmo_world_query_desc_t *desc,
                         nmo_object_id_t **out_ids)
{
    size_t count = 0;
    (void)nmo_world_collect_checked(world, desc, out_ids, &count);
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
    return it->world != NULL && nmo_world_storage_query_next(it);
}
