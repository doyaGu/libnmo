/**
 * @file nmo_script_edit.h
 * @brief Script edit transaction kernel.
 */

#ifndef NMO_SCRIPT_EDIT_H
#define NMO_SCRIPT_EDIT_H

#include "runtime/nmo_workspace.h"
#include "object/nmo_object_edit.h"
#include "nmo_types.h"
#include "core/nmo_error.h"
#include "core/nmo_guid.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nmo_context nmo_context_t;
typedef struct nmo_script_edit_tx nmo_script_edit_tx_t;
typedef struct nmo_interface_data nmo_interface_data_t;
typedef struct nmo_arena nmo_arena_t;

/*
 * Script edit transactions are the stable write-oriented behavior API.
 */
#define NMO_SCRIPT_EDIT_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_SCRIPT_EDIT_TRANSACTION_API_TIER NMO_API_TIER_STABLE_CONSUMER

typedef enum nmo_script_edit_io_kind {
    NMO_SCRIPT_EDIT_IO_INPUT = 0,
    NMO_SCRIPT_EDIT_IO_OUTPUT = 1
} nmo_script_edit_io_kind_t;

typedef enum nmo_script_edit_parameter_kind {
    NMO_SCRIPT_EDIT_PARAM_IN = 0,
    NMO_SCRIPT_EDIT_PARAM_OUT = 1,
    NMO_SCRIPT_EDIT_PARAM_LOCAL = 2,
    NMO_SCRIPT_EDIT_PARAM_SHARED = 3,
    NMO_SCRIPT_EDIT_PARAM_SETTING = 4, /* a local flagged as a setting of the block */
    NMO_SCRIPT_EDIT_PARAM_THIS = 5,    /* a graph's "This": no type, its script's owner */
    NMO_SCRIPT_EDIT_PARAM_TARGET = 6   /* the separate input of a targetable native block */
} nmo_script_edit_parameter_kind_t;

typedef enum nmo_script_edit_operation_slot_flags {
    NMO_SCRIPT_EDIT_OP_SLOT_IN1 = 1u << 0,
    NMO_SCRIPT_EDIT_OP_SLOT_IN2 = 1u << 1,
    NMO_SCRIPT_EDIT_OP_SLOT_OUT = 1u << 2
} nmo_script_edit_operation_slot_flags_t;

typedef enum nmo_script_edit_validation_flags {
    NMO_SCRIPT_EDIT_VALIDATE_REFERENCES      = 1u << 0,
    NMO_SCRIPT_EDIT_VALIDATE_BEHAVIOR_INDEX  = 1u << 1,
    NMO_SCRIPT_EDIT_VALIDATE_INTERFACE       = 1u << 2,
    NMO_SCRIPT_EDIT_VALIDATE_ROUNDTRIP_READY = 1u << 3
} nmo_script_edit_validation_flags_t;

typedef enum nmo_script_edit_interface_mode {
    NMO_SCRIPT_EDIT_INTERFACE_PRESERVE = 0,
    NMO_SCRIPT_EDIT_INTERFACE_CANONICALIZE = 1,
    NMO_SCRIPT_EDIT_INTERFACE_REMOVE = 2
} nmo_script_edit_interface_mode_t;

typedef struct nmo_script_edit_report {
    size_t created_objects;
    const nmo_object_id_t *created_object_ids;
    size_t created_object_id_count;
    size_t deleted_objects;
    size_t changed_objects;
    const nmo_object_id_t *changed_object_ids;
    size_t changed_object_id_count;
    size_t moved_links;
    size_t rewired_parameters;
    size_t interface_changes;
    size_t warnings;
    size_t errors;
} nmo_script_edit_report_t;

typedef struct nmo_script_edit_add_node_options {
    nmo_manager_entry_options_t manager_entry;
    bool no_defaults; /* no local holding each prototype default */
    bool plain_settings; /* settings without the setting flag */
    /* Inputs something gives a value later (given_inputs[i] for input parameter i):
       a message or attribute default of theirs gets no local, so it is never
       looked up in its manager; NULL for none */
    const bool *given_inputs;
    uint32_t given_input_count;
    bool exact_structure; /* create the catalog behavior shell only; caller declares every port */
} nmo_script_edit_add_node_options_t;

