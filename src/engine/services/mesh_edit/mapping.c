/** @file mesh_mapping.c UV edits and camera-projected mesh coordinates. */

#include "../../engine_internal.h"
#include "../../objects/mesh/mesh.h"
#include "../../objects/material/material.h"
#include "../../render/context/context.h"
#include "../../render/view/view.h"

#include "engine/sdk/nmo_engine_mesh.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "type/nmo_object_guids.h"

#include <math.h>
#include <string.h>

typedef struct uv_stream {
    float *data;
    size_t stride;
    int32_t count;
} uv_stream_t;

static uv_stream_t mesh_uvs(nmo_engine_t *engine, eng_mesh_handle_t *copy, int32_t channel)
{
    uv_stream_t stream = {0};
    if (copy != NULL) stream.data = eng_mesh_uvs(engine, copy, channel, &stream.stride, &stream.count);
    return stream;
}

static float *uv_at(const uv_stream_t *stream, int32_t vertex)
{
    return (float *)((uint8_t *)stream->data + (size_t)vertex * stream->stride);
}

bool nmo_engine_mesh_scroll_uv(nmo_engine_t *engine, nmo_object_id_t mesh, const nmo_vector2_t *offset)
{
    eng_mesh_handle_t *copy = engine != NULL ? eng_mesh_handle(engine, mesh) : NULL;
    if (copy == NULL || offset == NULL) return false;
    uv_stream_t stream = mesh_uvs(engine, copy, -1);
    if (stream.data == NULL) return false;
    const float u = offset->x - (float)(int)copy->vertices[0].uv.x;
    const float v = offset->y - (float)(int)copy->vertices[0].uv.y;
    for (int32_t i = 0; i < stream.count; ++i) {
        float *uv = uv_at(&stream, i);
        uv[0] += u;
        uv[1] += v;
    }
    copy->version = eng_mesh_next_version(engine);
    return true;
}

int32_t nmo_engine_mesh_uv_count(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t channel)
{
    eng_mesh_handle_t *copy = engine != NULL ? eng_mesh_handle(engine, mesh) : NULL;
    uv_stream_t stream = mesh_uvs(engine, copy, channel);
    return stream.data != NULL ? stream.count : 0;
}

bool nmo_engine_mesh_read_base_uv(nmo_engine_t *engine, nmo_object_id_t mesh, nmo_vector2_t *uv, size_t count)
{
    eng_mesh_handle_t *copy = engine != NULL ? eng_mesh_handle(engine, mesh) : NULL;
    uv_stream_t stream = mesh_uvs(engine, copy, -1);
    if (stream.data == NULL || uv == NULL || count < (size_t)stream.count) return false;
    for (int32_t i = 0; i < stream.count; ++i) {
        const float *pair = uv_at(&stream, i);
        uv[i] = (nmo_vector2_t){pair[0], pair[1]};
    }
    return true;
}

void nmo_engine_mesh_copy_uv(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t channel,
                             nmo_object_id_t source_id, int32_t source_channel, const nmo_vector2_t *tile)
{
    if (engine == NULL || tile == NULL) return;
    eng_mesh_handle_t *source = eng_mesh_handle(engine, source_id);
    eng_mesh_handle_t *copy = eng_mesh_handle(engine, mesh);
    if (copy == NULL || source == NULL) return;
    source = eng_mesh_handle_find(engine, source_id);
    const uv_stream_t dest = mesh_uvs(engine, copy, channel);
    const uv_stream_t from = mesh_uvs(engine, source, source_channel);
    int32_t count = from.count < dest.count ? from.count : dest.count;
    for (int32_t i = 0; dest.data != NULL && from.data != NULL && i < count; ++i) {
        float *to = uv_at(&dest, i);
        const float *uv = uv_at(&from, i);
        to[0] = tile->x * uv[0];
        to[1] = tile->y * uv[1];
    }
    copy->version = eng_mesh_next_version(engine);
}

