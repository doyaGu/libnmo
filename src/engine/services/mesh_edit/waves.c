/** @file mesh_waves.c Mesh construction and deformation from height maps, fields and waves. */

#include "mesh_edit.h"
#include "engine/sdk/nmo_engine_mesh_edit.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/nmo_class_ids.h"
#include "type/nmo_type_guids.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_query.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* The DLL's sine tables: sin of each whole degree */
static float sine_degrees(int32_t degree)
{
    return (float)sin((double)degree * (double)0.0027777778f * (double)6.2831855f);
}

/* The target's current mesh as a run time copy, its vertex count in `count`; NULL for none */
eng_mesh_handle_t *eng_deformation_mesh(nmo_engine_t *engine, nmo_object_id_t entity, uint32_t *count)
{
    nmo_object_id_t mesh = entity != 0 ? nmo_engine_entity_mesh_id(engine, entity) : 0;
    const nmo_mesh_state_t *state = mesh != 0 ? nmo_world_get(engine->world, mesh, NMO_CID_MESH) : NULL;
    if (state == NULL) {
        return NULL;
    }
    *count = state->vertex_count;
    return eng_mesh_handle(engine, mesh);
}

/* Copy the entity's current mesh positions into a host-allocated buffer. */
void *nmo_engine_save_mesh_positions(nmo_engine_t *engine, nmo_object_id_t entity, size_t *out_size)
{
    if (out_size != NULL) {
        *out_size = 0;
    }
    if (engine == NULL) {
        return NULL;
    }
    uint32_t count = 0;
    eng_mesh_handle_t *copy = eng_deformation_mesh(engine, entity, &count);
    if (copy == NULL || count == 0) {
        return NULL;
    }
    size_t bytes = (size_t)count * sizeof(nmo_vector_t);
    nmo_vector_t *saved = (nmo_vector_t *)eng_storage_alloc(engine->host_allocator, bytes);
    if (saved == NULL) {
        return NULL;
    }
    for (uint32_t v = 0; v < count; v++) {
        saved[v] = copy->vertices[v].position;
    }
    if (out_size != NULL) {
        *out_size = bytes;
    }
    return saved;
}

/* Restore saved vertex positions onto the entity's mesh and rebuild normals. */
void nmo_engine_restore_mesh_positions(nmo_engine_t *engine, nmo_object_id_t entity,
                                       const void *data, size_t size)
{
    if (engine == NULL || data == NULL || size < sizeof(nmo_vector_t)) {
        return;
    }
    uint32_t count = 0;
    eng_mesh_handle_t *copy = eng_deformation_mesh(engine, entity, &count);
    if (copy == NULL) {
        return;
    }
    const nmo_vector_t *positions = (const nmo_vector_t *)data;
    for (uint32_t v = 0; v < count && (size_t)(v + 1) * sizeof(nmo_vector_t) <= size; v++) {
        copy->vertices[v].position = positions[v];
    }
    eng_mesh_vertices_moved(engine, copy, true);
}

/* Clamp `count` to the number of vectors held in `data`. */
static const nmo_vector_t *saved_vertices(const void *data, size_t size, uint32_t *count)
{
    if (data == NULL) {
        return NULL;
    }
    uint32_t held = (uint32_t)(size / sizeof(nmo_vector_t));
    *count = held < *count ? held : *count;
    return (const nmo_vector_t *)data;
}


