#include "builtin_type_values_internal.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static nmo_status_t parse_i64(const char *string, int64_t *out_value)
{
    if (!string || !out_value) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid integer parse args");
    }

    int64_t parsed = 0;
    nmo_status_t st = nmo_parse_i64_range_base(
        string, 0, INT64_MIN, INT64_MAX, &parsed);
    if (st != NMO_OK) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR, "Invalid integer format");
    }

    *out_value = parsed;
    NMO_RETURN_OK();
}

static nmo_status_t parse_u64(const char *string, uint64_t *out_value)
{
    if (!string || !out_value) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid unsigned parse args");
    }

    uint64_t parsed = 0;
    nmo_status_t st = nmo_parse_u64_range_base(
        string, 0, 0, UINT64_MAX, &parsed);
    if (st != NMO_OK) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR, "Invalid unsigned integer format");
    }

    *out_value = parsed;
    NMO_RETURN_OK();
}

static nmo_status_t parse_i64_checked(
    const char *string,
    int64_t min_value,
    int64_t max_value,
    const char *range_message,
    int64_t *out_value)
{
    int64_t parsed = 0;
    nmo_status_t st = parse_i64(string, &parsed);
    if (st != NMO_OK) {
        return st;
    }
    if (parsed < min_value || parsed > max_value) {
        NMO_RETURN_ERROR(NMO_ERR_OUT_OF_BOUNDS, NMO_SEVERITY_ERROR, "%s", range_message);
    }

    *out_value = parsed;
    NMO_RETURN_OK();
}

static nmo_status_t parse_u64_checked(
    const char *string,
    uint64_t max_value,
    const char *range_message,
    uint64_t *out_value)
{
    uint64_t parsed = 0;
    nmo_status_t st = parse_u64(string, &parsed);
    if (st != NMO_OK) {
        return st;
    }
    if (parsed > max_value) {
        NMO_RETURN_ERROR(NMO_ERR_OUT_OF_BOUNDS, NMO_SEVERITY_ERROR, "%s", range_message);
    }

    *out_value = parsed;
    NMO_RETURN_OK();
}

static nmo_status_t parse_f64(const char *string, double *out_value)
{
    if (!string || !out_value) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid floating parse args");
    }

    if (strcmp(string, "NaN") == 0) {
        *out_value = NAN;
        NMO_RETURN_OK();
    }
    if (strcmp(string, "Infinity") == 0 || strcmp(string, "+Infinity") == 0) {
        *out_value = INFINITY;
        NMO_RETURN_OK();
    }
    if (strcmp(string, "-Infinity") == 0) {
        *out_value = -INFINITY;
        NMO_RETURN_OK();
    }

    double parsed = 0.0;
    if (nmo_parse_f64(string, &parsed) != NMO_OK) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR, "Invalid floating-point format");
    }

    *out_value = parsed;
    NMO_RETURN_OK();
}

static nmo_status_t nmo_parse_int8(
    void *value,
    const nmo_type_registry_t *registry,
    const char *string)
{
    (void)registry;
    int64_t parsed = 0;
    nmo_status_t st = parse_i64_checked(
        string, INT8_MIN, INT8_MAX, "INT8 out of range", &parsed);
    if (st != NMO_OK) return st;
    NMO_STORE_SCALAR(int8_t, value, (int8_t)parsed);
    NMO_RETURN_OK();
}

static nmo_status_t nmo_parse_int16(
    void *value,
    const nmo_type_registry_t *registry,
    const char *string)
{
    (void)registry;
    int64_t parsed = 0;
    nmo_status_t st = parse_i64_checked(
        string, INT16_MIN, INT16_MAX, "INT16 out of range", &parsed);
    if (st != NMO_OK) return st;
    NMO_STORE_SCALAR(int16_t, value, (int16_t)parsed);
    NMO_RETURN_OK();
}

static nmo_status_t nmo_parse_int32(
    void *value,
    const nmo_type_registry_t *registry,
    const char *string)
{
    (void)registry;
    return nmo_type_int_from_string(value, string);
}

