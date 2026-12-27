/**
 * @file state.c
 * @brief The render state the blocks change: what is shown, the draw list,
 *        entity render callbacks, environment maps, the viewport and options.
 *
 * Objects start shown or hidden as the file has them and keep the changes
 * blocks make (CKObject::Show). The frame a host draws is assembled from this
 * state by src/engine/render/frame/frame.c.
 */

#include "context_internal.h"
#include "core/nmo_color.h"

#include "object/builtin/nmo_camera_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/builtin/nmo_object_schemas.h"
#include "object/nmo_class_ids.h"
#include "type/nmo_object_guids.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* CK_OBJECT_SHOWOPTION */

static void free_render(nmo_engine_t *engine, void *manager_state)
{
    (void)engine;
    eng_render_t *render = (eng_render_t *)manager_state;
    if (render == NULL) return;
    nmo_array_dispose(&render->vertices);
    nmo_array_dispose(&render->draws);
    nmo_array_dispose(&render->env_maps);
    nmo_array_dispose(&render->passes);
    nmo_array_dispose(&render->pass_firsts);
    nmo_array_dispose(&render->view_requests);
    nmo_array_dispose(&render->copy_requests);
    nmo_array_dispose(&render->copies);
    nmo_array_dispose(&render->views);
    nmo_array_dispose(&render->view_firsts);
    nmo_array_dispose(&render->entity_callbacks);
    nmo_array_dispose(&render->transparents);
}

nmo_engine_draw_t *eng_render_push(nmo_engine_t *engine)
{
    eng_render_t *render = eng_render_state(engine);
    nmo_engine_draw_t *draw = NULL;
    if (render == NULL || !NMO_ARRAY_PUSH(&render->draws, engine->world_allocator, draw)) {
        return NULL;
    }
    draw->stencil = render->stencil;
    return draw;
}

eng_render_t *eng_render_settings(nmo_engine_t *engine)
{
    eng_render_t *render = eng_render_state(engine);
    if (render != NULL && !render->settings_set) {
        render->settings_set = true;
        render->render_options = CK_RENDER_DEFAULTSETTINGS;
        render->shading = 2; /* GouraudShading */
        render->use_textures = true;
        render->wireframe_layer = false;
    }
    return render;
}

/* ============================================================================
 * Showing and hiding
 * ============================================================================ */

/* CKObject's VISIBLE and HIERACHICALHIDE flags, as Show left them or the file has them */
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
    eng_render_t *render = eng_render_state(engine);
    if (!render || width < 0 || height < 0 || (width == 0) != (height == 0)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    render->player_size = (eng_render_size_t){width, height};
    return NMO_OK;
}

void nmo_engine_retain_player_view(nmo_engine_t *engine)
{
    eng_render_t *render = eng_render_state(engine);
    if (render) ++render->player_views;
}

void nmo_engine_release_player_view(nmo_engine_t *engine)
{
    eng_render_t *render = eng_render_state(engine);
    if (render && render->player_views) --render->player_views;
}

eng_render_size_t eng_render_frame_size(const nmo_engine_t *engine)
{
    const eng_render_t *render = eng_render_state(engine);
    if (render == NULL) return (eng_render_size_t){0, 0};
    if (render->player_size.width) return render->player_size;
    const eng_screen_mode_t *mode = &eng_screen_modes[render->screen_mode];
    return (eng_render_size_t){mode->width, mode->height};
}

eng_render_size_t eng_render_player_size(const nmo_engine_t *engine)
{
    const eng_render_t *render = eng_render_state(engine);
    if (render == NULL) return (eng_render_size_t){0, 0};
    if (render->player_views) return eng_render_frame_size(engine);
    return render->player_size;
}

int32_t nmo_engine_screen_mode(const nmo_engine_t *engine)
{
    const eng_render_t *render = eng_render_state(engine);
    return render != NULL ? render->screen_mode : 0;
}