void nmo_engine_generate_plane(nmo_engine_t *engine, nmo_vector_t position, nmo_vector_t scale,
    int32_t size_x, int32_t size_y)
{
    int32_t squares = size_x > 0 && size_y > 0 ? size_x * size_y : 0;
    nmo_mesh_state_t *state = NULL;
    nmo_object_id_t mesh = eng_create_mesh(engine, "generated Mesh", 4 * squares, 2 * squares, &state);
    nmo_object_id_t entity = eng_create_object(engine, NMO_CID_3DENTITY, "generated Entity");
    if (mesh == 0 || entity == 0) {
        return;
    }
    int32_t v = 0, f = 0;
    for (int32_t y = 0; y < size_y && squares > 0; y++) {
        for (int32_t x = 0; x < size_x; x++, v += 4, f += 2) {
            const float near = -(float)y, far = -(float)(y + 1);
            state->vertices[v].position = (nmo_vector_t){(float)x, 0.0f, near};
            state->vertices[v + 1].position = (nmo_vector_t){(float)x, 0.0f, far};
            state->vertices[v + 2].position = (nmo_vector_t){(float)(x + 1), 0.0f, far};
            state->vertices[v + 3].position = (nmo_vector_t){(float)(x + 1), 0.0f, near};
            const uint16_t faces[6] = {(uint16_t)v, (uint16_t)(v + 3), (uint16_t)(v + 2),
                                       (uint16_t)(v + 1), (uint16_t)v, (uint16_t)(v + 2)};
            memcpy(&state->face_vertex_indices[3 * f], faces, sizeof(faces));
        }
    }
    /* BuildFaceNormals: each square's faces face up */
    for (int32_t i = 0; i < 2 * squares; i++) {
        state->faces[i].normal = (nmo_vector_t){0.0f, 1.0f, 0.0f};
    }
    nmo_mesh_update_bounding_volumes(state);
    eng_entity_set_current_mesh(engine, entity, mesh);
    int32_t index = eng_entity_index(engine, entity);
    if (index >= 0) {
        eng_entity_set_position(engine, index, &position, -1, false);
        eng_entity_set_scale(engine, index, &scale, false, false);
    }
    eng_add_to_level_scene(engine, entity);
}

bool nmo_engine_deformation_mesh_count(nmo_engine_t *engine, nmo_object_id_t entity, uint32_t *count)
{
    return eng_deformation_mesh(engine, entity, count) != NULL;
}

static eng_surface_t *alpha_surface(nmo_engine_t *engine, nmo_object_id_t entity, int32_t channel,
                                    eng_mesh_handle_t **out_copy, uint32_t *out_count)
{
    if (engine == NULL) {
        return NULL;
    }
    uint32_t count = 0;
    eng_mesh_handle_t *copy = eng_deformation_mesh(engine, entity, &count);
    if (copy == NULL) {
        return NULL;
    }
    nmo_object_id_t material = nmo_engine_mesh_material(engine, copy->mesh, channel + 1);
    nmo_object_id_t texture_id = eng_material_texture(engine, material);
    eng_texture_t *texture = texture_id != 0 ? eng_texture(engine, texture_id) : NULL;
    eng_surface_t *surface = texture != NULL ? eng_texture_surface(engine, texture, -1) : NULL;
    if (surface == NULL || surface->rgba == NULL) {
        return NULL; /* the DLL calls through a missing material or texture */
    }
    if (out_copy != NULL) {
        *out_copy = copy;
    }
    if (out_count != NULL) {
        *out_count = count;
    }
    return surface;
}

bool nmo_engine_mesh_has_alpha_map(nmo_engine_t *engine, nmo_object_id_t entity, int32_t channel)
{
    return alpha_surface(engine, entity, channel, NULL, NULL) != NULL;
}

bool nmo_engine_displace_alpha(nmo_engine_t *engine, nmo_object_id_t entity,
                               int32_t channel, float height)
{
    uint32_t count = 0;
    eng_mesh_handle_t *copy = NULL;
    eng_surface_t *surface = alpha_surface(engine, entity, channel, &copy, &count);
    if (surface == NULL) {
        return false;
    }
    size_t stride = 0;
    int32_t uv_count = 0;
    const float *uvs = eng_mesh_uvs(engine, copy, -1, &stride, &uv_count);
    int32_t w = surface->width, h = surface->height;
    for (int32_t v = 0; uvs != NULL && v < uv_count && (uint32_t)v < count; v++) {
        const float *uv = (const float *)((const uint8_t *)uvs + (size_t)v * stride);
        int32_t x = abs((int32_t)(int64_t)((double)w * uv[0]) % (w + 1));
        int32_t y = h - abs((int32_t)(int64_t)((double)h * uv[1]) % (h + 1));
        /* the DLL reads past the image at x == w or y == h; nothing there here */
        int32_t alpha = x < w && y < h ? surface->rgba[4 * ((size_t)y * (size_t)w + (size_t)x) + 3] : 0;
        copy->vertices[v].position.y = (float)((double)alpha * height * 0.01);
    }
    eng_mesh_vertices_moved(engine, copy, true);
    return true;
}

