/** @file passes.c Deferred scene and shadow-map rendering. */

#include "effects_internal.h"

#include "object/builtin/nmo_camera_schemas.h"

nmo_object_id_t nmo_engine_texture_view_camera(const nmo_engine_t *engine, nmo_object_id_t requested)
{
    return requested != 0 ? requested : eng_render_camera(engine);
}

uint32_t nmo_engine_texture_view_options(const nmo_engine_t *engine)
{
    return eng_render_options(engine);
}

bool nmo_engine_texture_exists(nmo_engine_t *engine, nmo_object_id_t target)
{
    const eng_texture_t *texture = target != 0 ? eng_texture(engine, target) : NULL;
    return texture != NULL && !texture->sprite;
}

bool nmo_engine_queue_texture_view(nmo_engine_t *engine, nmo_object_id_t target, const nmo_engine_texture_view_t *view)
{
    eng_texture_t *texture = eng_texture(engine, target);
    if (texture == NULL || texture->sprite) {
        return false;
    }
    nmo_object_id_t camera = view->camera;
    visuals_pass_request_t request = {0};
    request.texture = target;
    request.view.camera = camera;
    request.view.background_color = view->background_color;
    request.view.background_texture = view->background_texture;
    request.view.render_options = view->render_options & ~(uint32_t)CK_RENDER_DOBACKTOFRONT;
    int32_t index = camera != 0 ? eng_entity_index(engine, camera) : -1;
    eng_matrix_t eye;
    eng_matrix_identity(&eye);
    if (index >= 0) {
        eye = eng_entity_at(engine, index)->world;
    }
    if (view->cube_faces && nmo_engine_texture_cube_map(engine, target)) {
        if (!view->explicit_camera) {
            return false;
        }
        /* Each face's referential, at the camera */
        static const float faces[6][3][3] = {
            {{0, 0, -1}, {0, 1, 0}, {1, 0, 0}},  {{0, 0, 1}, {0, 1, 0}, {-1, 0, 0}},
            {{1, 0, 0}, {0, 0, -1}, {0, 1, 0}},  {{1, 0, 0}, {0, 0, 1}, {0, -1, 0}},
            {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}},   {{-1, 0, 0}, {0, 1, 0}, {0, 0, -1}}};
        request.view.has_fov = true;
        request.view.fov = 3.14159265358979f / 2.0f;
        bool face_by_face = view->face_by_face;
        int32_t current = eng_texture_current_slot(engine, texture->id);
        for (int32_t face = 0; face < 6; face++) {
            if (face_by_face && face != current) {
                continue;
            }
            eng_matrix_t at;
            eng_matrix_identity(&at);
            for (int r = 0; r < 3; r++) {
                for (int c = 0; c < 3; c++) {
                    at.m[r][c] = faces[face][r][c];
                }
                at.m[3][r] = eye.m[3][r];
            }
            memcpy(request.view.eye, at.m, sizeof(request.view.eye));
            request.slot = face;
            eng_visuals_request_pass(engine, &request);
        }
        if (face_by_face) {
            eng_texture_set_slot(engine, texture, (current + 1) % 6);
        }
        return true;
    }
    memcpy(request.view.eye, eye.m, sizeof(request.view.eye));
    eng_visuals_request_pass(engine, &request);
    return true;
}

#define SHADOW_FOV 0.2f

static visuals_caster_t *find_shadow_caster(nmo_engine_t *engine, int32_t node)
{
    visuals_t *visuals = eng_visuals_state(engine);
    for (size_t i = 0; i < visuals->casters.count; i++) {
        if (NMO_ARRAY_DATA(struct visuals_caster, &visuals->casters)[i].node == node) {
            return &NMO_ARRAY_DATA(struct visuals_caster, &visuals->casters)[i];
        }
    }
    return NULL;
}

