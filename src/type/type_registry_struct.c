/**
 * @file type_registry_struct.c
 * @brief Struct type registration with automatic layout calculation (Phase 6.2 Task 6.2.4)
 * 
 * Implements dynamic registration of struct types with:
 * - Field definitions with names and types
 * - Automatic offset and size calculation
 * - Alignment handling (natural or custom)
 * - Packed struct support
 * - Nested struct support
 * 
 * Reference: CKParameterManager::RegisterNewStructure
 */

#include "type/nmo_dynamic_types.h"
#include "type/nmo_type_system.h"
#include "type/nmo_type_guids.h"
#include "type_value_internal.h"
#include "type_registry_internal.h"
#include "type_registry_struct_internal.h"
#include "core/nmo_arena.h"
#include "core/nmo_allocator.h"
#include "core/nmo_debug.h"
#include "core/nmo_error.h"
#include "core/nmo_hash_table.h"
#include "core/nmo_guid.h"
#include "core/nmo_utils.h"
#include <string.h>
#include <stdio.h>
#include <stdalign.h>
#include <stddef.h>


NMO_DEFINE_ZERO_MEMCPY_TYPE_VTABLE(
    nmo_type_vtable_reflected_struct,
    NULL, NULL,
    nmo_reflected_struct_vt_to_string,
    nmo_reflected_struct_vt_from_string)

NMO_DEFINE_ZERO_MEMCPY_TYPE_VTABLE(
    nmo_type_vtable_object_ref,
    NULL, NULL,
    nmo_object_ref_vt_to_string,
    nmo_object_ref_vt_from_string)

/* ============================================================================
 * Helper Functions
 * ============================================================================ */

const nmo_type_descriptor_t* nmo_type_struct_resolve_field_type(
    const nmo_type_registry_t *type_registry,
    nmo_guid_t *io_guid
) {
    if (!type_registry || !io_guid) {
        return NULL;
    }

    return nmo_type_registry_find_by_guid(type_registry, *io_guid);
}

bool nmo_type_struct_field_is_scalar_ref_record(
    const nmo_struct_field_def_t *field_def,
    const nmo_type_struct_parsed_field_type_t *parsed_type,
    uint32_t storage_size)
{
    return field_def != NULL && parsed_type != NULL &&
           (field_def->flags & NMO_FIELD_REF_RECORD) != 0u &&
           nmo_guid_equals(parsed_type->type_guid, CKPGUID_ID) &&
           storage_size == sizeof(nmo_ref_t);
}

void nmo_type_struct_parse_field_type_if_available(
    const nmo_type_registry_t *type_registry,
    const nmo_struct_field_def_t *field_def,
    nmo_type_struct_parsed_field_type_t *out)
{
    out->type_guid = field_def->type_guid;
    out->array_count = 0;
    out->pointee_guid = NMO_NULL_GUID;
    out->pointer_depth = 0;

    if (!field_def->type_name) {
        return;
    }

    nmo_type_parse_result_t parse_result;
    nmo_status_t parse_res = nmo_type_registry_parse_type_name(
        type_registry, field_def->type_name, &parse_result);
    if (parse_res != NMO_OK) {
        return;
    }

    out->type_guid = parse_result.base_type_guid;
    out->array_count = parse_result.array_count;
    if (parse_result.is_pointer) {
        out->pointee_guid = parse_result.base_type_guid;
        out->pointer_depth = parse_result.pointer_depth;
        out->type_guid = CKPGUID_POINTER;
    }
}

uint32_t nmo_type_struct_field_storage_size(
    const nmo_type_descriptor_t *field_type,
    uint32_t array_count)
{
    return array_count > 0 ? field_type->size * array_count : field_type->size;
}