void nmo_engine_deform_magnet(nmo_engine_t *engine, nmo_object_id_t entity,
                              const void *rest_positions, size_t rest_size,
                              nmo_vector_t centre, float radius, float max_distance,
                              float min_distance, float strength, bool sinus, float time)
{
    if (engine == NULL) {
        return;
    }
    uint32_t count = 0;
    eng_mesh_handle_t *copy = eng_deformation_mesh(engine, entity, &count);
    if (copy == NULL) {
        return;
    }
    const eng_vector_t *rest = saved_vertices(rest_positions, rest_size, &count);
    float slope = (float)(1.0 / (min_distance - max_distance) * strength);
    for (uint32_t v = 0; rest != NULL && v < count; v++) {
        eng_vector_t d = {centre.x - rest[v].x, centre.y - rest[v].y, centre.z - rest[v].z};
        float distance = (float)(sqrt((double)(d.z * d.z + d.y * d.y + d.x * d.x)) - radius);
        if (distance >= max_distance) {
            copy->vertices[v].position = rest[v];
            continue;
        }
        float pull = distance <= min_distance ? (distance + radius) / (radius + min_distance) * strength
                                              : (distance - max_distance) * slope;
        if (sinus) {
            int32_t degree = (int32_t)(int64_t)(fabs((double)(rest[v].z - time)) * 50.0) % 360;
            pull = (float)((sine_degrees(degree) * 0.3 + 1.0) * pull);
        }
        eng_vector_normalize(&d);
        copy->vertices[v].position = (nmo_vector_t){d.x * pull + rest[v].x, d.y * pull + rest[v].y,
                                                    d.z * pull + rest[v].z};
    }
    eng_mesh_vertices_moved(engine, copy, true);
}

/* TT SinusMeshdeform's wave, as the DLL keeps it */
typedef struct sinus_wave {
    float height, wavelength, k; /* k: the box diagonal times 6.28 over the wavelength */
    float time, phase;           /* phase: time times k */
    float speed;                 /* Timefactor / 100 */
    float x, y, z;               /* SinPos, Y cleared */
} sinus_wave_t;


void *nmo_engine_prepare_circular_waves(nmo_engine_t *engine, nmo_object_id_t entity,
                                        const nmo_engine_circular_wave_input_t *inputs,
                                        int32_t waves, size_t *out_size)
{
    if (out_size != NULL) {
        *out_size = 0;
    }
    if (engine == NULL || inputs == NULL || waves <= 0) {
        return NULL;
    }
    int32_t target = eng_entity_index(engine, entity);
    if (target < 0) {
        return NULL;
    }
    eng_vector_t min = {0, 0, 0}, max = {0, 0, 0};
    eng_entity_local_box(engine, target, &min, &max);
    float dy = min.y - max.y, dz = min.z - max.z, dx = min.x - max.x;
    float diagonal = (float)(sqrt((double)(dz * dz + dy * dy + dx * dx)) * 6.2800002);
    sinus_wave_t *made = (sinus_wave_t *)eng_storage_calloc(engine->host_allocator, (size_t)waves, sizeof(*made));
    if (made == NULL) {
        return NULL;
    }
    for (int32_t i = 0; i < waves; i++) {
        sinus_wave_t *w = &made[i];
        w->speed = (float)(inputs[i].time_factor * 0.0099999998);
        w->height = inputs[i].height;
        w->wavelength = inputs[i].wavelength;
        w->k = diagonal / w->wavelength;
        w->x = inputs[i].position.x;
        w->z = inputs[i].position.z;
    }
    if (out_size != NULL) {
        *out_size = (size_t)waves * sizeof(*made);
    }
    return made;
}

