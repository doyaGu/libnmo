/**
 * @file curve2d.c
 * @brief 2D curve parameter values (CK2dCurve), as CK2.dll reads and evaluates them.
 *
 * A 2D curve parameter saves its curve in a sub-chunk. The engine reads it
 * once, when the parameter loads, into flat bytes: a header and the control
 * points sorted by x with their tangents worked out (CK2dCurve::Read and
 * Update). Flat bytes copy like any other parameter value, so a curve passes
 * along links and shared inputs. nmo_engine_curve_y() is CK2dCurve::GetY.
 */

#include "../../engine_internal.h"

#include "core/nmo_arena.h"
#include "format/nmo_chunk_api.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/nmo_object_enum_defs.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define CURVE_MAGIC 0x56524332u /* "2CRV" */

/* CK2dCurvePoint flags */
#define CURVE_POINT_USE_TANGENTS 0x01u /* the saved tangents, not t,c,b ones */
#define CURVE_POINT_LINEAR 0x02u       /* a straight segment to the next point */

/* CK_STATESAVE_2DCURVE* identifiers (CK_PARAM_2DCURVE_* live in nmo_parameter_schemas.h) */
#define CURVE_ID_FIT_COEFF 0x40u
#define CURVE_ID_SAVE_POINTS 0x3f800u
#define CURVE_POINT_ID_TCB 0x800u
#define CURVE_POINT_ID_TANGENTS 0x1000u
#define CURVE_POINT_ID_DEFAULT_DATA 0x4000u

#define CURVE_EPSILON 0.000099999997f

typedef nmo_curve2d_point_t curve_point_t;

typedef struct curve_header {
    uint32_t magic;
    uint32_t count;
    float fitting_coeff;
} curve_header_t;

/* ============================================================================
 * Update
 * ============================================================================ */

/* Scale tangent (x, y) so its x is `to_x` (left alone when its x is 0). */
static void curve_scale_tangent(float *x, float *y, float to_x)
{
    if (*x != 0.0f) {
        float scale = to_x / *x;
        *x *= scale;
        *y *= scale;
    }
}

/* CK2dCurve::UpdatePointsAndTangents, without the fitted positions nothing reads here */
static void curve_update_tangents(curve_point_t *points, uint32_t count)
{
    if (count < 2) {
        return;
    }
    curve_point_t *first = &points[0];
    float dx = points[1].x - first->x, dy = points[1].y - first->y;
    if ((first->flags & CURVE_POINT_USE_TANGENTS) == 0) {
        float t = 1.0f - first->tension, c = first->continuity, b = 1.0f - first->bias;
        float out = (1.0f - c) * t * b, in = (c + 1.0f) * t * b;
        first->out_x = dx * out * 0.5f;
        first->out_y = dy * out * 0.5f;
        first->in_x = dx * in * 0.5f;
        first->in_y = dy * in * 0.5f;
    }
    curve_scale_tangent(&first->in_x, &first->in_y, CURVE_EPSILON);
    curve_scale_tangent(&first->out_x, &first->out_y, dx == 0.0f ? CURVE_EPSILON : dx);

    for (uint32_t i = 1; i + 1 < count; i++) {
        curve_point_t *p = &points[i];
        float pdx = p->x - points[i - 1].x, pdy = p->y - points[i - 1].y;
        float ndx = points[i + 1].x - p->x, ndy = points[i + 1].y - p->y;
        if ((p->flags & CURVE_POINT_USE_TANGENTS) == 0) {
            float t = 1.0f - p->tension, c = p->continuity, b = p->bias;
            float out_prev = (1.0f + c) * t * (1.0f + b);
            float in_prev = (1.0f - c) * t * (1.0f + b);
            p->out_x = (pdx * out_prev + ndx * (1.0f - c) * t * (1.0f - b)) * 0.5f;
            p->out_y = (pdy * out_prev + ndy * (1.0f - c) * t * (1.0f - b)) * 0.5f;
            p->in_x = (pdx * in_prev + ndx * (1.0f + c) * t * (1.0f - b)) * 0.5f;
            p->in_y = (pdy * in_prev + ndy * (1.0f + c) * t * (1.0f - b)) * 0.5f;
        }
        curve_scale_tangent(&p->in_x, &p->in_y, pdx == 0.0f ? CURVE_EPSILON : pdx);
        curve_scale_tangent(&p->out_x, &p->out_y, ndx == 0.0f ? CURVE_EPSILON : ndx);
    }

    curve_point_t *last = &points[count - 1];
    dx = last->x - points[count - 2].x;
    dy = last->y - points[count - 2].y;
    if ((last->flags & CURVE_POINT_USE_TANGENTS) == 0) {
        float t = 1.0f - last->tension, c = last->continuity, b = last->bias;
        float out = (c + 1.0f) * (b + 1.0f) * t, in = t * (1.0f - c) * (b + 1.0f);
        last->out_x = dx * out * 0.5f;
        last->out_y = dy * out * 0.5f;
        last->in_x = dx * in * 0.5f;
        last->in_y = dy * in * 0.5f;
    }
    curve_scale_tangent(&last->in_x, &last->in_y, dx == 0.0f ? CURVE_EPSILON : dx);
    curve_scale_tangent(&last->out_x, &last->out_y, 0.001f);
}