static visuals_caster_t *shadow_caster(nmo_engine_t *engine, int32_t node, int32_t resolution)
{
    visuals_t *visuals = eng_visuals_state(engine);
    visuals_caster_t *existing = find_shadow_caster(engine, node);
    if (existing != NULL) {
        return existing;
    }
    nmo_object_id_t camera = eng_create_object(engine, NMO_CID_TARGETCAMERA, "ShadowCaster Camera");
    nmo_object_id_t texture = eng_create_object(engine, NMO_CID_TEXTURE, "ShadowCaster Texture");
    nmo_object_id_t material = eng_create_object(engine, NMO_CID_MATERIAL, "SC Material");
    nmo_material_state_t *shade = eng_material_mut(engine, material);
    eng_texture_t *image = texture != 0 ? eng_texture(engine, texture) : NULL;
    visuals_caster_t *caster = NULL;
    if (camera == 0 || shade == NULL || image == NULL || !NMO_ARRAY_PUSH(&visuals->casters, engine->world_allocator, caster)) {
        return NULL;
    }
    memset(caster, 0, sizeof(*caster));
    caster->node = node;
    caster->camera = camera;
    caster->texture = texture;
    caster->material = material;
    nmo_camera_state_t *view = eng_world_layer_mut(engine->world, camera, NMO_CID_CAMERA);
    if (view != NULL) {
        view->aspect_width = view->aspect_height = 1;
    }
    shade->diffuse = shade->specular = (nmo_color_t){1.0f, 1.0f, 1.0f, 1.0f};
    shade->power = 0.0f;
    shade->texture_blend = VXTEXTUREBLEND_DECAL;
    shade->address_mode = VXTEXTURE_ADDRESSCLAMP;
    shade->min_filter = shade->mag_filter = VXTEXTUREFILTER_LINEAR;
    shade->border_color = 0xFFFFFFFFu;
    eng_material_set_texture(engine, material, texture);
    int32_t size = resolution, power = size & -size;
    while (power < size) {
        power <<= 1;
    }
    eng_texture_create(engine, image, power, power, 0);
    return caster;
}

static void shadow_caster_remove(nmo_engine_t *engine, const visuals_caster_t *caster)
{
    int32_t type = eng_visuals_attribute_type_named(engine, "Shadow Caster Receiver");
    eng_attr_iter_t it = eng_attr_iter_init(engine);
    for (const eng_attribute_t *attribute; type >= 0 && (attribute = eng_attr_iter_next(&it)) != NULL;) {
        eng_mesh_handle_t *copy = attribute->type == type
            ? eng_mesh_handle(engine, nmo_engine_entity_mesh_id(engine, attribute->object)) : NULL;
        int32_t channel = copy != NULL ? eng_mesh_channel(copy, caster->material) : -1;
        if (channel >= 0) {
            eng_mesh_remove_channel(engine, copy, channel);
            copy->version = eng_mesh_next_version(engine);
        }
    }
}

static uint32_t shadow_classify(eng_vector_t p, float near_plane, float far_plane, float t)
{
    uint32_t flags = 0;
    if (p.z < near_plane) {
        flags |= VXCLIP_FRONT;
    } else if (p.z > far_plane) {
        flags |= VXCLIP_BACK;
    }
    if (p.x < -t * p.z) {
        flags |= VXCLIP_LEFT;
    } else if (p.x > t * p.z) {
        flags |= VXCLIP_RIGHT;
    }
    if (p.y < -t * p.z) {
        flags |= VXCLIP_BOTTOM;
    } else if (p.y > t * p.z) {
        flags |= VXCLIP_TOP;
    }
    return flags;
}

bool nmo_engine_block_prepare_projected_shadow(nmo_engine_block_t *block, int32_t resolution)
{
    return shadow_caster(block->engine, block->node, resolution) != NULL;
}

void nmo_engine_block_remove_projected_shadow(nmo_engine_block_t *block)
{
    visuals_caster_t *caster = find_shadow_caster(block->engine, block->node);
    if (caster != NULL) {
        shadow_caster_remove(block->engine, caster);
    }
}

bool nmo_engine_projected_shadow_has_receivers(const nmo_engine_t *engine)
{
    int32_t type = eng_visuals_attribute_type_named(engine, "Shadow Caster Receiver");
    eng_attr_iter_t it = eng_attr_iter_init(engine);
    for (const eng_attribute_t *attribute; type >= 0 && (attribute = eng_attr_iter_next(&it)) != NULL;) {
        if (attribute->type == type) {
            return true;
        }
    }
    return false;
}

