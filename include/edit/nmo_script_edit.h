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
    NMO_SCRIPT_EDIT_PARAM_SHARED = 3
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

NMO_API nmo_status_t nmo_script_edit_ensure_input_parameter_source(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t parameter_in_id,
    nmo_object_id_t *out_source_parameter_id);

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