NMO_API nmo_status_t nmo_script_edit_begin(nmo_workspace_t *workspace,
                                           const char *label,
                                           nmo_script_edit_tx_t **out_tx);

NMO_API nmo_workspace_t *nmo_script_edit_workspace(
    nmo_script_edit_tx_t *tx);

NMO_API nmo_workspace_edit_t *nmo_script_edit_workspace_edit(
    nmo_script_edit_tx_t *tx);

NMO_API nmo_status_t nmo_script_edit_defer_destroy_objects(
    nmo_script_edit_tx_t *tx,
    const nmo_object_id_t *object_ids,
    size_t object_count);

NMO_API void nmo_script_edit_mark(nmo_script_edit_tx_t *tx,
                                  uint32_t workspace_edit_flags);

NMO_API const nmo_script_edit_report_t *nmo_script_edit_report(
    const nmo_script_edit_tx_t *tx);

NMO_API nmo_status_t nmo_script_edit_validate(nmo_script_edit_tx_t *tx,
                                              uint32_t validation_flags);

NMO_API nmo_status_t nmo_script_edit_validate_interface_refs(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t behavior_id);

NMO_API nmo_status_t nmo_script_edit_apply_interface_policy(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t behavior_id,
    nmo_script_edit_interface_mode_t mode);

typedef enum nmo_script_edit_interface_ref_kind {
    NMO_SCRIPT_EDIT_INTERFACE_REF_BEHAVIOR = 0, /**< The box of a behavior */
    NMO_SCRIPT_EDIT_INTERFACE_REF_LINK = 1      /**< A link drawn to or from a behavior */
} nmo_script_edit_interface_ref_kind_t;

/** One interface (editor layout) entry, with its IDs as the interface stores them. */
typedef struct nmo_script_edit_interface_ref {
    nmo_script_edit_interface_ref_kind_t kind;
    nmo_object_id_t interface_owner_id; /**< Behavior whose interface holds the entry (runtime ID) */
    nmo_object_id_t entry_id;           /**< Behavior, or link (0 for a parameter link) */
    nmo_object_id_t from_id;            /**< Link: the behavior it starts from */
    nmo_object_id_t to_id;              /**< Link: the behavior it ends on */
} nmo_script_edit_interface_ref_t;

/**
 * @brief List the interface entries that point at a node or at a behavior inside it.
 *
 * These are the entries a removal of the node leaves pointing at nothing when the
 * interface is preserved: the boxes of the node and of the behaviors inside it, and
 * the links drawn to or from them. The interfaces of the parent and of every behavior
 * above it are searched. An interface stores either runtime IDs or the IDs of the file
 * it was loaded from; both are resolved to runtime IDs before they are compared.
 *
 * @param workspace          Workspace
 * @param parent_behavior_id Behavior graph the node belongs to
 * @param node_id            Node (runtime ID)
 * @param out_refs           Receives the first capacity entries (may be NULL if capacity is 0)
 * @param capacity           Number of entries out_refs can hold
 * @param out_count          Receives the number of entries found, which may exceed capacity
 * @return NMO_OK, NMO_ERR_INVALID_ARGUMENT, NMO_ERR_INVALID_STATE if the workspace
 *         has no objects loaded, or NMO_ERR_NOT_FOUND if parent_behavior_id is not
 *         a behavior
 */
NMO_API nmo_status_t nmo_script_edit_find_node_interface_refs(
    nmo_workspace_t *workspace,
    nmo_object_id_t parent_behavior_id,
    nmo_object_id_t node_id,
    nmo_script_edit_interface_ref_t *out_refs,
    size_t capacity,
    size_t *out_count);

