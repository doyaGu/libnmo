/** @file lod.c Runtime level-of-detail attributes, callbacks and fading. */

#include "../../services/mesh_edit/mesh_edit.h"
#include "visibility.h"
#include "../context/context.h"
#include "../view/view.h"
#include "../../motion/animation/animation.h"
#include "../../objects/mesh/mesh.h"
#include "../../objects/material/material.h"
#include "engine/sdk/nmo_engine_lod.h"
#include "engine/sdk/nmo_engine_mesh_edit.h"
#include "object/nmo_class_ids.h"

#include <math.h>
#include <string.h>

/* A LOD entity faded this frame: its draws from `first` go alpha blended at `alpha`; a hidden
   one gets `mesh` back after its render */
typedef struct lod_fade {
    nmo_object_id_t entity;
    size_t first;
    float alpha;
    nmo_object_id_t mesh;
} lod_fade_t;

typedef struct lod_state {
    bool active, build_normals;
    float factor;
    nmo_array_t /* nmo_object_id_t */ entities; /* the entities with the render callbacks */
    nmo_array_t /* lod_fade_t */ fades;
} lod_state_t;

static void lod_destroy(nmo_engine_t *engine, void *state)
{
    (void)engine;
    lod_state_t *lod = (lod_state_t *)state;
    nmo_array_dispose(&lod->entities);
    nmo_array_dispose(&lod->fades);
}

static void lod_pre_process(nmo_engine_t *engine, void *state);
static void lod_post_reset(nmo_engine_t *engine, void *state);
static void lod_pause(nmo_engine_t *engine, void *state);
static void lod_play(nmo_engine_t *engine, void *state);

static const eng_manager_desc_t lod_manager = {
    .name = "LOD (Level Of Detail)",
    .guid = NMO_GUID_INIT(0x314f3f83, 0x006f0e30),
    .state_size = sizeof(lod_state_t),
    .slot = ENG_MANAGER_SLOT_LOD,
    .destroy = lod_destroy,
    .pre_process = lod_pre_process,
    .post_reset = lod_post_reset,
    .pause = lod_pause,
    .play = lod_play,
};

static int32_t lod_attribute(const nmo_engine_t *engine)
{
    for (size_t t = 0; t < engine->attributes.types.count; t++) {
        const eng_attribute_type_t *type = &NMO_ARRAY_DATA(eng_attribute_type_t, &engine->attributes.types)[t];
        if (type->present && type->name != NULL && strcmp(type->name, "LOD Object") == 0) {
            return (int32_t)t;
        }
    }
    return -1;
}

/* GetLOD: the entity's LOD options; NULL without the attribute */
static nmo_engine_lod_options_t *lod_options(nmo_engine_t *engine, nmo_object_id_t entity)
{
    eng_attribute_t *attribute = eng_attribute_find(engine, entity, lod_attribute(engine));
    eng_param_t *value = eng_attribute_parameter(engine, attribute);
    if (value == NULL) {
        return NULL;
    }
    if (eng_param_value(engine, value)->size < sizeof(nmo_engine_lod_options_t) || eng_param_value(engine, value)->data == NULL) {
        /* LODOptionsParameterCreator's defaults */
        const nmo_engine_lod_options_t initial = {0, 0.4f, 0.01f, 1.0f, 0.02f, 0.1f, 0.05f};
        if (!eng_param_resize(engine, value, sizeof(nmo_engine_lod_options_t))) {
            return NULL;
        }
        memcpy(eng_param_value(engine, value)->data, &initial, sizeof(initial));
    }
    return (nmo_engine_lod_options_t *)eng_param_value(engine, value)->data;
}

/* SetObjectLOD: the mesh of the nearest face count above the proportion (Multiple Meshes),
   the character's animation LOD, the fade (Alpha); patch and progressive meshes keep their
   faces in the engine */