void nmo_engine_block_update_projected_shadow(nmo_engine_block_t *b, nmo_object_id_t target,
    const nmo_engine_projected_shadow_params_t *params)
{
    nmo_engine_t *engine = b->engine;
    int32_t index = eng_entity_index(engine, target);
    visuals_caster_t *caster = (index >= 0 && params != NULL) ? find_shadow_caster(engine, b->node) : NULL;
    if (caster == NULL) {
        return;
    }
    int32_t type = eng_visuals_attribute_type_named(engine, "Shadow Caster Receiver");
    size_t receivers = 0;
    eng_attr_iter_t it = eng_attr_iter_init(engine);
    for (const eng_attribute_t *attribute; type >= 0 && (attribute = eng_attr_iter_next(&it)) != NULL;) {
        receivers += attribute->type == type;
    }
    if (receivers == 0) {
        return;
    }
    eng_set_camera_fov(engine, caster->camera, SHADOW_FOV);
    float tanfov = tanf(SHADOW_FOV * 0.5f);
    nmo_object_id_t light_id = params->light;
    int32_t light = light_id != 0 ? eng_entity_index(engine, light_id) : -1;
    const nmo_light_state_t *light_desc = light >= 0 ? eng_light(engine, light_id) : NULL;
    int32_t camera = eng_entity_index(engine, caster->camera);
    if (light < 0 || camera < 0) {
        return;
    }
    bool perspective = light_desc == NULL || light_desc->light_data.type != VX_LIGHTDIREC;
    eng_vector_t barycenter;
    eng_entity_bary_center(engine, index, &barycenter);
    float lmin = params->min_distance, lmax = params->max_distance;
    caster->soft = params->soft;

    /* RenderObjectsToTexture: the camera at the light, aimed at the hierarchy, backed off to fit it */
    eng_vector_t bmin = {0.0f, 0.0f, 0.0f}, bmax = {0.0f, 0.0f, 0.0f};
    eng_entity_hierarchical_box(engine, index, &bmin, &bmax);
    eng_vector_t center = vec_xyz((bmin.x + bmax.x) * 0.5f, (bmin.y + bmax.y) * 0.5f, (bmin.z + bmax.z) * 0.5f);
    const eng_matrix_t *lw = &eng_entity_at(engine, light)->world;
    eng_vector_t light_at = vec_xyz(lw->m[3][0], lw->m[3][1], lw->m[3][2]);
    eng_entity_set_position(engine, camera, &light_at, -1, false);
    eng_entity_look_at(engine, camera, &center, -1, false);
    eng_vector_t to_light = vec_sub(light_at, center);
    float distance = nmo_vector_magnitude(&to_light);
    caster->render = distance < lmax;
    if (!caster->render) {
        distance = lmax;
    }
    float delta = (distance - lmin) / (lmax - lmin);
    caster->delta = delta >= 0.0f ? (delta < 1.0f ? delta : 1.0f) : 0.0f;
    eng_matrix_t inverse;
    eng_matrix_inverse(&inverse, &eng_entity_at(engine, camera)->world);
    float minx = 0.0f, maxx = 0.0f, miny = 0.0f, maxy = 0.0f, minz = 0.0f;
    for (int k = 0; k < 8; k++) {
        eng_vector_t corner = vec_xyz((k & 1) ? bmax.x : bmin.x, (k & 2) ? bmax.y : bmin.y, (k & 4) ? bmax.z : bmin.z), p;
        eng_vector_transform(&p, &inverse, &corner);
        if (k == 0 || p.x < minx) minx = p.x;
        if (k == 0 || p.x > maxx) maxx = p.x;
        if (k == 0 || p.y < miny) miny = p.y;
        if (k == 0 || p.y > maxy) maxy = p.y;
        if (k == 0 || p.z < minz) minz = p.z;
    }
    maxx -= minx;
    maxy -= miny;
    float fit = (maxx > maxy ? maxx : maxy) * 0.5f / tanfov;
    eng_vector_t back = {0.0f, 0.0f, -(fit - minz)};
    eng_entity_translate(engine, camera, &back, camera, false);
    visuals_pass_request_t request;
    memset(&request, 0, sizeof(request));
    request.node = b->node;
    request.shadow = true;
    request.texture = caster->texture;
    eng_visuals_request_pass(engine, &request);
    bool in_range = caster->render;

    /* The receivers: the channel and its UVs from the light */
    const eng_matrix_t cam = eng_entity_at(engine, camera)->world;
    eng_matrix_inverse(&inverse, &cam);
    float near_plane = 1.0f, far_plane = 4000.0f;
    eng_camera_planes(engine, caster->camera, &near_plane, &far_plane);
    eng_vector_t bary_cam;
    eng_vector_transform(&bary_cam, &inverse, &barycenter);
    it = eng_attr_iter_init(engine);
    for (const eng_attribute_t *attribute; (attribute = eng_attr_iter_next(&it)) != NULL;) {
        int32_t o = attribute->type == type ? eng_entity_index(engine, attribute->object) : -1;
        eng_mesh_handle_t *copy = o >= 0 ? eng_mesh_handle(engine, nmo_engine_entity_mesh_id(engine, attribute->object)) : NULL;
        nmo_engine_mesh_t mesh;
        if (copy == NULL || !nmo_engine_mesh(engine, copy->mesh, &mesh)) {
            continue;
        }
        int32_t channel = eng_mesh_channel(copy, caster->material);
        eng_matrix_t to_cam;
        eng_matrix_multiply(&to_cam, &inverse, &eng_entity_at(engine, o)->world);
        bool outside = !in_range;
        if (!outside) { /* !VxIntersect::FrustumOBB, by the box's corners */
            eng_vector_t lmin_box, lmax_box;
            eng_entity_local_box(engine, o, &lmin_box, &lmax_box);
            uint32_t all = 0xFFFFFFFFu;
            for (int k = 0; k < 8; k++) {
                eng_vector_t corner = vec_xyz((k & 1) ? lmax_box.x : lmin_box.x, (k & 2) ? lmax_box.y : lmin_box.y,
                                              (k & 4) ? lmax_box.z : lmin_box.z), p;
                eng_vector_transform(&p, &to_cam, &corner);
                all &= shadow_classify(p, near_plane, far_plane, tanfov);
            }
            outside = all != 0;
        }
        if (outside) {
            if (channel >= 0) {
                eng_mesh_channel_set_active(engine, copy, channel, false);
                copy->version = eng_mesh_next_version(engine);
            }
            continue;
        }
        if (channel < 0) {
            channel = eng_mesh_add_channel(engine, copy, caster->material);
            if (channel < 0) {
                continue;
            }
            eng_mesh_channel_set_lit(engine, copy, channel, false);
            eng_mesh_channel_set_blend(engine, copy, channel, VXBLEND_ZERO, VXBLEND_SRCCOLOR);
        }
        eng_mesh_channel_set_active(engine, copy, channel, true);
        copy->version = eng_mesh_next_version(engine);
        if (!nmo_engine_object_is_visible(engine, attribute->object) || eng_entity_all_outside_frustum(engine, o)) {
            eng_mesh_channel_set_active(engine, copy, channel, false);
            continue;
        }
        /* AddChannel(material, FALSE): UVs of its own */
        float *uvs = mesh.vertex_count > 0 ? eng_mesh_channel_uvs_mut(engine, copy, channel) : NULL;
        size_t stride = 2u * sizeof(float);
        int32_t count = uvs != NULL ? mesh.vertex_count : 0;
        nmo_face_t *faces = eng_mesh_faces_mut(engine, copy->mesh);
        uint32_t *flags = count > 0 ? (uint32_t *)eng_storage_calloc(engine->host_allocator, (size_t)count, sizeof(uint32_t)) : NULL;
        if (uvs == NULL || flags == NULL) {
            eng_storage_free(engine->host_allocator, flags);
            continue;
        }
        eng_vector_t camdir;
        eng_entity_orientation(engine, camera, &camdir, NULL, NULL, o);
        eng_matrix_t m = to_cam;
        if (!perspective) {
            float tx = 0.5f / maxx, ty = 1.0f / maxy;
            for (int r = 0; r < 4; r++) {
                m.m[r][0] *= tx;
                m.m[r][1] = -(m.m[r][1] * ty);
            }
            m.m[3][0] += 0.5f;
            m.m[3][1] += 0.5f;
        }
        for (int32_t v = 0; v < count && v < mesh.vertex_count; v++) {
            const nmo_vector_t *q = &copy->vertices[v].position;
            eng_vector_t local = vec_xyz(q->x, q->y, q->z), p;
            eng_vector_transform(&p, &m, &local);
            float *uv = (float *)((uint8_t *)uvs + (size_t)v * stride);
            if (perspective) {
                flags[v] = shadow_classify(p, bary_cam.z, far_plane, tanfov);
                float inv = 0.5f / (tanfov * p.z);
                uv[0] = 0.5f + p.x * inv;
                uv[1] = 0.5f - p.y * inv;
            } else {
                uv[0] = p.x;
                uv[1] = p.y;
                flags[v] = (p.z < bary_cam.z ? VXCLIP_FRONT : 0u) | (uv[0] < 0.0f ? VXCLIP_LEFT : 0u) |
                           (uv[0] > 1.0f ? VXCLIP_RIGHT : 0u) | (uv[1] < 0.0f ? VXCLIP_TOP : 0u) |
                           (uv[1] > 1.0f ? VXCLIP_BOTTOM : 0u);
            }
        }
        uint16_t bit = (uint16_t)(1u << channel);
        for (int32_t f = 0; faces != NULL && f < mesh.face_count; f++) {
            const uint16_t *k = &mesh.indices[f * 3];
            bool clipped = k[0] < count && k[1] < count && k[2] < count && (flags[k[0]] & flags[k[1]] & flags[k[2]]) != 0;
            const nmo_vector_t *n = &faces[f].normal;
            if (!clipped && n->x * camdir.x + n->y * camdir.y + n->z * camdir.z < 0.0f) {
                faces[f].channel_mask |= bit;
            } else {
                faces[f].channel_mask &= (uint16_t)~bit;
            }
        }
        eng_storage_free(engine->host_allocator, flags);
        copy->version = eng_mesh_next_version(engine);
    }
}

