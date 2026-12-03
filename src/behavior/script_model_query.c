/**
 * @file script_model_query.c
 * @brief Query, reach classification, and value-decoding accessors for script models
 */

#include "script_model_internal.h"
#include "behavior_internal.h"

#include "core/nmo_string.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameterin_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_manager_guids.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_type_guids.h"
#include "type/nmo_type_system.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const nmo_script_node_t *model_node(const nmo_script_model_t *model,
                                           nmo_object_id_t id)
{
    uint32_t index;
    return nmo_script_model_map_get(&model->node_map, id, &index)
        ? MODEL_VEC_AT(model->nodes, nmo_script_node_t, index)
        : NULL;
}

static nmo_object_id_t model_parent_id(const nmo_script_model_t *model,
                                       nmo_object_id_t id)
{
    const nmo_script_node_t *node = model_node(model, id);
    return node != NULL ? node->parent_id : 0;
}

bool nmo_script_model_is_ancestor(const nmo_script_model_t *model,
                                  nmo_object_id_t ancestor_id,
                                  nmo_object_id_t node_id)
{
    if (model == NULL || ancestor_id == 0) {
        return false;
    }
    nmo_object_id_t cur = model_parent_id(model, node_id);
    for (size_t hops = 0; cur != 0 && hops < model->nodes.count; hops++) {
        if (cur == ancestor_id) {
            return true;
        }
        cur = model_parent_id(model, cur);
    }
    return false;
}

nmo_script_reach_t nmo_script_model_param_reach(const nmo_script_model_t *model,
                                                nmo_object_id_t graph_id,
                                                const nmo_script_param_t *param)
{
    if (param == NULL) {
        return NMO_SCRIPT_REACH_EXTERNAL;
    }
    nmo_object_id_t owner = param->owner_id;
    switch (param->role) {
    case NMO_SCRIPT_PARAM_LOCAL:
        if (owner == graph_id) {
            return NMO_SCRIPT_REACH_LOCAL;
        }
        return nmo_script_model_is_ancestor(model, owner, graph_id)
            ? NMO_SCRIPT_REACH_ANCESTOR_LOCAL
            : NMO_SCRIPT_REACH_FOREIGN_LOCAL;
    case NMO_SCRIPT_PARAM_INPUT:
        if (owner == graph_id || nmo_script_model_is_ancestor(model, owner, graph_id)) {
            return NMO_SCRIPT_REACH_GRAPH_INPUT;
        }
        return model_parent_id(model, owner) == graph_id
            ? NMO_SCRIPT_REACH_CHILD_INPUT
            : NMO_SCRIPT_REACH_FOREIGN_INPUT;
    case NMO_SCRIPT_PARAM_OUTPUT:
        if (owner == graph_id) {
            return NMO_SCRIPT_REACH_GRAPH_OUTPUT;
        }
        return model_parent_id(model, owner) == graph_id
            ? NMO_SCRIPT_REACH_CHILD_OUTPUT
            : NMO_SCRIPT_REACH_FOREIGN_OUTPUT;
    case NMO_SCRIPT_PARAM_TARGET:
        return NMO_SCRIPT_REACH_TARGET;
    case NMO_SCRIPT_PARAM_OPERATION_INPUT:
        return NMO_SCRIPT_REACH_OPERATION_INPUT;
    case NMO_SCRIPT_PARAM_OPERATION_OUTPUT:
        return NMO_SCRIPT_REACH_OPERATION_OUTPUT;
    default:
        return NMO_SCRIPT_REACH_EXTERNAL;
    }
}

nmo_script_reach_t nmo_script_model_reach(const nmo_script_model_t *model,
                                          nmo_object_id_t graph_id,
                                          nmo_object_id_t param_id)
{
    return nmo_script_model_param_reach(
        model, graph_id, nmo_script_model_find_param(model, param_id));
}

/* ============================================================================
 * Accessors
 * ============================================================================ */

