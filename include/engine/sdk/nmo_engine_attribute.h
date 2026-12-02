/** @file nmo_engine_attribute.h Iteration and parameter transfer for object attributes. */

#ifndef NMO_ENGINE_ATTRIBUTE_H
#define NMO_ENGINE_ATTRIBUTE_H

#include "engine/sdk/nmo_engine_block.h"

#define NMO_ENGINE_ATTRIBUTE_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_EXCLUDED
#define NMO_ENGINE_ATTRIBUTE_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

/** The holder at index in current-scene acquisition order, or zero. */
NMO_API nmo_object_id_t nmo_engine_attribute_holder(const nmo_engine_t *engine, int32_t type, int32_t index);
/** Copy the attribute value to an output without updating its source. */
NMO_API void nmo_engine_block_read_attribute(nmo_engine_block_t *block, nmo_object_id_t object,
    int32_t type, int output);
/** Set the attribute, then copy the input with normal active-copy semantics if it has a value. */
NMO_API void nmo_engine_block_write_attribute(nmo_engine_block_t *block, nmo_object_id_t object,
    int32_t type, int input);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_ATTRIBUTE_H */
