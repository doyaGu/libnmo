/** @file mesh_deform.c Runtime vertex deformation and texture sampling. */

#include "mesh_edit.h"
#include "engine/nmo_engine_mesh_edit.h"
#include "../../../platform/platform.h"

#include <math.h>
#include <string.h>

#define MM_PI 3.1415926535897932f
#define MM_HALFPI 1.5707963267948966f

static float axis_of(const eng_vector_t *v, int axis)
{
    return axis == 0 ? v->x : axis == 1 ? v->y : v->z;
}

/* The first axis of `axis` that is not 0 (Z when none) */
static int main_axis(const eng_vector_t *axis)
{
    int n = 0;
    while (n < 3 && axis_of(axis, n) == 0.0f) {
        n++;
    }
    return n == 3 ? 2 : n;
}

/* The rotation of `angle` about (x, y, z) (Vx3DMatrixFromRotation), identity for no axis */
static eng_matrix_t rotation(float x, float y, float z, float angle)
{
    eng_matrix_t m;
    eng_matrix_identity(&m);
    if (x != 0.0f || y != 0.0f || z != 0.0f) {
        eng_vector_t axis = {x, y, z};
        eng_matrix_from_rotation(&m, &axis, angle);
    }
    return m;
}

void nmo_engine_mesh_sine(nmo_engine_t *engine, nmo_object_id_t mesh, const nmo_vector_t *input_axis,
                          float magnitude, float length, float time)
{
    if (engine == NULL || input_axis == NULL) {
        return;
    }
    eng_mesh_handle_t *copy = eng_mesh_handle(engine, mesh);
    if (copy == NULL) {
        return;
    }
    const nmo_vector_t axis = *input_axis;
    uint32_t count = eng_mesh_edit_vertex_count(engine, copy->mesh);
    for (uint32_t i = 0; i < count; i++) {
        nmo_vector_t *v = &copy->vertices[i].position;
        v->x = v->x + v->x * axis.x * magnitude * (float)cos((double)(length * time + v->x));
        v->y = v->y + v->y * axis.y * magnitude * (float)cos((double)(length * time + v->y));
        v->z = v->z + v->z * axis.z * magnitude * (float)cos((double)(length * time + v->z));
    }
}

/* Ken Perlin's coherent noise in three dimensions (Logics' perlin.cpp, a copy in the DLL with
   tables of its own); the tables come from MSVC's rand() from its first seed */
#define MM_B 0x100
#define MM_BM 0xff
#define MM_N 0x1000

typedef struct mm_perlin {
    bool ready;
    int32_t p[MM_B + MM_B + 2];
    float g3[MM_B + MM_B + 2][3];
} mm_perlin_t;

/* Generated solely from the fixed seed, then read-only for the worker thread. */
static NMO_THREAD_LOCAL mm_perlin_t mm_noise_tables;

static int32_t mm_rand(uint32_t *seed)
{
    *seed = *seed * 214013u + 2531011u;
    return (int32_t)((*seed >> 16) & 0x7fffu);
}

static void mm_perlin_init(mm_perlin_t *t)
{
    uint32_t seed = 1u;
    int i;
    for (i = 0; i < MM_B; i++) {
        t->p[i] = i;
        (void)mm_rand(&seed); /* g1 */
        (void)mm_rand(&seed); /* g2 */
        (void)mm_rand(&seed);
        float *g = t->g3[i];
        for (int j = 0; j < 3; j++) {
            g[j] = (float)((mm_rand(&seed) % (MM_B + MM_B)) - MM_B) / MM_B;
        }
        float s = sqrtf(g[0] * g[0] + g[1] * g[1] + g[2] * g[2]);
        g[0] = g[0] / s, g[1] = g[1] / s, g[2] = g[2] / s;
    }
    while (--i) {
        int32_t k = t->p[i], j = mm_rand(&seed) % MM_B;
        t->p[i] = t->p[j];
        t->p[j] = k;
    }
    for (i = 0; i < MM_B + 2; i++) {
        t->p[MM_B + i] = t->p[i];
        memcpy(t->g3[MM_B + i], t->g3[i], sizeof(t->g3[i]));
    }
    t->ready = true;
}

static float mm_lerp(float t, float a, float b)
{
    return a + t * (b - a);
}