uint32_t nmo_type_struct_field_element_size(
    const nmo_type_registry_t *type_registry,
    const nmo_struct_field_def_t *field_def,
    const nmo_type_struct_parsed_field_type_t *parsed_type,
    const nmo_type_descriptor_t *field_type)
{
    if (field_def->element_size != 0) {
        return field_def->element_size;
    }
    if (parsed_type->array_count > 0) {
        return field_type->size;
    }
    if (parsed_type->pointer_depth > 0) {
        const nmo_type_descriptor_t *pointee_type =
            nmo_type_registry_find_by_guid(
                type_registry, parsed_type->pointee_guid);
        return pointee_type ? pointee_type->size : 0;
    }
    return 0;
}

nmo_status_t nmo_type_struct_validate_field_consistency(
    const nmo_struct_descriptor_t *struct_fields,
    const nmo_type_field_t *type_fields,
    size_t field_count,
    uint32_t total_size,
    bool is_union
) {
    if (!struct_fields || !type_fields || field_count == 0) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Field descriptors must not be empty");
    }

    for (size_t i = 0; i < field_count; i++) {
        const nmo_struct_descriptor_t *s = &struct_fields[i];
        const nmo_type_field_t *t = &type_fields[i];

        if (!s->name || !t->name || strcmp(s->name, t->name) != 0) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                             "Field name mismatch at index %zu", i);
        }
        if (!nmo_guid_equals(s->type_guid, t->type_guid)) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                             "Field type mismatch for '%s'", s->name);
        }
        if (s->offset != t->offset) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                             "Field offset mismatch for '%s'", s->name);
        }
        if (s->size != t->size) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                             "Field size mismatch for '%s'", s->name);
        }
        if ((uint64_t)t->offset + (uint64_t)t->size > (uint64_t)total_size) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                             "Field '%s' exceeds type size", s->name);
        }
        if (is_union && t->offset != 0) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                             "Union field '%s' must have offset 0", s->name);
        }
        if (s->array_count > 0) {
            if ((t->flags & NMO_FIELD_REPEATED) == 0u) {
                NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                                 "Array field '%s' missing repeated flag", s->name);
            }
        } else if ((t->flags & NMO_FIELD_REPEATED) != 0u) {
            if (nmo_guid_equals(s->type_guid, CKPGUID_POINTER)) {
                continue;
            }
            NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                             "Non-array field '%s' marked as repeated", s->name);
        }
    }

    NMO_RETURN_OK();
}

/* ============================================================================
 * Layout Calculation
 * ============================================================================ */

uint32_t nmo_type_get_alignment(
    const nmo_type_registry_t *type_registry,
    nmo_guid_t type_guid
) {
    if (!type_registry) return 1;

    const nmo_type_descriptor_t *type_desc = nmo_type_registry_find_by_guid(type_registry, type_guid);
    if (!type_desc) return 1;
    
    return type_desc->alignment;
}

uint32_t nmo_type_get_size(
    const nmo_type_registry_t *type_registry,
    nmo_guid_t type_guid
) {
    if (!type_registry) return 0;

    const nmo_type_descriptor_t *type_desc = nmo_type_registry_find_by_guid(type_registry, type_guid);
    if (!type_desc) return 0;
    
    return type_desc->size;
}