/* CK2dCurve::Update: points in x order (a point moves only before a smaller x), tangents */
static void curve_update(curve_point_t *points, uint32_t count)
{
    for (uint32_t i = 1; i < count; i++) {
        curve_point_t point = points[i];
        uint32_t j = i;
        for (; j > 0 && point.x < points[j - 1].x; j--) {
            points[j] = points[j - 1];
        }
        points[j] = point;
    }
    curve_update_tangents(points, count);
}

/* ============================================================================
 * Read
 * ============================================================================ */

static float read_float(nmo_chunk_t *chunk)
{
    float value = 0.0f;
    nmo_chunk_read_float(chunk, &value);
    return value;
}

static int32_t read_int(nmo_chunk_t *chunk)
{
    int32_t value = 0;
    nmo_chunk_read_int(chunk, &value);
    return value;
}

/* The points a CK2dCurve has before it reads: (0,0) and (1,1). */
static curve_point_t *curve_default_points(nmo_allocator_t *scratch, uint32_t count)
{
    curve_point_t *points =
        (curve_point_t *)eng_storage_calloc(scratch, count > 2 ? count : 2, sizeof(*points));
    if (points != NULL) {
        points[1].x = 1.0f;
        points[1].y = 1.0f;
    }
    return points;
}

/* Resize, as XArray::Resize does: the points kept stay, new ones start zeroed. */
static curve_point_t *curve_resize(nmo_allocator_t *scratch, curve_point_t *points,
                                   uint32_t *count, uint32_t new_count)
{
    size_t old_size = (size_t)*count * sizeof(*points);
    size_t new_size = (new_count > 0 ? (size_t)new_count : 1u) * sizeof(*points);
    curve_point_t *grown =
        (curve_point_t *)nmo_realloc_copy(scratch, points, old_size, new_size, 0u);
    if (grown == NULL) {
        eng_storage_free(scratch, points);
        return NULL;
    }
    if (new_count > *count) {
        memset(&grown[*count], 0, (new_count - *count) * sizeof(*grown));
    }
    *count = new_count;
    return grown;
}

/* CK2dCurvePoint::Read: a point of an old curve, from its own sub-chunk. */
static void curve_read_old_point(nmo_chunk_t *chunk, curve_point_t *point)
{
    if (nmo_chunk_seek_identifier(chunk, CURVE_POINT_ID_DEFAULT_DATA) == NMO_OK) {
        nmo_object_id_t ignored = 0;
        nmo_chunk_read_object_id(chunk, &ignored);
        point->flags = read_int(chunk) != 0 ? point->flags | CURVE_POINT_USE_TANGENTS
                                            : point->flags & ~CURVE_POINT_USE_TANGENTS;
        point->flags = read_int(chunk) != 0 ? point->flags | CURVE_POINT_LINEAR
                                            : point->flags & ~CURVE_POINT_LINEAR;
        point->x = read_float(chunk);
        point->y = read_float(chunk);
    }
    if (nmo_chunk_seek_identifier(chunk, CURVE_POINT_ID_TCB) == NMO_OK) {
        point->tension = read_float(chunk);
        point->continuity = read_float(chunk);
        point->bias = read_float(chunk);
    }
    if (nmo_chunk_seek_identifier(chunk, CURVE_POINT_ID_TANGENTS) == NMO_OK) {
        point->in_x = read_float(chunk);
        point->in_y = read_float(chunk);
        point->out_x = read_float(chunk);
        point->out_y = read_float(chunk);
    }
}

