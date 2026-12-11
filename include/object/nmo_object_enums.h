/**
 * @file nmo_object_enums.h
 * @brief Registration of CK2/VxMath enums and flags
 */

#ifndef NMO_OBJECT_ENUMS_H
#define NMO_OBJECT_ENUMS_H

#include "nmo_types.h"
#include "object/nmo_object_enum_defs.h"
#include "object/nmo_object_enum_guids.h"

#define NMO_OBJECT_ENUMS_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_OBJECT_ENUMS_API_TIER NMO_API_TIER_PUBLIC_PROTOCOL

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nmo_type_registry nmo_type_registry_t;

/**
 * @brief Register CK2/VxMath enum and flags types
 * @param registry Type registry
 * @return NMO_OK on success, error code otherwise
 */
NMO_API nmo_status_t nmo_register_object_enums(nmo_type_registry_t *registry);

#ifdef __cplusplus
}
#endif

#endif /* NMO_OBJECT_ENUMS_H */