static float mm_noise3(const mm_perlin_t *tab, const float vec[3])
{
    int32_t b0[3], b1[3];
    float r0[3], r1[3];
    for (int i = 0; i < 3; i++) {
        float t = vec[i] + MM_N;
        b0[i] = ((int32_t)t) & MM_BM;
        b1[i] = (b0[i] + 1) & MM_BM;
        r0[i] = t - (float)(int32_t)t;
        r1[i] = r0[i] - 1.0f;
    }
    int32_t i = tab->p[b0[0]], j = tab->p[b1[0]];
    int32_t b00 = tab->p[i + b0[1]], b10 = tab->p[j + b0[1]], b01 = tab->p[i + b1[1]],
            b11 = tab->p[j + b1[1]];
    float t = r0[0] * r0[0] * (3.0f - 2.0f * r0[0]);
    float sy = r0[1] * r0[1] * (3.0f - 2.0f * r0[1]);
    float sz = r0[2] * r0[2] * (3.0f - 2.0f * r0[2]);
#define MM_AT3(q, rx, ry, rz) ((rx) * (q)[0] + (ry) * (q)[1] + (rz) * (q)[2])
    float u = MM_AT3(tab->g3[b00 + b0[2]], r0[0], r0[1], r0[2]);
    float v = MM_AT3(tab->g3[b10 + b0[2]], r1[0], r0[1], r0[2]);
    float a = mm_lerp(t, u, v);
    u = MM_AT3(tab->g3[b01 + b0[2]], r0[0], r1[1], r0[2]);
    v = MM_AT3(tab->g3[b11 + b0[2]], r1[0], r1[1], r0[2]);
    float bb = mm_lerp(t, u, v);
    float c = mm_lerp(sy, a, bb);
    u = MM_AT3(tab->g3[b00 + b1[2]], r0[0], r0[1], r1[2]);
    v = MM_AT3(tab->g3[b10 + b1[2]], r1[0], r0[1], r1[2]);
    a = mm_lerp(t, u, v);
    u = MM_AT3(tab->g3[b01 + b1[2]], r0[0], r1[1], r1[2]);
    v = MM_AT3(tab->g3[b11 + b1[2]], r1[0], r1[1], r1[2]);
    bb = mm_lerp(t, u, v);
    float d = mm_lerp(sy, a, bb);
#undef MM_AT3
    return mm_lerp(sz, c, d);
}

void nmo_engine_mesh_noise(nmo_engine_t *engine, nmo_object_id_t mesh, const nmo_vector_t *input_axis,
                           float scale, float seed)
{
    if (engine == NULL || input_axis == NULL) {
        return;
    }
    eng_mesh_handle_t *copy = eng_mesh_handle(engine, mesh);
    if (copy == NULL) {
        return;
    }
    const nmo_vector_t axis = *input_axis;
    if (!mm_noise_tables.ready) {
        mm_perlin_init(&mm_noise_tables);
    }
    uint32_t count = eng_mesh_edit_vertex_count(engine, copy->mesh);
    for (uint32_t i = 0; i < count; i++) {
        nmo_vector_t *v = &copy->vertices[i].position;
        float sp[3] = {v->x * scale + 0.5f, v->y * scale + 0.5f, v->z * scale + 0.5f};
        float noise[3] = {sp[1], sp[2], seed};
        float dx = mm_noise3(&mm_noise_tables, noise);
        noise[0] = sp[0];
        float dy = mm_noise3(&mm_noise_tables, noise);
        noise[1] = sp[1];
        float dz = mm_noise3(&mm_noise_tables, noise);
        v->x = v->x + dx * axis.x;
        v->y = v->y + dy * axis.y;
        v->z = v->z + dz * axis.z;
    }
}

