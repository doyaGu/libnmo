/**
 * @file curve_eval.c
 * @brief CKCurve sampling and entity curve/point helpers.
 */

#include "transform_internal.h"

/* ============================================================================
 * Curves (CKCurve)
 * ============================================================================ */

/* A control point as CKCurve::Update leaves it: position in the curve's space, tangents, length so far */
typedef struct eng_curve_point {
    eng_vector_t position;
    eng_vector_t in, out;
    eng_curvepoint_properties_t properties;
    float length;
    bool linear;
} eng_curve_point_t;

static int eng_curve_index(int index, int count, bool opened)
{
    if (opened) {
        return index < 0 ? 0 : index >= count ? count - 1 : index;
    }
    return index >= 0 ? index % count : (count + index) % count;
}

static void eng_hermite(eng_vector_t *out, const eng_vector_t *p0, const eng_vector_t *p1,
                        const eng_vector_t *m0, const eng_vector_t *m1, float t)
{
    float t2 = t * t, t3 = t2 * t;
    float h00 = 2.0f * t3 - 3.0f * t2 + 1.0f, h10 = t3 - 2.0f * t2 + t;
    float h01 = -2.0f * t3 + 3.0f * t2, h11 = t3 - t2;
    out->x = h00 * p0->x + h10 * m0->x + h01 * p1->x + h11 * m1->x;
    out->y = h00 * p0->y + h10 * m0->y + h01 * p1->y + h11 * m1->y;
    out->z = h00 * p0->z + h10 * m0->z + h01 * p1->z + h11 * m1->z;
}

/*
 * CKCurve::GetPos: the world position at `step` (0..1) of the curve's
 * length. Update first: the control points in the curve's space, their TCB
 * or explicit tangents, the fitting pass, and the lengths (100 Hermite
 * samples a segment). False for a curve of fewer than two points. With
 * `local`, GetLocalPos: the position in the curve's space; with `mesh`,
 * UpdateMesh's line mesh vertices instead of a position.
 */
static bool eng_curve_mesh_build(nmo_allocator_t *scratch, const eng_curve_point_t *points,
                                 int count, bool opened, int32_t step_count, float length,
                                 eng_vector_t **out, int32_t *out_count);

/* With `length_point`, CKCurvePoint::GetLength: that point's length along the curve in
   `point_length` (false when it is not one of the curve's points). */
