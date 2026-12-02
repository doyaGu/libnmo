#include "type_registry_internal.h"

#include <ctype.h>
#include <stddef.h>
#include <string.h>

static nmo_status_t validate_type_descriptor(
    const nmo_type_registry_t *registry,
    const nmo_type_descriptor_t *descriptor
) {
    (void)registry;
    if (!descriptor) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "NULL type descriptor");
    }

    if (nmo_guid_is_null(descriptor->guid)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Type GUID must not be null");
    }

    if (descriptor->name && descriptor->name[0] == '\0') {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Type name must not be empty");
    }

    if (!descriptor->valid) {
        const bool is_incomplete_struct =
            (descriptor->category == NMO_TYPE_CATEGORY_STRUCT) &&
            (descriptor->class_id == 0) &&
            (descriptor->fields == NULL) &&
            (descriptor->field_count == 0);
        if (is_incomplete_struct) {
            NMO_RETURN_OK();
        }
    }

    if (descriptor->size == 0) {
        const bool is_struct_like =
            (descriptor->category & (NMO_TYPE_CATEGORY_STRUCT |
                                     NMO_TYPE_CATEGORY_UNION |
                                     NMO_TYPE_CATEGORY_ENUM |
                                     NMO_TYPE_CATEGORY_FLAGS)) != 0u;
        const bool has_fields = (descriptor->fields != NULL) || (descriptor->field_count > 0);
        const bool allow_zero_size =
            nmo_guid_equals(descriptor->guid, CKPGUID_NONE) ||
            nmo_guid_equals(descriptor->guid, CKPGUID_VOIDBUF) ||
            (!is_struct_like && !has_fields && descriptor->class_id == 0);
        if (!allow_zero_size) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                             "Type size must be non-zero");
        }
    }

    if (descriptor->alignment != 0 && !NMO_IS_POWER_OF_TWO(descriptor->alignment)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Type alignment must be a power of two");
    }

    if (nmo_guid_equals(descriptor->guid, descriptor->base_type)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Type cannot inherit from itself");
    }

    if ((descriptor->category & (NMO_TYPE_CATEGORY_ENUM | NMO_TYPE_CATEGORY_FLAGS)) != 0u) {
        if (descriptor->field_count > 0 || descriptor->fields != NULL) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                             "Enum/flags types must not define fields");
        }
    }

    if ((descriptor->fields == NULL && descriptor->field_count > 0) ||
        (descriptor->fields != NULL && descriptor->field_count == 0)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Field pointer/count mismatch");
    }

    if (descriptor->fields && descriptor->field_count > 0) {
        const bool is_union =
            (descriptor->category & NMO_TYPE_CATEGORY_UNION) != 0u;

        for (size_t i = 0; i < descriptor->field_count; i++) {
            const nmo_type_field_t *field = &descriptor->fields[i];
            if (!field->name || field->name[0] == '\0') {
                NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                                 "Field name must not be empty");
            }
            if (nmo_guid_is_null(field->type_guid)) {
                NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                                 "Field type GUID must not be null");
            }
            if (field->size == 0) {
                NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                                 "Field size must be non-zero");
            }
            if ((uint64_t)field->offset + (uint64_t)field->size > (uint64_t)descriptor->size) {
                NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                                 "Field '%s' exceeds type size", field->name);
            }
            if (nmo_field_uses_pointer_array_storage(field) &&
                (field->count_field_name == NULL || field->count_field_name[0] == '\0')) {
                NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                                 "Pointer array field '%s' must declare count_field_name",
                                 field->name);
            }
            if ((field->flags & NMO_FIELD_REPEATED) != 0u &&
                field->count_field_name != NULL &&
                field->count_field_name[0] != '\0') {
                if (field->count_multiplier == 0u) {
                    NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                                     "Array field '%s' must declare a non-zero count_multiplier",
                                     field->name);
                }
                bool found_count_field = false;
                for (size_t j = 0; j < descriptor->field_count; j++) {
                    const nmo_type_field_t *candidate = &descriptor->fields[j];
                    if (candidate->name != NULL &&
                        strcmp(candidate->name, field->count_field_name) == 0) {
                        found_count_field = true;
                        break;
                    }
                }
                if (!found_count_field) {
                    NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                                     "Array field '%s' references missing count field '%s'",
                                     field->name,
                                     field->count_field_name);
                }
            }

            /* Check for duplicate field names */
            for (size_t j = 0; j < i; j++) {
                if (strcmp(field->name, descriptor->fields[j].name) == 0) {
                    NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                                     "Duplicate field name '%s'", field->name);
                }
            }

            /* Check for field overlap (skip for unions where overlap is expected) */
            if (!is_union) {
                uint64_t a_start = field->offset;
                uint64_t a_end = (uint64_t)field->offset + (uint64_t)field->size;
                for (size_t j = 0; j < i; j++) {
                    uint64_t b_start = descriptor->fields[j].offset;
                    uint64_t b_end = (uint64_t)descriptor->fields[j].offset +
                                     (uint64_t)descriptor->fields[j].size;
                    if (a_start < b_end && b_start < a_end) {
                        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                                         "Field '%s' overlaps with '%s'",
                                         field->name, descriptor->fields[j].name);
                    }
                }
            }
        }
    }

    if (descriptor->class_id != 0) {
        if (!descriptor->vtable ||
            !descriptor->vtable->serialize ||
            !descriptor->vtable->deserialize) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                             "Object types must provide serialize/deserialize vtable callbacks");
        }
    }

    NMO_RETURN_OK();
}