/**
 * @brief Open the parsed interface (editor layout) of a behavior for editing in place.
 *
 * Takes the snapshot a rollback restores the interface from, so every change made
 * through the returned pointers is undone if the transaction is rolled back.
 * Call nmo_script_edit_interface_changed() after the change.
 *
 * @param tx          Transaction
 * @param behavior_id Behavior that owns the interface
 * @param out_data    Receives the interface data; valid until the transaction ends
 * @param out_arena   Receives the arena new interface data must be allocated from (may be NULL)
 * @return NMO_OK, NMO_ERR_NOT_FOUND if the object is not a behavior, or
 *         NMO_ERR_INVALID_STATE if it has no parsed interface
 */
NMO_API nmo_status_t nmo_script_edit_open_interface(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t behavior_id,
    nmo_interface_data_t **out_data,
    nmo_arena_t **out_arena);

/**
 * @brief Record that the interface of a behavior was changed since it was opened.
 *
 * Marks the interface for re-encoding on save and counts the change in the report.
 */
NMO_API nmo_status_t nmo_script_edit_interface_changed(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t behavior_id);

NMO_API nmo_status_t nmo_script_edit_add_node(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t parent_behavior_id,
    nmo_guid_t bb_guid,
    const char *name,
    nmo_object_id_t *out_node_id);

NMO_API nmo_status_t nmo_script_edit_add_node_ex(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t parent_behavior_id,
    nmo_guid_t bb_guid,
    const char *name,
    const nmo_script_edit_add_node_options_t *options,
    nmo_object_id_t *out_node_id);

/**
 * Add an empty behavior graph to a graph: a behavior with no building block,
 * to which IOs, parameters, nodes, links and operations are then added.
 */
NMO_API nmo_status_t nmo_script_edit_add_graph(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t parent_behavior_id,
    const char *name,
    nmo_object_id_t *out_graph_id);

NMO_API nmo_status_t nmo_script_edit_remove_node(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t parent_behavior_id,
    nmo_object_id_t node_id,
    uint32_t delete_flags);

NMO_API nmo_status_t nmo_script_edit_add_io(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t behavior_id,
    nmo_script_edit_io_kind_t kind,
    const char *name,
    nmo_object_id_t *out_io_id);

/**
 * Rename a behavior of the graph (a node, or the script itself).
 * NMO_ERR_NOT_FOUND when node_id is not a behavior.
 */
NMO_API nmo_status_t nmo_script_edit_rename_node(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t node_id,
    const char *name);

NMO_API nmo_status_t nmo_script_edit_rename_io(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t io_id,
    const char *name);

NMO_API nmo_status_t nmo_script_edit_remove_io(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t io_id,
    bool detach_links);

NMO_API nmo_status_t nmo_script_edit_add_parameter(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t owner_behavior_id,
    nmo_script_edit_parameter_kind_t kind,
    nmo_guid_t type_guid,
    const char *name,
    nmo_object_id_t *out_parameter_id);

NMO_API nmo_status_t nmo_script_edit_set_parameter_value(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t parameter_id,
    const char *value_str);

NMO_API nmo_status_t nmo_script_edit_set_parameter_bytes(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t parameter_id,
    const uint8_t *bytes,
    size_t byte_count);

/* Give a parameter another type (see nmo_edit_plan_add_set_parameter_type()). */
/**
 * Give parameter `target_id` the value `source_id` holds, as stored: its
 * bytes, the object it names, its manager entry, or its sub-chunk (a curve, a
 * collection). The types must be compatible.
 */
NMO_API nmo_status_t nmo_script_edit_copy_parameter_value(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t target_id,
    nmo_object_id_t source_id);

/**
 * Give behavior `target_id` the flags, priority, compatible class and block
 * version behavior `source_id` has; or input parameter `target_id` the
 * enabled state input `source_id` has.
 */
NMO_API nmo_status_t nmo_script_edit_copy_attributes(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t target_id,
    nmo_object_id_t source_id);

/**
 * Give parameter `parameter_id` a sub-chunk value (a 2D curve, dependency
 * options ...), `bytes` a chunk as nmo_chunk_serialize_version1() writes one:
 * the parameter stores its value as a sub-chunk from now on.
 */
NMO_API nmo_status_t nmo_script_edit_set_parameter_subchunk(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t parameter_id,
    const uint8_t *bytes,
    size_t byte_count);