/* CK2dCurve::Read. Returns the points (count in *count), NULL when out of memory. */
static curve_point_t *curve_read(nmo_allocator_t *scratch, nmo_chunk_t *chunk,
                                 uint32_t *count, float *out_fitting_coeff)
{
    *count = 2;
    if (out_fitting_coeff != NULL) {
        *out_fitting_coeff = 10.0f;
    }
    curve_point_t *points = curve_default_points(scratch, 2);
    if (points == NULL || nmo_chunk_start_read(chunk) != NMO_OK) {
        return points;
    }
    if ((int16_t)nmo_chunk_get_data_version(chunk) < 1) {
        if (nmo_chunk_seek_identifier(chunk, CURVE_ID_FIT_COEFF) == NMO_OK &&
            out_fitting_coeff != NULL) {
            float coeff = read_float(chunk);
            if (coeff > 0.0f) {
                *out_fitting_coeff = coeff;
            }
        }
        if (nmo_chunk_seek_identifier(chunk, CURVE_ID_SAVE_POINTS) == NMO_OK) {
            int32_t saved = read_int(chunk);
            points = curve_resize(scratch, points, count, saved > 0 ? (uint32_t)saved : 0u);
            for (uint32_t i = 0; points != NULL && i < *count; i++) {
                nmo_object_id_t ignored = 0;
                nmo_chunk_t *sub = NULL;
                nmo_chunk_read_object_id(chunk, &ignored);
                if (nmo_chunk_read_sub_chunk(chunk, &sub) == NMO_OK && sub != NULL) {
                    if (nmo_chunk_start_read(sub) == NMO_OK) {
                        curve_read_old_point(sub, &points[i]);
                    }
                    nmo_chunk_destroy(sub);
                }
            }
        }
    }
    if (points != NULL && nmo_chunk_seek_identifier(chunk, CK_PARAM_2DCURVE_NEW_DATA) == NMO_OK) {
        /* An object array (a count and one ID per point), then the fitting coefficient */
        int32_t saved = read_int(chunk);
        for (int32_t i = 0; i < saved; i++) {
            read_int(chunk);
        }
        float coeff = read_float(chunk);
        if (out_fitting_coeff != NULL && coeff > 0.0f) {
            *out_fitting_coeff = coeff;
        }
        points = curve_resize(scratch, points, count, saved > 0 ? (uint32_t)saved : 0u);
        uint32_t kept = 0;
        for (uint32_t i = 0; points != NULL && i < *count; i++) {
            uint32_t flags = (uint32_t)read_int(chunk);
            if ((flags & CK_PARAM_2DCURVE_PT_SAVED) == 0) {
                continue;
            }
            curve_point_t *point = &points[kept++];
            point->flags = flags & ~CK_PARAM_2DCURVE_PT_SAVED;
            point->x = read_float(chunk);
            point->y = read_float(chunk);
            point->tension = read_float(chunk);
            point->continuity = read_float(chunk);
            point->bias = read_float(chunk);
            read_float(chunk); /* length and time, worked out again */
            read_float(chunk);
            point->in_x = read_float(chunk);
            point->in_y = read_float(chunk);
            point->out_x = read_float(chunk);
            point->out_y = read_float(chunk);
        }
        if (points != NULL) {
            points = curve_resize(scratch, points, count, kept);
        }
    }
    return points;
}