nmo_status_t nmo_type_registry_register(
    nmo_type_registry_t *registry,
    const nmo_type_descriptor_t *descriptor) 
{
    if (!registry || !descriptor) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                                "NULL registry or descriptor");
    }

    nmo_status_t mutable_res = nmo_type_reg_ensure_mutable(registry, "register type");
    if (mutable_res != NMO_OK) {
        return mutable_res;
    }

    nmo_status_t validate_res = validate_type_descriptor(registry, descriptor);
    if (validate_res != NMO_OK) {
        return validate_res;
    }

    // Check for GUID collision
    nmo_type_id_t existing_id;
    if (nmo_hash_table_get(registry->guid_map, &descriptor->guid, &existing_id) == NMO_OK) {
        char guid_str[32] = {0};
        (void)nmo_guid_format(descriptor->guid, guid_str, sizeof(guid_str));

        const nmo_type_descriptor_t *existing_type = nmo_type_registry_get_by_id(registry, existing_id);
        const char *existing_name = (existing_type && existing_type->name) ? existing_type->name : "<unnamed>";
        const char *new_name = descriptor->name ? descriptor->name : "<unnamed>";

        NMO_RETURN_ERROR(NMO_ERR_ALREADY_EXISTS, NMO_SEVERITY_ERROR,
                         "Type GUID already registered: %s (new='%s', existing='%s', existing_id=%d)",
                         guid_str,
                         new_name,
                         existing_name,
                         (int)existing_id);
    }

    // Find slot (reuse freed slots before expanding)
    size_t slot = 0;
    bool reused_slot = nmo_type_reg_pop_free_slot(registry, &slot);
    if (!reused_slot) {
        slot = registry->types.count;
    }

    // Allocate and copy descriptor
    nmo_type_descriptor_t *type = (nmo_type_descriptor_t *)nmo_alloc(
        &registry->type_allocator,
        sizeof(nmo_type_descriptor_t),
        _Alignof(nmo_type_descriptor_t));
    if (!type) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                "Failed to allocate type descriptor");
    }
    
    memcpy(type, descriptor, sizeof(nmo_type_descriptor_t));
    if (type->object_class_id == 0 && type->class_id != 0) {
        type->object_class_id = type->class_id;
    }

    const nmo_type_field_t *source_fields = type->fields;
    size_t source_field_count = type->field_count;
    type->fields = NULL;
    type->field_count = 0;
    type->engine.members = NULL;
    type->engine.member_count = 0;
    type->base_type_id = NMO_TYPE_ID_INVALID;
    type->ext = NULL;

    if (!type->ext) {
        type->ext = (nmo_type_descriptor_ext_t *)nmo_alloc(
            &registry->type_allocator,
            sizeof(nmo_type_descriptor_ext_t),
            _Alignof(nmo_type_descriptor_ext_t));
        if (!type->ext) {
            nmo_type_reg_free_type_storage(registry, type, NMO_TYPE_ID_INVALID);
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "Failed to allocate type extension");
        }
        memset(type->ext, 0, sizeof(*type->ext));
    }
    if (type->vtable) {
        type->ext->vtable_source = NMO_TYPE_VTABLE_SOURCE_EXPLICIT;
    }

    // Registry owns specialized metadata index; default to invalid until set.
    type->specialized_index = NMO_SPECIALIZED_INDEX_INVALID;

    // Deep copy name/description to registry-owned arena.
    if (type->name) {
        char *name_copy = nmo_strdup(&registry->type_allocator, type->name);
        if (!name_copy) {
            nmo_type_reg_free_type_storage(registry, type, NMO_TYPE_ID_INVALID);
            return NMO_ERR_NOMEM;
        }
        type->name = name_copy;
    }
    if (type->description) {
        const bool is_incomplete_struct_state =
            (type->category == NMO_TYPE_CATEGORY_STRUCT) &&
            (type->valid == false) &&
            (source_fields == NULL) &&
            (source_field_count == 0);

        if (!is_incomplete_struct_state) {
            char *desc_copy = nmo_strdup(&registry->type_allocator, type->description);
            if (!desc_copy) {
                nmo_type_reg_free_type_storage(registry, type, NMO_TYPE_ID_INVALID);
                return NMO_ERR_NOMEM;
            }
            type->description = desc_copy;
        }
    }

    // Deep copy field descriptors and their strings/defaults.
    if (source_fields && source_field_count > 0) {
        nmo_type_field_t *fields_copy = (nmo_type_field_t *)nmo_alloc(
            &registry->type_allocator,
            sizeof(nmo_type_field_t) * source_field_count,
            _Alignof(nmo_type_field_t));
        if (!fields_copy) {
            nmo_type_reg_free_type_storage(registry, type, NMO_TYPE_ID_INVALID);
            return NMO_ERR_NOMEM;
        }
        memcpy(fields_copy, source_fields, sizeof(nmo_type_field_t) * source_field_count);
        for (size_t i = 0; i < source_field_count; i++) {
            if (fields_copy[i].name) {
                char *field_name = nmo_strdup(&registry->type_allocator, fields_copy[i].name);
                if (!field_name) {
                    nmo_type_reg_free_type_storage(registry, type, NMO_TYPE_ID_INVALID);
                    return NMO_ERR_NOMEM;
                }
                fields_copy[i].name = field_name;
            }
            if (fields_copy[i].description) {
                char *field_desc = nmo_strdup(&registry->type_allocator, fields_copy[i].description);
                if (!field_desc) {
                    nmo_type_reg_free_type_storage(registry, type, NMO_TYPE_ID_INVALID);
                    return NMO_ERR_NOMEM;
                }
                fields_copy[i].description = field_desc;
            }
            if (fields_copy[i].default_value && fields_copy[i].size > 0) {
                void *default_copy = nmo_alloc(
                    &registry->type_allocator,
                    fields_copy[i].size,
                    NMO_MAX_ALIGN);
                if (!default_copy) {
                    nmo_type_reg_free_type_storage(registry, type, NMO_TYPE_ID_INVALID);
                    return NMO_ERR_NOMEM;
                }
                memcpy(default_copy, fields_copy[i].default_value, fields_copy[i].size);
                fields_copy[i].default_value = default_copy;
            }
        }
        type->fields = fields_copy;
        type->field_count = source_field_count;
    }

    nmo_status_t engine_res = nmo_type_reg_copy_engine_desc(registry, &descriptor->engine, &type->engine);
    if (engine_res != NMO_OK) {
        nmo_type_reg_free_type_storage(registry, type, NMO_TYPE_ID_INVALID);
        NMO_RETURN_ERROR(engine_res, NMO_SEVERITY_ERROR, "Failed to copy the engine's record");
    }

    // Assign ID and store descriptor
    nmo_type_id_t type_id = (nmo_type_id_t)slot;
    type->id = type_id;
    type->valid = true;
    type->saver_manager = NMO_MANAGER_INDEX_INVALID;
    
    if (slot < registry->types.count) {
        // Reuse slot
        nmo_type_descriptor_t **slot_ptr = (nmo_type_descriptor_t **)nmo_arena_array_get(&registry->types, slot);
        *slot_ptr = type;
        nmo_type_alias_list_t *alias_list = nmo_type_reg_get_alias_list(registry, (nmo_type_id_t)slot);
        if (alias_list) {
            nmo_arena_array_clear(&alias_list->arr);
            alias_list->alias_string_ownership = NMO_OWNERSHIP_HEAP;
        }
        nmo_type_child_list_t *child_list = nmo_type_reg_get_child_list(registry, (nmo_type_id_t)slot);
        if (child_list) {
            nmo_arena_array_clear(&child_list->arr);
        }
    } else {
        // Append new slot
        nmo_status_t res = nmo_arena_array_append(&registry->types, &type);
        if (res != NMO_OK) {
            nmo_type_reg_free_type_storage(registry, type, NMO_TYPE_ID_INVALID);
            return res;
        }
        nmo_type_alias_list_t alias_list = {0};
        alias_list.alias_string_ownership = NMO_OWNERSHIP_HEAP;
        res = nmo_arena_array_append(&registry->alias_lists, &alias_list);
        if (res != NMO_OK) {
            nmo_arena_array_pop(&registry->types, NULL);
            nmo_type_reg_free_type_storage(registry, type, NMO_TYPE_ID_INVALID);
            return res;
        }
        nmo_type_child_list_t child_list = {0};
        res = nmo_arena_array_append(&registry->child_lists, &child_list);
        if (res != NMO_OK) {
            nmo_arena_array_pop(&registry->alias_lists, NULL);
            nmo_arena_array_pop(&registry->types, NULL);
            nmo_type_reg_free_type_storage(registry, type, NMO_TYPE_ID_INVALID);
            return res;
        }
    }

    // Insert into hash tables
    nmo_status_t result = nmo_hash_table_insert(registry->guid_map, &type->guid, &type_id);
    if (result != NMO_OK) {
        nmo_type_descriptor_t **slot_ptr = (nmo_type_descriptor_t **)nmo_arena_array_get(&registry->types, slot);
        *slot_ptr = NULL;
        nmo_type_reg_push_free_slot(registry, type_id);
        nmo_type_reg_free_type_storage(registry, type, type_id);
        return result;
    }

    if (type->name) {
        result = nmo_hash_table_insert(registry->name_map, &type->name, &type_id);
        if (result != NMO_OK) {
            nmo_hash_table_remove(registry->guid_map, &type->guid);
            nmo_type_descriptor_t **slot_ptr =
                (nmo_type_descriptor_t **)nmo_arena_array_get(&registry->types, slot);
            *slot_ptr = NULL;
            nmo_type_reg_push_free_slot(registry, type_id);
            nmo_type_reg_free_type_storage(registry, type, type_id);
            return result;
        }
    }

    // Insert into class_id map if this is a Virtools object type
    if (type->class_id != 0) {
        result = nmo_hash_table_insert(registry->class_id_map, &type->class_id, &type_id);
        if (result != NMO_OK) {
            if (type->name) {
                nmo_hash_table_remove(registry->name_map, &type->name);
            }
            nmo_hash_table_remove(registry->guid_map, &type->guid);
            nmo_type_descriptor_t **slot_ptr =
                (nmo_type_descriptor_t **)nmo_arena_array_get(&registry->types, slot);
            *slot_ptr = NULL;
            nmo_type_reg_push_free_slot(registry, type_id);
            nmo_type_reg_free_type_storage(registry, type, type_id);
            return result;
        }
    }

    // Track plugin ownership if provided
    if (!nmo_guid_is_null(type->creator_plugin_guid)) {
        /* Store plugin GUID in map */
        result = nmo_hash_table_insert(registry->type_to_plugin,
                                       &type_id,
                                       &type->creator_plugin_guid);
        if (result != NMO_OK) {
            if (type->class_id != 0) {
                nmo_hash_table_remove(registry->class_id_map, &type->class_id);
            }
            if (type->name) {
                nmo_hash_table_remove(registry->name_map, &type->name);
            }
            nmo_hash_table_remove(registry->guid_map, &type->guid);
            nmo_type_descriptor_t **slot_ptr =
                (nmo_type_descriptor_t **)nmo_arena_array_get(&registry->types, slot);
            *slot_ptr = NULL;
            nmo_type_reg_push_free_slot(registry, type_id);
            nmo_type_reg_free_type_storage(registry, type, type_id);
            return result;
        }
        registry->plugin_count++;
    } else {
        registry->builtin_count++;
    }

    // Invalidate derivation masks (lazy update)
    registry->derivation_masks_valid = false;
    registry->registry_version++;
    registry->class_id_inherited_version = 0;

    if (!nmo_guid_is_null(type->base_type)) {
        nmo_status_t child_res = nmo_type_reg_ensure_parent_child_link(registry, type);
        if (child_res != NMO_OK) {
            nmo_type_registry_unregister(registry, type->guid);
            return child_res;
        }
    }

    nmo_status_t pending_child_res =
        nmo_type_link_pending_direct_children(registry, type);
    if (pending_child_res != NMO_OK) {
        nmo_type_registry_unregister(registry, type->guid);
        return pending_child_res;
    }

    nmo_type_refresh_default_vtable_subtree(registry, type_id);

    return NMO_OK;
}