bool nmo_engine_step_circular_waves(nmo_engine_t *engine, nmo_object_id_t entity,
                                    int32_t waves, float delta,
                                    void *waves_data, size_t waves_size)
{
    if (engine == NULL) {
        return false;
    }
    sinus_wave_t *wave = (sinus_wave_t *)waves_data;
    int32_t held = waves_data != NULL ? (int32_t)(waves_size / sizeof(sinus_wave_t)) : 0;
    waves = waves < held ? waves : held;
    for (int32_t i = 0; i < waves; i++) {
        wave[i].time = wave[i].speed * delta + wave[i].time;
        wave[i].phase = wave[i].time * wave[i].k;
    }
    uint32_t count = 0;
    eng_mesh_handle_t *copy = eng_deformation_mesh(engine, entity, &count);
    if (copy == NULL) {
        return false;
    }
    for (uint32_t v = 0; v < count; v++) {
        nmo_vector_t *p = &copy->vertices[v].position;
        float y = 0.0f;
        for (int32_t i = 0; i < waves; i++) {
            float dx = p->x - wave[i].x, dz = p->z - wave[i].z, py = -wave[i].y;
            double distance = sqrt((double)(dz * dz + py * py + dx * dx));
            int32_t degree = (int32_t)(int64_t)fabs(distance * wave[i].k - wave[i].phase) % 360;
            y = sine_degrees(degree) * wave[i].height + y;
        }
        p->y = y;
    }
    eng_mesh_vertices_moved(engine, copy, true);
    return true;
}

/* TT PMS_Meshdeform's wave, as the DLL keeps it (the X waves use the first four) */
typedef struct pms_wave {
    float wavelength, k, phase, amplitude, moved_phase, speed, frequency;
} pms_wave_t;

/* MSVC's rand() after srand(seed) */
static int32_t msvc_rand(uint32_t *state)
{
    *state = *state * 214013u + 2531011u;
    return (int32_t)((*state >> 16) & 0x7FFFu);
}

/* The DLL's random number: from `low`, `range` wide */
static float pms_random(uint32_t *state, float low, float range)
{
    return (float)((double)msvc_rand(state) * range * 0.000030518509 + low);
}

/* The DLL's sine: its table at |a x 359| degrees */
static float pms_sine(float a)
{
    double degrees = (double)a * 359.0;
    if (degrees < 0.0) {
        degrees = degrees * -1.0;
    }
    return sine_degrees((int32_t)(int64_t)degrees % 360);
}


void nmo_engine_prepare_spectral_waves(nmo_engine_t *engine,
                                       const nmo_engine_spectral_wave_input_t *inputs,
                                       int32_t waves, float wind, float max_amplitude,
                                       void **out_x_waves, size_t *out_x_size,
                                       void **out_y_waves, size_t *out_y_size,
                                       nmo_matrix_t *out_wind)
{
    if (out_x_waves != NULL) *out_x_waves = NULL;
    if (out_x_size != NULL) *out_x_size = 0;
    if (out_y_waves != NULL) *out_y_waves = NULL;
    if (out_y_size != NULL) *out_y_size = 0;
    if (engine == NULL) {
        return;
    }
    uint32_t seed = 10;
    pms_wave_t *xs = waves > 0 && inputs != NULL
        ? (pms_wave_t *)eng_storage_calloc(engine->host_allocator, (size_t)waves, sizeof(*xs))
        : NULL;
    pms_wave_t *ys = waves > 0 && inputs != NULL
        ? (pms_wave_t *)eng_storage_calloc(engine->host_allocator, (size_t)waves, sizeof(*ys))
        : NULL;
    const double pi2_4 = pow(6.283185482025146, 4.0);
    for (int32_t i = 0; xs != NULL && ys != NULL && i < waves; i++) {
        pms_wave_t *y = &ys[i], *x = &xs[i];
        y->wavelength = inputs[i].y_wavelength;
        y->k = (float)(6.2831855 / y->wavelength);
        y->frequency = (float)(pow((double)y->k * 9.81, 0.5) * 0.1591549386630057);
        y->amplitude = (float)(0.7698888000000002 / (pow((double)y->frequency, 5.0) * pi2_4));
        y->amplitude = (float)(exp(-pow((double)y->frequency * 3.92156862745098, -4.0)) * y->amplitude);
        y->amplitude = (float)(y->amplitude / (0.16 / max_amplitude));
        y->amplitude = pms_random(&seed, -1.0f, 1.0f) * y->amplitude;
        y->phase = pms_random(&seed, 0.0f, 6.2831855f);
        y->speed = (float)(pow(9.81 / y->k, 0.5) * 5.0);
        x->wavelength = inputs[i].x_wavelength;
        x->amplitude = inputs[i].x_amplitude;
        x->k = x->wavelength == 0.0f ? 0.0f : (float)(6.2831855 / x->wavelength);
        x->phase = pms_random(&seed, 0.0f, 6.2831855f);
    }
    if (xs != NULL && ys != NULL) {
        if (out_x_waves != NULL && out_x_size != NULL) {
            *out_x_waves = xs;
            *out_x_size = (size_t)waves * sizeof(*xs);
            xs = NULL;
        }
        if (out_y_waves != NULL && out_y_size != NULL) {
            *out_y_waves = ys;
            *out_y_size = (size_t)waves * sizeof(*ys);
            ys = NULL;
        }
    }
    eng_storage_free(engine->host_allocator, xs);
    eng_storage_free(engine->host_allocator, ys);
    if (out_wind != NULL) {
        eng_matrix_t matrix;
        const eng_vector_t up = {0.0f, 1.0f, 0.0f};
        eng_matrix_from_rotation(&matrix, &up, wind);
        *out_wind = matrix;
    }
}

