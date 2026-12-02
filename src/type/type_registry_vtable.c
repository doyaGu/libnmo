#include "type_registry_internal.h"

#include <stddef.h>
#include <string.h>

static const nmo_type_vtable_t *nmo_type_metadata_default_vtable(
    const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry)
{
    if (!type || !registry || type->id == NMO_TYPE_ID_INVALID) {
        return NULL;
    }

    const nmo_specialized_metadata_t *metadata =
        nmo_type_registry_get_metadata(registry, type->id);
    if (!metadata) {
        return NULL;
    }

    switch (metadata->metadata_type) {
        case NMO_METADATA_TYPE_ENUM:
            return (type->category & NMO_TYPE_CATEGORY_ENUM)
                ? &nmo_type_vtable_enum
                : NULL;
        case NMO_METADATA_TYPE_FLAGS:
            return (type->category & NMO_TYPE_CATEGORY_FLAGS)
                ? &nmo_type_vtable_flags
                : NULL;
        case NMO_METADATA_TYPE_STRUCT:
            return (type->category & NMO_TYPE_CATEGORY_STRUCT)
                ? &nmo_type_vtable_reflected_struct
                : NULL;
        case NMO_METADATA_TYPE_UNION:
            return (type->category & NMO_TYPE_CATEGORY_UNION)
                ? &nmo_type_vtable_reflected_struct
                : NULL;
        default:
            return NULL;
    }
}

static const nmo_type_vtable_t *nmo_type_category_default_vtable(
    const nmo_type_descriptor_t *type)
{
    if (!type) {
        return NULL;
    }

    if (type->category & NMO_TYPE_CATEGORY_ENUM) {
        return &nmo_type_vtable_enum;
    }
    if (type->category & NMO_TYPE_CATEGORY_FLAGS) {
        return &nmo_type_vtable_flags;
    }
    if (type->category & NMO_TYPE_CATEGORY_OBJECT_REF) {
        return &nmo_type_vtable_object_ref;
    }
    if (type->category & (NMO_TYPE_CATEGORY_STRUCT | NMO_TYPE_CATEGORY_UNION)) {
        return &nmo_type_vtable_reflected_struct;
    }
    return NULL;
}

static const nmo_type_vtable_t *nmo_type_base_default_vtable(
    const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry)
{
    if (!type || !registry || nmo_guid_is_null(type->base_type)) {
        return NULL;
    }

    const nmo_type_descriptor_t *base =
        nmo_type_registry_find_by_guid(registry, type->base_type);
    if (!base || !base->vtable || base->size != type->size) {
        return NULL;
    }

    return base->vtable;
}

static const nmo_type_vtable_t *nmo_type_select_default_vtable(
    const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    nmo_type_vtable_source_t *out_source)
{
    const nmo_type_vtable_t *metadata_vtable =
        nmo_type_metadata_default_vtable(type, registry);
    if (metadata_vtable) {
        if (out_source) {
            *out_source = NMO_TYPE_VTABLE_SOURCE_METADATA_DEFAULT;
        }
        return metadata_vtable;
    }

    const nmo_type_vtable_t *base_vtable =
        nmo_type_base_default_vtable(type, registry);
    if (base_vtable) {
        if (out_source) {
            *out_source = NMO_TYPE_VTABLE_SOURCE_BASE_DEFAULT;
        }
        return base_vtable;
    }

    const nmo_type_vtable_t *category_vtable =
        nmo_type_category_default_vtable(type);
    if (category_vtable) {
        if (out_source) {
            *out_source = NMO_TYPE_VTABLE_SOURCE_CATEGORY_DEFAULT;
        }
        return category_vtable;
    }

    if (out_source) {
        *out_source = NMO_TYPE_VTABLE_SOURCE_NONE;
    }
    return NULL;
}

static void nmo_type_set_vtable_source(
    nmo_type_descriptor_t *type,
    nmo_type_vtable_source_t source)
{
    if (type && type->ext) {
        type->ext->vtable_source = source;
    }
}

