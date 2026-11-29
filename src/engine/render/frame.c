/**
 * @file frame.c
 * @brief The render state the blocks change, and the frame a host draws.
 *
 * Objects start shown or hidden as the file has them and keep the changes
 * blocks make (CKObject::Show). nmo_engine_render_frame() walks the scene as
 * CKRenderedScene::Draw does (CK2_3D.dll, after Ballanced's reimplementation):
 * the background 2D entities, the 3D entities of the level scene, the
 * foreground 2D entities, each 2D tree in Z order with its extents clipped to
 * the render context (CK2dEntity::UpdateExtents).
 */

#include "render_internal.h"

#include "object/builtin/nmo_camera_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/builtin/nmo_object_schemas.h"
#include "object/nmo_class_ids.h"
#include "type/nmo_object_guids.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* CK_OBJECT_SHOWOPTION */
#define SHOW_SHOW 1
#define SHOW_HIERARCHICAL_HIDE 2

void eng_free_render(nmo_engine_t *engine)
{
    eng_render_t *render = &engine->render;
    for (size_t i = 0; i < render->custom_effect_ports.count; i++) {
        eng_storage_free(engine->region_storage, (char *)render->custom_effect_ports.data[i].name);
    }
    eng_storage_free(engine->region_storage, render->custom_effect_ports.data);
    eng_map_release(&render->shown);
    eng_storage_free(engine->region_storage, render->materials.data);
    eng_map_release(&render->material_map);
    eng_storage_free(engine->region_storage, render->entities_2d.data);
    eng_map_release(&render->entity_2d_map);
    eng_storage_free(engine->region_storage, render->lights.data);
    eng_map_release(&render->light_map);
    for (size_t i = 0; i < render->sprite_texts.count; i++) {
        eng_storage_free(engine->region_storage, render->sprite_texts.data[i].text);
    }
    eng_storage_free(engine->region_storage, render->sprite_texts.data);
    eng_storage_free(engine->region_storage, render->sprites_3d.data);
    eng_map_release(&render->sprite_3d_map);
    for (size_t i = 0; i < render->images.count; i++) {
        eng_storage_free(engine->region_storage, render->images.data[i].rgba);
    }
    eng_storage_free(engine->region_storage, render->images.data);
    for (size_t i = 0; i < render->user_mipmaps.count; i++) {
        eng_storage_free(engine->region_storage, render->user_mipmaps.data[i].rgba);
    }
    eng_storage_free(engine->region_storage, render->user_mipmaps.data);
    for (size_t i = 0; i < render->cube_faces.count; i++) {
        eng_storage_free(engine->region_storage, render->cube_faces.data[i].rgba);
    }
    eng_storage_free(engine->region_storage, render->cube_faces.data);
    for (size_t i = 0; i < render->meshes.count; i++) {
        eng_mesh_t *mesh = &render->meshes.data[i];
        eng_storage_free(engine->region_storage, mesh->vertices);
        eng_storage_free(engine->region_storage, mesh->colors);
        eng_storage_free(engine->region_storage, mesh->speculars);
        eng_storage_free(engine->region_storage, mesh->indices);
        eng_storage_free(engine->region_storage, mesh->faces);
        eng_storage_free(engine->region_storage, mesh->materials);
    }
    eng_storage_free(engine->region_storage, render->meshes.data);
    for (size_t i = 0; i < render->mesh_copies.count; i++) {
        eng_release_mesh_copy(&render->mesh_copies.data[i]);
    }
    eng_storage_free(engine->region_storage, render->mesh_copies.data);
    eng_storage_free(engine->region_storage, render->camera_states.data);
    eng_storage_free(engine->region_storage, render->camera_targets.data);
    eng_storage_free(engine->region_storage, render->vertices.data);
    eng_storage_free(engine->region_storage, render->draws.data);
    eng_storage_free(engine->region_storage, render->frame_lights.data);
    eng_storage_free(engine->region_storage, render->env_maps.data);
    eng_storage_free(engine->region_storage, render->passes.data);
    eng_storage_free(engine->region_storage, render->pass_firsts.data);
    eng_storage_free(engine->region_storage, render->view_requests.data);
    eng_storage_free(engine->region_storage, render->copy_requests.data);
    eng_storage_free(engine->region_storage, render->copies.data);
    eng_storage_free(engine->region_storage, render->views.data);
    eng_storage_free(engine->region_storage, render->view_firsts.data);
    eng_storage_free(engine->region_storage, render->entity_callbacks.data);
    eng_storage_free(engine->region_storage, render->transparents.data);
}

eng_mesh_t *eng_render_mesh(nmo_engine_t *engine, nmo_object_id_t id)
{
    for (size_t i = 0; id != 0 && i < engine->render.meshes.count; i++) {
        if (engine->render.meshes.data[i].id == id) {
            return &engine->render.meshes.data[i];
        }
    }
    return NULL;
}

nmo_engine_draw_t *eng_render_push(nmo_engine_t *engine)
{
    nmo_engine_draw_t *draw = NULL;
    if (!ENG_RUNTIME_PUSH(engine, engine->render.draws, draw)) {
        return NULL;
    }
    draw->stencil = engine->render.stencil;
    return draw;
}

eng_render_t *eng_render_settings(nmo_engine_t *engine)
{
    eng_render_t *render = &engine->render;
    if (!render->settings_set) {
        render->settings_set = true;
        render->render_options = CK_RENDER_DEFAULTSETTINGS;
        render->shading = 2; /* GouraudShading */
        render->use_textures = true;
        render->wireframe_layer = false;
    }
    return render;
}

nmo_object_id_t eng_object_ref(const nmo_engine_t *engine, nmo_object_id_t owner,
                               const nmo_ref_t *ref)
{
    nmo_object_id_t local = nmo_ref_runtime_id(ref);
    if (local == 0) {
        return 0;
    }
    nmo_object_id_t id = eng_module_id(eng_module_of(engine, owner, NULL), local);
    return eng_find_object(engine, id) != NULL && eng_map_get(&engine->destroyed, id) < 0 ? id : 0;
}

void eng_color_floats(uint32_t argb, float out[4])
{
    out[0] = (float)((argb >> 16) & 0xFFu) / 255.0f;
    out[1] = (float)((argb >> 8) & 0xFFu) / 255.0f;
    out[2] = (float)(argb & 0xFFu) / 255.0f;
    out[3] = (float)(argb >> 24) / 255.0f;
}

uint32_t eng_color_argb(const float c[4])
{
    uint32_t argb = 0;
    for (int i = 0; i < 4; i++) {
        float v = c[i] < 0.0f ? 0.0f : c[i] > 1.0f ? 1.0f : c[i];
        uint32_t byte = (uint32_t)(v * 255.0f + 0.5f);
        argb |= byte << (i == 3 ? 24 : 16 - 8 * i);
    }
    return argb;
}

/* ============================================================================
 * Showing and hiding
 * ============================================================================ */

/* CKObject's VISIBLE and HIERACHICALHIDE flags, as Show left them or the file has them */
int32_t eng_object_flags(const nmo_engine_t *engine, nmo_object_id_t id)
{
    int32_t shown = eng_map_get(&engine->render.shown, id);
    if (shown >= 0) {
        return shown;
    }
    nmo_object_t *object = eng_find_object(engine, id);
    const nmo_object_state_t *state =
        object != NULL ? (const nmo_object_state_t *)nmo_object_get_state(object) : NULL;
    if (state == NULL) {
        return OBJECT_VISIBLE;
    }
    if (state->visibility_flags & NMO_CKOBJECT_HIERARCHICAL) {
        return OBJECT_HIERARCHICAL_HIDE;
    }
    return (state->visibility_flags & NMO_CKOBJECT_VISIBLE) ? OBJECT_VISIBLE : 0;
}

void eng_show(nmo_engine_t *engine, nmo_object_id_t id, int32_t show)
{
    if (id == 0) {
        return;
    }
    int32_t flags = show == SHOW_SHOW ? OBJECT_VISIBLE
                    : show == SHOW_HIERARCHICAL_HIDE ? OBJECT_HIERARCHICAL_HIDE
                                                     : 0;
    eng_map_put(&engine->render.shown, id, flags);
    nmo_object_t *object = eng_find_object(engine, id);
    if (object != NULL && nmo_object_get_class_id(object) == NMO_CID_GROUP) {
        int32_t count = nmo_engine_group_count(engine, id);
        for (int32_t i = 0; i < count; i++) {
            nmo_object_id_t member = nmo_engine_group_object(engine, id, i);
            if (member != id) {
                eng_show(engine, member, show);
            }
        }
    }
}

int32_t eng_object_visibility(const nmo_engine_t *engine, nmo_object_id_t id)
{
    return eng_object_flags(engine, id);
}

void eng_set_object_visibility(nmo_engine_t *engine, nmo_object_id_t id, int32_t flags)
{
    eng_map_put(&engine->render.shown, id, flags & (OBJECT_VISIBLE | OBJECT_HIERARCHICAL_HIDE));
}

bool nmo_engine_object_is_visible(const nmo_engine_t *engine, nmo_object_id_t id)
{
    return engine != NULL && (eng_object_flags(engine, id) & OBJECT_VISIBLE) != 0;
}

int32_t nmo_engine_screen_mode_count(void)
{
    return ENG_SCREEN_MODE_COUNT;
}

bool nmo_engine_screen_mode_info(int32_t mode, int32_t *out_width, int32_t *out_height,
                                 int32_t *out_bpp)
{
    if (mode < 0 || mode >= ENG_SCREEN_MODE_COUNT) {
        return false;
    }
    if (out_width != NULL) {
        *out_width = eng_screen_modes[mode].width;
    }
    if (out_height != NULL) {
        *out_height = eng_screen_modes[mode].height;
    }
    if (out_bpp != NULL) {
        *out_bpp = eng_screen_modes[mode].bpp;
    }
    return true;
}