static bool eng_curve_sample(nmo_engine_t *engine, nmo_object_id_t curve_id, float step,
                            eng_vector_t *out, float *out_length, nmo_object_id_t tangent_point,
                            eng_vector_t *tangent_in, eng_vector_t *tangent_out, bool local,
                            eng_vector_t **mesh, int32_t *mesh_count, nmo_object_id_t length_point,
                            float *point_length, eng_vector_t *out_dir)
{
    int32_t curve = eng_entity_index(engine, curve_id);
    const eng_curve_points_t *control_points = eng_curve_points(engine,curve_id);
    int count = control_points != NULL ? (int)control_points->count : 0;
    if (count < 2) {
        if (control_points != NULL && out_length != NULL) { *out_length = 0; return out == NULL; }
        return false;
    }
    eng_curve_point_t *points =
        (eng_curve_point_t *)eng_storage_calloc(engine->host_allocator, (size_t)count, sizeof(*points));
    const nmo_curvepoint_state_t **descs =
        (const nmo_curvepoint_state_t **)eng_storage_calloc(engine->host_allocator, (size_t)count, sizeof(*descs));
    if (points == NULL || descs == NULL) {
        eng_storage_free(engine->host_allocator, points);
        eng_storage_free(engine->host_allocator, descs);
        return false;
    }
    eng_curve_properties_t properties;
    if (!eng_curve_get_properties(engine, curve_id, &properties)) {
        eng_storage_free(engine->host_allocator, points);
        eng_storage_free(engine->host_allocator, descs);
        return false;
    }
    bool opened = properties.opened != 0;
    for (int i = 0; i < count; i++) {
        nmo_object_id_t id = control_points->ids[i];
        int32_t point = id != 0 ? eng_entity_index(engine, id) : -1;
        descs[i] = point >= 0 ? (const nmo_curvepoint_state_t *)
                                    nmo_world_get(engine->world, id, NMO_CID_CURVEPOINT)
                              : NULL;
        if (point >= 0) {
            eng_vector_t world = eng_matrix_row(&eng_entity_at(engine, point)->world, 3);
            eng_entity_inverse_transform(engine, curve, &points[i].position, &world, -1);
        }
        if (descs[i] != NULL) eng_curvepoint_get_properties(engine,id,&points[i].properties);
        points[i].linear = points[i].properties.linear != 0;
    }
    /* GetTangentsByIndex: TCB from the neighbours, or the point's own */
    for (int i = 0; i < count; i++) {
        const nmo_curvepoint_state_t *d = descs[i];
        if (d != NULL && d->tangent_mode != 0) {
            points[i].in = (eng_vector_t){d->tangent_in.x, d->tangent_in.y, d->tangent_in.z};
            points[i].out = (eng_vector_t){d->tangent_out.x, d->tangent_out.y, d->tangent_out.z};
            continue;
        }
        float t = points[i].properties.tension, c = points[i].properties.continuity;
        float b = points[i].properties.bias;
        const eng_vector_t *p = &points[i].position;
        const eng_vector_t *prev = &points[eng_curve_index(i - 1, count, opened)].position;
        const eng_vector_t *next = &points[eng_curve_index(i + 1, count, opened)].position;
        eng_vector_t dn = {p->x - prev->x, p->y - prev->y, p->z - prev->z};
        eng_vector_t dp = {next->x - p->x, next->y - p->y, next->z - p->z};
        float out_dp = (1.0f - t) * (1.0f - c) * (1.0f - b), out_dn = (1.0f - t) * (c + 1.0f) * (b + 1.0f);
        float in_dp = (1.0f - t) * (c + 1.0f) * (1.0f - b), in_dn = (1.0f - t) * (1.0f - c) * (b + 1.0f);
        points[i].out = (eng_vector_t){(out_dp * dp.x + out_dn * dn.x) * 0.5f,
                                       (out_dp * dp.y + out_dn * dn.y) * 0.5f,
                                       (out_dp * dp.z + out_dn * dn.z) * 0.5f};
        points[i].in = (eng_vector_t){(in_dn * dn.x + in_dp * dp.x) * 0.5f,
                                      (in_dn * dn.y + in_dp * dp.y) * 0.5f,
                                      (in_dn * dn.z + in_dp * dp.z) * 0.5f};
    }
    /* CKCurvePoint::GetTangents: the point's tangents as Update left them */
    if (tangent_point != 0) {
        bool found = false;
        for (int i = 0; i < count && !found; i++) {
            if (control_points->ids[i] == tangent_point) {
                *tangent_in = points[i].in;
                *tangent_out = points[i].out;
                found = true;
            }
        }
        eng_storage_free(engine->host_allocator, points);
        eng_storage_free(engine->host_allocator, descs);
        return found;
    }
    /* The fitting pass moves each point toward its neighbours' middle */
    if (properties.fitting_coeff > 0.0f) {
        eng_vector_t *reserved =
            (eng_vector_t *)eng_storage_alloc(engine->host_allocator, (size_t)count * sizeof(eng_vector_t));
        for (int i = 0; reserved != NULL && i < count; i++) {
            reserved[i] = points[i].position;
        }
        for (int i = 0; reserved != NULL && i < count; i++) {
            const eng_vector_t *prev = &reserved[eng_curve_index(i - 1, count, opened)];
            const eng_vector_t *next = &reserved[eng_curve_index(i + 1, count, opened)];
            float k = properties.fitting_coeff;
            points[i].position.x += ((prev->x + next->x) * 0.5f - reserved[i].x) * k;
            points[i].position.y += ((prev->y + next->y) * 0.5f - reserved[i].y) * k;
            points[i].position.z += ((prev->z + next->z) * 0.5f - reserved[i].z) * k;
        }
        eng_storage_free(engine->host_allocator, reserved);
    }
    float length = 0.0f;
    int segments = opened ? count - 1 : count;
    for (int i = 0; i < segments; i++) {
        eng_curve_point_t *start = &points[i];
        const eng_curve_point_t *end = &points[i + 1 < count ? i + 1 : 0];
        start->length = length;
        if (start->linear) {
            eng_vector_t d = {end->position.x - start->position.x, end->position.y - start->position.y,
                              end->position.z - start->position.z};
            length += nmo_vector_magnitude(&d);
        } else {
            eng_vector_t prev = start->position;
            for (int j = 1; j <= 100; j++) {
                eng_vector_t cur;
                eng_hermite(&cur, &start->position, &end->position, &start->out, &end->in,
                            (float)j / 100.0f);
                eng_vector_t d = {cur.x - prev.x, cur.y - prev.y, cur.z - prev.z};
                length += nmo_vector_magnitude(&d);
                prev = cur;
            }
        }
        if (i != count - 1) {
            points[i + 1 < count ? i + 1 : 0].length = length;
        }
    }
    if (out_length != NULL) *out_length = length;
    if (length_point != 0) {
        bool found = false;
        for (int i = 0; i < count && !found; i++) {
            if (control_points->ids[i] == length_point) {
                *point_length = points[i].length;
                found = true;
            }
        }
        eng_storage_free(engine->host_allocator, points);
        eng_storage_free(engine->host_allocator, descs);
        return found;
    }
    if (mesh != NULL) {
        bool built = eng_curve_mesh_build(engine->host_allocator, points, count, opened,
                                          properties.step_count, length, mesh, mesh_count);
        eng_storage_free(engine->host_allocator, points);
        eng_storage_free(engine->host_allocator, descs);
        return built;
    }
    if (out == NULL) {
        eng_storage_free(engine->host_allocator, points);
        eng_storage_free(engine->host_allocator, descs);
        return true;
    }
    /* GetLocalPos */
    if (opened) {
        step = step > 1.0f ? 1.0f : step < 0.0f ? 0.0f : step;
    } else {
        if (step >= 1.0f) {
            step -= (float)(int)step;
        }
        while (step < 0.0f) {
            step += 1.0f;
        }
    }
    float target = step * length;
    int end = opened ? count - 1 : 0;
    for (int i = 0; i < count; i++) {
        if (points[i].length > target) {
            end = i;
            break;
        }
    }
    int start = end - 1;
    if (start < 0) {
        start = opened ? 0 : count - 1;
    }
    const eng_curve_point_t *p0 = &points[start], *p1 = &points[end];
    float l1 = end == 0 ? length : p1->length;
    float u = l1 - p0->length != 0.0f ? (target - p0->length) / (l1 - p0->length) : 0.0f;
    eng_vector_t position, dir = {0.0f, 0.0f, 0.0f};
    if (p0->linear) {
        position.x = p0->position.x + (p1->position.x - p0->position.x) * u;
        position.y = p0->position.y + (p1->position.y - p0->position.y) * u;
        position.z = p0->position.z + (p1->position.z - p0->position.z) * u;
        dir = (eng_vector_t){p1->position.x - p0->position.x, p1->position.y - p0->position.y,
                             p1->position.z - p0->position.z};
    } else {
        eng_hermite(&position, &p0->position, &p1->position, &p0->out, &p1->in, u);
        if (out_dir != NULL) {
            /* GetLocalPos's Dir: toward the point 0.01 further along the segment */
            eng_vector_t ahead;
            eng_hermite(&ahead, &p0->position, &p1->position, &p0->out, &p1->in, u + 0.01f);
            dir = (eng_vector_t){ahead.x - position.x, ahead.y - position.y, ahead.z - position.z};
        }
    }
    if (local) {
        *out = position;
    } else {
        eng_vector_transform(out, &eng_entity_at(engine, curve)->world, &position);
    }
    if (out_dir != NULL) {
        eng_vector_normalize(&dir);
        if (!local) {
            /* GetPos: rotated into the world and normalized again */
            eng_vector_t world_dir;
            eng_vector_rotate(&world_dir, &eng_entity_at(engine, curve)->world, &dir);
            dir = world_dir;
            eng_vector_normalize(&dir);
        }
        *out_dir = dir;
    }
    eng_storage_free(engine->host_allocator, points);
    eng_storage_free(engine->host_allocator, descs);
    return true;
}

