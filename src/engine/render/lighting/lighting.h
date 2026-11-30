/** @file render/lighting/lighting.h Lights as blocks change them, the frame's lights and floor shadows (lighting/). */

#ifndef ENG_RENDER_LIGHTING_LIGHTING_H
#define ENG_RENDER_LIGHTING_LIGHTING_H

#include "../context/context.h"

#include "object/builtin/nmo_light_schemas.h"

/* The lighting module's state: the lights eng_frame_lights() gathered for the last frame. A
   light's own state is the world's CKLight layer (nmo_light_state_t), which blocks change. */
typedef struct eng_lights {
    ENG_VEC(nmo_engine_light_t) frame_lights;
} eng_lights_t;
/* The lights eng_frame_lights() gathered, `*count` of them */
const nmo_engine_light_t *eng_frame_lights_list(const nmo_engine_t *engine, size_t *count);

/* A light's state as it is now, the world's CKLight layer; NULL for no light */
const nmo_light_state_t *eng_light(const nmo_engine_t *engine, nmo_object_id_t id);
/* CKLight::GetActivity and GetSpecularFlag */
static inline bool eng_light_active(const nmo_light_state_t *light)
{
    return (light->flags & NMO_LIGHT_FLAG_ACTIVE) != 0;
}
static inline bool eng_light_specular(const nmo_light_state_t *light)
{
    return (light->flags & NMO_LIGHT_FLAG_SPECULAR) != 0;
}
/* CKTargetLight::GetTarget: 0 for none, a light that is no target light, or a target the world
   does not show */
nmo_object_id_t eng_light_target(const nmo_engine_t *engine, nmo_object_id_t light);
/* CKTargetLight::SetTarget: the light points at `target` (0 for none), its flags moved over; false for no target light */
bool eng_set_light_target(nmo_engine_t *engine, nmo_object_id_t light, nmo_object_id_t target);
void eng_frame_lights(nmo_engine_t *engine);
/* A soft shadow on the floors under a 3D entity (Simple Shadow, TT Simple Shadow): the floors
   its material's channel is on */
#define ENG_SHADOW_FLOORS 50
typedef struct eng_floor_shadow {
    nmo_object_id_t material;
    nmo_object_id_t floors[ENG_SHADOW_FLOORS];
    int32_t floor_count;
} eng_floor_shadow_t;
/* The shadow's material: white, unlit by the specular and ambient, its texture clamped and
   copied; 0 out of memory */
nmo_object_id_t eng_floor_shadow_material(nmo_engine_t *engine, const char *name);
/* A_GetFloors and the channel UVs: the channel on the floors (Floor attribute, shown, not all
   outside the last frame's view) under `entity` whose height is within `max_height`, `zoom` times
   its width, off the others */
void eng_floor_shadow_place(nmo_engine_t *engine, eng_floor_shadow_t *shadow, nmo_object_id_t entity,
                            float zoom, float max_height);
/* The channel off every floor it is on (the list stays) */
void eng_floor_shadow_remove(nmo_engine_t *engine, eng_floor_shadow_t *shadow);

/* The module's object kind, which src/engine/modules.c adds to every engine */
extern const eng_object_kind_t eng_light_kind;

/* The module's manager, which src/engine/modules.c adds to every engine */
extern const eng_manager_desc_t eng_lights_desc;

#endif /* ENG_RENDER_LIGHTING_LIGHTING_H */