typedef enum nmo_script_edit_attributes_kind {
    NMO_SCRIPT_EDIT_ATTRIBUTES_BEHAVIOR = 0,
    NMO_SCRIPT_EDIT_ATTRIBUTES_IO = 1,
    NMO_SCRIPT_EDIT_ATTRIBUTES_INPUT = 2
} nmo_script_edit_attributes_kind_t;

/**
 * What nmo_script_edit_copy_attributes() copies: a behavior's flags,
 * priority, compatible class, block version, and (a script's) runtime and
 * scene activity flags; an IO's active state (a script's start); an input's
 * disabled state. Only the fields of `kind` count.
 */
typedef struct nmo_script_edit_attributes {
    nmo_script_edit_attributes_kind_t kind;
    uint32_t flags;
    int32_t priority;
    int32_t compatible_class_id;
    uint32_t block_version;
    uint32_t runtime_flags;
    uint32_t single_activity_flags;
    bool has_single_activity;
    bool active;
    bool disabled;
} nmo_script_edit_attributes_t;

/** The attributes of behavior, IO or input `id`. */
NMO_API nmo_status_t nmo_script_edit_get_attributes(
    nmo_workspace_t *workspace,
    nmo_object_id_t id,
    nmo_script_edit_attributes_t *out_attributes);

/**
 * Give behavior, IO or input `target_id` the attributes given (of its kind),
 * as nmo_script_edit_copy_attributes() gives it another's; not a script's
 * scene entries.
 */
NMO_API nmo_status_t nmo_script_edit_set_attributes(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t target_id,
    const nmo_script_edit_attributes_t *attributes);

/**
 * Give behavior `target_id`, a copy of `source_id` (as Lua's e:copy() makes
 * one), and every behavior in it the editor layout of its original, naming
 * the copy's objects where the original's named the original's.
 */
NMO_API nmo_status_t nmo_script_edit_copy_interface(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t target_id,
    nmo_object_id_t source_id);

/**
 * As nmo_script_edit_copy_interface(), the layout also naming the copies of
 * other subtrees copied with it: `others` holds `other_count` pairs, each a
 * copy's id then its original's.
 */
NMO_API nmo_status_t nmo_script_edit_copy_interface_ex(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t target_id,
    nmo_object_id_t source_id,
    const nmo_object_id_t *others,
    size_t other_count);

/**
 * The editor layouts of behavior `behavior_id` and every behavior in it, to
 * give a copy of it in another file (nmo_script_edit_set_interface()):
 * `out_layouts` one record a behavior, its ids this file's runtime ids, and
 * `out_labels` the ids of the subtree in the order a copy's are paired with
 * them. Both are heap memory for free().
 */
NMO_API nmo_status_t nmo_script_edit_export_layouts(
    nmo_workspace_t *workspace,
    nmo_object_id_t behavior_id,
    uint8_t **out_layouts,
    size_t *out_size,
    nmo_object_id_t **out_labels,
    size_t *out_label_count);

/** A copy given layouts of another file: its id and the labels it pairs with. */
typedef struct nmo_script_edit_layout_copy {
    nmo_object_id_t target_id;
    const nmo_object_id_t *labels;
    size_t label_count;
} nmo_script_edit_layout_copy_t;

/**
 * Give behavior `target_id`, a copy of a subtree of another file, and every
 * behavior in it the layouts nmo_script_edit_export_layouts() gave of the
 * original. Its objects are paired with `labels` in turn (they must be as
 * many), and so are those of the copies in `others` (copied with it), so an
 * id the layouts name becomes its copy's; an id no copy pairs is dropped.
 */
NMO_API nmo_status_t nmo_script_edit_set_interface(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t target_id,
    const uint8_t *layouts,
    size_t layout_size,
    const nmo_object_id_t *labels,
    size_t label_count,
    const nmo_script_edit_layout_copy_t *others,
    size_t other_count);

/**
 * List input or output parameter `parameter_id` among behavior `behavior_id`'s
 * own too (its inputs or outputs, by its class): a block's input a graph
 * shows on its interface, one object both list.
 */
