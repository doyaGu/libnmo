/** @file render/effects/projected_shadows.c Floor projection and lens flare draw passes. */

#include "../../engine_internal.h"
#include "effects.h"
#include "core/nmo_color.h"
#include "../context/context.h"
#include "../view/view.h"
#include "../../motion/floor/floor.h"
#include "../../objects/material/material.h"
#include "../../objects/texture/texture.h"
#include "engine/sdk/nmo_engine_scene_effects.h"
#include "../../services/mesh_edit/mesh_edit.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"
#include "type/nmo_type_guids.h"
#include "type/nmo_type_query.h"
#include <math.h>
#include <stdlib.h>

/* A floor the shadow blocks look at: an object with the Floor attribute, shown, not hidden by a
   parent and not all outside the last frame's view; -1 for none */
static int32_t visible_floor(nmo_engine_t *engine, const eng_attribute_t *attribute, int32_t type)
{
    int32_t floor = attribute->type == type ? eng_entity_index(engine, attribute->object) : -1;
    if (floor < 0 || eng_entity_at(engine, floor)->destroyed ||
        !nmo_engine_object_is_visible(engine, attribute->object) || eng_render_hidden_by_parent(engine, floor) ||
        eng_entity_all_outside_frustum(engine, floor)) {
        return -1;
    }
    return floor;
}

enum { SHADOW_PLANE_CORNERS };

/* TT ShadowPlane's pre-render callback: the shadow quad at its corners in the target's space,
   white, in Texture, blended SourceBlend / DestBlend, without the depth test */
static void shadow_plane_draw(nmo_engine_t *engine, nmo_object_id_t entity, int32_t node, bool transparent)
{
    (void)transparent;
    nmo_engine_block_t handle = {engine, node};
    int32_t target = eng_entity_index(engine, entity);
    size_t local_size = 0;
    const float *local = (const float *)nmo_engine_block_local_data(&handle, SHADOW_PLANE_CORNERS, &local_size, NULL);
    if (target < 0 || local == NULL || local_size < 12u * sizeof(float)) {
        return; /* "keine Geometriedaten" */
    }
    const nmo_engine_shadow_plane_read_fn *slot = (const nmo_engine_shadow_plane_read_fn *)nmo_engine_block_state(&handle, 0);
    if (slot == NULL || *slot == NULL) {
        return;
    }
    eng_vector_t corners[4];
    for (int i = 0; i < 4; i++) {
        const eng_vector_t p = {local[3 * i], local[3 * i + 1], local[3 * i + 2]};
        eng_vector_transform(&corners[i], &eng_entity_at(engine, target)->world, &p);
    }
    const nmo_engine_shadow_plane_params_t params = (*slot)(&handle);
    static const float uvs[4][2] = {{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}};
    const uint32_t white = 0xFFFFFFFFu;
    eng_render_push_quads(engine, entity, corners, uvs, &white, 1, params.texture,
                          params.source_blend, params.dest_blend);
}

static float distance_squared(const nmo_vector_t *a, const nmo_vector_t *b)
{
    float dx = a->x - b->x, dy = a->y - b->y, dz = a->z - b->z;
    return dz * dz + dy * dy + dx * dx;
}

void nmo_engine_block_show_shadow_plane(nmo_engine_block_t *b, nmo_object_id_t entity, bool show,
                                        nmo_engine_shadow_plane_read_fn read)
{
    nmo_engine_t *engine = b->engine;
    if (show) {
        if (read == NULL) {
            return;
        }
        nmo_engine_shadow_plane_read_fn *slot = (nmo_engine_shadow_plane_read_fn *)nmo_engine_block_state(b, sizeof(*slot));
        if (slot != NULL) {
            *slot = read;
        }
        eng_entity_callback_t callback = {entity, ENG_ENTITY_PRE_RENDER, shadow_plane_draw, b->node, true, NULL};
        eng_add_entity_callback(engine, &callback);
    } else {
        eng_remove_entity_callback(engine, entity, ENG_ENTITY_PRE_RENDER, shadow_plane_draw, b->node);
    }
}

