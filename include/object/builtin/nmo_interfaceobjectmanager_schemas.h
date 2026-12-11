/**
 * @file nmo_interfaceobjectmanager_schemas.h
 * @brief CKInterfaceObjectManager schema definitions
 */

#ifndef NMO_CKINTERFACEOBJECTMANAGER_SCHEMAS_H
#define NMO_CKINTERFACEOBJECTMANAGER_SCHEMAS_H

#include "object/builtin/nmo_object_schemas.h"
#include "object/nmo_object_type_common.h"
#include "core/nmo_guid.h"
#include "nmo_types.h"

#define NMO_INTERFACEOBJECTMANAGER_SCHEMAS_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_INTERFACEOBJECTMANAGER_SCHEMAS_API_TIER NMO_API_TIER_PUBLIC_PROTOCOL

#ifdef __cplusplus
extern "C" {
#endif

/* Forward declarations */
typedef struct nmo_arena nmo_arena_t;
typedef struct nmo_chunk nmo_chunk_t;

typedef struct nmo_type_descriptor nmo_type_descriptor_t;

/**
 * @brief CKInterfaceObjectManager state
 */
typedef struct nmo_interfaceobjectmanager_state {
    nmo_object_state_t base;

    int32_t chunk_count;
    nmo_chunk_t **chunks;
    uint8_t has_chunks_chunk;

    nmo_guid_t guid;
    uint8_t has_guid_chunk;
} nmo_interfaceobjectmanager_state_t;

NMO_API nmo_status_t nmo_interfaceobjectmanager_deserialize(
    void *instance,
    nmo_chunk_t *chunk,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_API nmo_status_t nmo_interfaceobjectmanager_serialize(
    const void *instance,
    nmo_chunk_t *out_chunk,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_API nmo_status_t nmo_interfaceobjectmanager_prepare_dependencies(
    void *instance,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_API nmo_status_t nmo_interfaceobjectmanager_remap_dependencies(
    void *instance,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_DECLARE_OBJECT_SCHEMA(nmo_interfaceobjectmanager_vtable, nmo_register_interfaceobjectmanager_type)

#ifdef __cplusplus
}
#endif

#endif /* NMO_CKINTERFACEOBJECTMANAGER_SCHEMAS_H */