nmo_status_t nmo_engine_set_player_render_size(nmo_engine_t *engine, int32_t width, int32_t height)
{
    if (!engine || width < 0 || height < 0 || (width == 0) != (height == 0)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    engine->render.player_size = (eng_render_size_t){width, height};
    return NMO_OK;
}

void nmo_engine_retain_player_view(nmo_engine_t *engine)
{
    if (engine) ++engine->render.player_views;
}

void nmo_engine_release_player_view(nmo_engine_t *engine)
{
    if (engine && engine->render.player_views) --engine->render.player_views;
}

eng_render_size_t eng_render_frame_size(const nmo_engine_t *engine)
{
    if (engine->render.player_size.width) return engine->render.player_size;
    const eng_screen_mode_t *mode = &eng_screen_modes[engine->render.screen_mode];
    return (eng_render_size_t){mode->width, mode->height};
}

eng_render_size_t eng_render_player_size(const nmo_engine_t *engine)
{
    if (engine->render.player_views) return eng_render_frame_size(engine);
    return engine->render.player_size;
}

int32_t nmo_engine_screen_mode(const nmo_engine_t *engine)
{
    return engine != NULL ? engine->render.screen_mode : 0;
}

nmo_status_t nmo_engine_set_screen_mode(nmo_engine_t *engine, int32_t mode)
{
    if (engine == NULL || mode < 0 || mode >= ENG_SCREEN_MODE_COUNT) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    engine->render.screen_mode = mode;
    return NMO_OK;
}

bool eng_push_draw(nmo_engine_t *engine, nmo_engine_draw_t **out)
{
    if (!ENG_RUNTIME_PUSH(engine, engine->render.draws, *out)) {
        return false;
    }
    (*out)->stencil = engine->render.stencil;
    return true;
}

/* ============================================================================
 * The frame
 * ============================================================================ */

/* An entity's scene graph priority: 10000 rendered first, else its Z order */
static int32_t eng_render_priority(const eng_entity_t *entity)
{
    return (entity->moveable_flags & VX_MOVEABLE_RENDERFIRST) ? 10000 : entity->render_priority;
}

bool eng_add_entity_callback(nmo_engine_t *engine, const eng_entity_callback_t *callback)
{
    for (size_t i = 0; i < engine->render.entity_callbacks.count; i++) {
        eng_entity_callback_t *known = &engine->render.entity_callbacks.data[i];
        if (known->entity == callback->entity && known->kind == callback->kind &&
            (callback->kind == ENG_ENTITY_RENDER || (known->fn == callback->fn && known->node == callback->node))) {
            *known = *callback;
            return true;
        }
    }
    eng_entity_callback_t *added = NULL;
    if (!ENG_RUNTIME_PUSH(engine, engine->render.entity_callbacks, added)) {
        return false;
    }
    *added = *callback;
    return true;
}

void eng_remove_entity_callback(nmo_engine_t *engine, nmo_object_id_t entity, eng_entity_callback_kind_t kind,
                                eng_entity_callback_fn fn, int32_t node)
{
    size_t kept = 0;
    for (size_t i = 0; i < engine->render.entity_callbacks.count; i++) {
        const eng_entity_callback_t *callback = &engine->render.entity_callbacks.data[i];
        if (!(callback->entity == entity && callback->kind == kind && callback->fn == fn && callback->node == node)) {
            engine->render.entity_callbacks.data[kept++] = *callback;
        }
    }
    engine->render.entity_callbacks.count = kept;
}

static bool set_block_entity_draw(nmo_engine_block_t *block, nmo_object_id_t entity,
    eng_entity_callback_kind_t phase, nmo_engine_entity_draw_fn draw)
{
    if (block == NULL || entity == 0) return false;
    if (draw == NULL) {
        eng_remove_entity_callback(block->engine, entity, phase, NULL, block->node);
        return true;
    }
    eng_entity_callback_t callback = {
        .entity = entity,
        .kind = phase,
        .node = block->node,
        .draw = draw,
    };
    return eng_add_entity_callback(block->engine, &callback);
}

bool nmo_engine_block_set_entity_draw(nmo_engine_block_t *block, nmo_object_id_t entity,
    nmo_engine_entity_draw_fn draw)
{
    return set_block_entity_draw(block, entity, ENG_ENTITY_RENDER, draw);
}

bool nmo_engine_block_set_entity_pre_draw(nmo_engine_block_t *block, nmo_object_id_t entity,
    nmo_engine_entity_draw_fn draw)
{
    return set_block_entity_draw(block, entity, ENG_ENTITY_PRE_RENDER, draw);
}

nmo_engine_draw_t *eng_render_entity_mesh(nmo_engine_t *engine, nmo_object_id_t entity, nmo_object_id_t mesh,
                                          const eng_matrix_t *world, bool transparent)
{
    int32_t index = eng_entity_index(engine, entity);
    nmo_engine_draw_t *draw = NULL;
    if (index < 0 || !eng_push_draw(engine, &draw)) {
        return NULL;
    }
    uint32_t moveable = engine->entities.data[index].moveable_flags;
    draw->kind = NMO_ENGINE_DRAW_MESH;
    draw->object = entity;
    draw->mesh = mesh;
    memcpy(draw->world, world->m, sizeof(draw->world));
    /* and the moveable flags RCKMesh::Render applies */
    draw->transparent = transparent;
    draw->no_z_test = (moveable & VX_MOVEABLE_NOZBUFFERTEST) != 0;
    draw->no_z_write = (moveable & VX_MOVEABLE_NOZBUFFERWRITE) != 0;
    draw->z_only = (moveable & VX_MOVEABLE_ZBUFONLY) != 0;
    draw->stencil_only = (moveable & VX_MOVEABLE_STENCILONLY) != 0;
    draw->mirrored = (moveable & VX_MOVEABLE_INDIRECTMATRIX) != 0;
    return draw;
}

/* The entity's render callbacks of `kind`, in the order they were added; whether it has any */
static bool eng_run_entity_callbacks(nmo_engine_t *engine, nmo_object_id_t entity,
                                     eng_entity_callback_kind_t kind, bool transparent, bool run)
{
    bool found = false;
    for (size_t i = 0; i < engine->render.entity_callbacks.count; i++) {
        eng_entity_callback_t callback = engine->render.entity_callbacks.data[i];
        if (callback.entity == entity && (callback.kind == kind || (int)kind < 0)) {
            found = true;
            if (run && callback.draw != NULL) {
                nmo_engine_block_t block = {engine, callback.node};
                callback.draw(&block, entity);
            } else if (run && callback.fn != NULL) {
                callback.fn(engine, entity, callback.node, transparent);
            }
        }
    }
    return found;
}

/* The temporary callbacks removed after the frame */
static void eng_drop_temporary_callbacks(nmo_engine_t *engine)
{
    size_t kept = 0;
    for (size_t i = 0; i < engine->render.entity_callbacks.count; i++) {
        if (!engine->render.entity_callbacks.data[i].temporary) {
            engine->render.entity_callbacks.data[kept++] = engine->render.entity_callbacks.data[i];
        }
    }
    engine->render.entity_callbacks.count = kept;
}

/* Whether a 3D entity or one of its parents is hidden with its children */
static bool eng_hidden_by_parent(const nmo_engine_t *engine, const eng_entity_t *entity)
{
    while (entity->parent >= 0) {
        entity = &engine->entities.data[entity->parent];
        if (eng_object_flags(engine, entity->id) & OBJECT_HIERARCHICAL_HIDE) {
            return true;
        }
    }
    return false;
}

bool eng_render_hidden_by_parent(const nmo_engine_t *engine, int32_t index)
{
    return index >= 0 && eng_hidden_by_parent(engine, &engine->entities.data[index]);
}

bool eng_render_entity_drawn(nmo_engine_t *engine, nmo_object_id_t id)
{
    int32_t index = eng_entity_index(engine, id);
    if (index < 0) {
        return false;
    }
    const eng_entity_t *entity = &engine->entities.data[index];
    return !entity->destroyed && eng_in_scene(engine, id) && !eng_hidden_by_parent(engine, entity) &&
           (eng_object_flags(engine, id) & OBJECT_VISIBLE) != 0;
}

/* CKRenderedScene::PrepareCameras: a target camera and a target light turn to their target */
/* A target camera or light turned to its target */
static void eng_prepare_camera(nmo_engine_t *engine, size_t i)
{
    const eng_entity_t *entity = &engine->entities.data[i];
    nmo_object_t *object = entity->destroyed ? NULL : eng_find_object(engine, entity->id);
    uint32_t class_id = object != NULL ? nmo_object_get_class_id(object) : 0;
    const nmo_ref_t *target_ref = NULL;
    nmo_object_id_t target = 0;
    if (nmo_type_registry_is_class_derived_from(engine->types,class_id,NMO_CID_TARGETCAMERA)) {
        target = eng_camera_target(engine,entity->id);
    } else if (class_id == NMO_CID_TARGETLIGHT) {
        const eng_light_t *light = eng_light(engine, entity->id);
        entity = &engine->entities.data[i];
        target = light != NULL && light->type != VX_LIGHTPOINT ? light->target : 0;
    }
    if (target_ref != NULL) target = eng_object_ref(engine,entity->id,target_ref);
    int32_t target_index = target != 0 ? eng_entity_index(engine, target) : -1;
    if (target_index >= 0) {
        eng_vector_t origin = {0.0f, 0.0f, 0.0f};
        eng_entity_look_at(engine, (int32_t)i, &origin, target_index, false);
    }
}

static void eng_prepare_cameras(nmo_engine_t *engine)
{
    for (size_t i = 0; i < engine->entities.count; i++) {
        eng_prepare_camera(engine, i);
    }
}

bool nmo_engine_block_queue_environment_mapping(nmo_engine_block_t *block, nmo_object_id_t entity,
    int32_t channel, uint32_t options, nmo_object_id_t referential, bool legacy)
{
    if (block == NULL || entity == 0) return false;
    eng_env_map_t map = {
        .entity = entity,
        .behavior = block->node,
        .channel = channel,
        .options = options,
        .referential = referential,
        .old_version = legacy,
    };
    return eng_add_env_map(block->engine, &map);
}

bool eng_add_env_map(nmo_engine_t *engine, const eng_env_map_t *map)
{
    for (size_t m = 0; m < engine->render.env_maps.count; m++) {
        eng_env_map_t *known = &engine->render.env_maps.data[m];
        if (known->entity == map->entity && known->behavior == map->behavior) {
            *known = *map;
            return true;
        }
    }
    eng_env_map_t *added = NULL;
    if (!ENG_RUNTIME_PUSH(engine, engine->render.env_maps, added)) {
        return false;
    }
    *added = *map;
    return true;
}

static void eng_normalize_vector(eng_vector_t *v)
{
    float length = sqrtf(v->x * v->x + v->y * v->y + v->z * v->z);
    if (length > 0.0f) {
        v->x /= length, v->y /= length, v->z /= length;
    }
}

static float eng_dot(const eng_vector_t *a, const eng_vector_t *b)
{
    return a->z * b->z + a->y * b->y + a->x * b->x;
}

/*
 * Environment Mapping's callback (Materials.dll): the UVs of the entity's
 * mesh from its normals (or, reflecting, from the directions to the
 * referential mirrored on them) along the referential's right and up axes,
 * seen from the entity or as the referential is oriented.
 */
static void eng_run_env_map(nmo_engine_t *engine, const eng_env_map_t *map, int32_t entity, nmo_object_id_t mesh)
{
    nmo_object_id_t referential_id = map->referential;
    eng_vector_t up = {0.0f, 1.0f, 0.0f}, right;
    if (referential_id == 0) {
        referential_id = engine->render.camera;
        int32_t camera = referential_id != 0 ? eng_entity_index(engine, referential_id) : -1;
        if (camera >= 0) {
            const float *y = engine->entities.data[camera].world.m[1];
            up = (eng_vector_t){y[0], y[1], y[2]};
        }
    }
    int32_t referential = referential_id != 0 ? eng_entity_index(engine, referential_id) : -1;
    if (referential < 0) {
        return;
    }
    const eng_matrix_t *ref_world = &engine->entities.data[referential].world;
    if ((map->options & 4u) || map->old_version) {
        right = (eng_vector_t){ref_world->m[0][0], ref_world->m[0][1], ref_world->m[0][2]};
        up = (eng_vector_t){ref_world->m[1][0], ref_world->m[1][1], ref_world->m[1][2]};
        eng_normalize_vector(&right);
        eng_normalize_vector(&up);
    } else {
        const float *at = engine->entities.data[entity].world.m[3], *from = ref_world->m[3];
        eng_vector_t dir = {at[0] - from[0], at[1] - from[1], at[2] - from[2]};
        eng_normalize_vector(&dir);
        float along = eng_dot(&up, &dir);
        up = (eng_vector_t){up.x - dir.x * along, up.y - dir.y * along, up.z - dir.z * along};
        eng_normalize_vector(&up);
        right = eng_vector_cross(&up, &dir);
    }
    if (map->options & 1u) {
        right = (eng_vector_t){-right.x, -right.y, -right.z};
    }
    if (!(map->options & 2u)) {
        up = (eng_vector_t){-up.x, -up.y, -up.z};
    }
    eng_vector_t u_axis, v_axis;
    eng_entity_transform_vector(engine, entity, &u_axis, &right, -1, true);
    eng_entity_transform_vector(engine, entity, &v_axis, &up, -1, true);
    eng_normalize_vector(&u_axis);
    eng_normalize_vector(&v_axis);
    u_axis = (eng_vector_t){u_axis.x * 0.45f, u_axis.y * 0.45f, u_axis.z * 0.45f};
    v_axis = (eng_vector_t){v_axis.x * 0.45f, v_axis.y * 0.45f, v_axis.z * 0.45f};
    eng_mesh_copy_t *copy = eng_mesh_copy(engine, mesh);
    size_t stride = 0;
    int32_t count = 0;
    float *uvs = copy != NULL ? eng_mesh_uvs(engine, copy, map->channel, &stride, &count) : NULL;
    if (uvs == NULL) {
        return;
    }
    eng_vector_t eye = {0.0f, 0.0f, 0.0f};
    if (map->options & 8u) {
        const eng_vector_t world = {ref_world->m[3][0], ref_world->m[3][1], ref_world->m[3][2]};
        eng_entity_inverse_transform(engine, entity, &eye, &world, -1);
    }
    for (int32_t v = 0; v < count; v++) {
        const nmo_vertex_t *vertex = &copy->vertices[v];
        eng_vector_t n = {vertex->normal.x, vertex->normal.y, vertex->normal.z};
        if (map->options & 8u) {
            eng_vector_t d = {eye.x - vertex->position.x, eye.y - vertex->position.y, eye.z - vertex->position.z};
            float twice = eng_dot(&d, &n) * 2.0f;
            n = (eng_vector_t){twice * n.x - d.x, twice * n.y - d.y, twice * n.z - d.z};
            eng_normalize_vector(&n);
        }
        float *uv = (float *)((uint8_t *)uvs + (size_t)v * stride);
        uv[0] = eng_dot(&u_axis, &n) + 0.5f;
        uv[1] = eng_dot(&v_axis, &n) + 0.5f;
    }
    copy->version = ++engine->render.mesh_version;
}

/* The current mesh of a 3D entity, when it and the mesh are shown */
static nmo_object_id_t eng_entity_current_mesh(const nmo_engine_t *engine, nmo_object_id_t id)
{
    nmo_object_id_t mesh = nmo_engine_entity_mesh_id(engine, id);
    return mesh != 0 && (eng_object_flags(engine, mesh) & OBJECT_VISIBLE) ? mesh : 0;
}

/* The nearest Place that sets a nonempty, non-full viewport wins, as in
 * CKSceneGraphNode's traversal. A full inner Place keeps an outer clip. */
static void eng_draw_portal_clips(nmo_engine_t *engine)
{
    for (size_t i = 0; i < engine->render.draws.count; i++) {
        nmo_engine_draw_t *draw = &engine->render.draws.data[i];
        int32_t entity = eng_entity_index(engine,draw->object);
        for (size_t depth = 0; entity >= 0 && depth < engine->entities.count; depth++) {
            nmo_rect_t clip = eng_place_viewport_clip(engine,engine->entities.data[entity].id);
            if (clip.left != clip.right && clip.top != clip.bottom && (clip.left != 0 || clip.top != 0 || clip.right != 1 || clip.bottom != 1)) {
                draw->clipped = true; draw->clip_rect[0] = clip.left; draw->clip_rect[1] = clip.top; draw->clip_rect[2] = clip.right; draw->clip_rect[3] = clip.bottom; break;
            }
            entity = engine->entities.data[entity].parent;
        }
    }
}

/* The camera's projection in the frame (its eye, perspective or orthographic, fov, zoom and
   planes); the defaults for none */
static void eng_frame_camera(nmo_engine_t *engine, nmo_object_id_t id, nmo_engine_frame_t *out)
{
    out->camera = id;
    out->fov = 0.5f;
    out->zoom = 1.0f;
    out->near_plane = 1.0f;
    out->far_plane = 4000.0f;
    memset(out->view, 0, sizeof(out->view));
    out->view[0] = out->view[5] = out->view[10] = out->view[15] = 1.0f;
    out->orthographic = false;
    int32_t camera = id != 0 ? eng_entity_index(engine, id) : -1;
    const nmo_camera_state_t *camera_state =
        camera >= 0 ? (const nmo_camera_state_t *)eng_object_typed_state(engine, id, CKPGUID_CAMERA) : NULL;
    if (camera_state != NULL) {
        memcpy(out->view, engine->entities.data[camera].world.m, sizeof(out->view));
        uint32_t projection = camera_state->projection_type;
        eng_camera_projection_type(engine, id, &projection);
        out->orthographic = (projection & 1u) == 0;
        eng_camera_fov(engine, id, &out->fov);
        eng_camera_orthographic_zoom(engine, id, &out->zoom);
        eng_camera_planes(engine, id, &out->near_plane, &out->far_plane);
    } else {
        out->camera = 0;
    }
}

/* CKSceneGraphNode::IsToBeParsed: in the scene, and shown, or not hierarchically hidden with a
   child to parse */
static bool eng_node_parsed(nmo_engine_t *engine, int32_t index)
{
    const eng_entity_t *entity = &engine->entities.data[index];
    if (entity->destroyed || !eng_in_scene(engine, entity->id)) {
        return false;
    }
    int32_t flags = eng_object_flags(engine, entity->id);
    if (flags & OBJECT_VISIBLE) {
        return true;
    }
    if (flags & OBJECT_HIERARCHICAL_HIDE) {
        return false;
    }
    for (int32_t child = entity->first_child; child >= 0; child = engine->entities.data[child].next_sibling) {
        if (eng_node_parsed(engine, child)) {
            return true;
        }
    }
    return false;
}

static bool eng_node_has_parsed_child(nmo_engine_t *engine, int32_t index)
{
    for (int32_t child = engine->entities.data[index].first_child; child >= 0;
         child = engine->entities.data[child].next_sibling) {
        if (eng_node_parsed(engine, child)) {
            return true;
        }
    }
    return false;
}

/* RCK3dEntity::IsToBeRendered: shown, with a shown mesh (a sprite) or render callbacks */
static bool eng_node_rendered(nmo_engine_t *engine, int32_t index)
{
    nmo_object_id_t id = engine->entities.data[index].id;
    return (eng_object_flags(engine, id) & OBJECT_VISIBLE) &&
           (eng_entity_current_mesh(engine, id) != 0 || eng_sprite3d(engine, id) != NULL ||
            eng_run_entity_callbacks(engine, id, (eng_entity_callback_kind_t)-1, false, false));
}

/* CKSceneGraphNode::ClearTransparentFlags: outside, with the children to parse */
static void eng_frustum_set_outside(nmo_engine_t *engine, int32_t index)
{
    eng_entity_t *entity = &engine->entities.data[index];
    entity->frustum = (uint8_t)((entity->frustum & ~ENG_FRUSTUM_INSIDE) | ENG_FRUSTUM_OUTSIDE);
    for (int32_t child = entity->first_child; child >= 0; child = engine->entities.data[child].next_sibling) {
        if (eng_node_parsed(engine, child)) {
            eng_frustum_set_outside(engine, child);
        }
    }
}

/* The frame's view and projection as the host draws it (RCKRenderContext::UpdateProjection:
   the viewport's aspect) */
static void eng_frame_view_projection(const nmo_engine_frame_t *frame, eng_matrix_t *out)
{
    float aspect = frame->viewport[2] > 0 && frame->viewport[3] > 0
                       ? (float)frame->viewport[2] / (float)frame->viewport[3]
                       : frame->height > 0 ? (float)frame->width / (float)frame->height : 1.0f;
    float depth = frame->far_plane - frame->near_plane;
    if (depth <= 0.0f) {
        depth = 1.0f;
    }
    eng_matrix_t projection, eye, inverse;
    memset(&projection, 0, sizeof(projection));
    if (!frame->orthographic) {
        double half = (double)frame->fov * 0.5;
        float scale = (float)(cos(half) / sin(half));
        projection.m[0][0] = scale;
        projection.m[1][1] = scale * aspect;
        projection.m[2][2] = frame->far_plane / depth;
        projection.m[3][2] = -frame->near_plane * frame->far_plane / depth;
        projection.m[2][3] = 1.0f;
    } else {
        projection.m[0][0] = frame->zoom;
        projection.m[1][1] = frame->zoom * aspect;
        projection.m[2][2] = 1.0f / depth;
        projection.m[3][2] = -frame->near_plane / depth;
        projection.m[3][3] = 1.0f;
    }
    memcpy(eye.m, frame->view, sizeof(eye.m));
    eng_matrix_inverse(&inverse, &eye);
    eng_matrix_multiply4(out, &projection, &inverse);
}

/* ---- The scene graph's order ---- */

/* CKSceneGraphNode's own priority word (SetPriority: the Z order, 10000 rendered first, plus
   10000) */
static uint32_t eng_node_priority(const eng_entity_t *entity)
{
    int32_t priority = eng_render_priority(entity);
    priority = priority < -10000 ? -10000 : priority > 10000 ? 10000 : priority;
    return (uint32_t)(priority + 10000);
}

/* The other word, its children's highest (PrioritiesChanged), never under the 10000 a node
   starts with since only a higher child raises it */
static uint32_t eng_node_children_priority(const nmo_engine_t *engine, int32_t index)
{
    uint32_t highest = 10000;
    for (int32_t child = engine->entities.data[index].first_child; child >= 0;
         child = engine->entities.data[child].next_sibling) {
        uint32_t own = eng_node_priority(&engine->entities.data[child]);
        uint32_t below = eng_node_children_priority(engine, child);
        highest = own > highest ? own : highest;
        highest = below > highest ? below : highest;
    }
    return highest;
}

/* SortNodes' key: the own priority, then the children's */
static uint32_t eng_node_key(const nmo_engine_t *engine, int32_t index)
{
    return eng_node_priority(&engine->entities.data[index]) << 16 | eng_node_children_priority(engine, index);
}

/* RCK3dEntity::IsToBeRenderedLast (RCKSprite3D's: its material blended, never with RENDERFIRST) */
static bool eng_node_last(nmo_engine_t *engine, int32_t index)
{
    nmo_object_id_t id = engine->entities.data[index].id;
    uint32_t moveable = engine->entities.data[index].moveable_flags;
    if (moveable & VX_MOVEABLE_RENDERFIRST) {
        return false;
    }
    const eng_sprite3d_t *sprite = eng_sprite3d(engine, id);
    if (sprite != NULL) {
        eng_material_t *material = sprite->material != 0 && eng_map_get(&engine->destroyed, sprite->material) < 0
                                       ? eng_material(engine, sprite->material)
                                       : NULL;
        return material != NULL && material->desc.alpha_blend;
    }
    if (moveable & VX_MOVEABLE_RENDERLAST) {
        return true;
    }
    nmo_object_id_t mesh = eng_entity_current_mesh(engine, id);
    const nmo_mesh_state_t *mesh_state = mesh != 0 ? eng_mesh_state(engine, mesh) : NULL;
    return mesh_state != NULL && mesh_state->face_count != 0 && eng_mesh_transparent(engine, mesh, mesh_state);
}

/* RCK3dEntity::Render: a sprite's quad, or the entity's render callbacks around its mesh */
static nmo_status_t eng_render_entity(nmo_engine_t *engine, int32_t index, const nmo_engine_frame_t *frame,
                                      bool last)
{
    eng_render_t *render = &engine->render;
    nmo_object_id_t id = engine->entities.data[index].id;
    if (eng_object_typed_state(engine, id, CKPGUID_SPRITE3D) != NULL) {
        return eng_draw_sprite3d(engine, &engine->entities.data[index], frame->camera != 0 ? frame->view : NULL)
                   ? NMO_OK
                   : NMO_ERR_NOMEM;
    }
    nmo_object_id_t mesh = eng_entity_current_mesh(engine, id);
    const nmo_mesh_state_t *mesh_state = mesh != 0 ? eng_mesh_state(engine, mesh) : NULL;
    bool has_mesh = mesh_state != NULL && mesh_state->face_count != 0;
    bool has_callbacks = eng_run_entity_callbacks(engine, id, (eng_entity_callback_kind_t)-1, false, false);
    if (!has_mesh && !has_callbacks) {
        return NMO_OK;
    }
    for (size_t m = 0; has_mesh && m < render->env_maps.count; m++) {
        if (render->env_maps.data[m].entity == id) {
            eng_run_env_map(engine, &render->env_maps.data[m], index, mesh);
        }
    }
    eng_run_entity_callbacks(engine, id, ENG_ENTITY_PRE_RENDER, last, true);
    if (eng_run_entity_callbacks(engine, id, ENG_ENTITY_RENDER, last, true) || !has_mesh) {
        eng_run_entity_callbacks(engine, id, ENG_ENTITY_POST_RENDER, last, true);
        return NMO_OK;
    }
    if (eng_render_entity_mesh(engine, id, mesh, &engine->entities.data[index].world, last) == NULL) {
        return NMO_ERR_NOMEM;
    }
    eng_run_entity_callbacks(engine, id, ENG_ENTITY_POST_RENDER, last, true);
    return NMO_OK;
}

/* The scene's traversal: an entity renders as it is reached, or joins the transparent objects;
   the main frame through its camera tests each against the frustum as it goes (and leaves the
   flags) and skips what is out of view. Passes and a frame without a camera (the engine's stand-in
   eye) draw everything */
typedef struct eng_scene_walk {
    const nmo_engine_frame_t *frame;
    const eng_matrix_t *view; /* the frame's view and projection; NULL: nothing culled */
    ENG_VEC(int32_t) last;    /* the transparent objects, in the order they were reached */
    nmo_status_t status;
} eng_scene_walk_t;

static void eng_walk_nodes(nmo_engine_t *engine, int32_t parent, eng_scene_walk_t *walk, bool tested);

/* RCK3dEntity::IsInViewFrustrum as the entity renders (its render extents updated);
   RCKSprite3D's quad turned to the eye first (UpdateOrientation) */
static bool eng_walk_in_view(nmo_engine_t *engine, int32_t index, const eng_scene_walk_t *walk)
{
    const eng_sprite3d_t *sprite = eng_sprite3d(engine, engine->entities.data[index].id);
    if (sprite == NULL || engine->entities.data[index].user_box) {
        return eng_entity_in_view_frustum(engine, index, walk->view, walk->frame->viewport, true);
    }
    float corners[4][3];
    eng_sprite3d_corners(sprite, &engine->entities.data[index], walk->frame->camera != 0 ? walk->frame->view : NULL,
                         corners);
    double points[4][3];
    for (int k = 0; k < 4; k++) {
        points[k][0] = corners[k][0], points[k][1] = corners[k][1], points[k][2] = corners[k][2];
    }
    nmo_rect_t screen;
    int visibility = eng_points_visibility(walk->view, (const double (*)[3])points, 4, &screen);
    eng_entity_t *entity = &engine->entities.data[index];
    entity->render_extents = (nmo_rect_t){1e8f, 1e8f, -1e8f, -1e8f};
    if (visibility == 0) {
        entity->frustum |= ENG_FRUSTUM_OUTSIDE;
        return false;
    }
    const int32_t *v = walk->frame->viewport;
    entity->render_extents = (nmo_rect_t){(float)v[0] + screen.left * (float)v[2], (float)v[1] + screen.top * (float)v[3],
                                          (float)v[0] + screen.right * (float)v[2],
                                          (float)v[1] + screen.bottom * (float)v[3]};
    if (visibility == 2) {
        entity->frustum |= ENG_FRUSTUM_INSIDE;
    }
    return true;
}

/* CKSceneGraphRootNode::RenderTransparents (`tested`: below a node all inside, NoTestsTraversal):
   a node with children to parse tests its hierarchy's box first (none of it in view: it and its
   children all outside and skipped); a rendered entity renders, or joins the transparent objects,
   when its own test as it renders has it in view */
static void eng_walk_node(nmo_engine_t *engine, int32_t index, eng_scene_walk_t *walk, bool tested)
{
    bool inside = tested;
    if (walk->view != NULL) {
        engine->entities.data[index].frustum = tested ? ENG_FRUSTUM_INSIDE : 0; /* SetAsPotentiallyVisible */
        if (!tested && eng_node_has_parsed_child(engine, index)) {
            if (!eng_entity_in_view_frustum_hierarchic(engine, index, walk->view)) {
                eng_frustum_set_outside(engine, index);
                return;
            }
            inside = eng_entity_all_inside_frustum(engine, index);
        }
    }
    if (eng_node_rendered(engine, index) && (walk->view == NULL || eng_walk_in_view(engine, index, walk))) {
        if (eng_node_last(engine, index)) {
            int32_t *queued = NULL;
            if (!ENG_VEC_PUSH(walk->last, queued)) {
                walk->status = NMO_ERR_NOMEM;
                return;
            }
            *queued = index;
        } else {
            walk->status = eng_render_entity(engine, index, walk->frame, false);
        }
    }
    if (walk->status == NMO_OK) {
        eng_walk_nodes(engine, index, walk, inside);
    }
}

/* The children to parse of `parent` (-1: the root's, the entities without a parent), in their
   order sorted by key, highest first (SortNodes, a stable bubble sort) */
static void eng_walk_nodes(nmo_engine_t *engine, int32_t parent, eng_scene_walk_t *walk, bool tested)
{
    size_t count = 0, capacity = 0;
    struct { int32_t index; uint32_t key; } *nodes = NULL;
    int32_t next = parent >= 0 ? engine->entities.data[parent].first_child : 0;
    while (parent >= 0 ? next >= 0 : (size_t)next < engine->entities.count) {
        int32_t index = next;
        next = parent >= 0 ? engine->entities.data[index].next_sibling : next + 1;
        if ((parent < 0 && engine->entities.data[index].parent >= 0) || !eng_node_parsed(engine, index)) {
            continue;
        }
        if (count == capacity) {
            capacity = capacity != 0 ? capacity * 2 : 8;
            void *grown = realloc(nodes, capacity * sizeof(*nodes));
            if (grown == NULL) {
                free(nodes);
                walk->status = NMO_ERR_NOMEM;
                return;
            }
            nodes = grown;
        }
        nodes[count].index = index;
        nodes[count].key = eng_node_key(engine, index);
        for (size_t at = count++; at > 0 && nodes[at - 1].key < nodes[at].key; at--) {
            int32_t i = nodes[at].index;
            uint32_t k = nodes[at].key;
            nodes[at] = nodes[at - 1];
            nodes[at - 1].index = i;
            nodes[at - 1].key = k;
        }
    }
    for (size_t i = 0; i < count && walk->status == NMO_OK; i++) {
        eng_walk_node(engine, nodes[i].index, walk, tested);
    }
    free(nodes);
}

/* ---- The transparent objects ---- */

#define ENG_TRANSPARENT_EPSILON 1.1920929e-7f

/* VxProjectBoxZExtents: the box's corners' z / w through `matrix` (0 behind the eye), a flat box's
   four (Z, then X, then Y flat); an invalid box gives 1e10 and -1e10 */
static void eng_box_z_extents(const eng_matrix_t *matrix, const eng_vector_t *min, const eng_vector_t *max,
                              float *zmin, float *zmax)
{
    *zmin = 1.0e10f;
    *zmax = -1.0e10f;
    if (!(min->x <= max->x && min->y <= max->y && min->z <= max->z)) {
        return;
    }
    const double low[3] = {min->x, min->y, min->z}, high[3] = {max->x, max->y, max->z};
    int x_mask = 4, y_mask = 2, z_mask = 1, count = 8;
    if ((float)(high[2] - low[2]) <= ENG_TRANSPARENT_EPSILON) {
        x_mask = 1, z_mask = 0, count = 4;
    } else if ((float)(high[0] - low[0]) <= ENG_TRANSPARENT_EPSILON) {
        x_mask = 0, count = 4;
    } else if ((float)(high[1] - low[1]) <= ENG_TRANSPARENT_EPSILON) {
        x_mask = 2, y_mask = 0, count = 4;
    }
    for (int i = 0; i < count; i++) {
        const double p[3] = {(i & x_mask) ? high[0] : low[0], (i & y_mask) ? high[1] : low[1],
                             (i & z_mask) ? high[2] : low[2]};
        double z = p[0] * matrix->m[0][2] + p[1] * matrix->m[1][2] + p[2] * matrix->m[2][2] + matrix->m[3][2];
        double w = p[0] * matrix->m[0][3] + p[1] * matrix->m[1][3] + p[2] * matrix->m[2][3] + matrix->m[3][3];
        float value = !(w < 0) ? (float)(z / w) : 0.0f;
        *zmin = value < *zmin ? value : *zmin;
        *zmax = value > *zmax ? value : *zmax;
    }
}

/* SortTransparentObjects' extents of an entity: its box (a sprite's quad, as turned to the eye) */
static void eng_transparent_extents(nmo_engine_t *engine, eng_transparent_t *object, int32_t index,
                                    const nmo_engine_frame_t *frame, const eng_matrix_t *view_projection)
{
    const eng_sprite3d_t *sprite = eng_sprite3d(engine, object->entity);
    if (sprite != NULL) {
        float corners[4][3];
        eng_sprite3d_corners(sprite, &engine->entities.data[index], frame->camera != 0 ? frame->view : NULL,
                             corners);
        object->zmin = 1.0e10f;
        object->zmax = -1.0e10f;
        for (int k = 0; k < 4; k++) {
            const eng_matrix_t *m = view_projection;
            double z = corners[k][0] * m->m[0][2] + corners[k][1] * m->m[1][2] + corners[k][2] * m->m[2][2] + m->m[3][2];
            double w = corners[k][0] * m->m[0][3] + corners[k][1] * m->m[1][3] + corners[k][2] * m->m[2][3] + m->m[3][3];
            float value = !(w < 0) ? (float)(z / w) : 0.0f;
            object->zmin = value < object->zmin ? value : object->zmin;
            object->zmax = value > object->zmax ? value : object->zmax;
        }
        return;
    }
    eng_vector_t min = {1.0f, 1.0f, 1.0f}, max = {0.0f, 0.0f, 0.0f};
    eng_entity_local_box(engine, index, &min, &max);
    eng_matrix_t matrix;
    eng_matrix_multiply4(&matrix, view_projection, &engine->entities.data[index].world);
    eng_box_z_extents(&matrix, &min, &max, &object->zmin, &object->zmax);
}

/* VxBbox::Classify(box2, pt) of box `a`: which of the boxes is nearer `pt` */
static int eng_box_classify(const eng_vector_t *amin, const eng_vector_t *amax, const eng_vector_t *bmin,
                            const eng_vector_t *bmax, const eng_vector_t *pt)
{
    bool pt_out = pt->x < amin->x || pt->x > amax->x || pt->y < amin->y || pt->y > amax->y || pt->z < amin->z ||
                  pt->z > amax->z;
    bool b_out = bmax->z < amin->z || bmin->z > amax->z || bmax->x < amin->x || bmin->x > amax->x ||
                 bmax->y < amin->y || bmin->y > amax->y;
    bool b_in_a = bmin->x >= amin->x && bmin->y >= amin->y && bmin->z >= amin->z && bmax->x <= amax->x &&
                  bmax->y <= amax->y && bmax->z <= amax->z;
    bool a_in_b = amin->x >= bmin->x && amin->y >= bmin->y && amin->z >= bmin->z && amax->x <= bmax->x &&
                  amax->y <= bmax->y && amax->z <= bmax->z;
    if (pt_out) {
        if (!b_out) {
            if (b_in_a) {
                return -1;
            }
            if (a_in_b) {
                bool pt_in_b = pt->x >= bmin->x && pt->x <= bmax->x && pt->y >= bmin->y && pt->y <= bmax->y &&
                               pt->z >= bmin->z && pt->z <= bmax->z;
                return pt_in_b ? -1 : 1;
            }
        }
    } else {
        if (b_out) {
            return -1;
        }
        if (a_in_b) {
            return 1;
        }
    }
    return 0;
}

/* The transparent objects' tie-breaker (CK2_3D sub_10009BB9): a flat entity `a` orders by the
   side of its plane the eye and `b`'s box are on, otherwise the boxes classify */
static int eng_transparent_classify(nmo_engine_t *engine, int32_t a, int32_t b, const eng_vector_t *eye)
{
    eng_vector_t lmin = {0, 0, 0}, lmax = {0, 0, 0}, amin = {0, 0, 0}, amax = {0, 0, 0}, bmin = {0, 0, 0},
                 bmax = {0, 0, 0};
    eng_entity_local_box(engine, a, &lmin, &lmax);
    eng_entity_world_box(engine, a, &amin, &amax);
    eng_entity_world_box(engine, b, &bmin, &bmax);
    int row;
    if (lmax.z - lmin.z < ENG_TRANSPARENT_EPSILON) {
        row = 2;
    } else if (lmax.y - lmin.y >= ENG_TRANSPARENT_EPSILON) {
        if (lmax.x - lmin.x >= ENG_TRANSPARENT_EPSILON) {
            return eng_box_classify(&amin, &amax, &bmin, &bmax, eye);
        }
        row = 0;
    } else {
        row = 1;
    }
    /* VxPlane(row, position), Classify(eye) * Classify(b's box) */
    const eng_matrix_t *w = &engine->entities.data[a].world;
    const float n[3] = {w->m[row][0], w->m[row][1], w->m[row][2]};
    const float d = (float)(-((double)n[0] * w->m[3][0] + (double)n[1] * w->m[3][1] + (double)n[2] * w->m[3][2]));
    float side = n[0] * eye->x + n[1] * eye->y + n[2] * eye->z + d;
    const float near_p[3] = {n[0] >= 0 ? bmin.x : bmax.x, n[1] >= 0 ? bmin.y : bmax.y, n[2] >= 0 ? bmin.z : bmax.z};
    const float far_p[3] = {n[0] >= 0 ? bmax.x : bmin.x, n[1] >= 0 ? bmax.y : bmin.y, n[2] >= 0 ? bmax.z : bmin.z};
    float box_side = n[0] * near_p[0] + n[1] * near_p[1] + n[2] * near_p[2] + d;
    if (!(box_side > 0.0f)) {
        float far_side = n[0] * far_p[0] + n[1] * far_p[1] + n[2] * far_p[2] + d;
        box_side = far_side < 0.0f ? far_side : 0.0f;
    }
    float product = side * box_side;
    if (product != 0.0f) {
        return product >= 0.0f ? 1 : -1;
    }
    return eng_box_classify(&amin, &amax, &bmin, &bmax, eye);
}

/* CKSceneGraphRootNode::SortTransparentObjects' bubble sort: the higher priority first, then
   back to front by the projected depths, overlapping ones by the tie-breaker */
static void eng_sort_transparents(nmo_engine_t *engine, eng_transparent_t *objects, size_t count,
                                  const eng_vector_t *eye)
{
    for (size_t i = 1; i < count; i++) {
        bool no_swaps = true;
        for (size_t k = count - 1; k >= i; k--) {
            eng_transparent_t *current = &objects[k], *prev = &objects[k - 1];
            int32_t ci = eng_entity_index(engine, current->entity), pi = eng_entity_index(engine, prev->entity);
            uint32_t cp = eng_node_priority(&engine->entities.data[ci]);
            uint32_t pp = eng_node_priority(&engine->entities.data[pi]);
            bool swap = false;
            if (cp > pp) {
                swap = true;
            } else if (cp == pp && prev->zmin < current->zmax) {
                if (!(current->zmin <= prev->zmax)) {
                    swap = true;
                } else {
                    int first = eng_transparent_classify(engine, pi, ci, eye);
                    if (first < 0) {
                        swap = true;
                    } else if (first == 0) {
                        int second = eng_transparent_classify(engine, ci, pi, eye);
                        swap = second > 0 || (second == 0 && prev->zmin + ENG_TRANSPARENT_EPSILON < current->zmin);
                    }
                }
            }
            if (swap) {
                eng_transparent_t t = *current;
                *current = *prev;
                *prev = t;
                no_swaps = false;
            }
        }
        if (no_swaps) {
            break;
        }
    }
}

/* The transparent objects drawn after the post render callbacks that come before them: the main
   frame's list keeps its order from the last frame (new ones at its end, the ones not reached
   this frame left out); a pass sorts the ones it reached */
static nmo_status_t eng_render_transparents(nmo_engine_t *engine, const nmo_engine_frame_t *frame, bool pass,
                                            const int32_t *reached, size_t reached_count)
{
    eng_render_t *render = &engine->render;
    eng_transparent_t *objects = NULL, *local = NULL;
    size_t count = 0;
    if (!pass) {
        uint32_t serial = ++render->transparent_frame;
        for (size_t r = 0; r < reached_count; r++) {
            nmo_object_id_t id = engine->entities.data[reached[r]].id;
            size_t at = 0;
            while (at < render->transparents.count && render->transparents.data[at].entity != id) {
                at++;
            }
            if (at == render->transparents.count) {
                eng_transparent_t *added = NULL;
                if (!ENG_RUNTIME_PUSH(engine, render->transparents, added)) {
                    return NMO_ERR_NOMEM;
                }
                memset(added, 0, sizeof(*added));
                added->entity = id;
            }
            render->transparents.data[at].frame = serial;
        }
        for (size_t i = 0; i < render->transparents.count; i++) {
            if (render->transparents.data[i].frame == serial) {
                render->transparents.data[count++] = render->transparents.data[i];
            }
        }
        render->transparents.count = count;
        objects = render->transparents.data;
    } else if (reached_count > 0) {
        local = (eng_transparent_t *)calloc(reached_count, sizeof(*local));
        if (local == NULL) {
            return NMO_ERR_NOMEM;
        }
        for (size_t r = 0; r < reached_count; r++) {
            local[count++].entity = engine->entities.data[reached[r]].id;
        }
        objects = local;
    }
    if (count > 1) {
        eng_matrix_t view_projection;
        eng_frame_view_projection(frame, &view_projection);
        for (size_t i = 0; i < count; i++) {
            eng_transparent_extents(engine, &objects[i], eng_entity_index(engine, objects[i].entity), frame,
                                    &view_projection);
        }
        const eng_vector_t eye = {frame->view[12], frame->view[13], frame->view[14]};
        eng_sort_transparents(engine, objects, count, &eye);
    }
    nmo_status_t status = NMO_OK;
    for (size_t i = 0; i < count && status == NMO_OK; i++) {
        nmo_object_id_t id = pass ? local[i].entity : render->transparents.data[i].entity;
        int32_t index = eng_entity_index(engine, id);
        if (index >= 0 && !engine->entities.data[index].destroyed) {
            status = eng_render_entity(engine, index, frame, true);
        }
    }
    free(local);
    return status;
}

/* CKRenderedScene::Draw: what the render context draws of the scene, from the draws' end, as
   `frame` sets it (its eye and render options): the scene graph traversed (the entities by
   priority, each before its children, what is out of view skipped, the transparent ones put
   off), the post render callbacks
   that come before the transparent objects (ENG_RENDER_SCENE), the transparent objects sorted, the
   other post render callbacks; a pass leaves the temporary callbacks */
static nmo_status_t eng_draw_scene(nmo_engine_t *engine, const nmo_engine_frame_t *frame, bool pass)
{
    eng_render_t *render = &engine->render;
    float width = (float)frame->width, height = (float)frame->height;
    eng_render_args_t args = {frame->view, width, height, 0, pass};
    const float *outer_view = render->scene_view;
    render->scene_view = frame->view;
    if (frame->render_options & CK_RENDER_BACKGROUNDSPRITES) {
        eng_render_2d_root(engine, true, width, height);
    }
    eng_managers_render(engine, ENG_RENDER_PRE, &args);
    eng_managers_render(engine, ENG_RENDER_BACKGROUND, &args);
    /* Scene traversal sees a character even without a mesh of its own.
     * A plain Hide can leave its children traversable; hierarchy hide cannot. */
    for (size_t i = 0; i < engine->entities.count; i++) {
        const eng_entity_t *entity = &engine->entities.data[i];
        if (!entity->destroyed && eng_in_scene(engine, entity->id) && !eng_hidden_by_parent(engine, entity) &&
            !(eng_object_flags(engine, entity->id) & OBJECT_HIERARCHICAL_HIDE) &&
            nmo_engine_object_class(engine, entity->id) == NMO_CID_CHARACTER) {
            engine->entities.data[i].moveable_flags |= VX_MOVEABLE_CHARACTERRENDERED;
        }
    }
    eng_matrix_t view_projection;
    eng_frame_view_projection(frame, &view_projection);
    eng_scene_walk_t walk;
    memset(&walk, 0, sizeof(walk));
    walk.frame = frame;
    walk.view = pass || frame->camera == 0 ? NULL : &view_projection; /* no camera: the engine's stand-in eye */
    eng_walk_nodes(engine, -1, &walk, false);
    if (walk.status != NMO_OK) {
        free(walk.last.data);
        render->scene_view = outer_view;
        return walk.status;
    }
    eng_managers_render(engine, ENG_RENDER_SCENE, &args);
    nmo_status_t status = eng_render_transparents(engine, frame, pass, walk.last.data, walk.last.count);
    free(walk.last.data);
    render->scene_view = outer_view;
    if (status != NMO_OK) {
        return status;
    }
    if (!pass) {
        render->env_maps.count = 0; /* temporary callbacks */
        eng_drop_temporary_callbacks(engine);
        eng_draw_portal_clips(engine);
    }
    if (frame->render_options & CK_RENDER_FOREGROUNDSPRITES) {
        eng_render_2d_root(engine, false, width, height);
    }
    eng_managers_render(engine, ENG_RENDER_OVERLAY, &args); /* the post render callbacks */
    eng_managers_render(engine, ENG_RENDER_POST, &args);    /* the post sprite render callbacks */
    return NMO_OK;
}

nmo_engine_frame_t *eng_render_begin_pass(nmo_engine_t *engine, nmo_object_id_t texture, int32_t slot)
{
    eng_render_t *render = &engine->render;
    eng_texture_t *target = eng_texture(engine, texture);
    int32_t width = 0, height = 0;
    if (render->open_pass >= 0 || target == NULL || slot < 0 || slot > 5 ||
        !eng_bitmap_size(engine, target, &width, &height) || width <= 0 || height <= 0) {
        return NULL;
    }
    nmo_engine_pass_t *pass = NULL;
    size_t *first = NULL;
    if (!ENG_RUNTIME_PUSH(engine, render->passes, pass)) {
        return NULL;
    }
    if (!ENG_RUNTIME_PUSH(engine, render->pass_firsts, first)) {
        render->passes.count--;
        return NULL;
    }
    *first = render->draws.count;
    pass->texture = texture;
    pass->slot = slot;
    pass->width = width;
    pass->height = height;
    pass->viewport[2] = width;
    pass->viewport[3] = height;
    nmo_engine_frame_t *frame = &pass->frame;
    frame->width = width;
    frame->height = height;
    frame->viewport[2] = width; /* the pass's viewport is the frame */
    frame->viewport[3] = height;
    eng_frame_camera(engine, 0, frame);
    frame->background_color = render->background_color;
    frame->fog_mode = render->fog_mode;
    frame->fog_color = render->fog_color;
    frame->fog_start = render->fog_start;
    frame->fog_end = render->fog_end;
    frame->fog_density = render->fog_density;
    frame->ambient_light = render->ambient_light;
    frame->render_options = render->render_options;
    frame->shading = render->shading;
    frame->use_textures = render->use_textures;
    frame->wireframe_layer = render->wireframe_layer;
    frame->antialias = render->antialias;
    render->open_pass = (int32_t)render->passes.count - 1;
    return frame;
}

void eng_render_end_pass(nmo_engine_t *engine)
{
    engine->render.open_pass = -1;
}

nmo_status_t eng_render_scene_pass(nmo_engine_t *engine, nmo_object_id_t texture, int32_t slot,
                                   const eng_scene_view_t *view)
{
    eng_render_t *render = &engine->render;
    nmo_engine_frame_t *frame = eng_render_begin_pass(engine, texture, slot);
    if (frame == NULL) {
        return NMO_OK;
    }
    nmo_engine_pass_t *pass = &render->passes.data[render->open_pass];
    eng_frame_camera(engine, view->camera, frame);
    memcpy(frame->view, view->eye, sizeof(frame->view));
    if (view->has_fov) {
        frame->fov = view->fov;
    }
    frame->background_color = view->background_color;
    frame->background_texture = view->background_texture;
    frame->render_options = view->render_options;
    /* CKRenderedScene::UpdateViewportSize: the camera's ratio, centered */
    if (view->render_options & CK_RENDER_USECAMERARATIO) {
        const nmo_camera_state_t *camera = view->camera != 0
            ? (const nmo_camera_state_t *)eng_object_typed_state(engine, view->camera, CKPGUID_CAMERA) : NULL;
        int32_t aw = camera != NULL && camera->aspect_width > 0 ? camera->aspect_width : 4;
        int32_t ah = camera != NULL && camera->aspect_height > 0 ? camera->aspect_height : 3;
        if (view->has_fov) {
            aw = ah = 1; /* a cube face's 1:1 */
        }
        int32_t right = pass->width, bottom = pass->height;
        int32_t w = right, h = bottom;
        if ((double)right / bottom >= (double)aw / ah) {
            w = aw * bottom / ah;
        } else {
            h = ah * right / aw;
        }
        pass->viewport[0] = (int32_t)((double)(right - w) * 0.5);
        pass->viewport[1] = (int32_t)((double)(bottom - h) * 0.5);
        pass->viewport[2] = w;
        pass->viewport[3] = h;
        frame->width = w > 0 ? w : 1;
        frame->height = h > 0 ? h : 1;
        frame->viewport[2] = frame->width;
        frame->viewport[3] = frame->height;
    }
    nmo_engine_frame_t copy = *frame; /* the passes may move as callbacks draw */
    nmo_object_id_t attached = render->camera; /* AttachViewpointToCamera for the render */
    if (view->camera != 0) {
        render->camera = view->camera;
    }
    render->pass_eye_set = true;
    memcpy(render->pass_eye, view->eye, sizeof(render->pass_eye));
    nmo_status_t status = eng_draw_scene(engine, &copy, true);
    render->pass_eye_set = false;
    render->camera = attached;
    eng_render_end_pass(engine);
    return status;
}

/* CKRenderedScene::UpdateViewportSize: the attached camera's ratio (4:3 without one), centered
   in the render context */
static void eng_render_camera_ratio(nmo_engine_t *engine)
{
    eng_render_t *render = &engine->render;
    const eng_render_size_t size = eng_render_frame_size(engine);
    const nmo_camera_state_t *camera = render->camera != 0
        ? (const nmo_camera_state_t *)eng_object_typed_state(engine, render->camera, CKPGUID_CAMERA) : NULL;
    /* a camera without its ratio (made, not loaded) has CKCamera's 4:3 */
    int32_t aw = camera != NULL && camera->aspect_width > 0 ? camera->aspect_width : 4;
    int32_t ah = camera != NULL && camera->aspect_height > 0 ? camera->aspect_height : 3;
    int32_t right = size.width > 0 ? size.width : 1, bottom = size.height > 0 ? size.height : 1;
    int32_t w = right, h = bottom;
    if ((double)right / (double)bottom >= (double)aw / (double)ah) {
        w = (int32_t)((int64_t)aw * bottom / ah);
    } else {
        h = (int32_t)((int64_t)ah * right / aw);
    }
    render->viewport[0] = (int32_t)((double)(right - w) * 0.5);
    render->viewport[1] = (int32_t)((double)(bottom - h) * 0.5);
    render->viewport[2] = w;
    render->viewport[3] = h;
    render->viewport_set = true;
}

void eng_render_viewport(nmo_engine_t *engine, int32_t out[4])
{
    eng_render_t *render = &engine->render;
    /* the ratio holds while the option does, of the camera attached now */
    if (!render->making_views && (eng_render_settings(engine)->render_options & CK_RENDER_USECAMERARATIO)) {
        eng_render_camera_ratio(engine);
    }
    if (render->viewport_set) {
        memcpy(out, render->viewport, sizeof(render->viewport));
        return;
    }
    const eng_render_size_t size = eng_render_frame_size(engine);
    out[0] = out[1] = 0;
    out[2] = size.width;
    out[3] = size.height;
}

void eng_render_set_view_rect(nmo_engine_t *engine, const nmo_rect_t *rect)
{
    eng_render_t *render = &engine->render;
    render->viewport[0] = (int32_t)rect->left;
    render->viewport[1] = (int32_t)rect->top;
    render->viewport[2] = (int32_t)(rect->right - rect->left);
    render->viewport[3] = (int32_t)(rect->bottom - rect->top);
    render->viewport_set = true;
}

void eng_render_request_view(nmo_engine_t *engine, const eng_view_request_t *request)
{
    if (engine->render.making_views) {
        return;
    }
    for (size_t i = 0; i < engine->render.view_requests.count; i++) {
        if (engine->render.view_requests.data[i].node == request->node) {
            engine->render.view_requests.data[i] = *request;
            return;
        }
    }
    eng_view_request_t *slot = NULL;
    if (ENG_RUNTIME_PUSH(engine, engine->render.view_requests, slot)) {
        *slot = *request;
    }
}

void eng_render_copy_buffer(nmo_engine_t *engine, nmo_object_id_t texture, int32_t face, const float src[4],
                            const float dest[4])
{
    nmo_engine_buffer_copy_t *copy = NULL;
    if (ENG_RUNTIME_PUSH(engine, engine->render.copy_requests, copy)) {
        copy->texture = texture;
        copy->face = face;
        memcpy(copy->src, src, sizeof(copy->src));
        memcpy(copy->dest, dest, sizeof(copy->dest));
    }
}

/* The views asked for this frame, each drawn as a pass draws, into the screen: the draws
   from the end; the requests are gone after */
static nmo_status_t eng_make_views(nmo_engine_t *engine, const nmo_engine_frame_t *main)
{
    eng_render_t *render = &engine->render;
    render->views.count = 0;
    render->view_firsts.count = 0;
    render->making_views = true;
    nmo_status_t status = NMO_OK;
    for (size_t i = 0; i < render->view_requests.count && status == NMO_OK; i++) {
        eng_view_request_t request = render->view_requests.data[i];
        nmo_engine_view_t *view = NULL;
        size_t *first = NULL;
        if (!ENG_RUNTIME_PUSH(engine, render->views, view) || !ENG_RUNTIME_PUSH(engine, render->view_firsts, first)) {
            status = NMO_ERR_NOMEM;
            break;
        }
        *first = render->draws.count;
        view->over_2d = request.over_2d;
        nmo_engine_frame_t *frame = &view->frame;
        *frame = *main;
        frame->passes = NULL;
        frame->pass_count = 0;
        frame->views = NULL;
        frame->view_count = 0;
        /* AttachViewpointToCamera, SetViewRect, Render(options | CLEARVIEWPORT |
           DONOTUPDATEEXTENTS), then the camera and the view rect back */
        nmo_object_id_t attached = render->camera;
        bool had_viewport = render->viewport_set;
        int32_t viewport[4];
        memcpy(viewport, render->viewport, sizeof(viewport));
        render->camera = request.camera;
        eng_frame_camera(engine, request.camera, frame);
        eng_render_set_view_rect(engine, &request.rect);
        frame->render_options = request.options | CK_RENDER_CLEARVIEWPORT | CK_RENDER_DONOTUPDATEEXTENTS;
        memcpy(frame->viewport, render->viewport, sizeof(frame->viewport));
        nmo_engine_frame_t copy = *frame; /* the views may move as callbacks draw */
        status = eng_draw_scene(engine, &copy, true);
        render->camera = attached;
        render->viewport_set = had_viewport;
        memcpy(render->viewport, viewport, sizeof(viewport));
    }
    render->making_views = false;
    render->view_requests.count = 0;
    return status;
}

nmo_status_t nmo_engine_camera_view(nmo_engine_t *engine, float out_view[16])
{
    if (engine == NULL || out_view == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_engine_frame_t frame;
    int32_t camera = engine->render.camera != 0 ? eng_entity_index(engine, engine->render.camera) : -1;
    if (camera >= 0) {
        eng_prepare_camera(engine, (size_t)camera);
    }
    eng_frame_camera(engine, engine->render.camera, &frame);
    memcpy(out_view, frame.view, sizeof(frame.view));
    return NMO_OK;
}

static nmo_status_t render_frame(nmo_engine_t *engine, nmo_engine_frame_t *out)
{
    eng_render_t *render = &engine->render;
    /* The 2D entities of every file loaded so far */
    eng_load_2d_entities(engine);
    memset(out, 0, sizeof(*out));
    const eng_render_size_t size = eng_render_frame_size(engine);
    out->width = size.width;
    out->height = size.height;

    eng_prepare_cameras(engine);
    eng_render_args_t args = {out->view, (float)size.width, (float)size.height, 0, false};
    eng_managers_render(engine, ENG_RENDER_PREPARE, &args);
    eng_frame_camera(engine, render->camera, out);
    out->background_color = render->background_color;
    out->background_texture = render->background_texture;
    out->fog_mode = render->fog_mode;
    out->fog_color = render->fog_color;
    out->fog_start = render->fog_start;
    out->fog_end = render->fog_end;
    out->fog_density = render->fog_density;
    out->ambient_light = render->ambient_light;
    eng_frame_lights(engine);

    render->draws.count = 0;
    render->vertices.count = 0;
    eng_render_settings(engine);
    memset(&render->stencil, 0, sizeof(render->stencil));
    if (render->render_options & CK_RENDER_CLEARSTENCIL) {
        render->stencil_used = 0;
    }
    out->render_options = render->render_options;
    eng_render_viewport(engine, out->viewport);
    out->shading = render->shading;
    out->use_textures = render->use_textures;
    out->wireframe_layer = render->wireframe_layer;
    out->antialias = render->antialias;
    /* The passes the blocks asked for, drawn before the frame */
    render->passes.count = 0;
    render->pass_firsts.count = 0;
    render->open_pass = -1;
    eng_managers_render(engine, ENG_RENDER_PASSES, &args);
    render->open_pass = -1;
    memset(&render->stencil, 0, sizeof(render->stencil));
    size_t first = render->draws.count;
    nmo_status_t status = eng_draw_scene(engine, out, false);
    size_t main_end = render->draws.count;
    if (status == NMO_OK) {
        status = eng_make_views(engine, out);
    }
    if (status != NMO_OK) {
        return status;
    }

    out->lights = render->frame_lights.data;
    out->light_count = (int32_t)render->frame_lights.count;
    out->draws = render->draws.data + first;
    out->draw_count = (int32_t)(main_end - first);
    for (size_t v = 0; v < render->views.count; v++) {
        nmo_engine_frame_t *frame = &render->views.data[v].frame;
        size_t end = v + 1 < render->views.count ? render->view_firsts.data[v + 1] : render->draws.count;
        frame->lights = render->frame_lights.data;
        frame->light_count = (int32_t)render->frame_lights.count;
        frame->draws = render->draws.data + render->view_firsts.data[v];
        frame->draw_count = (int32_t)(end - render->view_firsts.data[v]);
        frame->vertices = render->vertices.data;
    }
    out->views = render->views.data;
    out->view_count = (int32_t)render->views.count;
    out->vertices = render->vertices.data;
    for (size_t p = 0; p < render->passes.count; p++) {
        nmo_engine_frame_t *frame = &render->passes.data[p].frame;
        size_t end = p + 1 < render->passes.count ? render->pass_firsts.data[p + 1] : first;
        frame->lights = out->lights;
        frame->light_count = out->light_count;
        frame->draws = render->draws.data + render->pass_firsts.data[p];
        frame->draw_count = (int32_t)(end - render->pass_firsts.data[p]);
        frame->vertices = out->vertices;
    }
    out->passes = render->passes.data;
    out->pass_count = (int32_t)render->passes.count;
    /* The copies asked for until now, the frame's; the requests start again */
    nmo_engine_buffer_copy_t *copy = NULL;
    render->copies.count = 0;
    for (size_t c = 0; c < render->copy_requests.count; c++) {
        if (ENG_RUNTIME_PUSH(engine, render->copies, copy)) {
            *copy = render->copy_requests.data[c];
        }
    }
    render->copy_requests.count = 0;
    out->copies = render->copies.data;
    out->copy_count = (int32_t)render->copies.count;
    return NMO_OK;
}

nmo_status_t nmo_engine_render_frame(nmo_engine_t *engine, nmo_engine_frame_t *out)
{
    if (!engine || !out) return NMO_ERR_INVALID_ARGUMENT;
    eng_enter_callback_scope(engine);
    nmo_status_t status = render_frame(engine, out);
    eng_leave_callback_scope(engine);
    return status;
}

static uint32_t *moveable_flags(nmo_engine_t *engine, nmo_object_id_t id)
{
    int32_t at = id != 0 ? eng_entity_index(engine, id) : -1;
    return at >= 0 ? &engine->entities.data[at].moveable_flags : NULL;
}

bool nmo_engine_entity_render_flags(nmo_engine_t *engine, nmo_object_id_t id, uint32_t *flags)
{
    const uint32_t *value = moveable_flags(engine, id);
    if (value == NULL) {
        return false;
    }
    *flags = *value;
    return true;
}

void nmo_engine_entity_set_render_flags(nmo_engine_t *engine, nmo_object_id_t id, uint32_t flags)
{
    uint32_t *value = moveable_flags(engine, id);
    if (value != NULL) {
        *value = flags;
    }
}

void nmo_engine_entity_set_render_priority(nmo_engine_t *engine, nmo_object_id_t id, int32_t priority)
{
    const int32_t index = eng_entity_index(engine, id);
    if (index >= 0) {
        engine->entities.data[index].render_priority = priority;
    }
}

void nmo_engine_render_set_options(nmo_engine_t *engine, uint32_t value)
{
    eng_render_settings(engine)->render_options = value;
}

void nmo_engine_render_set_shading(nmo_engine_t *engine, int32_t value)
{
    eng_render_settings(engine)->shading = value;
}

void nmo_engine_render_enable_textures(nmo_engine_t *engine, bool value)
{
    eng_render_settings(engine)->use_textures = value;
}

void nmo_engine_render_enable_wireframe(nmo_engine_t *engine, bool value)
{
    eng_render_settings(engine)->wireframe_layer = value;
}

void nmo_engine_render_clear_background(nmo_engine_t *engine, bool clear)
{
    eng_render_t *render = eng_render_settings(engine);
    if (clear) {
        render->render_options |= CK_RENDER_CLEARBACK;
    } else {
        render->render_options &= ~(uint32_t)CK_RENDER_CLEARBACK;
    }
}

void nmo_engine_render_set_depth_only(nmo_engine_t *engine, const char *attribute_name)
{
    const eng_attributes_t *attributes = &engine->attributes;

    for (size_t t = 0; t < attributes->types.count; t++) {

        const eng_attribute_type_t *type = &attributes->types.data[t];

        if (!type->present || type->name == NULL || strcmp(type->name, attribute_name) != 0) {

            continue;

        }

        for (size_t i = 0; i < attributes->values.count; i++) {

            uint32_t *flags = attributes->values.data[i].type == (int32_t)t

                                  ? moveable_flags(engine, attributes->values.data[i].object)

                                  : NULL;

            if (flags != NULL) {

                *flags |= VX_MOVEABLE_ZBUFONLY | VX_MOVEABLE_RENDERFIRST;

            }

        }

    }
}

bool nmo_engine_render_test_view(nmo_engine_t *engine, nmo_object_id_t object, bool hierarchy,
    bool *inside, bool *all_inside, nmo_rect_t *out)
{
    if (engine == NULL || inside == NULL || all_inside == NULL || out == NULL) return false;
    const eng_screen_mode_t *mode =
        &eng_screen_modes[engine->render.screen_mode >= 0 && engine->render.screen_mode < ENG_SCREEN_MODE_COUNT
                              ? engine->render.screen_mode
                              : 0];
    *inside = false;
    *all_inside = false;
    nmo_rect_t extents = {0, 0, 0, 0};
    int32_t entity = object != 0 ? eng_entity_index(engine, object) : -1;
    nmo_class_id_t class_id = object != 0 ? eng_object_class(engine, object) : 0;
    if (entity >= 0 && eng_is_child_class(engine, class_id, NMO_CID_3DENTITY)) {
        eng_matrix_t view;
        if (eng_camera_view_projection(engine, engine->render.camera, &view, NULL)) {
            int32_t viewport[4];
            eng_render_viewport(engine, viewport);
            *inside = hierarchy ? eng_entity_in_view_frustum_hierarchic(engine, entity, &view)
                               : eng_entity_in_view_frustum(engine, entity, &view, viewport, false);
            *all_inside = eng_entity_all_inside_frustum(engine, entity);
        }
        extents = engine->entities.data[entity].render_extents; /* GetRenderExtents */
    } else if (object != 0 && eng_is_child_class(engine, class_id, NMO_CID_2DENTITY)) {
        const eng_2d_t *flat = eng_2d_entity(engine, object);
        if (flat == NULL) {
            return false;
        }
        extents = flat->rect;
        const nmo_rect_t view = {0.0f, 0.0f, (float)mode->width, (float)mode->height};
        bool outside = extents.right < view.left || extents.left > view.right ||
                       extents.bottom < view.top || extents.top > view.bottom;
        if (!outside) {
            *inside = true;
            *all_inside = extents.left >= view.left && extents.right <= view.right &&
                         extents.top >= view.top && extents.bottom <= view.bottom;
        }
    } else {
        return false;
    }
    *out = extents;
    return true;
}