#define MODEL_ARRAY_ACCESSOR(fn, type, field)                                  \
    const type *fn(const nmo_script_model_t *model, size_t *out_count)       \
    {                                                                          \
        if (out_count != NULL) {                                               \
            *out_count = model != NULL ? model->field.count : 0u;              \
        }                                                                      \
        return model != NULL ? (const type *)model->field.data : NULL;         \
    }

MODEL_ARRAY_ACCESSOR(nmo_script_model_nodes, nmo_script_node_t, nodes)
MODEL_ARRAY_ACCESSOR(nmo_script_model_roots, nmo_object_id_t, roots)
MODEL_ARRAY_ACCESSOR(nmo_script_model_children, nmo_object_id_t, children)
MODEL_ARRAY_ACCESSOR(nmo_script_model_ios, nmo_script_io_t, ios)
MODEL_ARRAY_ACCESSOR(nmo_script_model_params, nmo_script_param_t, params)
MODEL_ARRAY_ACCESSOR(nmo_script_model_operations, nmo_script_operation_t, operations)
MODEL_ARRAY_ACCESSOR(nmo_script_model_links, nmo_script_link_t, links)
MODEL_ARRAY_ACCESSOR(nmo_script_model_data_edges, nmo_script_data_edge_t, data_edges)

const nmo_script_node_t *nmo_script_model_find_node(const nmo_script_model_t *model,
                                                    nmo_object_id_t id)
{
    return model != NULL ? model_node(model, id) : NULL;
}

const nmo_script_io_t *nmo_script_model_find_io(const nmo_script_model_t *model,
                                                nmo_object_id_t id)
{
    uint32_t index;
    return model != NULL && nmo_script_model_map_get(&model->io_map, id, &index)
        ? MODEL_VEC_AT(model->ios, nmo_script_io_t, index)
        : NULL;
}

const nmo_script_param_t *nmo_script_model_find_param(const nmo_script_model_t *model,
                                                      nmo_object_id_t id)
{
    uint32_t index;
    return model != NULL && nmo_script_model_map_get(&model->param_map, id, &index)
        ? MODEL_VEC_AT(model->params, nmo_script_param_t, index)
        : NULL;
}

const nmo_script_operation_t *nmo_script_model_find_operation(
    const nmo_script_model_t *model,
    nmo_object_id_t id)
{
    uint32_t index;
    return model != NULL &&
           nmo_script_model_map_get(&model->operation_map, id, &index)
        ? MODEL_VEC_AT(model->operations, nmo_script_operation_t, index)
        : NULL;
}

#define MODEL_BINARY_RANGE(items, total, key_field, key_val, out_count)        \
    do {                                                                       \
        *(out_count) = 0;                                                      \
        if (model == NULL || (total) == 0) {                                   \
            return NULL;                                                       \
        }                                                                      \
        size_t lo = 0, hi = (total);                                           \
        while (lo < hi) {                                                      \
            size_t mid = lo + (hi - lo) / 2u;                                  \
            if ((items)[mid]->key_field < (key_val)) {                         \
                lo = mid + 1u;                                                 \
            } else {                                                           \
                hi = mid;                                                      \
            }                                                                  \
        }                                                                      \
        size_t end = lo;                                                       \
        while (end < (total) && (items)[end]->key_field == (key_val)) {        \
            end++;                                                             \
        }                                                                      \
        *(out_count) = end - lo;                                               \
        return end > lo ? &(items)[lo] : NULL;                                 \
    } while (0)

const nmo_script_link_t *const *nmo_script_model_links_from_io(
    const nmo_script_model_t *model,
    nmo_object_id_t io_id,
    size_t *out_count)
{
    MODEL_BINARY_RANGE(
        model->links_by_source, model->links.count, source_io_id, io_id, out_count);
}

const nmo_script_data_edge_t *const *nmo_script_model_param_uses(
    const nmo_script_model_t *model,
    nmo_object_id_t param_id,
    size_t *out_count)
{
    MODEL_BINARY_RANGE(
        model->uses_by_source, model->data_edges.count, source_id, param_id, out_count);
}

