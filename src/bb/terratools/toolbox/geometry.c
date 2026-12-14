/** @file geometry.c TT Toolbox geometry blocks. */

#include "blocks.h"
#include "engine/sdk/nmo_engine_entity_queries.h"

#include <math.h>

/* TT Scaleable Proximity's outputs (the Use Outputs setting) and axes (Check Axis) */
enum {
    PROXIMITY_IN = 1,
    PROXIMITY_OUT = 2,
    PROXIMITY_ENTER = 4,
    PROXIMITY_EXIT = 8,
    PROXIMITY_WAS_OUT = 0,
    PROXIMITY_WAS_IN = 1,
};

static int proximity_defer(nmo_engine_block_t *b, int32_t remaining)
{
    --remaining;
    nmo_engine_block_set_local_value(b, 1, &remaining, sizeof(remaining));
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/*
 * TT Scaleable Proximity: whether two entities are within Distance (on the
 * checked axes, squared or not), checked again after a number of frames
 * that grows with the distance between the two exactness distances; In,
 * Out, Enter and Exit Range among the outputs the setting keeps.
 */
int tt_toolbox_scaleable_proximity(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (nmo_engine_block_is_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    /* On can write a local before the countdown. Sample the settings first
       on that path, even if two local ports refer to the same parameter. */
    bool start = nmo_engine_block_is_input_active(b, 0);
    int32_t last_check = start ? 0 : bb_local_int(b, 1, 1);
    if (last_check > 1) return proximity_defer(b, last_check);
    int32_t outputs = bb_local_int(b, 2, 15);
    int32_t axes = bb_local_int(b, 3, 0);
    bool squared = bb_local_int(b, 4, 1) != 0;
    if (start) {
        bb_deactivate_input(b, 0);
        int32_t was = PROXIMITY_OUT;
        nmo_engine_block_set_local_value(b, 0, &was, sizeof(was));
        last_check = bb_local_int(b, 1, 1);
        if (last_check > 1) return proximity_defer(b, last_check);
    }
    float distance = bb_input_float(b, 0, 0.0f);
    bool barycenter = bb_input_int(b, 3, 0) != 0;
    nmo_object_id_t a = toolbox_input_entity(b, 1), c = toolbox_input_entity(b, 2);
    if (a == 0 || c == 0) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    nmo_vector_t pa = nmo_engine_entity_proximity_point(engine, a, barycenter);
    nmo_vector_t pb = nmo_engine_entity_proximity_point(engine, c, barycenter);
    nmo_vector_t a_to_b = {0.0f, 0.0f, 0.0f};
    float current = 0.0f;
    if (axes & 4) {
        a_to_b.z = pb.z - pa.z;
        current += a_to_b.z * a_to_b.z;
    }
    if (axes & 2) {
        a_to_b.y = pb.y - pa.y;
        current += a_to_b.y * a_to_b.y;
    }
    if (axes & 1) {
        a_to_b.x = pb.x - pa.x;
        current += a_to_b.x * a_to_b.x;
    }
    float min_exact = bb_input_float(b, 4, 0.0f), max_exact = bb_input_float(b, 5, 10.0f);
    int32_t min_delay = bb_input_int(b, 6, 1), max_delay = bb_input_int(b, 7, 10);
    if (squared) {
        distance *= distance;
        min_exact *= min_exact;
        max_exact *= max_exact;
    } else {
        current = powf(current, 0.5f);
    }
    nmo_engine_block_set_output_value(b, 0, &current, sizeof(current));
    if (nmo_engine_block_output_parameter_count(b) > 1) {
        nmo_engine_block_set_output_value(b, 1, &a_to_b, sizeof(a_to_b));
    }
    if (current < max_exact) {
        last_check = current > min_exact
                         ? min_delay + (int32_t)((current - min_exact) /
                                                 (double)(max_exact - min_exact) *
                                                 (max_delay - min_delay))
                         : min_delay;
    } else {
        last_check = max_delay;
    }
    if (last_check < 1) {
        last_check = 1;
    }
    nmo_engine_block_set_local_value(b, 1, &last_check, sizeof(last_check));
    int32_t was = bb_local_int(b, 0, PROXIMITY_WAS_OUT);
    int32_t activation;
    if (current < distance) {
        activation = was == PROXIMITY_WAS_OUT || was == 2 ? PROXIMITY_ENTER : PROXIMITY_IN;
        was = PROXIMITY_WAS_IN;
    } else {
        activation = was == PROXIMITY_WAS_IN || was == 2 ? PROXIMITY_EXIT : PROXIMITY_OUT;
        was = PROXIMITY_WAS_OUT;
    }
    nmo_engine_block_set_local_value(b, 0, &was, sizeof(was));
    int pos = 0;
    for (int i = 0; i < 4; i++) {
        if (outputs & (1 << i)) {
            if (activation & (1 << i)) {
                bb_activate_output(b, pos);
            }
            pos++;
        }
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/* A box parameter's value as a VxBbox holds it: Max, then Min */
static void set_out_box(nmo_engine_block_t *b, int pos, nmo_vector_t min, nmo_vector_t max)
{
    const float box[6] = {max.x, max.y, max.z, min.x, min.y, min.z};
    nmo_engine_block_set_output_value(b, pos, box, sizeof(box));
}

/* TT_ConvertBox: the box of the two corners (its input left active, as in the DLL) */
int tt_toolbox_convert_box(nmo_engine_block_t *b)
{
    nmo_vector_t min = toolbox_input_vector(b, 0, 0.0f, 0.0f, 0.0f), max = toolbox_input_vector(b, 1, 0.0f, 0.0f, 0.0f);
    set_out_box(b, 0, min, max);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* Vx2DVector::Normalize: by the inverse of its length, when it has one */
static void normalize_2d(float v[2])
{
    double length = sqrt((double)v[1] * v[1] + (double)v[0] * v[0]);
    if (length != 0.0) {
        double inv = 1.0 / length;
        v[0] = (float)(inv * v[0]);
        v[1] = (float)(inv * v[1]);
    }
}

/* TT_GetFullAngle: the angle from A to B all the way round (0 to 2 pi), in radians and degrees */
int tt_toolbox_get_full_angle(nmo_engine_block_t *b)
{
    float a[2] = {0.0f, 0.0f}, c[2] = {0.0f, 0.0f};
    nmo_engine_block_get_input_value(b, 0, a, sizeof(a));
    nmo_engine_block_get_input_value(b, 1, c, sizeof(c));
    normalize_2d(a);
    normalize_2d(c);
    float dot = c[1] * a[1] + c[0] * a[0];
    float cross = a[0] * c[1] + -a[1] * c[0];
    if (dot > 1.0f) {
        dot = 1.0f;
    }
    float rad = cross <= 0.0f ? (float)acos(dot) : (float)(3.1415927f - acos(dot) + 3.1415927f);
    bb_set_output_float(b, 0, rad);
    bb_set_output_float(b, 1, rad * 57.295776f);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* TT GetGroupBoundingBox: the box around the 3D entities of the group (from +-10000) */
int tt_toolbox_get_group_bounding_box(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
    }
    nmo_object_id_t group = nmo_engine_block_get_input_object(b, 0);
    if (group == 0) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    nmo_box_t box;
    nmo_engine_group_bounds(engine, group, &box);
    set_out_box(b, 0, box.min, box.max);
    return NMO_ENGINE_BR_OK;
}

/* TT_ShowVector: the curve's first two control points at the two positions, each frame */
int tt_toolbox_show_vector(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
    }
    nmo_vector_t ends[2] = {toolbox_input_vector(b, 0, 0.0f, 0.0f, 0.0f), toolbox_input_vector(b, 1, 0.0f, 0.0f, 0.0f)};
    nmo_engine_curve_set_endpoints(engine, nmo_engine_block_get_input_object(b, 2), ends);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/* TT GetCurvePoint: the target curve's control point Number (renamed "Curvepoints", as in the DLL) */
int tt_toolbox_get_curve_point(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t curve = nmo_engine_block_target(b);
    if (!nmo_engine_curve_has_points(engine, curve)) return NMO_ENGINE_BR_OWNERERROR;
    int32_t number = bb_input_int(b, 0, 0);
    nmo_object_id_t point = nmo_engine_curve_named_point(engine, curve, number, "Curvepoints");
    if (point != 0) {
        nmo_engine_block_set_output_value(b, 0, &point, sizeof(point));
    }
    return NMO_ENGINE_BR_OK;
}

/*
 * The DLL's projection of a point on a segment in the XZ plane: along the
 * segment's normal, false outside the segment; the height is the segment's
 * at that X (at that Z when the segment does not move in X).
 */

static float distance_squared(const nmo_vector_t *a, const nmo_vector_t *c)
{
    float dx = a->x - c->x, dy = a->y - c->y, dz = a->z - c->z;
    return dz * dz + dy * dy + dx * dx;
}

int tt_toolbox_get_nearest_curve_position(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    bb_deactivate_input(b, 0);
    nmo_object_id_t curve = nmo_engine_block_get_input_object(b, 0);
    if (!nmo_engine_curve_has_points(engine, curve)) return NMO_ENGINE_BR_OK;
    nmo_vector_t pos = toolbox_input_vector(b, 1, 0.0f, 0.0f, 0.0f);
    float height = bb_local_float(b, 0, 2.5f);
    nmo_vector_t near;
    float step;
    nmo_status_t status = nmo_engine_curve_nearest_polyline(engine, curve, pos, height, &near, &step);
    if (status == NMO_ERR_INVALID_ARGUMENT) return NMO_ENGINE_BR_PARAMETERERROR;
    if (status != NMO_OK) return NMO_ENGINE_BR_OK;
    nmo_engine_block_set_output_value(b, 0, &near, sizeof(near));
    bb_set_output_float(b, 1, step);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/*
 * TT Bounding Sphere Intersection: each entity's sphere is its local box's
 * corners in the world, centred at their sum times Threshold, with the
 * squared diagonal times Threshold as its "squared radius"; True when the
 * squared distance of the centres is at most the sum of those, as in the
 * DLL.
 */
int tt_toolbox_bounding_sphere_intersection(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    bb_deactivate_input(b, 0);
    nmo_object_id_t entities[2] = {toolbox_input_entity(b, 0), toolbox_input_entity(b, 1)};
    if (entities[0] == 0 || entities[1] == 0) return NMO_ENGINE_BR_PARAMETERERROR;
    float threshold = bb_input_float(b, 4, 0.5f);
    nmo_vector_t centres[2];
    float radii[2];
    for (int e = 0; e < 2; e++) {
        bool hierarchy = bb_input_int(b, 2 + e, 0) != 0;
        nmo_engine_entity_threshold_sphere(engine, entities[e], hierarchy, threshold, &centres[e], &radii[e]);
    }
    float d = distance_squared(&centres[1], &centres[0]);
    bb_activate_output(b, d <= radii[1] + radii[0] ? 0 : 1);
    return NMO_ENGINE_BR_OK;
}

/*
 * TT CheckCurveCollision: TRUE when a segment between consecutive control
 * points of a curve in the group crosses the target's local box (with its
 * hierarchy's on HierachieBB). With the MinDistance setting, MinDistance is
 * the least of |T-p| + |T-q| - |q-p| over the segments looked at before
 * one crossed (1e12 for none).
 */
int tt_toolbox_check_curve_collision(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t target = toolbox_target_entity(b);
    nmo_object_id_t group = nmo_engine_block_get_input_object(b, 0);
    if (target == 0) {
        return NMO_ENGINE_BR_OWNERERROR; /* the DLL throws */
    }
    if (group == 0) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    bool hierarchy = bb_input_int(b, 1, 0) != 0;
    bool want_min = bb_local_int(b, 0, 1) != 0;
    float min_distance = 1.0e12f;
    bool hit = nmo_engine_curve_group_intersects(engine, target, group, hierarchy, want_min ? &min_distance : NULL);
    if (hit) {
        bb_activate_output(b, 0);
    } else {
        bb_activate_output(b, 1);
    }
    if (want_min) {
        bb_set_output_float(b, 0, min_distance);
    }
    bb_deactivate_input(b, 0);
    return NMO_ENGINE_BR_OK;
}
