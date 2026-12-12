#include "edit_plan_json_internal.h"

_Static_assert(sizeof(nmo_object_id_t) == sizeof(uint32_t),
               "edit op id fields are stored as uint32");
_Static_assert(sizeof(nmo_script_edit_io_kind_t) == sizeof(int) &&
                   sizeof(nmo_script_edit_parameter_kind_t) == sizeof(int) &&
                   sizeof(nmo_script_edit_interface_mode_t) == sizeof(int) &&
                   sizeof(nmo_behavior_fold_interface_mode_t) == sizeof(int) &&
                   sizeof(nmo_script_edit_attributes_kind_t) == sizeof(int),
               "edit op enum fields are stored as int");

static const edit_op_json_enum_name_t IO_KIND_NAMES[] = {
    {"input", NMO_SCRIPT_EDIT_IO_INPUT},
    {"output", NMO_SCRIPT_EDIT_IO_OUTPUT},
    {"in", NMO_SCRIPT_EDIT_IO_INPUT},
    {"out", NMO_SCRIPT_EDIT_IO_OUTPUT},
    {NULL, 0},
};

static const edit_op_json_enum_name_t PARAMETER_KIND_NAMES[] = {
    {"in", NMO_SCRIPT_EDIT_PARAM_IN},
    {"out", NMO_SCRIPT_EDIT_PARAM_OUT},
    {"local", NMO_SCRIPT_EDIT_PARAM_LOCAL},
    {"shared", NMO_SCRIPT_EDIT_PARAM_SHARED},
    {"setting", NMO_SCRIPT_EDIT_PARAM_SETTING},
    {"this", NMO_SCRIPT_EDIT_PARAM_THIS},
    {"target", NMO_SCRIPT_EDIT_PARAM_TARGET},
    {"input", NMO_SCRIPT_EDIT_PARAM_IN},
    {"output", NMO_SCRIPT_EDIT_PARAM_OUT},
    {NULL, 0},
};

static const edit_op_json_enum_name_t INTERFACE_MODE_NAMES[] = {
    {"preserve", NMO_SCRIPT_EDIT_INTERFACE_PRESERVE},
    {"canonicalize", NMO_SCRIPT_EDIT_INTERFACE_CANONICALIZE},
    {"remove", NMO_SCRIPT_EDIT_INTERFACE_REMOVE},
    {NULL, 0},
};

static const edit_op_json_enum_name_t FOLD_INTERFACE_MODE_NAMES[] = {
    {"preserve", NMO_BEHAVIOR_FOLD_INTERFACE_PRESERVE},
    {"canonicalize", NMO_BEHAVIOR_FOLD_INTERFACE_CANONICALIZE},
    {"remove", NMO_BEHAVIOR_FOLD_INTERFACE_REMOVE},
    {NULL, 0},
};

static const edit_op_json_enum_name_t ATTRIBUTES_KIND_NAMES[] = {
    {"behavior", NMO_SCRIPT_EDIT_ATTRIBUTES_BEHAVIOR},
    {"io", NMO_SCRIPT_EDIT_ATTRIBUTES_IO},
    {"input", NMO_SCRIPT_EDIT_ATTRIBUTES_INPUT},
    {NULL, 0},
};