static nmo_status_t nmo_parse_int64(
    void *value,
    const nmo_type_registry_t *registry,
    const char *string)
{
    (void)registry;
    int64_t parsed = 0;
    nmo_status_t st = parse_i64(string, &parsed);
    if (st != NMO_OK) return st;
    NMO_STORE_SCALAR(int64_t, value, parsed);
    NMO_RETURN_OK();
}

static nmo_status_t nmo_parse_uint8(
    void *value,
    const nmo_type_registry_t *registry,
    const char *string)
{
    (void)registry;
    uint64_t parsed = 0;
    nmo_status_t st = parse_u64_checked(
        string, UINT8_MAX, "UINT8 out of range", &parsed);
    if (st != NMO_OK) return st;
    NMO_STORE_SCALAR(uint8_t, value, (uint8_t)parsed);
    NMO_RETURN_OK();
}

static nmo_status_t nmo_parse_uint16(
    void *value,
    const nmo_type_registry_t *registry,
    const char *string)
{
    (void)registry;
    uint64_t parsed = 0;
    nmo_status_t st = parse_u64_checked(
        string, UINT16_MAX, "UINT16 out of range", &parsed);
    if (st != NMO_OK) return st;
    NMO_STORE_SCALAR(uint16_t, value, (uint16_t)parsed);
    NMO_RETURN_OK();
}

static nmo_status_t nmo_parse_uint32(
    void *value,
    const nmo_type_registry_t *registry,
    const char *string)
{
    (void)registry;
    uint64_t parsed = 0;
    nmo_status_t st = parse_u64_checked(
        string, UINT32_MAX, "UINT32 out of range", &parsed);
    if (st != NMO_OK) return st;
    NMO_STORE_SCALAR(uint32_t, value, (uint32_t)parsed);
    NMO_RETURN_OK();
}

/* Virtools stores a class id and its editor shows the class name, so a
   class id accepts any name the registry gives a class descriptor ("3D Entity",
   "CK3dEntity") as well as a number. Names go first: some start with a digit. */
static nmo_status_t nmo_parse_classid(
    void *value,
    const nmo_type_registry_t *registry,
    const char *string)
{
    const nmo_class_id_t class_id =
        nmo_type_query_class_id_from_name(registry, string);
    if (class_id != 0) {
        NMO_STORE_SCALAR(uint32_t, value, (uint32_t)class_id);
        NMO_RETURN_OK();
    }
    return nmo_parse_uint32(value, registry, string);
}

static nmo_status_t nmo_parse_uint64(
    void *value,
    const nmo_type_registry_t *registry,
    const char *string)
{
    (void)registry;
    uint64_t parsed = 0;
    nmo_status_t st = parse_u64(string, &parsed);
    if (st != NMO_OK) return st;
    NMO_STORE_SCALAR(uint64_t, value, parsed);
    NMO_RETURN_OK();
}

#define NMO_DEFINE_PARSE_ADAPTER(name, parse_fn) \
    static nmo_status_t nmo_parse_##name( \
        void *value, \
        const nmo_type_registry_t *registry, \
        const char *string) \
    { \
        (void)registry; \
        return (parse_fn)(value, string); \
    }

NMO_DEFINE_PARSE_ADAPTER(bool, nmo_type_bool_from_string)
NMO_DEFINE_PARSE_ADAPTER(float, nmo_type_float_from_string)

static nmo_status_t nmo_parse_double(
    void *value,
    const nmo_type_registry_t *registry,
    const char *string)
{
    (void)registry;
    double parsed = 0.0;
    nmo_status_t st = parse_f64(string, &parsed);
    if (st != NMO_OK) return st;
    NMO_STORE_SCALAR(double, value, parsed);
    NMO_RETURN_OK();
}

static nmo_status_t nmo_parse_string(
    void *value,
    const nmo_type_registry_t *registry,
    const char *string)
{
    if (!registry || !registry->arena) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Registry with arena required for string parsing");
    }
    return nmo_type_string_from_string(value, string, (nmo_arena_t *)registry->arena);
}

