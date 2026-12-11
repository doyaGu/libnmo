/**
 * @file nmo_edit_plan.h
 * @brief Unified script edit operation plan and transaction executor.
 */

#ifndef NMO_EDIT_PLAN_H
#define NMO_EDIT_PLAN_H

#include "edit/nmo_behavior_edit.h"
#include "edit/nmo_probe_analyzer.h"
#include "object/nmo_object_edit.h"
#include "document/nmo_document_edit.h"
#include "nmo_types.h"
#include "core/nmo_error.h"
#include "core/nmo_guid.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NMO_EDIT_PLAN_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_EDIT_PLAN_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nmo_edit_plan nmo_edit_plan_t;

#define NMO_EDIT_MANAGER_ENTRY_IMPACT_ID NMO_OBJECT_ID_INVALID

typedef enum nmo_edit_op_kind {
    NMO_EDIT_OP_SET_PARAMETER_VALUE = 1,
    NMO_EDIT_OP_SET_PARAMETER_BYTES = 2,
    NMO_EDIT_OP_ADD_NODE = 3,
    NMO_EDIT_OP_REMOVE_NODE = 4,
    NMO_EDIT_OP_ADD_IO = 5,
    NMO_EDIT_OP_RENAME_IO = 6,
    NMO_EDIT_OP_REMOVE_IO = 7,
    NMO_EDIT_OP_ADD_BEHAVIOR_LINK = 8,
    NMO_EDIT_OP_REWIRE_BEHAVIOR_LINK = 9,
    NMO_EDIT_OP_SET_BEHAVIOR_LINK_DELAY = 10,
    NMO_EDIT_OP_REMOVE_BEHAVIOR_LINK = 11,
    NMO_EDIT_OP_ADD_PARAMETER = 12,
    NMO_EDIT_OP_CONNECT_PARAMETER = 13,
    NMO_EDIT_OP_DISCONNECT_PARAMETER = 14,
    NMO_EDIT_OP_REMOVE_PARAMETER = 15,
    NMO_EDIT_OP_ADD_OPERATION = 16,
    NMO_EDIT_OP_REWIRE_OPERATION = 17,
    NMO_EDIT_OP_REMOVE_OPERATION = 18,
    NMO_EDIT_OP_INTERFACE_POLICY = 19,
    NMO_EDIT_OP_SET_DATA_CELL = 20,
    NMO_EDIT_OP_FOLD = 21,
    NMO_EDIT_OP_REPLACE_BB = 22,
    NMO_EDIT_OP_SET_PARAMETER_TYPE = 23,
    NMO_EDIT_OP_ADD_GRAPH = 24,
    NMO_EDIT_OP_COPY_PARAMETER_VALUE = 25,
    NMO_EDIT_OP_COPY_ATTRIBUTES = 26,
    NMO_EDIT_OP_COPY_INTERFACE = 27,
    NMO_EDIT_OP_LIST_PARAMETER = 28,
    NMO_EDIT_OP_MOVE_NODE = 29,
    NMO_EDIT_OP_SET_PARAMETER_OBJECT = 30,
    NMO_EDIT_OP_SET_PARAMETER_SUBCHUNK = 31,
    NMO_EDIT_OP_SET_ATTRIBUTES = 32,
    NMO_EDIT_OP_SET_INTERFACE = 33
} nmo_edit_op_kind_t;

NMO_API const char *nmo_edit_op_kind_name(nmo_edit_op_kind_t kind);
NMO_API nmo_status_t nmo_edit_op_kind_parse(
    const char *name,
    nmo_edit_op_kind_t *out_kind);

typedef struct nmo_add_node_options {
    nmo_manager_entry_options_t manager_entry;
    /* Leave the new block's inputs reading nothing: no local holding each
     * prototype default (for a block whose inputs are all set afterwards, a copy) */
    bool no_defaults;
    /* Save the prototype's settings as plain locals, without the setting
     * flag (as most blocks of Virtools 2 era files have them) */
    bool plain_settings;
    /* Create the behavior shell only; caller declares every IO and parameter */
    bool exact_structure;
} nmo_add_node_options_t;

typedef struct nmo_edit_handle_ref {
    bool has_ref;
    size_t operation_index;
    const char *handle_name;
} nmo_edit_handle_ref_t;

