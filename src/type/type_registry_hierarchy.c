#include "type_registry_internal.h"

#include <stddef.h>
#include <string.h>

static void reset_class_id_inherited_cache(nmo_type_registry_t *registry) {
    if (!registry) {
        return;
    }

    if (registry->class_id_inherited_map) {
        nmo_hash_table_destroy(registry->class_id_inherited_map);
    }

    registry->class_id_inherited_map = nmo_hash_table_create(
        NULL,
        sizeof(uint32_t),
        sizeof(nmo_type_id_t),
        64,
        NULL,
        NULL);
    memset(registry->class_id_inherited_fast, 0, sizeof(registry->class_id_inherited_fast));
    registry->class_id_inherited_version = registry->registry_version;
}

#define NMO_TYPE_CLASS_ID_FAST_LIMIT \
    (sizeof(((nmo_type_registry_t *)0)->class_id_inherited_fast) / sizeof(uint32_t))

/* Remembers what a class id resolved to, for the next lookup. */
static void class_id_inherited_remember(nmo_type_registry_t *registry,
                                        uint32_t class_id,
                                        nmo_type_id_t type_id) {
    if (registry->class_id_inherited_map) {
        nmo_hash_table_insert(registry->class_id_inherited_map, &class_id, &type_id);
    }
    if (class_id < NMO_TYPE_CLASS_ID_FAST_LIMIT && type_id >= 0) {
        registry->class_id_inherited_fast[class_id] = (uint32_t)type_id + 1u;
    }
}

nmo_type_id_t nmo_type_reg_get_parent_type_id(
    const nmo_type_registry_t *registry,
    const nmo_type_descriptor_t *type)
{
    if (!registry || !type || nmo_guid_is_null(type->base_type)) {
        return NMO_TYPE_ID_INVALID;
    }

    if (type->base_type_id != NMO_TYPE_ID_INVALID) {
        return type->base_type_id;
    }

    nmo_type_id_t parent_id = NMO_TYPE_ID_INVALID;
    if (nmo_hash_table_get(registry->guid_map, &type->base_type, &parent_id) != NMO_OK) {
        return NMO_TYPE_ID_INVALID;
    }

    if (parent_id < 0 || (size_t)parent_id >= registry->types.count) {
        return NMO_TYPE_ID_INVALID;
    }

    return parent_id;
}

static bool has_type_inheritance_cycle(
    const nmo_type_registry_t *registry,
    nmo_type_id_t start_id)
{
    if (!registry || start_id == NMO_TYPE_ID_INVALID) {
        return false;
    }

    nmo_type_id_t slow = start_id;
    nmo_type_id_t fast = start_id;

    while (true) {
        const nmo_type_descriptor_t *slow_type =
            *(nmo_type_descriptor_t **)nmo_arena_array_get((nmo_arena_array_t*)&registry->types, slow);
        slow = nmo_type_reg_get_parent_type_id(registry, slow_type);
        if (slow == NMO_TYPE_ID_INVALID) {
            return false;
        }

        const nmo_type_descriptor_t *fast_type =
            *(nmo_type_descriptor_t **)nmo_arena_array_get((nmo_arena_array_t*)&registry->types, fast);
        fast = nmo_type_reg_get_parent_type_id(registry, fast_type);
        if (fast == NMO_TYPE_ID_INVALID) {
            return false;
        }
        fast_type = *(nmo_type_descriptor_t **)nmo_arena_array_get((nmo_arena_array_t*)&registry->types, fast);
        fast = nmo_type_reg_get_parent_type_id(registry, fast_type);
        if (fast == NMO_TYPE_ID_INVALID) {
            return false;
        }

        if (fast == slow) {
            return true;
        }
    }
}

void nmo_type_reg_ensure_class_id_inherited_cache(nmo_type_registry_t *registry) {
    if (!registry) {
        return;
    }

    if (!registry->class_id_inherited_map ||
        registry->class_id_inherited_version != registry->registry_version) {
        reset_class_id_inherited_cache(registry);
    }
}

static uint32_t class_parent_id_from_registry(
    const nmo_type_registry_t *registry,
    uint32_t class_id)
{
    if (!registry || class_id == 0) {
        return 0;
    }

    const nmo_type_descriptor_t *type =
        nmo_type_registry_find_by_class_id(registry, class_id);
    if (!type || nmo_guid_is_null(type->base_type)) {
        return 0;
    }

    const nmo_type_descriptor_t *base_type =
        nmo_type_registry_find_by_guid(registry, type->base_type);
    if (!base_type) {
        return 0;
    }

    return base_type->class_id;
}