bool nmo_engine_project_shadow_plane(nmo_engine_t *engine, nmo_object_id_t entity,
                                     nmo_object_id_t light_id, const float size[2], float corners[12])
{
    int32_t target = eng_entity_index(engine, entity), light = eng_entity_index(engine, light_id);
    if (target < 0 || light < 0 || size == NULL || corners == NULL) return false;
    eng_vector_t from = eng_entity_position(engine, light, target);
    eng_vector_t min = {0, 0, 0}, max = {0, 0, 0};
    eng_entity_local_box(engine, target, &min, &max);
    const eng_vector_t box[4] = {{max.x * size[0], 0.0f, max.z * size[1]}, {min.x * size[0], 0.0f, max.z * size[1]},
                                 {min.x * size[0], 0.0f, min.z * size[1]}, {max.x * size[0], 0.0f, min.z * size[1]}};
    int32_t type = eng_floor_attribute(engine);
    const eng_matrix_t *world = &eng_entity_at(engine, target)->world;
    eng_vector_t ray_from, ray_to;
    const eng_vector_t origin = {0.0f, 0.0f, 0.0f};
    eng_vector_transform(&ray_from, world, &from);
    eng_vector_transform(&ray_to, world, &origin);
    bool updated = false;
    eng_attr_iter_t it = eng_attr_iter_init(engine);
    for (const eng_attribute_t *attr; type >= 0 && (attr = eng_attr_iter_next(&it)) != NULL;) {
        int32_t floor = visible_floor(engine, attr, type);
        eng_ray_hit_t hit;
        if (floor < 0 || eng_entity_ray_intersection(engine, floor, &ray_from, &ray_to, &hit) <= 0) {
            continue;
        }
        eng_vector_t hit_world, hit_local;
        eng_vector_transform(&hit_world, &eng_entity_at(engine, floor)->world, &hit.point);
        eng_entity_inverse_transform(engine, target, &hit_local, &hit_world, -1);
        float distance = (float)sqrt((double)distance_squared(&hit_local, &from));
        if (distance > 0.0f) {
            double reach = sqrt((double)(from.y * from.y + from.z * from.z + from.x * from.x));
            for (int c = 0; c < 4; c++) {
                eng_vector_t d = {box[c].x - from.x, box[c].y - from.y, box[c].z - from.z};
                double length = sqrt((double)(d.z * d.z + d.y * d.y + d.x * d.x));
                double scale = length * distance / reach;
                double inv = 1.0 / length;
                corners[3 * c] = (float)(d.x * inv * scale) + from.x;
                corners[3 * c + 1] = (float)(d.y * inv * scale) + from.y;
                corners[3 * c + 2] = (float)(d.z * inv * scale) + from.z;
            }
            updated = true;
        }
        break;
    }
    return updated;
}

enum { SHADOW_MAP_FLOORS = 16, SHADOW_MAP_ENTRY = 7, SHADOW_MAP_WORDS = 115, SHADOW_MAP_COUNT = 114 };

/* TT ShadowMapping's floor entry: the floor, then its rectangle in the target's space ({Max, Min}) */
static uint32_t *shadow_map_entry(uint32_t *words, int32_t k)
{
    return &words[2 + SHADOW_MAP_ENTRY * k];
}

/* The shadow channel off the floor (GetChannelByMaterial, RemoveChannel) */
static void shadow_map_off(nmo_engine_t *engine, nmo_object_id_t floor, nmo_object_id_t material)
{
    nmo_object_id_t mesh = floor != 0 ? nmo_engine_entity_mesh_id(engine, floor) : 0;
    eng_mesh_handle_t *copy = mesh != 0 ? eng_mesh_handle_find(engine, mesh) : NULL;
    int32_t channel = copy != NULL ? eng_mesh_channel(copy, material) : -1;
    if (channel >= 0) {
        eng_mesh_remove_channel(engine, copy, channel);
        copy->version = eng_mesh_next_version(engine);
    }
}

/*
 * The floors TT ShadowMapping darkens (16 at most): those (shown) where a
 * corner of the target's XZ rectangle (its box times Size), projected from
 * the Light onto the floor's height in the target's space, falls within the
 * floor's box; each with the projected rectangle's bounds. As in the DLL,
 * the target's world height is tested against the floor's local box.
 */
