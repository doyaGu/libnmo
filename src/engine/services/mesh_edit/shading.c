/** @file mesh_shading.c Reflection, refraction, bump, cel and anisotropic mapping. */

#include "mesh_edit.h"
#include "../../render/context/context.h"
#include "../../objects/material/material.h"
#include "core/nmo_color.h"
#include "engine/sdk/nmo_engine_mesh.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"
#include "type/nmo_type_guids.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_query.h"

#include <math.h>
#include <string.h>

static uint32_t vxcolor_to_color(const float c[4])
{
    const nmo_color_t color = {c[0], c[1], c[2], c[3]};
    return nmo_color_to_argb32_truncated(&color);
}

static float *uv_of(float *uvs, size_t stride, int32_t v)
{
    return (float *)((uint8_t *)uvs + (size_t)v * stride);
}

/* VxVector of `to` - `from`, normalised as the DLL inlines it (1 / sqrt, no zero test) */
static eng_vector_t unit_toward(const eng_vector_t *from, const eng_vector_t *to)
{
    eng_vector_t d = {to->x - from->x, to->y - from->y, to->z - from->z};
    double inv = 1.0 / sqrt((double)(d.x * d.x + d.z * d.z + d.y * d.y));
    return (eng_vector_t){(float)(d.x * inv), (float)(d.y * inv), (float)(d.z * inv)};
}

static float dot3(const eng_vector_t *a, const eng_vector_t *c)
{
    return a->x * c->x + a->y * c->y + a->z * c->z;
}

/* A material made at run time with the toolbox's shading look: white diffuse and ambient, no
   emissive or specular, its texture wrapped and modulated */