bool nmo_engine_mesh_taper(nmo_engine_t *engine, nmo_object_id_t mesh, const nmo_box_t *limits,
                           const nmo_vector_t *axis, float amount, float curve, bool symmetry, bool first,
                           bool second)
{
    if (engine == NULL || limits == NULL || axis == NULL) {
        return false;
    }
    eng_mesh_handle_t *copy = eng_mesh_handle(engine, mesh);
    if (copy == NULL) {
        return false;
    }
    const nmo_box_t box = *limits;
    int naxis = main_axis(axis);
    float l = axis_of(&box.max, naxis) - axis_of(&box.min, naxis);
    if (l == 0.0f) {
        return false;
    }
    l = -l;
    eng_matrix_t mat = naxis == 0   ? rotation(0.0f, 1.0f, 0.0f, -MM_HALFPI)
                       : naxis == 1 ? rotation(1.0f, 0.0f, 0.0f, -MM_HALFPI)
                                    : rotation(0.0f, 0.0f, 0.0f, 0.0f);
    eng_matrix_t inv;
    eng_matrix_inverse(&inv, &mat);
    uint32_t count = eng_mesh_edit_vertex_count(engine, copy->mesh);
    for (uint32_t i = 0; i < count; i++) {
        eng_vector_t p = copy->vertices[i].position, v;
        eng_vector_transform(&v, &mat, &p);
        float z = v.z / l;
        if (symmetry && z < 0.0f) {
            z = -z;
        }
        float f = 1.0f + z * amount + curve * z * (1.0f - z);
        if (first) {
            v.x *= f;
        }
        if (second) {
            v.y *= f;
        }
        eng_vector_transform(&p, &inv, &v);
        copy->vertices[i].position = p;
    }
    return true;
}

void nmo_engine_mesh_twist(nmo_engine_t *engine, nmo_object_id_t mesh, const nmo_box_t *limits,
                           const nmo_vector_t *axis, float angle, float bias)
{
    if (engine == NULL || limits == NULL || axis == NULL) {
        return;
    }
    eng_mesh_handle_t *copy = eng_mesh_handle(engine, mesh);
    if (copy == NULL) {
        return;
    }
    const nmo_box_t box = *limits;
    int naxis = main_axis(axis);
    bool do_bias = bias != 0.0f;
    if (do_bias) {
        bias = 1.0f - (bias + 100.0f) / 200.0f;
        bias = bias < 0.00001f ? 0.00001f : bias > 0.99999f ? 0.99999f : bias;
        bias = (float)(log((double)bias) / log(0.5));
    } else {
        bias = 1.0f;
    }
    eng_matrix_t mat = naxis == 0   ? rotation(0.0f, 1.0f, 0.0f, -MM_HALFPI)
                       : naxis == 1 ? rotation(1.0f, 0.0f, 0.0f, MM_HALFPI)
                                    : rotation(0.0f, 0.0f, 0.0f, 0.0f);
    eng_matrix_t inv;
    eng_matrix_inverse(&inv, &mat);
    float height = axis_of(&box.max, naxis) - axis_of(&box.min, naxis), per_height = 0.0f;
    if (height == 0.0f) {
        angle = 0.0f;
    } else {
        per_height = angle / height;
    }
    uint32_t count = eng_mesh_edit_vertex_count(engine, copy->mesh);
    for (uint32_t i = 0; i < count; i++) {
        eng_vector_t p = copy->vertices[i].position, v;
        eng_vector_transform(&v, &mat, &p);
        float x = v.x, y = v.y, z = v.z, a = 0.0f;
        if (do_bias) {
            float u = z / height;
            a = angle * (float)pow(fabs((double)u), (double)bias);
            if (u < 0.0f) {
                a = -a;
            }
        } else {
            a = z * per_height;
        }
        float c = (float)cos((double)a), s = (float)sin((double)a);
        v.x = c * x + s * y;
        v.y = -s * x + c * y;
        eng_vector_transform(&p, &inv, &v);
        copy->vertices[i].position = p;
    }
}

