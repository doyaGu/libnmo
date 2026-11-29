/**
 * @file state.c
 * @brief The render state the blocks change: what is shown, the draw list,
 *        entity render callbacks, environment maps, the viewport and options.
 *
 * Objects start shown or hidden as the file has them and keep the changes
 * blocks make (CKObject::Show). The frame a host draws is assembled from this
 * state by src/engine/frame/frame.c.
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
int32_t eng_render_priority(const eng_entity_t *entity)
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
bool eng_run_entity_callbacks(nmo_engine_t *engine, nmo_object_id_t entity,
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
void eng_drop_temporary_callbacks(nmo_engine_t *engine)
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
bool eng_hidden_by_parent(const nmo_engine_t *engine, const eng_entity_t *entity)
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