const nmo_type_descriptor_t* nmo_type_registry_find_by_class_id(
    const nmo_type_registry_t *registry,
    uint32_t class_id) 
{
    if (!registry || class_id == 0) return NULL;

    nmo_type_id_t type_id;
    if (nmo_hash_table_get(registry->class_id_map, &class_id, &type_id) != NMO_OK) {
        return NULL;
    }

    if (type_id < 0 || (size_t)type_id >= registry->types.count) return NULL;
    
    nmo_type_descriptor_t *type = *(nmo_type_descriptor_t **)nmo_arena_array_get((nmo_arena_array_t*)&registry->types, type_id);
    return (type && type->valid) ? type : NULL;
}

const nmo_type_descriptor_t* nmo_type_registry_find_by_class_id_inherited(
    const nmo_type_registry_t *registry,
    uint32_t class_id)
{
    if (!registry || class_id == 0) return NULL;

    nmo_type_registry_t *mutable_registry = (nmo_type_registry_t *)registry;

    nmo_type_reg_ensure_class_id_inherited_cache(mutable_registry);

    if (class_id < NMO_TYPE_CLASS_ID_FAST_LIMIT &&
        mutable_registry->class_id_inherited_fast[class_id] != 0u) {
        return nmo_type_registry_get_by_id(
            mutable_registry,
            (nmo_type_id_t)(mutable_registry->class_id_inherited_fast[class_id] - 1u));
    }

    nmo_type_id_t cached_id = NMO_TYPE_ID_INVALID;
    if (mutable_registry->class_id_inherited_map &&
        nmo_hash_table_get(mutable_registry->class_id_inherited_map, &class_id, &cached_id) == NMO_OK) {
        if (class_id < NMO_TYPE_CLASS_ID_FAST_LIMIT && cached_id >= 0) {
            mutable_registry->class_id_inherited_fast[class_id] = (uint32_t)cached_id + 1u;
        }
        return nmo_type_registry_get_by_id(mutable_registry, cached_id);
    }

    // First try direct lookup
    const nmo_type_descriptor_t *type = nmo_type_registry_find_by_class_id(registry, class_id);
    if (type) {
        class_id_inherited_remember(mutable_registry, class_id, type->id);
        return type;
    }

    // Detect cycles using tortoise/hare on class hierarchy
    uint32_t slow = class_id;
    uint32_t fast = class_id;
    while (true) {
        slow = class_parent_id_from_registry(mutable_registry, slow);
        if (slow == 0) {
            break;
        }

        fast = class_parent_id_from_registry(mutable_registry, fast);
        if (fast == 0) {
            break;
        }
        fast = class_parent_id_from_registry(mutable_registry, fast);
        if (fast == 0) {
            break;
        }

        if (fast == slow) {
            return NULL;
        }
    }

    // Walk up class hierarchy to find parent with schema
    uint32_t current_class_id = class_id;
    while (true) {
        uint32_t parent_id = class_parent_id_from_registry(mutable_registry, current_class_id);
        if (parent_id == 0) {
            break;
        }

        type = nmo_type_registry_find_by_class_id(registry, parent_id);
        if (type) {
            class_id_inherited_remember(mutable_registry, class_id, type->id);
            return type;
        }

        current_class_id = parent_id;
    }

    return NULL;  // No schema found in hierarchy
}

bool nmo_type_registry_is_class_derived_from(
    const nmo_type_registry_t *registry,
    uint32_t class_id,
    uint32_t base_class_id)
{
    if (!registry || class_id == 0 || base_class_id == 0) {
        return false;
    }

    const nmo_type_descriptor_t *child =
        nmo_type_registry_find_by_class_id_inherited(registry, class_id);
    const nmo_type_descriptor_t *base =
        nmo_type_registry_find_by_class_id_inherited(registry, base_class_id);
    if (!child || !base) {
        return false;
    }

    return nmo_type_is_derived_from((nmo_type_registry_t *)registry, child->id, base->id);
}

uint32_t nmo_type_registry_get_class_parent(
    const nmo_type_registry_t *registry,
    uint32_t class_id)
{
    return class_parent_id_from_registry(registry, class_id);
}