NMO_DEFINE_PARSE_ADAPTER(vector2, nmo_type_vector2_from_string)
NMO_DEFINE_PARSE_ADAPTER(vector3, nmo_type_vector3_from_string)
NMO_DEFINE_PARSE_ADAPTER(vector4, nmo_type_vector4_from_string)
NMO_DEFINE_PARSE_ADAPTER(quaternion, nmo_type_quaternion_from_string)
NMO_DEFINE_PARSE_ADAPTER(matrix, nmo_type_matrix_from_string)
NMO_DEFINE_PARSE_ADAPTER(color, nmo_type_color_from_string)

static nmo_status_t nmo_parse_guid(
    void *value,
    const nmo_type_registry_t *registry,
    const char *string)
{
    (void)registry;
    if (!value || !string) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments for guid parse");
    }

    while (*string && isspace((unsigned char)*string)) string++;
    nmo_guid_t g = nmo_guid_parse(string);
    if (nmo_guid_is_null(g) && !(string[0] == '0' && string[1] == '\0')) {
        /* Accept {00000000-00000000} as valid null GUID, but reject parse failures */
        if (strcmp(string, "{00000000-00000000}") != 0 &&
            strcmp(string, "00000000-00000000") != 0 &&
            strcmp(string, "0000000000000000") != 0) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR, "Invalid GUID format");
        }
    }

    NMO_STORE_SCALAR(nmo_guid_t, value, g);
    NMO_RETURN_OK();
}

static nmo_status_t nmo_parse_pointer(
    void *value,
    const nmo_type_registry_t *registry,
    const char *string)
{
    (void)registry;
    if (!value || !string) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments for pointer parse");
    }

    while (*string && isspace((unsigned char)*string)) string++;
    if (strcmp(string, "null") == 0 || strcmp(string, "NULL") == 0) {
        NMO_STORE_SCALAR(void *, value, NULL);
        NMO_RETURN_OK();
    }

    uint64_t parsed = 0;
    nmo_status_t st = nmo_parse_u64_range_base(
        string, 0, 0, UINT64_MAX, &parsed);
    if (st != NMO_OK) {
        /* Try hex without 0x (common %p style) */
        st = nmo_parse_u64_range_base(string, 16, 0, UINT64_MAX, &parsed);
    }
    if (st != NMO_OK) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR, "Invalid pointer format");
    }

    NMO_STORE_SCALAR(void *, value, (void *)(uintptr_t)parsed);
    NMO_RETURN_OK();
}

static nmo_status_t nmo_parse_object_id_value(
    void *value,
    const nmo_type_registry_t *registry,
    const char *string)
{
    (void)registry;
    if (!value || !string) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments for object id parse");
    }

    /* Prefer #id format */
    nmo_status_t st = nmo_type_object_id_from_string(value, string);
    if (st == NMO_OK) {
        return st;
    }

    /* Back-compat: accept raw integer without '#' */
    return nmo_parse_uint32(value, registry, string);
}

static nmo_status_t nmo_parse_rect(
    void *value,
    const nmo_type_registry_t *registry,
    const char *string)
{
    (void)registry;
    if (!value || !string) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments for rect parse");
    }

    float out[4] = {0};
    nmo_status_t st = nmo_parse_float_tuple("Rect", string, out, 4);
    if (st != NMO_OK) {
        char tail = '\0';
        int matched = sscanf(
            string, " ( %f , %f ) , ( %f , %f ) %c",
            &out[0], &out[1], &out[2], &out[3], &tail);
        if (matched == 4) {
            st = NMO_OK;
        }
    }
    if (st != NMO_OK) return st;

    nmo_rect_t *r = (nmo_rect_t *)value;
    r->left = out[0];
    r->top = out[1];
    r->right = out[2];
    r->bottom = out[3];
    NMO_RETURN_OK();
}