bool nmo_engine_step_spectral_waves(nmo_engine_t *engine, nmo_object_id_t entity,
                                    int32_t waves, float time, float wave_scale,
                                    const void *x_waves, size_t x_size,
                                    void *y_waves, size_t y_size,
                                    const nmo_matrix_t *wind_matrix)
{
    if (engine == NULL) {
        return false;
    }
    const pms_wave_t *xs = (const pms_wave_t *)x_waves;
    pms_wave_t *ys = (pms_wave_t *)y_waves;
    int32_t held_x = x_waves != NULL ? (int32_t)(x_size / sizeof(pms_wave_t)) : 0;
    int32_t held_y = y_waves != NULL ? (int32_t)(y_size / sizeof(pms_wave_t)) : 0;
    waves = waves < held_x ? waves : held_x;
    waves = waves < held_y ? waves : held_y;
    eng_matrix_t matrix;
    if (wind_matrix != NULL) {
        matrix = *wind_matrix;
    } else {
        memset(&matrix, 0, sizeof(matrix));
    }
    for (int32_t i = 0; i < waves; i++) {
        ys[i].moved_phase = (float)(ys[i].phase - (double)time * ys[i].k * ys[i].speed);
    }
    uint32_t count = 0;
    eng_mesh_handle_t *copy = eng_deformation_mesh(engine, entity, &count);
    if (copy == NULL) {
        return false;
    }
    for (uint32_t v = 0; v < count; v++) {
        nmo_vector_t *p = &copy->vertices[v].position;
        eng_vector_t original = {p->x, p->y, p->z}, turned;
        eng_vector_rotate(&turned, &matrix, &original);
        turned.x = turned.x * wave_scale;
        turned.y = turned.y * wave_scale;
        turned.z = turned.z * wave_scale;
        float push = turned.x;
        for (int32_t i = 0; i < waves; i++) {
            push = pms_sine(turned.z * xs[i].k - xs[i].phase) * xs[i].amplitude + push;
        }
        turned.x = turned.x + push;
        float height = 0.0f;
        for (int32_t i = 0; i < waves; i++) {
            height = pms_sine(turned.x * ys[i].k - ys[i].moved_phase) * ys[i].amplitude + height;
            height = (float)(pms_sine((float)(turned.x * ys[i].k * 0.5f) - ys[i].moved_phase) * ys[i].amplitude *
                             0.80000001 + height);
        }
        p->y = height;
    }
    eng_mesh_vertices_moved(engine, copy, true);
    return true;
}

bool nmo_engine_prepare_ripple(nmo_engine_t *engine, nmo_object_id_t entity, uint32_t count,
                               void **out_grid, size_t *out_grid_size,
                               void **out_rest, size_t *out_rest_size)
{
    if (out_grid != NULL) *out_grid = NULL;
    if (out_grid_size != NULL) *out_grid_size = 0;
    if (out_rest != NULL) *out_rest = NULL;
    if (out_rest_size != NULL) *out_rest_size = 0;
    if (engine == NULL) {
        return false;
    }
    if (out_rest != NULL && out_rest_size != NULL) {
        *out_rest = nmo_engine_save_mesh_positions(engine, entity, out_rest_size);
    }
    if (out_grid != NULL && out_grid_size != NULL) {
        float *grid = (float *)eng_storage_calloc(engine->host_allocator,
                                                  count > 0 ? (size_t)2u * count : 1u, sizeof(float));
        if (grid != NULL) {
            *out_grid = grid;
            *out_grid_size = 2u * (size_t)count * sizeof(float);
        }
    }
    return true;
}