typedef struct nmo_edit_op {
    nmo_edit_op_kind_t kind;
    nmo_object_id_t primary_id;
    union {
        struct {
            const char *value;
            nmo_parameter_write_options_t options;
            bool has_options;
            nmo_edit_handle_ref_t parameter_ref;
        } set_value;
        /* set_parameter_bytes, and set_parameter_subchunk (a serialized
           chunk, no options) */
        struct {
            const uint8_t *bytes;
            size_t byte_count;
            nmo_parameter_write_options_t options;
            bool has_options;
            nmo_edit_handle_ref_t parameter_ref;
        } set_bytes;
        /* add_node, and add_graph (bb_guid null) */
        struct {
            nmo_object_id_t parent_behavior_id;
            nmo_guid_t bb_guid;
            const char *name;
            nmo_add_node_options_t options;
            bool has_options;
            nmo_edit_handle_ref_t parent_ref;
        } add_node;
        struct {
            nmo_object_id_t parent_behavior_id;
            nmo_object_id_t node_id;
            uint32_t delete_flags;
        } remove_node;
        struct {
            nmo_object_id_t behavior_id;
            nmo_script_edit_io_kind_t kind;
            const char *name;
            nmo_edit_handle_ref_t behavior_ref;
        } add_io;
        struct {
            nmo_object_id_t io_id;
            const char *name;
        } rename_io;
        struct {
            nmo_object_id_t io_id;
            bool detach_links;
            nmo_edit_handle_ref_t io_ref;
        } remove_io;
        struct {
            nmo_object_id_t parent_behavior_id;
            nmo_object_id_t from_io_id;
            nmo_object_id_t to_io_id;
            uint32_t activation_delay;
            nmo_edit_handle_ref_t from_io_ref;
            nmo_edit_handle_ref_t to_io_ref;
            nmo_edit_handle_ref_t parent_ref;
        } add_link;
        struct {
            nmo_object_id_t link_id;
            nmo_object_id_t from_io_id;
            nmo_object_id_t to_io_id;
            nmo_edit_handle_ref_t from_io_ref;
            nmo_edit_handle_ref_t to_io_ref;
        } rewire_link;
        struct {
            nmo_object_id_t link_id;
            uint32_t activation_delay;
        } set_link_delay;
        struct {
            nmo_object_id_t parent_behavior_id;
            nmo_object_id_t link_id;
        } remove_link;
        struct {
            nmo_object_id_t owner_behavior_id;
            nmo_script_edit_parameter_kind_t kind;
            nmo_guid_t type_guid;
            const char *name;
            nmo_edit_handle_ref_t owner_ref;
        } add_parameter;
        struct {
            nmo_object_id_t source_parameter_id;
            nmo_object_id_t target_parameter_id;
            nmo_edit_handle_ref_t target_parameter_ref;
            nmo_edit_handle_ref_t source_parameter_ref;
        } connect_parameter;
        struct {
            nmo_object_id_t target_parameter_id;
            nmo_edit_handle_ref_t target_parameter_ref;
        } disconnect_parameter;
        struct {
            nmo_object_id_t parameter_id;
            bool detach;
            nmo_edit_handle_ref_t parameter_ref;
        } remove_parameter;
        struct {
            nmo_object_id_t parent_behavior_id;
            nmo_guid_t operation_guid;
            nmo_object_id_t in1_parameter_id;
            nmo_object_id_t in2_parameter_id;
            nmo_object_id_t out_parameter_id;
            nmo_edit_handle_ref_t in1_parameter_ref;
            nmo_edit_handle_ref_t in2_parameter_ref;
            nmo_edit_handle_ref_t out_parameter_ref;
            nmo_edit_handle_ref_t parent_ref;
            /* the signature giving this type; null: chosen by the inputs */
            nmo_guid_t result_type_guid;
            /* the input slots' types; null: the signature's */
            nmo_guid_t in1_type_guid;
            nmo_guid_t in2_type_guid;
        } add_operation;
        struct {
            nmo_object_id_t operation_id;
            uint32_t slot_flags;
            nmo_object_id_t in1_parameter_id;
            nmo_object_id_t in2_parameter_id;
            nmo_object_id_t out_parameter_id;
            nmo_edit_handle_ref_t in1_parameter_ref;
            nmo_edit_handle_ref_t in2_parameter_ref;
            nmo_edit_handle_ref_t out_parameter_ref;
        } rewire_operation;
        struct {
            nmo_object_id_t operation_id;
        } remove_operation;
        struct {
            nmo_object_id_t behavior_id;
            nmo_script_edit_interface_mode_t mode;
        } interface_policy;
        struct {
            nmo_object_id_t dataarray_id;
            uint32_t row;
            uint32_t col;
            const char *value;
        } data_cell;
        struct {
            nmo_behavior_fold_desc_t desc;
            nmo_object_id_t *node_ids;
            nmo_behavior_fold_map_t *input_maps;
            nmo_behavior_fold_map_t *output_maps;
            nmo_behavior_fold_map_t *parameter_maps;
        } fold;
        struct {
            nmo_behavior_replace_bb_desc_t desc;
        } replace_bb;
        struct {
            nmo_guid_t type_guid;
            nmo_edit_handle_ref_t parameter_ref;
        } set_type;
        /* copy_parameter_value, copy_attributes, copy_interface, list_parameter
           (the behavior is the target), move_node (the node is the target, the
           node it goes before the source), set_parameter_object (the parameter
           is the target, the object it holds the source); the target is
           primary_id */
        struct {
            nmo_object_id_t source_id;
            nmo_edit_handle_ref_t target_ref;
            nmo_edit_handle_ref_t source_ref;
        } copy_value;
        /* the behavior, IO or input is primary_id */
        struct {
            nmo_script_edit_attributes_t attributes;
            nmo_edit_handle_ref_t target_ref;
        } set_attributes;
        /* the copy is primary_id: nmo_script_edit_set_interface()'s layouts
           and labels */
        struct {
            const uint8_t *layouts;
            size_t layout_size;
            nmo_object_id_t *labels;
            size_t label_count;
            nmo_edit_handle_ref_t node_ref;
        } set_interface;
    } data;
} nmo_edit_op_t;