static const char *find_matching_paren_end(const char *text)
{
    int depth = 0;
    for (const char *p = text; *p != '\0'; ++p) {
        if (*p == '(') {
            depth++;
        } else if (*p == ')') {
            depth--;
            if (depth == 0) {
                return p + 1;
            }
        }
    }
    return NULL;
}

static nmo_status_t parse_vector_segment(
    const char *start,
    const char *end,
    nmo_vector_t *out_value)
{
    if (!start || !end || end <= start || !out_value) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Invalid vector segment");
    }

    size_t len = (size_t)(end - start);
    char stack_buf[128];
    char *buf = stack_buf;
    if (len + 1u > sizeof(stack_buf)) {
        buf = (char *)malloc(len + 1u);
        if (!buf) {
            NMO_RETURN_ERROR(NMO_ERR_NOMEM, NMO_SEVERITY_ERROR,
                             "Failed to allocate vector segment");
        }
    }

    memcpy(buf, start, len);
    buf[len] = '\0';
    nmo_status_t st = nmo_type_vector3_from_string(out_value, buf);
    if (buf != stack_buf) {
        free(buf);
    }
    return st;
}

static nmo_status_t nmo_parse_box(
    void *value,
    const nmo_type_registry_t *registry,
    const char *string)
{
    (void)registry;
    if (!value || !string) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments for box parse");
    }

    /* Format: ((x,y,z), (x,y,z)) with optional whitespace */
    while (*string && isspace((unsigned char)*string)) string++;
    if (*string != '(') {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR, "Box must start with '('");
    }
    string++;
    while (*string && isspace((unsigned char)*string)) string++;
    if (*string != '(') {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR, "Box must contain '(min, max)'");
    }

    /* Parse first vector3 */
    nmo_vector_t minv = {0};
    const char *p = find_matching_paren_end(string);
    if (!p) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR, "Unclosed min vector");
    }
    NMO_RETURN_IF_ERROR(parse_vector_segment(string, p, &minv));

    while (*p && isspace((unsigned char)*p)) p++;
    if (*p != ',') {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR, "Box vectors must be separated by ','");
    }
    p++;
    while (*p && isspace((unsigned char)*p)) p++;
    if (*p != '(') {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR, "Box max vector must start with '('");
    }

    nmo_vector_t maxv = {0};
    const char *q = find_matching_paren_end(p);
    if (!q) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR, "Unclosed max vector");
    }
    NMO_RETURN_IF_ERROR(parse_vector_segment(p, q, &maxv));

    while (*q && isspace((unsigned char)*q)) q++;
    if (*q != ')') {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR, "Box must end with ')'");
    }

    nmo_box_t *b = (nmo_box_t *)value;
    b->min = minv;
    b->max = maxv;
    NMO_RETURN_OK();
}

static nmo_status_t nmo_parse_eulerangles(
    void *value,
    const nmo_type_registry_t *registry,
    const char *string)
{
    (void)registry;
    if (!value || !string) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments for euler parse");
    }

    float out[3] = {0};
    nmo_status_t st = nmo_parse_float_tuple("EulerAngles", string, out, 3);
    if (st != NMO_OK) return st;

    nmo_eulerangles_t *e = (nmo_eulerangles_t *)value;
    e->x = out[0];
    e->y = out[1];
    e->z = out[2];
    NMO_RETURN_OK();
}

/* ============================================================================
 * Builtin Type VTable Helpers
 *
 * These functions are referenced by builtin vtables.
 * The vtable objects themselves are defined in builtin_operations.c.
 * ============================================================================ */

#define NMO_DEFINE_VT_TO_STRING(name, value_to_string_fn) \
    nmo_status_t nmo_vt_to_string_##name( \
        const void *value, const nmo_type_descriptor_t *type, \
        const nmo_type_registry_t *registry, \
        char *buffer, size_t buffer_size, int depth) \
    { \
        (void)type; \
        (void)registry; \
        (void)depth; \
        return (value_to_string_fn)(value, buffer, buffer_size); \
    }