static void shadow_caster_draw(nmo_engine_t *engine, int32_t index)
{
    nmo_object_id_t id = eng_entity_at(engine, index)->id;
    if (eng_object_visibility(engine, id) & 0x200) { /* IsHierarchicallyHide */
        return;
    }
    nmo_object_id_t mesh = nmo_engine_object_is_visible(engine, id) ? eng_visuals_shown_mesh(engine, id) : 0;
    if (mesh != 0) {
        nmo_engine_draw_t *draw = eng_render_entity_mesh(engine, id, mesh, &eng_entity_at(engine, index)->world, false);
        if (draw != NULL) {
            draw->blackened = true;
            draw->no_z_test = true;
        }
    }
    for (int32_t child = eng_entity_at(engine, index)->first_child; child >= 0;
         child = eng_entity_at(engine, child)->next_sibling) {
        shadow_caster_draw(engine, child);
    }
}

static void shadow_caster_fill(nmo_engine_t *engine, const nmo_engine_frame_t *frame, const float top[4],
                               const float bottom[4])
{
    nmo_engine_draw_t *draw = eng_render_push(engine);
    if (draw != NULL) {
        draw->kind = NMO_ENGINE_DRAW_QUAD;
        draw->rect[2] = (float)frame->width;
        draw->rect[3] = (float)frame->height;
        const nmo_color_t ct = {top[0], top[1], top[2], top[3]};
        const nmo_color_t cb = {bottom[0], bottom[1], bottom[2], bottom[3]};
        draw->color = nmo_color_to_argb32_truncated(&ct);
        draw->color2 = nmo_color_to_argb32_truncated(&cb);
        draw->blend = true;
        draw->source_blend = draw->dest_blend = VXBLEND_ONE;
    }
}