static nmo_object_id_t shading_material(nmo_engine_t *engine, const char *name)
{
    nmo_object_id_t id = eng_create_object(engine, NMO_CID_MATERIAL, name);
    nmo_material_state_t *material = eng_material_mut(engine, id);
    if (material == NULL) {
        return 0;
    }
    const float black[4] = {0.0f, 0.0f, 0.0f, 1.0f}, white[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    memcpy(&material->emissive, black, sizeof(black));
    memcpy(&material->diffuse, white, sizeof(white));
    memcpy(&material->specular, black, sizeof(black));
    memcpy(&material->ambient, white, sizeof(white));
    material->address_mode = VXTEXTURE_ADDRESSWRAP;
    material->texture_blend = VXTEXTUREBLEND_MODULATE;
    return id;
}

/* CKBitmapData::SetPixel of an ARGB color */
static void put_pixel(eng_surface_t *surface, int32_t x, int32_t y, uint32_t argb)
{
    uint8_t *p = &surface->rgba[4 * ((size_t)y * (size_t)surface->width + (size_t)x)];
    p[0] = (uint8_t)(argb >> 16);
    p[1] = (uint8_t)(argb >> 8);
    p[2] = (uint8_t)argb;
    p[3] = (uint8_t)(argb >> 24);
}

/* A texture made at run time (CKTexture::Create(width, height, 32)); NULL for none */
static eng_surface_t *made_texture(nmo_engine_t *engine, const char *name, int32_t width, int32_t height,
                                   nmo_object_id_t *out)
{
    nmo_object_id_t id = eng_create_object(engine, NMO_CID_TEXTURE, name);
    eng_texture_t *texture = id != 0 ? eng_texture(engine, id) : NULL;
    *out = id;
    if (texture == NULL || !eng_texture_create(engine, texture, width, height, 0)) {
        return NULL;
    }
    eng_surface_t *surface = eng_texture_surface_mut(engine, texture, -1);
    return surface != NULL && surface->rgba != NULL ? surface : NULL;
}

/* CKMesh::AddChannel(material, TRUE): the new channel with a copy of the mesh's UVs; -1 for none */
int32_t eng_add_mesh_uv_channel(nmo_engine_t *engine, eng_mesh_handle_t *copy, nmo_object_id_t material)
{
    size_t stride = 0;
    int32_t count = 0;
    const float *own = eng_mesh_uvs(engine, copy, -1, &stride, &count);
    int32_t channel = eng_mesh_add_channel(engine, copy, material);
    if (channel < 0 || own == NULL || count <= 0) {
        return channel;
    }
    float *uvs = eng_mesh_channel_uvs_mut(engine, copy, channel);
    for (int32_t v = 0; uvs != NULL && v < count; v++) {
        const float *uv = (const float *)((const uint8_t *)own + (size_t)v * stride);
        uvs[2 * v] = uv[0];
        uvs[2 * v + 1] = uv[1];
    }
    return channel;
}

/*
 * TT_CelShading: On adds a channel (replacing the mesh's colour: source ONE,
 * dest ZERO, lit) whose "Mat CelShading" reads a 16 x 1 "Tex CelShading" of
 * three tones of Color, and keeps smooth normals (the face normals round
 * each position summed); each frame the channel's U is 1 less how much each
 * vertex faces away from the Light. As in the DLL, after On the UVs written
 * are channel 0's. With Outline, On also has the target drawn again over
 * everything after it renders, in wireframe, from then on.
 */
/* TT_CelShading's outline (the target's post render callback): its mesh rendered again in the
   wireframe global render mode with the Z test always passing, so its edges show over everything */
static void cel_outline(nmo_engine_t *engine, nmo_object_id_t entity, int32_t node, bool transparent)
{
    (void)node;
    int32_t index = eng_entity_index(engine, entity);
    nmo_object_id_t mesh = index >= 0 ? nmo_engine_entity_mesh_id(engine, entity) : 0;
    nmo_engine_draw_t *draw =
        mesh != 0 ? eng_render_entity_mesh(engine, entity, mesh, &eng_entity_at(engine, index)->world, transparent)
                  : NULL;
    if (draw != NULL) {
        draw->wireframe = true;
        draw->no_z_test = true;
    }
}


static const nmo_mesh_state_t *mapped_mesh(nmo_engine_t *engine, nmo_object_id_t mesh)
{
    return mesh != 0 ? nmo_world_get(engine->world, mesh, NMO_CID_MESH) : NULL;
}

bool nmo_engine_reflect_mesh_uvs(nmo_engine_t *engine, nmo_object_id_t target, nmo_object_id_t camera_id)
{
    if (engine == NULL) return false;
    int32_t entity = eng_entity_index(engine, target);
    if (entity < 0) return false;
    const nmo_3dentity_state_t *state =
        (const nmo_3dentity_state_t *)nmo_world_get(engine->world, target, NMO_CID_3DENTITY);
    eng_mesh_handle_t *mesh =
        state != NULL ? eng_mesh_handle(engine, nmo_world_ref(engine->world, target, &state->current_mesh)) : NULL;
    nmo_engine_mesh_t desc;
    if (mesh == NULL || !nmo_engine_mesh(engine, mesh->mesh, &desc)) {
        return false;
    }
    int32_t camera = eng_entity_index(engine, camera_id);
    eng_vector_t eye = camera >= 0 ? eng_entity_position(engine, camera, entity)
                                   : (eng_vector_t){0.0f, 0.0f, 0.0f};
    for (int32_t i = 0; i < desc.vertex_count; i++) {
        nmo_vertex_t *v = &mesh->vertices[i];
        eng_vector_t e = {eye.x - v->position.x, eye.y - v->position.y, eye.z - v->position.z};
        eng_vector_normalize(&e);
        float d = 2.0f * (v->normal.x * e.x + v->normal.y * e.y + v->normal.z * e.z);
        eng_vector_t r = {d * v->normal.x - e.x, d * v->normal.y - e.y, d * v->normal.z - e.z};
        eng_vector_normalize(&r);
        v->uv.x = (r.x + 1.0f) * 0.5f;
        v->uv.y = (r.z + 1.0f) * 0.5f;
    }
    mesh->version = eng_mesh_next_version(engine);
    return true;
}

bool nmo_engine_map_mesh_uvs(nmo_engine_t *engine, nmo_object_id_t entity, int32_t channel, bool planar,
                             float rotate, const float offset[2], const float tile[2])
{
    if (engine == NULL || offset == NULL || tile == NULL) return false;
    int32_t target = eng_entity_index(engine, entity);
    if (target < 0) return false;
    uint32_t count = 0;
    eng_mesh_handle_t *copy = eng_deformation_mesh(engine, entity, &count);
    if (copy == NULL) {
        return false;
    }
    size_t stride = 0;
    int32_t uv_count = 0;
    float *uvs = eng_mesh_uvs(engine, copy, channel, &stride, &uv_count);
    if (uvs == NULL) {
        return false; /* the DLL writes through a missing channel */
    }
    int32_t n = (int32_t)count < uv_count ? (int32_t)count : uv_count;
    float umin = 0.0f, vmin = 0.0f, umax = 1.0f, vmax = 1.0f;
    if (planar) {
        eng_vector_t min = {0, 0, 0}, max = {0, 0, 0};
        eng_entity_local_box(engine, target, &min, &max);
        float sx = (float)(1.0 / (max.x - min.x)), sz = (float)(1.0 / (min.z - max.z));
        for (int32_t v = 0; v < n; v++) {
            float *uv = uv_of(uvs, stride, v);
            uv[0] = (copy->vertices[v].position.x - min.x) * sx;
            uv[1] = (copy->vertices[v].position.z - max.z) * sz;
        }
    } else if (n > 0) {
        umin = umax = uvs[0];
        vmin = vmax = uvs[1];
        for (int32_t v = 0; v + 1 < n; v++) {
            const float *uv = uv_of(uvs, stride, v);
            if (umin <= uv[0]) {
                if (umax < uv[0]) {
                    umax = uv[0];
                }
            } else {
                umin = uv[0];
            }
            if (vmin <= uv[1]) {
                if (vmax < uv[1]) {
                    vmax = uv[1];
                }
            } else {
                vmin = uv[1];
            }
        }
    }
    float half = (float)((umax - umin) * 0.5);
    double s = sin((double)rotate), c = cos((double)rotate);
    for (int32_t v = 0; v < n; v++) {
        float *uv = uv_of(uvs, stride, v);
        float a = vmax - uv[1] - half - vmin;
        float d = uv[0] - half - umin;
        uv[0] = (float)(s * a + c * d);
        uv[1] = (float)(c * a - s * d);
        uv[0] = tile[0] * uv[0] + half + umin;
        uv[1] = half - tile[1] * uv[1] + vmin;
        uv[0] = offset[0] + uv[0];
        uv[1] = offset[1] + uv[1];
    }
    copy->version = eng_mesh_next_version(engine);
    return true;
}

bool nmo_engine_refract_mesh_uvs(nmo_engine_t *engine, nmo_object_id_t entity,
                                 nmo_object_id_t camera_id, int32_t channel, float depth, float factor)
{
    if (engine == NULL) return false;
    int32_t target = eng_entity_index(engine, entity), camera = eng_entity_index(engine, camera_id);
    if (target < 0 || camera < 0) return false;
    eng_vector_t eye = eng_entity_position(engine, camera, target);
    uint32_t count = 0;
    eng_mesh_handle_t *copy = eng_deformation_mesh(engine, entity, &count);
    if (copy == NULL) {
        return false;
    }
    eng_vector_t min = {0, 0, 0}, max = {0, 0, 0};
    eng_entity_local_box(engine, target, &min, &max);
    float sx = (float)(1.0 / (max.x - min.x)), sz = (float)(1.0 / (max.z - min.z));
    size_t stride = 0;
    int32_t uv_count = 0;
    float *uvs = eng_mesh_uvs(engine, copy, channel, &stride, &uv_count);
    for (int32_t v = 0; uvs != NULL && v < uv_count && (uint32_t)v < count; v++) {
        const nmo_vector_t *p = &copy->vertices[v].position, *nrm = &copy->vertices[v].normal;
        eng_vector_t to = {eye.x - p->x, eye.y - p->y, eye.z - p->z};
        eng_vector_normalize(&to);
        eng_vector_t ray = {-(factor * nrm->x + to.x), -(to.y + factor * nrm->y), -(to.z + factor * nrm->z)};
        eng_vector_normalize(&ray);
        float t = (p->y - depth) / ray.y;
        float *uv = uv_of(uvs, stride, v);
        uv[0] = (ray.x * t + p->x - min.x) * sx;
        uv[1] = (ray.z * t + p->z - min.z) * sz;
    }
    copy->version = eng_mesh_next_version(engine);
    return true;
}

bool nmo_engine_bump_mesh_uvs(nmo_engine_t *engine, nmo_object_id_t entity, int32_t channel,
                              nmo_vector_t at, float emboss, bool capture,
                              const void *saved_uvs, size_t saved_size,
                              void **out_saved, size_t *out_saved_size)
{
    if (out_saved != NULL) *out_saved = NULL;
    if (out_saved_size != NULL) *out_saved_size = 0;
    if (engine == NULL) return false;
    nmo_object_id_t mesh = nmo_engine_entity_mesh_id(engine, entity);
    const nmo_mesh_state_t *state = mesh != 0 ? nmo_world_get(engine->world, mesh, NMO_CID_MESH) : NULL;
    eng_mesh_handle_t *copy = state != NULL ? eng_mesh_handle(engine, mesh) : NULL;
    if (copy == NULL) {
        return false;
    }
    size_t stride = 0;
    int32_t uv_count = 0;
    float *uvs = eng_mesh_uvs(engine, copy, channel, &stride, &uv_count);
    float *captured = NULL;
    const float *saved = (const float *)saved_uvs;
    uint32_t held = saved_uvs != NULL ? (uint32_t)(saved_size / (2u * sizeof(float))) : 0;
    if (capture) {
        captured = (float *)eng_storage_alloc(
            engine->host_allocator, (size_t)(uv_count > 0 ? uv_count : 1) * 2u * sizeof(float));
        for (int32_t v = 0; captured != NULL && uvs != NULL && v < uv_count; v++) {
            const float *uv = uv_of(uvs, stride, v);
            captured[2 * v] = uv[0];
            captured[2 * v + 1] = uv[1];
        }
        if (captured != NULL && uvs != NULL) {
            saved = captured;
            held = (uint32_t)uv_count;
            if (out_saved != NULL && out_saved_size != NULL) {
                *out_saved = captured;
                *out_saved_size = (size_t)uv_count * 2u * sizeof(float);
                captured = NULL;
            }
        }
    }
    uint32_t vertices = state->vertex_count;
    for (uint32_t f = 0; uvs != NULL && saved != NULL && state->face_vertex_indices != NULL && f < state->face_count; f++) {
        const uint16_t *k = &state->face_vertex_indices[3u * f];
        if (k[0] >= vertices || k[1] >= vertices || k[2] >= vertices || k[0] >= held || k[1] >= held ||
            k[2] >= held || (int32_t)k[0] >= uv_count || (int32_t)k[1] >= uv_count || (int32_t)k[2] >= uv_count) {
            continue;
        }
        const nmo_vector_t *qa = &copy->vertices[k[0]].position, *qb = &copy->vertices[k[1]].position;
        const nmo_vector_t *qc = &copy->vertices[k[2]].position;
        eng_vector_t pa = {qa->x, qa->y, qa->z}, pb = {qb->x, qb->y, qb->z}, pc = {qc->x, qc->y, qc->z};
        eng_vector_t la = unit_toward(&pa, &at), ab = unit_toward(&pa, &pb), ac = unit_toward(&pa, &pc);
        float *uv = uv_of(uvs, stride, k[0]);
        uv[0] = dot3(&ab, &la) * emboss + saved[2 * k[0]];
        uv[1] = dot3(&la, &ac) * emboss + saved[2 * k[0] + 1];
        eng_vector_t lb = unit_toward(&pb, &at), bc = unit_toward(&pb, &pc), ba = unit_toward(&pb, &pa);
        uv = uv_of(uvs, stride, k[1]);
        uv[0] = dot3(&bc, &lb) * emboss + saved[2 * k[1]];
        uv[1] = dot3(&lb, &ba) * emboss + saved[2 * k[1] + 1];
        eng_vector_t lc = unit_toward(&pc, &at), ca = unit_toward(&pc, &pa), cb = unit_toward(&pc, &pb);
        uv = uv_of(uvs, stride, k[2]);
        uv[0] = dot3(&ca, &lc) * emboss + saved[2 * k[2]];
        uv[1] = dot3(&cb, &lc) * emboss + saved[2 * k[2] + 1];
    }
    eng_storage_free(engine->host_allocator, captured);
    copy->version = eng_mesh_next_version(engine);
    return true;
}

int32_t nmo_engine_prepare_cel_shading(nmo_engine_t *engine, nmo_object_id_t entity,
                                       const float color[4], bool outline,
                                       void **out_normals, size_t *out_normals_size)
{
    if (out_normals != NULL) *out_normals = NULL;
    if (out_normals_size != NULL) *out_normals_size = 0;
    if (engine == NULL || color == NULL) return -1;
    nmo_object_id_t mesh = nmo_engine_entity_mesh_id(engine, entity);
    const nmo_mesh_state_t *state = mapped_mesh(engine, mesh);
    eng_mesh_handle_t *copy = state != NULL ? eng_mesh_handle(engine, mesh) : NULL;
    if (copy == NULL) return -1;
    int32_t channel;
    uint32_t count = state->vertex_count;
    nmo_object_id_t material = shading_material(engine, "Mat CelShading");
    nmo_object_id_t texture = 0;
    eng_surface_t *surface = made_texture(engine, "Tex CelShading", 16, 1, &texture);
    if (surface != NULL) {
        for (int32_t x = 0; x < 16; x++) {
            float add = x < 3 ? 0.0f : x < 8 ? 0.5f : 1.0f;
            const float tone[4] = {(float)((color[0] + add) * 0.5), (float)((color[1] + add) * 0.5),
                                   (float)((color[2] + add) * 0.5), 0.0f};
            put_pixel(surface, x, 0, vxcolor_to_color(tone));
        }
        eng_texture_changed(engine, texture);
    }
    eng_material_set_texture(engine, material, texture);
    int32_t before = (int32_t)copy->channels.count;
    channel = eng_add_mesh_uv_channel(engine, copy, material);
    if (channel != before) {
        return -1;
    }
    eng_mesh_channel_set_blend(engine, copy, channel, VXBLEND_ONE, VXBLEND_ZERO);
    eng_mesh_channel_set_lit(engine, copy, channel, true);
    /* Smooth normals: the face normals of the faces with a vertex at the same place */
    const nmo_face_t *faces = state->faces;
    nmo_vector_t *normals =
        (nmo_vector_t *)eng_storage_calloc(engine->host_allocator, count > 0 ? count : 1, sizeof(*normals));
    for (uint32_t v = 0; normals != NULL && v < count; v++) {
        const nmo_vector_t *p = &copy->vertices[v].position;
        double sum[3] = {0.0, 0.0, 0.0};
        for (uint32_t f = 0; faces != NULL && state->face_vertex_indices != NULL && f < state->face_count; f++) {
            const uint16_t *k = &state->face_vertex_indices[3u * f];
            bool touches = false;
            for (int i = 0; i < 3 && !touches; i++) {
                const nmo_vector_t *q = k[i] < count ? &copy->vertices[k[i]].position : NULL;
                touches = q != NULL && p->x == q->x && p->y == q->y && p->z == q->z;
            }
            if (touches) {
                sum[0] = faces[f].normal.x + (float)sum[0];
                sum[1] = faces[f].normal.y + (float)sum[1];
                sum[2] = faces[f].normal.z + (float)sum[2];
            }
        }
        double length = sqrt(sum[0] * sum[0] + sum[1] * sum[1] + sum[2] * sum[2]);
        normals[v] = (nmo_vector_t){(float)(1.0 / length * sum[0]), (float)(1.0 / length * sum[1]),
                                    (float)(1.0 / length * sum[2])};
    }
    if (normals != NULL && out_normals != NULL && out_normals_size != NULL) {
        *out_normals = normals;
        *out_normals_size = count * sizeof(*normals);
        normals = NULL;
    }
    eng_storage_free(engine->host_allocator, normals);
    /* Outline: the target drawn again after it renders, from now on */
    if (outline) {
        eng_entity_callback_t cb = {entity, ENG_ENTITY_POST_RENDER, cel_outline, -1, false, NULL};
        eng_add_entity_callback(engine, &cb);
    }
    return channel;
}

bool nmo_engine_map_cel_shading(nmo_engine_t *engine, nmo_object_id_t entity, int32_t channel,
                                nmo_vector_t at, const void *normals_data, size_t normals_size)
{
    if (engine == NULL) return false;
    uint32_t count = 0;
    eng_mesh_handle_t *copy = eng_deformation_mesh(engine, entity, &count);
    if (copy == NULL) return false;
    const nmo_vector_t *normals = (const nmo_vector_t *)normals_data;
    uint32_t held = normals_data != NULL ? (uint32_t)(normals_size / sizeof(nmo_vector_t)) : 0;
    size_t stride = 0;
    int32_t uv_count = 0;
    float *uvs = eng_mesh_uvs(engine, copy, channel, &stride, &uv_count);
    for (uint32_t v = 0; uvs != NULL && normals != NULL && v < count && v < held && (int32_t)v < uv_count; v++) {
        const nmo_vector_t *p = &copy->vertices[v].position;
        eng_vector_t from = {p->x - at.x, p->y - at.y, p->z - at.z};
        eng_vector_normalize(&from);
        float facing = from.x * normals[v].x + from.z * normals[v].z + from.y * normals[v].y;
        if (facing < 0.0f) {
            facing = 0.0f;
        }
        float *uv = uv_of(uvs, stride, (int32_t)v);
        uv[1] = 0.0f;
        uv[0] = 1.0f - facing;
    }
    copy->version = eng_mesh_next_version(engine);
    return true;
}

nmo_status_t nmo_engine_prepare_anisotropic_mapping(nmo_engine_t *engine, nmo_object_id_t entity,
                                                    int32_t size, const float color[4], bool metal,
                                                    int32_t mapping, float scale,
                                                    void **out_base, size_t *out_base_size)
{
    if (out_base != NULL) *out_base = NULL;
    if (out_base_size != NULL) *out_base_size = 0;
    if (engine == NULL || color == NULL) return NMO_ERR_INVALID_ARGUMENT;
    int32_t target = eng_entity_index(engine, entity);
    uint32_t count = 0;
    eng_mesh_handle_t *copy = target >= 0 ? eng_deformation_mesh(engine, entity, &count) : NULL;
    if (copy == NULL) return NMO_ERR_NOT_FOUND;
    nmo_object_id_t material = shading_material(engine, "Mat AnisoMap");
    nmo_object_id_t texture = 0;
    eng_surface_t *surface = size > 0 ? made_texture(engine, "Tex AnisoMap", size, size, &texture) : NULL;
    if (surface == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    for (int32_t x = 0; x < size; x++) {
        double a = 1.0 - ((double)x + (double)x) / (double)(size - 1);
        float af = (float)a;
        double sa = pow(1.0 - a * af, 0.5);
        for (int32_t y = 0; y < size; y++) {
            double c = ((double)y + (double)y) / (double)(size - 1) - 1.0;
            float cf = (float)c;
            double s = pow(1.0 - c * cf, 0.5) * sa - cf * af;
            float clipped = s >= 0.0 ? (float)s : 0.0f;
            double spec = pow((double)clipped, 39.99999940395356) * 0.800000011920929;
            float tone[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            for (int i = 0; i < 3; i++) {
                double value = ((metal ? color[i] : 1.0f) * spec + color[i] * sa * 0.2) * color[3];
                tone[i] = value < 0.0 ? 0.0f : value <= 1.0 ? (float)value : 1.0f;
            }
            put_pixel(surface, x, y, vxcolor_to_color(tone));
        }
    }
    eng_texture_changed(engine, texture);
    eng_material_set_texture(engine, material, texture);
    int32_t before = (int32_t)copy->channels.count;
    int32_t channel = eng_add_mesh_uv_channel(engine, copy, material);
    if (channel != before) {
        return NMO_ERR_INVALID_STATE;
    }
    eng_mesh_channel_set_blend(engine, copy, channel, VXBLEND_ONE, VXBLEND_ONE);
    eng_add_to_level_scene(engine, texture);
    eng_add_to_level_scene(engine, material);
    eng_vector_t min = {0, 0, 0}, max = {0, 0, 0};
    eng_entity_local_box(engine, target, &min, &max);
    float reach = (float)sqrt((double)(min.x * min.x + min.z * min.z + min.y * min.y));
    float *base =
        (float *)eng_storage_alloc(engine->host_allocator, (count > 0 ? count : 1) * 2u * sizeof(float));
    for (uint32_t v = 0; base != NULL && v < count; v++) {
        const nmo_vector_t *p = &copy->vertices[v].position;
        eng_vector_t dir = {0.0f, 0.0f, 0.0f};
        if (!(p->x == 0.0f && p->y == 0.0f && p->z == 0.0f)) {
            double inv = 1.0 / sqrt((double)(p->x * p->x + p->z * p->z + p->y * p->y));
            dir = (eng_vector_t){(float)(p->x * inv), (float)(p->y * inv), (float)(p->z * inv)};
        }
        float length = (float)sqrt((double)(p->x * p->x + p->z * p->z + p->y * p->y));
        if (mapping == 1) {
            base[2 * v] = length >= 0.0099999998f ? (float)(cos(fabs((double)dir.x)) * scale) : 0.0f;
            base[2 * v + 1] = length >= 0.0099999998f ? (float)(sin(fabs((double)dir.x)) * scale) : 0.0f;
        } else {
            float share = length / reach;
            base[2 * v] = base[2 * v + 1] = share * scale;
        }
    }
    if (base != NULL && out_base != NULL && out_base_size != NULL) {
        *out_base = base;
        *out_base_size = count * 2u * sizeof(float);
        base = NULL;
    }
    eng_storage_free(engine->host_allocator, base);
    return NMO_OK;
}

bool nmo_engine_map_anisotropic_shading(nmo_engine_t *engine, nmo_object_id_t entity,
                                        nmo_object_id_t eye_id, nmo_object_id_t light_id,
                                        const void *base_uvs, size_t base_size)
{
    if (engine == NULL) return false;
    int32_t target = eng_entity_index(engine, entity);
    int32_t camera = eng_entity_index(engine, eye_id), light = eng_entity_index(engine, light_id);
    if (target < 0 || camera < 0 || light < 0) return false;
    uint32_t count = 0;
    eng_mesh_handle_t *copy = eng_deformation_mesh(engine, entity, &count);
    if (copy == NULL) return false;
    eng_vector_t eye = eng_entity_position(engine, camera, target), lamp = eng_entity_position(engine, light, target);
    size_t stride = 0;
    int32_t uv_count = 0;
    float *uvs = eng_mesh_uvs(engine, copy, (int32_t)copy->channels.count - 1, &stride, &uv_count);
    const float *base = (const float *)base_uvs;
    uint32_t held = base_uvs != NULL ? (uint32_t)(base_size / (2u * sizeof(float))) : 0;
    for (uint32_t v = 0; uvs != NULL && base != NULL && v < count && v < held && (int32_t)v < uv_count; v++) {
        const nmo_vector_t *p = &copy->vertices[v].position;
        eng_vector_t to_eye = {eye.x - p->x, eye.y - p->y, eye.z - p->z};
        eng_vector_t to_lamp = {lamp.x - p->x, lamp.y - p->y, lamp.z - p->z};
        eng_vector_normalize(&to_eye);
        eng_vector_normalize(&to_lamp);
        /* Vx3DMultiplyMatrixVector with rows: the light direction, the camera direction */
        float *uv = uv_of(uvs, stride, (int32_t)v);
        uv[0] = base[2 * v] * to_lamp.x + base[2 * v + 1] * to_eye.x;
        uv[1] = base[2 * v] * to_lamp.y + base[2 * v + 1] * to_eye.y;
    }
    copy->version = eng_mesh_next_version(engine);
    return true;
}

void nmo_engine_remove_anisotropic_mapping(nmo_engine_t *engine, nmo_object_id_t entity)
{
    nmo_object_id_t mesh = nmo_engine_entity_mesh_id(engine, entity);
    eng_mesh_handle_t *copy = mesh != 0 ? eng_mesh_handle_find(engine, mesh) : NULL;
    if (copy == NULL || copy->channels.count == 0) {
        return;
    }
    int32_t last = (int32_t)copy->channels.count - 1;
    if (NMO_ARRAY_DATA(nmo_engine_channel_t, &copy->channels)[last].active) {
        nmo_object_id_t material = NMO_ARRAY_DATA(nmo_engine_channel_t, &copy->channels)[last].material;
        nmo_object_id_t doomed[2] = {eng_material_texture(engine, material), material};
        eng_mesh_remove_channel(engine, copy, last);
        copy->version = eng_mesh_next_version(engine);
        eng_destroy_objects(engine, doomed[0] != 0 ? doomed : &doomed[1], doomed[0] != 0 ? 2 : 1, NULL);
    }
}