#define OP_DATA(_member) offsetof(nmo_edit_op_t, data._member)
#define OP_PRIMARY_ID offsetof(nmo_edit_op_t, primary_id)
#define OP_FIELD(_key, _type, _member) \
    {.key = (_key), .type = EDIT_OP_JSON_##_type, .offset = OP_DATA(_member)}
#define OP_ENUM(_key, _type, _member, _names) \
    {.key = (_key), .type = EDIT_OP_JSON_##_type, .offset = OP_DATA(_member), \
     .names = (_names)}
#define OP_COUNTED(_key, _type, _member, _count_member) \
    {.key = (_key), .type = EDIT_OP_JSON_##_type, .offset = OP_DATA(_member), \
     .aux_offset = OP_DATA(_count_member)}
#define OP_FOLD_MAPS(_key, _member, _count_member, _map_kind) \
    {.key = (_key), .type = EDIT_OP_JSON_FOLD_MAPS, .offset = OP_DATA(_member), \
     .aux_offset = OP_DATA(_count_member), .map_kind = (_map_kind)}
#define OP_OPTION(_key, _type, _member, _has_member) \
    {.key = (_key), .type = EDIT_OP_JSON_##_type, .offset = OP_DATA(_member), \
     .presence_offset = OP_DATA(_has_member)}
#define OP_REF(_type, _prefix, _id_key, _id_offset, _ref_member) \
    {.key = (_id_key), .type = EDIT_OP_JSON_##_type, .offset = (_id_offset), \
     .operation_key = _prefix "_operation", .handle_key = _prefix "_handle", \
     .aux_offset = OP_DATA(_ref_member)}
#define OP_SLOT_REF(_prefix, _id_member, _ref_member, _flags_member, _mask) \
    {.key = _prefix "_id", .type = EDIT_OP_JSON_OPT_REF, .offset = OP_DATA(_id_member), \
     .operation_key = _prefix "_operation", .handle_key = _prefix "_handle", \
     .aux_offset = OP_DATA(_ref_member), \
     .presence_offset = OP_DATA(_flags_member), .presence_mask = (_mask)}

static const nmo_edit_handle_ref_t *edit_op_ref_or_null(
    const nmo_edit_handle_ref_t *ref)
{
    return ref->has_ref ? ref : NULL;
}

static const edit_op_json_field_t SET_PARAMETER_VALUE_FIELDS[] = {
    OP_REF(REF, "parameter", "parameter_id", OP_PRIMARY_ID,
           set_value.parameter_ref),
    OP_FIELD("value", STRING, set_value.value),
    OP_OPTION("resize", OPT_BOOL, set_value.options.resize,
              set_value.has_options),
    OP_OPTION("manager_entry", MANAGER_ENTRY,
              set_value.options.manager_entry, set_value.has_options),
};

static nmo_status_t build_set_parameter_value(nmo_edit_plan_t *plan,
                                              const nmo_edit_op_t *op)
{
    return nmo_edit_plan_add_set_parameter_value(
        plan, op->primary_id,
        edit_op_ref_or_null(&op->data.set_value.parameter_ref),
        op->data.set_value.value,
        op->data.set_value.has_options ? &op->data.set_value.options : NULL);
}

static const edit_op_json_field_t SET_PARAMETER_TYPE_FIELDS[] = {
    OP_REF(REF, "parameter", "parameter_id", OP_PRIMARY_ID,
           set_type.parameter_ref),
    OP_FIELD("type_guid", GUID, set_type.type_guid),
};

static nmo_status_t build_set_parameter_type(nmo_edit_plan_t *plan,
                                             const nmo_edit_op_t *op)
{
    return nmo_edit_plan_add_set_parameter_type(
        plan, op->primary_id, edit_op_ref_or_null(&op->data.set_type.parameter_ref),
        op->data.set_type.type_guid);
}

static const edit_op_json_field_t COPY_PARAMETER_VALUE_FIELDS[] = {
    OP_REF(REF, "target", "target_id", OP_PRIMARY_ID, copy_value.target_ref),
    OP_REF(REF, "source", "source_id", OP_DATA(copy_value.source_id), copy_value.source_ref),
};

static const edit_op_json_field_t LIST_PARAMETER_FIELDS[] = {
    OP_REF(REF, "behavior", "behavior_id", OP_PRIMARY_ID, copy_value.target_ref),
    OP_REF(REF, "parameter", "parameter_id", OP_DATA(copy_value.source_id), copy_value.source_ref),
};

static const edit_op_json_field_t MOVE_NODE_FIELDS[] = {
    OP_REF(REF, "node", "node_id", OP_PRIMARY_ID, copy_value.target_ref),
    OP_REF(REF, "before", "before_id", OP_DATA(copy_value.source_id), copy_value.source_ref),
};

static const edit_op_json_field_t SET_PARAMETER_OBJECT_FIELDS[] = {
    OP_REF(REF, "parameter", "parameter_id", OP_PRIMARY_ID, copy_value.target_ref),
    OP_REF(REF, "object", "object_id", OP_DATA(copy_value.source_id), copy_value.source_ref),
};

static nmo_status_t build_set_parameter_object(nmo_edit_plan_t *plan, const nmo_edit_op_t *op)
{
    return nmo_edit_plan_add_set_parameter_object(
        plan, op->primary_id, edit_op_ref_or_null(&op->data.copy_value.target_ref),
        op->data.copy_value.source_id, edit_op_ref_or_null(&op->data.copy_value.source_ref));
}

static nmo_status_t build_move_node(nmo_edit_plan_t *plan, const nmo_edit_op_t *op)
{
    return nmo_edit_plan_add_move_node(
        plan, op->primary_id, edit_op_ref_or_null(&op->data.copy_value.target_ref),
        op->data.copy_value.source_id, edit_op_ref_or_null(&op->data.copy_value.source_ref));
}

static nmo_status_t build_list_parameter(nmo_edit_plan_t *plan, const nmo_edit_op_t *op)
{
    return nmo_edit_plan_add_list_parameter(
        plan, op->primary_id, edit_op_ref_or_null(&op->data.copy_value.target_ref),
        op->data.copy_value.source_id, edit_op_ref_or_null(&op->data.copy_value.source_ref));
}

static nmo_status_t build_copy_interface(nmo_edit_plan_t *plan, const nmo_edit_op_t *op)
{
    return nmo_edit_plan_add_copy_interface(
        plan, op->primary_id, edit_op_ref_or_null(&op->data.copy_value.target_ref),
        op->data.copy_value.source_id, edit_op_ref_or_null(&op->data.copy_value.source_ref));
}

static nmo_status_t build_copy_attributes(nmo_edit_plan_t *plan, const nmo_edit_op_t *op)
{
    return nmo_edit_plan_add_copy_attributes(
        plan, op->primary_id, edit_op_ref_or_null(&op->data.copy_value.target_ref),
        op->data.copy_value.source_id, edit_op_ref_or_null(&op->data.copy_value.source_ref));
}

static nmo_status_t build_copy_parameter_value(nmo_edit_plan_t *plan, const nmo_edit_op_t *op)
{
    return nmo_edit_plan_add_copy_parameter_value(
        plan, op->primary_id, edit_op_ref_or_null(&op->data.copy_value.target_ref),
        op->data.copy_value.source_id, edit_op_ref_or_null(&op->data.copy_value.source_ref));
}

static const edit_op_json_field_t SET_PARAMETER_BYTES_FIELDS[] = {
    OP_REF(REF, "parameter", "parameter_id", OP_PRIMARY_ID,
           set_bytes.parameter_ref),
    OP_COUNTED("hex", HEX, set_bytes.bytes, set_bytes.byte_count),
    OP_OPTION("resize", OPT_BOOL, set_bytes.options.resize,
              set_bytes.has_options),
};

static nmo_status_t build_set_parameter_bytes(nmo_edit_plan_t *plan,
                                              const nmo_edit_op_t *op)
{
    return nmo_edit_plan_add_set_parameter_bytes(
        plan, op->primary_id,
        edit_op_ref_or_null(&op->data.set_bytes.parameter_ref),
        op->data.set_bytes.bytes, op->data.set_bytes.byte_count,
        op->data.set_bytes.has_options ? &op->data.set_bytes.options : NULL);
}

static const edit_op_json_field_t SET_PARAMETER_SUBCHUNK_FIELDS[] = {
    OP_REF(REF, "parameter", "parameter_id", OP_PRIMARY_ID, set_bytes.parameter_ref),
    OP_COUNTED("hex", HEX, set_bytes.bytes, set_bytes.byte_count),
};

static nmo_status_t build_set_parameter_subchunk(nmo_edit_plan_t *plan, const nmo_edit_op_t *op)
{
    return nmo_edit_plan_add_set_parameter_subchunk(
        plan, op->primary_id, edit_op_ref_or_null(&op->data.set_bytes.parameter_ref),
        op->data.set_bytes.bytes, op->data.set_bytes.byte_count);
}

static const edit_op_json_field_t SET_ATTRIBUTES_FIELDS[] = {
    OP_REF(REF, "target", "target_id", OP_PRIMARY_ID, set_attributes.target_ref),
    OP_ENUM("kind", ENUM, set_attributes.attributes.kind, ATTRIBUTES_KIND_NAMES),
    OP_FIELD("flags", OPT_U32, set_attributes.attributes.flags),
    OP_FIELD("priority", OPT_U32, set_attributes.attributes.priority),
    OP_FIELD("compatible_class", OPT_U32, set_attributes.attributes.compatible_class_id),
    OP_FIELD("block_version", OPT_U32, set_attributes.attributes.block_version),
    OP_FIELD("runtime_flags", OPT_U32, set_attributes.attributes.runtime_flags),
    OP_FIELD("activity_flags", OPT_U32, set_attributes.attributes.single_activity_flags),
    OP_FIELD("has_activity", OPT_BOOL, set_attributes.attributes.has_single_activity),
    OP_FIELD("active", OPT_BOOL, set_attributes.attributes.active),
    OP_FIELD("disabled", OPT_BOOL, set_attributes.attributes.disabled),
};

static nmo_status_t build_set_attributes(nmo_edit_plan_t *plan, const nmo_edit_op_t *op)
{
    return nmo_edit_plan_add_set_attributes(
        plan, op->primary_id, edit_op_ref_or_null(&op->data.set_attributes.target_ref),
        &op->data.set_attributes.attributes);
}

static const edit_op_json_field_t SET_INTERFACE_FIELDS[] = {
    OP_REF(REF, "node", "node_id", OP_PRIMARY_ID, set_interface.node_ref),
    OP_COUNTED("layouts", HEX, set_interface.layouts, set_interface.layout_size),
    OP_COUNTED("labels", ID_ARRAY, set_interface.labels, set_interface.label_count),
};

static nmo_status_t build_set_interface(nmo_edit_plan_t *plan, const nmo_edit_op_t *op)
{
    return nmo_edit_plan_add_set_interface(
        plan, op->primary_id, edit_op_ref_or_null(&op->data.set_interface.node_ref),
        op->data.set_interface.layouts, op->data.set_interface.layout_size,
        op->data.set_interface.labels, op->data.set_interface.label_count);
}

static const edit_op_json_field_t ADD_NODE_FIELDS[] = {
    OP_REF(REF, "behavior", "behavior_id", OP_DATA(add_node.parent_behavior_id),
           add_node.parent_ref),
    OP_FIELD("guid", GUID, add_node.bb_guid),
    OP_FIELD("name", OPT_STRING, add_node.name),
    OP_OPTION("manager_entry", MANAGER_ENTRY,
              add_node.options.manager_entry, add_node.has_options),
    OP_OPTION("no_defaults", OPT_BOOL, add_node.options.no_defaults, add_node.has_options),
    OP_OPTION("plain_settings", OPT_BOOL, add_node.options.plain_settings, add_node.has_options),
    OP_OPTION("exact_structure", OPT_BOOL, add_node.options.exact_structure, add_node.has_options),
};

static nmo_status_t build_add_node(nmo_edit_plan_t *plan,
                                   const nmo_edit_op_t *op)
{
    return nmo_edit_plan_add_node_in(
        plan, op->data.add_node.parent_behavior_id,
        edit_op_ref_or_null(&op->data.add_node.parent_ref), op->data.add_node.bb_guid,
        op->data.add_node.name,
        op->data.add_node.has_options ? &op->data.add_node.options : NULL);
}

static const edit_op_json_field_t ADD_GRAPH_FIELDS[] = {
    OP_REF(OPT_REF, "behavior", "behavior_id", OP_DATA(add_node.parent_behavior_id),
           add_node.parent_ref),
    OP_FIELD("name", OPT_STRING, add_node.name),
};

static nmo_status_t build_add_graph(nmo_edit_plan_t *plan, const nmo_edit_op_t *op)
{
    return nmo_edit_plan_add_graph(plan, op->data.add_node.parent_behavior_id,
                                   edit_op_ref_or_null(&op->data.add_node.parent_ref),
                                   op->data.add_node.name);
}

static const edit_op_json_field_t REMOVE_NODE_FIELDS[] = {
    OP_FIELD("parent_id", U32, remove_node.parent_behavior_id),
    OP_FIELD("node_id", ID, remove_node.node_id),
    OP_FIELD("delete_flags", OPT_U32, remove_node.delete_flags),
};

static nmo_status_t build_remove_node(nmo_edit_plan_t *plan,
                                      const nmo_edit_op_t *op)
{
    return nmo_edit_plan_add_remove_node(
        plan, op->data.remove_node.parent_behavior_id,
        op->data.remove_node.node_id, op->data.remove_node.delete_flags);
}

static const edit_op_json_field_t ADD_IO_FIELDS[] = {
    OP_REF(REF, "behavior", "behavior_id", OP_DATA(add_io.behavior_id), add_io.behavior_ref),
    OP_ENUM("kind", ENUM, add_io.kind, IO_KIND_NAMES),
    OP_FIELD("name", STRING, add_io.name),
};

static nmo_status_t build_add_io(nmo_edit_plan_t *plan,
                                 const nmo_edit_op_t *op)
{
    return nmo_edit_plan_add_io_ex(plan, op->data.add_io.behavior_id,
                                   edit_op_ref_or_null(&op->data.add_io.behavior_ref),
                                   op->data.add_io.kind, op->data.add_io.name);
}

static const edit_op_json_field_t RENAME_IO_FIELDS[] = {
    OP_FIELD("io_id", ID, rename_io.io_id),
    OP_FIELD("name", STRING, rename_io.name),
};

static nmo_status_t build_rename_io(nmo_edit_plan_t *plan,
                                    const nmo_edit_op_t *op)
{
    return nmo_edit_plan_add_rename_io(plan, op->data.rename_io.io_id,
                                       op->data.rename_io.name);
}

static const edit_op_json_field_t REMOVE_IO_FIELDS[] = {
    OP_REF(REF, "io", "io_id", OP_DATA(remove_io.io_id), remove_io.io_ref),
    OP_FIELD("detach_links", OPT_BOOL, remove_io.detach_links),
};

static nmo_status_t build_remove_io(nmo_edit_plan_t *plan,
                                    const nmo_edit_op_t *op)
{
    return nmo_edit_plan_add_remove_io_ex(plan, op->data.remove_io.io_id,
                                          edit_op_ref_or_null(&op->data.remove_io.io_ref),
                                          op->data.remove_io.detach_links);
}

static const edit_op_json_field_t ADD_BEHAVIOR_LINK_FIELDS[] = {
    OP_REF(REF, "parent", "parent_id", OP_DATA(add_link.parent_behavior_id),
           add_link.parent_ref),
    OP_REF(REF, "from", "from_io_id", OP_DATA(add_link.from_io_id),
           add_link.from_io_ref),
    OP_REF(REF, "to", "to_io_id", OP_DATA(add_link.to_io_id),
           add_link.to_io_ref),
    OP_FIELD("activation_delay", OPT_U32, add_link.activation_delay),
};

static nmo_status_t build_add_behavior_link(nmo_edit_plan_t *plan,
                                            const nmo_edit_op_t *op)
{
    return nmo_edit_plan_add_behavior_link_ex(
        plan, op->data.add_link.parent_behavior_id,
        edit_op_ref_or_null(&op->data.add_link.parent_ref),
        op->data.add_link.from_io_id,
        edit_op_ref_or_null(&op->data.add_link.from_io_ref),
        op->data.add_link.to_io_id,
        edit_op_ref_or_null(&op->data.add_link.to_io_ref),
        op->data.add_link.activation_delay);
}

static const edit_op_json_field_t REWIRE_LINK_FIELDS[] = {
    OP_FIELD("link_id", ID, rewire_link.link_id),
    OP_REF(OPT_REF, "from", "from_io_id", OP_DATA(rewire_link.from_io_id), rewire_link.from_io_ref),
    OP_REF(OPT_REF, "to", "to_io_id", OP_DATA(rewire_link.to_io_id), rewire_link.to_io_ref),
};

static nmo_status_t build_rewire_link(nmo_edit_plan_t *plan,
                                      const nmo_edit_op_t *op)
{
    return nmo_edit_plan_add_rewire_behavior_link_ex(
        plan, op->data.rewire_link.link_id, op->data.rewire_link.from_io_id,
        edit_op_ref_or_null(&op->data.rewire_link.from_io_ref), op->data.rewire_link.to_io_id,
        edit_op_ref_or_null(&op->data.rewire_link.to_io_ref));
}

static const edit_op_json_field_t SET_LINK_DELAY_FIELDS[] = {
    OP_FIELD("link_id", ID, set_link_delay.link_id),
    OP_FIELD("activation_delay", U32, set_link_delay.activation_delay),
};

static nmo_status_t build_set_link_delay(nmo_edit_plan_t *plan,
                                         const nmo_edit_op_t *op)
{
    return nmo_edit_plan_add_set_behavior_link_delay(
        plan, op->data.set_link_delay.link_id,
        op->data.set_link_delay.activation_delay);
}

static const edit_op_json_field_t REMOVE_LINK_FIELDS[] = {
    OP_FIELD("parent_id", ID, remove_link.parent_behavior_id),
    OP_FIELD("link_id", ID, remove_link.link_id),
};

static nmo_status_t build_remove_link(nmo_edit_plan_t *plan,
                                      const nmo_edit_op_t *op)
{
    return nmo_edit_plan_add_remove_behavior_link(
        plan, op->data.remove_link.parent_behavior_id,
        op->data.remove_link.link_id);
}

static const edit_op_json_field_t ADD_PARAMETER_FIELDS[] = {
    OP_REF(REF, "owner", "owner_id", OP_DATA(add_parameter.owner_behavior_id),
           add_parameter.owner_ref),
    OP_ENUM("kind", ENUM, add_parameter.kind, PARAMETER_KIND_NAMES),
    OP_FIELD("type_guid", OPT_GUID, add_parameter.type_guid),
    OP_FIELD("name", STRING, add_parameter.name),
};

static nmo_status_t build_add_parameter(nmo_edit_plan_t *plan,
                                        const nmo_edit_op_t *op)
{
    return nmo_edit_plan_add_parameter_ex(
        plan, op->data.add_parameter.owner_behavior_id,
        edit_op_ref_or_null(&op->data.add_parameter.owner_ref),
        op->data.add_parameter.kind, op->data.add_parameter.type_guid,
        op->data.add_parameter.name);
}

static const edit_op_json_field_t CONNECT_PARAMETER_FIELDS[] = {
    OP_REF(REF, "source", "source_id",
           OP_DATA(connect_parameter.source_parameter_id),
           connect_parameter.source_parameter_ref),
    OP_REF(REF, "target", "target_id",
           OP_DATA(connect_parameter.target_parameter_id),
           connect_parameter.target_parameter_ref),
};

static nmo_status_t build_connect_parameter(nmo_edit_plan_t *plan,
                                            const nmo_edit_op_t *op)
{
    return nmo_edit_plan_add_connect_parameter_ex(
        plan, op->data.connect_parameter.source_parameter_id,
        edit_op_ref_or_null(&op->data.connect_parameter.source_parameter_ref),
        op->data.connect_parameter.target_parameter_id,
        edit_op_ref_or_null(&op->data.connect_parameter.target_parameter_ref));
}

static const edit_op_json_field_t DISCONNECT_PARAMETER_FIELDS[] = {
    OP_REF(REF, "target", "target_id", OP_DATA(disconnect_parameter.target_parameter_id),
           disconnect_parameter.target_parameter_ref),
};

static nmo_status_t build_disconnect_parameter(nmo_edit_plan_t *plan,
                                               const nmo_edit_op_t *op)
{
    return nmo_edit_plan_add_disconnect_parameter_ex(
        plan, op->data.disconnect_parameter.target_parameter_id,
        edit_op_ref_or_null(&op->data.disconnect_parameter.target_parameter_ref));
}

static const edit_op_json_field_t REMOVE_PARAMETER_FIELDS[] = {
    OP_REF(REF, "parameter", "parameter_id", OP_DATA(remove_parameter.parameter_id),
           remove_parameter.parameter_ref),
    OP_FIELD("detach", OPT_BOOL, remove_parameter.detach),
};

static nmo_status_t build_remove_parameter(nmo_edit_plan_t *plan,
                                           const nmo_edit_op_t *op)
{
    return nmo_edit_plan_add_remove_parameter_ex(
        plan, op->data.remove_parameter.parameter_id,
        edit_op_ref_or_null(&op->data.remove_parameter.parameter_ref),
        op->data.remove_parameter.detach);
}

static const edit_op_json_field_t ADD_OPERATION_FIELDS[] = {
    OP_REF(REF, "parent", "parent_id", OP_DATA(add_operation.parent_behavior_id),
           add_operation.parent_ref),
    OP_FIELD("operation_guid", GUID, add_operation.operation_guid),
    OP_FIELD("result_type_guid", OPT_GUID, add_operation.result_type_guid),
    OP_FIELD("in1_type_guid", OPT_GUID, add_operation.in1_type_guid),
    OP_FIELD("in2_type_guid", OPT_GUID, add_operation.in2_type_guid),
    OP_REF(OPT_REF, "in1", "in1_id", OP_DATA(add_operation.in1_parameter_id),
           add_operation.in1_parameter_ref),
    OP_REF(OPT_REF, "in2", "in2_id", OP_DATA(add_operation.in2_parameter_id),
           add_operation.in2_parameter_ref),
    OP_REF(OPT_REF, "out", "out_id", OP_DATA(add_operation.out_parameter_id),
           add_operation.out_parameter_ref),
};

static nmo_status_t build_add_operation(nmo_edit_plan_t *plan,
                                        const nmo_edit_op_t *op)
{
    return nmo_edit_plan_add_operation_ex(
        plan, op->data.add_operation.parent_behavior_id,
        edit_op_ref_or_null(&op->data.add_operation.parent_ref),
        op->data.add_operation.operation_guid,
        op->data.add_operation.result_type_guid,
        op->data.add_operation.in1_type_guid,
        op->data.add_operation.in2_type_guid,
        op->data.add_operation.in1_parameter_id,
        edit_op_ref_or_null(&op->data.add_operation.in1_parameter_ref),
        op->data.add_operation.in2_parameter_id,
        edit_op_ref_or_null(&op->data.add_operation.in2_parameter_ref),
        op->data.add_operation.out_parameter_id,
        edit_op_ref_or_null(&op->data.add_operation.out_parameter_ref));
}

static const edit_op_json_field_t REWIRE_OPERATION_FIELDS[] = {
    OP_FIELD("operation_id", ID, rewire_operation.operation_id),
    OP_SLOT_REF("in1", rewire_operation.in1_parameter_id,
                rewire_operation.in1_parameter_ref,
                rewire_operation.slot_flags, NMO_SCRIPT_EDIT_OP_SLOT_IN1),
    OP_SLOT_REF("in2", rewire_operation.in2_parameter_id,
                rewire_operation.in2_parameter_ref,
                rewire_operation.slot_flags, NMO_SCRIPT_EDIT_OP_SLOT_IN2),
    OP_SLOT_REF("out", rewire_operation.out_parameter_id,
                rewire_operation.out_parameter_ref,
                rewire_operation.slot_flags, NMO_SCRIPT_EDIT_OP_SLOT_OUT),
};

static nmo_status_t build_rewire_operation(nmo_edit_plan_t *plan,
                                           const nmo_edit_op_t *op)
{
    if (op->data.rewire_operation.slot_flags == 0u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                         "rewire_operation requires in1_id, in1_operation, in2_id, in2_operation, out_id, or out_operation");
    }
    return nmo_edit_plan_add_rewire_operation(
        plan, op->data.rewire_operation.operation_id,
        op->data.rewire_operation.slot_flags,
        op->data.rewire_operation.in1_parameter_id,
        edit_op_ref_or_null(&op->data.rewire_operation.in1_parameter_ref),
        op->data.rewire_operation.in2_parameter_id,
        edit_op_ref_or_null(&op->data.rewire_operation.in2_parameter_ref),
        op->data.rewire_operation.out_parameter_id,
        edit_op_ref_or_null(&op->data.rewire_operation.out_parameter_ref));
}

