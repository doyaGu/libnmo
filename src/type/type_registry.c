#include "type_registry_internal.h"

#include <assert.h>
#include <stdalign.h>
#include <stddef.h>
#include <string.h>

static nmo_allocator_t type_allocator_from_registry(const nmo_type_registry_t *registry) {
    if (!registry) {
        return nmo_allocator_default();
    }
    return registry->type_allocator;
}

static size_t compat_mask_growth_bits(size_t required_bits) {
    if (required_bits == 0) {
        return (size_t)NMO_TYPE_COMPAT_MASK_SIZE;
    }
    size_t chunk = (size_t)NMO_TYPE_COMPAT_MASK_SIZE;
    if (chunk == 0) {
        chunk = 256;
    }
    return ((required_bits + chunk - 1u) / chunk) * chunk;
}

nmo_status_t nmo_type_reg_ensure_compat_mask_capacity(nmo_type_registry_t *registry, nmo_type_descriptor_t *type) {
    if (!registry || !type) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments to nmo_type_reg_ensure_compat_mask_capacity");
    }

    if (!type->ext) {
        type->ext = (nmo_type_descriptor_ext_t *)nmo_alloc(
            &registry->type_allocator,
            sizeof(nmo_type_descriptor_ext_t),
            _Alignof(nmo_type_descriptor_ext_t));
        if (!type->ext) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "Failed to allocate type extension");
        }
        memset(type->ext, 0, sizeof(*type->ext));
    }

    const size_t required_bits = compat_mask_growth_bits(registry->types.count);
    if (type->ext->compat_mask.bits.alloc.alloc == NULL) {
        nmo_allocator_t alloc = type_allocator_from_registry(registry);
        nmo_status_t init = nmo_bit_array_init(&type->ext->compat_mask.bits, required_bits, &alloc);
        if (init != NMO_OK) {
            return init;
        }
        NMO_RETURN_OK();
    }

    return nmo_bit_array_reserve(&type->ext->compat_mask.bits, required_bits);
}

/* ============================================================================
 * Note: nmo_type_registry_t is already defined in type_system.h
 * We just need to implement the functions that operate on it.
 * ============================================================================ */

/* ============================================================================
 * Helper Functions
 * ============================================================================ */

/**
 * @brief Hash function adapter for GUID keys
 */
size_t nmo_type_reg_guid_hash(const void *key, size_t key_size) {
    (void)key_size; // Always sizeof(nmo_guid_t)
    return (size_t)nmo_guid_hash(*(const nmo_guid_t *)key);
}

/**
 * @brief Compare function adapter for GUID keys
 */
int nmo_type_reg_guid_compare(const void *key1, const void *key2, size_t key_size) {
    (void)key_size; // Always sizeof(nmo_guid_t)
    return !nmo_guid_equals(*(const nmo_guid_t *)key1, *(const nmo_guid_t *)key2);
}

/**
 * @brief Hash function for string keys
 */
static size_t string_hash_func(const void *key, size_t key_size) {
    (void)key_size;
    const char *str = *(const char **)key;
    size_t hash = 5381;
    int c;
    while ((c = *str++)) {
        hash = ((hash << 5) + hash) + c; /* hash * 33 + c */
    }
    return hash;
}

/**
 * @brief Compare function for string keys
 */
static int string_compare_func(const void *key1, const void *key2, size_t key_size) {
    (void)key_size;
    const char *str1 = *(const char **)key1;
    const char *str2 = *(const char **)key2;
    return strcmp(str1, str2);
}

bool nmo_type_reg_pop_free_slot(nmo_type_registry_t *registry, size_t *out_slot) {
    if (!registry || !out_slot) {
        return false;
    }

    if (registry->free_slots.count == 0) {
        return false;
    }

    nmo_type_id_t slot = NMO_TYPE_ID_INVALID;
    nmo_arena_array_pop(&registry->free_slots, &slot);
    if (slot < 0) {
        return false;
    }
    *out_slot = (size_t)slot;
    return true;
}

void nmo_type_reg_push_free_slot(nmo_type_registry_t *registry, nmo_type_id_t slot) {
    if (!registry || slot < 0) {
        return;
    }
    nmo_arena_array_append(&registry->free_slots, &slot);
}

nmo_type_alias_list_t *nmo_type_reg_get_alias_list(nmo_type_registry_t *registry, nmo_type_id_t type_id) {
    if (!registry || type_id < 0 || (size_t)type_id >= registry->alias_lists.count) {
        return NULL;
    }
    return (nmo_type_alias_list_t *)nmo_arena_array_get(&registry->alias_lists, (size_t)type_id);
}