#define NMO_VTABLE_SLOT_CREATE               (1u << 0)
#define NMO_VTABLE_SLOT_DESTROY              (1u << 1)
#define NMO_VTABLE_SLOT_COPY                 (1u << 2)
#define NMO_VTABLE_SLOT_SERIALIZE            (1u << 3)
#define NMO_VTABLE_SLOT_DESERIALIZE          (1u << 4)
#define NMO_VTABLE_SLOT_PREPARE_DEPENDENCIES (1u << 5)
#define NMO_VTABLE_SLOT_REMAP_DEPENDENCIES   (1u << 6)
#define NMO_VTABLE_SLOT_PRE_DELETE           (1u << 7)
#define NMO_VTABLE_SLOT_POST_DELETE          (1u << 8)
#define NMO_VTABLE_SLOT_VALIDATE             (1u << 9)
#define NMO_VTABLE_SLOT_EQUALS               (1u << 10)
#define NMO_VTABLE_SLOT_HASH                 (1u << 11)
#define NMO_VTABLE_SLOT_TO_STRING            (1u << 12)
#define NMO_VTABLE_SLOT_FROM_STRING          (1u << 13)
#define NMO_VTABLE_SLOT_ENUMERATE_REFS       (1u << 14)
#define NMO_VTABLE_SLOT_ALL                  ((1u << 15) - 1u)
#define NMO_VTABLE_SLOT_VALUE_STRING         (NMO_VTABLE_SLOT_TO_STRING | NMO_VTABLE_SLOT_FROM_STRING)

static uint32_t nmo_type_vtable_present_slots(const nmo_type_vtable_t *vtable)
{
    if (!vtable) {
        return 0u;
    }

    uint32_t slots = 0u;
#define NMO_MARK_VTABLE_SLOT(slot, bit) \
    do { \
        if (vtable->slot) { \
            slots |= (bit); \
        } \
    } while (0)

    NMO_MARK_VTABLE_SLOT(create, NMO_VTABLE_SLOT_CREATE);
    NMO_MARK_VTABLE_SLOT(destroy, NMO_VTABLE_SLOT_DESTROY);
    NMO_MARK_VTABLE_SLOT(copy, NMO_VTABLE_SLOT_COPY);
    NMO_MARK_VTABLE_SLOT(serialize, NMO_VTABLE_SLOT_SERIALIZE);
    NMO_MARK_VTABLE_SLOT(deserialize, NMO_VTABLE_SLOT_DESERIALIZE);
    NMO_MARK_VTABLE_SLOT(prepare_dependencies, NMO_VTABLE_SLOT_PREPARE_DEPENDENCIES);
    NMO_MARK_VTABLE_SLOT(remap_dependencies, NMO_VTABLE_SLOT_REMAP_DEPENDENCIES);
    NMO_MARK_VTABLE_SLOT(pre_delete, NMO_VTABLE_SLOT_PRE_DELETE);
    NMO_MARK_VTABLE_SLOT(post_delete, NMO_VTABLE_SLOT_POST_DELETE);
    NMO_MARK_VTABLE_SLOT(validate, NMO_VTABLE_SLOT_VALIDATE);
    NMO_MARK_VTABLE_SLOT(equals, NMO_VTABLE_SLOT_EQUALS);
    NMO_MARK_VTABLE_SLOT(hash, NMO_VTABLE_SLOT_HASH);
    NMO_MARK_VTABLE_SLOT(to_string, NMO_VTABLE_SLOT_TO_STRING);
    NMO_MARK_VTABLE_SLOT(from_string, NMO_VTABLE_SLOT_FROM_STRING);
    NMO_MARK_VTABLE_SLOT(enumerate_refs, NMO_VTABLE_SLOT_ENUMERATE_REFS);

#undef NMO_MARK_VTABLE_SLOT
    return slots;
}

