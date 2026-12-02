/** @file mesh_waves.c Mesh construction and deformation from height maps, fields and waves. */

#include "../../kernel/graph/block_util.h"
#include "mesh_edit.h"
#include "engine/sdk/nmo_engine_mesh_edit.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/nmo_class_ids.h"
#include "type/nmo_type_guids.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_query.h"
#include <stdlib.h>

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

/* The callbacks' copy of the mesh's positions into local `pos` (attach, load, edit) */
void nmo_engine_block_save_mesh_positions(blk_t *b, int pos)
{
    uint32_t count = 0;
    eng_mesh_handle_t *copy = eng_deformation_mesh(b->engine, nmo_engine_block_target(b), &count);
    if (copy == NULL || count == 0) {
        return;
    }
    nmo_vector_t *saved =
        (nmo_vector_t *)eng_storage_alloc(b->engine->host_allocator, count * sizeof(*saved));
    if (saved == NULL) {
        return;
    }
    for (uint32_t v = 0; v < count; v++) {
        saved[v] = copy->vertices[v].position;
    }
    nmo_engine_block_set_local_value(b, pos, saved, count * sizeof(*saved));
    eng_storage_free(b->engine->host_allocator, saved);
}

/* The positions local `pos` holds, back on the mesh (delete, detach, reset) */
void nmo_engine_block_restore_mesh_positions(blk_t *b, int pos)
{
    uint32_t count = 0;
    eng_mesh_handle_t *copy = eng_deformation_mesh(b->engine, nmo_engine_block_target(b), &count);
    const eng_param_t *saved = block_local(b, pos);
    if (copy == NULL || saved == NULL || eng_param_value(b->engine, saved)->data == NULL || eng_param_value(b->engine, saved)->size < sizeof(nmo_vector_t)) {
        return;
    }
    const nmo_vector_t *positions = (const nmo_vector_t *)eng_param_value(b->engine, saved)->data;
    for (uint32_t v = 0; v < count && (v + 1) * sizeof(nmo_vector_t) <= eng_param_value(b->engine, saved)->size; v++) {
        copy->vertices[v].position = positions[v];
    }
    eng_mesh_vertices_moved(b->engine, copy, true);
}

