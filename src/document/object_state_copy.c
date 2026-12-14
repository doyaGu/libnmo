/**
 * @file object_state_copy.c
 * @brief One object's state copied out of its document with its references
 *        mapped: the type's own deep copy, then the copy remap's walk of every
 *        reference, through the caller's function instead of a copy's ID table.
 *        With NMO_OBJECT_STATE_COPY_SHARE, the buffers that hold no reference
 *        stay the source's. A new object's default state, without a document.
 */

#include "document/nmo_object_state_copy.h"

#include "nmo_runtime_kernel.h"
#include "../core/arena_internal.h"
#include "../object/object_storage_internal.h"
#include "format/nmo_object.h"
#include "type/nmo_reflection.h"
#include "type/nmo_type_query.h"
#include "type/nmo_type_system.h"

#include <stdlib.h>
#include <string.h>

/* Only share flat buffers here. Nested records (including texture slots)
   must remain private. Their layouts may explicitly share immutable bytes. */
static bool holds_refs(const nmo_type_registry_t *types, const nmo_type_descriptor_t *type,
                       int depth)
{
    if (type == NULL || depth > 8) return true; /* unknown: assume it may */
    if (type->category & NMO_TYPE_CATEGORY_OBJECT_REF) return true;
    for (size_t i = 0; i < type->field_count; i++) {
        const nmo_type_field_t *field = &type->fields[i];
        if (field->flags & (NMO_FIELD_REFERENCE | NMO_FIELD_REF_RECORD | NMO_FIELD_ID)) return true;
        if (field->flags & (NMO_FIELD_POINTER | NMO_FIELD_REPEATED)) return true;
        const nmo_type_descriptor_t *inner = nmo_type_query_find_by_guid(types, field->type_guid);
        if (inner == NULL || inner == type) continue;
        if (inner->category & NMO_TYPE_CATEGORY_OBJECT_REF) return true;
        if (inner->field_count != 0 && holds_refs(types, inner, depth + 1)) return true;
    }
    return false;
}

/* Whether a state of `type` points to anything: a pointer or repeated field at any level */
static bool points_out(const nmo_type_descriptor_t *type)
{
    const nmo_type_descriptor_ext_t *ext = type->ext;
    bool layered = ext != NULL && ext->hierarchy != NULL && ext->hierarchy_depth > 0;
    size_t levels = layered ? ext->hierarchy_depth : 1u;
    for (size_t level = 0; level < levels; level++) {
        const nmo_type_descriptor_t *layer = layered ? ext->hierarchy[level] : type;
        for (size_t i = 0; layer != NULL && i < layer->field_count; i++) {
            const nmo_type_field_t *field = &layer->fields[i];
            if ((field->flags & (NMO_FIELD_POINTER | NMO_FIELD_REPEATED)) &&
                !nmo_field_is_base_embedding(layer, field)) {
                return true;
            }
        }
    }
    return false;
}

/* Whether a reflected field is a pointer to a plain buffer that holds no reference: an array
   counted by another field of elements without references or pointers, or a string */
static bool shareable_field(const nmo_type_registry_t *types, const nmo_type_descriptor_t *layer,
                            const nmo_type_field_t *field)
{
    if (!(field->flags & (NMO_FIELD_POINTER | NMO_FIELD_REPEATED)) ||
        (field->flags & (NMO_FIELD_REFERENCE | NMO_FIELD_REF_RECORD | NMO_FIELD_ID)) ||
        field->size != sizeof(void *) || nmo_field_is_base_embedding(layer, field)) {
        return false;
    }
    const char *name = nmo_field_type_name(types, field->type_guid);
    if (name != NULL && strstr(name, "string") != NULL) return true;
    if (field->count_field_name == NULL || field->count_field_name[0] == '\0') return false;
    const nmo_type_descriptor_t *element = nmo_type_query_find_by_guid(types, field->type_guid);
    return element != NULL && !holds_refs(types, element, 0);
}

