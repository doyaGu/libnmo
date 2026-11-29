/** @file passes.c Deferred scene and shadow-map rendering. */

#include "render_effects_internal.h"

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
        eye = engine->entities.data[index].world;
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
        int32_t current = texture->current_slot;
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
            eng_texture_set_slot(texture, (current + 1) % 6);
        }
        return true;
    }
    memcpy(request.view.eye, eye.m, sizeof(request.view.eye));
    eng_visuals_request_pass(engine, &request);
    return true;
}

#define SHADOW_FOV 0.2f

static visuals_caster_t *shadow_caster(nmo_engine_t *engine, blk_t *b)
{
    visuals_t *visuals = eng_visuals_state(engine);
    const nmo_engine_projected_shadow_ports_t *ports = &eng_visuals_state(engine)->ports.projected_shadow;
    for (size_t i = 0; i < visuals->casters.count; i++) {
        if (visuals->casters.data[i].node == b->node) {
            return &visuals->casters.data[i];
        }
    }
    nmo_object_id_t camera = eng_create_object(engine, NMO_CID_TARGETCAMERA, "ShadowCaster Camera");
    nmo_object_id_t texture = eng_create_object(engine, NMO_CID_TEXTURE, "ShadowCaster Texture");
    nmo_object_id_t material = eng_create_object(engine, NMO_CID_MATERIAL, "SC Material");
    eng_material_t *shade = material != 0 ? eng_material(engine, material) : NULL;
    if (shade == NULL && material != 0) {
        shade = eng_material_new(engine, material);
    }
    eng_texture_t *image = texture != 0 ? eng_texture(engine, texture) : NULL;
    visuals_caster_t *caster = NULL;
    if (camera == 0 || shade == NULL || image == NULL || !ENG_RUNTIME_PUSH(engine, visuals->casters, caster)) {
        return NULL;
    }
    memset(caster, 0, sizeof(*caster));
    caster->node = b->node;
    caster->camera = camera;
    caster->texture = texture;
    caster->material = material;
    nmo_object_t *object = eng_own_object_module(engine, camera) ? eng_find_object(engine, camera) : NULL;
    nmo_camera_state_t *view = object != NULL
        ? (nmo_camera_state_t *)nmo_type_query_object_get_ancestor_state_by_guid(engine->types, object, CKPGUID_CAMERA)
        : NULL;
    if (view != NULL) {
        view->aspect_width = view->aspect_height = 1;
    }
    const float white[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    memcpy(shade->desc.diffuse, white, sizeof(white));
    memcpy(shade->desc.specular, white, sizeof(white));
    shade->desc.power = 0.0f;
    shade->desc.texture = texture;
    shade->desc.texture_blend = VXTEXTUREBLEND_DECAL;
    shade->desc.address_mode = VXTEXTURE_ADDRESSCLAMP;
    shade->desc.min_filter = shade->desc.mag_filter = VXTEXTUREFILTER_LINEAR;
    shade->desc.border_color = 0xFFFFFFFFu;
    int32_t size = get_local_int(b, ports->resolution, 64), power = size & -size;
    while (power < size) {
        power <<= 1;
    }
    eng_texture_create(engine, image, power, power, 0);
    return caster;
}

static void shadow_caster_remove(nmo_engine_t *engine, const visuals_caster_t *caster)
{
    int32_t type = eng_visuals_attribute_type_named(engine, "Shadow Caster Receiver");
    for (size_t i = 0; type >= 0 && i < engine->attributes.values.count; i++) {
        const eng_attribute_t *attribute = &engine->attributes.values.data[i];
        eng_mesh_copy_t *copy = attribute->type == type
            ? eng_mesh_copy(engine, nmo_engine_entity_mesh_id(engine, attribute->object)) : NULL;
        int32_t channel = copy != NULL ? eng_mesh_channel(copy, caster->material) : -1;
        if (channel >= 0) {
            eng_mesh_remove_channel(copy, channel);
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

bool nmo_engine_block_prepare_projected_shadow(nmo_engine_block_t *block)
{
    return shadow_caster(block->engine, block) != NULL;
}

void nmo_engine_block_remove_projected_shadow(nmo_engine_block_t *block)
{
    visuals_caster_t *caster = shadow_caster(block->engine, block);
    if (caster != NULL) {
        shadow_caster_remove(block->engine, caster);
    }
}

void nmo_engine_block_update_projected_shadow(nmo_engine_block_t *b, nmo_object_id_t target)
{
    nmo_engine_t *engine = b->engine;
    const nmo_engine_projected_shadow_ports_t *ports = &eng_visuals_state(engine)->ports.projected_shadow;
    int32_t index = eng_entity_index(engine, target);
    visuals_caster_t *caster = index >= 0 ? shadow_caster(engine, b) : NULL;
    if (caster == NULL) {
        return;
    }
    int32_t type = eng_visuals_attribute_type_named(engine, "Shadow Caster Receiver");
    size_t receivers = 0;
    for (size_t i = 0; type >= 0 && i < engine->attributes.values.count; i++) {
        receivers += engine->attributes.values.data[i].type == type;
    }
    if (receivers == 0) {
        return;
    }
    eng_set_camera_fov(engine, caster->camera, SHADOW_FOV);
    float tanfov = tanf(SHADOW_FOV * 0.5f);
    nmo_object_id_t light_id = nmo_engine_block_get_input_object(b, ports->light);
    int32_t light = light_id != 0 ? eng_entity_index(engine, light_id) : -1;
    eng_light_t *light_desc = light >= 0 ? eng_light(engine, light_id) : NULL;
    int32_t camera = eng_entity_index(engine, caster->camera);
    if (light < 0 || camera < 0) {
        return;
    }
    bool perspective = light_desc == NULL || light_desc->type != VX_LIGHTDIREC;
    eng_vector_t barycenter;
    eng_entity_bary_center(engine, index, &barycenter);
    float lmin = get_in_float(b, ports->min_distance, 5.0f), lmax = get_in_float(b, ports->max_distance, 50.0f);
    caster->soft = get_in_int(b, ports->soft, 0) != 0;

    /* RenderObjectsToTexture: the camera at the light, aimed at the hierarchy, backed off to fit it */
    eng_vector_t bmin = {0.0f, 0.0f, 0.0f}, bmax = {0.0f, 0.0f, 0.0f};
    eng_entity_hierarchical_box(engine, index, &bmin, &bmax);
    eng_vector_t center = vec_xyz((bmin.x + bmax.x) * 0.5f, (bmin.y + bmax.y) * 0.5f, (bmin.z + bmax.z) * 0.5f);
    const eng_matrix_t *lw = &engine->entities.data[light].world;
    eng_vector_t light_at = vec_xyz(lw->m[3][0], lw->m[3][1], lw->m[3][2]);
    eng_entity_set_position(engine, camera, &light_at, -1, false);
    eng_entity_look_at(engine, camera, &center, -1, false);
    eng_vector_t to_light = vec_sub(light_at, center);
    float distance = eng_vector_magnitude(&to_light);
    caster->render = distance < lmax;
    if (!caster->render) {
        distance = lmax;
    }
    float delta = (distance - lmin) / (lmax - lmin);
    caster->delta = delta >= 0.0f ? (delta < 1.0f ? delta : 1.0f) : 0.0f;
    eng_matrix_t inverse;
    eng_matrix_inverse(&inverse, &engine->entities.data[camera].world);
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
    const eng_matrix_t cam = engine->entities.data[camera].world;
    eng_matrix_inverse(&inverse, &cam);
    float near_plane = 1.0f, far_plane = 4000.0f;
    eng_camera_planes(engine, caster->camera, &near_plane, &far_plane);
    eng_vector_t bary_cam;
    eng_vector_transform(&bary_cam, &inverse, &barycenter);
    for (size_t i = 0; i < engine->attributes.values.count; i++) {
        const eng_attribute_t *attribute = &engine->attributes.values.data[i];
        int32_t o = attribute->type == type ? eng_entity_index(engine, attribute->object) : -1;
        eng_mesh_copy_t *copy = o >= 0 ? eng_mesh_copy(engine, nmo_engine_entity_mesh_id(engine, attribute->object)) : NULL;
        nmo_engine_mesh_t mesh;
        if (copy == NULL || !nmo_engine_mesh(engine, copy->mesh, &mesh)) {
            continue;
        }
        int32_t channel = eng_mesh_channel(copy, caster->material);
        eng_matrix_t to_cam;
        eng_matrix_multiply(&to_cam, &inverse, &engine->entities.data[o].world);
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
                copy->channels.data[channel].active = false;
                copy->version = eng_mesh_next_version(engine);
            }
            continue;
        }
        if (channel < 0) {
            channel = eng_mesh_add_channel(copy, caster->material);
            if (channel < 0) {
                continue;
            }
            copy->channels.data[channel].lit = false;
            copy->channels.data[channel].source_blend = VXBLEND_ZERO;
            copy->channels.data[channel].dest_blend = VXBLEND_SRCCOLOR;
            copy->channels.data[channel].mask = (uint16_t)(1u << channel);
        }
        copy->channels.data[channel].active = true;
        copy->version = eng_mesh_next_version(engine);
        if (!nmo_engine_object_is_visible(engine, attribute->object) || eng_entity_all_outside_frustum(engine, o)) {
            copy->channels.data[channel].active = false;
            continue;
        }
        /* AddChannel(material, FALSE): UVs of its own */
        nmo_engine_channel_t *ch = &copy->channels.data[channel];
        if (ch->uvs == NULL && mesh.vertex_count > 0) {
            ch->uvs = eng_mesh_alloc_uvs(copy, (size_t)mesh.vertex_count);
        }
        size_t stride = 2u * sizeof(float);
        int32_t count = ch->uvs != NULL ? mesh.vertex_count : 0;
        float *uvs = (float *)ch->uvs;
        nmo_face_t *faces = eng_mesh_copy_faces(engine, copy);
        uint32_t *flags = count > 0 ? (uint32_t *)calloc((size_t)count, sizeof(uint32_t)) : NULL;
        if (uvs == NULL || flags == NULL) {
            free(flags);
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
        free(flags);
        copy->version = eng_mesh_next_version(engine);
    }
}

static void shadow_caster_draw(nmo_engine_t *engine, int32_t index)
{
    nmo_object_id_t id = engine->entities.data[index].id;
    if (eng_object_visibility(engine, id) & 0x200) { /* IsHierarchicallyHide */
        return;
    }
    nmo_object_id_t mesh = nmo_engine_object_is_visible(engine, id) ? eng_visuals_shown_mesh(engine, id) : 0;
    if (mesh != 0) {
        nmo_engine_draw_t *draw = eng_render_entity_mesh(engine, id, mesh, &engine->entities.data[index].world, false);
        if (draw != NULL) {
            draw->blackened = true;
            draw->no_z_test = true;
        }
    }
    for (int32_t child = engine->entities.data[index].first_child; child >= 0;
         child = engine->entities.data[child].next_sibling) {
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
        draw->color = vxcolor_to_color(top);
        draw->color2 = vxcolor_to_color(bottom);
        draw->blend = true;
        draw->source_blend = draw->dest_blend = VXBLEND_ONE;
    }
}

void eng_visuals_shadow_caster_pass(nmo_engine_t *engine, int32_t node)
{
    visuals_caster_t *caster = NULL;
    visuals_t *visuals = eng_visuals_state(engine);
    for (size_t i = 0; i < visuals->casters.count; i++) {
        if (visuals->casters.data[i].node == node) {
            caster = &visuals->casters.data[i];
        }
    }
    int32_t camera = caster != NULL ? eng_entity_index(engine, caster->camera) : -1;
    nmo_engine_frame_t *frame = camera >= 0 ? eng_render_begin_pass(engine, caster->texture, 0) : NULL;
    if (frame == NULL) {
        return;
    }
    frame->camera = caster->camera;
    memcpy(frame->view, engine->entities.data[camera].world.m, sizeof(frame->view));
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
