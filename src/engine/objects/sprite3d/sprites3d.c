/**
 * @file sprites3d.c
 * @brief 3D sprites: their size, offset, material and mode, and the quad a
 *        frame turns to the eye and draws (CKSprite3D).
 */

#include "../../engine_internal.h"
#include "../../kernel/graph/block_util.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "type/nmo_type_query.h"
#include "format/nmo_chunk_api.h"
#include "object/nmo_statesave_ids.h"

#include "object/builtin/nmo_sprite3d_schemas.h"
#include "object/nmo_class_ids.h"
#include "type/nmo_object_guids.h"

#include <math.h>
#include <string.h>

void eng_sprite3d_from_state(const nmo_engine_t *engine, nmo_object_id_t id,
    const nmo_sprite3d_state_t *state, eng_sprite3d_t *out)
{
    *out = (eng_sprite3d_t){.id=id, .material=state->has_data ? eng_object_ref(engine,id,&state->material) : 0,
        .mode=state->mode, .offset=state->offset, .uv_rect=state->uv_rect,
        .min={(state->offset.x-1)*state->half_width, (state->offset.y-1)*state->half_height},
        .max={(state->offset.x+1)*state->half_width, (state->offset.y+1)*state->half_height}};
}

eng_sprite3d_t *eng_sprite3d(nmo_engine_t *engine, nmo_object_id_t id)
{
    if (eng_map_get(&engine->destroyed,id) >= 0) return NULL;
    const nmo_sprite3d_state_t *state = nmo_world_get(engine->world, id, NMO_CID_SPRITE3D);
    if (state == NULL) return NULL;
    int32_t index = eng_map_get(&engine->sprites3d.sprite_3d_map,id);
    if (index >= 0) return &engine->sprites3d.sprites_3d.data[index];
    eng_sprite3d_t *sprite = NULL;
    index = (int32_t)engine->sprites3d.sprites_3d.count;
    if (!ENG_RUNTIME_PUSH(engine, engine->sprites3d.sprites_3d,sprite)) return NULL;
    if (!eng_map_put(&engine->sprites3d.sprite_3d_map,id,index)) {
        engine->sprites3d.sprites_3d.count--;
        return NULL;
    }
    eng_sprite3d_from_state(engine,id,state,sprite);
    return sprite;
}

bool eng_sprite3d_set_size(nmo_engine_t *engine, nmo_object_id_t id, nmo_vector2_t size)
{
    eng_sprite3d_t *sprite = eng_sprite3d(engine,id);
    if (sprite == NULL) return false;
    float half_width = size.x*.5f, half_height = size.y*.5f;
    sprite->min = (nmo_vector2_t){(sprite->offset.x-1)*half_width, (sprite->offset.y-1)*half_height};
    sprite->max = (nmo_vector2_t){(sprite->offset.x+1)*half_width, (sprite->offset.y+1)*half_height};
    return true;
}

bool nmo_engine_sprite3d_get(nmo_engine_t *engine, nmo_object_id_t id,
                             nmo_vector2_t *out_size, nmo_object_id_t *out_material)
{
    const eng_sprite3d_t *sprite = engine != NULL ? eng_sprite3d(engine, id) : NULL;
    if (sprite == NULL) return false;
    if (out_size != NULL) {
        *out_size = (nmo_vector2_t){sprite->max.x - sprite->min.x,
                                    sprite->max.y - sprite->min.y};
    }
    if (out_material != NULL) *out_material = sprite->material;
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
    eng_sprite3d_t *sprite = engine != NULL ? eng_sprite3d(engine, id) : NULL;
    if (sprite == NULL) return false;
    sprite->material = material;
    return true;
}

/* CKSprite3D::SetOffset: the box keeps its size around the new offset. */
bool eng_sprite3d_set_offset(nmo_engine_t *engine, nmo_object_id_t id, nmo_vector2_t offset)
{
    eng_sprite3d_t *sprite = eng_sprite3d(engine, id);
    if (sprite == NULL) {
        return false;
    }
    float half_width = (sprite->max.x - sprite->min.x) * 0.5f;
    float half_height = (sprite->max.y - sprite->min.y) * 0.5f;
    sprite->offset = offset;
    sprite->min = (nmo_vector2_t){(offset.x - 1.0f) * half_width, (offset.y - 1.0f) * half_height};
    sprite->max = (nmo_vector2_t){(offset.x + 1.0f) * half_width, (offset.y + 1.0f) * half_height};
    return true;
}