static int32_t shadow_map_floors(nmo_engine_t *engine, int32_t target, uint32_t *words,
                                   nmo_object_id_t light_id, const float size[2])
{
    int32_t light = eng_entity_index(engine, light_id), count = 0;
    if (light < 0) {
        return 0;
    }
    eng_vector_t from = eng_entity_position(engine, light, target);
    eng_vector_t min = {0, 0, 0}, max = {0, 0, 0};
    eng_entity_local_box(engine, target, &min, &max);
    const eng_vector_t box[4] = {{max.x * size[0], 0.0f, max.z * size[1]}, {min.x * size[0], 0.0f, max.z * size[1]},
                                 {min.x * size[0], 0.0f, min.z * size[1]}, {max.x * size[0], 0.0f, min.z * size[1]}};
    float height = eng_entity_at(engine, target)->world.m[3][1];
    int32_t type = eng_floor_attribute(engine);
    eng_attr_iter_t it = eng_attr_iter_init(engine);
    for (const eng_attribute_t *attr; type >= 0 && (attr = eng_attr_iter_next(&it)) != NULL;) {
        int32_t floor = visible_floor(engine, attr, type);
        if (floor < 0) {
            continue;
        }
        eng_vector_t at = eng_entity_position(engine, floor, target);
        eng_vector_t fmin = {0, 0, 0}, fmax = {0, 0, 0};
        eng_entity_local_box(engine, floor, &fmin, &fmax);
        if (!(from.y > 0.0f && height > fmin.y)) {
            continue;
        }
        bool inside = false;
        float lo_x = 1000.0f, lo_z = 1000.0f, hi_x = -1000.0f, hi_z = -1000.0f;
        for (int c = 0; c < 4; c++) {
            double k = (double)(from.y - at.y) / (double)(from.y - box[c].y);
            eng_vector_t p = {(float)((box[c].x - from.x) * k + from.x), at.y, (float)((box[c].z - from.z) * k + from.z)};
            if (!inside) {
                eng_vector_t world, local;
                eng_vector_transform(&world, &eng_entity_at(engine, target)->world, &p);
                eng_entity_inverse_transform(engine, floor, &local, &world, -1);
                inside = local.x > fmin.x && local.x < fmax.x && local.z > fmin.z && local.z < fmax.z;
            }
            lo_x = p.x < lo_x ? p.x : lo_x;
            hi_x = p.x > hi_x ? p.x : hi_x;
            lo_z = p.z < lo_z ? p.z : lo_z;
            hi_z = p.z > hi_z ? p.z : hi_z;
        }
        if (inside && count < SHADOW_MAP_FLOORS) {
            uint32_t *entry = shadow_map_entry(words, count++);
            const float rect[6] = {hi_x, 0.0f, hi_z, lo_x, 0.0f, lo_z};
            entry[0] = (uint32_t)attr->object;
            memcpy(&entry[1], rect, sizeof(rect));
        }
    }
    return count;
}

void nmo_engine_prepare_shadow_mapping(nmo_engine_t *engine, nmo_engine_shadow_mapping_state_t *state)
{
    if (state == NULL) return;
    memset(state, 0, sizeof(*state));
    nmo_object_id_t id = eng_create_object(engine, NMO_CID_MATERIAL, "SimpleShadow Material");
    nmo_material_state_t *material = eng_material_mut(engine, id);
    if (material != NULL) {
        const float white[4] = {1.0f, 1.0f, 1.0f, 1.0f}, black[4] = {0.0f, 0.0f, 0.0f, 1.0f};
        memcpy(&material->emissive, white, sizeof(white));
        memcpy(&material->diffuse, white, sizeof(white));
        memcpy(&material->specular, black, sizeof(black));
        memcpy(&material->ambient, black, sizeof(black));
        material->address_mode = VXTEXTURE_ADDRESSCLAMP;
        material->texture_blend = VXTEXTUREBLEND_COPY;
    }
    state->words[0] = (uint32_t)id;
    state->words[1] = 0xFFFFFFFFu;
}

void nmo_engine_remove_shadow_mapping(nmo_engine_t *engine, const nmo_engine_shadow_mapping_state_t *state)
{
    if (state == NULL) return;
    uint32_t words[SHADOW_MAP_WORDS];
    memcpy(words, state->words, sizeof(words));
    int32_t count = (int32_t)words[SHADOW_MAP_COUNT];
    for (int32_t k = 0; k < count && k < SHADOW_MAP_FLOORS; k++) {
        shadow_map_off(engine, (nmo_object_id_t)shadow_map_entry(words, k)[0], (nmo_object_id_t)words[0]);
    }
}