nmo_status_t nmo_engine_set_screen_mode(nmo_engine_t *engine, int32_t mode)
{
    eng_render_t *render = eng_render_state(engine);
    if (render == NULL || mode < 0 || mode >= ENG_SCREEN_MODE_COUNT) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    render->screen_mode = mode;
    return NMO_OK;
}

bool eng_push_draw(nmo_engine_t *engine, nmo_engine_draw_t **out)
{
    eng_render_t *render = eng_render_state(engine);
    if (render == NULL || !NMO_ARRAY_PUSH(&render->draws, engine->world_allocator, *out)) {
        return false;
    }
    (*out)->stencil = render->stencil;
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
    eng_render_t *render = eng_render_state(engine);
    if (render == NULL) return false;
    for (size_t i = 0; i < render->entity_callbacks.count; i++) {
        eng_entity_callback_t *known = &NMO_ARRAY_DATA(eng_entity_callback_t, &render->entity_callbacks)[i];
        if (known->entity == callback->entity && known->kind == callback->kind &&
            (callback->kind == ENG_ENTITY_RENDER || (known->fn == callback->fn && known->node == callback->node))) {
            *known = *callback;
            return true;
        }
    }
    eng_entity_callback_t *added = NULL;
    if (!NMO_ARRAY_PUSH(&render->entity_callbacks, engine->world_allocator, added)) {
        return false;
    }
    *added = *callback;
    return true;
}

