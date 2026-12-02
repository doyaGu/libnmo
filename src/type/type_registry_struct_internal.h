/**
 * @file type_registry_struct_internal.h
 * @brief Internal helpers shared across struct type registration modules.
 */

#ifndef NMO_TYPE_REGISTRY_STRUCT_INTERNAL_H
#define NMO_TYPE_REGISTRY_STRUCT_INTERNAL_H

#include "type/nmo_dynamic_types.h"
#include "type/nmo_type_system.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct nmo_type_struct_parsed_field_type {
    nmo_guid_t type_guid;
    uint32_t array_count;
    nmo_guid_t pointee_guid;
    uint32_t pointer_depth;
} nmo_type_struct_parsed_field_type_t;

const nmo_type_descriptor_t *nmo_type_struct_resolve_field_type(
    const nmo_type_registry_t *type_registry,
    nmo_guid_t *io_guid);

bool nmo_type_struct_field_is_scalar_ref_record(
    const nmo_struct_field_def_t *field_def,
    const nmo_type_struct_parsed_field_type_t *parsed_type,
    uint32_t storage_size);

void nmo_type_struct_parse_field_type_if_available(
    const nmo_type_registry_t *type_registry,
    const nmo_struct_field_def_t *field_def,
    nmo_type_struct_parsed_field_type_t *out);

uint32_t nmo_type_struct_field_storage_size(
    const nmo_type_descriptor_t *field_type,
    uint32_t array_count);

uint32_t nmo_type_struct_field_element_size(
    const nmo_type_registry_t *type_registry,
    const nmo_struct_field_def_t *field_def,
    const nmo_type_struct_parsed_field_type_t *parsed_type,
    const nmo_type_descriptor_t *field_type);

nmo_status_t nmo_type_struct_validate_field_consistency(
    const nmo_struct_descriptor_t *struct_fields,
    const nmo_type_field_t *type_fields,
    size_t field_count,
    uint32_t total_size,
    bool is_union);

#endif /* NMO_TYPE_REGISTRY_STRUCT_INTERNAL_H */