void nmo_engine_update_shadow_mapping(nmo_engine_t *engine, nmo_object_id_t entity,
                                      const nmo_engine_shadow_mapping_params_t *params,
                                      nmo_engine_shadow_mapping_state_t *state)
{
    int32_t target = eng_entity_index(engine, entity);
    if (target < 0 || params == NULL || state == NULL) return;
    uint32_t old[SHADOW_MAP_WORDS];
    uint32_t *words = state->words;
    memcpy(old, words, sizeof(old));
    nmo_object_id_t material = (nmo_object_id_t)words[0];
    int32_t old_count = (int32_t)old[SHADOW_MAP_COUNT];
    old_count = old_count < 0 ? 0 : old_count > SHADOW_MAP_FLOORS ? SHADOW_MAP_FLOORS : old_count;
    nmo_object_id_t texture = params->texture;
    if ((uint32_t)texture != words[1]) {
        words[1] = (uint32_t)texture;
        eng_material_set_texture(engine, material, texture);
    }
    int32_t source_blend = params->source_blend, dest_blend = params->dest_blend;
    int32_t count = shadow_map_floors(engine, target, words, params->light, params->size);
    words[SHADOW_MAP_COUNT] = (uint32_t)count;
    for (int32_t k = 0; k < old_count; k++) {
        nmo_object_id_t floor = (nmo_object_id_t)shadow_map_entry(old, k)[0];
        bool kept = false;
        for (int32_t j = 0; j < count && !kept; j++) {
            kept = shadow_map_entry(words, j)[0] == (uint32_t)floor;
        }
        if (!kept) {
            shadow_map_off(engine, floor, material);
        }
    }
    for (int32_t k = 0; k < count; k++) {
        const uint32_t *entry = shadow_map_entry(words, k);
        nmo_object_id_t floor_id = (nmo_object_id_t)entry[0];
        int32_t floor = eng_entity_index(engine, floor_id);
        nmo_object_id_t mesh = nmo_engine_entity_mesh_id(engine, floor_id);
        eng_mesh_handle_t *copy = mesh != 0 ? eng_mesh_handle(engine, mesh) : NULL;
        if (copy == NULL || floor < 0) {
            continue;
        }
        int32_t channel = eng_mesh_channel(copy, material);
        if (channel < 0) {
            channel = eng_add_mesh_uv_channel(engine, copy, material);
            if (channel < 0) {
                continue;
            }
            eng_mesh_channel_set_blend(engine, copy, channel, source_blend, dest_blend);
        }
        float rect[6];
        memcpy(rect, &entry[1], sizeof(rect));
        size_t stride = 0;
        int32_t uv_count = 0;
        float *uvs = eng_mesh_uvs(engine, copy, channel, &stride, &uv_count);
        for (int32_t v = 0; uvs != NULL && v < uv_count; v++) {
            const nmo_vector_t *p = &copy->vertices[v].position;
            eng_vector_t from = {p->x, p->y, p->z}, local;
            eng_entity_inverse_transform(engine, target, &local, &from, floor);
            float *uv = (float *)((uint8_t *)uvs + (size_t)v * stride);
            uv[0] = (local.x - rect[3]) / (rect[0] - rect[3]);
            uv[1] = (local.z - rect[5]) / (rect[2] - rect[5]);
        }
        copy->version = eng_mesh_next_version(engine);
    }
}
/* A flare of TT_LensFlare, from a row of its Flares Array */
typedef struct lens_flare {
    float position;     /* along the line from the eye to the light: 0 the eye, 1 the light */
    float rotation;     /* how much it turns with its place on screen */
    float size[2];
    int16_t fade_in, fade_out; /* frames */
    float cos_limit;    /* shown while the light is within this cosine of the view's axis */
    int32_t state;      /* 0 off, 1 fading in, 2 fading out, 4 shown */
    float color[3];
    float alpha, target_alpha;
    float rect[4];      /* its part of the texture in pixels (left, top, right, bottom); all 0: all of it */
} lens_flare_t;

enum { LENS_FLARES, LENS_EACH_FRAME };

static lens_flare_t lens_flare_default(void)
{
    lens_flare_t flare;
    memset(&flare, 0, sizeof(flare));
    flare.position = 1.0f;
    flare.size[0] = flare.size[1] = 1.0f;
    flare.fade_in = flare.fade_out = 100;
    flare.color[0] = flare.color[1] = flare.color[2] = 1.0f;
    return flare;
}