nmo_status_t nmo_type_registry_unregister(
    nmo_type_registry_t *registry,
    nmo_guid_t guid) 
{
    if (!registry) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_status_t mutable_res = nmo_type_reg_ensure_mutable(registry, "unregister type");
    if (mutable_res != NMO_OK) {
        return mutable_res;
    }

    // Find type by GUID
    nmo_type_id_t type_id;
    if (nmo_hash_table_get(registry->guid_map, &guid, &type_id) != NMO_OK) {
        return NMO_ERR_NOT_FOUND;
    }

    nmo_type_descriptor_t *type = *(nmo_type_descriptor_t **)nmo_arena_array_get(&registry->types, type_id);
    if (!type) {
        return NMO_ERR_NOT_FOUND;
    }

    for (nmo_type_retirement_listener_t *listener = registry->retirement_listeners;
         listener != NULL; listener = listener->next) {
        listener->retiring(type, listener->user_data);
    }

    nmo_type_id_t parent_id = nmo_type_reg_get_parent_type_id(registry, type);
    nmo_type_registry_unregister_metadata(registry, type_id);

    // Remove from hash tables
    nmo_hash_table_remove(registry->guid_map, &guid);
    if (type->name) {
        nmo_hash_table_remove(registry->name_map, &type->name);
    }
    {
        nmo_type_alias_list_t *alias_list = nmo_type_reg_get_alias_list(registry, type_id);
        if (alias_list && alias_list->arr.count > 0) {
            for (size_t i = 0; i < alias_list->arr.count; i++) {
                const char *alias_key = *(const char **)nmo_arena_array_get(&alias_list->arr, i);
                if (alias_key) {
                    nmo_hash_table_remove(registry->name_map, &alias_key);
                }
            }
        }
    }
    if (type->class_id != 0 && registry->class_id_map) {
        nmo_hash_table_remove(registry->class_id_map, &type->class_id);
    }
    nmo_hash_table_remove(registry->type_to_plugin, &type_id);
    if (registry->type_to_manager) {
        nmo_hash_table_remove(registry->type_to_manager, &type_id);
    }

    if (parent_id != NMO_TYPE_ID_INVALID) {
        nmo_type_reg_child_list_remove(registry, parent_id, type_id);
    }

    /* Update stats */
    if (type->valid) {
        if (!nmo_guid_is_null(type->creator_plugin_guid)) {
            if (registry->plugin_count > 0) {
                registry->plugin_count--;
            }
        } else {
            if (registry->builtin_count > 0) {
                registry->builtin_count--;
            }
        }
    }

    /* Soft delete: mark invalid, keep slot for recycling */
    type->valid = false;
    type->specialized_index = NMO_SPECIALIZED_INDEX_INVALID;
    type->saver_manager = NMO_MANAGER_INDEX_INVALID;
    nmo_type_descriptor_t **slot_ptr = (nmo_type_descriptor_t **)nmo_arena_array_get(&registry->types, type_id);
    *slot_ptr = NULL;

    nmo_type_reg_push_free_slot(registry, type_id);

    nmo_type_reg_free_type_storage(registry, type, type_id);
    nmo_type_refresh_types_with_removed_base(registry, guid);

    /* Invalidate derivation masks */
    registry->derivation_masks_valid = false;
    registry->registry_version++;
    registry->class_id_inherited_version = 0;

    return NMO_OK;
}