typedef struct nmo_edit_executor_options {
    bool dry_run;
    uint32_t validation_flags;
} nmo_edit_executor_options_t;

typedef struct nmo_edit_changed_object {
    nmo_object_id_t id;
    nmo_edit_op_kind_t cause;
    const char *role;
    bool has_control_link_before;
    nmo_object_id_t before_from_io_id;
    nmo_object_id_t before_to_io_id;
    uint32_t before_activation_delay;
    bool has_control_link_after;
    nmo_object_id_t after_from_io_id;
    nmo_object_id_t after_to_io_id;
    uint32_t after_activation_delay;
    bool has_parameter_edge_before;
    nmo_object_id_t before_source_parameter_id;
    nmo_object_id_t before_target_parameter_id;
    bool has_parameter_edge_after;
    nmo_object_id_t after_source_parameter_id;
    nmo_object_id_t after_target_parameter_id;
    bool has_operation_slot_before;
    nmo_guid_t before_operation_guid;
    bool before_has_in1_parameter;
    nmo_object_id_t before_in1_parameter_id;
    bool before_has_in2_parameter;
    nmo_object_id_t before_in2_parameter_id;
    bool before_has_out_parameter;
    nmo_object_id_t before_out_parameter_id;
    bool has_operation_slot_after;
    nmo_guid_t after_operation_guid;
    bool after_has_in1_parameter;
    nmo_object_id_t after_in1_parameter_id;
    bool after_has_in2_parameter;
    nmo_object_id_t after_in2_parameter_id;
    bool after_has_out_parameter;
    nmo_object_id_t after_out_parameter_id;
    bool has_interface_before;
    nmo_object_id_t before_interface_behavior_id;
    bool before_has_interface;
    bool before_has_interface_chunk;
    bool before_has_interface_data;
    bool before_interface_ids_are_runtime;
    uint32_t before_interface_version;
    uint32_t before_interface_sub_count;
    bool has_interface_after;
    nmo_object_id_t after_interface_behavior_id;
    bool after_has_interface;
    bool after_has_interface_chunk;
    bool after_has_interface_data;
    bool after_interface_ids_are_runtime;
    uint32_t after_interface_version;
    uint32_t after_interface_sub_count;
    bool has_data_cell_before;
    uint32_t before_data_cell_row;
    uint32_t before_data_cell_col;
    uint32_t before_data_cell_type;
    char before_data_cell_value[64];
    bool has_data_cell_after;
    uint32_t after_data_cell_row;
    uint32_t after_data_cell_col;
    uint32_t after_data_cell_type;
    char after_data_cell_value[64];
    bool has_manager_entry_before;
    nmo_guid_t before_manager_guid;
    nmo_manager_entry_schema_t before_manager_entry_schema;
    char before_manager_entry_key[128];
    char before_manager_entry_category[128];
    nmo_guid_t before_manager_entry_type_guid;
    uint32_t before_manager_entry_index;
    uint32_t before_manager_entry_value;
    uint32_t before_manager_entry_compatible_class_id;
    uint32_t before_manager_entry_flags;
    bool before_manager_entry_created;
    bool before_manager_chunk_changed;
    bool has_manager_entry_after;
    nmo_guid_t after_manager_guid;
    nmo_manager_entry_schema_t after_manager_entry_schema;
    char after_manager_entry_key[128];
    char after_manager_entry_category[128];
    nmo_guid_t after_manager_entry_type_guid;
    uint32_t after_manager_entry_index;
    uint32_t after_manager_entry_value;
    uint32_t after_manager_entry_compatible_class_id;
    uint32_t after_manager_entry_flags;
    bool after_manager_entry_created;
    bool after_manager_chunk_changed;
} nmo_edit_changed_object_t;