void nmo_engine_mesh_sway_uv(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t channel, const void *base_uv,
                             size_t size, const nmo_vector2_t *amplitude, float time, float velocity)
{
    eng_mesh_handle_t *copy = engine != NULL ? eng_mesh_handle(engine, mesh) : NULL;
    if (copy == NULL || amplitude == NULL) return;
    const uv_stream_t stream = mesh_uvs(engine, copy, channel);
    if (base_uv != NULL && size / sizeof(nmo_vector2_t) >= (size_t)stream.count) {
        for (int32_t v = 0; stream.data != NULL && v < stream.count; ++v) {
            nmo_vector2_t original;
            memcpy(&original, (const uint8_t *)base_uv + (size_t)v * sizeof(original), sizeof(original));
            float angle = ((float)v / (float)stream.count - 0.5f) * 4.0f + time * velocity;
            float *uv = uv_at(&stream, v);
            uv[0] = cosf(angle) * (0.5f - original.x) * amplitude->x + original.x;
            uv[1] = sinf(angle) * (0.5f - original.y) * amplitude->y + original.y;
        }
    }
    copy->version = eng_mesh_next_version(engine);
}

int32_t nmo_engine_mesh_authored_channel_count(const nmo_engine_t *engine, nmo_object_id_t mesh)
{
    const nmo_mesh_state_t *state = engine != NULL ? nmo_world_get(engine->world, mesh, NMO_CID_MESH) : NULL;
    return state != NULL ? (int32_t)state->material_channel_count : -1;
}

bool nmo_engine_mesh_prepare_uv_channel(nmo_engine_t *engine, nmo_object_id_t mesh,
                                        int32_t channel, int32_t *out_count)
{
    if (engine == NULL) {
        return false;
    }
    eng_mesh_handle_t *copy = eng_mesh_handle(engine, mesh);
    nmo_engine_mesh_t desc;
    if (copy == NULL || !nmo_engine_mesh(engine, mesh, &desc)) {
        return false;
    }
    /* A channel uses its own coordinates even if it previously borrowed the base UVs. */
    if (channel >= 0 && (size_t)channel < copy->channels.count &&
        NMO_ARRAY_DATA(nmo_engine_channel_t, &copy->channels)[channel].uvs == NULL) {
        eng_mesh_channel_uvs_mut(engine, copy, channel);
    }
    if (out_count != NULL) {
        *out_count = desc.vertex_count;
    }
    return true;
}

void nmo_engine_mesh_sway_uv_precise(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t channel,
                                     const void *base_uv, size_t size,
                                     const nmo_vector2_t *amplitude, float time, float velocity)
{
    if (engine == NULL || amplitude == NULL) {
        return;
    }
    eng_mesh_handle_t *copy = eng_mesh_handle(engine, mesh);
    nmo_engine_mesh_t desc;
    if (copy == NULL || !nmo_engine_mesh(engine, mesh, &desc)) {
        return;
    }
    if (channel >= 0 && (size_t)channel < copy->channels.count &&
        NMO_ARRAY_DATA(nmo_engine_channel_t, &copy->channels)[channel].uvs == NULL) {
        eng_mesh_channel_uvs_mut(engine, copy, channel);
    }
    const uv_stream_t stream = mesh_uvs(engine, copy, channel);
    int32_t count = desc.vertex_count;
    if ((size_t)count > size / (2u * sizeof(float))) {
        count = (int32_t)(size / (2u * sizeof(float)));
    }
    const bool can_write = channel < 0 || stream.stride == 2u * sizeof(float);
    for (int32_t v = 0; can_write && base_uv != NULL && stream.data != NULL && v < count; v++) {
        float u, w;
        memcpy(&u, (const uint8_t *)base_uv + (size_t)v * 8u, sizeof(u));
        memcpy(&w, (const uint8_t *)base_uv + (size_t)v * 8u + 4u, sizeof(w));
        double angle = ((double)v / (double)desc.vertex_count - 0.5) * 4.0 + time * velocity;
        float *uv = uv_at(&stream, v);
        uv[0] = (float)(cos(angle) * (0.5 - u) * amplitude->x + u);
        uv[1] = (float)(sin(angle) * (0.5 - w) * amplitude->y + w);
    }
    copy->version = eng_mesh_next_version(engine);
}

static eng_matrix_t mapping_matrix(nmo_engine_t *engine, int32_t entity, int32_t referential)
{
    eng_matrix_t m = eng_entity_at(engine, entity)->world;
    if (referential >= 0) {
        eng_matrix_t inverse;
        eng_matrix_inverse(&inverse, &eng_entity_at(engine, referential)->world);
        eng_matrix_multiply(&m, &inverse, &m);
    }
    return m;
}

static void normalize_vector(eng_vector_t *v)
{
    float length = sqrtf(v->x * v->x + v->y * v->y + v->z * v->z);
    if (length > 0.0f) {
        v->x /= length, v->y /= length, v->z /= length;
    }
}