int nmo_type_registry_get_class_ancestors(
    const nmo_type_registry_t *registry,
    uint32_t class_id,
    uint32_t *out_ancestors,
    int max_count)
{
    if (!registry || !out_ancestors || max_count <= 0 || class_id == 0) {
        return 0;
    }

    int count = 0;
    uint32_t current = class_parent_id_from_registry(registry, class_id);
    while (current != 0 && count < max_count) {
        out_ancestors[count++] = current;
        current = class_parent_id_from_registry(registry, current);
    }

    return count;
}

uint32_t nmo_type_registry_get_common_class_ancestor(
    const nmo_type_registry_t *registry,
    uint32_t class_id1,
    uint32_t class_id2)
{
    if (!registry || class_id1 == 0 || class_id2 == 0) {
        return 0;
    }

    uint32_t probe = class_id1;
    while (probe != 0) {
        if (nmo_type_registry_is_class_derived_from(registry, class_id2, probe)) {
            return probe;
        }
        probe = class_parent_id_from_registry(registry, probe);
    }

    return 0;
}

int32_t nmo_type_registry_get_class_derivation_level(
    const nmo_type_registry_t *registry,
    uint32_t class_id)
{
    if (!registry || class_id == 0) {
        return -1;
    }

    uint32_t slow = class_id;
    uint32_t fast = class_id;
    while (true) {
        slow = class_parent_id_from_registry(registry, slow);
        if (slow == 0) {
            break;
        }

        fast = class_parent_id_from_registry(registry, fast);
        if (fast == 0) {
            break;
        }
        fast = class_parent_id_from_registry(registry, fast);
        if (fast == 0) {
            break;
        }

        if (fast == slow) {
            return -1;
        }
    }

    int32_t level = 0;
    uint32_t current = class_id;
    while (current != 0) {
        uint32_t parent = class_parent_id_from_registry(registry, current);
        if (parent == 0) {
            return level;
        }
        level++;
        current = parent;
    }

    return -1;
}

static bool compute_compat_mask_recursive(
    nmo_type_registry_t *registry,
    size_t type_index,
    uint8_t *state)
{
    if (!registry || !state) {
        return false;
    }

    if (state[type_index] == 2u) {
        return true;
    }
    if (state[type_index] == 1u) {
        return false;
    }

    state[type_index] = 1u;
    nmo_type_descriptor_t *type = *(nmo_type_descriptor_t **)nmo_arena_array_get(&registry->types, type_index);
    if (!type || !type->valid) {
        state[type_index] = 2u;
        return true;
    }

    if (!nmo_guid_is_null(type->base_type)) {
        if (nmo_type_reg_ensure_parent_child_link(registry, type) != NMO_OK) {
            return false;
        }
        nmo_type_id_t parent_id = type->base_type_id;

        if (parent_id >= 0 && (size_t)parent_id < registry->types.count) {
            if (!compute_compat_mask_recursive(registry, (size_t)parent_id, state)) {
                return false;
            }

            const nmo_type_descriptor_t *parent =
                *(nmo_type_descriptor_t **)nmo_arena_array_get(&registry->types, parent_id);
            if (parent && parent->valid && parent->ext && type->ext) {
                const nmo_bit_array_t *src = &parent->ext->compat_mask.bits;
                nmo_bit_array_t *dst = &type->ext->compat_mask.bits;
                const size_t words = dst->word_capacity;

                for (size_t word = 0; word < words; word++) {
                    uint32_t parent_bits = (src->words && word < src->word_capacity) ? src->words[word] : 0;
                    dst->words[word] |= parent_bits;
                }
            }
        }
    }

    state[type_index] = 2u;
    return true;
}