typedef nmo_edit_changed_object_t nmo_edit_object_impact_t;

typedef struct nmo_edit_operation_handle {
    const char *name;
    nmo_object_id_t id;
} nmo_edit_operation_handle_t;

typedef struct nmo_edit_operation_result {
    nmo_edit_op_kind_t kind;
    nmo_object_id_t primary_id;
    nmo_object_id_t result_id;
    nmo_status_t status;
    const char *diagnostic_code;
    const char *diagnostic_message;
    nmo_edit_operation_handle_t *handles;
    size_t handle_count;
} nmo_edit_operation_result_t;

typedef struct nmo_edit_validation_report {
    nmo_status_t final_status;
    nmo_status_t roundtrip_status;
    nmo_status_t reference_status;
    nmo_status_t behavior_index_status;
    nmo_status_t interface_status;
} nmo_edit_validation_report_t;

typedef struct nmo_edit_report {
    bool ok;
    bool dry_run;
    uint8_t changed_object_capacity_shift;
    nmo_status_t status;
    char *output_path;
    size_t operation_count;
    nmo_edit_operation_result_t *operations;
    nmo_edit_validation_report_t validation;
    size_t changed_object_count;
    nmo_edit_changed_object_t *changed_objects;
    size_t created_object_count;
    size_t created_object_capacity;
    nmo_edit_object_impact_t *created_objects;
    size_t deleted_object_count;
    size_t deleted_object_capacity;
    nmo_edit_object_impact_t *deleted_objects;
    nmo_behavior_semantic_risk_t *semantic_risks;
    size_t semantic_risk_count;
    size_t semantic_risk_capacity;
    bool has_probe_selector_analysis;
    nmo_probe_selector_result_t probe_selector_analysis;
} nmo_edit_report_t;

NMO_API nmo_status_t nmo_edit_plan_create(nmo_edit_plan_t **out_plan);
NMO_API nmo_status_t nmo_edit_plan_clone(
    const nmo_edit_plan_t *plan,
    nmo_edit_plan_t **out_plan);
NMO_API void nmo_edit_plan_destroy(nmo_edit_plan_t *plan);
NMO_API size_t nmo_edit_plan_count(const nmo_edit_plan_t *plan);
NMO_API const nmo_edit_op_t *nmo_edit_plan_get(const nmo_edit_plan_t *plan, size_t index);
NMO_API nmo_status_t nmo_edit_plan_set_probe_selector_analysis(
    nmo_edit_plan_t *plan,
    const nmo_probe_selector_result_t *analysis);
NMO_API const nmo_probe_selector_result_t *
nmo_edit_plan_get_probe_selector_analysis(const nmo_edit_plan_t *plan);

NMO_API nmo_status_t nmo_edit_plan_add_set_parameter_value(
    nmo_edit_plan_t *plan,
    nmo_object_id_t parameter_id,
    const nmo_edit_handle_ref_t *parameter_ref,
    const char *value_str,
    const nmo_parameter_write_options_t *options);

/*
 * Give a parameter another type: an input parameter (not its source), an
 * output, or a local, the parameter or a handle of an earlier operation (a
 * new block's "input_param#2", say). A parameter holding a value gets the new
 * type's zero value; one holding an object reference keeps it; one changing
 * between a value type and an object type starts empty (no object).
 */
NMO_API nmo_status_t nmo_edit_plan_add_set_parameter_type(
    nmo_edit_plan_t *plan,
    nmo_object_id_t parameter_id,
    const nmo_edit_handle_ref_t *parameter_ref,
    nmo_guid_t type_guid);

/*
 * Give a parameter (an id or a handle of an earlier operation) the value
 * another holds, as stored: bytes, an object, a manager entry, or a
 * sub-chunk (a curve, a collection) that a value text cannot carry.
 */
