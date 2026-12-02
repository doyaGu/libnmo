/**
 * @file operation_registry_internal.h
 * @brief Internal helpers shared across operation registry translation units.
 */

#ifndef NMO_OPERATION_REGISTRY_INTERNAL_H
#define NMO_OPERATION_REGISTRY_INTERNAL_H

#include "type/nmo_operation_system.h"

typedef struct nmo_operation_cache_key {
    nmo_guid_t operation_guid;
    nmo_type_id_t p1_type_id;
    nmo_type_id_t p2_type_id;
    nmo_guid_t result_type_guid;
} nmo_operation_cache_key_t;

void nmo_operation_registry_ensure_lookup_cache(
    nmo_operation_registry_t *registry,
    const nmo_type_registry_t *type_registry);

#endif /* NMO_OPERATION_REGISTRY_INTERNAL_H */