static const edit_op_json_field_t REMOVE_OPERATION_FIELDS[] = {
    OP_FIELD("operation_id", ID, remove_operation.operation_id),
};

static nmo_status_t build_remove_operation(nmo_edit_plan_t *plan,
                                           const nmo_edit_op_t *op)
{
    return nmo_edit_plan_add_remove_operation(
        plan, op->data.remove_operation.operation_id);
}

static const edit_op_json_field_t INTERFACE_POLICY_FIELDS[] = {
    OP_FIELD("behavior_id", ID, interface_policy.behavior_id),
    OP_ENUM("mode", ENUM, interface_policy.mode, INTERFACE_MODE_NAMES),
};

static nmo_status_t build_interface_policy(nmo_edit_plan_t *plan,
                                           const nmo_edit_op_t *op)
{
    return nmo_edit_plan_add_interface_policy(
        plan, op->data.interface_policy.behavior_id,
        op->data.interface_policy.mode);
}

static const edit_op_json_field_t SET_DATA_CELL_FIELDS[] = {
    OP_FIELD("dataarray_id", ID, data_cell.dataarray_id),
    OP_FIELD("row", U32, data_cell.row),
    OP_FIELD("col", U32, data_cell.col),
    OP_FIELD("value", STRING, data_cell.value),
};

