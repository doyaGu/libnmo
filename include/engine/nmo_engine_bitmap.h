/** @file nmo_engine_bitmap.h Loading images into runtime bitmap slots. */

#ifndef NMO_ENGINE_BITMAP_H
#define NMO_ENGINE_BITMAP_H

#include "engine/nmo_engine.h"

#define NMO_ENGINE_BITMAP_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_ENGINE_BITMAP_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

/** Check whether a texture or sprite has runtime bitmap slots. */
NMO_API bool nmo_engine_bitmap_exists(nmo_engine_t *engine, nmo_object_id_t bitmap);
/** Load a file into a bitmap slot. Return false for a movie or unreadable file. */
NMO_API bool nmo_engine_bitmap_load(nmo_engine_t *engine, nmo_object_id_t bitmap, const char *name,
                                    int32_t slot);
/** Load and decode a sprite image, updating the sprite size and the source rectangle for slot 0. */
NMO_API bool nmo_engine_sprite_load_image(nmo_engine_t *engine, nmo_object_id_t sprite, const char *name,
                                          int32_t slot);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_BITMAP_H */
