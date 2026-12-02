/**
 * @file edit_plan_op.c
 * @brief Ownership helpers for edit operations: option, handle, and payload copies.
 */

#include "edit_plan_internal.h"

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

static void edit_plan_manager_entry_options_dispose(
    nmo_manager_entry_options_t *options)
{
    if (options == NULL) {
        return;
    }
    free((void *)options->key);
    free((void *)options->create.category);
    options->key = NULL;
    options->create.category = NULL;
}

static nmo_status_t edit_plan_manager_entry_options_clone(
    nmo_manager_entry_options_t *dst,
    const nmo_manager_entry_options_t *src)
{
    if (dst == NULL || src == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    *dst = *src;
    dst->key = NULL;
    dst->create.category = NULL;
    dst->key = edit_plan_strdup(src->key);
    if (src->key != NULL && dst->key == NULL) {
        return NMO_ERR_NOMEM;
    }
    dst->create.category = edit_plan_strdup(src->create.category);
    if (src->create.category != NULL && dst->create.category == NULL) {
        edit_plan_manager_entry_options_dispose(dst);
        return NMO_ERR_NOMEM;
    }
    return NMO_OK;
}

static nmo_status_t edit_plan_parameter_write_options_clone(
    nmo_parameter_write_options_t *dst,
    const nmo_parameter_write_options_t *src)
{
    if (dst == NULL || src == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    *dst = *src;
    return edit_plan_manager_entry_options_clone(
        &dst->manager_entry, &src->manager_entry);
}

static void edit_plan_parameter_write_options_dispose(
    nmo_parameter_write_options_t *options)
{
    if (options == NULL) {
        return;
    }
    edit_plan_manager_entry_options_dispose(&options->manager_entry);
}

nmo_status_t edit_plan_add_node_options_clone(
    nmo_add_node_options_t *dst,
    const nmo_add_node_options_t *src)
{
    if (dst == NULL || src == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    *dst = *src;
    return edit_plan_manager_entry_options_clone(
        &dst->manager_entry, &src->manager_entry);
}

static void edit_plan_add_node_options_dispose(
    nmo_add_node_options_t *options)
{
    if (options == NULL) {
        return;
    }
    edit_plan_manager_entry_options_dispose(&options->manager_entry);
}

nmo_status_t edit_plan_dup_object_ids(
    const nmo_object_id_t *ids,
    size_t count,
    nmo_object_id_t **out_ids)
{
    *out_ids = NULL;
    if (count == 0u) {
        return NMO_OK;
    }
    if (ids == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_object_id_t *copy =
        (nmo_object_id_t *)malloc(count * sizeof(*copy));
    if (copy == NULL) {
        return NMO_ERR_NOMEM;
    }
    memcpy(copy, ids, count * sizeof(*copy));
    *out_ids = copy;
    return NMO_OK;
}

nmo_status_t edit_plan_dup_fold_maps(
    const nmo_behavior_fold_map_t *maps,
    size_t count,
    nmo_behavior_fold_map_t **out_maps)
{
    *out_maps = NULL;
    if (count == 0u) {
        return NMO_OK;
    }
    if (maps == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_behavior_fold_map_t *copy =
        (nmo_behavior_fold_map_t *)calloc(count, sizeof(*copy));
    if (copy == NULL) {
        return NMO_ERR_NOMEM;
    }
    for (size_t i = 0u; i < count; ++i) {
        copy[i] = maps[i];
        if (maps[i].label != NULL) {
            copy[i].label = edit_plan_strdup(maps[i].label);
            if (copy[i].label == NULL) {
                for (size_t j = 0u; j < i; ++j) {
                    free((void *)copy[j].label);
                }
                free(copy);
                return NMO_ERR_NOMEM;
            }
        }
    }
    *out_maps = copy;
    return NMO_OK;
}

static void edit_plan_free_fold_maps(
    nmo_behavior_fold_map_t *maps,
    size_t count)
{
    if (maps == NULL) {
        return;
    }
    for (size_t i = 0u; i < count; ++i) {
        free((void *)maps[i].label);
    }
    free(maps);
}

static void edit_plan_handle_ref_dispose(edit_plan_handle_ref_t *ref)
{
    if (ref == NULL) {
        return;
    }
    free((void *)ref->handle_name);
    memset(ref, 0, sizeof(*ref));
}

static nmo_status_t edit_plan_handle_ref_clone(
    edit_plan_handle_ref_t *dst,
    const edit_plan_handle_ref_t *src)
{
    if (dst == NULL || src == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    *dst = *src;
    dst->handle_name = NULL;
    if (!src->has_ref) {
        dst->operation_index = 0u;
        return NMO_OK;
    }
    if (src->handle_name == NULL || src->handle_name[0] == '\0') {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    char *handle_copy = edit_plan_strdup(src->handle_name);
    if (handle_copy == NULL) {
        return NMO_ERR_NOMEM;
    }
    dst->handle_name = handle_copy;
    return NMO_OK;
}

static nmo_status_t edit_plan_handle_ref_clone_slots(
    const edit_plan_handle_ref_clone_slot_t *slots,
    size_t slot_count)
{
    if (slot_count == 0u) {
        return NMO_OK;
    }
    if (slots == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    for (size_t i = 0u; i < slot_count; ++i) {
        if (slots[i].dst == NULL || slots[i].src == NULL) {
            return NMO_ERR_INVALID_ARGUMENT;
        }
        nmo_status_t st =
            edit_plan_handle_ref_clone(slots[i].dst, slots[i].src);
        if (st != NMO_OK) {
            return st;
        }
    }
    return NMO_OK;
}

nmo_status_t edit_plan_copy_parameter_write_options(
    nmo_parameter_write_options_t *out_options,
    bool *out_has_options,
    const nmo_parameter_write_options_t *options)
{
    if (out_options == NULL || out_has_options == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    *out_has_options = false;
    if (options == NULL) {
        return NMO_OK;
    }
    NMO_RETURN_IF_ERROR(edit_plan_parameter_write_options_clone(
        out_options, options));
    *out_has_options = true;
    return NMO_OK;
}

nmo_status_t edit_plan_copy_bytes(
    const uint8_t *bytes,
    size_t byte_count,
    const uint8_t **out_bytes)
{
    if (out_bytes == NULL || (bytes == NULL && byte_count > 0u)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    *out_bytes = NULL;
    if (byte_count == 0u) {
        return NMO_OK;
    }
    uint8_t *copy = (uint8_t *)malloc(byte_count);
    if (copy == NULL) {
        return NMO_ERR_NOMEM;
    }
    memcpy(copy, bytes, byte_count);
    *out_bytes = copy;
    return NMO_OK;
}

nmo_status_t edit_op_clone_handle_ref_slots_or_dispose(
    nmo_edit_op_t *op,
    const edit_plan_handle_ref_clone_slot_t *slots,
    size_t slot_count)
{
    nmo_status_t st = edit_plan_handle_ref_clone_slots(slots, slot_count);
    if (st != NMO_OK) {
        edit_op_dispose(op);
        return st;
    }
    return NMO_OK;
}

typedef enum edit_op_owned_kind {
    EDIT_OP_OWNED_STRING = 0,
    EDIT_OP_OWNED_HANDLE_REF,
    EDIT_OP_OWNED_PARAM_WRITE_OPTS,
    EDIT_OP_OWNED_ADD_NODE_OPTS,
    EDIT_OP_OWNED_BYTES,
    EDIT_OP_OWNED_OBJECT_IDS,
    EDIT_OP_OWNED_FOLD,
} edit_op_owned_kind_t;

typedef struct edit_op_owned_field {
    edit_op_owned_kind_t kind;
    size_t offset;
    size_t aux_offset;
} edit_op_owned_field_t;

typedef struct edit_op_owned_spec {
    nmo_edit_op_kind_t kind;
    const edit_op_owned_field_t *fields;
    size_t field_count;
} edit_op_owned_spec_t;

#define OWNED_STR(_member) \
    {EDIT_OP_OWNED_STRING, offsetof(nmo_edit_op_t, data._member), 0u}
#define OWNED_REF(_member) \
    {EDIT_OP_OWNED_HANDLE_REF, offsetof(nmo_edit_op_t, data._member), 0u}
#define OWNED_PARAM_OPTS(_opts, _has) \
    {EDIT_OP_OWNED_PARAM_WRITE_OPTS, offsetof(nmo_edit_op_t, data._opts), \
     offsetof(nmo_edit_op_t, data._has)}
#define OWNED_NODE_OPTS(_opts, _has) \
    {EDIT_OP_OWNED_ADD_NODE_OPTS, offsetof(nmo_edit_op_t, data._opts), \
     offsetof(nmo_edit_op_t, data._has)}
#define OWNED_BYTES(_ptr, _count) \
    {EDIT_OP_OWNED_BYTES, offsetof(nmo_edit_op_t, data._ptr), \
     offsetof(nmo_edit_op_t, data._count)}
#define OWNED_IDS(_ptr, _count) \
    {EDIT_OP_OWNED_OBJECT_IDS, offsetof(nmo_edit_op_t, data._ptr), \
     offsetof(nmo_edit_op_t, data._count)}
#define OWNED_FOLD() \
    {EDIT_OP_OWNED_FOLD, 0u, 0u}

static const edit_op_owned_field_t SET_VALUE_OWNED[] = {
    OWNED_STR(set_value.value),
    OWNED_REF(set_value.parameter_ref),
    OWNED_PARAM_OPTS(set_value.options, set_value.has_options),
};
static const edit_op_owned_field_t SET_BYTES_OWNED[] = {
    OWNED_BYTES(set_bytes.bytes, set_bytes.byte_count),
    OWNED_REF(set_bytes.parameter_ref),
    OWNED_PARAM_OPTS(set_bytes.options, set_bytes.has_options),
};
static const edit_op_owned_field_t ADD_NODE_OWNED[] = {
    OWNED_STR(add_node.name),
    OWNED_REF(add_node.parent_ref),
    OWNED_NODE_OPTS(add_node.options, add_node.has_options),
};
static const edit_op_owned_field_t ADD_IO_OWNED[] = {
    OWNED_STR(add_io.name),
    OWNED_REF(add_io.behavior_ref),
};
static const edit_op_owned_field_t RENAME_IO_OWNED[] = {
    OWNED_STR(rename_io.name),
};
static const edit_op_owned_field_t REMOVE_IO_OWNED[] = {
    OWNED_REF(remove_io.io_ref),
};
static const edit_op_owned_field_t ADD_LINK_OWNED[] = {
    OWNED_REF(add_link.from_io_ref),
    OWNED_REF(add_link.to_io_ref),
    OWNED_REF(add_link.parent_ref),
};
static const edit_op_owned_field_t REWIRE_LINK_OWNED[] = {
    OWNED_REF(rewire_link.from_io_ref),
    OWNED_REF(rewire_link.to_io_ref),
};
static const edit_op_owned_field_t ADD_PARAMETER_OWNED[] = {
    OWNED_STR(add_parameter.name),
    OWNED_REF(add_parameter.owner_ref),
};
static const edit_op_owned_field_t CONNECT_PARAMETER_OWNED[] = {
    OWNED_REF(connect_parameter.target_parameter_ref),
    OWNED_REF(connect_parameter.source_parameter_ref),
};
static const edit_op_owned_field_t DISCONNECT_PARAMETER_OWNED[] = {
    OWNED_REF(disconnect_parameter.target_parameter_ref),
};
static const edit_op_owned_field_t REMOVE_PARAMETER_OWNED[] = {
    OWNED_REF(remove_parameter.parameter_ref),
};
static const edit_op_owned_field_t ADD_OPERATION_OWNED[] = {
    OWNED_REF(add_operation.in1_parameter_ref),
    OWNED_REF(add_operation.in2_parameter_ref),
    OWNED_REF(add_operation.out_parameter_ref),
    OWNED_REF(add_operation.parent_ref),
};
static const edit_op_owned_field_t REWIRE_OPERATION_OWNED[] = {
    OWNED_REF(rewire_operation.in1_parameter_ref),
    OWNED_REF(rewire_operation.in2_parameter_ref),
    OWNED_REF(rewire_operation.out_parameter_ref),
};
static const edit_op_owned_field_t DATA_CELL_OWNED[] = {
    OWNED_STR(data_cell.value),
};
static const edit_op_owned_field_t FOLD_OWNED[] = {
    OWNED_FOLD(),
};
static const edit_op_owned_field_t REPLACE_BB_OWNED[] = {
    OWNED_STR(replace_bb.desc.name),
};
static const edit_op_owned_field_t SET_TYPE_OWNED[] = {
    OWNED_REF(set_type.parameter_ref),
};
static const edit_op_owned_field_t COPY_VALUE_OWNED[] = {
    OWNED_REF(copy_value.target_ref),
    OWNED_REF(copy_value.source_ref),
};
static const edit_op_owned_field_t SET_ATTRIBUTES_OWNED[] = {
    OWNED_REF(set_attributes.target_ref),
};
static const edit_op_owned_field_t SET_INTERFACE_OWNED[] = {
    OWNED_REF(set_interface.node_ref),
    OWNED_BYTES(set_interface.layouts, set_interface.layout_size),
    OWNED_IDS(set_interface.labels, set_interface.label_count),
};

#define OWNED_SPEC(_kind, _fields) \
    {(_kind), (_fields), sizeof(_fields) / sizeof((_fields)[0])}

static const edit_op_owned_spec_t EDIT_OP_OWNED_SPECS[] = {
    OWNED_SPEC(NMO_EDIT_OP_SET_PARAMETER_VALUE, SET_VALUE_OWNED),
    OWNED_SPEC(NMO_EDIT_OP_SET_PARAMETER_BYTES, SET_BYTES_OWNED),
    OWNED_SPEC(NMO_EDIT_OP_SET_PARAMETER_SUBCHUNK, SET_BYTES_OWNED),
    OWNED_SPEC(NMO_EDIT_OP_ADD_NODE, ADD_NODE_OWNED),
    OWNED_SPEC(NMO_EDIT_OP_ADD_GRAPH, ADD_NODE_OWNED),
    OWNED_SPEC(NMO_EDIT_OP_ADD_IO, ADD_IO_OWNED),
    OWNED_SPEC(NMO_EDIT_OP_RENAME_IO, RENAME_IO_OWNED),
    OWNED_SPEC(NMO_EDIT_OP_REMOVE_IO, REMOVE_IO_OWNED),
    OWNED_SPEC(NMO_EDIT_OP_ADD_BEHAVIOR_LINK, ADD_LINK_OWNED),
    OWNED_SPEC(NMO_EDIT_OP_REWIRE_BEHAVIOR_LINK, REWIRE_LINK_OWNED),
    OWNED_SPEC(NMO_EDIT_OP_ADD_PARAMETER, ADD_PARAMETER_OWNED),
    OWNED_SPEC(NMO_EDIT_OP_CONNECT_PARAMETER, CONNECT_PARAMETER_OWNED),
    OWNED_SPEC(NMO_EDIT_OP_DISCONNECT_PARAMETER, DISCONNECT_PARAMETER_OWNED),
    OWNED_SPEC(NMO_EDIT_OP_REMOVE_PARAMETER, REMOVE_PARAMETER_OWNED),
    OWNED_SPEC(NMO_EDIT_OP_ADD_OPERATION, ADD_OPERATION_OWNED),
    OWNED_SPEC(NMO_EDIT_OP_REWIRE_OPERATION, REWIRE_OPERATION_OWNED),
    OWNED_SPEC(NMO_EDIT_OP_SET_DATA_CELL, DATA_CELL_OWNED),
    OWNED_SPEC(NMO_EDIT_OP_FOLD, FOLD_OWNED),
    OWNED_SPEC(NMO_EDIT_OP_REPLACE_BB, REPLACE_BB_OWNED),
    OWNED_SPEC(NMO_EDIT_OP_SET_PARAMETER_TYPE, SET_TYPE_OWNED),
    OWNED_SPEC(NMO_EDIT_OP_COPY_PARAMETER_VALUE, COPY_VALUE_OWNED),
    OWNED_SPEC(NMO_EDIT_OP_COPY_ATTRIBUTES, COPY_VALUE_OWNED),
    OWNED_SPEC(NMO_EDIT_OP_COPY_INTERFACE, COPY_VALUE_OWNED),
    OWNED_SPEC(NMO_EDIT_OP_LIST_PARAMETER, COPY_VALUE_OWNED),
    OWNED_SPEC(NMO_EDIT_OP_MOVE_NODE, COPY_VALUE_OWNED),
    OWNED_SPEC(NMO_EDIT_OP_SET_PARAMETER_OBJECT, COPY_VALUE_OWNED),
    OWNED_SPEC(NMO_EDIT_OP_SET_ATTRIBUTES, SET_ATTRIBUTES_OWNED),
    OWNED_SPEC(NMO_EDIT_OP_SET_INTERFACE, SET_INTERFACE_OWNED),
};

#undef OWNED_STR
#undef OWNED_REF
#undef OWNED_PARAM_OPTS
#undef OWNED_NODE_OPTS
#undef OWNED_BYTES
#undef OWNED_IDS
#undef OWNED_FOLD
#undef OWNED_SPEC

static const edit_op_owned_spec_t *edit_op_find_owned_spec(
    nmo_edit_op_kind_t kind)
{
    size_t count = sizeof(EDIT_OP_OWNED_SPECS) / sizeof(EDIT_OP_OWNED_SPECS[0]);
    for (size_t i = 0u; i < count; ++i) {
        if (EDIT_OP_OWNED_SPECS[i].kind == kind) {
            return &EDIT_OP_OWNED_SPECS[i];
        }
    }
    return NULL;
}

static void edit_op_fold_clear(nmo_edit_op_t *op)
{
    op->data.fold.desc.name = NULL;
    op->data.fold.desc.node_ids = NULL;
    op->data.fold.desc.input_maps = NULL;
    op->data.fold.desc.output_maps = NULL;
    op->data.fold.desc.parameter_maps = NULL;
    op->data.fold.node_ids = NULL;
    op->data.fold.input_maps = NULL;
    op->data.fold.output_maps = NULL;
    op->data.fold.parameter_maps = NULL;
}

static void edit_op_fold_dispose(nmo_edit_op_t *op)
{
    free((void *)op->data.fold.desc.name);
    free(op->data.fold.node_ids);
    edit_plan_free_fold_maps(
        op->data.fold.input_maps,
        op->data.fold.desc.input_map_count);
    edit_plan_free_fold_maps(
        op->data.fold.output_maps,
        op->data.fold.desc.output_map_count);
    edit_plan_free_fold_maps(
        op->data.fold.parameter_maps,
        op->data.fold.desc.parameter_map_count);
}

static nmo_status_t edit_op_fold_copy(
    nmo_edit_op_t *dst,
    const nmo_edit_op_t *src)
{
    dst->data.fold.desc = src->data.fold.desc;
    edit_op_fold_clear(dst);
    dst->data.fold.desc.name = edit_plan_strdup(src->data.fold.desc.name);
    if (src->data.fold.desc.name != NULL && dst->data.fold.desc.name == NULL) {
        return NMO_ERR_NOMEM;
    }
    NMO_RETURN_IF_ERROR(edit_plan_dup_object_ids(
        src->data.fold.node_ids,
        src->data.fold.desc.node_count,
        &dst->data.fold.node_ids));
    dst->data.fold.desc.node_ids = dst->data.fold.node_ids;
    NMO_RETURN_IF_ERROR(edit_plan_dup_fold_maps(
        src->data.fold.input_maps,
        src->data.fold.desc.input_map_count,
        &dst->data.fold.input_maps));
    dst->data.fold.desc.input_maps = dst->data.fold.input_maps;
    NMO_RETURN_IF_ERROR(edit_plan_dup_fold_maps(
        src->data.fold.output_maps,
        src->data.fold.desc.output_map_count,
        &dst->data.fold.output_maps));
    dst->data.fold.desc.output_maps = dst->data.fold.output_maps;
    NMO_RETURN_IF_ERROR(edit_plan_dup_fold_maps(
        src->data.fold.parameter_maps,
        src->data.fold.desc.parameter_map_count,
        &dst->data.fold.parameter_maps));
    dst->data.fold.desc.parameter_maps = dst->data.fold.parameter_maps;
    return NMO_OK;
}

static void edit_op_clear_field(nmo_edit_op_t *op,
                                const edit_op_owned_field_t *field)
{
    uint8_t *base = (uint8_t *)op;
    switch (field->kind) {
    case EDIT_OP_OWNED_STRING:
        *(const char **)(base + field->offset) = NULL;
        break;
    case EDIT_OP_OWNED_HANDLE_REF:
        ((edit_plan_handle_ref_t *)(base + field->offset))->handle_name = NULL;
        break;
    case EDIT_OP_OWNED_PARAM_WRITE_OPTS: {
        nmo_parameter_write_options_t *opts =
            (nmo_parameter_write_options_t *)(base + field->offset);
        opts->manager_entry.key = NULL;
        opts->manager_entry.create.category = NULL;
        break;
    }
    case EDIT_OP_OWNED_ADD_NODE_OPTS: {
        nmo_add_node_options_t *opts =
            (nmo_add_node_options_t *)(base + field->offset);
        opts->manager_entry.key = NULL;
        opts->manager_entry.create.category = NULL;
        break;
    }
    case EDIT_OP_OWNED_BYTES:
        *(const uint8_t **)(base + field->offset) = NULL;
        break;
    case EDIT_OP_OWNED_OBJECT_IDS:
        *(nmo_object_id_t **)(base + field->offset) = NULL;
        break;
    case EDIT_OP_OWNED_FOLD:
        edit_op_fold_clear(op);
        break;
    }
}

static void edit_op_dispose_field(nmo_edit_op_t *op,
                                  const edit_op_owned_field_t *field)
{
    uint8_t *base = (uint8_t *)op;
    switch (field->kind) {
    case EDIT_OP_OWNED_STRING: {
        const char **ptr = (const char **)(base + field->offset);
        free((void *)*ptr);
        *ptr = NULL;
        break;
    }
    case EDIT_OP_OWNED_HANDLE_REF:
        edit_plan_handle_ref_dispose(
            (edit_plan_handle_ref_t *)(base + field->offset));
        break;
    case EDIT_OP_OWNED_PARAM_WRITE_OPTS:
        edit_plan_parameter_write_options_dispose(
            (nmo_parameter_write_options_t *)(base + field->offset));
        break;
    case EDIT_OP_OWNED_ADD_NODE_OPTS:
        edit_plan_add_node_options_dispose(
            (nmo_add_node_options_t *)(base + field->offset));
        break;
    case EDIT_OP_OWNED_BYTES: {
        const uint8_t **ptr = (const uint8_t **)(base + field->offset);
        free((void *)*ptr);
        *ptr = NULL;
        break;
    }
    case EDIT_OP_OWNED_OBJECT_IDS: {
        nmo_object_id_t **ptr = (nmo_object_id_t **)(base + field->offset);
        free(*ptr);
        *ptr = NULL;
        break;
    }
    case EDIT_OP_OWNED_FOLD:
        edit_op_fold_dispose(op);
        break;
    }
}

static nmo_status_t edit_op_copy_field(
    nmo_edit_op_t *dst,
    const nmo_edit_op_t *src,
    const edit_op_owned_field_t *field)
{
    uint8_t *dst_base = (uint8_t *)dst;
    const uint8_t *src_base = (const uint8_t *)src;
    switch (field->kind) {
    case EDIT_OP_OWNED_STRING: {
        const char *src_val = *(const char *const *)(src_base + field->offset);
        if (src_val == NULL) {
            return NMO_OK;
        }
        char *copy = edit_plan_strdup(src_val);
        if (copy == NULL) {
            return NMO_ERR_NOMEM;
        }
        *(const char **)(dst_base + field->offset) = copy;
        return NMO_OK;
    }
    case EDIT_OP_OWNED_HANDLE_REF:
        return edit_plan_handle_ref_clone(
            (edit_plan_handle_ref_t *)(dst_base + field->offset),
            (const edit_plan_handle_ref_t *)(src_base + field->offset));
    case EDIT_OP_OWNED_PARAM_WRITE_OPTS: {
        if (!*(const bool *)(src_base + field->aux_offset)) {
            return NMO_OK;
        }
        return edit_plan_parameter_write_options_clone(
            (nmo_parameter_write_options_t *)(dst_base + field->offset),
            (const nmo_parameter_write_options_t *)(src_base + field->offset));
    }
    case EDIT_OP_OWNED_ADD_NODE_OPTS: {
        if (!*(const bool *)(src_base + field->aux_offset)) {
            return NMO_OK;
        }
        return edit_plan_add_node_options_clone(
            (nmo_add_node_options_t *)(dst_base + field->offset),
            (const nmo_add_node_options_t *)(src_base + field->offset));
    }
    case EDIT_OP_OWNED_BYTES:
        return edit_plan_copy_bytes(
            *(const uint8_t *const *)(src_base + field->offset),
            *(const size_t *)(src_base + field->aux_offset),
            (const uint8_t **)(dst_base + field->offset));
    case EDIT_OP_OWNED_OBJECT_IDS:
        return edit_plan_dup_object_ids(
            *(nmo_object_id_t *const *)(src_base + field->offset),
            *(const size_t *)(src_base + field->aux_offset),
            (nmo_object_id_t **)(dst_base + field->offset));
    case EDIT_OP_OWNED_FOLD:
        return edit_op_fold_copy(dst, src);
    }
    return NMO_ERR_INVALID_ARGUMENT;
}

void edit_op_dispose(nmo_edit_op_t *op)
{
    if (op == NULL) {
        return;
    }
    const edit_op_owned_spec_t *spec = edit_op_find_owned_spec(op->kind);
    if (spec != NULL) {
        for (size_t i = 0u; i < spec->field_count; ++i) {
            edit_op_dispose_field(op, &spec->fields[i]);
        }
    }
    memset(op, 0, sizeof(*op));
}

nmo_status_t edit_op_copy(
    nmo_edit_op_t *dst,
    const nmo_edit_op_t *src)
{
    if (dst == NULL || src == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    memset(dst, 0, sizeof(*dst));
    *dst = *src;
    const edit_op_owned_spec_t *spec = edit_op_find_owned_spec(src->kind);
    if (spec == NULL) {
        return NMO_OK;
    }
    for (size_t i = 0u; i < spec->field_count; ++i) {
        edit_op_clear_field(dst, &spec->fields[i]);
    }
    for (size_t i = 0u; i < spec->field_count; ++i) {
        nmo_status_t st = edit_op_copy_field(dst, src, &spec->fields[i]);
        if (st != NMO_OK) {
            edit_op_dispose(dst);
            return st;
        }
    }
    return NMO_OK;
}