/*
 * CKCurve::UpdateMesh: the line mesh's vertices. A segment gets the share of
 * the step count its length has of the curve's (one at least), Hermite
 * samples from its start, or only its start when it is linear; the last
 * vertex is the end (the first point of a closed curve).
 */
static bool eng_curve_mesh_build(nmo_allocator_t *scratch, const eng_curve_point_t *points,
                                 int count, bool opened, int32_t step_count, float length,
                                 eng_vector_t **out, int32_t *out_count)
{
    float inv_length = length != 0.0f ? 1.0f / length : 0.0f;
    float steps = (float)step_count;
    int segments = opened ? count - 1 : count;
    int32_t total = 0;
    for (int i = 0; i < segments; i++) {
        const eng_curve_point_t *start = &points[i];
        float l1 = i + 1 < count ? points[i + 1].length : length;
        int32_t n = (int32_t)(steps * inv_length * (l1 - start->length));
        total += start->linear ? 1 : n < 1 ? 1 : n;
    }
    eng_vector_t *vertices =
        (eng_vector_t *)eng_storage_alloc(scratch, (size_t)(total + 1) * sizeof(eng_vector_t));
    if (vertices == NULL) {
        return false;
    }
    int32_t k = 0;
    for (int i = 0; i < segments; i++) {
        const eng_curve_point_t *start = &points[i];
        const eng_curve_point_t *end = &points[i + 1 < count ? i + 1 : 0];
        float l1 = i + 1 < count ? end->length : length;
        int32_t n = (int32_t)(steps * inv_length * (l1 - start->length));
        n = n < 1 ? 1 : n;
        if (start->linear || n == 1) {
            vertices[k++] = start->position;
            continue;
        }
        float inv_n = 1.0f / (float)n;
        for (int32_t j = 0; j < n; j++) {
            eng_hermite(&vertices[k++], &start->position, &end->position, &start->out, &end->in,
                        (float)j * inv_n);
        }
    }
    vertices[k++] = points[opened ? count - 1 : 0].position;
    *out = vertices;
    *out_count = k;
    return true;
}