NMO_API nmo_status_t nmo_edit_plan_add_copy_parameter_value(
    nmo_edit_plan_t *plan,
    nmo_object_id_t target_id,
    const nmo_edit_handle_ref_t *target_ref,
    nmo_object_id_t source_id,
    const nmo_edit_handle_ref_t *source_ref);

/*
 * Give a behavior (an id or a handle of an earlier operation) the attributes
 * another has: its flags, priority, compatible class and block version; or
 * an input parameter the other's enabled state.
 */
NMO_API nmo_status_t nmo_edit_plan_add_copy_attributes(
    nmo_edit_plan_t *plan,
    nmo_object_id_t target_id,
    const nmo_edit_handle_ref_t *target_ref,
    nmo_object_id_t source_id,
    const nmo_edit_handle_ref_t *source_ref);

/*
 * Give a copy of a behavior (an id or a handle of an earlier operation, made
 * by copying `source_id` with its subtree) and every behavior in it the
 * editor layout of its original.
 */
NMO_API nmo_status_t nmo_edit_plan_add_copy_interface(
    nmo_edit_plan_t *plan,
    nmo_object_id_t target_id,
    const nmo_edit_handle_ref_t *target_ref,
    nmo_object_id_t source_id,
    const nmo_edit_handle_ref_t *source_ref);

/*
 * List an existing input or output parameter (an id or a handle) among a
 * behavior's own too: a block's input a graph shows on its interface, as
 * Virtools Dev saves an exported parameter (one object both list).
 */
NMO_API nmo_status_t nmo_edit_plan_add_list_parameter(
    nmo_edit_plan_t *plan,
    nmo_object_id_t behavior_id,
    const nmo_edit_handle_ref_t *behavior_ref,
    nmo_object_id_t parameter_id,
    const nmo_edit_handle_ref_t *parameter_ref);

/*
 * Put a node (an id or a handle) just before another node of its graph in
 * the graph's list of nodes, the order its nodes run in a frame: a copy that
 * replaces its original takes the original's place.
 */
NMO_API nmo_status_t nmo_edit_plan_add_move_node(
    nmo_edit_plan_t *plan,
    nmo_object_id_t node_id,
    const nmo_edit_handle_ref_t *node_ref,
    nmo_object_id_t before_id,
    const nmo_edit_handle_ref_t *before_ref);

/*
 * Make a parameter that holds an object (an id or a handle) hold another
 * object (an id or a handle): a script, a graph, an IO, an array ... made
 * earlier in the plan, which an id cannot name before the plan runs.
 */
NMO_API nmo_status_t nmo_edit_plan_add_set_parameter_object(
    nmo_edit_plan_t *plan,
    nmo_object_id_t parameter_id,
    const nmo_edit_handle_ref_t *parameter_ref,
    nmo_object_id_t object_id,
    const nmo_edit_handle_ref_t *object_ref);

/*
 * Give a parameter (an id or a handle) a sub-chunk value, `bytes` a chunk as
 * nmo_chunk_serialize_version1() writes one (a 2D curve of another file).
 */
NMO_API nmo_status_t nmo_edit_plan_add_set_parameter_subchunk(
    nmo_edit_plan_t *plan,
    nmo_object_id_t parameter_id,
    const nmo_edit_handle_ref_t *parameter_ref,
    const uint8_t *bytes,
    size_t byte_count);

/*
 * Give a behavior, an IO or an input (an id or a handle) the attributes
 * given: copy_attributes with the source's values carried in the step.
 */
NMO_API nmo_status_t nmo_edit_plan_add_set_attributes(
    nmo_edit_plan_t *plan,
    nmo_object_id_t target_id,
    const nmo_edit_handle_ref_t *target_ref,
    const nmo_script_edit_attributes_t *attributes);

/*
 * Give a copy of a subtree of another file (an id or a handle) its
 * original's layouts: nmo_script_edit_export_layouts()'s `layouts` and
 * `labels`, carried in the step.
 */
NMO_API nmo_status_t nmo_edit_plan_add_set_interface(
    nmo_edit_plan_t *plan,
    nmo_object_id_t node_id,
    const nmo_edit_handle_ref_t *node_ref,
    const uint8_t *layouts,
    size_t layout_size,
    const nmo_object_id_t *labels,
    size_t label_count);

NMO_API nmo_status_t nmo_edit_plan_add_set_parameter_bytes(
    nmo_edit_plan_t *plan,
    nmo_object_id_t parameter_id,
    const nmo_edit_handle_ref_t *parameter_ref,
    const uint8_t *bytes,
    size_t byte_count,
    const nmo_parameter_write_options_t *options);

