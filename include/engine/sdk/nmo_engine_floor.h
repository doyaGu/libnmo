/** @file nmo_engine_floor.h Floor queries and motion against floor surfaces. */

#ifndef NMO_ENGINE_FLOOR_PUBLIC_H
#define NMO_ENGINE_FLOOR_PUBLIC_H

#include "engine/sdk/nmo_engine_block.h"

#define NMO_ENGINE_FLOOR_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_EXCLUDED
#define NMO_ENGINE_FLOOR_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nmo_engine_floor_contact {
    nmo_object_id_t up_floor, down_floor;
    int32_t up_face, down_face;
    nmo_vector_t up_normal, down_normal;
    float up_distance, down_distance;
} nmo_engine_floor_contact_t;

typedef struct nmo_engine_floor_settings {
    int32_t geometry, moving, type, hierarchy, first;
} nmo_engine_floor_settings_t;

NMO_API void nmo_engine_floor_declare(nmo_engine_t *engine, const char *substring,
                                      const nmo_engine_floor_settings_t *settings);
NMO_API void nmo_engine_floor_set_limit_angle(nmo_engine_t *engine, float angle);
NMO_API void nmo_engine_floor_set_cache_size(nmo_engine_t *engine, int32_t size);
NMO_API void nmo_engine_floor_set_cache_threshold(nmo_engine_t *engine, float threshold);
NMO_API bool nmo_engine_floor_settings(nmo_engine_t *engine, nmo_object_id_t floor,
                                       nmo_engine_floor_settings_t *settings);
NMO_API int nmo_engine_floor_nearest(nmo_engine_t *engine, const nmo_vector_t *position,
                                     nmo_object_id_t reference, nmo_engine_floor_contact_t *contact);
NMO_API void nmo_engine_floor_snap(nmo_engine_t *engine, nmo_object_id_t entity, bool character);
NMO_API bool nmo_engine_floor_slide(nmo_engine_t *engine, nmo_object_id_t entity,
                                    const nmo_vector_t *previous, const nmo_vector_t *position, float radius,
                                    nmo_vector_t *next);
NMO_API bool nmo_engine_floor_limit_character(nmo_engine_t *engine, nmo_object_id_t character,
                                              nmo_vector_t *last_position);
NMO_API void nmo_engine_floor_track_last_frame(nmo_engine_t *engine, nmo_object_id_t entity);
NMO_API float nmo_engine_floor_slope(const nmo_vector_t *normal);

typedef struct nmo_engine_floor_fit {
    bool follow, keep_children, keep_in;
    float offset, det, attenuation;
} nmo_engine_floor_fit_t;

typedef enum nmo_engine_floor_transition {
    NMO_ENGINE_FLOOR_SUPPORTED,
    NMO_ENGINE_FLOOR_UNSUPPORTED,
    NMO_ENGINE_FLOOR_OUTSIDE,
} nmo_engine_floor_transition_t;
typedef void (*nmo_engine_floor_transition_fn)(void *user, nmo_engine_floor_transition_t transition);

NMO_API int nmo_engine_floor_fit(nmo_engine_t *engine, nmo_object_id_t entity, bool corners,
                                 const nmo_engine_floor_fit_t *fit, nmo_engine_floor_contact_t *contact,
                                 float *distance, nmo_engine_floor_transition_fn notify, void *user);

typedef struct nmo_engine_character_floor_state nmo_engine_character_floor_state_t;
NMO_API nmo_engine_character_floor_state_t *nmo_engine_block_character_floor_state(nmo_engine_block_t *block);

typedef struct nmo_engine_floor_support {
    nmo_object_id_t root;
    nmo_vector_t center;
    float basement;
} nmo_engine_floor_support_t;
NMO_API bool nmo_engine_floor_character_support(nmo_engine_t *engine, nmo_object_id_t character,
                                                nmo_engine_floor_support_t *support);

typedef struct nmo_engine_character_floor_fit {
    float offset, weight, det, attenuation;
    nmo_vector2_t extents;
    bool follow, keep_in;
    int32_t direction;
} nmo_engine_character_floor_fit_t;
typedef struct nmo_engine_character_floor_result {
    nmo_object_id_t floor;
    nmo_vector_t normal;
    float distance;
} nmo_engine_character_floor_result_t;

NMO_API void nmo_engine_floor_fit_character(nmo_engine_t *engine, nmo_object_id_t character,
                                            const nmo_engine_floor_support_t *support,
                                            const nmo_engine_character_floor_fit_t *fit,
                                            nmo_engine_character_floor_state_t *state, nmo_vector_t *velocity,
                                            nmo_engine_character_floor_result_t *result,
                                            nmo_engine_floor_transition_fn notify, void *user);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_FLOOR_PUBLIC_H */