static lens_flare_t *lens_flares(nmo_engine_block_t *b, int32_t *count)
{
    const eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &b->engine->nodes)[b->node];
    eng_param_t *param = eng_node_param(b->engine, node->first_local, node->local_count, LENS_FLARES);
    *count = param != NULL && eng_param_value(b->engine, param)->data != NULL ? (int32_t)(eng_param_value(b->engine, param)->size / sizeof(lens_flare_t)) : 0;
    return *count > 0 ? (lens_flare_t *)eng_param_value(b->engine, param)->data : NULL;
}

/* TT_LensFlare's post-render callback: the flares fade by whether the light is in view and not
   picked behind something, then draw as quads on a plane twice the near plane in front of the eye */
static void lens_flare_draw(nmo_engine_t *engine, nmo_object_id_t entity, int32_t node, bool transparent)
{
    (void)transparent;
    nmo_engine_block_t handle = {engine, node};
    nmo_engine_block_t *b = &handle;
    int32_t count = 0;
    lens_flare_t *flares = lens_flares(b, &count);
    int32_t light = eng_entity_index(engine, entity);
    int32_t camera = eng_entity_index(engine, eng_render_camera(engine));
    float near_plane = 0.0f, far_plane = 0.0f;
    if (flares == NULL || light < 0 || camera < 0 ||
        !eng_camera_planes(engine, eng_render_camera(engine), &near_plane, &far_plane)) {
        return;
    }
    float front = (float)(near_plane + 0.0099999998);
    eng_vector_t world = eng_entity_position(engine, light, -1), local;
    eng_entity_inverse_transform(engine, camera, &local, &world, -1);
    double length = sqrt((double)(local.x * local.x + local.z * local.z + local.y * local.y));
    float facing = (float)(1.0 / sqrt((double)(front * front)) * front * (local.z / length));
    eng_vector_t screen;
    eng_render_project(engine, &world, &screen);
    nmo_engine_pick_t pick;
    memset(&pick, 0, sizeof(pick));
    bool hit = nmo_engine_pick(engine, (int32_t)screen.x, (int32_t)screen.y, &pick);
    const eng_screen_mode_t *mode =
        &eng_screen_modes[eng_render_screen_mode(engine) >= 0 && eng_render_screen_mode(engine) < ENG_SCREEN_MODE_COUNT
                              ? eng_render_screen_mode(engine)
                              : 0];
    bool fade_in = false;
    if (!hit) {
        fade_in = !(screen.x <= 15.0f || (float)(mode->width - 15) <= screen.x || screen.y <= 15.0f);
    } else {
        eng_vector_t eye = eng_entity_position(engine, camera, -1);
        fade_in = sqrt((double)distance_squared(&eye, &world)) <= pick.distance;
    }
    if (fade_in) {
        for (int32_t i = 0; i < count; i++) {
            if (flares[i].state == 0 || (flares[i].state & 2) != 0) {
                if (flares[i].cos_limit < facing) {
                    flares[i].state = 1;
                }
            } else if (flares[i].cos_limit > facing) {
                flares[i].state = 2;
            }
        }
    } else {
        bool any = false;
        for (int32_t i = 0; i < count; i++) {
            if (flares[i].state != 0) {
                flares[i].state = 2;
                any = true;
            }
        }
        if (!any && hit) {
            return;
        }
    }
    const nmo_engine_toolbox_lens_flare_callbacks_t *const *cb =
        (const nmo_engine_toolbox_lens_flare_callbacks_t *const *)nmo_engine_block_state(b, 0);
    if (cb == NULL || *cb == NULL) {
        return;
    }
    const nmo_engine_toolbox_lens_flare_params_t params = (*cb)->read_params(b);
    const float multiplier[2] = {params.multiplier[0], params.multiplier[1]};
    nmo_object_id_t texture = params.texture;
    eng_texture_t *bitmap = texture != 0 ? eng_texture(engine, texture) : NULL;
    int32_t tw = 0, th = 0;
    float su = 1.0f, sv = 1.0f;
    if (bitmap != NULL && eng_bitmap_size(engine, bitmap, &tw, &th) && tw > 0 && th > 0) {
        su = (float)(1.0 / (double)tw);
        sv = (float)(1.0 / (double)th);
    }
    eng_vector_t *corners = (eng_vector_t *)eng_storage_calloc(engine->host_allocator, (size_t)count * 4u, sizeof(*corners));
    float (*uvs)[2] = (float (*)[2])eng_storage_calloc(engine->host_allocator, (size_t)count * 4u, sizeof(*uvs));
    uint32_t *colors = (uint32_t *)eng_storage_calloc(engine->host_allocator, (size_t)count, sizeof(*colors));
    int32_t quads = 0;
    const eng_matrix_t *eye = &eng_entity_at(engine, camera)->world;
    for (int32_t i = 0; corners != NULL && uvs != NULL && colors != NULL && i < count; i++) {
        lens_flare_t *f = &flares[i];
        if (f->state == 1) {
            f->alpha = (float)(f->target_alpha / (double)f->fade_in + f->alpha);
            if (f->alpha > f->target_alpha) {
                f->alpha = f->target_alpha;
                f->state = 4;
            }
        } else if (f->state == 2) {
            f->alpha = (float)(f->alpha - f->target_alpha / (double)f->fade_out);
            if (f->alpha < 0.0099999998f) {
                f->state = 0;
                f->alpha = 0.0f;
                continue;
            }
        } else if (f->state != 4) {
            continue;
        }
        float plane = front + front;
        float scale = plane / local.z;
        float x = f->position * local.x * scale, y = local.y * f->position * scale;
        float c = 1.0f, s = 0.0f;
        if (f->rotation != 0.0f) {
            double angle = (y + x) * f->rotation;
            c = (float)cos(angle);
            s = (float)sin(angle);
        }
        float sx = multiplier[0] * f->size[0], sy = multiplier[1] * f->size[1];
        float ax = sx * c, ay = sx * -s, bx = sy * s, by = c * sy;
        const eng_vector_t quad[4] = {{bx + (x - ax), by + (y - ay), plane},
                                      {bx + ax + x, by + ay + y, plane},
                                      {ax + x - bx, ay + y - by, plane},
                                      {x - ax - bx, y - ay - by, plane}};
        for (int k = 0; k < 4; k++) {
            eng_vector_transform(&corners[4 * quads + k], eye, &quad[k]);
        }
        float u0 = 0.0f, u1 = 1.0f, v0 = 0.0f, v1 = 1.0f;
        if (f->rect[0] != f->rect[2] && f->rect[3] != f->rect[1]) {
            u0 = su * f->rect[0];
            u1 = su * f->rect[2];
            v0 = sv * f->rect[1];
            v1 = sv * f->rect[3];
        }
        const float quad_uv[4][2] = {{u0, v0}, {u1, v0}, {u1, v1}, {u0, v1}};
        memcpy(uvs[4 * quads], quad_uv, sizeof(quad_uv));
        const nmo_color_t tone = {f->color[0], f->color[1], f->color[2], f->alpha};
        colors[quads++] = nmo_color_to_argb32_truncated(&tone);
    }
    if (quads > 0) {
        const nmo_engine_toolbox_lens_flare_blend_t blend = (*cb)->read_blend(b);
        eng_render_push_quads(engine, entity, corners, (const float (*)[2])uvs, colors, quads, texture,
                              blend.source_blend, blend.dest_blend);
    }
    eng_storage_free(engine->host_allocator, corners);
    eng_storage_free(engine->host_allocator, uvs);
    eng_storage_free(engine->host_allocator, colors);
}