const nmo_script_data_edge_t *const *nmo_script_model_param_writers(
    const nmo_script_model_t *model,
    nmo_object_id_t param_id,
    size_t *out_count)
{
    MODEL_BINARY_RANGE(
        model->writes_by_target, model->write_count, target_id, param_id, out_count);
}

#undef MODEL_BINARY_RANGE

/* ============================================================================
 * Value source, datum decoding, and labels
 * ============================================================================ */

nmo_script_value_kind_t nmo_script_model_value_source(const nmo_script_model_t *model,
                                                      nmo_object_id_t param_id,
                                                      nmo_object_id_t *out_holder_id)
{
    nmo_object_id_t cur = param_id;
    if (out_holder_id != NULL) {
        *out_holder_id = 0;
    }
    if (model == NULL) {
        return NMO_SCRIPT_VALUE_NONE;
    }
    for (uint32_t hops = 0; cur != 0 && hops < 64u; hops++) {
        if (out_holder_id != NULL) {
            *out_holder_id = cur;
        }
        nmo_class_id_t cid = nmo_script_model_class(model, cur);
        switch (cid) {
        case NMO_CID_PARAMETERIN: {
            const nmo_parameterin_state_t *pin =
                (const nmo_parameterin_state_t *)nmo_script_model_state(model, cur);
            nmo_object_id_t source = pin != NULL ? nmo_parameterin_source_id(pin) : 0;
            if (source == 0) {
                return NMO_SCRIPT_VALUE_NONE;
            }
            cur = source;
            break;
        }
        case NMO_CID_PARAMETEROUT:
            return NMO_SCRIPT_VALUE_COMPUTED;
        case NMO_CID_PARAMETERLOCAL:
        case NMO_CID_PARAMETER: {
            size_t writers = 0;
            (void)nmo_script_model_param_writers(model, cur, &writers);
            return writers > 0 ? NMO_SCRIPT_VALUE_WRITTEN : NMO_SCRIPT_VALUE_SAVED;
        }
        default:
            return NMO_SCRIPT_VALUE_NONE;
        }
    }
    return NMO_SCRIPT_VALUE_NONE;
}

nmo_status_t nmo_script_model_param_value(const nmo_script_model_t *model,
                                          nmo_object_id_t param_id,
                                          char *buffer,
                                          size_t buffer_size)
{
    if (model == NULL || buffer == NULL || buffer_size == 0) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    buffer[0] = '\0';
    nmo_class_id_t cid = nmo_script_model_class(model, param_id);
    if (cid != NMO_CID_PARAMETERLOCAL && cid != NMO_CID_PARAMETEROUT &&
        cid != NMO_CID_PARAMETER) {
        return NMO_ERR_NOT_FOUND;
    }
    const nmo_parameter_state_t *state =
        (const nmo_parameter_state_t *)nmo_script_model_state(model, param_id);
    if (state == NULL || !state->has_state) {
        return NMO_ERR_NOT_FOUND;
    }
    nmo_status_t status = nmo_behavior_param_value_to_string_from(
        state, model->registry, &model->source, buffer, buffer_size);
    if (status == NMO_OK && buffer[0] == '\0') {
        return NMO_ERR_NOT_FOUND;
    }
    return status;
}

typedef struct model_param_text {
    const nmo_script_model_t *model;
    nmo_object_id_t param_id;
    nmo_script_datum_t *datum; /* NULL: the value's text */
} model_param_text_t;

static nmo_status_t model_param_write(void *user, char *buffer, size_t buffer_size)
{
    const model_param_text_t *text = (const model_param_text_t *)user;
    return text->datum == NULL
        ? nmo_script_model_param_value(
              text->model, text->param_id, buffer, buffer_size)
        : nmo_script_model_param_datum(
              text->model, text->param_id, text->datum, buffer, buffer_size);
}

