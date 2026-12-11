#ifndef NMO_PRIMITIVE_MESH_H
#define NMO_PRIMITIVE_MESH_H

#include "nmo_types.h"

#define NMO_PRIMITIVE_MESH_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_PRIMITIVE_MESH_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

typedef enum nmo_primitive_mesh {
    NMO_PRIMITIVE_CUBE = 1
} nmo_primitive_mesh_t;

#ifdef __cplusplus
}
#endif

#endif /* NMO_PRIMITIVE_MESH_H */