static void lod_set_object(nmo_engine_t *engine, lod_state_t *lod, nmo_object_id_t entity, float faces,
                           float alpha, const nmo_engine_lod_options_t *options)
{
    if (options->flags & NMO_ENGINE_LOD_MULTI_MESH) {
        int32_t count = eng_entity_mesh_count(engine, entity), most = -1;
        for (int32_t i = 0; i < count; i++) {
            const nmo_mesh_state_t *state =
                eng_mesh_edit_state(engine, eng_entity_mesh_at(engine, entity, i));
            int32_t n = state != NULL ? (int32_t)state->face_count : 0;
            most = n > most ? n : most;
        }
        if (count >= 2) {
            int32_t wanted = (int32_t)((float)most * faces), best = most;
            wanted = wanted > most ? most : wanted;
            nmo_object_id_t chosen = 0;
            for (int32_t i = 0; i < count; i++) {
                nmo_object_id_t mesh = eng_entity_mesh_at(engine, entity, i);
                const nmo_mesh_state_t *state = eng_mesh_edit_state(engine, mesh);
                int32_t delta = (state != NULL ? (int32_t)state->face_count : 0) - wanted;
                if (delta >= 0 && delta < best) {
                    best = delta;
                    chosen = mesh;
                }
            }
            if (chosen != 0) {
                nmo_engine_entity_select_mesh(engine, entity, chosen, false);
            }
        }
    }
    nmo_world_row_t object_row;
    bool object_found = nmo_world_resolve(engine->world, entity, &object_row);
    if ((options->flags & NMO_ENGINE_LOD_ANIMATION) && object_found &&
        object_row.class_id == NMO_CID_CHARACTER) {
        eng_character_set_animation_lod(engine, entity, faces);
    }
    nmo_object_id_t mesh = nmo_engine_entity_mesh_id(engine, entity);
    if (mesh == 0 || !(options->flags & NMO_ENGINE_LOD_ALPHA) || alpha >= 1.0f) {
        return;
    }
    lod_fade_t *fade = NULL;
    if (!NMO_ARRAY_PUSH(&lod->fades, engine->world_allocator, fade)) {
        return;
    }
    size_t draw_count = 0;
    (void)eng_render_draws(engine, &draw_count);
    *fade = (lod_fade_t){entity, draw_count, alpha, 0};
    if (alpha <= 0.001f) {
        fade->mesh = mesh; /* not drawn this frame */
        nmo_engine_entity_select_mesh(engine, entity, 0, false);
    }
}

/* LODPreRender: the share of the screen the entity's box takes picks its faces and alpha */
static void lod_pre_render(nmo_engine_t *engine, nmo_object_id_t entity, int32_t node, bool transparent)
{
    (void)node;
    (void)transparent;
    lod_state_t *lod = (lod_state_t *)eng_manager_slot_state(engine, ENG_MANAGER_SLOT_LOD);
    nmo_engine_lod_options_t *options = lod != NULL ? lod_options(engine, entity) : NULL;
    int32_t index = eng_entity_index(engine, entity),
            camera = eng_entity_index(engine, eng_render_camera(engine));
    float fov = 0.0f;
    if (options == NULL || index < 0 || camera < 0 || !eng_camera_fov(engine, eng_render_camera(engine), &fov)) {
        return;
    }
    eng_vector_t min, max;
    if (!eng_entity_world_box(engine, index, &min, &max)) {
        return;
    }
    float dx = max.x - min.x, dy = max.y - min.y, dz = max.z - min.z, square = dx * dx + dy * dy + dz * dz;
    const eng_matrix_t *cam = &eng_entity_at(engine, camera)->world, *at = &eng_entity_at(engine, index)->world;
    float z = cam->m[2][0] * (at->m[3][0] - cam->m[3][0]) + cam->m[2][1] * (at->m[3][1] - cam->m[3][1]) +
              cam->m[2][2] * (at->m[3][2] - cam->m[3][2]);
    float width = 2.0f * tanf(0.5f * fov), inv_width2 = 1.0f / (width * width);
    float screen = square / (z * z) * inv_width2, first = screen;
    float smin = options->screen_min * options->screen_min, smag = options->screen_mag * options->screen_mag;
    float faces = options->faces_mag, alpha = 1.0f;
    if (smin < smag) {
        screen = screen < smin ? smin : screen > smag ? smag : screen;
        faces =
            options->faces_min + (screen - smin) / (smag - smin) * (options->faces_mag - options->faces_min);
    } else if (screen < (smin + smag) * 0.5f) {
        faces = options->faces_min;
    }
    if (options->flags & NMO_ENGINE_LOD_ALPHA) {
        float amin = options->alpha_screen_min * options->alpha_screen_min;
        float amag = options->alpha_screen_mag * options->alpha_screen_mag, s = first;
        if (amin < amag) {
            s = first < amin ? amin : first > amag ? amag : first;
            alpha = (s - amin) / (amag - amin);
        } else if (s < (amin + amag) * 0.5f) {
            alpha = 0.0f;
        }
    }
    lod_set_object(engine, lod, entity, faces * lod->factor, alpha * lod->factor, options);
}