static void nmo_type_vtable_clear_slots(
    nmo_type_vtable_t *vtable,
    uint32_t slots)
{
    if (!vtable || slots == 0u) {
        return;
    }

#define NMO_CLEAR_VTABLE_SLOT(slot, bit) \
    do { \
        if ((slots & (bit)) != 0u) { \
            vtable->slot = NULL; \
        } \
    } while (0)

    NMO_CLEAR_VTABLE_SLOT(create, NMO_VTABLE_SLOT_CREATE);
    NMO_CLEAR_VTABLE_SLOT(destroy, NMO_VTABLE_SLOT_DESTROY);
    NMO_CLEAR_VTABLE_SLOT(copy, NMO_VTABLE_SLOT_COPY);
    NMO_CLEAR_VTABLE_SLOT(serialize, NMO_VTABLE_SLOT_SERIALIZE);
    NMO_CLEAR_VTABLE_SLOT(deserialize, NMO_VTABLE_SLOT_DESERIALIZE);
    NMO_CLEAR_VTABLE_SLOT(prepare_dependencies, NMO_VTABLE_SLOT_PREPARE_DEPENDENCIES);
    NMO_CLEAR_VTABLE_SLOT(remap_dependencies, NMO_VTABLE_SLOT_REMAP_DEPENDENCIES);
    NMO_CLEAR_VTABLE_SLOT(pre_delete, NMO_VTABLE_SLOT_PRE_DELETE);
    NMO_CLEAR_VTABLE_SLOT(post_delete, NMO_VTABLE_SLOT_POST_DELETE);
    NMO_CLEAR_VTABLE_SLOT(validate, NMO_VTABLE_SLOT_VALIDATE);
    NMO_CLEAR_VTABLE_SLOT(equals, NMO_VTABLE_SLOT_EQUALS);
    NMO_CLEAR_VTABLE_SLOT(hash, NMO_VTABLE_SLOT_HASH);
    NMO_CLEAR_VTABLE_SLOT(to_string, NMO_VTABLE_SLOT_TO_STRING);
    NMO_CLEAR_VTABLE_SLOT(from_string, NMO_VTABLE_SLOT_FROM_STRING);
    NMO_CLEAR_VTABLE_SLOT(enumerate_refs, NMO_VTABLE_SLOT_ENUMERATE_REFS);

#undef NMO_CLEAR_VTABLE_SLOT
}

static uint32_t nmo_type_vtable_fill_default_slots(
    nmo_type_vtable_t *target,
    const nmo_type_vtable_t *defaults,
    uint32_t allowed_slots)
{
    if (!target || !defaults) {
        return 0u;
    }

    uint32_t filled = 0u;
#define NMO_FILL_VTABLE_SLOT(slot, bit) \
    do { \
        if (((allowed_slots) & (bit)) != 0u && defaults->slot && !target->slot) { \
            target->slot = defaults->slot; \
            filled |= (bit); \
        } \
    } while (0)

    NMO_FILL_VTABLE_SLOT(create, NMO_VTABLE_SLOT_CREATE);
    NMO_FILL_VTABLE_SLOT(destroy, NMO_VTABLE_SLOT_DESTROY);
    NMO_FILL_VTABLE_SLOT(copy, NMO_VTABLE_SLOT_COPY);
    NMO_FILL_VTABLE_SLOT(serialize, NMO_VTABLE_SLOT_SERIALIZE);
    NMO_FILL_VTABLE_SLOT(deserialize, NMO_VTABLE_SLOT_DESERIALIZE);
    NMO_FILL_VTABLE_SLOT(prepare_dependencies, NMO_VTABLE_SLOT_PREPARE_DEPENDENCIES);
    NMO_FILL_VTABLE_SLOT(remap_dependencies, NMO_VTABLE_SLOT_REMAP_DEPENDENCIES);
    NMO_FILL_VTABLE_SLOT(pre_delete, NMO_VTABLE_SLOT_PRE_DELETE);
    NMO_FILL_VTABLE_SLOT(post_delete, NMO_VTABLE_SLOT_POST_DELETE);
    NMO_FILL_VTABLE_SLOT(validate, NMO_VTABLE_SLOT_VALIDATE);
    NMO_FILL_VTABLE_SLOT(equals, NMO_VTABLE_SLOT_EQUALS);
    NMO_FILL_VTABLE_SLOT(hash, NMO_VTABLE_SLOT_HASH);
    NMO_FILL_VTABLE_SLOT(to_string, NMO_VTABLE_SLOT_TO_STRING);
    NMO_FILL_VTABLE_SLOT(from_string, NMO_VTABLE_SLOT_FROM_STRING);
    NMO_FILL_VTABLE_SLOT(enumerate_refs, NMO_VTABLE_SLOT_ENUMERATE_REFS);

#undef NMO_FILL_VTABLE_SLOT
    return filled;
}

static bool nmo_type_vtable_has_any_slot(const nmo_type_vtable_t *vtable)
{
    return nmo_type_vtable_present_slots(vtable) != 0u;
}

static bool nmo_type_current_vtable_is_owned(const nmo_type_descriptor_t *type)
{
    return type && type->ext && type->ext->owned_vtable &&
           type->vtable == (const nmo_type_vtable_t *)type->ext->owned_vtable;
}

