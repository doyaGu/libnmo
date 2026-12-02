/** @file environment_internal.h Runtime state of deferred scene effects. */

#ifndef ENG_RENDER_ENVIRONMENT_ENVIRONMENT_INTERNAL_H
#define ENG_RENDER_ENVIRONMENT_ENVIRONMENT_INTERNAL_H

#include "../../engine_internal.h"
#include "environment.h"
#include "../lighting/lighting.h"
#include "../context/context.h"
#include "../view/view.h"
#include "../../objects/mesh/mesh.h"
#include "../../objects/material/material.h"
#include "../../objects/texture/texture.h"
#include "../../motion/floor/floor.h"
#include "engine/sdk/nmo_engine_scene_effects.h"

typedef struct scene_prism {
    int32_t node;
    nmo_object_id_t mesh, orientation;
    float distortion;
    bool shown;
} scene_prism_t;

typedef struct scene_floor_shadow {
    int32_t node;
    nmo_object_id_t entity;
    eng_floor_shadow_t floor;
    uint64_t frame;
    nmo_engine_floor_shadow_inputs_t inputs;
} scene_floor_shadow_t;

typedef struct scene_floor_projection_callback {
    int32_t node;
    nmo_engine_floor_projection_draw_fn draw;
} scene_floor_projection_callback_t;

typedef struct scene_effects {
    nmo_array_t /* scene_prism_t */ prisms;
    nmo_array_t /* scene_floor_shadow_t */ floor_shadows;
    nmo_array_t /* scene_floor_projection_callback_t */ floor_projections;
} scene_effects_t;

scene_effects_t *eng_scene_effects(nmo_engine_t *engine);
void eng_scene_draw_prisms(nmo_engine_t *engine, const scene_effects_t *effects, const float view[16]);
void eng_scene_update_floor_shadows(nmo_engine_t *engine, scene_effects_t *effects);
void eng_scene_update_floor_projections(nmo_engine_t *engine, scene_effects_t *effects);

/* Shared mesh allocation and drawing for camera-centered skies (sky.c). A sky's mesh: prelit,
   black vertices, `materials` groups of no material; 0 out of memory */
nmo_object_id_t eng_sky_mesh_create(nmo_engine_t *engine, const char *name, int32_t vertices,
                                    int32_t faces, int32_t materials, nmo_mesh_state_t **out_state);
nmo_engine_draw_t *eng_sky_push(nmo_engine_t *engine, nmo_object_id_t mesh, float fov);

#endif /* ENG_RENDER_ENVIRONMENT_ENVIRONMENT_INTERNAL_H */