void nmo_engine_mesh_bend(nmo_engine_t *engine, nmo_object_id_t mesh, const nmo_box_t *limits,
                          const nmo_vector_t *axis, float angle, float direction, bool normals)
{
    if (engine == NULL || limits == NULL || axis == NULL || fabs((double)angle) < 0.0001) {
        return;
    }
    eng_mesh_handle_t *copy = eng_mesh_handle(engine, mesh);
    if (copy == NULL) {
        return;
    }
    const nmo_box_t box = *limits;
    int naxis = main_axis(axis);
    eng_matrix_t mat = naxis == 0   ? rotation(0.0f, 1.0f, 0.0f, -MM_HALFPI)
                       : naxis == 1 ? rotation(0.0f, 0.0f, 1.0f, -MM_HALFPI)
                                    : rotation(0.0f, 0.0f, 0.0f, 0.0f);
    if (direction != 0.0f) {
        eng_matrix_t turn = rotation(0.0f, 0.0f, 1.0f, direction);
        eng_matrix_multiply(&mat, &turn, &mat);
    }
    float len = axis_of(&box.max, naxis) - axis_of(&box.min, naxis);
    float r = len / angle, inv_r = 1.0f / r;
    eng_matrix_t inv;
    eng_matrix_inverse(&inv, &mat);
    uint32_t count = eng_mesh_edit_vertex_count(engine, copy->mesh);
    for (uint32_t i = 0; i < count; i++) {
        eng_vector_t p = copy->vertices[i].position, v, n;
        eng_vector_transform(&v, &mat, &p);
        float x = v.x, y = v.y, yr = y * inv_r;
        float c = (float)cos((double)(MM_PI - yr)), s = (float)sin((double)(MM_PI - yr));
        v.x = r * c + r - x * c;
        v.y = r * s - x * s;
        eng_vector_transform(&p, &inv, &v);
        copy->vertices[i].position = p;
        if (normals) {
            const nmo_vector_t *fn = &copy->vertices[i].normal;
            eng_vector_t normal = {fn->x, fn->y, fn->z};
            eng_vector_rotate(&n, &mat, &normal);
            n.x += x;
            n.y += y;
            x = n.x;
            y = n.y;
            yr = y * inv_r;
            c = (float)cos((double)(MM_PI - yr));
            s = (float)sin((double)(MM_PI - yr));
            n.x = r * c + r - x * c;
            n.y = r * s - x * s;
            n.x -= v.x;
            n.y -= v.y;
            eng_vector_rotate(&normal, &inv, &n);
            copy->vertices[i].normal = (nmo_vector_t){normal.x, normal.y, normal.z};
        }
    }
}

void nmo_engine_mesh_stretch(nmo_engine_t *engine, nmo_object_id_t mesh, const nmo_box_t *limits,
                             const nmo_vector_t *axis, float stretch, float amplify)
{
    if (engine == NULL || limits == NULL || axis == NULL) {
        return;
    }
    eng_mesh_handle_t *copy = eng_mesh_handle(engine, mesh);
    if (copy == NULL) {
        return;
    }
    const nmo_box_t box = *limits;
    int naxis = main_axis(axis);
    amplify = amplify >= 0.0f ? amplify + 1.0f : 1.0f / (-amplify + 1.0f);
    float height_max = axis_of(&box.max, naxis), height_min = axis_of(&box.min, naxis);
    eng_matrix_t mat = naxis == 0   ? rotation(0.0f, 1.0f, 0.0f, -MM_HALFPI)
                       : naxis == 1 ? rotation(1.0f, 0.0f, 0.0f, -MM_HALFPI)
                                    : rotation(0.0f, 0.0f, 0.0f, 0.0f);
    eng_matrix_t inv;
    eng_matrix_inverse(&inv, &mat);
    float xy_scale = 0.0f, z_scale = 0.0f;
    if (stretch < 0.0f) {
        xy_scale = amplify * -stretch + 1.0f;
        z_scale = -1.0f / (stretch - 1.0f);
    } else {
        xy_scale = 1.0f / (amplify * stretch + 1.0f);
        z_scale = stretch + 1.0f;
    }
    float a = 4.0f * (1.0f - xy_scale), bb = -4.0f * (1.0f - xy_scale), c = 1.0f;
    uint32_t count = eng_mesh_edit_vertex_count(engine, copy->mesh);
    for (uint32_t i = 0; i < count; i++) {
        eng_vector_t p = copy->vertices[i].position, v;
        eng_vector_transform(&v, &mat, &p);
        float height = (v.z - height_min) / (height_max - height_min);
        float fraction = ((a * height) + bb) * height + c;
        v.x *= fraction;
        v.y *= fraction;
        v.z *= z_scale;
        eng_vector_transform(&p, &inv, &v);
        copy->vertices[i].position = p;
    }
}