NMO_API nmo_status_t nmo_edit_plan_add_node(
    nmo_edit_plan_t *plan,
    nmo_object_id_t parent_behavior_id,
    nmo_guid_t bb_guid,
    const char *name);

NMO_API nmo_status_t nmo_edit_plan_add_node_ex(
    nmo_edit_plan_t *plan,
    nmo_object_id_t parent_behavior_id,
    nmo_guid_t bb_guid,
    const char *name,
    const nmo_add_node_options_t *options);

/*
 * As nmo_edit_plan_add_node_ex, the graph also given by a handle of an earlier
 * operation (the graph an add_graph made, say).
 */
NMO_API nmo_status_t nmo_edit_plan_add_node_in(
    nmo_edit_plan_t *plan,
    nmo_object_id_t parent_behavior_id,
    const nmo_edit_handle_ref_t *parent_ref,
    nmo_guid_t bb_guid,
    const char *name,
    const nmo_add_node_options_t *options);

/*
 * An empty behavior graph in a graph (the graph or a handle of an earlier
 * operation): a behavior of its own with no building block, which IOs,
 * parameters, nodes, links and operations are then added to. Its handle is
 * "node", as a node's.
 */
NMO_API nmo_status_t nmo_edit_plan_add_graph(
    nmo_edit_plan_t *plan,
    nmo_object_id_t parent_behavior_id,
    const nmo_edit_handle_ref_t *parent_ref,
    const char *name);

NMO_API nmo_status_t nmo_edit_plan_add_remove_node(
    nmo_edit_plan_t *plan,
    nmo_object_id_t parent_behavior_id,
    nmo_object_id_t node_id,
    uint32_t delete_flags);

NMO_API nmo_status_t nmo_edit_plan_add_io(
    nmo_edit_plan_t *plan,
    nmo_object_id_t behavior_id,
    nmo_script_edit_io_kind_t kind,
    const char *name);

/* As nmo_edit_plan_add_io, the behavior also given by a handle of an earlier operation */
NMO_API nmo_status_t nmo_edit_plan_add_io_ex(
    nmo_edit_plan_t *plan,
    nmo_object_id_t behavior_id,
    const nmo_edit_handle_ref_t *behavior_ref,
    nmo_script_edit_io_kind_t kind,
    const char *name);

NMO_API nmo_status_t nmo_edit_plan_add_rename_io(
    nmo_edit_plan_t *plan,
    nmo_object_id_t io_id,
    const char *name);

NMO_API nmo_status_t nmo_edit_plan_add_remove_io(
    nmo_edit_plan_t *plan,
    nmo_object_id_t io_id,
    bool detach_links);

/* As nmo_edit_plan_add_remove_io, the IO also given by a handle of an earlier
 * operation (an IO of a node an add_node made, say) */
NMO_API nmo_status_t nmo_edit_plan_add_remove_io_ex(
    nmo_edit_plan_t *plan,
    nmo_object_id_t io_id,
    const nmo_edit_handle_ref_t *io_ref,
    bool detach_links);

NMO_API nmo_status_t nmo_edit_plan_add_behavior_link(
    nmo_edit_plan_t *plan,
    nmo_object_id_t parent_behavior_id,
    nmo_object_id_t from_io_id,
    const nmo_edit_handle_ref_t *from_io_ref,
    nmo_object_id_t to_io_id,
    const nmo_edit_handle_ref_t *to_io_ref,
    uint32_t activation_delay);

/* As nmo_edit_plan_add_behavior_link, the graph also given by a handle of an
 * earlier operation */
NMO_API nmo_status_t nmo_edit_plan_add_behavior_link_ex(
    nmo_edit_plan_t *plan,
    nmo_object_id_t parent_behavior_id,
    const nmo_edit_handle_ref_t *parent_ref,
    nmo_object_id_t from_io_id,
    const nmo_edit_handle_ref_t *from_io_ref,
    nmo_object_id_t to_io_id,
    const nmo_edit_handle_ref_t *to_io_ref,
    uint32_t activation_delay);

NMO_API nmo_status_t nmo_edit_plan_add_rewire_behavior_link(
    nmo_edit_plan_t *plan,
    nmo_object_id_t link_id,
    nmo_object_id_t from_io_id,
    nmo_object_id_t to_io_id);

/* As nmo_edit_plan_add_rewire_behavior_link, an end also given by a handle of
 * an earlier operation (an IO of a new node); the link keeps its place in its
 * graph's list, the order activations go along links */