bool nmo_engine_ripple_is_ready(uint32_t count, const void *grid, size_t grid_size,
                                const void *rest, size_t rest_size)
{
    const float *heights = grid != NULL && grid_size >= 2u * (size_t)count * sizeof(float) ? (const float *)grid : NULL;
    uint32_t saved_count = count;
    const nmo_vector_t *saved = saved_vertices(rest, rest_size, &saved_count);
    return heights != NULL && saved != NULL && saved_count >= count;
}

bool nmo_engine_step_ripple(nmo_engine_t *engine, nmo_object_id_t entity,
                            uint32_t count, int32_t side,
                            void *grid_data, size_t grid_size,
                            const void *rest_data, size_t rest_size,
                            bool dropping, float drop, float viscosity, float speed)
{
    if (engine == NULL) {
        return false;
    }
    uint32_t live_count = 0;
    eng_mesh_handle_t *copy = eng_deformation_mesh(engine, entity, &live_count);
    if (copy == NULL || live_count != count) {
        return false;
    }
    float *grid = grid_data != NULL && grid_size >= 2u * (size_t)count * sizeof(float) ? (float *)grid_data : NULL;
    uint32_t saved_count = count;
    const nmo_vector_t *saved = saved_vertices(rest_data, rest_size, &saved_count);
    if (grid == NULL || saved == NULL || saved_count < count) {
        return false;
    }
    if (dropping) {
        float range = (float)(side - 1);
        int32_t column = (int32_t)(int64_t)((double)eng_random_u15(engine) * range * 0.000030518509 + 1.0);
        int32_t row = (int32_t)(int64_t)((double)eng_random_u15(engine) * range * 0.000030518509 + 1.0);
        static const float weights[3][3] = {{0.0625f, 0.125f, 0.0625f}, {0.125f, 0.25f, 0.125f},
                                            {0.0625f, 0.125f, 0.0625f}};
        for (int32_t dr = -1; dr <= 1; dr++) {
            for (int32_t dc = -1; dc <= 1; dc++) {
                int64_t cell = (int64_t)(row + dr) * side + column + dc;
                if (cell >= 0 && cell < (int64_t)count) { /* the DLL writes past the grid there */
                    grid[2 * cell + 1] = grid[2 * cell + 1] - drop * weights[dr + 1][dc + 1];
                }
            }
        }
    }
    for (int32_t r = 0; r < side; r++) {
        for (int32_t c = 0; c < side; c++) {
            float *cell = &grid[2 * ((size_t)r * (size_t)side + (size_t)c)];
            double mean = 0.0;
            if (r <= 1 || r >= side - 1 || c <= 1 || c >= side - 1) {
                cell[0] = 0.0f;
                cell[1] = 0.0f;
            } else {
#define H(rr, cc) ((double)grid[2 * ((size_t)(rr) * (size_t)side + (size_t)(cc))])
                double diagonal = H(r + 1, c + 1) + H(r - 1, c + 1) + H(r + 1, c - 1) + H(r - 1, c - 1);
                double straight = H(r, c - 1) + H(r, c + 1) + H(r - 1, c) + H(r + 1, c);
#undef H
                mean = diagonal * 0.082999997 + straight * 0.16599999;
            }
            float eased = viscosity * cell[1];
            cell[1] = (float)((mean - cell[0]) * speed + eased);
        }
    }
    for (uint32_t v = 0; v < count; v++) {
        float height = grid[2 * v + 1] + grid[2 * v];
        grid[2 * v] = height;
        copy->vertices[v].position = (nmo_vector_t){saved[v].x, height, saved[v].z};
    }
    eng_mesh_vertices_moved(engine, copy, true);
    return true;
}