nmo_type_child_list_t *nmo_type_reg_get_child_list(nmo_type_registry_t *registry, nmo_type_id_t type_id) {
    if (!registry || type_id < 0 || (size_t)type_id >= registry->child_lists.count) {
        return NULL;
    }
    return (nmo_type_child_list_t *)nmo_arena_array_get(&registry->child_lists, (size_t)type_id);
}

nmo_status_t nmo_type_reg_alias_list_append(
    nmo_type_registry_t *registry,
    nmo_type_alias_list_t *list,
    const char *alias)
{
    if (!registry || !list || !alias) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Invalid arguments to nmo_type_reg_alias_list_append");
    }

    if (list->arr.arena == NULL) {
        nmo_status_t init = nmo_arena_array_init(&list->arr, sizeof(const char *), 4, registry->arena);
        if (init != NMO_OK) return init;
    }

    return nmo_arena_array_append(&list->arr, &alias);
}

static void free_alias_list(nmo_type_registry_t *registry, nmo_type_id_t type_id) {
    nmo_type_alias_list_t *list = nmo_type_reg_get_alias_list(registry, type_id);
    if (!list || list->arr.count == 0) {
        return;
    }

    NMO_OWNERSHIP_EXPECT(list->alias_string_ownership, NMO_OWNERSHIP_HEAP);

    for (size_t i = 0; i < list->arr.count; i++) {
        const char **alias = (const char **)nmo_arena_array_get(&list->arr, i);
        if (alias && *alias) {
            nmo_free(&registry->type_allocator, (void *)*alias);
        }
    }

    nmo_arena_array_clear(&list->arr);
}

static nmo_status_t child_list_append(
    nmo_type_registry_t *registry,
    nmo_type_child_list_t *list,
    nmo_type_id_t child_id)
{
    if (!registry || !list || child_id < 0) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Invalid arguments to child_list_append");
    }

    if (list->arr.arena == NULL) {
        nmo_status_t init = nmo_arena_array_init(&list->arr, sizeof(nmo_type_id_t), 4, registry->arena);
        if (init != NMO_OK) return init;
    }

    return nmo_arena_array_append(&list->arr, &child_id);
}

void nmo_type_reg_child_list_remove(
    nmo_type_registry_t *registry,
    nmo_type_id_t parent_id,
    nmo_type_id_t child_id)
{
    nmo_type_child_list_t *list = nmo_type_reg_get_child_list(registry, parent_id);
    if (!list || list->arr.count == 0) {
        return;
    }

    nmo_type_id_t *data = (nmo_type_id_t *)list->arr.data;
    for (size_t i = 0; i < list->arr.count; i++) {
        if (data[i] == child_id) {
            data[i] = data[list->arr.count - 1];
            list->arr.count--;
            return;
        }
    }
}

static bool child_list_contains(
    const nmo_type_child_list_t *list,
    nmo_type_id_t child_id)
{
    if (!list || list->arr.count == 0) {
        return false;
    }

    const nmo_type_id_t *data = (const nmo_type_id_t *)list->arr.data;
    for (size_t i = 0; i < list->arr.count; i++) {
        if (data[i] == child_id) {
            return true;
        }
    }
    return false;
}

nmo_status_t nmo_type_reg_child_list_append_unique(
    nmo_type_registry_t *registry,
    nmo_type_id_t parent_id,
    nmo_type_id_t child_id)
{
    nmo_type_child_list_t *parent_list = nmo_type_reg_get_child_list(registry, parent_id);
    if (!parent_list) {
        NMO_RETURN_OK();
    }
    if (child_list_contains(parent_list, child_id)) {
        NMO_RETURN_OK();
    }
    return child_list_append(registry, parent_list, child_id);
}

nmo_status_t nmo_type_reg_ensure_parent_child_link(
    nmo_type_registry_t *registry,
    nmo_type_descriptor_t *type)
{
    if (!registry || !type || !type->valid || nmo_guid_is_null(type->base_type)) {
        NMO_RETURN_OK();
    }

    nmo_type_id_t parent_id = type->base_type_id;
    if (parent_id == NMO_TYPE_ID_INVALID) {
        if (nmo_hash_table_get(registry->guid_map, &type->base_type, &parent_id) != NMO_OK) {
            NMO_RETURN_OK();
        }
        type->base_type_id = parent_id;
    }

    if (parent_id < 0 || (size_t)parent_id >= registry->types.count) {
        NMO_RETURN_OK();
    }

    return nmo_type_reg_child_list_append_unique(registry, parent_id, type->id);
}