/* LODPostRender: the entity's draws of this frame fade (the DLL's material alpha), a hidden one
   gets its mesh back */
static void lod_post_render(nmo_engine_t *engine, nmo_object_id_t entity, int32_t node, bool transparent)
{
    (void)node;
    (void)transparent;
    lod_state_t *lod = (lod_state_t *)eng_manager_slot_state(engine, ENG_MANAGER_SLOT_LOD);
    for (size_t i = 0; lod != NULL && i < lod->fades.count; i++) {
        lod_fade_t *fade = &NMO_ARRAY_DATA(lod_fade_t, &lod->fades)[i];
        if (fade->entity != entity) {
            continue;
        }
        if (fade->mesh != 0) {
            nmo_engine_entity_select_mesh(engine, entity, fade->mesh, false);
        }
        size_t draw_count = 0;
        nmo_engine_draw_t *draws = eng_render_draws(engine, &draw_count);
        for (size_t d = fade->first; d < draw_count; d++) {
            nmo_engine_draw_t *draw = &draws[d];
            if (draw->object == entity) {
                draw->fade = true;
                draw->fade_alpha = fade->alpha;
            }
        }
        NMO_ARRAY_DATA(lod_fade_t, &lod->fades)[i] = NMO_ARRAY_DATA(lod_fade_t, &lod->fades)[--lod->fades.count];
        return;
    }
}

static void lod_attach(nmo_engine_t *engine, lod_state_t *lod, nmo_object_id_t entity, bool on)
{
    eng_entity_callback_t pre = {entity, ENG_ENTITY_PRE_RENDER, lod_pre_render, -1, false, NULL};
    eng_entity_callback_t post = {entity, ENG_ENTITY_POST_RENDER, lod_post_render, -1, false, NULL};
    if (on) {
        for (size_t i = 0; i < lod->entities.count; i++) {
            if (NMO_ARRAY_DATA(nmo_object_id_t, &lod->entities)[i] == entity) {
                return;
            }
        }
        nmo_object_id_t *slot = NULL;
        if (NMO_ARRAY_PUSH(&lod->entities, engine->world_allocator, slot)) {
            *slot = entity;
            eng_add_entity_callback(engine, &pre);
            eng_add_entity_callback(engine, &post);
        }
        return;
    }
    eng_remove_entity_callback(engine, entity, ENG_ENTITY_PRE_RENDER, lod_pre_render, -1);
    eng_remove_entity_callback(engine, entity, ENG_ENTITY_POST_RENDER, lod_post_render, -1);
    /* RestoreNormalLOD: the most faces, no fade */
    nmo_engine_lod_options_t *options = lod_options(engine, entity);
    if (options != NULL) {
        lod_set_object(engine, lod, entity, options->faces_mag, 1.0f, options);
    }
}

/* PreRenderCallbackOfAllLODObjects */
static void lod_attach_all(nmo_engine_t *engine, lod_state_t *lod, bool on)
{
    int32_t type = lod_attribute(engine);
    if (!on) {
        for (size_t i = 0; i < lod->entities.count; i++) {
            lod_attach(engine, lod, NMO_ARRAY_DATA(nmo_object_id_t, &lod->entities)[i], false);
        }
        lod->entities.count = 0;
        return;
    }
    eng_attr_iter_t it = eng_attr_iter_init(engine);
    for (const eng_attribute_t *attribute; type >= 0 && (attribute = eng_attr_iter_next(&it)) != NULL;) {
        if (attribute->type == type && eng_entity_index(engine, attribute->object) >= 0) {
            lod_attach(engine, lod, attribute->object, true);
        }
    }
}

/* ActivateLODManager */
static void lod_activate(nmo_engine_t *engine, lod_state_t *lod, bool active)
{
    if (active != lod->active) {
        lod_attach_all(engine, lod, active);
        lod->active = active;
    }
}

static void lod_pre_process(nmo_engine_t *engine, void *state)
{
    (void)engine;
    lod_state_t *lod = (lod_state_t *)state;
    lod->fades.count = 0;
}

