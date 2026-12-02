/** @file effects_internal.h Render-phase state and primitive helpers. */

#ifndef ENG_RENDER_EFFECTS_EFFECTS_INTERNAL_H
#define ENG_RENDER_EFFECTS_EFFECTS_INTERNAL_H

#include "../../kernel/graph/block_util.h"
#include "effects.h"
#include "../context/context.h"
#include "../view/view.h"
#include "../lighting/lighting.h"
#include "../visibility/visibility.h"
#include "../frame/frame.h"
#include "../../objects/mesh/mesh.h"
#include "../../objects/material/material.h"
#include "../../objects/sprite3d/sprite3d.h"
#include "../../objects/texture/texture.h"
#include "../../objects/entity2d/entity2d.h"
#include "../../motion/floor/floor.h"
#include "engine/sdk/nmo_engine_overlay.h"
#include "engine/sdk/nmo_engine_render_effects.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_guids.h"
#include "type/nmo_type_query.h"

#include <stdlib.h>

typedef struct visuals_callback {
    int32_t node;
    nmo_object_id_t target;
} visuals_callback_t;

/* Mark system and visuals callback lists use nmo_array_t (visuals_callback_t / int32_t). */

/* A mark of Mark System: a single one's four corners (in its entity's space), or a band one's
   two (and its center) in the world */
typedef struct visuals_mark {
    eng_vector_t positions[4];
    float color[4];
    uint32_t packed;
    uint32_t mode;
    nmo_object_id_t entity;
    float delta_alpha;
    float lifespan;
    float fade_time;
    int32_t next, prev;
    float uvs[4]; /* left, top, right, bottom; a band uses the first two */
} visuals_mark_t;

/* The marks of a material, newest first */
typedef struct visuals_mark_list {
    nmo_object_id_t material;
    int32_t first, last;
} visuals_mark_list_t;

/* A Mark System's marks: a pool of Maximum Marks, and a list for each material in use */
typedef struct visuals_marks {
    int32_t node;
    visuals_mark_t *pool;
    int32_t size, count, free;
    nmo_array_t /* visuals_mark_list_t */ lists;
} visuals_marks_t;

/* A render pass a block asked for as it ran, made with the frame: Texture Render's scene from a
   view into a texture's slot, or a ShadowCaster's shadow (`node`) */
typedef struct visuals_pass_request {
    uint64_t frame; /* the engine frame it was asked in: only that frame's render makes it */
    int32_t node;
    bool shadow;
    nmo_object_id_t texture;
    int32_t slot;
    eng_scene_view_t view;
} visuals_pass_request_t;

/* A ShadowCaster's camera, shadow texture and material (ShadowCasterStruct), and what its shadow
   pass draws: the caster in black if in range, the distance's white and the soft gradient */
typedef struct visuals_caster {
    int32_t node;
    nmo_object_id_t camera, texture, material;
    bool render, soft;
    float delta;
} visuals_caster_t;

/* A Motion Blur's last world matrices of its target, the newest first (VAR_MAT) */
#define BLUR_TRACKS 30
typedef struct visuals_blur {
    int32_t node;
    int32_t n;
    eng_matrix_t tab[BLUR_TRACKS];
} visuals_blur_t;

/* A Simple Shadow's data: the texture it last gave its material, and the floors */
typedef struct visuals_shadow {
    int32_t node;
    nmo_object_id_t texture;
    eng_floor_shadow_t floor;
} visuals_shadow_t;

/* Persistent effects and transient render queues owned by the engine region. */
typedef struct visuals {
    nmo_engine_render_effect_ports_t ports;
    nmo_array_t /* int32_t */ filters;
    nmo_array_t /* int32_t */ bars;
    nmo_array_t /* int32_t */ scores;
    nmo_array_t /* visuals_callback_t */ curves;
    nmo_array_t /* visuals_callback_t */ infos;
    nmo_array_t /* struct visuals_shadow */ shadows;
    nmo_array_t /* visuals_marks_t */ mark_systems;
    nmo_array_t /* visuals_callback_t */ marks;
    nmo_array_t /* struct visuals_blur */ blurs;
    nmo_array_t /* struct visuals_pass_request */ passes;
    nmo_array_t /* struct visuals_caster */ casters;
    nmo_array_t /* int32_t */ global_blurs;
} visuals_t;

static inline eng_vector_t vec_sub(eng_vector_t a, eng_vector_t b)
{
    return (eng_vector_t){a.x - b.x, a.y - b.y, a.z - b.z};
}

static inline eng_vector_t vec_add(eng_vector_t a, eng_vector_t b)
{
    return (eng_vector_t){a.x + b.x, a.y + b.y, a.z + b.z};
}

static inline eng_vector_t vec_scale(eng_vector_t a, float s)
{
    return (eng_vector_t){a.x * s, a.y * s, a.z * s};
}

/* VxVector Normalize */
static inline eng_vector_t vec_normalized(eng_vector_t a)
{
    eng_vector_normalize(&a);
    return a;
}

static inline eng_vector_t vec_cross_normalized(eng_vector_t a, eng_vector_t b)
{
    return vec_normalized(eng_vector_cross(&a, &b));
}

static inline eng_vector_t vec_xyz(float x, float y, float z)
{
    return (eng_vector_t){x, y, z};
}

static inline nmo_object_id_t local_object(blk_t *b, int pos)
{
    nmo_object_id_t id = 0;
    nmo_engine_block_get_local_value(b, pos, &id, sizeof(id));
    return id;
}

/* A vertex of a block's VxDrawPrimitiveData, in the space of the matrix it is drawn with */
typedef struct prim_vertex {
    eng_vector_t p, n;
    float u, v;
} prim_vertex_t;

visuals_t *eng_visuals_state(nmo_engine_t *engine);
void eng_visuals_draw_filters(nmo_engine_t *engine, const visuals_t *visuals, float width, float height);
void eng_visuals_draw_bar(nmo_engine_t *engine, int32_t node, float width, float height);
void eng_visuals_draw_score(nmo_engine_t *engine, int32_t node, float width, float height);
void eng_visuals_draw_global_blur(nmo_engine_t *engine, int32_t node, float width, float height);
bool eng_visuals_push_prim_vertex(nmo_engine_t *engine, const eng_matrix_t *matrix, const prim_vertex_t *src,
                             uint32_t color);
nmo_engine_draw_t *eng_visuals_push_primitive(nmo_engine_t *engine, nmo_object_id_t object, int32_t first,
                                         eng_vector_t position);
void eng_visuals_draw_curve(nmo_engine_t *engine, const visuals_callback_t *callback,
                       const eng_render_args_t *args);
void eng_visuals_draw_info(nmo_engine_t *engine, int32_t node);
void eng_visuals_draw_marks(nmo_engine_t *engine, const visuals_callback_t *callback, bool transparent);
nmo_object_id_t eng_visuals_shown_mesh(nmo_engine_t *engine, nmo_object_id_t entity);
int32_t eng_visuals_attribute_type_named(const nmo_engine_t *engine, const char *name);
bool eng_visuals_request_pass(nmo_engine_t *engine, const visuals_pass_request_t *request);
void eng_visuals_shadow_caster_pass(nmo_engine_t *engine, int32_t node);

#endif /* ENG_RENDER_EFFECTS_EFFECTS_INTERNAL_H */
