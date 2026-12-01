/**
 * @file type_string.c
 * @brief Type value string facade
 */

#include "type/nmo_type_string.h"
#include "type/nmo_type_guids.h"
#include "type/nmo_reflection.h"
#include "type_value_internal.h"
#include "core/nmo_error.h"
#include "core/nmo_string.h"
#include "core/nmo_color.h"
#include "type/nmo_type_keyboard.h"
#include "type/nmo_param_guids.h"

#include <string.h>

enum { NMO_TYPE_STRING_MAX_DEPTH = 6 };

nmo_status_t nmo_type_value_to_string_depth_internal(
    const void *value,
    const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    char *buffer,
    size_t buffer_size,
    int depth)
{
    if (!value || !type || !buffer || buffer_size == 0) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Invalid arguments for type_value_to_string");
    }

    if (depth > NMO_TYPE_STRING_MAX_DEPTH) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "Maximum type string recursion depth exceeded");
    }

    if (!type->vtable || !type->vtable->to_string) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_IMPLEMENTED, NMO_SEVERITY_ERROR,
                         "Type has no to_string vtable handler");
    }

    return type->vtable->to_string(
        value, type, registry, buffer, buffer_size, depth);
}

nmo_status_t nmo_type_value_to_string(
    const void *value,
    const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    char *buffer,
    size_t buffer_size)
{
    return nmo_type_value_to_string_depth_internal(
        value, type, registry, buffer, buffer_size, 0);
}

nmo_status_t nmo_type_value_from_string(
    void *value,
    const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    const char *string)
{
    if (!value || !type || !string) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Invalid arguments for type_value_from_string");
    }

    if (!type->vtable || !type->vtable->from_string) {
        NMO_RETURN_ERROR(NMO_ERR_NOT_IMPLEMENTED, NMO_SEVERITY_ERROR,
                         "Type has no from_string vtable handler");
    }

    /* A Keyboard Key reads the name its value is shown by ("Up", "Space", "1": the
       key, as CKKeyStringFunc reads it), else a number, its scan code */
    if (nmo_guid_equals(type->guid, CKPGUID_KEY) && type->size == sizeof(uint32_t)) {
        uint32_t key = nmo_type_keyboard_key_from_name(string);
        if (key != 0u) {
            memcpy(value, &key, sizeof(key));
            NMO_RETURN_OK();
        }
        if (type->vtable->from_string(value, type, registry, string) != NMO_OK) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "\"%s\" is no key name (\"Up\", \"Space\", \"F1\") or scan code",
                             string);
        }
        NMO_RETURN_OK();
    }

    return type->vtable->from_string(value, type, registry, string);
}

static nmo_status_t resolve_field_access(
    void *state,
    const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    const char *field_name,
    const nmo_type_field_t **out_field,
    const nmo_type_descriptor_t **out_field_type,
    void **out_field_ptr)
{
    const nmo_type_field_t *field = nmo_type_get_field_by_name(type, field_name);
    if (!field) {
        return NMO_ERR_NOT_FOUND;
    }

    const nmo_type_descriptor_t *field_type =
        nmo_type_registry_find_by_guid(registry, field->type_guid);
    if (!field_type) {
        return NMO_ERR_NOT_FOUND;
    }

    void *field_ptr = nmo_field_get_ptr(state, field);
    if (!field_ptr) {
        return NMO_ERR_INVALID_STATE;
    }

    *out_field = field;
    *out_field_type = field_type;
    *out_field_ptr = field_ptr;
    return NMO_OK;
}

nmo_status_t nmo_type_set_field(
    void *state,
    const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    const char *field_name,
    const char *value_str)
{
    if (!state || !type || !registry || !field_name || !value_str) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    const nmo_type_field_t *field = NULL;
    const nmo_type_descriptor_t *field_type = NULL;
    void *field_ptr = NULL;
    nmo_status_t status = resolve_field_access(
        state, type, registry, field_name, &field, &field_type, &field_ptr);
    if (status != NMO_OK) {
        return status;
    }

    if (nmo_guid_equals(field->type_guid, CKPGUID_COLOR) &&
        field->size == sizeof(uint32_t) &&
        field_type->size == sizeof(nmo_color_t)) {
        nmo_color_t parsed;
        status = nmo_type_color_from_string(&parsed, value_str);
        if (status != NMO_OK) return status;
        *(uint32_t *)field_ptr = nmo_color_to_argb32(&parsed);
        return NMO_OK;
    }

    /* A float color (ColorF, four floats): the same strings as a packed one */
    if (field->size == sizeof(nmo_color_t) && field_type->size == sizeof(nmo_color_t) &&
        field_type->name != NULL && strcmp(field_type->name, "ColorF") == 0) {
        nmo_color_t parsed;
        status = nmo_type_color_from_string(&parsed, value_str);
        if (status != NMO_OK) return status;
        memcpy(field_ptr, &parsed, sizeof(parsed));
        return NMO_OK;
    }

    if ((field->flags & NMO_FIELD_REFERENCE) != 0u &&
        nmo_guid_equals(field->type_guid, CKPGUID_ID) &&
        field->size == sizeof(nmo_ref_t)) {
        nmo_object_id_t parsed = NMO_OBJECT_ID_NONE;
        status = nmo_type_value_from_string(
            &parsed, field_type, registry, value_str);
        if (status != NMO_OK) return status;
        nmo_ref_t *ref = (nmo_ref_t *)field_ptr;
        ref->raw_id = parsed;
        ref->id = parsed;
        ref->state = (parsed == NMO_OBJECT_ID_NONE ||
                      parsed == NMO_OBJECT_ID_INVALID)
            ? NMO_REF_NONE : NMO_REF_RESOLVED;
        return NMO_OK;
    }

    return nmo_type_value_from_string(field_ptr, field_type, registry, value_str);
}