NMO_API nmo_status_t nmo_script_edit_list_parameter(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t behavior_id,
    nmo_object_id_t parameter_id);

/**
 * Put node `node_id` just before node `before_id` in the list of nodes of the
 * graph holding both (the order they run in a frame).
 */
NMO_API nmo_status_t nmo_script_edit_move_node(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t node_id,
    nmo_object_id_t before_id);

/**
 * Make parameter `parameter_id`, which holds an object, hold object
 * `object_id` instead.
 */
NMO_API nmo_status_t nmo_script_edit_set_parameter_object(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t parameter_id,
    nmo_object_id_t object_id);

NMO_API nmo_status_t nmo_script_edit_set_parameter_type(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t parameter_id,
    nmo_guid_t type_guid);

NMO_API nmo_status_t nmo_script_edit_ensure_input_parameter_source(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t parameter_in_id,
    nmo_object_id_t *out_source_parameter_id);

/**
 * Make input `target` read `source`; or, with an output parameter as the
 * source and a local or an output as the target, make the output write into
 * it as well (a destination of the output, of any type, as CK converts it).
 */
NMO_API nmo_status_t nmo_script_edit_connect_parameter(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t source_parameter_id,
    nmo_object_id_t target_parameter_id);

NMO_API nmo_status_t nmo_script_edit_disconnect_parameter(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t target_parameter_id);

NMO_API nmo_status_t nmo_script_edit_remove_parameter(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t parameter_id,
    bool detach);

NMO_API nmo_status_t nmo_script_edit_add_behavior_link(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t parent_behavior_id,
    nmo_object_id_t from_io_id,
    nmo_object_id_t to_io_id,
    uint32_t activation_delay,
    nmo_object_id_t *out_link_id);

NMO_API nmo_status_t nmo_script_edit_rewire_behavior_link(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t link_id,
    nmo_object_id_t from_io_id,
    nmo_object_id_t to_io_id);

NMO_API nmo_status_t nmo_script_edit_set_behavior_link_delay(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t link_id,
    uint32_t activation_delay);

NMO_API nmo_status_t nmo_script_edit_remove_behavior_link(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t parent_behavior_id,
    nmo_object_id_t link_id);

NMO_API nmo_status_t nmo_script_edit_add_operation(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t parent_behavior_id,
    nmo_guid_t operation_guid,
    nmo_object_id_t in1_parameter_id,
    nmo_object_id_t in2_parameter_id,
    nmo_object_id_t out_parameter_id,
    nmo_object_id_t *out_operation_id);

/* As nmo_script_edit_add_operation, the signature the one giving
 * `result_type_guid` (when not null) among those the inputs fit, and the
 * input slots typed `in1_type_guid` and `in2_type_guid` and the output
 * `result_type_guid` when not null, as CKBehavior::CreateParameterOperation
 * types them. The output keeps no value, as the original saves it. */
NMO_API nmo_status_t nmo_script_edit_add_operation_ex(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t parent_behavior_id,
    nmo_guid_t operation_guid,
    nmo_guid_t result_type_guid,
    nmo_guid_t in1_type_guid,
    nmo_guid_t in2_type_guid,
    nmo_object_id_t in1_parameter_id,
    nmo_object_id_t in2_parameter_id,
    nmo_object_id_t out_parameter_id,
    nmo_object_id_t *out_operation_id);

NMO_API nmo_status_t nmo_script_edit_rewire_operation(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t operation_id,
    uint32_t slot_flags,
    nmo_object_id_t in1_parameter_id,
    nmo_object_id_t in2_parameter_id,
    nmo_object_id_t out_parameter_id);

NMO_API nmo_status_t nmo_script_edit_remove_operation(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t operation_id);

NMO_API nmo_status_t nmo_script_edit_commit(nmo_script_edit_tx_t *tx);
NMO_API void nmo_script_edit_rollback(nmo_script_edit_tx_t *tx);

#ifdef __cplusplus
}
#endif

#endif /* NMO_SCRIPT_EDIT_H */