/* Note: nmo_type_registry_unregister_plugin_types() is implemented in plugin_support.c
 * with full cascade deletion support (Phase 5.6)
 */

nmo_status_t nmo_type_registry_set_engine_desc(
    nmo_type_registry_t *registry,
    nmo_type_id_t type_id,
    const nmo_type_engine_desc_t *engine)
{
    if (!registry || !engine) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments");
    }

    nmo_status_t mutable_res = nmo_type_reg_ensure_mutable(registry, "set engine record");
    if (mutable_res != NMO_OK) {
        return mutable_res;
    }

    if (type_id < 0 || (size_t)type_id >= registry->types.count) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid type ID");
    }

    nmo_type_descriptor_t *type = *(nmo_type_descriptor_t **)nmo_arena_array_get(&registry->types, (size_t)type_id);
    if (!type || !type->valid) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR, "Type not found or invalid");
    }

    nmo_type_engine_desc_t copy;
    nmo_status_t res = nmo_type_reg_copy_engine_desc(registry, engine, &copy);
    if (res != NMO_OK) {
        NMO_RETURN_ERROR(res, NMO_SEVERITY_ERROR, "Failed to copy the engine's record");
    }
    nmo_type_reg_free_engine_desc(registry, &type->engine);
    type->engine = copy;
    NMO_RETURN_OK();
}