nmo_status_t nmo_type_get_field(
    const void *state,
    const nmo_type_descriptor_t *type,
    const nmo_type_registry_t *registry,
    const char *field_name,
    char *out_buf,
    size_t buf_size)
{
    if (!state || !type || !registry || !field_name || !out_buf || buf_size == 0) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    out_buf[0] = '\0';

    const nmo_type_field_t *field = nmo_type_get_field_by_name(type, field_name);
    if (!field || !nmo_type_registry_find_by_guid(registry, field->type_guid)) {
        return NMO_ERR_NOT_FOUND;
    }

    return nmo_type_field_to_string_depth_internal(
        state, type, field, registry, out_buf, buf_size, 0);
}

nmo_status_t nmo_type_field_to_string(
    const void *state,
    const nmo_type_descriptor_t *type,
    const nmo_type_field_t *field,
    const nmo_type_registry_t *registry,
    char *out_buf,
    size_t buf_size)
{
    if (!state || !type || !field || !registry || !out_buf || buf_size == 0) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    out_buf[0] = '\0';
    return nmo_type_field_to_string_depth_internal(
        state, type, field, registry, out_buf, buf_size, 0);
}

typedef struct type_text {
    const void *value; /* the value, or the state holding the field */
    const nmo_type_descriptor_t *type;
    const nmo_type_field_t *field; /* NULL: the value itself */
    const nmo_type_registry_t *registry;
} type_text_t;

static nmo_status_t type_text_write(void *user, char *buffer, size_t buffer_size)
{
    const type_text_t *text = (const type_text_t *)user;
    return text->field == NULL
        ? nmo_type_value_to_string(text->value, text->type, text->registry, buffer, buffer_size)
        : nmo_type_field_to_string(text->value, text->type, text->field, text->registry, buffer,
                                   buffer_size);
}

nmo_status_t nmo_type_value_dup(const void *value, const nmo_type_descriptor_t *type,
                                const nmo_type_registry_t *registry, char **out_text)
{
    if (out_text != NULL) {
        *out_text = NULL;
    }
    if (value == NULL || type == NULL || out_text == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    type_text_t text = {value, type, NULL, registry};
    return nmo_text_dup(type_text_write, &text, out_text);
}

nmo_status_t nmo_type_field_dup(const void *state, const nmo_type_descriptor_t *type,
                                const nmo_type_field_t *field,
                                const nmo_type_registry_t *registry, char **out_text)
{
    if (out_text != NULL) {
        *out_text = NULL;
    }
    if (state == NULL || type == NULL || field == NULL || out_text == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    type_text_t text = {state, type, field, registry};
    return nmo_text_dup(type_text_write, &text, out_text);
}

typedef struct type_named_field_text {
    const void *state;
    const nmo_type_descriptor_t *type;
    const nmo_type_registry_t *registry;
    const char *field_name;
} type_named_field_text_t;

static nmo_status_t type_named_field_write(void *user, char *buffer, size_t buffer_size)
{
    const type_named_field_text_t *text = (const type_named_field_text_t *)user;
    return nmo_type_get_field(text->state, text->type, text->registry, text->field_name, buffer,
                              buffer_size);
}

nmo_status_t nmo_type_get_field_dup(const void *state, const nmo_type_descriptor_t *type,
                                    const nmo_type_registry_t *registry, const char *field_name,
                                    char **out_text)
{
    if (out_text != NULL) {
        *out_text = NULL;
    }
    if (state == NULL || type == NULL || field_name == NULL || out_text == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    type_named_field_text_t text = {state, type, registry, field_name};
    return nmo_text_dup(type_named_field_write, &text, out_text);
}