/* The sorted state offsets of the type's shareable buffers; NULL (and 0) for none */
static size_t *shareable_offsets(const nmo_type_registry_t *types,
                                 const nmo_type_descriptor_t *type, size_t *out_count)
{
    const nmo_type_descriptor_ext_t *ext = type->ext;
    bool layered = ext != NULL && ext->hierarchy != NULL && ext->hierarchy_depth > 0;
    size_t levels = layered ? ext->hierarchy_depth : 1u, count = 0, capacity = 0;
    size_t *offsets = NULL;
    for (size_t level = 0; level < levels; level++) {
        const nmo_type_descriptor_t *layer = layered ? ext->hierarchy[level] : type;
        size_t base = layered && ext->state_offsets != NULL ? ext->state_offsets[level] : 0u;
        for (size_t i = 0; layer != NULL && i < layer->field_count; i++) {
            if (!shareable_field(types, layer, &layer->fields[i])) continue;
            if (count == capacity) {
                capacity = capacity ? capacity * 2 : 8;
                size_t *grown = realloc(offsets, capacity * sizeof(*grown));
                if (grown == NULL) {
                    free(offsets);
                    *out_count = 0;
                    return NULL;
                }
                offsets = grown;
            }
            offsets[count++] = base + layer->fields[i].offset;
        }
    }
    for (size_t i = 1; i < count; i++) { /* few: insertion sort */
        size_t value = offsets[i], j = i;
        for (; j > 0 && offsets[j - 1] > value; j--) offsets[j] = offsets[j - 1];
        offsets[j] = value;
    }
    *out_count = count;
    return offsets;
}

nmo_arena_t *nmo_object_state_arena_create(nmo_allocator_t *allocator, size_t block_size)
{
    nmo_arena_t *arena = nmo_arena_create(allocator, block_size != 0 ? block_size : 64u * 1024u);
    if (arena != NULL) nmo_arena_use_destination_allocator_for_copies(arena);
    return arena;
}

nmo_status_t nmo_object_state_copy(const nmo_type_registry_t *types,
                                   const nmo_object_t *source, nmo_arena_t *arena,
                                   nmo_object_id_map_fn map, void *user, uint32_t flags,
                                   void *out_state, size_t capacity)
{
    if (types == NULL || source == NULL || arena == NULL || map == NULL || out_state == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (source->state == NULL || source->state_size == 0) return NMO_ERR_NOT_FOUND;
    if (source->state_size > capacity) return NMO_ERR_INVALID_ARGUMENT;
    const nmo_type_descriptor_t *type = nmo_type_query_find_for_object(types, source);
    if (type == NULL) return NMO_ERR_NOT_FOUND;
    /* A type without a copy of its own is copied byte for byte, which is only a copy when the
       state points to nothing: else mapping its references would write the source's arrays */
    if (type->vtable == NULL || type->vtable->copy == NULL) {
        if (points_out(type)) return NMO_ERR_NOT_SUPPORTED;
        memcpy(out_state, source->state, source->state_size);
        return nmo_runtime_map_refs(type, out_state, map, user);
    }
    nmo_object_layout_share_t share = {.state = source->state};
    size_t *offsets = NULL;
    if (flags & NMO_OBJECT_STATE_COPY_SHARE) {
        offsets = shareable_offsets(types, type, &share.count);
        share.offsets = offsets;
    }
    const nmo_object_layout_share_t *previous =
        nmo_object_layout_share((flags & NMO_OBJECT_STATE_COPY_SHARE) ? &share : NULL);
    nmo_status_t status = type->vtable->copy(source->state, out_state, type, arena);
    (void)nmo_object_layout_share(previous);
    free(offsets);
    return status == NMO_OK ? nmo_runtime_map_refs(type, out_state, map, user) : status;
}

nmo_status_t nmo_object_state_create(const nmo_type_registry_t *types, nmo_class_id_t class_id,
                                     nmo_arena_t *arena, void *out_state, size_t capacity)
{
    if (types == NULL || arena == NULL || out_state == NULL) return NMO_ERR_INVALID_ARGUMENT;
    const nmo_type_descriptor_t *type =
        nmo_type_registry_find_by_class_id_inherited(types, (uint32_t)class_id);
    if (type == NULL || type->size == 0) return NMO_ERR_NOT_FOUND;
    size_t size = type->ext != NULL && type->ext->total_state_size > 0 ? type->ext->total_state_size
                                                                      : type->size;
    if (size > capacity) return NMO_ERR_INVALID_ARGUMENT;
    nmo_allocator_t storage;
    nmo_status_t status = nmo_arena_get_allocator(arena, &storage);
    if (status != NMO_OK) return status;
    return nmo_runtime_create_state(types, type, out_state, arena, &storage);
}