static void eng_copy_sprite3d(nmo_engine_t *engine, nmo_object_id_t source, nmo_object_id_t target,
    const nmo_object_id_t *originals, const nmo_object_id_t *copies, size_t count)
{
    const eng_sprite3d_t *sprite = eng_sprite3d(engine,source);
    if (sprite == NULL) return;
    eng_sprite3d_t saved = *sprite;
    eng_sprite3d_t *copy = eng_sprite3d(engine,target);
    if (copy == NULL) return;
    *copy = saved; copy->id = target;
    for (size_t i = 0; i < count; i++) if (copy->material == originals[i]) { copy->material = copies[i]; break; }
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
void eng_sprite3d_corners(const eng_sprite3d_t *state, const eng_entity_t *entity, const float camera[16],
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
    float width = state->max.x-state->min.x, height = state->max.y-state->min.y;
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
    const eng_sprite3d_t *state = eng_sprite3d(engine,entity->id);
    if (state == NULL) return false;
    nmo_object_id_t material_id = state->material;
    eng_material_t *material = material_id != 0 && eng_map_get(&engine->destroyed,material_id) < 0
        ? eng_material(engine, material_id) : NULL;
    if (material == NULL) {
        return true; /* only a sprite with a material joins a batch */
    }
    float corners[4][3];
    eng_sprite3d_corners(state, entity, camera, corners);
    const nmo_rect_t *uv = &state->uv_rect;
    const float uvs[4][2] = {{uv->left, uv->bottom}, {uv->left, uv->top}, {uv->right, uv->top},
                             {uv->right, uv->bottom}};
    uint32_t color = eng_color_argb(material->desc.diffuse);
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
    draw->texture = material->desc.texture;
    draw->first_vertex = first;
    draw->vertex_count = 6;
    draw->transparent = material->desc.alpha_blend;
    draw->world[0] = draw->world[5] = draw->world[10] = draw->world[15] = 1.0f;
    memcpy(&draw->world[12], entity->world.m[3], 3u * sizeof(float));
    return true;
}

void nmo_engine_sprite3d_set_mode(nmo_engine_t *engine, nmo_object_id_t id, uint32_t mode)
{
    eng_sprite3d_t *sprite = eng_sprite3d(engine, id);
    if (sprite != NULL) {
        sprite->mode = mode;
    }
}

bool nmo_engine_sprite3d_exists(nmo_engine_t *engine, nmo_object_id_t id)
{
    return eng_sprite3d(engine, id) != NULL;
}

/* A 3D sprite's members in a saved object state */
static nmo_status_t sprite3d_capture(nmo_engine_t *engine, nmo_object_id_t id, void *saved)
{
    const eng_sprite3d_t *sprite = eng_sprite3d(engine, id);
    if (sprite == NULL) return NMO_ERR_NOT_FOUND;
    *(eng_sprite3d_t *)saved = *sprite;
    return NMO_OK;
}

static nmo_status_t sprite3d_read(nmo_engine_t *engine, const eng_state_source_t *source, void *saved)
{
    const nmo_sprite3d_state_t *sprite = eng_state_source_ancestor(engine, source, CKPGUID_SPRITE3D);
    if (sprite == NULL || nmo_chunk_seek_identifier(source->chunk, CK_STATESAVE_SPRITE3DDATA) != NMO_OK) {
        return NMO_ERR_NOT_FOUND;
    }
    eng_sprite3d_from_state(engine, source->id, sprite, saved);
    return NMO_OK;
}

static void sprite3d_apply(nmo_engine_t *engine, nmo_object_id_t id, const void *saved)
{
    eng_sprite3d_t *sprite = eng_sprite3d(engine, id);
    if (sprite != NULL) *sprite = *(const eng_sprite3d_t *)saved;
}

/* RCKSprite3D::PrepareDependencies: its material */
static void sprite3d_prepare_dependencies(nmo_engine_t *engine, eng_copy_prepare_t *prepare,
                                          nmo_object_id_t id, nmo_object_t *object)
{
    (void)id;
    const nmo_sprite3d_state_t *sprite =
        nmo_type_query_object_get_ancestor_state_by_guid(engine->types, object, CKPGUID_SPRITE3D);
    if (sprite != NULL && (eng_copy_prepare_dependencies(prepare, NMO_CID_SPRITE3D) & 1u)) {
        eng_copy_prepare_ref(prepare, &sprite->material);
    }
}

static nmo_status_t sprite3d_copy(nmo_engine_t *engine, nmo_object_id_t original, nmo_object_id_t copy,
                                 const eng_copy_t *set)
{
    eng_copy_sprite3d(engine, original, copy, set->originals, set->copies, set->count);
    return NMO_OK;
}

/* A 3D sprite's quad, flat in its own space */
static bool sprite3d_local_box(nmo_engine_t *engine, nmo_object_id_t id, nmo_vector_t *min, nmo_vector_t *max)
{
    const eng_sprite3d_t *sprite = eng_sprite3d(engine, id);
    if (sprite == NULL) return false;
    *min = (nmo_vector_t){sprite->min.x, sprite->min.y, 0};
    *max = (nmo_vector_t){sprite->max.x, sprite->max.y, 0};
    return true;
}

const eng_object_kind_t eng_sprite3d_kind = {
    .name = "3d sprite",
    .class_id = NMO_CID_SPRITE3D,
    .saved_size = sizeof(eng_sprite3d_t),
    .capture = sprite3d_capture,
    .read = sprite3d_read,
    .apply = sprite3d_apply,
    .prepare_dependencies = sprite3d_prepare_dependencies,
    .copy = sprite3d_copy,
    .local_box = sprite3d_local_box,
};

static void sprites3d_init(nmo_engine_t *engine, void *manager_state)
{
    (void)manager_state;
    engine->sprites3d.sprite_3d_map.allocator = engine->region_storage;
}

static void free_sprites3d(nmo_engine_t *engine, void *manager_state)
{
    (void)manager_state;
    eng_storage_free(engine->region_storage, engine->sprites3d.sprites_3d.data);
    eng_map_release(&engine->sprites3d.sprite_3d_map);
}

const eng_manager_desc_t eng_sprites3d_desc = {
    .name = "3d sprites",
    .init = sprites3d_init,
    .destroy = free_sprites3d,
};