bool eng_curve_position(nmo_engine_t *engine, nmo_object_id_t curve, float step, eng_vector_t *out)
{
    return out != NULL && eng_curve_sample(engine,curve,step,out,NULL,0,NULL,NULL,false,NULL,NULL,0,NULL, NULL);
}

bool nmo_engine_curve_position(nmo_engine_t *engine, nmo_object_id_t curve_id,
                               float step, float out_position[3])
{
    eng_vector_t position;
    if (out_position == NULL || !eng_curve_position(engine, curve_id, step, &position)) {
        return false;
    }
    out_position[0] = position.x;
    out_position[1] = position.y;
    out_position[2] = position.z;
    return true;
}

bool eng_curve_position_dir(nmo_engine_t *engine, nmo_object_id_t curve, float step, eng_vector_t *out,
                            eng_vector_t *dir)
{
    return out != NULL && dir != NULL &&
           eng_curve_sample(engine, curve, step, out, NULL, 0, NULL, NULL, false, NULL, NULL, 0, NULL, dir);
}

bool eng_curve_local_position(nmo_engine_t *engine, nmo_object_id_t curve, float step,
                              eng_vector_t *out)
{
    return out != NULL && eng_curve_sample(engine,curve,step,out,NULL,0,NULL,NULL,true,NULL,NULL,0,NULL, NULL);
}