static void nmo_type_release_owned_vtable(
    const nmo_type_registry_t *registry,
    nmo_type_descriptor_t *type)
{
    if (!registry || !type || !type->ext || !type->ext->owned_vtable) {
        return;
    }

    nmo_type_vtable_t *owned = type->ext->owned_vtable;
    if (type->vtable == (const nmo_type_vtable_t *)owned) {
        type->vtable = NULL;
    }
    nmo_type_registry_t *mutable_registry = (nmo_type_registry_t *)registry;
    nmo_free(&mutable_registry->type_allocator, owned);
    type->ext->owned_vtable = NULL;
}

static void nmo_type_set_direct_default_vtable(
    nmo_type_descriptor_t *type,
    const nmo_type_vtable_t *default_vtable,
    nmo_type_vtable_source_t source)
{
    type->vtable = default_vtable;
    nmo_type_set_vtable_source(type, source);
    if (type->ext) {
        type->ext->vtable_default_slots =
            nmo_type_vtable_present_slots(default_vtable);
    }
}

static void nmo_type_set_value_default_vtable(
    nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    const nmo_type_vtable_t *default_vtable,
    nmo_type_vtable_source_t source)
{
    if (!type || !registry || !default_vtable) {
        return;
    }

    nmo_type_registry_t *mutable_registry = (nmo_type_registry_t *)registry;
    nmo_type_vtable_t *owned_vtable = (nmo_type_vtable_t *)nmo_alloc(
        &mutable_registry->type_allocator,
        sizeof(nmo_type_vtable_t),
        _Alignof(nmo_type_vtable_t));
    if (!owned_vtable) {
        return;
    }

    memset(owned_vtable, 0, sizeof(*owned_vtable));
    uint32_t default_slots = nmo_type_vtable_fill_default_slots(
        owned_vtable,
        default_vtable,
        NMO_VTABLE_SLOT_VALUE_STRING);
    if (default_slots == 0u) {
        nmo_free(&mutable_registry->type_allocator, owned_vtable);
        return;
    }

    type->vtable = owned_vtable;
    if (type->ext) {
        type->ext->owned_vtable = owned_vtable;
        type->ext->vtable_source = source;
        type->ext->vtable_default_slots = default_slots;
    }
}

