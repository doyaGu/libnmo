/** @file nmo_engine_lod.h Runtime level-of-detail manager and object options. */

#ifndef NMO_ENGINE_LOD_H
#define NMO_ENGINE_LOD_H

#include "engine/nmo_engine.h"

#define NMO_ENGINE_LOD_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_ENGINE_LOD_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nmo_engine_lod_settings {
    bool active, build_normals;
    float factor;
} nmo_engine_lod_settings_t;

typedef enum nmo_engine_lod_flag {
    NMO_ENGINE_LOD_ALPHA = 1,
    NMO_ENGINE_LOD_MULTI_MESH = 2,
    NMO_ENGINE_LOD_ANIMATION = 4,
    NMO_ENGINE_LOD_PATCH_MESH = 8,
} nmo_engine_lod_flag_t;

typedef struct nmo_engine_lod_options {
    int32_t flags;
    float screen_mag, screen_min;
    float faces_mag, faces_min;
    float alpha_screen_mag, alpha_screen_min;
} nmo_engine_lod_options_t;

typedef enum nmo_engine_lod_value {
    NMO_ENGINE_LOD_SCREEN_MAG,
    NMO_ENGINE_LOD_SCREEN_MIN,
    NMO_ENGINE_LOD_FACES_MAG,
    NMO_ENGINE_LOD_FACES_MIN,
    NMO_ENGINE_LOD_ALPHA_SCREEN_MAG,
    NMO_ENGINE_LOD_ALPHA_SCREEN_MIN,
} nmo_engine_lod_value_t;

/** Install the level-of-detail manager. */
NMO_API nmo_status_t nmo_engine_lod_register(nmo_engine_t *engine);
/** Check for the manager and optionally read its settings. */
NMO_API bool nmo_engine_lod_get(nmo_engine_t *engine, nmo_engine_lod_settings_t *out);
NMO_API void nmo_engine_lod_set_active(nmo_engine_t *engine, bool active);
NMO_API void nmo_engine_lod_set_factor(nmo_engine_t *engine, float factor);
NMO_API void nmo_engine_lod_set_build_normals(nmo_engine_t *engine, bool build_normals);

/** Ensure the object has level-of-detail options and attach rendering when active. */
NMO_API bool nmo_engine_lod_prepare_object(nmo_engine_t *engine, nmo_object_id_t object);
NMO_API bool nmo_engine_lod_get_object(nmo_engine_t *engine, nmo_object_id_t object,
                                       nmo_engine_lod_options_t *out);
NMO_API void nmo_engine_lod_set_object_flag(nmo_engine_t *engine, nmo_object_id_t object,
                                            nmo_engine_lod_flag_t flag, bool enabled);
NMO_API void nmo_engine_lod_set_object_value(nmo_engine_t *engine, nmo_object_id_t object,
                                             nmo_engine_lod_value_t field, float value);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_LOD_H */