nmo_status_t nmo_type_registry_add_name_alias(
    nmo_type_registry_t *registry,
    nmo_type_id_t type_id,
    const char *alias)
{
    if (!registry || !alias || !registry->name_map) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments");
    }

    nmo_status_t mutable_res = nmo_type_reg_ensure_mutable(registry, "add name alias");
    if (mutable_res != NMO_OK) {
        return mutable_res;
    }

    if (type_id < 0 || (size_t)type_id >= registry->types.count) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid type ID");
    }

    if (alias[0] == '\0') {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Empty alias");
    }

    nmo_type_descriptor_t *type = *(nmo_type_descriptor_t **)nmo_arena_array_get(&registry->types, (size_t)type_id);
    if (!type || !type->valid) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR, "Type not found or invalid");
    }

    /* If alias is already mapped to a different valid type, reject. */
    nmo_type_id_t existing_id = NMO_TYPE_ID_INVALID;
    const char *alias_key = alias;
    if (nmo_hash_table_get(registry->name_map, &alias_key, &existing_id) == NMO_OK) {
        const nmo_type_descriptor_t *existing_type = nmo_type_registry_get_by_id(registry, existing_id);
        if (existing_type && existing_type->valid) {
            if (existing_id == type_id) {
                NMO_RETURN_OK();
            }
            NMO_RETURN_ERROR(NMO_ERR_ALREADY_EXISTS, NMO_SEVERITY_ERROR,
                             "Alias already mapped to another type");
        }
        nmo_hash_table_remove(registry->name_map, &alias_key);
    }

    char *alias_copy = nmo_strdup(&registry->type_allocator, alias);
    if (!alias_copy) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR, "Out of memory");
    }

    /* name_map key is (const char*), so we store pointer to the copied string. */
    nmo_status_t res = nmo_hash_table_insert(registry->name_map, &alias_copy, &type_id);
    if (res != NMO_OK) {
        nmo_free(&registry->type_allocator, alias_copy);
        return res;
    }

    nmo_type_alias_list_t *alias_list = nmo_type_reg_get_alias_list(registry, type_id);
    if (!alias_list) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                         "Alias list storage missing for type");
    }

    res = nmo_type_reg_alias_list_append(registry, alias_list, alias_copy);
    if (res != NMO_OK) {
        alias_key = alias_copy;
        nmo_hash_table_remove(registry->name_map, &alias_key);
        nmo_free(&registry->type_allocator, alias_copy);
        return res;
    }

    return res;
}