void eng_visuals_shadow_caster_pass(nmo_engine_t *engine, int32_t node)
{
    visuals_caster_t *caster = NULL;
    visuals_t *visuals = eng_visuals_state(engine);
    for (size_t i = 0; i < visuals->casters.count; i++) {
        if (NMO_ARRAY_DATA(struct visuals_caster, &visuals->casters)[i].node == node) {
            caster = &NMO_ARRAY_DATA(struct visuals_caster, &visuals->casters)[i];
        }
    }
    int32_t camera = caster != NULL ? eng_entity_index(engine, caster->camera) : -1;
    nmo_engine_frame_t *frame = camera >= 0 ? eng_render_begin_pass(engine, caster->texture, 0) : NULL;
    if (frame == NULL) {
        return;
    }
    frame->camera = caster->camera;
    memcpy(frame->view, eng_entity_at(engine, camera)->world.m, sizeof(frame->view));
    frame->orthographic = false;
    eng_camera_fov(engine, caster->camera, &frame->fov);
    eng_camera_planes(engine, caster->camera, &frame->near_plane, &frame->far_plane);
    frame->background_color = 0xFFFFFFFFu;
    frame->background_texture = 0;
    frame->render_options = CK_RENDER_CLEARBACK | CK_RENDER_CLEARZ | CK_RENDER_CLEARVIEWPORT;
    nmo_engine_frame_t view = *frame;
    if (caster->render) {
        nmo_engine_block_t handle = {engine, node};
        int32_t index = eng_entity_index(engine, nmo_engine_block_target(&handle));
        if (index >= 0) {
            shadow_caster_draw(engine, index);
        }
        const float lift[4] = {caster->delta, caster->delta, caster->delta, caster->delta};
        shadow_caster_fill(engine, &view, lift, lift);
        if (caster->soft) {
            const float white[4] = {1.0f, 1.0f, 1.0f, 1.0f}, gray[4] = {0.2f, 0.2f, 0.2f, 1.0f};
            shadow_caster_fill(engine, &view, white, gray);
        }
    }
    eng_render_end_pass(engine);
}
