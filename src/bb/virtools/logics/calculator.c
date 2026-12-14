/**
 * @file calculator.c
 * @brief Ports of the Logics/Calculator building blocks.
 *
 * Each function does what the block's function in Logics.dll does (the
 * reference is the Ballanced source of the blocks, or the DLL where they
 * differ). Random numbers come from the engine's seeded generator instead of
 * rand().
 */

#include "../../block_util.h"
#include "logics.h"

#include "type/nmo_type_guids.h"

#include "core/nmo_allocator.h"
#include "core/nmo_allocator_util.h"
#include "engine/sdk/nmo_engine_manager_sdk.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

/* ---- Logics/Calculator ---- */

static int bb_op(nmo_engine_block_t *b)
{
    nmo_status_t status = nmo_engine_block_execute_operation(b);
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_OPERATION, 0, (int32_t)status);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

static int bb_identity(nmo_engine_block_t *b)
{
    int count = nmo_engine_block_input_parameter_count(b);
    if (count != nmo_engine_block_output_parameter_count(b)) {
        return NMO_ENGINE_BR_PARAMETERERROR; /* the CK function throws */
    }
    for (int i = 0; i < count; i++) {
        nmo_engine_block_copy_input_to_output(b, i, i);
    }
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

static int bb_random(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_guid_t guid = nmo_engine_block_output_parameter_type(b, 0);
    if (nmo_guid_equals(guid, CKPGUID_BOOL)) {
        bb_set_output_int(b, 0, nmo_engine_block_random(b) < 0.5 ? 0 : 1);
        return NMO_ENGINE_BR_OK;
    }
    if (!nmo_guid_equals(nmo_engine_block_input_parameter_type(b, 0), guid) ||
        !nmo_guid_equals(nmo_engine_block_input_parameter_type(b, 1), guid)) {
        return NMO_ENGINE_BR_OK;
    }
    if (nmo_guid_equals(guid, CKPGUID_INT)) {
        int32_t min = bb_input_int(b, 0, 0), max = bb_input_int(b, 1, 0);
        bb_set_output_int(b, 0, min + (int32_t)(nmo_engine_block_random(b) * (double)(max - min)));
        return NMO_ENGINE_BR_OK;
    }
    /* Float and the float tuples: every component between its min and max */
    size_t count = 0;
    if (nmo_engine_parameter_type_is_derived_from(nmo_engine_block_engine(b), guid, CKPGUID_FLOAT)) {
        count = 1;
    } else if (nmo_guid_equals(guid, CKPGUID_2DVECTOR)) {
        count = 2;
    } else if (nmo_guid_equals(guid, CKPGUID_VECTOR)) {
        count = 3;
    } else if (nmo_guid_equals(guid, CKPGUID_COLOR) || nmo_guid_equals(guid, CKPGUID_RECT)) {
        count = 4;
    }
    if (count == 0) {
        return NMO_ENGINE_BR_OK;
    }
    float min[4] = {0}, max[4] = {0}, res[4] = {0};
    nmo_engine_block_get_input_value(b, 0, min, count * sizeof(float));
    nmo_engine_block_get_input_value(b, 1, max, count * sizeof(float));
    for (size_t i = 0; i < count; i++) {
        res[i] = min[i] + (float)nmo_engine_block_random(b) * (max[i] - min[i]);
    }
    if (nmo_guid_equals(guid, CKPGUID_RECT)) { /* VxRect::Normalize */
        if (res[0] > res[2]) { float t = res[0]; res[0] = res[2]; res[2] = t; }
        if (res[1] > res[3]) { float t = res[1]; res[1] = res[3]; res[3] = t; }
    }
    nmo_engine_block_set_output_value(b, 0, res, count * sizeof(float));
    return NMO_ENGINE_BR_OK;
}

static int cb_per_second(nmo_engine_block_t *b, uint32_t message)
{
    if (message != NMO_ENGINE_MSG_EDITED) return NMO_ENGINE_BR_OK;
    const int outputs = nmo_engine_block_output_parameter_count(b);
    int inputs = nmo_engine_block_input_parameter_count(b);
    for (int i = 0; i < outputs; ++i) {
        /* The editor matches the input to the GUID read before promoting an integer output. */
        nmo_guid_t type = nmo_engine_block_output_parameter_type(b, i);
        if (nmo_guid_equals(type, CKPGUID_INT) && !nmo_engine_block_retype_parameter(
                b, NMO_ENGINE_PARAMETER_OUTPUT, (uint32_t)i, CKPGUID_FLOAT, NULL))
            return NMO_ENGINE_BR_GENERICERROR;
        if (i < inputs) {
            if (!nmo_guid_equals(type, nmo_engine_block_input_parameter_type(b, i)) &&
                !nmo_engine_block_retype_input_chain(b, (uint32_t)i, type, NULL))
                return NMO_ENGINE_BR_GENERICERROR;
        } else {
            char name[32];
            snprintf(name, sizeof(name), "pIn %d", i);
            if (!nmo_engine_block_insert_parameter(b, NMO_ENGINE_PARAMETER_INPUT, (uint32_t)i, type, name, false))
                return NMO_ENGINE_BR_GENERICERROR;
        }
    }
    while (inputs > outputs) nmo_engine_block_remove_parameter(b, NMO_ENGINE_PARAMETER_INPUT, (uint32_t)--inputs);
    return NMO_ENGINE_BR_OK;
}

/* Per Second: each output takes its input times the frame time in seconds, float by float. */
static int bb_per_second(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    float delta = nmo_engine_block_delta_time(b) * 0.001f;
    for (int i = 0; i < nmo_engine_block_output_parameter_count(b); i++) {
        size_t in_size = 0;
        const uint8_t *in = (const uint8_t *)nmo_engine_block_input_data(b, i, &in_size);
        size_t out_size = nmo_engine_block_output_parameter_size(b, i);
        size_t count = out_size / sizeof(float);
        if (in == NULL || count == 0 || in_size < count * sizeof(float)) {
            continue;
        }
        float local[16];
        nmo_allocator_t *allocator = nmo_engine_get_allocator(nmo_engine_block_engine(b));
        float *values = count <= sizeof(local) / sizeof(*local) ? local
            : nmo_alloc(allocator, count * sizeof(*values), _Alignof(float));
        if (values == NULL) return NMO_ENGINE_BR_GENERICERROR;
        for (size_t k = 0; k < count; k++) {
            memcpy(&values[k], in + k * sizeof(float), sizeof(float));
            values[k] *= delta;
        }
        nmo_engine_block_set_output_value(b, i, values, count * sizeof(float));
        if (values != local) nmo_free(allocator, values);
    }
    return NMO_ENGINE_BR_OK;
}

/* Get Delta Time: the frame time, in milliseconds (an integer before version 2). */
static int bb_get_delta_time(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    bb_set_output_float(b, 0, nmo_engine_block_delta_time(b));
    return NMO_ENGINE_BR_OK;
}

static int bb_get_delta_time_old(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    bb_set_output_int(b, 0, (int32_t)nmo_engine_block_delta_time(b));
    return NMO_ENGINE_BR_OK;
}

static int cb_get_delta_time(nmo_engine_block_t *b, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_LOAD) {
        bool current = nmo_engine_block_version(b) == 0x00020000u;
        nmo_engine_block_set_function_intrinsic(b, current ? bb_get_delta_time : bb_get_delta_time_old,
            NMO_ENGINE_BLOCK_NO_GRAPH_STATE_READ,
            current ? NMO_ENGINE_INTRINSIC_GET_DELTA_TIME_F32 : NMO_ENGINE_INTRINSIC_GET_DELTA_TIME_I32);
    }
    return NMO_ENGINE_BR_OK;
}