bool nmo_engine_mesh_displacement_image(nmo_engine_t *engine, nmo_object_id_t texture,
                                        nmo_engine_displacement_image_t *image)
{
    if (engine == NULL || image == NULL) {
        return false;
    }
    eng_texture_t *bitmap = eng_texture(engine, texture);
    if (bitmap == NULL) {
        return false;
    }
    *image = (nmo_engine_displacement_image_t){0};
    eng_bitmap_size(engine, bitmap, &image->width, &image->height);
    bitmap = eng_texture(engine, texture);
    if (bitmap == NULL || eng_texture_current_slot(engine, texture) < 0) {
        return false;
    }
    image->slot = eng_texture_current_slot(engine, texture);
    return eng_texture_surface(engine, bitmap, image->slot) != NULL && image->width > 0 && image->height > 0;
}

bool nmo_engine_mesh_displace(nmo_engine_t *engine, nmo_object_id_t mesh, nmo_object_id_t texture,
                              const nmo_engine_displacement_image_t *image, const nmo_color_t *scale,
                              const nmo_vector2_t *min, const nmo_vector2_t *max, bool reset, bool rebuild,
                              bool displace_3d)
{
    if (engine == NULL || image == NULL || image->width <= 0 || image->height <= 0 || image->slot < 0 ||
        scale == NULL || min == NULL || max == NULL || !isfinite(min->x) || !isfinite(min->y) ||
        !isfinite(max->x) || !isfinite(max->y)) {
        return false;
    }
    const int32_t width = image->width, height = image->height;
    eng_texture_t *bitmap = eng_texture(engine, texture);
    const eng_surface_t *surface = bitmap != NULL ? eng_texture_surface(engine, bitmap, image->slot) : NULL;
    eng_mesh_handle_t *copy = eng_mesh_handle(engine, mesh);
    if (surface == NULL || copy == NULL || copy->vertices == NULL) {
        return false;
    }
    const float red = scale->r, green = scale->g, blue = scale->b, alpha = scale->a;
    float tmin[2] = {min->x, min->y}, tmax[2] = {max->x, max->y};
    if (reset && eng_in_scene(engine, copy->mesh)) {
        eng_mesh_reset_vertices(engine, copy);
        if (displace_3d) {
            eng_mesh_vertices_moved(engine, copy, true);
        }
    }
    const float size[2] = {(float)width, (float)height};
    for (int k = 0; k < 2; k++) {
        while (tmin[k] < 0.0f) {
            tmin[k] += size[k];
        }
        while (tmin[k] > size[k]) {
            tmin[k] -= size[k];
        }
        while (tmax[k] < 0.0f) {
            tmax[k] += size[k];
        }
        while (tmax[k] > size[k]) {
            tmax[k] -= size[k];
        }
    }
    float start[2], len[2];
    for (int k = 0; k < 2; k++) {
        start[k] = tmin[k];
        len[k] = tmax[k] - tmin[k];
        if (tmin[k] > tmax[k]) {
            start[k] = 0.0f;
            len[k] = tmin[k] - tmax[k];
        }
    }
    uint32_t count = eng_mesh_edit_vertex_count(engine, copy->mesh);
    for (uint32_t i = 0; i < count; i++) {
        nmo_vertex_t *vertex = &copy->vertices[i];
        float u = vertex->uv.x, v = vertex->uv.y;
        u -= (float)(int32_t)u;
        if (u < 0.0f) {
            u += 1.0f;
        }
        v -= (float)(int32_t)v;
        if (v < 0.0f) {
            v += 1.0f;
        }
        int32_t x = (int32_t)(start[0] + u * len[0]), y = (int32_t)(start[1] + v * len[1]);
        int64_t texel = (int64_t)x + (int64_t)width * y;
        if (x < 0 || y < 0 || texel >= (int64_t)surface->width * surface->height) {
            continue;
        }
        const uint8_t *rgba = &surface->rgba[4 * (size_t)texel];
        float amount = rgba[0] * red + rgba[1] * green + rgba[2] * blue + rgba[3] * alpha;
        if (displace_3d) {
            vertex->position.x += vertex->normal.x * amount;
            vertex->position.y += vertex->normal.y * amount;
            vertex->position.z += vertex->normal.z * amount;
        } else {
            vertex->position.y = amount;
        }
    }
    if (rebuild && !eng_mesh_prelit(engine, copy->mesh)) {
        eng_mesh_vertices_moved(engine, copy, true);
    } else {
        if (rebuild) {
            eng_mesh_build_face_normals(engine, copy);
        }
        eng_mesh_vertices_moved(engine, copy, false);
    }
    return true;
}