void nmo_type_refresh_types_with_removed_base(
    nmo_type_registry_t *registry,
    nmo_guid_t removed_base_guid)
{
    if (!registry || nmo_guid_is_null(removed_base_guid)) {
        return;
    }

    for (size_t i = 0; i < registry->types.count; ++i) {
        nmo_type_descriptor_t **slot =
            (nmo_type_descriptor_t **)nmo_arena_array_get(&registry->types, i);
        nmo_type_descriptor_t *type = slot ? *slot : NULL;
        if (!type || !type->valid ||
            !nmo_guid_equals(type->base_type, removed_base_guid)) {
            continue;
        }

        if (type->base_type_id != NMO_TYPE_ID_INVALID) {
            nmo_type_reg_child_list_remove(registry, type->base_type_id, type->id);
            type->base_type_id = NMO_TYPE_ID_INVALID;
        }
        nmo_type_refresh_default_vtable_subtree(registry, type->id);
    }
}

static void free_child_list(nmo_type_registry_t *registry, nmo_type_id_t type_id) {
    (void)registry;
    nmo_type_child_list_t *list = nmo_type_reg_get_child_list(registry, type_id);
    if (!list) {
        return;
    }

    nmo_arena_array_clear(&list->arr);
}

/* The engine's record of a type, members and their names, as the registry
 * owns it. */
void nmo_type_reg_free_engine_desc(nmo_type_registry_t *registry, nmo_type_engine_desc_t *engine)
{
    nmo_type_engine_member_t *members = (nmo_type_engine_member_t *)engine->members;
    for (size_t i = 0; members && i < engine->member_count; i++) {
        nmo_free(&registry->type_allocator, (void *)members[i].name);
    }
    nmo_free(&registry->type_allocator, members);
    nmo_free(&registry->type_allocator, (void *)engine->functions);
    memset(engine, 0, sizeof(*engine));
}

nmo_status_t nmo_type_reg_copy_engine_desc(
    nmo_type_registry_t *registry,
    const nmo_type_engine_desc_t *source,
    nmo_type_engine_desc_t *out)
{
    *out = *source;
    out->members = NULL;
    out->member_count = 0;
    out->functions = NULL;
    out->function_count = 0;
    if (source->functions && source->function_count > 0) {
        nmo_type_engine_function_t *functions = (nmo_type_engine_function_t *)nmo_alloc(
            &registry->type_allocator, sizeof(*functions) * source->function_count,
            _Alignof(nmo_type_engine_function_t));
        if (!functions) {
            return NMO_ERR_NOMEM;
        }
        memcpy(functions, source->functions, sizeof(*functions) * source->function_count);
        out->functions = functions;
        out->function_count = source->function_count;
    }
    if (!source->members || source->member_count == 0) {
        return NMO_OK;
    }
    nmo_type_engine_member_t *members = (nmo_type_engine_member_t *)nmo_alloc(
        &registry->type_allocator,
        sizeof(*members) * source->member_count,
        _Alignof(nmo_type_engine_member_t));
    if (!members) {
        return NMO_ERR_NOMEM;
    }
    memset(members, 0, sizeof(*members) * source->member_count);
    out->members = members;
    for (size_t i = 0; i < source->member_count; i++) {
        members[i] = source->members[i];
        members[i].name = NULL;
        out->member_count = i + 1;
        if (source->members[i].name &&
            !(members[i].name = nmo_strdup(&registry->type_allocator, source->members[i].name))) {
            nmo_type_reg_free_engine_desc(registry, out);
            return NMO_ERR_NOMEM;
        }
    }
    return NMO_OK;
}

