/**
 * @file nmo_attributemanager_schemas.h
 * @brief CKAttributeManager schema definitions
 *
 * CKAttributeManager manages attribute type definitions in Virtools.
 * Attributes are custom properties that can be attached to objects.
 * 
 * Structure:
 * - Categories: Groups of related attributes
 * - Attributes: Individual attribute type definitions
 * 
 * Based on official Virtools SDK (reference/src/CKAttributeManager.cpp:726-890).
 */

#ifndef NMO_CKATTRIBUTEMANAGER_SCHEMAS_H
#define NMO_CKATTRIBUTEMANAGER_SCHEMAS_H

#include "nmo_types.h"
#include "core/nmo_guid.h"
#include "object/nmo_object_struct_defs.h"
#include "object/nmo_object_type_common.h"

#define NMO_ATTRIBUTEMANAGER_SCHEMAS_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_ATTRIBUTEMANAGER_SCHEMAS_API_TIER NMO_API_TIER_PUBLIC_PROTOCOL

#ifdef __cplusplus
extern "C" {
#endif

/* Forward declarations */
typedef struct nmo_chunk nmo_chunk_t;
typedef struct nmo_arena nmo_arena_t;

typedef struct nmo_type_descriptor nmo_type_descriptor_t;

/**
 * @brief CKAttributeManager state structure
 * 
 * Complete state for CKAttributeManager serialization.
 * 
 * Structure:
 * - Categories define groupings of attributes
 * - Attributes define individual property types
 * 
 * Reference: reference/src/CKAttributeManager.cpp:726-890
 */
typedef struct nmo_attributemanager_state {
    /**
     * @brief Number of categories
     * 
     * Size of the categories array.
     */
    uint32_t category_count;

    /**
     * @brief Category descriptors
     * 
     * Array of category_count categories, allocated from arena.
     */
    nmo_attribute_category_t *categories;

    /**
     * @brief Number of attributes
     * 
     * Size of the attributes array.
     */
    uint32_t attribute_count;

    /**
     * @brief Attribute descriptors
     * 
     * Array of attribute_count attributes, allocated from arena.
     */
    nmo_attribute_descriptor_t *attributes;
} nmo_attributemanager_state_t;

/* =============================================================================
 * PUBLIC API
 * ============================================================================= */

NMO_API nmo_status_t nmo_attributemanager_deserialize(
    void *instance,
    nmo_chunk_t *chunk,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_API nmo_status_t nmo_attributemanager_serialize(
    const void *instance,
    nmo_chunk_t *out_chunk,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_API nmo_status_t nmo_attributemanager_prepare_dependencies(
    void *instance,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_API nmo_status_t nmo_attributemanager_remap_dependencies(
    void *instance,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_DECLARE_OBJECT_SCHEMA(
    nmo_attributemanager_vtable, nmo_register_attributemanager_type)

#ifdef __cplusplus
}
#endif

#endif /* NMO_CKATTRIBUTEMANAGER_SCHEMAS_H */