/* The flares read from Flares Array: a row each, the columns that have the expected types */
void nmo_engine_block_read_lens_flares(nmo_engine_block_t *b, nmo_object_id_t array)
{
    nmo_engine_t *engine = b->engine;
    int32_t rows = nmo_engine_array_row_count(engine, array);
    int32_t held = 0;
    lens_flares(b, &held);
    if (rows != held) {
        lens_flare_t *made = rows > 0 ? (lens_flare_t *)eng_storage_calloc(engine->host_allocator, (size_t)rows, sizeof(*made)) : NULL;
        for (int32_t i = 0; made != NULL && i < rows; i++) {
            made[i] = lens_flare_default();
        }
        nmo_engine_block_set_local_value(b, LENS_FLARES, made, made != NULL ? (size_t)rows * sizeof(*made) : 0);
        eng_storage_free(engine->host_allocator, made);
    }
    int32_t count = 0;
    lens_flare_t *flares = lens_flares(b, &count);
    for (int32_t i = 0; i < count && i < rows; i++) {
        nmo_engine_cell_t cell;
        lens_flare_t *f = &flares[i];
        if (nmo_engine_array_column_type(engine, array, 0) == CKARRAYTYPE_PARAMETER &&
            nmo_guid_equals(nmo_engine_array_column_parameter_type(engine, array, 0), CKPGUID_RECT) &&
            nmo_engine_array_get_cell(engine, array, i, 0, &cell) == NMO_OK && cell.data != NULL && cell.size >= 16) {
            memcpy(f->rect, cell.data, sizeof(f->rect));
        }
        if (nmo_engine_array_column_type(engine, array, 1) == CKARRAYTYPE_FLOAT &&
            nmo_engine_array_get_cell(engine, array, i, 1, &cell) == NMO_OK) {
            memcpy(&f->position, &cell.value, sizeof(float));
        }
        if (nmo_guid_equals(nmo_engine_array_column_parameter_type(engine, array, 2), CKPGUID_COLOR) &&
            nmo_engine_array_get_cell(engine, array, i, 2, &cell) == NMO_OK && cell.data != NULL && cell.size >= 16) {
            float color[4];
            memcpy(color, cell.data, sizeof(color));
            f->color[0] = color[0], f->color[1] = color[1], f->color[2] = color[2];
            f->target_alpha = color[3];
        }
        if (nmo_guid_equals(nmo_engine_array_column_parameter_type(engine, array, 3), CKPGUID_2DVECTOR) &&
            nmo_engine_array_get_cell(engine, array, i, 3, &cell) == NMO_OK && cell.data != NULL && cell.size >= 8) {
            memcpy(f->size, cell.data, sizeof(f->size));
        }
        if (nmo_engine_array_column_type(engine, array, 4) == CKARRAYTYPE_FLOAT &&
            nmo_engine_array_get_cell(engine, array, i, 4, &cell) == NMO_OK) {
            memcpy(&f->rotation, &cell.value, sizeof(float));
        }
        if (nmo_engine_array_column_type(engine, array, 5) == CKARRAYTYPE_INT &&
            nmo_engine_array_get_cell(engine, array, i, 5, &cell) == NMO_OK) {
            f->fade_in = (int16_t)cell.value;
        }
        if (nmo_engine_array_column_type(engine, array, 6) == CKARRAYTYPE_INT &&
            nmo_engine_array_get_cell(engine, array, i, 6, &cell) == NMO_OK) {
            f->fade_out = (int16_t)cell.value;
        }
        if (nmo_guid_equals(nmo_engine_array_column_parameter_type(engine, array, 7), CKPGUID_ANGLE) &&
            nmo_engine_array_get_cell(engine, array, i, 7, &cell) == NMO_OK && cell.data != NULL && cell.size >= 4) {
            float angle = 0.0f;
            memcpy(&angle, cell.data, sizeof(angle));
            if (angle == 0.0f) {
                angle = 1.5700001f;
            }
            f->cos_limit = (float)cos((double)angle);
        }
    }
}

void nmo_engine_block_prepare_lens_flare(nmo_engine_block_t *b)
{
    lens_flare_t flare = lens_flare_default();
    nmo_engine_block_set_local_value(b, LENS_FLARES, &flare, sizeof(flare));
}

void nmo_engine_block_show_lens_flare(nmo_engine_block_t *b, nmo_object_id_t entity, bool show,
                                      const nmo_engine_toolbox_lens_flare_callbacks_t *callbacks)
{
    nmo_engine_t *engine = b->engine;
    if (show) {
        if (callbacks == NULL || callbacks->read_params == NULL || callbacks->read_blend == NULL) {
            return;
        }
        const nmo_engine_toolbox_lens_flare_callbacks_t **slot =
            (const nmo_engine_toolbox_lens_flare_callbacks_t **)nmo_engine_block_state(b, sizeof(*slot));
        if (slot != NULL) {
            *slot = callbacks;
        }
        eng_entity_callback_t callback = {entity, ENG_ENTITY_POST_RENDER, lens_flare_draw, b->node, true, NULL};
        eng_add_entity_callback(engine, &callback);
    } else {
        eng_remove_entity_callback(engine, entity, ENG_ENTITY_POST_RENDER, lens_flare_draw, b->node);
    }
}
