/**
 * @file sprites3d.c
 * @brief 3D sprites: their size, offset, material and mode, and the quad a
 *        frame turns to the eye and draws (CKSprite3D).
 */

#include "../../engine_internal.h"
#include "sprite3d.h"
#include "../material/material.h"
#include "../../render/context/context.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "type/nmo_type_query.h"
#include "format/nmo_chunk_api.h"
#include "object/nmo_statesave_ids.h"

#include "object/builtin/nmo_sprite3d_schemas.h"
#include "object/nmo_class_ids.h"
#include "type/nmo_object_guids.h"

#include <math.h>
#include <string.h>

const nmo_sprite3d_state_t *eng_sprite3d(const nmo_engine_t *engine, nmo_object_id_t id)
{
    return nmo_world_get(engine->world, id, NMO_CID_SPRITE3D);
}

nmo_sprite3d_state_t *eng_sprite3d_mut(nmo_engine_t *engine, nmo_object_id_t id)
{
    nmo_sprite3d_state_t *sprite = eng_world_layer_mut(engine->world, id, NMO_CID_SPRITE3D);
    if (sprite != NULL) sprite->has_data = 1; /* RCKSprite3D::Save writes it unconditionally */
    return sprite;
}

nmo_object_id_t eng_sprite3d_material(const nmo_engine_t *engine, nmo_object_id_t id)
{
    const nmo_sprite3d_state_t *sprite = eng_sprite3d(engine, id);
    return sprite != NULL ? nmo_world_ref(engine->world, id, &sprite->material) : 0;
}

bool eng_sprite3d_set_material(nmo_engine_t *engine, nmo_object_id_t id, nmo_object_id_t material)
{
    nmo_sprite3d_state_t *sprite = eng_sprite3d_mut(engine, id);
    if (sprite == NULL) return false;
    nmo_ref_t ref = nmo_ref_from_id(0);
    sprite->material = material != 0 && nmo_world_ref_to(engine->world, id, material, &ref)
        ? ref : nmo_ref_from_id(0);
    return true;
}

bool eng_sprite3d_set_size(nmo_engine_t *engine, nmo_object_id_t id, nmo_vector2_t size)
{
    nmo_sprite3d_state_t *sprite = eng_sprite3d_mut(engine, id);
    if (sprite == NULL) return false;
    nmo_sprite3d_state_set_size(sprite, size);
    return true;
}

bool nmo_engine_sprite3d_get(nmo_engine_t *engine, nmo_object_id_t id,
                             nmo_vector2_t *out_size, nmo_object_id_t *out_material)
{
    const nmo_sprite3d_state_t *sprite = engine != NULL ? eng_sprite3d(engine, id) : NULL;
    if (sprite == NULL) return false;
    if (out_size != NULL) *out_size = nmo_sprite3d_state_size(sprite);
    if (out_material != NULL) *out_material = eng_sprite3d_material(engine, id);
    return true;
}

bool nmo_engine_sprite3d_set_size(nmo_engine_t *engine, nmo_object_id_t id, nmo_vector2_t size)
{
    return engine != NULL && eng_sprite3d_set_size(engine, id, size);
}

nmo_object_id_t nmo_engine_sprite3d_create(nmo_engine_t *engine, const char *name)
{
    return engine != NULL ? eng_create_object(engine, NMO_CID_SPRITE3D, name) : 0;
}

bool nmo_engine_sprite3d_set_material(nmo_engine_t *engine, nmo_object_id_t id,
    nmo_object_id_t material)
{
    return engine != NULL && eng_sprite3d_set_material(engine, id, material);
}

/* CKSprite3D::SetOffset: the box keeps its size around the new offset. */
bool eng_sprite3d_set_offset(nmo_engine_t *engine, nmo_object_id_t id, nmo_vector2_t offset)
{
    nmo_sprite3d_state_t *sprite = eng_sprite3d_mut(engine, id);
    if (sprite == NULL) return false;
    nmo_sprite3d_state_set_offset(sprite, offset);
    return true;
}

/* ============================================================================
 * 3D sprites
 * ============================================================================ */

static void eng_normalize3(float v[3])
{
    float length = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (length > 0.0f) {
        v[0] /= length, v[1] /= length, v[2] /= length;
    }
}

/*
 * RCKSprite3D: UpdateOrientation (a billboard takes the camera's axes, an X or
 * Y rotating one turns about that axis toward it), then FillBatch: the quad
 * along the world X and Y axes times the sprite's size, from its offset, in
 * its UV rectangle, with its material's diffuse color (CallSprite3DBatches).
 */