static void lod_play(nmo_engine_t *engine, void *state)
{
    lod_state_t *lod = state;
    if (engine->reset_pending) {
        lod->factor = 1.0f;
        lod->build_normals = false;
        lod->active = false;
        lod_activate(engine, lod, true);
    } else if (lod->active) {
        lod_attach_all(engine, lod, true);
    }
}

static void lod_pause(nmo_engine_t *engine, void *state)
{
    lod_attach_all(engine, state, false);
}

static void lod_post_reset(nmo_engine_t *engine, void *state)
{
    lod_state_t *lod = (lod_state_t *)state;
    lod_activate(engine, lod, false);
    lod->fades.count = 0;
}

nmo_status_t nmo_engine_lod_register(nmo_engine_t *engine)
{
    return engine != NULL ? eng_add_manager(engine, &lod_manager, NULL) : NMO_ERR_INVALID_ARGUMENT;
}

static lod_state_t *lod_state(nmo_engine_t *engine)
{
    return (lod_state_t *)eng_manager_slot_state(engine, ENG_MANAGER_SLOT_LOD);
}

bool nmo_engine_lod_get(nmo_engine_t *engine, nmo_engine_lod_settings_t *out)
{
    const lod_state_t *lod = lod_state(engine);
    if (lod == NULL) {
        return false;
    }
    if (out != NULL) {
        *out = (nmo_engine_lod_settings_t){lod->active, lod->build_normals, lod->factor};
    }
    return true;
}

void nmo_engine_lod_set_active(nmo_engine_t *engine, bool active)
{
    lod_state_t *lod = lod_state(engine);
    if (lod != NULL) {
        lod_activate(engine, lod, active);
    }
}

void nmo_engine_lod_set_factor(nmo_engine_t *engine, float factor)
{
    lod_state_t *lod = lod_state(engine);
    if (lod != NULL) {
        lod->factor = factor;
    }
}

void nmo_engine_lod_set_build_normals(nmo_engine_t *engine, bool build_normals)
{
    lod_state_t *lod = lod_state(engine);
    if (lod != NULL) {
        lod->build_normals = build_normals;
    }
}

bool nmo_engine_lod_prepare_object(nmo_engine_t *engine, nmo_object_id_t entity)
{
    lod_state_t *lod = lod_state(engine);
    if (lod == NULL) {
        return false;
    }
    if (lod_options(engine, entity) == NULL &&
        nmo_engine_object_set_attribute(engine, entity, lod_attribute(engine)) && lod->active) {
        lod_attach(engine, lod, entity, true);
    }
    return lod_options(engine, entity) != NULL;
}

bool nmo_engine_lod_get_object(nmo_engine_t *engine, nmo_object_id_t entity, nmo_engine_lod_options_t *out)
{
    const nmo_engine_lod_options_t *options = engine != NULL ? lod_options(engine, entity) : NULL;
    if (options == NULL) {
        return false;
    }
    if (out != NULL) {
        *out = *options;
    }
    return true;
}

void nmo_engine_lod_set_object_flag(nmo_engine_t *engine, nmo_object_id_t entity, nmo_engine_lod_flag_t flag,
                                    bool enabled)
{
    nmo_engine_lod_options_t *options = engine != NULL ? lod_options(engine, entity) : NULL;
    if (options == NULL) {
        return;
    }
    int32_t mask = (int32_t)flag;
    options->flags = enabled ? options->flags | mask : options->flags & ~mask;
}

void nmo_engine_lod_set_object_value(nmo_engine_t *engine, nmo_object_id_t entity,
                                     nmo_engine_lod_value_t field, float value)
{
    nmo_engine_lod_options_t *options = engine != NULL ? lod_options(engine, entity) : NULL;
    if (options == NULL) {
        return;
    }
    switch (field) {
    case NMO_ENGINE_LOD_SCREEN_MAG:
        options->screen_mag = value;
        break;
    case NMO_ENGINE_LOD_SCREEN_MIN:
        options->screen_min = value;
        break;
    case NMO_ENGINE_LOD_FACES_MAG:
        options->faces_mag = value;
        break;
    case NMO_ENGINE_LOD_FACES_MIN:
        options->faces_min = value;
        break;
    case NMO_ENGINE_LOD_ALPHA_SCREEN_MAG:
        options->alpha_screen_mag = value;
        break;
    case NMO_ENGINE_LOD_ALPHA_SCREEN_MIN:
        options->alpha_screen_min = value;
        break;
    }
}