/* The angle about the Y axis the round mappings make U of, times `scale` */
static float around_y(const eng_vector_t *p, float scale)
{
    return (1.5707964f - atan2f(p->x, p->z)) * scale;
}

static void map_round_uv(eng_mesh_handle_t *copy, const uv_stream_t *stream, const eng_matrix_t *matrix,
                         const nmo_vector2_t *tile, bool sphere, bool wrap)
{
    float u_scale = tile->x * 0.15915494f;
    float v_scale = tile->y * (sphere ? 0.31830987f : 0.5f);
    for (int32_t v = 0; v < stream->count; v++) {
        eng_vector_t p;
        eng_vector_transform(&p, matrix, &copy->vertices[v].position);
        float *uv = uv_at(stream, v);
        if (!sphere) {
            uv[1] = 0.5f - v_scale * p.y;
            p.y = 0.0f;
        }
        normalize_vector(&p);
        if (sphere) p.y = !(p.y < 1.0f) ? 1.0f : p.y <= -1.0f ? -1.0f : p.y;
        float u = around_y(&p, u_scale);
        uv[0] = wrap ? u - (float)(int32_t)u : u;
        if (sphere) uv[1] = (1.5707964f - asinf(p.y)) * v_scale;
    }
}

static void map_planar_uv(nmo_engine_t *engine, eng_mesh_handle_t *copy, const uv_stream_t *stream,
                          eng_matrix_t matrix, int32_t entity, int32_t referential, int32_t channel,
                          const nmo_vector2_t *tile, bool limit)
{
    float su = tile->x * 0.5f, sv = tile->y * 0.5f;
    for (int r = 0; r < 3; r++) {
        matrix.m[r][0] *= su;
        matrix.m[r][1] = -(matrix.m[r][1] * sv);
    }
    matrix.m[3][0] = matrix.m[3][0] * su + 0.5f;
    matrix.m[3][1] = 0.5f - matrix.m[3][1] * sv;

    nmo_engine_material_t clamp;
    nmo_object_id_t channel_material =
        (size_t)channel < copy->channels.count ? NMO_ARRAY_DATA(nmo_engine_channel_t, &copy->channels)[channel].material : 0;
    bool exclude = channel >= 0 && limit && channel_material != 0 &&
                   nmo_engine_material(engine, channel_material, &clamp) &&
                   clamp.address_mode == VXTEXTURE_ADDRESSCLAMP;
    uint32_t *clips =
        exclude && stream->count > 0
            ? (uint32_t *)eng_storage_calloc(engine->host_allocator, (size_t)stream->count, sizeof(uint32_t))
            : NULL;
    for (int32_t v = 0; v < stream->count; v++) {
        const nmo_vector_t *position = &copy->vertices[v].position;
        eng_vector_t p, local = {position->x, position->y, position->z};
        eng_vector_transform(&p, &matrix, &local);
        float *uv = uv_at(stream, v);
        uv[0] = p.x;
        uv[1] = p.y;
        if (clips != NULL) {
            clips[v] = (p.z < 0.0f ? 0x100u : 0u) | (p.x < 0.0f ? 0x10u : 0u) | (p.x > 1.0f ? 0x20u : 0u) |
                       (p.y < 0.0f ? 0x40u : 0u) | (p.y > 1.0f ? 0x80u : 0u);
        }
    }
    nmo_engine_mesh_t desc;
    nmo_face_t *faces = clips != NULL ? eng_mesh_faces_mut(engine, copy->mesh) : NULL;
    if (faces != NULL && channel < 16 && nmo_engine_mesh(engine, copy->mesh, &desc)) {
        /* The mapper's Z axis in the target's space (CK3dEntity::InverseTransformVector) */
        eng_vector_t z = {0.0f, 0.0f, 1.0f}, mapper;
        eng_entity_transform_vector(engine, entity, &mapper, &z, referential, true);
        uint16_t bit = (uint16_t)(1u << channel);
        for (int32_t f = 0; f < desc.face_count; f++) {
            const uint16_t *i = &desc.indices[3 * f];
            if (i[0] >= stream->count || i[1] >= stream->count || i[2] >= stream->count) {
                continue;
            }
            const nmo_vector_t *p0 = &copy->vertices[i[0]].position, *p1 = &copy->vertices[i[1]].position,
                               *p2 = &copy->vertices[i[2]].position;
            eng_vector_t e1 = {p1->x - p0->x, p1->y - p0->y, p1->z - p0->z};
            eng_vector_t e2 = {p2->x - p0->x, p2->y - p0->y, p2->z - p0->z};
            eng_vector_t n = eng_vector_cross(&e1, &e2);
            normalize_vector(&n);
            bool outside = (clips[i[0]] & clips[i[1]] & clips[i[2]]) != 0;
            bool facing = n.x * mapper.x + n.y * mapper.y + n.z * mapper.z < 0.0f;
            faces[f].channel_mask =
                (uint16_t)(!outside && facing ? faces[f].channel_mask | bit : faces[f].channel_mask & ~bit);
        }
    }
    eng_storage_free(engine->host_allocator, clips);
}