void nmo_type_registry_update_derivation_masks(nmo_type_registry_t *registry) {
    if (!registry || registry->derivation_masks_valid) return;

    if (registry->types.count == 0) {
        registry->derivation_masks_valid = true;
        return;
    }

    // Ensure all valid types have an initialized mask with enough capacity.
    for (size_t i = 0; i < registry->types.count; i++) {
        nmo_type_descriptor_t *type = *(nmo_type_descriptor_t **)nmo_arena_array_get(&registry->types, i);
        if (type && type->valid) {
            if (nmo_type_reg_ensure_compat_mask_capacity(registry, type) != NMO_OK) {
                return;
            }
            if (!nmo_guid_is_null(type->base_type)) {
                if (nmo_type_reg_ensure_parent_child_link(registry, type) != NMO_OK) {
                    return;
                }
            }
        }
    }

    // Reset all masks
    for (size_t i = 0; i < registry->types.count; i++) {
        nmo_type_descriptor_t *type = *(nmo_type_descriptor_t **)nmo_arena_array_get(&registry->types, i);
        if (type && type->valid) {
            nmo_compat_mask_clear(&type->ext->compat_mask);
            nmo_compat_mask_set(&type->ext->compat_mask, (nmo_type_id_t)i); // Self-compatible
        }
    }

    nmo_allocator_t alloc = nmo_allocator_default();
    uint8_t *state = (uint8_t *)nmo_alloc(&alloc, registry->types.count, _Alignof(uint8_t));
    if (!state) {
        return;
    }
    memset(state, 0, registry->types.count);

    for (size_t i = 0; i < registry->types.count; i++) {
        if (state[i] == 0u) {
            if (!compute_compat_mask_recursive(registry, i, state)) {
                nmo_free(&alloc, state);
                return;
            }
        }
    }

    nmo_free(&alloc, state);
    registry->derivation_masks_valid = true;
}

static uint16_t count_hierarchy_depth(
    nmo_type_registry_t *registry,
    nmo_type_descriptor_t *type)
{
    uint16_t depth = 0;
    nmo_type_descriptor_t *current = type;
    while (current && current->valid) {
        depth++;
        if (nmo_guid_is_null(current->base_type)) {
            break;
        }
        nmo_type_id_t parent_id = current->base_type_id;
        if (parent_id == NMO_TYPE_ID_INVALID) {
            if (nmo_hash_table_get(registry->guid_map, &current->base_type, &parent_id) == NMO_OK) {
                current->base_type_id = parent_id;
            } else {
                break;
            }
        }
        current = (nmo_type_descriptor_t *)nmo_type_registry_get_by_id(registry, parent_id);
    }
    return depth;
}

/**
 * @brief Compute state layout for a single type
 * 
 * Builds hierarchy array (root first, self last) and computes state offsets.
 * Only computed for types with vtable (i.e., object types with state).
 */
static nmo_status_t compute_type_state_layout(
    nmo_type_registry_t *registry,
    nmo_type_descriptor_t *type)
{
    if (!type || !type->valid) {
        NMO_RETURN_OK();
    }
    
    /* Skip if already computed */
    if (type->ext && type->ext->hierarchy != NULL) {
        NMO_RETURN_OK();
    }
    
    /* Skip types without vtable (non-object types) */
    if (type->vtable == NULL) {
        if (type->ext) {
            type->ext->hierarchy_depth = 0;
            type->ext->total_state_size = 0;
        }
        NMO_RETURN_OK();
    }
    
    /* Count hierarchy depth */
    uint16_t depth = count_hierarchy_depth(registry, type);
    if (depth == 0) {
        NMO_RETURN_OK();
    }
    
    /* Allocate hierarchy array and offsets */
    const nmo_type_descriptor_t **hierarchy = (const nmo_type_descriptor_t **)nmo_alloc(
        &registry->type_allocator,
        sizeof(nmo_type_descriptor_t *) * depth,
        _Alignof(nmo_type_descriptor_t *));
    if (!hierarchy) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
            "Failed to allocate type hierarchy array");
    }
    
    uint32_t *offsets = (uint32_t *)nmo_alloc(
        &registry->type_allocator,
        sizeof(uint32_t) * depth,
        _Alignof(uint32_t));
    if (!offsets) {
        nmo_free(&registry->type_allocator, (void *)hierarchy);
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
            "Failed to allocate state offsets array");
    }
    
    /* Build hierarchy array (root first, self last) by traversing to root */
    size_t idx = depth;
    nmo_type_descriptor_t *current = type;
    while (current && current->valid && idx > 0) {
        idx--;
        hierarchy[idx] = current;
        if (nmo_guid_is_null(current->base_type)) {
            break;
        }
        nmo_type_id_t parent_id = current->base_type_id;
        if (parent_id == NMO_TYPE_ID_INVALID) {
            if (nmo_hash_table_get(registry->guid_map, &current->base_type, &parent_id) == NMO_OK) {
                current->base_type_id = parent_id;
            } else {
                break;
            }
        }
        current = (nmo_type_descriptor_t *)nmo_type_registry_get_by_id(registry, parent_id);
    }
    
    /* Compute state offsets for nested 'base' pattern
     * 
     * In C, when using nested structures like:
     *   struct Derived { struct Base base; int derived_field; };
     * The 'base' member is always at offset 0.
     * 
     * So for our inheritance chain, ALL ancestor states start at offset 0.
     * This allows safe casting between derived and base state pointers.
     */
    for (uint16_t i = 0; i < depth; i++) {
        offsets[i] = 0;  /* All ancestors at offset 0 due to nested base pattern */
    }
    
    /* Total size is the size of the most derived type (self)
     * Since we use nested base pattern, the derived type already includes all base sizes */
    uint32_t total_size = type->size;
    
    /* Store in type descriptor */
    if (!type->ext) {
        type->ext = (nmo_type_descriptor_ext_t *)nmo_alloc(
            &registry->type_allocator,
            sizeof(nmo_type_descriptor_ext_t),
            _Alignof(nmo_type_descriptor_ext_t));
        if (!type->ext) {
            nmo_free(&registry->type_allocator, (void *)hierarchy);
            nmo_free(&registry->type_allocator, offsets);
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "Failed to allocate type extension");
        }
        memset(type->ext, 0, sizeof(*type->ext));
    }

    type->ext->hierarchy = hierarchy;
    type->ext->state_offsets = offsets;
    type->ext->hierarchy_depth = depth;
    type->ext->total_state_size = total_size;
    
    NMO_RETURN_OK();
}