void nmo_type_reg_free_type_storage(
    nmo_type_registry_t *registry,
    nmo_type_descriptor_t *type,
    nmo_type_id_t type_id)
{
    if (!registry || !type) {
        return;
    }

    free_alias_list(registry, type_id);
    free_child_list(registry, type_id);

    if (type->name) {
        nmo_free(&registry->type_allocator, (void *)type->name);
        type->name = NULL;
    }

    const bool is_incomplete_struct_state =
        (type->category == NMO_TYPE_CATEGORY_STRUCT) &&
        (type->valid == false) &&
        (type->fields == NULL) &&
        (type->field_count == 0);

    if (type->description) {
        if (!is_incomplete_struct_state) {
            nmo_free(&registry->type_allocator, (void *)type->description);
        }
        type->description = NULL;
    }

    if (type->fields && type->field_count > 0) {
        nmo_type_field_t *fields = (nmo_type_field_t *)type->fields;
        for (size_t i = 0; i < type->field_count; i++) {
            if (fields[i].name) {
                nmo_free(&registry->type_allocator, (void *)fields[i].name);
                fields[i].name = NULL;
            }
            if (fields[i].description) {
                nmo_free(&registry->type_allocator, (void *)fields[i].description);
                fields[i].description = NULL;
            }
            if (fields[i].default_value) {
                nmo_free(&registry->type_allocator, (void *)fields[i].default_value);
                fields[i].default_value = NULL;
            }
        }
        nmo_free(&registry->type_allocator, (void *)fields);
        type->fields = NULL;
        type->field_count = 0;
    }

    nmo_type_reg_free_engine_desc(registry, &type->engine);

    if (type->ext) {
        if (type->ext->owned_vtable) {
            nmo_type_vtable_t *owned_vtable = type->ext->owned_vtable;
            if (type->vtable == (const nmo_type_vtable_t *)owned_vtable) {
                type->vtable = NULL;
            }
            nmo_free(&registry->type_allocator, owned_vtable);
            type->ext->owned_vtable = NULL;
        }
        if (type->ext->hierarchy) {
            nmo_free(&registry->type_allocator, (void *)type->ext->hierarchy);
            type->ext->hierarchy = NULL;
        }
        if (type->ext->state_offsets) {
            nmo_free(&registry->type_allocator, (void *)type->ext->state_offsets);
            type->ext->state_offsets = NULL;
        }
        type->ext->hierarchy_depth = 0;
        type->ext->total_state_size = 0;

        nmo_bit_array_dispose(&type->ext->compat_mask.bits);
        nmo_free(&registry->type_allocator, type->ext);
        type->ext = NULL;
    }

    nmo_free(&registry->type_allocator, type);
}

nmo_status_t nmo_type_reg_ensure_mutable(
    nmo_type_registry_t *registry,
    const char *action)
{
    if (registry && registry->active_callbacks != 0) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                         "Type registry is dispatching a callback; cannot %s", action);
    }
    if (registry && registry->finalized) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                         "Type registry is finalized; cannot %s", action);
    }
    return NMO_OK;
}

/* ============================================================================
 * Public API Implementation
 * ============================================================================ */

nmo_type_registry_t* nmo_type_registry_create(nmo_arena_t *arena) {
    return nmo_type_registry_create_ex(arena, nmo_allocator_default());
}