/* The sprite's quad in the world, oriented as UpdateOrientation turns it toward `camera` */
void eng_sprite3d_corners(const nmo_sprite3d_state_t *state, const eng_entity_t *entity, const float camera[16],
                          float corners[4][3])
{
    float x[3] = {entity->world.m[0][0], entity->world.m[0][1], entity->world.m[0][2]};
    float y[3] = {entity->world.m[1][0], entity->world.m[1][1], entity->world.m[1][2]};
    if (camera != NULL && state->mode == VXSPRITE3D_BILLBOARD) {
        memcpy(x, &camera[0], sizeof(x));
        memcpy(y, &camera[4], sizeof(y));
    } else if (camera != NULL && state->mode == VXSPRITE3D_XROTATE) {
        float z[3] = {0.0f, -camera[6], camera[5]};
        eng_normalize3(z);
        x[0] = 1.0f, x[1] = 0.0f, x[2] = 0.0f;
        y[0] = 0.0f, y[1] = z[2], y[2] = -z[1];
        eng_normalize3(y);
    } else if (camera != NULL && state->mode == VXSPRITE3D_YROTATE) {
        x[0] = camera[10], x[1] = 0.0f, x[2] = -camera[8];
        eng_normalize3(x);
        y[0] = 0.0f, y[1] = 1.0f, y[2] = 0.0f;
    }
    const nmo_vector2_t size = nmo_sprite3d_state_size(state);
    float width = size.x, height = size.y;
    float ox = (state->offset.x - 1.0f) * 0.5f, oy = (state->offset.y - 1.0f) * 0.5f;
    float base[3];
    for (int c = 0; c < 3; c++) {
        x[c] *= width;
        y[c] *= height;
        base[c] = entity->world.m[3][c] + x[c] * ox + y[c] * oy;
        corners[0][c] = base[c];
        corners[1][c] = base[c] + y[c];
        corners[2][c] = base[c] + y[c] + x[c];
        corners[3][c] = base[c] + x[c];
    }
}

bool eng_draw_sprite3d(nmo_engine_t *engine, const eng_entity_t *entity, const float camera[16])
{
    const nmo_sprite3d_state_t *state = eng_sprite3d(engine, entity->id);
    if (state == NULL) return false;
    nmo_object_id_t material_id = eng_sprite3d_material(engine, entity->id);
    const nmo_material_state_t *material = eng_material(engine, material_id);
    if (material == NULL) {
        return true; /* only a sprite with a material joins a batch */
    }
    float corners[4][3];
    eng_sprite3d_corners(state, entity, camera, corners);
    const nmo_rect_t *uv = &state->uv_rect;
    const float uvs[4][2] = {{uv->left, uv->bottom}, {uv->left, uv->top}, {uv->right, uv->top},
                             {uv->right, uv->bottom}};
    uint32_t color = nmo_color_to_argb32(&material->diffuse);
    int32_t first = (int32_t)eng_render_vertex_count(engine);
    static const int order[6] = {0, 1, 2, 0, 2, 3};
    for (int k = 0; k < 6; k++) {
        nmo_engine_vertex_t *vertex = NULL;
        if (!((vertex = eng_render_push_vertex(engine)) != NULL)) {
            return false;
        }
        const float *p = corners[order[k]];
        *vertex = (nmo_engine_vertex_t){p[0], p[1], p[2], uvs[order[k]][0], uvs[order[k]][1], color, 0.0f, 0.0f, 0.0f};
    }
    nmo_engine_draw_t *draw = eng_render_push(engine);
    if (draw == NULL) {
        return false;
    }
    memset(draw, 0, sizeof(*draw));
    draw->kind = NMO_ENGINE_DRAW_SPRITE3D;
    draw->object = entity->id;
    draw->material = material_id;
    draw->texture = eng_material_texture(engine, material_id);
    draw->first_vertex = first;
    draw->vertex_count = 6;
    draw->transparent = material->alpha_blend;
    draw->world[0] = draw->world[5] = draw->world[10] = draw->world[15] = 1.0f;
    memcpy(&draw->world[12], entity->world.m[3], 3u * sizeof(float));
    return true;
}

void nmo_engine_sprite3d_set_mode(nmo_engine_t *engine, nmo_object_id_t id, uint32_t mode)
{
    nmo_sprite3d_state_t *sprite = engine != NULL ? eng_sprite3d_mut(engine, id) : NULL;
    if (sprite != NULL) sprite->mode = mode;
}

bool nmo_engine_sprite3d_exists(nmo_engine_t *engine, nmo_object_id_t id)
{
    return engine != NULL && eng_sprite3d(engine, id) != NULL;
}

/* A 3D sprite's members in a saved object state (RCKSprite3D::Load reads them back) */
typedef struct sprite3d_saved {
    uint32_t mode;
    nmo_vector2_t box_min, box_max, offset;
    nmo_rect_t uv_rect;
    nmo_object_id_t material; /* 0 for none */
} sprite3d_saved_t;

static void save_sprite3d(const nmo_sprite3d_state_t *sprite, nmo_object_id_t material,
                          sprite3d_saved_t *saved)
{
    *saved = (sprite3d_saved_t){.mode = sprite->mode, .box_min = sprite->box_min,
        .box_max = sprite->box_max, .offset = sprite->offset, .uv_rect = sprite->uv_rect,
        .material = material};
}

static nmo_status_t sprite3d_capture(nmo_engine_t *engine, nmo_object_id_t id, void *saved)
{
    const nmo_sprite3d_state_t *sprite = eng_sprite3d(engine, id);
    if (sprite == NULL) return NMO_ERR_NOT_FOUND;
    save_sprite3d(sprite, eng_sprite3d_material(engine, id), saved);
    return NMO_OK;
}