#define NMO_DEFINE_VT_FROM_STRING(name, parse_fn) \
    nmo_status_t nmo_vt_from_string_##name( \
        void *value, const nmo_type_descriptor_t *type, \
        const nmo_type_registry_t *registry, const char *string) \
    { \
        (void)type; \
        return (parse_fn)(value, registry, string); \
    }

/* Hand-written vtable to_string handlers for types with extra args or inline logic */

#define NMO_DEFINE_SIGNED_VT_TO_STRING(name, c_type) \
    nmo_status_t nmo_vt_to_string_##name( \
        const void *value, const nmo_type_descriptor_t *type, \
        const nmo_type_registry_t *registry, \
        char *buffer, size_t buffer_size, int depth) \
    { \
        (void)type; \
        (void)registry; \
        (void)depth; \
        NMO_LOAD_SCALAR(c_type, decoded, value); \
        return nmo_format_i64_text(decoded, buffer, buffer_size); \
    }

#define NMO_DEFINE_UNSIGNED_VT_TO_STRING(name, c_type) \
    nmo_status_t nmo_vt_to_string_##name( \
        const void *value, const nmo_type_descriptor_t *type, \
        const nmo_type_registry_t *registry, \
        char *buffer, size_t buffer_size, int depth) \
    { \
        (void)type; \
        (void)registry; \
        (void)depth; \
        NMO_LOAD_SCALAR(c_type, decoded, value); \
        return nmo_format_u64_text(decoded, buffer, buffer_size); \
    }

nmo_status_t nmo_vt_to_string_int32(
    const void *value, const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    char *buffer, size_t buffer_size, int depth)
{
    (void)type; (void)registry; (void)depth;
    return nmo_type_int_to_string(value, buffer, buffer_size, false);
}
NMO_DEFINE_VT_FROM_STRING(int32, nmo_parse_int32)

NMO_DEFINE_UNSIGNED_VT_TO_STRING(uint32, uint32_t)
NMO_DEFINE_VT_FROM_STRING(uint32, nmo_parse_uint32)
NMO_DEFINE_VT_FROM_STRING(classid, nmo_parse_classid)

NMO_DEFINE_SIGNED_VT_TO_STRING(int8, int8_t)
NMO_DEFINE_VT_FROM_STRING(int8, nmo_parse_int8)

NMO_DEFINE_UNSIGNED_VT_TO_STRING(uint8, uint8_t)
NMO_DEFINE_VT_FROM_STRING(uint8, nmo_parse_uint8)

NMO_DEFINE_SIGNED_VT_TO_STRING(int16, int16_t)
NMO_DEFINE_VT_FROM_STRING(int16, nmo_parse_int16)

NMO_DEFINE_UNSIGNED_VT_TO_STRING(uint16, uint16_t)
NMO_DEFINE_VT_FROM_STRING(uint16, nmo_parse_uint16)

NMO_DEFINE_SIGNED_VT_TO_STRING(int64, int64_t)
NMO_DEFINE_VT_FROM_STRING(int64, nmo_parse_int64)

NMO_DEFINE_UNSIGNED_VT_TO_STRING(uint64, uint64_t)
NMO_DEFINE_VT_FROM_STRING(uint64, nmo_parse_uint64)

NMO_DEFINE_VT_TO_STRING(float, nmo_type_float_to_string)
NMO_DEFINE_VT_FROM_STRING(float, nmo_parse_float)

nmo_status_t nmo_vt_to_string_double(
    const void *value, const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    char *buffer, size_t buffer_size, int depth)
{
    (void)type; (void)registry; (void)depth;
    NMO_LOAD_SCALAR(double, decoded, value);
    nmo_format_real_text(decoded, buffer, buffer_size);
    NMO_RETURN_OK();
}
NMO_DEFINE_VT_FROM_STRING(double, nmo_parse_double)

NMO_DEFINE_VT_TO_STRING(bool, nmo_type_bool_to_string)
NMO_DEFINE_VT_FROM_STRING(bool, nmo_parse_bool)