void nmo_type_registry_compute_state_layouts(nmo_type_registry_t *registry) {
    if (!registry) return;
    
    /* Ensure derivation masks are valid first (establishes base_type links) */
    nmo_type_registry_finalize(registry);
    
    /* Compute state layout for each type */
    for (size_t i = 0; i < registry->types.count; i++) {
        nmo_type_descriptor_t *type = *(nmo_type_descriptor_t **)nmo_arena_array_get(&registry->types, i);
        if (type && type->valid) {
            nmo_status_t status = compute_type_state_layout(registry, type);
            if (status != NMO_OK) {
                /* Log error but continue with other types */
            }
        }
    }
}

uint32_t nmo_type_get_state_offset(
    const nmo_type_registry_t *registry,
    const nmo_type_descriptor_t *derived_type,
    const nmo_type_descriptor_t *ancestor_type)
{
    (void)registry; /* Currently unused, but may be needed for lookup */
    
    if (!derived_type || !ancestor_type || !derived_type->ext || !derived_type->ext->hierarchy) {
        return (uint32_t)-1;
    }
    
    /* Search hierarchy for the ancestor type */
    for (uint16_t i = 0; i < derived_type->ext->hierarchy_depth; i++) {
        if (derived_type->ext->hierarchy[i] == ancestor_type ||
            nmo_guid_equals(derived_type->ext->hierarchy[i]->guid, ancestor_type->guid)) {
            return derived_type->ext->state_offsets[i];
        }
    }
    
    return (uint32_t)-1;
}

bool nmo_type_guids_compatible(
    const nmo_type_registry_t *registry,
    nmo_guid_t a,
    nmo_guid_t b) {
    if (nmo_guid_equals(a, b)) {
        return true;
    }
    if (registry == NULL) {
        return false;
    }
    nmo_type_id_t a_id = nmo_type_registry_guid_to_type_id(registry, a);
    nmo_type_id_t b_id = nmo_type_registry_guid_to_type_id(registry, b);
    if (a_id == NMO_TYPE_ID_INVALID || b_id == NMO_TYPE_ID_INVALID) {
        return false;
    }
    nmo_type_registry_t *mutable_registry = (nmo_type_registry_t *)registry; /* derivation cache */
    return nmo_type_get_derivation_depth(mutable_registry, a_id, b_id) >= 0 ||
           nmo_type_get_derivation_depth(mutable_registry, b_id, a_id) >= 0;
}

bool nmo_type_is_derived_from(
    nmo_type_registry_t *registry,
    nmo_type_id_t child_id,
    nmo_type_id_t parent_id) {
    
    if (!registry) return false;
    
    // Invalid IDs
    if (child_id < 0 || (size_t)child_id >= registry->types.count ||
        parent_id < 0 || (size_t)parent_id >= registry->types.count) {
        return false;
    }
    
    // NULL or invalid types
    const nmo_type_descriptor_t *child = *(nmo_type_descriptor_t **)nmo_arena_array_get((nmo_arena_array_t*)&registry->types, child_id);
    const nmo_type_descriptor_t *parent = *(nmo_type_descriptor_t **)nmo_arena_array_get((nmo_arena_array_t*)&registry->types, parent_id);
    if (!child || !child->valid || !parent || !parent->valid) {
        return false;
    }
    
    // Same type (trivial case)
    if (child_id == parent_id) {
        return true;
    }
    
    // Lazy update of derivation masks if needed
    if (!registry->derivation_masks_valid) {
        nmo_type_registry_update_derivation_masks(registry);
    }

    if (!registry->derivation_masks_valid) {
        return false;
    }
    
    if (!child->ext) {
        return false;
    }
    bool result = nmo_compat_mask_is_set(&child->ext->compat_mask, parent_id);
    return result;
}