bool nmo_engine_curve_position_tangent(nmo_engine_t *engine, nmo_object_id_t curve,
    float step, nmo_vector_t *position, nmo_vector_t *tangent)
{
    return engine != NULL && eng_curve_position_dir(engine, curve, step, position, tangent);
}

bool eng_curve_length(nmo_engine_t *engine, nmo_object_id_t curve, float *out)
{
    return out != NULL && eng_curve_sample(engine,curve,0,NULL,out,0,NULL,NULL,false,NULL,NULL,0,NULL, NULL);
}

nmo_status_t nmo_engine_curve_length(nmo_engine_t *engine,
                                     nmo_object_id_t curve_id,
                                     float *out_length)
{
    if (engine == NULL || out_length == NULL) return NMO_ERR_INVALID_ARGUMENT;
    return eng_curve_length(engine,curve_id,out_length) ? NMO_OK : NMO_ERR_NOT_FOUND;
}

bool eng_curve_mesh_points(nmo_engine_t *engine, nmo_object_id_t curve, eng_vector_t **out,
                           int32_t *count)
{
    return out != NULL && count != NULL &&
           eng_curve_sample(engine,curve,0,NULL,NULL,0,NULL,NULL,false,out,count,0,NULL, NULL);
}

bool eng_curve_point_tangents(nmo_engine_t *engine, nmo_object_id_t point, eng_vector_t *in,
                              eng_vector_t *out)
{
    nmo_object_id_t curve = eng_curve_of_point(engine, point);
    return curve != 0 && eng_curve_sample(engine, curve, 0, NULL, NULL, point, in, out, false, NULL, NULL, 0, NULL, NULL);
}

bool eng_curve_point_length(nmo_engine_t *engine, nmo_object_id_t point, float *out)
{
    nmo_object_id_t curve = eng_curve_of_point(engine, point);
    return out != NULL && curve != 0 &&
           eng_curve_sample(engine, curve, 0, NULL, NULL, 0, NULL, NULL, false, NULL, NULL, point, out, NULL);
}

void nmo_engine_entity_transform_point(nmo_engine_t *engine, nmo_object_id_t entity,
    const nmo_vector_t *point, bool inverse, nmo_vector_t *out)
{
    if (point == NULL || out == NULL) return;
    int32_t index = engine != NULL ? eng_entity_index(engine, entity) : -1;
    if (index < 0) {
        *out = *point;
    } else if (inverse) {
        eng_entity_inverse_transform(engine, index, out, point, -1);
    } else {
        eng_entity_transform(engine, index, out, point, -1);
    }
}

float nmo_engine_entity_radius(nmo_engine_t *engine, nmo_object_id_t entity)
{
    int32_t index = engine != NULL ? eng_entity_index(engine, entity) : -1;
    return index >= 0 ? eng_entity_radius(engine, index) : 0.0f;
}

/* RCK3dEntity::SetCurrentMesh */
bool eng_entity_set_current_mesh(nmo_engine_t *engine, nmo_object_id_t entity, nmo_object_id_t mesh)
{
    nmo_3dentity_state_t *state = eng_world_layer_mut(engine->world, entity, NMO_CID_3DENTITY);
    nmo_ref_t ref;
    if (state == NULL || !nmo_world_ref_to(engine->world, entity, mesh, &ref)) {
        return false;
    }
    /* RCK3dEntity::SetCurrentMesh: another mesh takes the box set away */
    if (mesh != 0 && nmo_ref_runtime_id(&state->current_mesh) != nmo_ref_runtime_id(&ref)) {
        eng_entity_set_user_box(engine, eng_entity_index(engine, entity), NULL, NULL, false);
    }
    state->current_mesh = ref;
    return true;
}