static nmo_status_t build_set_data_cell(nmo_edit_plan_t *plan,
                                        const nmo_edit_op_t *op)
{
    return nmo_edit_plan_add_data_cell(
        plan, op->data.data_cell.dataarray_id, op->data.data_cell.row,
        op->data.data_cell.col, op->data.data_cell.value);
}

static const edit_op_json_field_t FOLD_FIELDS[] = {
    OP_FIELD("parent_id", ID, fold.desc.parent_id),
    OP_COUNTED("nodes", ID_ARRAY, fold.desc.node_ids, fold.desc.node_count),
    OP_FIELD("anchor_id", ID, fold.desc.anchor_id),
    OP_FIELD("guid", GUID, fold.desc.block_guid),
    OP_FIELD("name", STRING, fold.desc.name),
    OP_FIELD("version", OPT_U32, fold.desc.block_version),
    OP_FIELD("preserve_boundary", OPT_BOOL, fold.desc.preserve_boundary),
    OP_FIELD("preserve_links", OPT_BOOL, fold.desc.preserve_links),
    OP_FIELD("preserve_params", OPT_BOOL, fold.desc.preserve_params),
    OP_FIELD("expand_ports", OPT_BOOL, fold.desc.expand_ports),
    OP_ENUM("interface", OPT_ENUM, fold.desc.interface_mode,
            FOLD_INTERFACE_MODE_NAMES),
    OP_FOLD_MAPS("inputs", fold.desc.input_maps, fold.desc.input_map_count,
                 NMO_BEHAVIOR_FOLD_MAP_INPUT),
    OP_FOLD_MAPS("outputs", fold.desc.output_maps, fold.desc.output_map_count,
                 NMO_BEHAVIOR_FOLD_MAP_OUTPUT),
    OP_FOLD_MAPS("parameters", fold.desc.parameter_maps,
                 fold.desc.parameter_map_count,
                 NMO_BEHAVIOR_FOLD_MAP_PARAMETER),
};