nmo_status_t nmo_vt_to_string_bool32(
    const void *value, const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    char *buffer, size_t buffer_size, int depth)
{
    (void)type; (void)registry; (void)depth;
    nmo_status_t status = nmo_validate_value_to_string_args(
        value, buffer, buffer_size, 6, "Invalid arguments for bool_to_string");
    if (status != NMO_OK) {
        return status;
    }

    NMO_LOAD_SCALAR(uint32_t, decoded, value);
    snprintf(buffer, buffer_size, decoded != 0u ? "true" : "false");
    NMO_RETURN_OK();
}

nmo_status_t nmo_vt_from_string_bool32(
    void *value, const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry, const char *string)
{
    (void)type; (void)registry;
    if (!value || !string) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments for bool_from_string");
    }

    bool parsed = false;
    nmo_status_t status = nmo_type_bool_from_string(&parsed, string);
    if (status != NMO_OK) {
        return status;
    }

    NMO_STORE_SCALAR(uint32_t, value, parsed ? 1u : 0u);
    NMO_RETURN_OK();
}

NMO_DEFINE_VT_TO_STRING(string, nmo_type_string_to_string)
NMO_DEFINE_VT_FROM_STRING(string, nmo_parse_string)

nmo_status_t nmo_vt_to_string_pointer(
    const void *value, const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    char *buffer, size_t buffer_size, int depth)
{
    (void)type; (void)registry; (void)depth;
    NMO_LOAD_SCALAR(const void *, ptr, value);
    if (!ptr) {
        snprintf(buffer, buffer_size, "null");
    } else {
        uintptr_t v = (uintptr_t)ptr;
        snprintf(buffer, buffer_size, "0x%llX", (unsigned long long)v);
    }
    NMO_RETURN_OK();
}
NMO_DEFINE_VT_FROM_STRING(pointer, nmo_parse_pointer)

nmo_status_t nmo_vt_to_string_guid(
    const void *value, const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    char *buffer, size_t buffer_size, int depth)
{
    (void)type; (void)registry; (void)depth;
    NMO_LOAD_SCALAR(nmo_guid_t, decoded, value);
    int wrote = nmo_guid_format(decoded, buffer, buffer_size);
    if (wrote < 0) {
        NMO_RETURN_ERROR(NMO_ERR_BUFFER_OVERRUN, NMO_SEVERITY_ERROR, "Buffer too small");
    }
    NMO_RETURN_OK();
}
NMO_DEFINE_VT_FROM_STRING(guid, nmo_parse_guid)

/* A Registered Parameter holds a type's GUID. CK shows its type index by the
   type's name (CKEnumStringFunc over the names UpdateParameterEnum lists), so it
   is written with the name the registry gives the type ("vector3"), or as a
   GUID for a type the registry does not know. */
static nmo_status_t nmo_vt_to_string_parameter_type(
    const void *value, const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    char *buffer, size_t buffer_size, int depth)
{
    NMO_LOAD_SCALAR(nmo_guid_t, decoded, value);
    const char *name = registry != NULL && !nmo_guid_is_null(decoded)
        ? nmo_type_registry_guid_to_name(registry, decoded)
        : NULL;
    if (name == NULL) {
        return nmo_vt_to_string_guid(value, type, registry, buffer, buffer_size, depth);
    }
    const size_t length = strlen(name);
    if (length >= buffer_size) {
        NMO_RETURN_ERROR(NMO_ERR_BUFFER_OVERRUN, NMO_SEVERITY_ERROR, "Buffer too small");
    }
    memcpy(buffer, name, length + 1u);
    NMO_RETURN_OK();
}

/* Any name the registry gives a type: the engine's ("Vector", as prototype
   defaults name it), libnmo's ("vector3"), or a GUID. Names go first. */