nmo_status_t nmo_script_model_param_value_dup(const nmo_script_model_t *model,
                                              nmo_object_id_t param_id,
                                              char **out_text)
{
    if (out_text != NULL) {
        *out_text = NULL;
    }
    if (model == NULL || out_text == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    model_param_text_t text = {model, param_id, NULL};
    return nmo_text_dup(model_param_write, &text, out_text);
}

/* Built-in types the datum decodes: an int, float, boolean, string, or floats. */
#define MODEL_TYPE(name) NMO_GUID_INIT(name##_D1, name##_D2)
static const nmo_guid_t model_basic_types[] = {
    MODEL_TYPE(CKPGUID_INT), NMO_GUID_INIT(0xfa6e1bdd, 0x62d2abd7) /* KEY */,
    MODEL_TYPE(CKPGUID_FLOAT), MODEL_TYPE(CKPGUID_BOOL), MODEL_TYPE(CKPGUID_STRING),
    MODEL_TYPE(CKPGUID_2DVECTOR), MODEL_TYPE(CKPGUID_VECTOR),
    MODEL_TYPE(CKPGUID_VECTOR4), MODEL_TYPE(CKPGUID_QUATERNION),
    MODEL_TYPE(CKPGUID_EULERANGLES), MODEL_TYPE(CKPGUID_MATRIX),
    MODEL_TYPE(CKPGUID_RECT), MODEL_TYPE(CKPGUID_COLOR), MODEL_TYPE(CKPGUID_BOX),
};
#undef MODEL_TYPE
#define MODEL_FIRST_FLOATS_TYPE 5u

/* The index in model_basic_types of the type `guid` is or derives from through
 * the registry's base types; -1 when none. `*out_category` is `guid`'s category. */
static int model_basic_type(const nmo_script_model_t *model,
                            nmo_guid_t guid,
                            uint16_t *out_category)
{
    const size_t count = sizeof(model_basic_types) / sizeof(model_basic_types[0]);
    nmo_guid_t current = guid;
    *out_category = 0;
    for (int depth = 0; depth < 16 && !nmo_guid_is_null(current); depth++) {
        for (size_t i = 0; i < count; i++) {
            if (nmo_guid_equals(current, model_basic_types[i])) {
                return (int)i;
            }
        }
        const nmo_type_descriptor_t *type =
            nmo_type_registry_find_by_guid(model->registry, current);
        if (type == NULL) {
            break;
        }
        if (depth == 0) {
            *out_category = type->category;
        }
        current = type->base_type;
    }
    return -1;
}

static void model_copy_text(const char *text,
                            size_t length,
                            char *buffer,
                            size_t buffer_size)
{
    if (length >= buffer_size) {
        length = buffer_size - 1;
    }
    memcpy(buffer, text, length);
    buffer[length] = '\0';
}

nmo_status_t nmo_script_model_param_datum(const nmo_script_model_t *model,
                                          nmo_object_id_t param_id,
                                          nmo_script_datum_t *out_datum,
                                          char *text_buffer,
                                          size_t text_buffer_size)
{
    if (model == NULL || out_datum == NULL || text_buffer == NULL ||
        text_buffer_size == 0) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    memset(out_datum, 0, sizeof(*out_datum));
    text_buffer[0] = '\0';
    nmo_class_id_t cid = nmo_script_model_class(model, param_id);
    if (cid != NMO_CID_PARAMETERLOCAL && cid != NMO_CID_PARAMETEROUT &&
        cid != NMO_CID_PARAMETER) {
        return NMO_ERR_NOT_FOUND;
    }
    const nmo_parameter_state_t *state =
        (const nmo_parameter_state_t *)nmo_script_model_state(model, param_id);
    if (state == NULL || !state->has_state) {
        return NMO_ERR_NOT_FOUND;
    }

    nmo_script_datum_t *datum = out_datum;
    switch (state->mode) {
    case CKPARAM_MODE_OBJECT:
        datum->kind = NMO_SCRIPT_DATUM_OBJECT;
        datum->object_id = nmo_parameter_object_id(state);
        return NMO_OK;
    case CKPARAM_MODE_MANAGER:
        datum->integer = state->manager_value;
        if (nmo_guid_equals(state->manager_guid, NMO_MANAGER_GUID_MESSAGE) &&
            model->source.message_name != NULL &&
            model->source.message_name(model->source.user, state->manager_value,
                                       text_buffer, text_buffer_size) == NMO_OK) {
            datum->kind = NMO_SCRIPT_DATUM_MESSAGE;
            datum->text = text_buffer;
        } else {
            datum->kind = NMO_SCRIPT_DATUM_INTEGER;
        }
        return NMO_OK;
    case CKPARAM_MODE_BUFFER:
        break;
    case CKPARAM_MODE_NONE:
        return NMO_ERR_NOT_FOUND;
    default:
        datum->kind = NMO_SCRIPT_DATUM_OTHER;
        return NMO_OK;
    }

    const uint8_t *data = (const uint8_t *)state->buffer_data.data;
    size_t size = state->buffer_data.count;
    if (data == NULL || size == 0) {
        return NMO_ERR_NOT_FOUND;
    }
    uint16_t category = 0;
    int basic = model_basic_type(model, state->type_guid, &category);
    nmo_guid_t basic_guid = basic >= 0 ? model_basic_types[basic] : NMO_GUID(0u, 0u);
    int32_t word = 0;
    if (size == sizeof(word)) {
        memcpy(&word, data, sizeof(word));
    }
    datum->kind = NMO_SCRIPT_DATUM_OTHER;
    if (nmo_guid_equals(basic_guid, CKPGUID_STRING)) {
        const uint8_t *end = memchr(data, 0, size);
        size_t length = end != NULL ? (size_t)(end - data) : size;
        model_copy_text((const char *)data, length, text_buffer, text_buffer_size);
        datum->kind = NMO_SCRIPT_DATUM_STRING;
        datum->text = text_buffer;
    } else if (size != sizeof(word) && basic >= (int)MODEL_FIRST_FLOATS_TYPE) {
        if (size % sizeof(float) == 0 &&
            size / sizeof(float) <= NMO_SCRIPT_DATUM_MAX_FLOATS) {
            datum->kind = NMO_SCRIPT_DATUM_FLOATS;
            datum->float_count = (uint32_t)(size / sizeof(float));
            memcpy(datum->floats, data, size);
        }
    } else if (size != sizeof(word)) {
        /* only the text describes it */
    } else if (nmo_guid_equals(basic_guid, CKPGUID_FLOAT)) {
        float value = 0.0f;
        memcpy(&value, data, sizeof(value));
        datum->kind = NMO_SCRIPT_DATUM_FLOAT;
        datum->number = value;
    } else if (nmo_guid_equals(basic_guid, CKPGUID_BOOL)) {
        datum->kind = NMO_SCRIPT_DATUM_BOOLEAN;
        datum->boolean = word != 0;
    } else if (nmo_guid_equals(basic_guid, CKPGUID_INT) ||
               nmo_guid_equals(basic_guid, CKPGUID_KEY) ||
               (category & (NMO_TYPE_CATEGORY_ENUM | NMO_TYPE_CATEGORY_FLAGS)) != 0) {
        datum->kind = NMO_SCRIPT_DATUM_INTEGER;
        datum->integer = word;
    }
    return NMO_OK;
}

nmo_status_t nmo_script_model_param_datum_dup(const nmo_script_model_t *model,
                                              nmo_object_id_t param_id,
                                              nmo_script_datum_t *out_datum,
                                              char **out_text)
{
    if (out_text != NULL) {
        *out_text = NULL;
    }
    if (model == NULL || out_datum == NULL || out_text == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    model_param_text_t text = {model, param_id, out_datum};
    char *whole = NULL;
    nmo_status_t status = nmo_text_dup(model_param_write, &text, &whole);
    if (status != NMO_OK) {
        free(whole);
        return status;
    }
    if (out_datum->text != NULL) {
        out_datum->text = whole; /* the last run's text, whole */
        *out_text = whole;
    } else {
        free(whole);
    }
    return NMO_OK;
}

size_t nmo_script_model_label(const nmo_script_model_t *model,
                              nmo_object_id_t id,
                              char *buffer,
                              size_t buffer_size)
{
    int length;
    const nmo_script_node_t *node = nmo_script_model_find_node(model, id);
    const nmo_script_operation_t *op =
        node == NULL ? nmo_script_model_find_operation(model, id) : NULL;
    if (node != NULL) {
        const char *name = node->name[0] != '\0' ? node->name : "(unnamed)";
        length = node->operation_name != NULL
            ? snprintf(buffer, buffer_size, "%s(%s)#%u", name,
                       node->operation_name, (unsigned)id)
            : snprintf(buffer, buffer_size, "%s#%u", name, (unsigned)id);
    } else if (op != NULL) {
        length = snprintf(buffer, buffer_size, "%s#%u",
                          op->operation_name, (unsigned)id);
    } else {
        const char *name = model != NULL ? nmo_script_model_object_name(model, id) : "";
        length = snprintf(buffer, buffer_size, "%s#%u",
                          name[0] != '\0' ? name : "(unnamed)", (unsigned)id);
    }
    return length > 0 ? (size_t)length : 0u;
}

const char *nmo_script_node_kind_name(nmo_script_node_kind_t kind)
{
    switch (kind) {
    case NMO_SCRIPT_NODE_SCRIPT:         return "Script";
    case NMO_SCRIPT_NODE_GRAPH:          return "Graph";
    case NMO_SCRIPT_NODE_BUILDING_BLOCK: return "BB";
    default:                             return "?";
    }
}

const char *nmo_script_param_role_name(nmo_script_param_role_t role)
{
    switch (role) {
    case NMO_SCRIPT_PARAM_TARGET:           return "target";
    case NMO_SCRIPT_PARAM_INPUT:            return "pIn";
    case NMO_SCRIPT_PARAM_OUTPUT:           return "pOut";
    case NMO_SCRIPT_PARAM_LOCAL:            return "local";
    case NMO_SCRIPT_PARAM_OPERATION_INPUT:  return "operation pIn";
    case NMO_SCRIPT_PARAM_OPERATION_OUTPUT: return "operation pOut";
    default:                                return "?";
    }
}

const char *nmo_script_reach_name(nmo_script_reach_t reach)
{
    switch (reach) {
    case NMO_SCRIPT_REACH_LOCAL:            return "local";
    case NMO_SCRIPT_REACH_ANCESTOR_LOCAL:   return "ancestor local";
    case NMO_SCRIPT_REACH_FOREIGN_LOCAL:    return "foreign local";
    case NMO_SCRIPT_REACH_GRAPH_INPUT:      return "graph pIn";
    case NMO_SCRIPT_REACH_GRAPH_OUTPUT:     return "graph pOut";
    case NMO_SCRIPT_REACH_CHILD_INPUT:      return "pIn";
    case NMO_SCRIPT_REACH_CHILD_OUTPUT:     return "pOut";
    case NMO_SCRIPT_REACH_FOREIGN_INPUT:    return "foreign pIn";
    case NMO_SCRIPT_REACH_FOREIGN_OUTPUT:   return "foreign pOut";
    case NMO_SCRIPT_REACH_TARGET:           return "target";
    case NMO_SCRIPT_REACH_OPERATION_INPUT:  return "operation pIn";
    case NMO_SCRIPT_REACH_OPERATION_OUTPUT: return "operation";
    case NMO_SCRIPT_REACH_EXTERNAL:         return "external";
    default:                                return "?";
    }
}