NMO_API nmo_status_t nmo_edit_plan_add_rewire_behavior_link_ex(
    nmo_edit_plan_t *plan,
    nmo_object_id_t link_id,
    nmo_object_id_t from_io_id,
    const nmo_edit_handle_ref_t *from_io_ref,
    nmo_object_id_t to_io_id,
    const nmo_edit_handle_ref_t *to_io_ref);

NMO_API nmo_status_t nmo_edit_plan_add_set_behavior_link_delay(
    nmo_edit_plan_t *plan,
    nmo_object_id_t link_id,
    uint32_t activation_delay);

NMO_API nmo_status_t nmo_edit_plan_add_remove_behavior_link(
    nmo_edit_plan_t *plan,
    nmo_object_id_t parent_behavior_id,
    nmo_object_id_t link_id);

NMO_API nmo_status_t nmo_edit_plan_add_parameter(
    nmo_edit_plan_t *plan,
    nmo_object_id_t owner_behavior_id,
    nmo_script_edit_parameter_kind_t kind,
    nmo_guid_t type_guid,
    const char *name);

/* As nmo_edit_plan_add_parameter, the owner also given by a handle of an
 * earlier operation (the node an add_node made, say). */
NMO_API nmo_status_t nmo_edit_plan_add_parameter_ex(
    nmo_edit_plan_t *plan,
    nmo_object_id_t owner_behavior_id,
    const nmo_edit_handle_ref_t *owner_ref,
    nmo_script_edit_parameter_kind_t kind,
    nmo_guid_t type_guid,
    const char *name);

NMO_API nmo_status_t nmo_edit_plan_add_connect_parameter(
    nmo_edit_plan_t *plan,
    nmo_object_id_t source_parameter_id,
    nmo_object_id_t target_parameter_id,
    const nmo_edit_handle_ref_t *target_parameter_ref);

/* As nmo_edit_plan_add_connect_parameter, the source also given by a handle
 * of an earlier operation (a node's output parameter, say). */
NMO_API nmo_status_t nmo_edit_plan_add_connect_parameter_ex(
    nmo_edit_plan_t *plan,
    nmo_object_id_t source_parameter_id,
    const nmo_edit_handle_ref_t *source_parameter_ref,
    nmo_object_id_t target_parameter_id,
    const nmo_edit_handle_ref_t *target_parameter_ref);

NMO_API nmo_status_t nmo_edit_plan_add_disconnect_parameter(
    nmo_edit_plan_t *plan,
    nmo_object_id_t target_parameter_id);

/* As nmo_edit_plan_add_disconnect_parameter, the input also given by a handle
 * of an earlier operation (a new block's "input_param#2", say). */
NMO_API nmo_status_t nmo_edit_plan_add_disconnect_parameter_ex(
    nmo_edit_plan_t *plan,
    nmo_object_id_t target_parameter_id,
    const nmo_edit_handle_ref_t *target_parameter_ref);

NMO_API nmo_status_t nmo_edit_plan_add_remove_parameter(
    nmo_edit_plan_t *plan,
    nmo_object_id_t parameter_id,
    bool detach);

/* As nmo_edit_plan_add_remove_parameter, the parameter also given by a handle
 * of an earlier operation */
NMO_API nmo_status_t nmo_edit_plan_add_remove_parameter_ex(
    nmo_edit_plan_t *plan,
    nmo_object_id_t parameter_id,
    const nmo_edit_handle_ref_t *parameter_ref,
    bool detach);

NMO_API nmo_status_t nmo_edit_plan_add_operation(
    nmo_edit_plan_t *plan,
    nmo_object_id_t parent_behavior_id,
    nmo_guid_t operation_guid,
    nmo_object_id_t in1_parameter_id,
    const nmo_edit_handle_ref_t *in1_parameter_ref,
    nmo_object_id_t in2_parameter_id,
    const nmo_edit_handle_ref_t *in2_parameter_ref,
    nmo_object_id_t out_parameter_id,
    const nmo_edit_handle_ref_t *out_parameter_ref);

/* As nmo_edit_plan_add_operation, the graph also given by a handle of an
 * earlier operation, the signature by the type of its result when
 * result_type_guid is not null (Convert from Integer to Float or to String),
 * and the input slots typed in1_type_guid and in2_type_guid when not null
 * (as a file saves them: a 3D Entity input of Get Name, whose signature takes
 * any object) */