void nmo_engine_mesh_map_uv(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t channel,
                            nmo_object_id_t entity_id, nmo_object_id_t reference_id,
                            const nmo_vector2_t *tile, nmo_engine_uv_mapping_t mapping, bool limit)
{
    if (engine == NULL || tile == NULL) return;
    int32_t entity = eng_entity_index(engine, entity_id);
    int32_t reference = eng_entity_index(engine, reference_id);
    if (entity < 0 || (mapping == NMO_ENGINE_UV_CYLINDRICAL && reference < 0)) return;
    eng_mesh_handle_t *copy = eng_mesh_handle(engine, mesh);
    const uv_stream_t stream = mesh_uvs(engine, copy, channel);
    if (stream.data == NULL) return;
    eng_matrix_t matrix = mapping_matrix(engine, entity, reference);
    if (mapping == NMO_ENGINE_UV_PLANAR) {
        map_planar_uv(engine, copy, &stream, matrix, entity, reference, channel, tile, limit);
    } else {
        map_round_uv(copy, &stream, &matrix, tile, mapping == NMO_ENGINE_UV_SPHERICAL, limit);
    }
    copy->version = eng_mesh_next_version(engine);
}

bool nmo_engine_entity_uv_projection(nmo_engine_t *engine, nmo_object_id_t entity,
                                     nmo_engine_uv_projection_t *projection)
{
    if (engine == NULL || projection == NULL || eng_render_camera(engine) == 0) return false;
    int32_t index = eng_entity_index(engine, entity);
    nmo_object_id_t camera = eng_render_camera(engine);
    eng_matrix_t view_projection;
    if (index < 0 || !eng_camera_view_projection(engine, camera, &view_projection, NULL)) return false;
    eng_matrix_multiply4(&projection->transform, &view_projection, &eng_entity_at(engine, index)->world);
    uint32_t type = 0;
    eng_camera_projection_type(engine, camera, &type);
    projection->perspective = type != 2u; /* CK_ORTHOGRAPHICPROJECTION */
    return true;
}

void nmo_engine_mesh_map_screen_uv(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t channel,
                                   const nmo_engine_uv_projection_t *projection, const nmo_rect_t *rect,
                                   float rotation)
{
    eng_mesh_handle_t *copy = engine != NULL ? eng_mesh_handle(engine, mesh) : NULL;
    if (copy == NULL || projection == NULL || rect == NULL) return;
    const nmo_matrix_t *matrix = &projection->transform;
    const uv_stream_t stream = mesh_uvs(engine, copy, channel);
    float half_w = (rect->right - rect->left) * 0.5f, half_h = (rect->bottom - rect->top) * 0.5f;
    float c = cosf(rotation), sn = sinf(rotation);
    bool turned = !(fabsf(rotation) <= 1.1920929e-07f);
    for (int32_t v = 0; stream.data != NULL && v < stream.count; v++) {
        const nmo_vector_t *p = &copy->vertices[v].position;
        float h[3];
        for (int i = 0; i < 3; i++) {
            h[i] = p->x * matrix->m[0][i] + p->y * matrix->m[1][i] + p->z * matrix->m[2][i] + matrix->m[3][i];
        }
        float k = projection->perspective ? fabsf(1.0f / h[2]) : 1.0f;
        float *uv = uv_at(&stream, v);
        float u = k * h[0] * half_w + rect->left, w = rect->top - k * h[1] * half_h;
        if (turned) {
            uv[0] = sn * w + u * c - 0.5f;
            uv[1] = w * c - u * sn - 0.5f;
        } else {
            uv[0] = u - 0.5f;
            uv[1] = w - 0.5f;
        }
    }
    copy->version = eng_mesh_next_version(engine);
}
