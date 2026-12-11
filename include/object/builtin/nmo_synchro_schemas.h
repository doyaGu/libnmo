/**
 * @file nmo_synchro_schemas.h
 * @brief CKSynchroObject/CKStateObject/CKCriticalSectionObject schemas
 */

#ifndef NMO_CKSYNCHRO_SCHEMAS_H
#define NMO_CKSYNCHRO_SCHEMAS_H

#include "object/builtin/nmo_object_schemas.h"
#include "object/nmo_ref.h"
#include "object/nmo_object_type_common.h"
#include "core/nmo_array.h"
#include "nmo_types.h"

#define NMO_SYNCHRO_SCHEMAS_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_SYNCHRO_SCHEMAS_API_TIER NMO_API_TIER_PUBLIC_PROTOCOL

#ifdef __cplusplus
extern "C" {
#endif

/* Forward declarations */
typedef struct nmo_arena nmo_arena_t;
typedef struct nmo_chunk nmo_chunk_t;

typedef struct nmo_type_descriptor nmo_type_descriptor_t;

/**
 * @brief CKSynchroObject state
 */
typedef struct nmo_synchro_state {
    nmo_object_state_t base;
    int32_t max_waiters;
    nmo_array_t arrived_ids;  /**< Arrived references (nmo_ref_t) */
    nmo_array_t passed_ids;   /**< Passed references (nmo_ref_t) */
} nmo_synchro_state_t;

/**
 * @brief CKStateObject state
 */
typedef struct nmo_state_state {
    nmo_object_state_t base;
    int32_t event_flag;
} nmo_state_state_t;

/**
 * @brief CKCriticalSectionObject state
 */
typedef struct nmo_criticalsection_state {
    nmo_object_state_t base;
    nmo_ref_t object_in_section;
} nmo_criticalsection_state_t;

NMO_API nmo_status_t nmo_synchro_deserialize(
    void *instance,
    nmo_chunk_t *chunk,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_API nmo_status_t nmo_synchro_serialize(
    const void *instance,
    nmo_chunk_t *out_chunk,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_API nmo_status_t nmo_synchro_prepare_dependencies(
    void *instance,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_API nmo_status_t nmo_synchro_remap_dependencies(
    void *instance,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_API nmo_status_t nmo_state_deserialize(
    void *instance,
    nmo_chunk_t *chunk,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_API nmo_status_t nmo_state_serialize(
    const void *instance,
    nmo_chunk_t *out_chunk,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_API nmo_status_t nmo_state_prepare_dependencies(
    void *instance,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_API nmo_status_t nmo_state_remap_dependencies(
    void *instance,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_API nmo_status_t nmo_criticalsection_deserialize(
    void *instance,
    nmo_chunk_t *chunk,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_API nmo_status_t nmo_criticalsection_serialize(
    const void *instance,
    nmo_chunk_t *out_chunk,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_API nmo_status_t nmo_criticalsection_prepare_dependencies(
    void *instance,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_API nmo_status_t nmo_criticalsection_remap_dependencies(
    void *instance,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_DECLARE_OBJECT_SCHEMA(nmo_synchro_vtable, nmo_register_synchro_type)
NMO_DECLARE_OBJECT_SCHEMA(nmo_state_vtable, nmo_register_state_type)
NMO_DECLARE_OBJECT_SCHEMA(nmo_criticalsection_vtable, nmo_register_criticalsection_type)

#ifdef __cplusplus
}
#endif

#endif /* NMO_CKSYNCHRO_SCHEMAS_H */