nmo_type_registry_t* nmo_type_registry_create_ex(nmo_arena_t *arena, nmo_allocator_t type_allocator) {
    if (!arena) return NULL;

    // Allocate registry struct
    nmo_type_registry_t *registry = nmo_arena_alloc(arena, 
        sizeof(nmo_type_registry_t), 
        _Alignof(nmo_type_registry_t));
    if (!registry) return NULL;

    // Initialize all fields to zero
    memset(registry, 0, sizeof(nmo_type_registry_t));
    
    registry->arena = arena;
    registry->type_allocator = nmo_allocator_debug_init(
        &registry->type_allocator_debug,
        type_allocator,
        "type_registry",
        "type_allocator");
    registry->derivation_masks_valid = false;
    registry->finalized = false;

    // Initialize type array
    if (nmo_arena_array_init(&registry->types,
                             sizeof(nmo_type_descriptor_t*),
                             32,
                             arena) != NMO_OK) {
        goto fail;
    }

    // Initialize alias list array (parallel to types)
    if (nmo_arena_array_init(&registry->alias_lists,
                             sizeof(nmo_type_alias_list_t),
                             32,
                             arena) != NMO_OK) {
        goto fail;
    }

    if (nmo_arena_array_init(&registry->child_lists,
                             sizeof(nmo_type_child_list_t),
                             32,
                             arena) != NMO_OK) {
        goto fail;
    }

    if (nmo_arena_array_init(&registry->free_slots,
                             sizeof(nmo_type_id_t),
                             32,
                             arena) != NMO_OK) {
        goto fail;
    }

    // Create GUID hash table
    registry->guid_map = nmo_hash_table_create(
        NULL, // Use default allocator
        sizeof(nmo_guid_t),
        sizeof(nmo_type_id_t),
        128,
        nmo_type_reg_guid_hash,
        nmo_type_reg_guid_compare
    );
    if (!registry->guid_map) goto fail;

    // Create name hash table
    registry->name_map = nmo_hash_table_create(
        NULL,
        sizeof(const char *),
        sizeof(nmo_type_id_t),
        128,
        string_hash_func,
        string_compare_func
    );
    if (!registry->name_map) goto fail;

    // Create class_id hash table (for Virtools object types)
    registry->class_id_map = nmo_hash_table_create(
        NULL,
        sizeof(uint32_t),
        sizeof(nmo_type_id_t),
        64,  // Most Virtools files have < 64 object types
        NULL,  // Use default uint32 hash
        NULL   // Use default uint32 compare
    );
    if (!registry->class_id_map) goto fail;

    // Create inherited class_id cache map
    registry->class_id_inherited_map = nmo_hash_table_create(
        NULL,
        sizeof(uint32_t),
        sizeof(nmo_type_id_t),
        64,
        NULL,
        NULL
    );
    if (!registry->class_id_inherited_map) goto fail;

    // Create plugin hash table
    registry->type_to_plugin = nmo_hash_table_create(
        NULL,
        sizeof(nmo_type_id_t),
        sizeof(nmo_guid_t),
        128,
        NULL, // Default hash for integers
        NULL  // Default compare for integers
    );
    if (!registry->type_to_plugin) goto fail;

    // Create metadata management structures
    registry->type_to_metadata = nmo_hash_table_create(
        NULL,
        sizeof(nmo_type_id_t),
        sizeof(size_t),  // metadata index
        64,
        NULL,  // Default hash for integers
        NULL   // Default compare for integers
    );
    if (!registry->type_to_metadata) goto fail;

    // Initialize metadata array (lazy init with 0 capacity)
    if (nmo_arena_array_init(&registry->metadata,
                             sizeof(nmo_specialized_metadata_t*),
                             0,
                             arena) != NMO_OK) {
        goto fail;
    }
    
    // Initialize saver managers array (lazy init with 0 capacity)
    if (nmo_arena_array_init(&registry->saver_managers,
                             sizeof(nmo_saver_manager_t*),
                             0,
                             arena) != NMO_OK) {
        goto fail;
    }

    return registry;

fail:
    nmo_type_registry_destroy(registry);
    return NULL;
}

void nmo_type_registry_destroy(nmo_type_registry_t *registry) {
    if (!registry) return;

    nmo_type_registry_release_all_metadata(registry);

    if (registry->types.data && registry->types.count > 0) {
        for (size_t i = 0; i < registry->types.count; i++) {
            nmo_type_descriptor_t *type = *(nmo_type_descriptor_t **)nmo_arena_array_get(&registry->types, i);
            if (type) {
                nmo_type_reg_free_type_storage(registry, type, (nmo_type_id_t)i);
                nmo_type_descriptor_t **slot_ptr =
                    (nmo_type_descriptor_t **)nmo_arena_array_get(&registry->types, i);
                *slot_ptr = NULL;
            }
        }
    }

    if (registry->guid_map) {
        nmo_hash_table_destroy(registry->guid_map);
    }
    if (registry->name_map) {
        nmo_hash_table_destroy(registry->name_map);
    }
    if (registry->class_id_map) {
        nmo_hash_table_destroy(registry->class_id_map);
    }
    if (registry->class_id_inherited_map) {
        nmo_hash_table_destroy(registry->class_id_inherited_map);
    }
    if (registry->type_to_plugin) {
        nmo_hash_table_destroy(registry->type_to_plugin);
    }
    if (registry->type_to_metadata) {
        nmo_hash_table_destroy(registry->type_to_metadata);
    }
    if (registry->manager_guid_map) {
        nmo_hash_table_destroy(registry->manager_guid_map);
    }
    if (registry->type_to_manager) {
        nmo_hash_table_destroy(registry->type_to_manager);
    }

    // Arena owns all memory, no need to free types/metadata/manager arrays
}

const nmo_type_descriptor_t* nmo_type_registry_find_by_guid(
    const nmo_type_registry_t *registry,
    nmo_guid_t guid) 
{
    if (!registry) return NULL;

    nmo_type_id_t type_id;
    if (nmo_hash_table_get(registry->guid_map, &guid, &type_id) != NMO_OK) {
        return NULL;
    }

    if (type_id < 0 || (size_t)type_id >= registry->types.count) return NULL;
    
    nmo_type_descriptor_t *type = *(nmo_type_descriptor_t **)nmo_arena_array_get((nmo_arena_array_t*)&registry->types, type_id);
    return (type && type->valid) ? type : NULL;
}