void eng_remove_entity_callback(nmo_engine_t *engine, nmo_object_id_t entity, eng_entity_callback_kind_t kind,
                                eng_entity_callback_fn fn, int32_t node)
{
    eng_render_t *render = eng_render_state(engine);
    if (render == NULL) return;
    size_t kept = 0;
    for (size_t i = 0; i < render->entity_callbacks.count; i++) {
        const eng_entity_callback_t *callback = &NMO_ARRAY_DATA(eng_entity_callback_t, &render->entity_callbacks)[i];
        if (!(callback->entity == entity && callback->kind == kind && callback->fn == fn && callback->node == node)) {
            NMO_ARRAY_DATA(eng_entity_callback_t, &render->entity_callbacks)[kept++] = *callback;
        }
    }
    render->entity_callbacks.count = kept;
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
    uint32_t moveable = eng_entity_at(engine, index)->moveable_flags;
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
    eng_render_t *render = eng_render_state(engine);
    if (render == NULL) return false;
    bool found = false;
    for (size_t i = 0; i < render->entity_callbacks.count && !engine->shutdown_requested; i++) {
        eng_entity_callback_t callback = NMO_ARRAY_DATA(eng_entity_callback_t, &render->entity_callbacks)[i];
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
    eng_render_t *render = eng_render_state(engine);
    if (render == NULL) return;
    size_t kept = 0;
    for (size_t i = 0; i < render->entity_callbacks.count; i++) {
        if (!NMO_ARRAY_DATA(eng_entity_callback_t, &render->entity_callbacks)[i].temporary) {
            NMO_ARRAY_DATA(eng_entity_callback_t, &render->entity_callbacks)[kept++] = NMO_ARRAY_DATA(eng_entity_callback_t, &render->entity_callbacks)[i];
        }
    }
    render->entity_callbacks.count = kept;
}

/* Whether a 3D entity or one of its parents is hidden with its children */
bool eng_hidden_by_parent(const nmo_engine_t *engine, const eng_entity_t *entity)
{
    while (entity->parent >= 0) {
        entity = eng_entity_at(engine, entity->parent);
        if (eng_object_flags(engine, entity->id) & OBJECT_HIERARCHICAL_HIDE) {
            return true;
        }
    }
    return false;
}

bool eng_render_hidden_by_parent(const nmo_engine_t *engine, int32_t index)
{
    return index >= 0 && eng_hidden_by_parent(engine, eng_entity_at(engine, index));
}

bool eng_render_entity_drawn(nmo_engine_t *engine, nmo_object_id_t id)
{
    int32_t index = eng_entity_index(engine, id);
    if (index < 0) {
        return false;
    }
    const eng_entity_t *entity = eng_entity_at(engine, index);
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
    eng_render_t *render = eng_render_state(engine);
    if (render == NULL) return false;
    for (size_t m = 0; m < render->env_maps.count; m++) {
        eng_env_map_t *known = &NMO_ARRAY_DATA(eng_env_map_t, &render->env_maps)[m];
        if (known->entity == map->entity && known->behavior == map->behavior) {
            *known = *map;
            return true;
        }
    }
    eng_env_map_t *added = NULL;
    if (!NMO_ARRAY_PUSH(&render->env_maps, engine->world_allocator, added)) {
        return false;
    }
    *added = *map;
    return true;
}

/* CKRenderedScene::UpdateViewportSize: the attached camera's ratio (4:3 without one), centered
   in the render context */
static void eng_render_camera_ratio(nmo_engine_t *engine)
{
    eng_render_t *render = eng_render_state(engine);
    const eng_render_size_t size = eng_render_frame_size(engine);
    const nmo_camera_state_t *camera = render->camera != 0
        ? (const nmo_camera_state_t *)nmo_world_get(engine->world, render->camera, NMO_CID_CAMERA) : NULL;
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
    eng_render_t *render = eng_render_state(engine);
    if (render == NULL) { memset(out, 0, 4 * sizeof(*out)); return; }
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
    eng_render_t *render = eng_render_state(engine);
    if (render == NULL) return;
    render->viewport[0] = (int32_t)rect->left;
    render->viewport[1] = (int32_t)rect->top;
    render->viewport[2] = (int32_t)(rect->right - rect->left);
    render->viewport[3] = (int32_t)(rect->bottom - rect->top);
    render->viewport_set = true;
}

void eng_render_request_view(nmo_engine_t *engine, const eng_view_request_t *request)
{
    eng_render_t *render = eng_render_state(engine);
    if (render == NULL || render->making_views) {
        return;
    }
    for (size_t i = 0; i < render->view_requests.count; i++) {
        if (NMO_ARRAY_DATA(eng_view_request_t, &render->view_requests)[i].node == request->node) {
            NMO_ARRAY_DATA(eng_view_request_t, &render->view_requests)[i] = *request;
            return;
        }
    }
    eng_view_request_t *slot = NULL;
    if (NMO_ARRAY_PUSH(&render->view_requests, engine->world_allocator, slot)) {
        *slot = *request;
    }
}

bool eng_render_copy_buffer(nmo_engine_t *engine, nmo_object_id_t texture, int32_t face, const float src[4],
                            const float dest[4])
{
    eng_render_t *render = eng_render_state(engine);
    nmo_engine_buffer_copy_t *copy = NULL;
    if (!render || !NMO_ARRAY_PUSH(&render->copy_requests, engine->world_allocator, copy)) return false;
    copy->texture = texture;
    copy->face = face;
    memcpy(copy->src, src, sizeof(copy->src));
    memcpy(copy->dest, dest, sizeof(copy->dest));
    return true;
}

static uint32_t *moveable_flags(nmo_engine_t *engine, nmo_object_id_t id)
{
    int32_t at = id != 0 ? eng_entity_index(engine, id) : -1;
    return at >= 0 ? &eng_entity_at(engine, at)->moveable_flags : NULL;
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
        eng_entity_at(engine, index)->render_priority = priority;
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

        const eng_attribute_type_t *type = &NMO_ARRAY_DATA(eng_attribute_type_t, &attributes->types)[t];

        if (!type->present || type->name == NULL || strcmp(type->name, attribute_name) != 0) {

            continue;

        }

        eng_attr_iter_t it = eng_attr_iter_init(engine);
        for (const eng_attribute_t *attribute; (attribute = eng_attr_iter_next(&it)) != NULL;) {
            uint32_t *flags = attribute->type == (int32_t)t
                                  ? moveable_flags(engine, attribute->object)
                                  : NULL;
            if (flags != NULL) {
                *flags |= VX_MOVEABLE_ZBUFONLY | VX_MOVEABLE_RENDERFIRST;
            }
        }

    }
}