static nmo_status_t build_fold(nmo_edit_plan_t *plan,
                               const nmo_edit_op_t *op)
{
    return nmo_edit_plan_add_fold(plan, &op->data.fold.desc);
}

static const edit_op_json_field_t REPLACE_BB_FIELDS[] = {
    OP_FIELD("behavior_id", ID, replace_bb.desc.behavior_id),
    OP_FIELD("name", STRING, replace_bb.desc.name),
    OP_FIELD("guid", GUID, replace_bb.desc.block_guid),
    OP_FIELD("version", OPT_U32, replace_bb.desc.block_version),
    OP_FIELD("preserve_links", OPT_BOOL, replace_bb.desc.preserve_links),
    OP_FIELD("preserve_params", OPT_BOOL, replace_bb.desc.preserve_params),
};

static nmo_status_t build_replace_bb(nmo_edit_plan_t *plan,
                                     const nmo_edit_op_t *op)
{
    return nmo_edit_plan_add_replace_bb(plan, &op->data.replace_bb.desc);
}

#undef OP_DATA
#undef OP_PRIMARY_ID
#undef OP_FIELD
#undef OP_ENUM
#undef OP_COUNTED
#undef OP_FOLD_MAPS
#undef OP_OPTION
#undef OP_REF
#undef OP_SLOT_REF