nmo_status_t nmo_type_calculate_layout(
    const nmo_type_registry_t *type_registry,
    nmo_struct_field_def_t *fields,
    size_t field_count,
    uint32_t desired_alignment,
    bool packed,
    uint32_t *out_total_size,
    uint32_t *out_alignment
) {
    if (!type_registry || !fields || field_count == 0) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                                "Invalid parameters for layout calculation");
    }

    if (desired_alignment > 0 && !NMO_IS_POWER_OF_TWO(desired_alignment)) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                                "Struct alignment must be a power of two");
    }
    
    uint32_t offset = 0;
    uint32_t max_align = 1;
    
    /* Calculate offset and alignment for each field */
    for (size_t i = 0; i < field_count; i++) {
        nmo_struct_field_def_t *field = &fields[i];
        
        /* Resolve field type GUID and parse array syntax */
        nmo_guid_t field_type_guid;
        uint32_t array_count = 0;
        
        if (field->type_name) {
            /* Parse type name to get GUID and array info (supports pointers/arrays). */
            nmo_type_parse_result_t parse_result;
            nmo_status_t result = nmo_type_registry_parse_type_name(
                type_registry, field->type_name, &parse_result);
            if (result != NMO_OK) {
                return result;
            }
            field_type_guid = parse_result.base_type_guid;
            array_count = parse_result.array_count;

            if (parse_result.is_pointer) {
                field_type_guid = CKPGUID_POINTER;
            }
        } else if (!nmo_guid_is_null(field->type_guid)) {
            field_type_guid = field->type_guid;
            /* Array count would need to be specified separately if using GUID */
        } else {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                                    "Field '%s' has no type specified",
                                    field->name ? field->name : "(unnamed)");
        }
        
        /* Get field type info */
        const nmo_type_descriptor_t *field_type = nmo_type_struct_resolve_field_type(type_registry, &field_type_guid);
        if (!field_type) {
            NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                                    "Field type not found for field '%s'",
                                    field->name ? field->name : "(unnamed)");
        }
        
        /* Support nested structs - they're just regular types with struct category */
        if (field_type->category == NMO_TYPE_CATEGORY_STRUCT && !field_type->valid) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                                    "Cannot use incomplete struct type '%s' as field",
                                    field_type->name);
        }
        
        /* Calculate field size (including arrays) */
        uint32_t field_size = nmo_type_struct_field_storage_size(field_type, array_count);
        
        uint32_t field_align = packed ? 1 : field_type->alignment;
        
        /* Update maximum alignment */
        max_align = NMO_MAX(max_align, field_align);
        
        /* Align offset to field alignment */
        offset = (uint32_t)nmo_align((size_t)(offset), (size_t)(field_align));
        
        /* Store field info for later use in registration */
        field->type_guid = field_type_guid;
        
        /* Advance offset by total field size */
        offset += field_size;
    }
    
    /* Apply desired alignment if specified */
    if (desired_alignment > 0) {
        max_align = desired_alignment;
    }
    
    /* Align total size to struct alignment */
    uint32_t total_size = (uint32_t)nmo_align((size_t)(offset), (size_t)(max_align));
    
    if (out_total_size) {
        *out_total_size = total_size;
    }
    if (out_alignment) {
        *out_alignment = max_align;
    }
    
    NMO_RETURN_OK();
}

/* ============================================================================
 * Struct Type Registration
 * ============================================================================ */

