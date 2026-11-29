/** @file render/lighting/lighting.h Lights as blocks change them, the frame's lights and floor shadows (lighting/). */

#ifndef ENG_RENDER_LIGHTING_LIGHTING_H
#define ENG_RENDER_LIGHTING_LIGHTING_H

#include "../context/context.h"

/* A CKLight's state the blocks change: its color, activity and VxLight data, and a target light's target */
typedef struct eng_light {
    nmo_object_id_t id;
    float color[4];
    bool active;
    int32_t type;          /* VXLIGHT_TYPE */
    float range;
    float attenuation[3];  /* constant, linear, quadratic */
    float hot_spot;        /* the inner cone (InnerSpotCone) */
    float fall_off;        /* the outer cone (OuterSpotCone) */
    float fall_off_shape;  /* Falloff */
    bool specular;
    nmo_object_id_t target; /* CKTargetLight's; 0 for none */
} eng_light_t;

/* The lighting module's state (the engine's lights): lights as blocks change them */
typedef struct eng_lights {
    ENG_VEC(eng_light_t) lights;
    eng_map_t light_map;
    ENG_VEC(nmo_engine_light_t) frame_lights; /* what eng_frame_lights() gathered for the last frame */
} eng_lights_t;
/* The lights eng_frame_lights() gathered, `*count` of them */
const nmo_engine_light_t *eng_frame_lights_list(const nmo_engine_t *engine, size_t *count);

/* A light's run time state; NULL for no light */
eng_light_t *eng_light(nmo_engine_t *engine, nmo_object_id_t id);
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