const eng_manager_desc_t eng_render_desc = {
    .name = "render",
    .state_size = sizeof(eng_render_t),
    .slot = ENG_MANAGER_SLOT_RENDER,
    .destroy = free_render,
};

/* The render context's state as the other modules read and change it */
nmo_object_id_t eng_render_camera(const nmo_engine_t *engine)
{
    const eng_render_t *render = eng_render_state(engine);
    return render != NULL ? render->camera : 0;
}

void eng_render_attach_camera(nmo_engine_t *engine, nmo_object_id_t camera)
{
    eng_render_t *render = eng_render_state(engine);
    if (render != NULL) render->camera = camera;
}

size_t eng_render_vertex_count(const nmo_engine_t *engine)
{
    const eng_render_t *render = eng_render_state(engine);
    return render != NULL ? render->vertices.count : 0u;
}

nmo_engine_vertex_t *eng_render_push_vertex(nmo_engine_t *engine)
{
    eng_render_t *render = eng_render_state(engine);
    nmo_engine_vertex_t *vertex = NULL;
    return render != NULL && NMO_ARRAY_PUSH(&render->vertices, engine->world_allocator, vertex) ? vertex : NULL;
}

nmo_engine_draw_t *eng_render_draws(nmo_engine_t *engine, size_t *count)
{
    const eng_render_t *render = eng_render_state(engine);
    if (render == NULL) {
        *count = 0;
        return NULL;
    }
    *count = render->draws.count;
    return render->draws.data;
}

nmo_engine_draw_t *eng_render_add_draw(nmo_engine_t *engine)
{
    eng_render_t *render = eng_render_state(engine);
    nmo_engine_draw_t *draw = NULL;
    return render != NULL && NMO_ARRAY_PUSH(&render->draws, engine->world_allocator, draw) ? draw : NULL;
}

nmo_engine_stencil_t *eng_render_stencil(nmo_engine_t *engine)
{
    eng_render_t *render = eng_render_state(engine);
    return render != NULL ? &render->stencil : NULL;
}

int32_t eng_render_screen_mode(const nmo_engine_t *engine)
{
    const eng_render_t *render = eng_render_state(engine);
    return render != NULL ? render->screen_mode : 0;
}

const float *eng_render_scene_view(const nmo_engine_t *engine)
{
    const eng_render_t *render = eng_render_state(engine);
    return render != NULL ? render->scene_view : NULL;
}

bool eng_render_pass_eye(const nmo_engine_t *engine, eng_matrix_t *out)
{
    const eng_render_t *render = eng_render_state(engine);
    if (render == NULL || !render->pass_eye_set) return false;
    memcpy(out->m, render->pass_eye, sizeof(out->m));
    return true;
}

uint32_t eng_render_ambient_light(const nmo_engine_t *engine)
{
    const eng_render_t *render = eng_render_state(engine);
    return render != NULL ? render->ambient_light : 0;
}

void eng_render_background(const nmo_engine_t *engine, uint32_t *argb, nmo_object_id_t *texture)
{
    const eng_render_t *render = eng_render_state(engine);
    if (argb != NULL) *argb = render != NULL ? render->background_color : 0;
    if (texture != NULL) *texture = render != NULL ? render->background_texture : 0;
}

int32_t eng_render_first_free_stencil_bit(nmo_engine_t *engine)
{
    eng_render_t *render = eng_render_state(engine);
    if (render == NULL) return 0;
    for (int32_t bit = 0; bit < 8; bit++) {
        if (!(render->stencil_used & (1u << bit))) {
            return bit;
        }
    }
    render->stencil_used = 0;
    return 0;
}

void eng_render_use_stencil_bits(nmo_engine_t *engine, uint32_t bits)
{
    eng_render_t *render = eng_render_state(engine);
    if (render != NULL) render->stencil_used |= bits;
}