/* Mini Calculator: a op b, the operator a Binary Operator or the first character of a string. */
static int bb_mini_calculator(nmo_engine_block_t *b)
{
    float a = bb_input_float(b, 1, 0.0f), c = bb_input_float(b, 2, 0.0f);
    int32_t op = 1; /* CKADD */
    if (nmo_guid_equals(nmo_engine_block_input_parameter_type(b, 0), CKPGUID_STRING)) {
        size_t size = 0;
        const char *text = (const char *)nmo_engine_block_input_data(b, 0, &size);
        char sign = text != NULL && size > 0 ? text[0] : '\0';
        op = sign == '+' ? 1 : sign == '-' ? 2 : sign == '*' ? 3 : sign == '/' ? 4 : 0;
    } else {
        op = bb_input_int(b, 0, 1);
    }
    float x = 0.0f; /* CK2 leaves it unset for another operator */
    switch (op) {
    case 1: x = a + c; break;
    case 2: x = a - c; break;
    case 3: x = a * c; break;
    case 4: x = a / c; break;
    default: break;
    }
    bb_set_output_float(b, 0, x);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

static int bb_calculator(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return nmo_engine_block_evaluate_expression(b) == NMO_OK
        ? NMO_ENGINE_BR_OK : NMO_ENGINE_BR_GENERICERROR;
}

/*
 * Get Component: the components of a Color, Vector, Euler Angles or 2D
 * Vector, and a Rectangle or Box as corners, minimum and size, or center and
 * half size by its "Rectangle/Box Mode" setting.
 */
static int bb_get_component(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_guid_t type = nmo_engine_block_input_parameter_type(b, 0);
    if (!nmo_guid_is_null(nmo_engine_block_struct_member_type(b, type, 0)))
        return nmo_engine_block_unpack_struct(b, 0) == NMO_OK ? NMO_ENGINE_BR_OK : NMO_ENGINE_BR_GENERICERROR;
    float v[6] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    nmo_engine_block_get_input_value(b, 0, v, sizeof(v));
    int components = 0;
    if (nmo_guid_equals(type, CKPGUID_COLOR)) {
        components = 4;
    } else if (nmo_guid_equals(type, CKPGUID_VECTOR) || nmo_guid_equals(type, CKPGUID_EULERANGLES)) {
        components = 3;
    } else if (nmo_guid_equals(type, CKPGUID_2DVECTOR)) {
        components = 2;
    }
    for (int i = 0; i < components; i++) {
        bb_set_output_float(b, i, v[i]);
    }
    int32_t mode = 1;
    nmo_engine_block_get_local_value(b, 0, &mode, sizeof(mode));
    if (nmo_guid_equals(type, CKPGUID_RECT)) {
        /* left, top, right, bottom */
        float corner[2] = {v[0], v[1]}, other[2] = {v[2], v[3]};
        if (mode == 2) {
            other[0] = v[2] - v[0];
            other[1] = v[3] - v[1];
        } else if (mode == 3) {
            other[0] = (v[2] - v[0]) * 0.5f;
            other[1] = (v[3] - v[1]) * 0.5f;
            corner[0] = (v[0] + v[2]) * 0.5f;
            corner[1] = (v[1] + v[3]) * 0.5f;
        } else if (mode != 1) {
            corner[0] = corner[1] = other[0] = other[1] = 0.0f;
        }
        nmo_engine_block_set_output_value(b, 0, corner, sizeof(corner));
        nmo_engine_block_set_output_value(b, 1, other, sizeof(other));
    } else if (nmo_guid_equals(type, CKPGUID_BOX)) {
        /* VxBbox: Max, then Min */
        float first[3] = {v[3], v[4], v[5]}, second[3] = {v[0], v[1], v[2]};
        for (int k = 0; k < 3; k++) {
            if (mode == 2) {
                second[k] = v[k] - v[3 + k];
            } else if (mode == 3) {
                first[k] = (v[k] + v[3 + k]) * 0.5f;
                second[k] = (v[k] - v[3 + k]) * 0.5f;
            }
        }
        nmo_engine_block_set_output_value(b, 0, first, sizeof(first));
        nmo_engine_block_set_output_value(b, 1, second, sizeof(second));
    }
    return NMO_ENGINE_BR_OK;
}

/*
 * Variation: X less its value at the last In (kept in local 0), and Change
 * or No Change. Reset stores Reset Value as that value, without an output.
 */
static int bb_variation(nmo_engine_block_t *b)
{
    size_t old_size = 0;
    nmo_engine_block_local_data(b, 0, &old_size, NULL);
    if (!bb_input_active(b, 0)) {
        bb_deactivate_input(b, 1);
        if (old_size > 0) {
            nmo_allocator_t *alloc = nmo_engine_host_allocator(nmo_engine_block_engine(b));
            uint8_t *value = (uint8_t *)nmo_alloc_zeroed_array(alloc, 1u, old_size, 0u);
            if (value == NULL) {
                return NMO_ENGINE_BR_GENERICERROR;
            }
            nmo_engine_block_get_input_value(b, 1, value, old_size);
            nmo_engine_block_set_local_value(b, 0, value, old_size);
            nmo_free(alloc, value);
        }
        return NMO_ENGINE_BR_OK;
    }
    bb_deactivate_input(b, 0);
    nmo_guid_t type = nmo_engine_block_output_parameter_type(b, 0);
    int floats = 0;
    bool old_on_change = true; /* the float case gives OldX on a change, the vectors on none */
    if (nmo_guid_equals(type, CKPGUID_FLOAT) || nmo_guid_equals(type, CKPGUID_PERCENTAGE) ||
        nmo_guid_equals(type, CKPGUID_ANGLE)) {
        floats = 1;
    } else if (nmo_guid_equals(type, CKPGUID_VECTOR)) {
        floats = 3;
        old_on_change = false;
    } else if (nmo_guid_equals(type, CKPGUID_2DVECTOR)) {
        floats = 2;
        old_on_change = false;
    } else if (nmo_guid_equals(type, CKPGUID_COLOR)) {
        floats = 4;
        old_on_change = false;
    }
    if (floats > 0) {
        float x[4] = {0}, previous[4] = {0};
        nmo_engine_block_get_input_value(b, 0, x, (size_t)floats * sizeof(float));
        nmo_engine_block_get_local_value(b, 0, previous, (size_t)floats * sizeof(float));
        nmo_engine_block_set_local_value(b, 0, x, (size_t)floats * sizeof(float));
        bool changed = false;
        for (int i = 0; i < floats; i++) {
            x[i] -= previous[i];
            changed = changed || x[i] != 0.0f;
        }
        nmo_engine_block_set_output_value(b, 0, x, (size_t)floats * sizeof(float));
        if (changed == old_on_change) {
            nmo_engine_block_set_output_value(b, 1, previous, (size_t)floats * sizeof(float));
        }
        bb_activate_output(b, changed ? 0 : 1);
        return NMO_ENGINE_BR_OK;
    }
    if (nmo_guid_equals(type, CKPGUID_INT)) {
        int32_t x = bb_input_int(b, 0, 0), previous = 0;
        nmo_engine_block_get_local_value(b, 0, &previous, sizeof(previous));
        nmo_engine_block_set_local_value(b, 0, &x, sizeof(x));
        x -= previous;
        bb_set_output_int(b, 0, x);
        if (x != 0) {
            bb_set_output_int(b, 1, previous);
        }
        bb_activate_output(b, x != 0 ? 0 : 1);
        return NMO_ENGINE_BR_OK;
    }
    /* Any other type: a change of its bytes, the old value into OldX */
    size_t size = 0;
    const uint8_t *now = (const uint8_t *)nmo_engine_block_input_data(b, 0, &size);
    const void *old = nmo_engine_block_local_data(b, 0, &old_size, NULL);
    if (now == NULL || !nmo_engine_block_has_parameter(b, NMO_ENGINE_PARAMETER_LOCAL, 0)) {
        return NMO_ENGINE_BR_OK;
    }
    size_t compared = size < old_size ? size : old_size;
    if (compared > 0 && old != NULL && memcmp(now, old, compared) != 0) {
        size_t out_size = nmo_engine_block_output_parameter_size(b, 1);
        size_t copied = out_size < old_size ? out_size : old_size;
        if (copied > 0) {
            nmo_engine_block_set_output_value(b, 1, old, copied);
        }
        bb_activate_output(b, 0);
    } else {
        bb_activate_output(b, 1);
    }
    nmo_engine_block_set_local_value(b, 0, now, size);
    return NMO_ENGINE_BR_OK;
}

/* Bezier Transform: X through the curve, between the boundaries (a Rectangle, or 4 floats). */
static int bb_bezier_transform(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    float x = bb_input_float(b, 0, 0.0f);
    size_t curve_size = 0;
    const void *curve = nmo_engine_block_input_data(b, 1, &curve_size);
    if (curve == NULL) {
        return NMO_ENGINE_BR_OK;
    }
    float rect[4] = {1.0f, 0.0f, 0.0f, 1.0f}; /* left, top, right, bottom */
    int32_t four_floats = 0;
    nmo_engine_block_get_local_value(b, 0, &four_floats, sizeof(four_floats));
    if (four_floats) {
        rect[0] = bb_input_float(b, 2, rect[0]);
        rect[2] = bb_input_float(b, 3, rect[2]);
        rect[3] = bb_input_float(b, 4, rect[3]);
        rect[1] = bb_input_float(b, 5, rect[1]);
    } else {
        nmo_engine_block_get_input_value(b, 2, rect, sizeof(rect));
    }
    float y = rect[3] + (rect[1] - rect[3]) *
                           nmo_engine_curve_y(curve, curve_size, (x - rect[0]) / (rect[2] - rect[0]));
    bb_set_output_float(b, 0, y);
    return NMO_ENGINE_BR_OK;
}

/* Threshold: X against MIN and MAX; the output is X clamped. */
static int bb_threshold(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    float x = bb_input_float(b, 0, 0.0f);
    float min = bb_input_float(b, 1, 0.0f);
    float clamped = x;
    if (x < min) {
        clamped = min;
        bb_activate_output(b, 0);
    } else {
        /* MAX is read only now, as the original reads it (an input may run an operation) */
        float max = bb_input_float(b, 2, 0.0f);
        if (x > max) {
            clamped = max;
            bb_activate_output(b, 1);
        } else {
            bb_activate_output(b, 2);
        }
    }
    bb_set_output_float(b, 0, clamped);
    return NMO_ENGINE_BR_OK;
}

/* ---- Logics/Calculator ---- */

/* Set Component builds a value from the connected inputs in member order. */
static int bb_set_component(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_guid_t out = nmo_engine_block_output_parameter_type(b, 0);
    if (nmo_guid_is_null(out)) {
        return NMO_ENGINE_BR_OK;
    }
    float v[6] = {0};
    if (nmo_guid_equals(out, CKPGUID_COLOR)) {
        for (int i = 0; i < 4; i++) {
            v[i] = bb_input_float(b, i, 0.0f);
        }
        nmo_engine_block_set_output_value(b, 0, v, 4 * sizeof(float));
    } else if (nmo_guid_equals(out, CKPGUID_VECTOR) || nmo_guid_equals(out, CKPGUID_EULERANGLES) ||
               nmo_guid_equals(out, CKPGUID_2DVECTOR)) {
        int count = nmo_guid_equals(out, CKPGUID_2DVECTOR) ? 2 : 3;
        for (int i = 0; i < count; i++) {
            v[i] = bb_input_float(b, i, 0.0f);
        }
        nmo_engine_block_set_output_value(b, 0, v, (size_t)count * sizeof(float));
    } else if (nmo_guid_equals(out, CKPGUID_RECT) || nmo_guid_equals(out, CKPGUID_BOX)) {
        /* Two points as corners (1), position and size (2), or center and half size (3) */
        size_t n = nmo_guid_equals(out, CKPGUID_RECT) ? 2 : 3;
        float p1[3] = {0}, p2[3] = {0};
        nmo_engine_block_get_input_value(b, 0, p1, n * sizeof(float));
        nmo_engine_block_get_input_value(b, 1, p2, n * sizeof(float));
        int32_t mode = 1;
        nmo_engine_block_get_local_value(b, 0, &mode, sizeof(mode));
        float lo[3], hi[3];
        for (size_t i = 0; i < n; i++) {
            lo[i] = mode == 3 ? p1[i] - p2[i] : p1[i];
            hi[i] = mode == 2 ? p1[i] + p2[i] : mode == 3 ? p1[i] + p2[i] : p2[i];
        }
        if (mode < 1 || mode > 3) {
            return NMO_ENGINE_BR_OK; /* the CK switch leaves the value as it was */
        }
        /* VxRect is left, top, right, bottom; VxBbox stores Max before Min. */
        memcpy(v, n == 2 ? lo : hi, n * sizeof(float));
        memcpy(v + n, n == 2 ? hi : lo, n * sizeof(float));
        nmo_engine_block_set_output_value(b, 0, v, 2 * n * sizeof(float));
    } else if (!nmo_guid_is_null(nmo_engine_block_struct_member_type(b, out, 0))) {
        if (nmo_engine_block_pack_struct(b, 0) != NMO_OK) return NMO_ENGINE_BR_GENERICERROR;
    }
    return NMO_ENGINE_BR_OK;
}

/*
 * Modify Component: Vin with the components the settings flags (local 0)
 * name read from the inputs after it, in order. The high bits of the flags
 * are the type (2D vector, box, color, Euler angles, quaternion, rectangle,
 * vector); the components are bits 1, 4, 16 and 64.
 */
typedef struct component_part {
    uint32_t flag;
    int offset, count; /* floats into the value */
    const char *name;
} component_part_t;

typedef struct component_kind {
    uint32_t type;
    int floats;
    nmo_guid_t value_type, part_type, settings_type;
    component_part_t parts[4];
} component_kind_t;

static const component_kind_t component_kinds[] = {
    {0x10000000u, 2, CKPGUID_2DVECTOR_INIT, CKPGUID_FLOAT_INIT, NMO_GUID_INIT(0x741f6152, 0x574d1dc0),
     {{1, 0, 1, "X"}, {4, 1, 1, "Y"}}},
    {0x20000000u, 6, CKPGUID_BOX_INIT, CKPGUID_VECTOR_INIT, NMO_GUID_INIT(0x741f6152, 0x574d1dc1),
     {{1, 3, 3, "Min"}, {4, 0, 3, "Max"}}}, /* VxBbox: Max first */
    {0x30000000u, 4, CKPGUID_COLOR_INIT, CKPGUID_FLOAT_INIT, NMO_GUID_INIT(0x741f6152, 0x574d1dc2),
     {{1, 0, 1, "R"}, {4, 1, 1, "G"}, {16, 2, 1, "B"}, {64, 3, 1, "Alpha"}}},
    {0x40000000u, 3, CKPGUID_EULERANGLES_INIT, CKPGUID_ANGLE_INIT, NMO_GUID_INIT(0x741f6152, 0x574d1dc3),
     {{1, 0, 1, "Angle 1"}, {4, 1, 1, "Angle 2"}, {16, 2, 1, "Angle 3"}}},
    {0x50000000u, 4, CKPGUID_QUATERNION_INIT, CKPGUID_FLOAT_INIT, NMO_GUID_INIT(0x741f6152, 0x574d1dc4),
     {{1, 0, 1, "X"}, {4, 1, 1, "Y"}, {16, 2, 1, "Z"}, {64, 3, 1, "W"}}},
    {0x60000000u, 4, CKPGUID_RECT_INIT, CKPGUID_2DVECTOR_INIT, NMO_GUID_INIT(0x741f6152, 0x574d1dc5),
     {{1, 0, 2, "TopLeft"}, {4, 2, 2, "BottomRight"}}},
    {0x70000000u, 3, CKPGUID_VECTOR_INIT, CKPGUID_FLOAT_INIT, NMO_GUID_INIT(0x741f6152, 0x574d1dc6),
     {{1, 0, 1, "X"}, {4, 1, 1, "Y"}, {16, 2, 1, "Z"}}},
};

static int component_callback(nmo_engine_block_t *b, uint32_t message, bool assemble)
{
    if (message == NMO_ENGINE_MSG_LOAD) {
        if (nmo_engine_block_version(b) <= 0x10000u) {
            if (!nmo_engine_block_local_parameter_count(b) &&
                !nmo_engine_block_insert_parameter(b, NMO_ENGINE_PARAMETER_LOCAL, 0,
                    NMO_GUID(0x5a6a3bd9, 0x07e2797d), "Rectangle/Box Mode", true))
                return NMO_ENGINE_BR_GENERICERROR;
            if (bb_set_local_int(b, 0, 1) != NMO_OK) return NMO_ENGINE_BR_GENERICERROR;
        }
        if (assemble) {
            while (nmo_engine_block_local_parameter_count(b) > 1)
                nmo_engine_block_remove_parameter(b, NMO_ENGINE_PARAMETER_LOCAL, 1);
        }
    }
    if (message != NMO_ENGINE_MSG_EDITED) return NMO_ENGINE_BR_OK;
    nmo_guid_t type = assemble ? nmo_engine_block_output_parameter_type(b, 0)
                               : nmo_engine_block_input_parameter_type(b, 0);
    /* Quaternion belongs to Modify Component only. */
    if (assemble && nmo_guid_equals(type, CKPGUID_QUATERNION)) return NMO_ENGINE_BR_OK;
    const component_kind_t *kind = NULL;
    for (size_t i = 0; i < sizeof(component_kinds) / sizeof(component_kinds[0]); ++i) {
        if (!nmo_guid_equals(type, CKPGUID_QUATERNION) &&
            nmo_guid_equals(component_kinds[i].value_type, type)) kind = &component_kinds[i];
    }
    const nmo_engine_block_parameter_role_t role = assemble ? NMO_ENGINE_PARAMETER_INPUT
                                                          : NMO_ENGINE_PARAMETER_OUTPUT;
    uint32_t old = (uint32_t)(assemble ? nmo_engine_block_input_parameter_count(b)
                                       : nmo_engine_block_output_parameter_count(b));
    uint32_t count = 0;
    for (;; ++count) {
        nmo_guid_t member;
        if (kind) {
            if (count >= 4 || !kind->parts[count].name) break;
            member = kind->part_type;
        } else {
            member = nmo_engine_block_struct_member_type(b, type, count);
            if (nmo_guid_is_null(member)) break;
        }
        if (count < old) {
            bool ok = assemble ? nmo_engine_block_retype_input_chain(b, count, member, NULL)
                               : nmo_engine_block_retype_parameter(b, role, count, member, NULL);
            if (!ok) return NMO_ENGINE_BR_GENERICERROR;
        } else {
            char name[32];
            snprintf(name, sizeof(name), "Component %u", count + 1u);
            if (!nmo_engine_block_insert_parameter(b, role, count, member, name, false))
                return NMO_ENGINE_BR_GENERICERROR;
        }
    }
    if (assemble && count == 0) return NMO_ENGINE_BR_OK;
    while (old > count) nmo_engine_block_remove_parameter(b, role, --old);
    return NMO_ENGINE_BR_OK;
}

static int cb_set_component(nmo_engine_block_t *b, uint32_t message)
{
    return component_callback(b, message, true);
}

static int cb_get_component(nmo_engine_block_t *b, uint32_t message)
{
    return component_callback(b, message, false);
}

static const component_kind_t *component_from_flags(uint32_t flags)
{
    uint32_t kind = (flags >> 28);
    if (kind == 0) kind = 7; /* CK uses Vector when the type bits are unset. */
    return kind <= sizeof(component_kinds) / sizeof(component_kinds[0]) ? &component_kinds[kind - 1] : NULL;
}

static uint32_t component_pin_by_name(nmo_engine_block_t *b, const char *name)
{
    uint32_t count = (uint32_t)nmo_engine_block_input_parameter_count(b);
    for (uint32_t i = 0; i < count; i++) {
        const char *current = nmo_engine_block_parameter_name(b, NMO_ENGINE_PARAMETER_INPUT, i);
        if (current != NULL && strcmp(current, name) == 0) return i;
    }
    return UINT32_MAX;
}

static int update_component_ports(nmo_engine_block_t *b, const component_kind_t *kind, uint32_t flags)
{
    uint32_t pos = 1;
    for (size_t i = 0; i < sizeof(kind->parts) / sizeof(kind->parts[0]) && kind->parts[i].name != NULL; i++) {
        const component_part_t *part = &kind->parts[i];
        uint32_t existing = component_pin_by_name(b, part->name);
        if ((flags & part->flag) == 0) {
            if (existing != UINT32_MAX) nmo_engine_block_remove_parameter(b, NMO_ENGINE_PARAMETER_INPUT, existing);
            continue;
        }
        if (existing == UINT32_MAX) {
            if (!nmo_engine_block_insert_parameter(b, NMO_ENGINE_PARAMETER_INPUT, pos, kind->part_type, part->name, false)) {
                return NMO_ENGINE_BR_GENERICERROR;
            }
        } else if (existing == pos &&
                   !nmo_engine_block_retype_parameter(b, NMO_ENGINE_PARAMETER_INPUT, pos, kind->part_type, NULL)) {
            return NMO_ENGINE_BR_GENERICERROR;
        }
        pos++;
    }
    while ((uint32_t)nmo_engine_block_input_parameter_count(b) > pos) nmo_engine_block_remove_parameter(b, NMO_ENGINE_PARAMETER_INPUT, pos);
    while (nmo_engine_block_output_parameter_count(b) > 1) nmo_engine_block_remove_parameter(b, NMO_ENGINE_PARAMETER_OUTPUT, 1);
    return NMO_ENGINE_BR_OK;
}

static int cb_modify_component(nmo_engine_block_t *b, uint32_t message)
{
    if (message != NMO_ENGINE_MSG_CREATE && message != NMO_ENGINE_MSG_EDITED &&
        message != NMO_ENGINE_MSG_SETTINGSEDITED) return NMO_ENGINE_BR_OK;
    uint32_t flags = (uint32_t)bb_local_int(b, 0, 0);
    const component_kind_t *kind = component_from_flags(flags);
    if (kind == NULL) return NMO_ENGINE_BR_PARAMETERERROR;
    if (message == NMO_ENGINE_MSG_SETTINGSEDITED) return update_component_ports(b, kind, flags);
    if ((flags & 0xf0000000u) == 0) {
        flags |= kind->type;
        if (nmo_engine_block_set_local_value(b, 0, &flags, sizeof(flags)) != NMO_OK) {
            return NMO_ENGINE_BR_GENERICERROR;
        }
    }
    if (message == NMO_ENGINE_MSG_CREATE) return NMO_ENGINE_BR_OK;

    nmo_guid_t vin = nmo_engine_block_input_parameter_type(b, 0);
    const component_kind_t *next = NULL;
    for (size_t i = 0; i < sizeof(component_kinds) / sizeof(component_kinds[0]); i++) {
        if (nmo_guid_equals(component_kinds[i].value_type, vin)) {
            next = &component_kinds[i];
            break;
        }
    }
    if (next == NULL) {
        next = component_from_flags(0);
        if (!nmo_engine_block_retype_parameter(b, NMO_ENGINE_PARAMETER_INPUT, 0, next->value_type, NULL)) {
            return NMO_ENGINE_BR_PARAMETERERROR;
        }
    }
    if (kind == next) return update_component_ports(b, next, flags);

    while (nmo_engine_block_input_parameter_count(b) > 1) nmo_engine_block_remove_parameter(b, NMO_ENGINE_PARAMETER_INPUT, 1);
    while (nmo_engine_block_output_parameter_count(b) > 1) nmo_engine_block_remove_parameter(b, NMO_ENGINE_PARAMETER_OUTPUT, 1);
    if (!nmo_engine_block_retype_parameter(b, NMO_ENGINE_PARAMETER_OUTPUT, 0, next->value_type, NULL) ||
        !nmo_engine_block_retype_parameter(b, NMO_ENGINE_PARAMETER_LOCAL, 0, next->settings_type, NULL) ||
        nmo_engine_block_set_local_value(b, 0, &next->type, sizeof(next->type)) != NMO_OK) {
        return NMO_ENGINE_BR_GENERICERROR;
    }
    return NMO_ENGINE_BR_OK;
}

static int bb_modify_component(nmo_engine_block_t *b)
{
    uint32_t flags = (uint32_t)bb_local_int(b, 0, 0);
    const component_kind_t *kind = component_from_flags(flags);
    if (kind != NULL) {
        float value[6] = {0};
        nmo_engine_block_get_input_value(b, 0, value, (size_t)kind->floats * sizeof(float));
        int input = 1;
        for (int i = 0; i < 4 && kind->parts[i].flag != 0; i++) {
            if (flags & kind->parts[i].flag) {
                nmo_engine_block_get_input_value(b, input++, &value[kind->parts[i].offset],
                                                 (size_t)kind->parts[i].count * sizeof(float));
            }
        }
        nmo_engine_block_set_output_value(b, 0, value, (size_t)kind->floats * sizeof(float));
    }
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

static const nmo_engine_block_desc_t logics_calculator_blocks[] = {
    {NMO_GUID_INIT(0x2d5d6d01, 0x6a353eb0), "Op", bb_op, NULL, NULL},
    {NMO_GUID_INIT(0x15151652, 0xaeefffd5), "Identity", bb_identity, NULL, NULL},
    {NMO_GUID_INIT(0x0c622386, 0x1c3054f7), "Random", bb_random, NULL, NULL},
    {NMO_GUID_INIT(0x448e54ce, 0x75a655c5), "Per Second", bb_per_second, cb_per_second, NULL},
    {NMO_GUID_INIT(0x47dc3232, 0x64bf203a), "Get Delta Time", bb_get_delta_time, cb_get_delta_time,
     NULL},
    {NMO_GUID_INIT(0x55bc3115, 0x1dfe1e40), "Mini Calculator", bb_mini_calculator, NULL, NULL},
    {NMO_GUID_INIT(0x4bc209b8, 0x5b3679b0), "Calculator", bb_calculator, NULL, NULL},
    {NMO_GUID_INIT(0x2689057b, 0x1a1a446a), "Get Component", bb_get_component, cb_get_component, NULL},
    {NMO_GUID_INIT(0x3e7335d9, 0x29687f36), "Variation", bb_variation, NULL, NULL},
    {NMO_GUID_INIT(0x6d433e1b, 0x191954b4), "Bezier Transform", bb_bezier_transform, NULL, NULL},
    {NMO_GUID_INIT(0x655e6af4, 0x08c0596f), "Threshold", bb_threshold, NULL, NULL},
    {NMO_GUID_INIT(0x6e800755, 0x57b64acb), "Set Component", bb_set_component, cb_set_component, NULL},
    {NMO_GUID_INIT(0xe5b234f3, 0x35fbacf7), "Modify Component", bb_modify_component, cb_modify_component, NULL},
};

nmo_status_t bb_virtools_register_logics_calculator(nmo_engine_t *engine)
{
    static const bb_intrinsic_t known[] = {
        {bb_calculator, NMO_ENGINE_INTRINSIC_CALCULATOR, 0},
        {bb_op, NMO_ENGINE_INTRINSIC_OP, NMO_ENGINE_BLOCK_NO_GRAPH_STATE_READ},
        {bb_identity, NMO_ENGINE_INTRINSIC_IDENTITY, NMO_ENGINE_BLOCK_NO_GRAPH_STATE_READ},
        {bb_per_second, NMO_ENGINE_INTRINSIC_PER_SECOND, NMO_ENGINE_BLOCK_NO_GRAPH_STATE_READ},
        {bb_get_delta_time, NMO_ENGINE_INTRINSIC_GET_DELTA_TIME_F32, NMO_ENGINE_BLOCK_NO_GRAPH_STATE_READ},
    };
    return bb_register_intrinsics(engine, logics_calculator_blocks, sizeof(logics_calculator_blocks) / sizeof(logics_calculator_blocks[0]),
                                  known, sizeof(known) / sizeof(known[0]));
}