void nmo_type_assign_default_vtable(
    nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry)
{
    if (!type) {
        return;
    }

    nmo_type_vtable_source_t default_source = NMO_TYPE_VTABLE_SOURCE_NONE;
    const nmo_type_vtable_t *default_vtable =
        nmo_type_select_default_vtable(type, registry, &default_source);
    nmo_type_vtable_source_t current_source =
        type->ext
            ? type->ext->vtable_source
            : (type->vtable ? NMO_TYPE_VTABLE_SOURCE_EXPLICIT
                            : NMO_TYPE_VTABLE_SOURCE_NONE);

    if (!type->vtable) {
        if (default_vtable) {
            if (default_source == NMO_TYPE_VTABLE_SOURCE_BASE_DEFAULT) {
                nmo_type_set_value_default_vtable(type, registry, default_vtable, default_source);
            } else {
                nmo_type_set_direct_default_vtable(type, default_vtable, default_source);
            }
        } else {
            nmo_type_set_vtable_source(type, NMO_TYPE_VTABLE_SOURCE_NONE);
            if (type->ext) {
                type->ext->vtable_default_slots = 0u;
            }
        }
        return;
    }

    if (current_source == NMO_TYPE_VTABLE_SOURCE_BASE_DEFAULT ||
        current_source == NMO_TYPE_VTABLE_SOURCE_CATEGORY_DEFAULT ||
        current_source == NMO_TYPE_VTABLE_SOURCE_METADATA_DEFAULT) {
        if (nmo_type_current_vtable_is_owned(type)) {
            nmo_type_release_owned_vtable(registry, type);
        }
        if (default_vtable) {
            if (default_source == NMO_TYPE_VTABLE_SOURCE_BASE_DEFAULT) {
                nmo_type_set_value_default_vtable(type, registry, default_vtable, default_source);
            } else {
                nmo_type_set_direct_default_vtable(type, default_vtable, default_source);
            }
        } else {
            type->vtable = NULL;
            nmo_type_set_vtable_source(type, NMO_TYPE_VTABLE_SOURCE_NONE);
            if (type->ext) {
                type->ext->vtable_default_slots = 0u;
            }
        }
        return;
    }

    nmo_type_vtable_t merged = *type->vtable;
    if (current_source == NMO_TYPE_VTABLE_SOURCE_MERGED_DEFAULT && type->ext) {
        nmo_type_vtable_clear_slots(&merged, type->ext->vtable_default_slots);
    }

    uint32_t default_slots = default_vtable
        ? nmo_type_vtable_fill_default_slots(
            &merged, default_vtable, NMO_VTABLE_SLOT_VALUE_STRING)
        : 0u;

    if (default_slots == 0u) {
        if (current_source == NMO_TYPE_VTABLE_SOURCE_MERGED_DEFAULT &&
            nmo_type_current_vtable_is_owned(type)) {
            if (nmo_type_vtable_has_any_slot(&merged)) {
                *type->ext->owned_vtable = merged;
                type->ext->vtable_source = NMO_TYPE_VTABLE_SOURCE_EXPLICIT;
                type->ext->vtable_default_slots = 0u;
            } else {
                nmo_type_release_owned_vtable(registry, type);
                nmo_type_set_vtable_source(type, NMO_TYPE_VTABLE_SOURCE_NONE);
                if (type->ext) {
                    type->ext->vtable_default_slots = 0u;
                }
            }
        }
        return;
    }

    if (!registry) {
        return;
    }

    if (nmo_type_current_vtable_is_owned(type)) {
        *type->ext->owned_vtable = merged;
        type->ext->vtable_source = NMO_TYPE_VTABLE_SOURCE_MERGED_DEFAULT;
        type->ext->vtable_default_slots = default_slots;
        return;
    }

    nmo_type_registry_t *mutable_registry = (nmo_type_registry_t *)registry;
    nmo_type_vtable_t *owned_vtable = (nmo_type_vtable_t *)nmo_alloc(
        &mutable_registry->type_allocator,
        sizeof(nmo_type_vtable_t),
        _Alignof(nmo_type_vtable_t));
    if (!owned_vtable) {
        return;
    }

    *owned_vtable = merged;
    type->vtable = owned_vtable;
    if (type->ext) {
        type->ext->owned_vtable = owned_vtable;
        type->ext->vtable_source = NMO_TYPE_VTABLE_SOURCE_MERGED_DEFAULT;
        type->ext->vtable_default_slots = default_slots;
    }
}

nmo_status_t nmo_type_link_pending_direct_children(
    nmo_type_registry_t *registry,
    nmo_type_descriptor_t *parent)
{
    if (!registry || !parent || !parent->valid) {
        NMO_RETURN_OK();
    }

    for (size_t i = 0; i < registry->types.count; ++i) {
        nmo_type_descriptor_t **slot =
            (nmo_type_descriptor_t **)nmo_arena_array_get(&registry->types, i);
        nmo_type_descriptor_t *type = slot ? *slot : NULL;
        if (!type || !type->valid || type->id == parent->id ||
            !nmo_guid_equals(type->base_type, parent->guid)) {
            continue;
        }
        type->base_type_id = parent->id;
        NMO_RETURN_IF_ERROR(nmo_type_reg_child_list_append_unique(registry, parent->id, type->id));
    }

    NMO_RETURN_OK();
}

void nmo_type_refresh_default_vtable_subtree(
    nmo_type_registry_t *registry,
    nmo_type_id_t root_type_id)
{
    if (!registry || root_type_id < 0 ||
        (size_t)root_type_id >= registry->types.count) {
        return;
    }

    nmo_type_descriptor_t **slot =
        (nmo_type_descriptor_t **)nmo_arena_array_get(&registry->types, root_type_id);
    nmo_type_descriptor_t *type = slot ? *slot : NULL;
    if (!type || !type->valid) {
        return;
    }

    nmo_type_assign_default_vtable(type, registry);

    nmo_type_child_list_t *children = nmo_type_reg_get_child_list(registry, root_type_id);
    if (!children || children->arr.count == 0) {
        return;
    }

    nmo_type_id_t *child_ids = (nmo_type_id_t *)children->arr.data;
    size_t child_count = children->arr.count;
    for (size_t i = 0; i < child_count; ++i) {
        nmo_type_refresh_default_vtable_subtree(registry, child_ids[i]);
    }
}
