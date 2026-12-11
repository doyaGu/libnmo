/**
 * @file nmo_behaviormanager_schemas.h
 * @brief CKBehaviorManager schema definitions
 *
 * CKBehaviorManager persists the per-frame behavior execution iteration budget
 * (max_iterations, Virtools default 8000) under NMO_MANAGER_GUID_BEHAVIOR.
 */

#ifndef NMO_CKBEHAVIORMANAGER_SCHEMAS_H
#define NMO_CKBEHAVIORMANAGER_SCHEMAS_H

#include "nmo_types.h"
#include "object/nmo_object_type_common.h"

#define NMO_BEHAVIORMANAGER_SCHEMAS_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_BEHAVIORMANAGER_SCHEMAS_API_TIER NMO_API_TIER_PUBLIC_PROTOCOL

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nmo_chunk nmo_chunk_t;
typedef struct nmo_type_descriptor nmo_type_descriptor_t;

/**
 * @brief CKBehaviorManager state structure.
 */
typedef struct nmo_behaviormanager_state {
    int32_t max_iterations; /**< Maximum iterations per frame (Virtools default 8000). */
} nmo_behaviormanager_state_t;

NMO_API nmo_status_t nmo_behaviormanager_deserialize(
    void *instance,
    nmo_chunk_t *chunk,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_API nmo_status_t nmo_behaviormanager_serialize(
    const void *instance,
    nmo_chunk_t *out_chunk,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_API nmo_status_t nmo_behaviormanager_prepare_dependencies(
    void *instance,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_API nmo_status_t nmo_behaviormanager_remap_dependencies(
    void *instance,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_DECLARE_OBJECT_SCHEMA(
    nmo_behaviormanager_vtable, nmo_register_behaviormanager_type)

#ifdef __cplusplus
}
#endif

#endif /* NMO_CKBEHAVIORMANAGER_SCHEMAS_H */