nmo_status_t nmo_type_get_inheritance_chain(
    const nmo_type_registry_t *registry,
    nmo_type_id_t type_id,
    nmo_type_id_t **out_chain,
    size_t *out_count,
    nmo_arena_t *arena) {
    
    if (!registry || !out_chain || !out_count || !arena) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "NULL parameter");
    }
    
    // Validate type ID
    if (type_id < 0 || (size_t)type_id >= registry->types.count) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid type ID");
    }
    
    const nmo_type_descriptor_t *type = *(nmo_type_descriptor_t **)nmo_arena_array_get((nmo_arena_array_t*)&registry->types, type_id);
    if (!type || !type->valid) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid or unregistered type");
    }

    if (has_type_inheritance_cycle(registry, type_id)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR, "Circular inheritance detected");
    }
    
    // Count chain length (walk up base_type chain)
    size_t chain_length = 0;
    nmo_type_id_t current_id = type_id;
    
    while (current_id != NMO_TYPE_ID_INVALID) {
        chain_length++;
        const nmo_type_descriptor_t *current = *(nmo_type_descriptor_t **)nmo_arena_array_get((nmo_arena_array_t*)&registry->types, current_id);

        current_id = nmo_type_reg_get_parent_type_id(registry, current);
    }
    
    // Allocate output array
    nmo_type_id_t *chain = nmo_arena_alloc(arena, 
        chain_length * sizeof(nmo_type_id_t), 
        _Alignof(nmo_type_id_t));
    if (!chain) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "Failed to allocate chain array");
    }
    
    // Fill array (most-derived to least-derived)
    size_t index = 0;
    current_id = type_id;
    
    while (current_id != NMO_TYPE_ID_INVALID && index < chain_length) {
        chain[index++] = current_id;
        const nmo_type_descriptor_t *current = *(nmo_type_descriptor_t **)nmo_arena_array_get((nmo_arena_array_t*)&registry->types, current_id);
        
        current_id = nmo_type_reg_get_parent_type_id(registry, current);
    }
    
    *out_chain = chain;
    *out_count = index;
    NMO_RETURN_OK();
}

bool nmo_type_is_compatible(
    nmo_type_registry_t *registry,
    nmo_type_id_t type1,
    nmo_type_id_t type2) {
    
    // Check if type1 is derived from type2 OR type2 is derived from type1 (symmetric)
    return nmo_type_is_derived_from(registry, type1, type2) ||
           nmo_type_is_derived_from(registry, type2, type1);
}

int32_t nmo_type_get_derivation_depth(
    nmo_type_registry_t *registry,
    nmo_type_id_t child_id,
    nmo_type_id_t parent_id) {
    
    if (!registry) return -1;
    
    // Not derived
    if (!nmo_type_is_derived_from(registry, child_id, parent_id)) {
        return -1;
    }
    
    // Same type (depth 0)
    if (child_id == parent_id) {
        return 0;
    }
    
    // Walk up chain counting steps
    int32_t depth = 0;
    nmo_type_id_t current_id = child_id;

    if (has_type_inheritance_cycle(registry, child_id)) {
        return -1;
    }
    
    while (current_id != NMO_TYPE_ID_INVALID) {
        const nmo_type_descriptor_t *current = *(nmo_type_descriptor_t **)nmo_arena_array_get((nmo_arena_array_t*)&registry->types, current_id);

        nmo_type_id_t next_id = nmo_type_reg_get_parent_type_id(registry, current);
        if (next_id == NMO_TYPE_ID_INVALID) {
            break; // Reached root without finding parent_id
        }

        depth++;
        current_id = next_id;
        
        // Found parent
        if (current_id == parent_id) {
            return depth;
        }
        
    }
    
    return -1; // Should not reach here if is_derived_from returned true
}

/* --- 6.3.3: Type Conversion API --- */