void eng_render_push_quads(nmo_engine_t *engine, nmo_object_id_t object, const eng_vector_t *corners,
                           const float (*uvs)[2], const uint32_t *colors, int32_t quads,
                           nmo_object_id_t texture, int32_t source_blend, int32_t dest_blend)
{
    eng_render_t *render = eng_render_state(engine);
    if (render == NULL) return;
    int32_t first = (int32_t)render->vertices.count;
    eng_vector_t centre = {0.0f, 0.0f, 0.0f};
    for (int32_t q = 0; q < quads; q++) {
        static const int order[6] = {0, 1, 2, 0, 2, 3};
        for (int i = 0; i < 6; i++) {
            const eng_vector_t *p = &corners[4 * q + order[i]];
            nmo_engine_vertex_t *vertex = NULL;
            if (!NMO_ARRAY_PUSH(&render->vertices, engine->world_allocator, vertex)) {
                return;
            }
            *vertex = (nmo_engine_vertex_t){p->x, p->y, p->z, uvs[4 * q + order[i]][0], uvs[4 * q + order[i]][1],
                                            colors[q], 0.0f, 0.0f, 0.0f};
        }
        centre = corners[4 * q];
    }
    int32_t count = (int32_t)render->vertices.count - first;
    nmo_engine_draw_t *draw = count > 0 ? eng_render_push(engine) : NULL;
    if (draw == NULL) {
        return;
    }
    draw->kind = NMO_ENGINE_DRAW_TRIANGLES;
    draw->object = object;
    draw->first_vertex = first;
    draw->vertex_count = count;
    draw->texture = texture;
    draw->source_blend = source_blend;
    draw->dest_blend = dest_blend;
    draw->blend = true;
    draw->transparent = true;
    draw->no_z_test = true;
    draw->no_z_write = true;
    draw->world[0] = draw->world[5] = draw->world[10] = draw->world[15] = 1.0f;
    draw->world[12] = centre.x, draw->world[13] = centre.y, draw->world[14] = centre.z;
}

void nmo_engine_render_set_background_color(nmo_engine_t *engine, uint32_t argb)
{
    eng_render_t *render = eng_render_state(engine);
    if (render != NULL) render->background_color = argb;
}

void nmo_engine_render_set_background_texture(nmo_engine_t *engine, nmo_object_id_t texture)
{
    eng_render_t *render = eng_render_state(engine);
    if (render != NULL) render->background_texture = texture;
}

bool nmo_engine_render_set_background_material(nmo_engine_t *engine, nmo_object_id_t material)
{
    nmo_engine_material_t settings;
    if (material == 0 || !nmo_engine_material(engine, material, &settings)) return false;
    const nmo_color_t diffuse = {settings.diffuse[0], settings.diffuse[1],
                                 settings.diffuse[2], settings.diffuse[3]};
    nmo_engine_render_set_background_color(engine, nmo_color_to_argb32(&diffuse));
    nmo_engine_render_set_background_texture(engine, settings.texture);
    return true;
}

void nmo_engine_render_set_ambient_light(nmo_engine_t *engine, uint32_t argb)
{
    eng_render_t *render = eng_render_state(engine);
    if (render != NULL) render->ambient_light = argb;
}

void nmo_engine_render_set_fog_range(nmo_engine_t *engine, int32_t mode, float start, float end)
{
    eng_render_t *render = eng_render_state(engine);
    if (render == NULL) return;
    render->fog_mode = mode;
    render->fog_start = start;
    render->fog_end = end;
}

void nmo_engine_render_set_fog_appearance(nmo_engine_t *engine, float density, uint32_t argb)
{
    eng_render_t *render = eng_render_state(engine);
    if (render == NULL) return;
    render->fog_density = density;
    render->fog_color = argb;
}

uint32_t eng_render_options(const nmo_engine_t *engine)
{
    const eng_render_t *render = eng_render_state(engine);
    return render != NULL ? render->render_options : 0;
}
