/**
 * @file builtin_type_values_internal.h
 * @brief Internal helpers shared across builtin type value, format, and parse units.
 */

#ifndef NMO_BUILTIN_TYPE_VALUES_INTERNAL_H
#define NMO_BUILTIN_TYPE_VALUES_INTERNAL_H

#include "type/nmo_type_system.h"
#include "type/nmo_type_string.h"
#include "type/nmo_type_guids.h"
#include "type/nmo_type_query.h"
#include "type_value_internal.h"
#include "core/nmo_array.h"
#include "core/nmo_arena.h"
#include "core/nmo_color.h"
#include "core/nmo_error.h"
#include "core/nmo_hash.h"
#include "core/nmo_parse.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define NMO_LOAD_SCALAR(type, name, source) \
    type name; \
    memcpy(&(name), (source), sizeof(name))

#define NMO_STORE_SCALAR(type, destination, expression) \
    do { \
        type const nmo_stored_value = (expression); \
        memcpy((destination), &nmo_stored_value, sizeof(nmo_stored_value)); \
    } while (0)

bool nmo_equals_float_bits(const void *a, const void *b);
uint32_t nmo_hash_float_bits(const void *instance);
bool nmo_equals_double_bits(const void *a, const void *b);
uint32_t nmo_hash_double_bits(const void *instance);

bool nmo_equals_string_value(const void *a, const void *b);
uint32_t nmo_hash_string_value(const void *instance);

bool nmo_vt_equals_int8(const void *a, const void *b);
uint32_t nmo_vt_hash_int8(const void *instance);
bool nmo_vt_equals_uint8(const void *a, const void *b);
uint32_t nmo_vt_hash_uint8(const void *instance);
bool nmo_vt_equals_int16(const void *a, const void *b);
uint32_t nmo_vt_hash_int16(const void *instance);
bool nmo_vt_equals_uint16(const void *a, const void *b);
uint32_t nmo_vt_hash_uint16(const void *instance);
bool nmo_vt_equals_int64(const void *a, const void *b);
uint32_t nmo_vt_hash_int64(const void *instance);
bool nmo_vt_equals_uint64(const void *a, const void *b);
uint32_t nmo_vt_hash_uint64(const void *instance);

bool nmo_equals_bool32(const void *a, const void *b);
uint32_t nmo_hash_bool32(const void *instance);
bool nmo_equals_pointer(const void *a, const void *b);
uint32_t nmo_hash_pointer(const void *instance);
bool nmo_equals_guid(const void *a, const void *b);
uint32_t nmo_hash_guid(const void *instance);
bool nmo_equals_object_id(const void *a, const void *b);
uint32_t nmo_hash_object_id(const void *instance);

bool nmo_equals_bytes_vector2(const void *a, const void *b);
uint32_t nmo_hash_bytes_vector2(const void *instance);
bool nmo_equals_bytes_vector3(const void *a, const void *b);
uint32_t nmo_hash_bytes_vector3(const void *instance);
bool nmo_equals_bytes_vector4(const void *a, const void *b);
uint32_t nmo_hash_bytes_vector4(const void *instance);
bool nmo_equals_bytes_quaternion(const void *a, const void *b);
uint32_t nmo_hash_bytes_quaternion(const void *instance);
bool nmo_equals_bytes_matrix(const void *a, const void *b);
uint32_t nmo_hash_bytes_matrix(const void *instance);
bool nmo_equals_bytes_color(const void *a, const void *b);
uint32_t nmo_hash_bytes_color(const void *instance);
bool nmo_equals_bytes_rect(const void *a, const void *b);
uint32_t nmo_hash_bytes_rect(const void *instance);
bool nmo_equals_bytes_eulerangles(const void *a, const void *b);
uint32_t nmo_hash_bytes_eulerangles(const void *instance);
bool nmo_equals_bytes_box(const void *a, const void *b);
uint32_t nmo_hash_bytes_box(const void *instance);

#define NMO_DECL_VT_PAIR(name) \
    nmo_status_t nmo_vt_to_string_##name( \
        const void *value, const nmo_type_descriptor_t *type, \
        const nmo_type_registry_t *registry, \
        char *buffer, size_t buffer_size, int depth); \
    nmo_status_t nmo_vt_from_string_##name( \
        void *value, const nmo_type_descriptor_t *type, \
        const nmo_type_registry_t *registry, const char *string);

NMO_DECL_VT_PAIR(int32)
NMO_DECL_VT_PAIR(uint32)
NMO_DECL_VT_PAIR(int8)
NMO_DECL_VT_PAIR(uint8)
NMO_DECL_VT_PAIR(int16)
NMO_DECL_VT_PAIR(uint16)
NMO_DECL_VT_PAIR(int64)
NMO_DECL_VT_PAIR(uint64)
NMO_DECL_VT_PAIR(float)
NMO_DECL_VT_PAIR(double)
NMO_DECL_VT_PAIR(bool)
NMO_DECL_VT_PAIR(string)
NMO_DECL_VT_PAIR(pointer)
NMO_DECL_VT_PAIR(guid)
NMO_DECL_VT_PAIR(object_id)
NMO_DECL_VT_PAIR(vector2)
NMO_DECL_VT_PAIR(vector3)
NMO_DECL_VT_PAIR(vector4)
NMO_DECL_VT_PAIR(quaternion)
NMO_DECL_VT_PAIR(matrix)
NMO_DECL_VT_PAIR(color)
NMO_DECL_VT_PAIR(rect)
NMO_DECL_VT_PAIR(eulerangles)
NMO_DECL_VT_PAIR(box)
NMO_DECL_VT_PAIR(angle)
NMO_DECL_VT_PAIR(percentage)
NMO_DECL_VT_PAIR(bool32)
NMO_DECL_VT_PAIR(time)
NMO_DECL_VT_PAIR(classid)
NMO_DECL_VT_PAIR(none)
NMO_DECL_VT_PAIR(voidbuf)

#undef NMO_DECL_VT_PAIR

/* Shared formatting & parsing helpers (builtin_type_format.c) */
nmo_status_t nmo_validate_value_to_string_args(
    const void *value,
    const char *buffer,
    size_t buffer_size,
    size_t min_buffer_size,
    const char *message);
void nmo_format_real_text(
    double value,
    char *buffer,
    size_t buffer_size);
void nmo_format_float_tuple_text(
    const float *values,
    size_t count,
    char *buffer,
    size_t buffer_size);
nmo_status_t nmo_format_i64_text(
    int64_t value,
    char *buffer,
    size_t buffer_size);
nmo_status_t nmo_format_u64_text(
    uint64_t value,
    char *buffer,
    size_t buffer_size);
nmo_status_t nmo_parse_float_tuple(
    const char *kind,
    const char *string,
    float *out,
    int count);

#endif /* NMO_BUILTIN_TYPE_VALUES_INTERNAL_H */