/* The positions local `pos` holds, `count` at most; NULL for none */
static const nmo_vector_t *saved_vertices(blk_t *b, int pos, uint32_t *count)
{
    const eng_param_t *saved = block_local(b, pos);
    if (saved == NULL || eng_param_value(b->engine, saved)->data == NULL) {
        return NULL;
    }
    uint32_t held = (uint32_t)(eng_param_value(b->engine, saved)->size / sizeof(nmo_vector_t));
    *count = held < *count ? held : *count;
    return (const nmo_vector_t *)eng_param_value(b->engine, saved)->data;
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

bool nmo_engine_block_displace_alpha(nmo_engine_block_t *b, int32_t channel, int height_input)
{
    nmo_engine_t *engine = b->engine;
    uint32_t count = 0;
    eng_mesh_handle_t *copy = eng_deformation_mesh(engine, nmo_engine_block_target(b), &count);
    if (copy == NULL) return false;
    nmo_object_id_t material = nmo_engine_mesh_material(engine, copy->mesh, channel + 1);
    nmo_object_id_t texture_id = eng_material_texture(engine, material);
    eng_texture_t *texture = texture_id != 0 ? eng_texture(engine, texture_id) : NULL;
    eng_surface_t *surface = texture != NULL ? eng_texture_surface(engine, texture, -1) : NULL;
    if (surface == NULL || surface->rgba == NULL) {
        return false; /* the DLL calls through a missing material or texture */
    }
    float height = get_in_float(b, height_input, 1.0f);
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

void nmo_engine_block_deform_magnet(nmo_engine_block_t *b, int rest_local, nmo_vector_t centre,
    float radius, float max_distance, float min_distance, float strength, bool sinus, float time)
{
    nmo_engine_t *engine = b->engine;
    uint32_t count = 0;
    eng_mesh_handle_t *copy = eng_deformation_mesh(engine, nmo_engine_block_target(b), &count);
    if (copy == NULL) return;
    const eng_vector_t *rest = saved_vertices(b, rest_local, &count);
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


void nmo_engine_block_prepare_circular_waves(nmo_engine_block_t *b, int waves, int first, int waves_local)
{
    nmo_engine_t *engine = b->engine;
    int32_t target = target_entity(b);
    if (target < 0) return;
    eng_vector_t min = {0, 0, 0}, max = {0, 0, 0};
    eng_entity_local_box(engine, target, &min, &max);
    float dy = min.y - max.y, dz = min.z - max.z, dx = min.x - max.x;
    float diagonal = (float)(sqrt((double)(dz * dz + dy * dy + dx * dx)) * 6.2800002);
    sinus_wave_t *made =
        waves > 0 ? (sinus_wave_t *)eng_storage_calloc(engine->host_allocator, (size_t)waves, sizeof(*made))
                  : NULL;
    for (int32_t i = 0; made != NULL && i < waves; i++) {
        sinus_wave_t *w = &made[i];
        w->speed = (float)(get_in_float(b, first + 4 * i, 0.0f) * 0.0099999998);
        w->height = get_in_float(b, first + 4 * i + 1, 0.0f);
        w->wavelength = get_in_float(b, first + 4 * i + 2, 0.0f);
        w->k = diagonal / w->wavelength;
        eng_vector_t at = get_in_vector(b, first + 4 * i + 3, 0.0f, 0.0f, 0.0f);
        w->x = at.x;
        w->z = at.z;
    }
    if (made != NULL) {
        nmo_engine_block_set_local_value(b, waves_local, made, (size_t)waves * sizeof(*made));
    }
    eng_storage_free(engine->host_allocator, made);
}

bool nmo_engine_block_step_circular_waves(nmo_engine_block_t *b, int waves, int waves_local)
{
    nmo_engine_t *engine = b->engine;
    eng_param_t *param = block_local(b, waves_local);
    sinus_wave_t *wave = param != NULL ? (sinus_wave_t *)eng_param_value(engine, param)->data : NULL;
    int32_t held = param != NULL ? (int32_t)(eng_param_value(engine, param)->size / sizeof(sinus_wave_t)) : 0;
    waves = waves < held ? waves : held;
    float delta = nmo_engine_block_delta_time(b);
    for (int32_t i = 0; i < waves; i++) {
        wave[i].time = wave[i].speed * delta + wave[i].time;
        wave[i].phase = wave[i].time * wave[i].k;
    }
    uint32_t count = 0;
    eng_mesh_handle_t *copy = eng_deformation_mesh(engine, nmo_engine_block_target(b), &count);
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


void nmo_engine_block_prepare_spectral_waves(nmo_engine_block_t *b, int waves, int first_input,
    float wind, float max_amplitude, const nmo_engine_mesh_wave_slots_t *slots)
{
    nmo_engine_t *engine = b->engine;
    uint32_t seed = 10;
    pms_wave_t *xs =
        waves > 0 ? (pms_wave_t *)eng_storage_calloc(engine->host_allocator, (size_t)waves, sizeof(*xs))
                  : NULL;
    pms_wave_t *ys =
        waves > 0 ? (pms_wave_t *)eng_storage_calloc(engine->host_allocator, (size_t)waves, sizeof(*ys))
                  : NULL;
    const double pi2_4 = pow(6.283185482025146, 4.0);
    for (int32_t i = 0; xs != NULL && ys != NULL && i < waves; i++) {
        pms_wave_t *y = &ys[i], *x = &xs[i];
        y->wavelength = get_in_float(b, first_input + 0 + 3 * i, 0.0f);
        y->k = (float)(6.2831855 / y->wavelength);
        y->frequency = (float)(pow((double)y->k * 9.81, 0.5) * 0.1591549386630057);
        y->amplitude = (float)(0.7698888000000002 / (pow((double)y->frequency, 5.0) * pi2_4));
        y->amplitude = (float)(exp(-pow((double)y->frequency * 3.92156862745098, -4.0)) * y->amplitude);
        y->amplitude = (float)(y->amplitude / (0.16 / max_amplitude));
        y->amplitude = pms_random(&seed, -1.0f, 1.0f) * y->amplitude;
        y->phase = pms_random(&seed, 0.0f, 6.2831855f);
        y->speed = (float)(pow(9.81 / y->k, 0.5) * 5.0);
        x->wavelength = get_in_float(b, first_input + 1 + 3 * i, 0.0f);
        x->amplitude = get_in_float(b, first_input + 2 + 3 * i, 0.0f);
        x->k = x->wavelength == 0.0f ? 0.0f : (float)(6.2831855 / x->wavelength);
        x->phase = pms_random(&seed, 0.0f, 6.2831855f);
    }
    if (xs != NULL && ys != NULL) {
        nmo_engine_block_set_local_value(b, slots->x_waves, xs, (size_t)waves * sizeof(*xs));
        nmo_engine_block_set_local_value(b, slots->y_waves, ys, (size_t)waves * sizeof(*ys));
    }
    eng_storage_free(engine->host_allocator, xs);
    eng_storage_free(engine->host_allocator, ys);
    eng_matrix_t matrix;
    const eng_vector_t up = {0.0f, 1.0f, 0.0f};
    eng_matrix_from_rotation(&matrix, &up, wind);
    nmo_engine_block_set_local_value(b, slots->wind, &matrix, sizeof(matrix));
}

bool nmo_engine_block_step_spectral_waves(nmo_engine_block_t *b, int waves,
    float time_scale, float wave_scale, const nmo_engine_mesh_wave_slots_t *slots)
{
    nmo_engine_t *engine = b->engine;
    nmo_object_id_t target = nmo_engine_block_target(b);
    float time = (float)(time_scale * nmo_engine_block_delta_time(b) * 0.000099999997 +
                         get_local_float(b, slots->time, 0.0f));
    nmo_engine_block_set_local_value(b, slots->time, &time, sizeof(time));
    eng_param_t *xp = block_local(b, slots->x_waves), *yp = block_local(b, slots->y_waves);
    pms_wave_t *xs = xp != NULL ? (pms_wave_t *)eng_param_value(engine, xp)->data : NULL, *ys = yp != NULL ? (pms_wave_t *)eng_param_value(engine, yp)->data : NULL;
    int32_t held_x = xp != NULL ? (int32_t)(eng_param_value(engine, xp)->size / sizeof(pms_wave_t)) : 0;
    int32_t held_y = yp != NULL ? (int32_t)(eng_param_value(engine, yp)->size / sizeof(pms_wave_t)) : 0;
    waves = waves < held_x ? waves : held_x;
    waves = waves < held_y ? waves : held_y;
    eng_matrix_t matrix;
    memset(&matrix, 0, sizeof(matrix));
    nmo_engine_block_get_local_value(b, slots->wind, &matrix, sizeof(matrix));
    for (int32_t i = 0; i < waves; i++) {
        ys[i].moved_phase = (float)(ys[i].phase - (double)time * ys[i].k * ys[i].speed);
    }
    uint32_t count = 0;
    eng_mesh_handle_t *copy = eng_deformation_mesh(engine, target, &count);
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

void nmo_engine_block_prepare_ripple(nmo_engine_block_t *b, uint32_t count, int grid_local, int rest_local)
{
    nmo_engine_block_save_mesh_positions(b, rest_local);
    float *grid = (float *)eng_storage_calloc(b->engine->host_allocator,
                                              count > 0 ? (size_t)2u * count : 1u, sizeof(float));
    if (grid != NULL) {
        nmo_engine_block_set_local_value(b, grid_local, grid, 2u * count * sizeof(float));
    }
    eng_storage_free(b->engine->host_allocator, grid);
}

bool nmo_engine_block_ripple_is_ready(nmo_engine_block_t *b, uint32_t count, int grid_local, int rest_local)
{
    eng_param_t *gp = block_local(b, grid_local);
    float *grid = gp != NULL && eng_param_value(b->engine, gp)->size >= 2u * count * sizeof(float) ? (float *)eng_param_value(b->engine, gp)->data : NULL;
    uint32_t saved_count = count;
    const nmo_vector_t *saved = saved_vertices(b, rest_local, &saved_count);
    return grid != NULL && saved != NULL && saved_count >= count;
}

void nmo_engine_block_step_ripple(nmo_engine_block_t *b, uint32_t count, int32_t side,
    int grid_local, int rest_local, bool dropping, float drop, float viscosity, float speed)
{
    nmo_engine_t *engine = b->engine;
    uint32_t live_count = 0;
    eng_mesh_handle_t *copy = eng_deformation_mesh(engine, nmo_engine_block_target(b), &live_count);
    if (copy == NULL || live_count != count) return;
    eng_param_t *gp = block_local(b, grid_local);
    float *grid = gp != NULL && eng_param_value(engine, gp)->size >= 2u * count * sizeof(float) ? (float *)eng_param_value(engine, gp)->data : NULL;
    uint32_t saved_count = count;
    const nmo_vector_t *saved = saved_vertices(b, rest_local, &saved_count);
    if (grid == NULL || saved == NULL || saved_count < count) return;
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
}