bool eng_curve_value(nmo_allocator_t *storage, const nmo_parameter_state_t *state, uint8_t **out_data, uint32_t *out_size)
{
    uint32_t count = 2;
    float fitting_coeff = 10.0f;
    curve_point_t *points = NULL;
    if (state != NULL && state->mode == CKPARAM_MODE_SUBCHUNK && state->subchunk != NULL) {
        /* The 2D curve type's save function wraps the curve: identifier 0xE, then its chunk */
        nmo_arena_t *arena = nmo_arena_create(storage, 4096u);
        nmo_chunk_t *saved = arena != NULL ? nmo_chunk_clone(state->subchunk, arena) : NULL;
        nmo_chunk_t *chunk = NULL;
        if (saved == NULL) {
            nmo_arena_destroy(arena);
            return false;
        }
        if (nmo_chunk_start_read(saved) == NMO_OK &&
            nmo_chunk_seek_identifier(saved, CK_PARAM_2DCURVE_ID) == NMO_OK) {
            nmo_chunk_read_sub_chunk(saved, &chunk);
        }
        points = chunk != NULL ? curve_read(storage, chunk, &count, &fitting_coeff)
                               : curve_default_points(storage, count);
        nmo_chunk_destroy(chunk);
        nmo_arena_destroy(arena);
    } else {
        points = curve_default_points(storage, count);
    }
    if (points == NULL) {
        return false;
    }
    curve_update(points, count);

    size_t size = sizeof(curve_header_t) + count * sizeof(curve_point_t);
    uint8_t *data = eng_storage_calloc(storage, 1, size);
    if (data == NULL) {
        eng_storage_free(storage, points);
        return false;
    }
    const curve_header_t header = {CURVE_MAGIC, count, fitting_coeff};
    memcpy(data, &header, sizeof(header));
    if (count > 0) {
        memcpy(data + sizeof(header), points, count * sizeof(curve_point_t));
    }
    eng_storage_free(storage, points);
    *out_data = data;
    *out_size = (uint32_t)size;
    return true;
}

/* ============================================================================
 * GetY
 * ============================================================================ */

static nmo_vector2_t curve_cubic(const curve_point_t *start, const curve_point_t *end, float t)
{
    float t2 = t * t, t3 = t2 * t;
    float h1 = 2.0f * t3 - 3.0f * t2 + 1.0f;
    float h2 = -2.0f * t3 + 3.0f * t2;
    float h3 = t3 - 2.0f * t2 + t, h4 = t3 - t2;
    return (nmo_vector2_t){
        h1 * start->x + h2 * end->x + h3 * start->out_x + h4 * end->in_x,
        h1 * start->y + h2 * end->y + h3 * start->out_y + h4 * end->in_y,
    };
}

static float curve_unit(float value)
{
    return value > 1.0f ? 1.0f : value < 0.0f ? 0.0f : value;
}

/* The points of a 2D curve parameter value; NULL when the bytes hold none */
static const curve_point_t *curve_points(const void *curve, size_t size, uint32_t *out_count)
{
    curve_header_t header;
    if (curve == NULL || size < sizeof(header)) {
        return NULL;
    }
    memcpy(&header, curve, sizeof(header));
    if (header.magic != CURVE_MAGIC ||
        (size - sizeof(header)) / sizeof(curve_point_t) < header.count) {
        return NULL;
    }
    *out_count = header.count;
    return (const curve_point_t *)(const void *)((const uint8_t *)curve + sizeof(header));
}

float nmo_engine_parameter_curve_y(const nmo_engine_t *engine, nmo_object_id_t parameter,
                                    float x)
{
    const eng_param_t *curve = engine != NULL ? eng_live_value_parameter(engine, parameter) : NULL;
    return curve != NULL && eng_param_value(engine, curve)->data != NULL
        ? nmo_engine_curve_y(eng_param_value(engine, curve)->data, eng_param_value(engine, curve)->size, x) : x;
}

float nmo_engine_curve_y(const void *curve, size_t size, float x)
{
    uint32_t count = 0;
    const curve_point_t *points = curve_points(curve, size, &count);
    if (points == NULL || count < 2) return 0.0f;
    x = curve_unit(x);
    uint32_t segment = 0;
    while (segment < count - 2 && !(points[segment + 1].x >= x)) segment++;
    const curve_point_t *start = &points[segment], *end = &points[segment + 1];
    if (x > end->x) return 0.0f;
    if (x <= start->x) return curve_unit(start->y);
    if (x == end->x) return curve_unit(end->y);
    if ((start->flags & CURVE_POINT_LINEAR) != 0) {
        float t = (x - start->x) / (end->x - start->x);
        return curve_unit(start->y + t * (end->y - start->y));
    }
    float low = 0.0f, high = 1.0f, t = 0.5f;
    nmo_vector2_t point = {0};
    for (int i = 0; i < 1000; i++) {
        point = curve_cubic(start, end, t);
        if (fabsf(point.x - x) < 1.0e-5f) break;
        if (point.x < x) low = t;
        else high = t;
        t = (low + high) * 0.5f;
    }
    return curve_unit(point.y);
}