static nmo_status_t nmo_vt_from_string_parameter_type(
    void *value, const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry, const char *string)
{
    (void)type;
    const nmo_type_descriptor_t *named =
        registry != NULL && string != NULL ? nmo_type_registry_find_by_name(registry, string)
                                           : NULL;
    if (named != NULL) {
        NMO_STORE_SCALAR(nmo_guid_t, value, named->guid);
        NMO_RETURN_OK();
    }
    if (nmo_parse_guid(value, registry, string) != NMO_OK) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "\"%s\" names no parameter type and is no GUID",
                         string != NULL ? string : "");
    }
    NMO_RETURN_OK();
}

NMO_DEFINE_ZERO_MEMCPY_TYPE_VTABLE(
    nmo_builtin_vtable_parameter_type,
    nmo_equals_guid, nmo_hash_guid,
    nmo_vt_to_string_parameter_type, nmo_vt_from_string_parameter_type)

nmo_status_t nmo_vt_to_string_object_id(
    const void *value, const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    char *buffer, size_t buffer_size, int depth)
{
    (void)type; (void)registry; (void)depth;
    return nmo_type_object_id_to_string(value, buffer, buffer_size);
}
NMO_DEFINE_VT_FROM_STRING(object_id, nmo_parse_object_id_value)

NMO_DEFINE_VT_TO_STRING(vector2, nmo_type_vector2_to_string)
NMO_DEFINE_VT_FROM_STRING(vector2, nmo_parse_vector2)

NMO_DEFINE_VT_TO_STRING(vector3, nmo_type_vector3_to_string)
NMO_DEFINE_VT_FROM_STRING(vector3, nmo_parse_vector3)

NMO_DEFINE_VT_TO_STRING(vector4, nmo_type_vector4_to_string)
NMO_DEFINE_VT_FROM_STRING(vector4, nmo_parse_vector4)

NMO_DEFINE_VT_TO_STRING(quaternion, nmo_type_quaternion_to_string)
NMO_DEFINE_VT_FROM_STRING(quaternion, nmo_parse_quaternion)

NMO_DEFINE_VT_TO_STRING(matrix, nmo_type_matrix_to_string)
NMO_DEFINE_VT_FROM_STRING(matrix, nmo_parse_matrix)

NMO_DEFINE_VT_TO_STRING(color, nmo_type_color_to_string)
NMO_DEFINE_VT_FROM_STRING(color, nmo_parse_color)

nmo_status_t nmo_vt_to_string_rect(
    const void *value, const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    char *buffer, size_t buffer_size, int depth)
{
    (void)type; (void)registry; (void)depth;
    const nmo_rect_t *r = (const nmo_rect_t *)value;
    const float values[4] = { r->left, r->top, r->right, r->bottom };
    nmo_format_float_tuple_text(values, 4, buffer, buffer_size);
    NMO_RETURN_OK();
}
NMO_DEFINE_VT_FROM_STRING(rect, nmo_parse_rect)

nmo_status_t nmo_vt_to_string_eulerangles(
    const void *value, const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    char *buffer, size_t buffer_size, int depth)
{
    (void)type; (void)registry; (void)depth;
    const nmo_eulerangles_t *e = (const nmo_eulerangles_t *)value;
    const float values[3] = { e->x, e->y, e->z };
    nmo_format_float_tuple_text(values, 3, buffer, buffer_size);
    NMO_RETURN_OK();
}
NMO_DEFINE_VT_FROM_STRING(eulerangles, nmo_parse_eulerangles)

nmo_status_t nmo_vt_to_string_box(
    const void *value, const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    char *buffer, size_t buffer_size, int depth)
{
    (void)type; (void)registry; (void)depth;
    const nmo_box_t *b = (const nmo_box_t *)value;
    snprintf(buffer, buffer_size,
             "((%.6g, %.6g, %.6g), (%.6g, %.6g, %.6g))",
             b->min.x, b->min.y, b->min.z,
             b->max.x, b->max.y, b->max.z);
    NMO_RETURN_OK();
}
NMO_DEFINE_VT_FROM_STRING(box, nmo_parse_box)