nmo_status_t nmo_type_registry_register_struct(
    nmo_type_registry_t *type_registry,
    const nmo_struct_type_def_t *struct_def,
    nmo_guid_t *out_guid
) {
    if (!type_registry || !struct_def) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                                "NULL type_registry or struct_def");
    }

    if (type_registry->finalized) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                         "Type registry is finalized; cannot register struct types");
    }

    if (!struct_def->name || struct_def->name[0] == '\0') {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                                "Struct type name cannot be empty");
    }
    
    if (!struct_def->fields || struct_def->field_count == 0) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                                "Struct must have at least one field");
    }
    
    nmo_guid_t type_guid = nmo_type_resolve_registration_guid(struct_def->guid, struct_def->name);

    /* Resolve optional base struct type */
    const nmo_type_descriptor_t *base_type = NULL;
    if (!nmo_guid_is_null(struct_def->base_type_guid)) {
        base_type = nmo_type_registry_find_by_guid(type_registry, struct_def->base_type_guid);
        if (!base_type) {
            NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                                    "Base struct type not found");
        }
        if (base_type->category != NMO_TYPE_CATEGORY_STRUCT) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                                    "Base type must be a struct");
        }
        if (nmo_guid_equals(base_type->guid, type_guid)) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                                    "Struct cannot inherit from itself");
        }
    }
    
    /* Check if type already exists */
    const nmo_type_descriptor_t *existing = nmo_type_registry_find_by_guid(type_registry, type_guid);
    if (existing) {
        NMO_RETURN_ERROR(NMO_ERR_ALREADY_EXISTS, NMO_SEVERITY_ERROR,
                                "Struct type '%s' already registered",
                                struct_def->name);
    }
    
    nmo_arena_t *arena = type_registry->arena;
    
    /* Allocate field definitions array (mutable copy for layout calculation) */
    nmo_struct_field_def_t *fields = (nmo_struct_field_def_t*)
        nmo_arena_alloc(arena, sizeof(nmo_struct_field_def_t) * struct_def->field_count,
                        alignof(nmo_struct_field_def_t));
    if (!fields) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                "Failed to allocate fields array");
    }
    
    /* Copy fields */
    memcpy(fields, struct_def->fields, sizeof(nmo_struct_field_def_t) * struct_def->field_count);
    
    /* Calculate layout */
    uint32_t total_size, struct_alignment;
    nmo_status_t result = nmo_type_calculate_layout(
        type_registry, fields, struct_def->field_count,
        struct_def->alignment, struct_def->packed,
        &total_size, &struct_alignment);
    if (result != NMO_OK) {
        return result;
    }
    
    /* Allocate struct descriptors array for specialized metadata */
    nmo_struct_descriptor_t *struct_fields = (nmo_struct_descriptor_t*)
        nmo_arena_alloc(arena, sizeof(nmo_struct_descriptor_t) * struct_def->field_count,
                        alignof(nmo_struct_descriptor_t));
    if (!struct_fields) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                "Failed to allocate struct descriptors");
    }

    /* Allocate field descriptors for generic reflection (includes defaults). */
    nmo_type_field_t *type_fields = (nmo_type_field_t*)
        nmo_arena_alloc(arena, sizeof(nmo_type_field_t) * struct_def->field_count,
                        alignof(nmo_type_field_t));
    if (!type_fields) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                "Failed to allocate type field descriptors");
    }
    
    /* Build struct descriptors with calculated offsets */
    uint32_t offset = 0;
    for (size_t i = 0; i < struct_def->field_count; i++) {
        const nmo_struct_field_def_t *field_def = &fields[i];
        nmo_struct_descriptor_t *field_desc = &struct_fields[i];
        
        /* Copy field name */
        field_desc->name = nmo_arena_strdup(arena, field_def->name);
        if (!field_desc->name) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                    "Failed to copy field name");
        }
        
        nmo_type_struct_parsed_field_type_t parsed_type;
        nmo_type_struct_parse_field_type_if_available(type_registry, field_def, &parsed_type);
        
        /* Get field type info */
        nmo_guid_t field_type_guid = parsed_type.type_guid;
        const nmo_type_descriptor_t *field_type = nmo_type_struct_resolve_field_type(type_registry, &field_type_guid);
        if (!field_type) {
            NMO_RETURN_ERROR(NMO_ERR_NOT_FOUND, NMO_SEVERITY_ERROR,
                                    "Field type not found");
        }
        
        /* Calculate field size (including arrays) */
        uint32_t total_field_size =
            nmo_type_struct_field_storage_size(field_type, parsed_type.array_count);
        const bool scalar_ref_record = nmo_type_struct_field_is_scalar_ref_record(
            field_def, &parsed_type, total_field_size);
        
        uint32_t field_align = struct_def->packed ? 1 : field_type->alignment;
        offset = (uint32_t)nmo_align((size_t)(offset), (size_t)(field_align));
        
        field_desc->type_guid = field_type_guid;
        field_desc->offset = offset;
        field_desc->size = total_field_size;
        field_desc->array_count = scalar_ref_record
            ? 0u : parsed_type.array_count;
        field_desc->flags = field_def->flags;
        field_desc->description = field_def->description ?
            nmo_arena_strdup(arena, field_def->description) : NULL;
        field_desc->pointee_guid = parsed_type.pointee_guid;
        field_desc->pointer_depth = parsed_type.pointer_depth;

        /* Populate generic field descriptor */
        memset(&type_fields[i], 0, sizeof(type_fields[i]));
        type_fields[i].name = field_desc->name;
        type_fields[i].description = field_desc->description;
        type_fields[i].type_guid = field_type_guid;
        type_fields[i].offset = offset;
        type_fields[i].size = total_field_size;
        type_fields[i].flags = field_def->flags;
        if (parsed_type.array_count > 0 && !scalar_ref_record) {
            type_fields[i].flags |= NMO_FIELD_REPEATED;
        }
        type_fields[i].added_version = 0;
        type_fields[i].removed_version = 0;
        type_fields[i].semantic = NMO_SEMANTIC_NONE;
        type_fields[i].units = NMO_UNITS_NONE;
        type_fields[i].default_value = field_def->default_value;
        type_fields[i].count_field_name = field_def->count_field_name;
        type_fields[i].count_multiplier = field_def->count_multiplier;
        type_fields[i].element_size = scalar_ref_record ? 0u :
            nmo_type_struct_field_element_size(
                type_registry, field_def, &parsed_type, field_type);

        offset += total_field_size;
    }

    nmo_status_t consistency_res = nmo_type_struct_validate_field_consistency(
        struct_fields,
        type_fields,
        struct_def->field_count,
        total_size,
        false);
    if (consistency_res != NMO_OK) {
        return consistency_res;
    }
    
    nmo_specialized_metadata_t *spec_meta = NULL;
    NMO_RETURN_IF_ERROR(nmo_type_create_arena_metadata(
        arena, NMO_TYPE_ID_INVALID, NMO_METADATA_TYPE_STRUCT, &spec_meta));
    spec_meta->struct_meta.fields = struct_fields;
    spec_meta->struct_meta.field_count = struct_def->field_count;
    
    /* Allocate type descriptor */
    nmo_type_descriptor_t *type_desc = (nmo_type_descriptor_t*)
        nmo_arena_alloc(arena, sizeof(nmo_type_descriptor_t), alignof(nmo_type_descriptor_t));
    if (!type_desc) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                "Failed to allocate struct type descriptor");
    }
    
    /* Initialize all fields to zero */
    memset(type_desc, 0, sizeof(nmo_type_descriptor_t));
    
    /* Copy struct type name */
    const char *type_name = nmo_arena_strdup(arena, struct_def->name);
    if (!type_name) {
        NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                                "Failed to copy struct type name");
    }
    
    /* Initialize type descriptor */
    type_desc->guid = type_guid;
    type_desc->name = type_name;
    type_desc->base_type = base_type ? base_type->guid : NMO_GUID_NULL;
    type_desc->size = total_size;
    type_desc->alignment = struct_alignment;
    type_desc->category = NMO_TYPE_CATEGORY_STRUCT;
    type_desc->flags = NMO_TYPE_FLAG_SERIALIZABLE | NMO_TYPE_FLAG_COPYABLE;
    if (struct_def->packed) {
        /* Packed structs are POD if all fields are POD */
        type_desc->flags |= NMO_TYPE_FLAG_POD;
    }
    type_desc->fields = type_fields;
    type_desc->field_count = struct_def->field_count;
    type_desc->vtable = NULL;
    type_desc->description = struct_def->description ? 
        nmo_arena_strdup(arena, struct_def->description) : NULL;
    type_desc->valid = true;
    
    /* Register type in registry */
    result = nmo_type_registry_register(type_registry, type_desc);
    if (result != NMO_OK) {
        return result;
    }

    /* Fetch registered descriptor to get assigned ID */
    nmo_type_descriptor_t *registered =
        (nmo_type_descriptor_t *)nmo_type_registry_find_by_guid(type_registry, type_guid);
    if (!registered) {
        NMO_RETURN_ERROR(NMO_ERR_INTERNAL, NMO_SEVERITY_ERROR,
                                "Failed to find registered struct type");
    }

    /* Update type_id in metadata */
    spec_meta->type_id = registered->id;

    result = nmo_type_registry_register_metadata(type_registry, spec_meta);
    if (result != NMO_OK) {
        (void)nmo_type_registry_unregister(type_registry, type_guid);
        return result;
    }
    
    /* Return GUID */
    if (out_guid) {
        *out_guid = type_guid;
    }
    
    NMO_RETURN_OK();
}