NMO_API nmo_status_t nmo_edit_plan_add_operation_ex(
    nmo_edit_plan_t *plan,
    nmo_object_id_t parent_behavior_id,
    const nmo_edit_handle_ref_t *parent_ref,
    nmo_guid_t operation_guid,
    nmo_guid_t result_type_guid,
    nmo_guid_t in1_type_guid,
    nmo_guid_t in2_type_guid,
    nmo_object_id_t in1_parameter_id,
    const nmo_edit_handle_ref_t *in1_parameter_ref,
    nmo_object_id_t in2_parameter_id,
    const nmo_edit_handle_ref_t *in2_parameter_ref,
    nmo_object_id_t out_parameter_id,
    const nmo_edit_handle_ref_t *out_parameter_ref);

NMO_API nmo_status_t nmo_edit_plan_add_rewire_operation(
    nmo_edit_plan_t *plan,
    nmo_object_id_t operation_id,
    uint32_t slot_flags,
    nmo_object_id_t in1_parameter_id,
    const nmo_edit_handle_ref_t *in1_parameter_ref,
    nmo_object_id_t in2_parameter_id,
    const nmo_edit_handle_ref_t *in2_parameter_ref,
    nmo_object_id_t out_parameter_id,
    const nmo_edit_handle_ref_t *out_parameter_ref);

NMO_API nmo_status_t nmo_edit_plan_add_remove_operation(
    nmo_edit_plan_t *plan,
    nmo_object_id_t operation_id);

NMO_API nmo_status_t nmo_edit_plan_add_interface_policy(
    nmo_edit_plan_t *plan,
    nmo_object_id_t behavior_id,
    nmo_script_edit_interface_mode_t mode);

NMO_API nmo_status_t nmo_edit_plan_add_data_cell(
    nmo_edit_plan_t *plan,
    nmo_object_id_t dataarray_id,
    uint32_t row,
    uint32_t col,
    const char *value);

NMO_API nmo_status_t nmo_edit_plan_add_fold(
    nmo_edit_plan_t *plan,
    const nmo_behavior_fold_desc_t *desc);

NMO_API nmo_status_t nmo_edit_plan_add_replace_bb(
    nmo_edit_plan_t *plan,
    const nmo_behavior_replace_bb_desc_t *desc);

NMO_API nmo_edit_executor_options_t nmo_edit_executor_options_default(void);

NMO_API nmo_status_t nmo_edit_report_init(nmo_edit_report_t *report);
NMO_API void nmo_edit_report_dispose(nmo_edit_report_t *report);
/*
 * Append report `from` (of a later plan run in the same transaction) to
 * `into`, preserving order and the first failure status. On success, `from`
 * is empty. On error, both reports retain their contents and ownership and
 * may be retried or disposed independently. The reports must be distinct
 * and initialized. `into` may be empty.
 */
NMO_API nmo_status_t nmo_edit_report_merge(nmo_edit_report_t *into, nmo_edit_report_t *from);

NMO_API nmo_status_t nmo_edit_report_set_output_path(
    nmo_edit_report_t *report,
    const char *output_path);

NMO_API nmo_status_t nmo_edit_report_merge_semantic_risks(
    nmo_edit_report_t *report,
    const nmo_behavior_semantic_risk_t *risks,
    size_t risk_count);

NMO_API nmo_status_t nmo_edit_report_add_operation_handle(
    nmo_edit_report_t *report,
    size_t operation_index,
    const char *name,
    nmo_object_id_t id);

NMO_API nmo_status_t nmo_edit_report_add_created_object(
    nmo_edit_report_t *report,
    nmo_object_id_t id,
    nmo_edit_op_kind_t cause,
    const char *role);

NMO_API nmo_status_t nmo_edit_report_add_deleted_object(
    nmo_edit_report_t *report,
    nmo_object_id_t id,
    nmo_edit_op_kind_t cause,
    const char *role);

NMO_API nmo_status_t nmo_edit_report_add_changed_object(
    nmo_edit_report_t *report,
    nmo_object_id_t id,
    nmo_edit_op_kind_t cause,
    const char *role);

NMO_API nmo_status_t nmo_edit_executor_execute(
    nmo_document_t *document,
    const nmo_edit_plan_t *plan,
    const nmo_edit_executor_options_t *options,
    nmo_edit_report_t *report);

NMO_API nmo_status_t nmo_edit_executor_execute_transaction(
    nmo_script_edit_tx_t *tx,
    const nmo_edit_plan_t *plan,
    const nmo_edit_executor_options_t *options,
    nmo_edit_report_t *report);

#ifdef __cplusplus
}
#endif

#endif /* NMO_EDIT_PLAN_H */