#define OP_CODEC(_kind, _fields, _build) \
    {(_kind), (_fields), sizeof(_fields) / sizeof((_fields)[0]), (_build)}

static const edit_op_json_codec_t EDIT_OP_JSON_CODECS[] = {
    OP_CODEC(NMO_EDIT_OP_SET_PARAMETER_VALUE, SET_PARAMETER_VALUE_FIELDS,
             build_set_parameter_value),
    OP_CODEC(NMO_EDIT_OP_SET_PARAMETER_BYTES, SET_PARAMETER_BYTES_FIELDS,
             build_set_parameter_bytes),
    OP_CODEC(NMO_EDIT_OP_ADD_NODE, ADD_NODE_FIELDS, build_add_node),
    OP_CODEC(NMO_EDIT_OP_ADD_GRAPH, ADD_GRAPH_FIELDS, build_add_graph),
    OP_CODEC(NMO_EDIT_OP_COPY_PARAMETER_VALUE, COPY_PARAMETER_VALUE_FIELDS,
             build_copy_parameter_value),
    OP_CODEC(NMO_EDIT_OP_COPY_ATTRIBUTES, COPY_PARAMETER_VALUE_FIELDS,
             build_copy_attributes),
    OP_CODEC(NMO_EDIT_OP_COPY_INTERFACE, COPY_PARAMETER_VALUE_FIELDS,
             build_copy_interface),
    OP_CODEC(NMO_EDIT_OP_LIST_PARAMETER, LIST_PARAMETER_FIELDS,
             build_list_parameter),
    OP_CODEC(NMO_EDIT_OP_MOVE_NODE, MOVE_NODE_FIELDS, build_move_node),
    OP_CODEC(NMO_EDIT_OP_SET_PARAMETER_OBJECT, SET_PARAMETER_OBJECT_FIELDS,
             build_set_parameter_object),
    OP_CODEC(NMO_EDIT_OP_SET_PARAMETER_SUBCHUNK, SET_PARAMETER_SUBCHUNK_FIELDS,
             build_set_parameter_subchunk),
    OP_CODEC(NMO_EDIT_OP_SET_ATTRIBUTES, SET_ATTRIBUTES_FIELDS,
             build_set_attributes),
    OP_CODEC(NMO_EDIT_OP_SET_INTERFACE, SET_INTERFACE_FIELDS,
             build_set_interface),
    OP_CODEC(NMO_EDIT_OP_REMOVE_NODE, REMOVE_NODE_FIELDS, build_remove_node),
    OP_CODEC(NMO_EDIT_OP_ADD_IO, ADD_IO_FIELDS, build_add_io),
    OP_CODEC(NMO_EDIT_OP_RENAME_IO, RENAME_IO_FIELDS, build_rename_io),
    OP_CODEC(NMO_EDIT_OP_REMOVE_IO, REMOVE_IO_FIELDS, build_remove_io),
    OP_CODEC(NMO_EDIT_OP_ADD_BEHAVIOR_LINK, ADD_BEHAVIOR_LINK_FIELDS,
             build_add_behavior_link),
    OP_CODEC(NMO_EDIT_OP_REWIRE_BEHAVIOR_LINK, REWIRE_LINK_FIELDS,
             build_rewire_link),
    OP_CODEC(NMO_EDIT_OP_SET_BEHAVIOR_LINK_DELAY, SET_LINK_DELAY_FIELDS,
             build_set_link_delay),
    OP_CODEC(NMO_EDIT_OP_REMOVE_BEHAVIOR_LINK, REMOVE_LINK_FIELDS,
             build_remove_link),
    OP_CODEC(NMO_EDIT_OP_ADD_PARAMETER, ADD_PARAMETER_FIELDS,
             build_add_parameter),
    OP_CODEC(NMO_EDIT_OP_CONNECT_PARAMETER, CONNECT_PARAMETER_FIELDS,
             build_connect_parameter),
    OP_CODEC(NMO_EDIT_OP_DISCONNECT_PARAMETER, DISCONNECT_PARAMETER_FIELDS,
             build_disconnect_parameter),
    OP_CODEC(NMO_EDIT_OP_REMOVE_PARAMETER, REMOVE_PARAMETER_FIELDS,
             build_remove_parameter),
    OP_CODEC(NMO_EDIT_OP_ADD_OPERATION, ADD_OPERATION_FIELDS,
             build_add_operation),
    OP_CODEC(NMO_EDIT_OP_REWIRE_OPERATION, REWIRE_OPERATION_FIELDS,
             build_rewire_operation),
    OP_CODEC(NMO_EDIT_OP_REMOVE_OPERATION, REMOVE_OPERATION_FIELDS,
             build_remove_operation),
    OP_CODEC(NMO_EDIT_OP_INTERFACE_POLICY, INTERFACE_POLICY_FIELDS,
             build_interface_policy),
    OP_CODEC(NMO_EDIT_OP_SET_DATA_CELL, SET_DATA_CELL_FIELDS,
             build_set_data_cell),
    OP_CODEC(NMO_EDIT_OP_FOLD, FOLD_FIELDS, build_fold),
    OP_CODEC(NMO_EDIT_OP_REPLACE_BB, REPLACE_BB_FIELDS, build_replace_bb),
    OP_CODEC(NMO_EDIT_OP_SET_PARAMETER_TYPE, SET_PARAMETER_TYPE_FIELDS,
             build_set_parameter_type),
};

#undef OP_CODEC

const edit_op_json_codec_t *edit_op_json_codec_find(nmo_edit_op_kind_t kind)
{
    for (size_t i = 0u;
         i < sizeof(EDIT_OP_JSON_CODECS) / sizeof(EDIT_OP_JSON_CODECS[0]);
         ++i) {
        if (EDIT_OP_JSON_CODECS[i].kind == kind) {
            return &EDIT_OP_JSON_CODECS[i];
        }
    }
    return NULL;
}