bool eng_curve2d_points(const void *curve, size_t size,
                        const nmo_curve2d_point_t **out_points, uint32_t *out_count,
                        float *out_fitting_coeff)
{
    if (out_points == NULL || out_count == NULL) {
        return false;
    }
    *out_points = NULL;
    *out_count = 0u;
    if (out_fitting_coeff != NULL) {
        *out_fitting_coeff = 10.0f;
    }
    curve_header_t header;
    if (curve == NULL || size < sizeof(header)) {
        return false;
    }
    memcpy(&header, curve, sizeof(header));
    if (header.magic != CURVE_MAGIC ||
        (size - sizeof(header)) / sizeof(curve_point_t) < header.count) {
        return false;
    }
    *out_points = (const curve_point_t *)(const void *)((const uint8_t *)curve + sizeof(header));
    *out_count = header.count;
    if (out_fitting_coeff != NULL) {
        *out_fitting_coeff = header.fitting_coeff > 0.0f ? header.fitting_coeff : 10.0f;
    }
    return true;
}

/* CK2dCurve::Update: sum each segment's own straight line or 100 cubic chords. */
static float curve_lengths(const curve_point_t *points, uint32_t count, float *lengths)
{
    float total = 0.0f;
    if (lengths != NULL) lengths[0] = 0.0f;
    for (uint32_t i = 0; i + 1 < count; i++) {
        const curve_point_t *start = &points[i], *end = &points[i + 1];
        if ((start->flags & CURVE_POINT_LINEAR) != 0) {
            const float dx = end->x - start->x, dy = end->y - start->y;
            total += (float)sqrt((double)dx * dx + (double)dy * dy);
        } else {
            nmo_vector2_t previous = {start->x, start->y};
            for (int k = 1; k <= 100; k++) {
                nmo_vector2_t point = curve_cubic(start, end, (float)k * 0.01f);
                const float dx = point.x - previous.x, dy = point.y - previous.y;
                total += (float)sqrt((double)dx * dx + (double)dy * dy);
                previous = point;
            }
        }
        if (lengths != NULL) lengths[i + 1] = total;
    }
    return total;
}

bool eng_curve2d_length(const void *curve, size_t size, float *out_length)
{
    uint32_t count = 0;
    const curve_point_t *points = curve_points(curve, size, &count);
    if (points == NULL) return false;
    *out_length = curve_lengths(points, count, NULL);
    return true;
}

bool eng_curve2d_pos(nmo_allocator_t *scratch, const void *curve, size_t size, float step,
                     float out[2])
{
    uint32_t count = 0;
    const curve_point_t *points = curve_points(curve, size, &count);
    if (points == NULL || count < 2) return false;
    float *lengths = (float *)eng_storage_alloc(scratch, count * sizeof(*lengths));
    if (lengths == NULL) return false;
    float length = curve_lengths(points, count, lengths);
    float target = curve_unit(step) * length;
    uint32_t segment = 0;
    while (segment < count - 2 && !(lengths[segment + 1] > target)) segment++;
    const curve_point_t *start = &points[segment], *end = &points[segment + 1];
    float span = lengths[segment + 1] - lengths[segment];
    float t = span > 0.0f ? (target - lengths[segment]) / span : 0.0f;
    nmo_free(scratch, lengths);
    nmo_vector2_t point;
    if ((start->flags & CURVE_POINT_LINEAR) != 0) {
        point.x = start->x + (end->x - start->x) * t;
        point.y = start->y + (end->y - start->y) * t;
    } else {
        point = curve_cubic(start, end, t);
    }
    out[0] = point.x;
    out[1] = point.y;
    return true;
}