bool nmo_engine_mesh_translate_vertices(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t start,
                                        int32_t count, const nmo_vector_t *translation,
                                        nmo_object_id_t entity, nmo_object_id_t reference)
{
    if (engine == NULL || translation == NULL) {
        return false;
    }
    int32_t index = eng_entity_index(engine, entity);
    if (index < 0) {
        return false;
    }
    eng_mesh_handle_t *copy = eng_mesh_handle(engine, mesh);
    if (copy == NULL) {
        return false;
    }
    eng_vector_t move = *translation;
    if (reference != entity) {
        eng_entity_transform_vector(engine, index, &move, &move, eng_entity_index(engine, reference), true);
    }
    int32_t vertices = (int32_t)eng_mesh_edit_vertex_count(engine, mesh);
    if (start < 0 || count < 0 || start > vertices || count > vertices - start) {
        return false;
    }
    for (int32_t i = start; i < start + count; ++i) {
        copy->vertices[i].position.x += move.x;
        copy->vertices[i].position.y += move.y;
        copy->vertices[i].position.z += move.z;
    }
    return true;
}

/* rand() % 100 / 100, as the DLL takes it */
static float explode_random(nmo_engine_t *engine)
{
    return (float)(eng_random_u15(engine) % 100u) * 0.01f;
}

void nmo_engine_mesh_spread_faces(nmo_engine_t *engine, nmo_object_id_t mesh, const nmo_vector_t *origin,
                                  const nmo_vector_t *spreading, float max_distance, float delta, bool rotate,
                                  bool deform)
{
    if (engine == NULL || origin == NULL || spreading == NULL) {
        return;
    }
    eng_mesh_handle_t *copy = eng_mesh_handle(engine, mesh);
    if (copy == NULL) {
        return;
    }
    const nmo_vector_t center = *origin, direction = *spreading;
    eng_vector_t sphere_center;
    float radius = 0.0f;
    eng_mesh_sphere(engine, mesh, &sphere_center, &radius);
    float effect = max_distance * radius;
    const nmo_mesh_state_t *state = eng_mesh_edit_state(engine, mesh);
    uint32_t count = state->vertex_count;
    for (uint32_t f = 0; state->face_vertex_indices != NULL && f < state->face_count; f++) {
        const uint16_t *k = &state->face_vertex_indices[3u * f];
        if (k[0] >= count || k[1] >= count || k[2] >= count) {
            continue;
        }
        nmo_vector_t *corner[3] = {&copy->vertices[k[0]].position, &copy->vertices[k[1]].position,
                                   &copy->vertices[k[2]].position};
        eng_vector_t from = {corner[0]->x - center.x, corner[0]->y - center.y, corner[0]->z - center.z};
        float distance = nmo_vector_magnitude(&from);
        eng_vector_normalize(&from);
        for (int c = 0; c < 3; c++) {
            if (c > 0 && !deform) {
                break;
            }
            float push = delta * effect * explode_random(engine);
            eng_vector_t step = {from.x * push + direction.x * distance * 0.1f,
                                 from.y * push + direction.y * distance * 0.1f,
                                 from.z * push + direction.z * distance * 0.1f};
            for (int v = deform ? c : 0; v < (deform ? c + 1 : 3); v++) {
                corner[v]->x += step.x, corner[v]->y += step.y, corner[v]->z += step.z;
            }
        }
        if (rotate) {
            eng_vector_t axis = {(corner[0]->x + corner[1]->x + corner[2]->x) * 0.33333333f,
                                 (corner[0]->y + corner[1]->y + corner[2]->y) * 0.33333333f,
                                 (corner[0]->z + corner[1]->z + corner[2]->z) * 0.33333333f};
            eng_matrix_t turn = rotation(axis.x, axis.y, axis.z, delta * 10.0f);
            for (int v = 0; v < 3; v++) {
                eng_vector_t p = {corner[v]->x, corner[v]->y, corner[v]->z}, moved;
                eng_vector_transform(&moved, &turn, &p);
                *corner[v] = (nmo_vector_t){moved.x, moved.y, moved.z};
            }
        }
    }
    eng_mesh_vertices_moved(engine, copy, false);
}