static nmo_status_t sprite3d_read(nmo_engine_t *engine, const eng_state_source_t *source, void *saved)
{
    const nmo_sprite3d_state_t *sprite = eng_state_source_ancestor(engine, source, CKPGUID_SPRITE3D);
    if (sprite == NULL || nmo_chunk_seek_identifier(source->chunk, CK_STATESAVE_SPRITE3DDATA) != NMO_OK) {
        return NMO_ERR_NOT_FOUND;
    }
    save_sprite3d(sprite, eng_state_source_ref(source, &sprite->material), saved);
    return NMO_OK;
}

static void sprite3d_apply(nmo_engine_t *engine, nmo_object_id_t id, const void *data)
{
    const sprite3d_saved_t *saved = data;
    nmo_sprite3d_state_t *sprite = eng_sprite3d_mut(engine, id);
    if (sprite == NULL) return;
    sprite->mode = saved->mode;
    sprite->box_min = saved->box_min;
    sprite->box_max = saved->box_max;
    sprite->offset = saved->offset;
    sprite->uv_rect = saved->uv_rect;
    eng_sprite3d_set_material(engine, id, saved->material);
}

/* RCKSprite3D::PrepareDependencies: its material */
static void sprite3d_prepare_dependencies(nmo_engine_t *engine, eng_copy_prepare_t *prepare,
                                          nmo_object_id_t id, nmo_class_id_t class_id)
{
    (void)class_id;
    const nmo_sprite3d_state_t *sprite = eng_sprite3d(engine, id);
    if (sprite != NULL && (eng_copy_prepare_dependencies(prepare, NMO_CID_SPRITE3D) & 1u)) {
        eng_copy_prepare_ref(prepare, &sprite->material);
    }
}

/* RCKSprite3D::Copy and RemapDependencies: the copy's state is the original's (the world copied
   it), and its material the original's material's copy when there is one */
static void sprite3d_remap_dependencies(nmo_engine_t *engine, nmo_object_id_t original,
                                        nmo_object_id_t copy, const eng_copy_t *set)
{
    if (eng_sprite3d(engine, original) == NULL) return;
    eng_sprite3d_set_material(engine, copy, eng_copy_remap(set, eng_sprite3d_material(engine, original), true));
}

/* A 3D sprite's quad, flat in its own space */
static bool sprite3d_local_box(nmo_engine_t *engine, nmo_object_id_t id, nmo_vector_t *min, nmo_vector_t *max)
{
    const nmo_sprite3d_state_t *sprite = eng_sprite3d(engine, id);
    if (sprite == NULL) return false;
    *min = (nmo_vector_t){sprite->box_min.x, sprite->box_min.y, 0};
    *max = (nmo_vector_t){sprite->box_max.x, sprite->box_max.y, 0};
    return true;
}

static nmo_status_t sprite3d_export_ic(
    const nmo_engine_t *engine,
    nmo_object_id_t id,
    nmo_class_id_t class_id,
    const void *data,
    void *dst_state,
    uint32_t *io_save_flags,
    const eng_export_context_t *ctx)
{
    (void)engine;
    (void)id;
    (void)class_id;
    const sprite3d_saved_t *saved = (const sprite3d_saved_t *)data;
    nmo_sprite3d_state_t *dst = (nmo_sprite3d_state_t *)dst_state;
    dst->mode = saved->mode;
    dst->box_min = saved->box_min;
    dst->box_max = saved->box_max;
    dst->offset = saved->offset;
    dst->uv_rect = saved->uv_rect;
    dst->has_raw_half_size = 0u;
    dst->has_data = 1u;
    nmo_object_id_t mapped_mat = saved->material != 0u
        ? ctx->map_id(ctx->user, saved->material)
        : NMO_OBJECT_ID_NONE;
    dst->material = nmo_ref_from_id(mapped_mat);
    *io_save_flags |= CK_STATESAVE_SPRITE3DONLY;
    return NMO_OK;
}

static void sprite3d_export_dependencies(
    const nmo_engine_t *engine,
    nmo_object_id_t id,
    nmo_class_id_t class_id,
    const eng_export_dep_collector_t *deps)
{
    (void)class_id;
    if ((deps->class_mask(deps->user, NMO_CID_SPRITE3D) & 1u) == 0u) {
        return;
    }
    deps->add_id(deps->user, eng_sprite3d_material(engine, id));
}

const eng_object_kind_t eng_sprite3d_kind = {
    .name = "3d sprite",
    .class_id = NMO_CID_SPRITE3D,
    .saved_size = sizeof(sprite3d_saved_t),
    .capture = sprite3d_capture,
    .read = sprite3d_read,
    .apply = sprite3d_apply,
    .prepare_dependencies = sprite3d_prepare_dependencies,
    .remap_dependencies = sprite3d_remap_dependencies,
    .local_box = sprite3d_local_box,
    .export_ic = sprite3d_export_ic,
    .export_dependencies = sprite3d_export_dependencies,
};