const nmo_type_descriptor_t* nmo_type_registry_find_by_name(
    const nmo_type_registry_t *registry,
    const char *name) 
{
    if (!registry || !name) return NULL;

    nmo_type_id_t type_id;
    if (nmo_hash_table_get(registry->name_map, &name, &type_id) == NMO_OK) {
        if (type_id < 0 || (size_t)type_id >= registry->types.count) return NULL;
        nmo_type_descriptor_t *type = *(nmo_type_descriptor_t **)nmo_arena_array_get(
            (nmo_arena_array_t*)&registry->types, type_id);
        return (type && type->valid) ? type : NULL;
    }

    return NULL;
}

const nmo_type_descriptor_t* nmo_type_registry_get_by_id(
    const nmo_type_registry_t *registry,
    nmo_type_id_t id) 
{
    if (!registry || id < 0 || (size_t)id >= registry->types.count) return NULL;
    
    nmo_type_descriptor_t *type = *(nmo_type_descriptor_t **)nmo_arena_array_get((nmo_arena_array_t*)&registry->types, id);
    return (type && type->valid) ? type : NULL;
}

void nmo_type_registry_listen_for_retirement(nmo_type_registry_t *registry,
                                              nmo_type_retirement_listener_t *listener)
{
    listener->next = registry->retirement_listeners;
    registry->retirement_listeners = listener;
}

void nmo_type_registry_stop_listening_for_retirement(nmo_type_registry_t *registry,
                                                       nmo_type_retirement_listener_t *listener)
{
    nmo_type_retirement_listener_t **entry = &registry->retirement_listeners;
    while (*entry != NULL && *entry != listener) entry = &(*entry)->next;
    if (*entry != NULL) *entry = listener->next;
    listener->next = NULL;
}

void nmo_type_registry_enter_callback(nmo_type_registry_t *registry)
{
    registry->active_callbacks++;
}

void nmo_type_registry_leave_callback(nmo_type_registry_t *registry)
{
    registry->active_callbacks--;
}

nmo_status_t nmo_type_registry_begin_update(nmo_type_registry_t *registry) {
    if (!registry) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid registry pointer");
    }

    if (registry->active_callbacks != 0) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                         "Cannot update types while dispatching a callback");
    }
    if (!registry->finalized) {
        NMO_RETURN_OK();
    }

    registry->finalized = false;
    registry->derivation_masks_valid = false;
    registry->class_id_inherited_version = 0u;

    NMO_RETURN_OK();
}

nmo_status_t nmo_type_registry_finalize(nmo_type_registry_t *registry) {
    if (!registry) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid registry pointer");
    }
    if (registry->active_callbacks != 0) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                         "Cannot finalize types while dispatching a callback");
    }

    nmo_type_registry_update_derivation_masks(registry);
    nmo_type_reg_ensure_class_id_inherited_cache(registry);
    registry->finalized = true;

    NMO_RETURN_OK();
}

/* ============================================================================
 * State Hierarchy Layout Computation
 * 
 * Computes inheritance hierarchy and state offsets for each type.
 * Called lazily after type registration when state layout is needed.
 * ============================================================================ */

/**
 * @brief Count inheritance depth (number of ancestors including self)
 */

nmo_status_t nmo_type_create_arena_metadata(
    nmo_arena_t *arena,
    nmo_type_id_t type_id,
    uint16_t metadata_type,
    nmo_specialized_metadata_t **out_metadata)
{
    nmo_specialized_metadata_t *metadata = (nmo_specialized_metadata_t *)
        nmo_arena_alloc(arena, sizeof(nmo_specialized_metadata_t),
                        alignof(nmo_specialized_metadata_t));
    if (!metadata) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                         "Failed to allocate specialized metadata");
    }

    metadata->type_id = type_id;
    metadata->metadata_type = metadata_type;
    metadata->ownership = NMO_OWNERSHIP_ARENA;
    *out_metadata = metadata;
    NMO_RETURN_OK();
}

nmo_guid_t nmo_type_resolve_registration_guid(
    nmo_guid_t guid,
    const char *type_name)
{
    return nmo_guid_is_null(guid) ? nmo_type_generate_guid(type_name) : guid;
}
