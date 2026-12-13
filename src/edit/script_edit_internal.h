/**
 * @file script_edit_internal.h
 * @brief Internal declarations shared by the script edit translation units.
 */

#ifndef NMO_SCRIPT_EDIT_INTERNAL_H
#define NMO_SCRIPT_EDIT_INTERNAL_H

#include "edit/nmo_script_edit.h"
#include "core/nmo_array.h"
#include "core/nmo_hash_table.h"

#include "behavior/nmo_behavior_analyze.h"
#include "../document/document_internal.h"
#include "object/nmo_ref_graph.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/builtin/nmo_behaviorlink_schemas.h"
#include "object/builtin/nmo_parameterin_schemas.h"
#include "object/builtin/nmo_parameterout_schemas.h"
#include "object/builtin/nmo_parameteroperation_schemas.h"

typedef struct script_edit_removed_io_ref {
    nmo_object_id_t owner_behavior_id;
    nmo_port_kind_t kind;
    size_t removed_index;
} script_edit_removed_io_ref_t;

struct nmo_script_edit_tx {
    nmo_context_t *ctx;
    nmo_document_t *document;
    nmo_document_edit_t *edit;
    nmo_script_edit_report_t report;
    uint32_t document_edit_flags;
    nmo_array_t deferred_destroy_ids;
    nmo_array_t created_object_ids;
    nmo_array_t changed_object_ids;
    nmo_ref_edge_t *baseline_broken_refs;
    size_t baseline_broken_ref_count;
    nmo_hash_table_t *baseline_shared_sources;
    nmo_behavior_interface_diagnostics_t baseline_interface_diag;
    nmo_array_t removed_io_refs;
    bool finished;
};

nmo_status_t script_edit_capture_shared_sources(nmo_script_edit_tx_t *tx);

nmo_status_t script_edit_note_changed_id(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t object_id);

nmo_status_t script_edit_note_created_id(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t object_id);

nmo_status_t script_edit_append_deferred_destroy(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t object_id);

nmo_status_t script_edit_append_removed_io_ref(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t owner_behavior_id,
    nmo_port_kind_t kind,
    size_t removed_index);

nmo_status_t script_edit_check_shared_source(
    const nmo_type_registry_t *registry, nmo_object_repository_t *repo,
    nmo_object_id_t target_id, nmo_object_id_t source_id, nmo_hash_table_t *visited);

void *script_edit_get_object_state(
    const nmo_type_registry_t *registry,
    nmo_object_t *object,
    nmo_class_id_t class_id,
    nmo_guid_t type_guid);

void *script_edit_find_state_in_repo(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_object_id_t object_id,
    nmo_class_id_t class_id,
    nmo_guid_t type_guid,
    nmo_object_t **out_object);

nmo_behavior_state_t *script_edit_find_behavior_state_in_repo(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_object_id_t behavior_id,
    nmo_object_t **out_object);

nmo_behavior_state_t *script_edit_find_behavior_state(
    nmo_document_t *document,
    nmo_object_id_t behavior_id,
    nmo_object_t **out_object);

nmo_behaviorlink_state_t *script_edit_find_link_state_in_repo(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_object_id_t link_id,
    nmo_object_t **out_object);

nmo_parameterin_state_t *script_edit_find_parameterin_state_in_repo(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_object_id_t parameter_id,
    nmo_object_t **out_object);

nmo_parameterout_state_t *script_edit_find_parameterout_state_in_repo(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_object_id_t parameter_id,
    nmo_object_t **out_object);

nmo_parameteroperation_state_t *script_edit_find_operation_state_in_repo(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_object_id_t operation_id,
    nmo_object_t **out_object);

nmo_class_id_t script_edit_get_parameter_connection_state(
    const nmo_type_registry_t *registry,
    nmo_object_t *object,
    void **out_state);

void script_edit_update_behavior_save_flags(
    nmo_behavior_state_t *state);

nmo_status_t script_edit_create_runtime_object(
    nmo_script_edit_tx_t *tx,
    nmo_class_id_t class_id,
    const char *name,
    nmo_guid_t type_guid,
    nmo_object_id_t *out_object_id);

nmo_status_t script_edit_create_io_object(
    nmo_script_edit_tx_t *tx,
    const char *name,
    nmo_script_edit_io_kind_t kind,
    nmo_object_id_t *out_io_id);

nmo_status_t script_edit_require_behavior_index(
    nmo_script_edit_tx_t *tx,
    const nmo_behavior_index_t **out_index);

bool script_edit_is_pending_destroy(
    const nmo_script_edit_tx_t *tx,
    nmo_object_id_t object_id);

bool script_edit_behavior_is_direct_graph_member(
    nmo_document_t *document,
    nmo_object_id_t parent_behavior_id,
    nmo_object_id_t behavior_id);

bool script_edit_behavior_is_graph_member(
    nmo_document_t *document,
    nmo_object_id_t root_behavior_id,
    nmo_object_id_t behavior_id);

/* Whether graph `graph_id` (its operations) may read `parameter_id`: one of
 * the graph's, of a block in it, of a graph holding it, or a local of any
 * behavior, as Virtools allows */
bool script_edit_graph_can_read(nmo_script_edit_tx_t *tx,
                                const nmo_behavior_index_t *index,
                                nmo_object_id_t graph_id,
                                nmo_object_id_t parameter_id);

bool script_edit_find_direct_parent_behavior(
    nmo_document_t *document,
    nmo_object_id_t behavior_id,
    nmo_object_id_t *out_parent_behavior_id);

bool script_edit_find_parent_graph_io_owner(
    nmo_document_t *document,
    const nmo_behavior_index_t *index,
    nmo_object_id_t parent_behavior_id,
    nmo_object_id_t io_id,
    const nmo_port_owner_t **out_owner);

nmo_status_t script_edit_create_parameter_object(
    nmo_script_edit_tx_t *tx,
    nmo_class_id_t class_id,
    nmo_object_id_t owner_id,
    const char *name,
    nmo_guid_t type_guid,
    const char *default_value,
    const nmo_manager_entry_options_t *manager_entry,
    nmo_object_id_t *out_parameter_id);

bool script_edit_find_parameter_owner(
    const nmo_behavior_index_t *index,
    nmo_object_id_t parameter_id,
    const nmo_port_owner_t **out_owner);

/* Like script_edit_find_parameter_owner, but also finds the slots of operations
 * and the values input parameters hold, which the behavior index does not list.
 * The owner of those has index -1. */
bool script_edit_resolve_parameter_owner(
    nmo_script_edit_tx_t *tx,
    const nmo_behavior_index_t *index,
    nmo_object_id_t parameter_id,
    nmo_port_owner_t *out_owner);

bool script_edit_parameter_has_live_connections(
    const nmo_script_edit_tx_t *tx,
    nmo_object_id_t parameter_id);

nmo_status_t script_edit_detach_parameter_references(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t parameter_id);

/* The behavior whose locals hold the values of inputs owned by
 * `input_owner_id` (a block: its graph; an operation: its graph), as
 * Virtools Dev keeps them. */
nmo_object_id_t script_edit_input_value_holder(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t input_owner_id);

/* Remove local `local_id` from `holder_id` and destroy it, when it is one of
 * the holder's locals and nothing reads or writes it. */
nmo_status_t script_edit_drop_unused_value_local(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t holder_id,
    nmo_object_id_t local_id);

bool script_edit_is_parameter_reference_object(
    const nmo_type_registry_t *registry,
    nmo_object_t *object);

nmo_parameter_state_t *script_edit_get_value_parameter_state(
    const nmo_type_registry_t *registry,
    nmo_object_t *object);

bool script_edit_parameterout_has_destination(
    const nmo_parameterout_state_t *state,
    nmo_object_id_t destination_id);

/* Turns a behavior into a function building block with the given
 * prototype. With clear_graph, sub-behaviors, links, operations and local
 * parameters are dropped too. */
nmo_status_t script_edit_make_building_block(
    nmo_document_edit_t *edit,
    nmo_behavior_state_t *state,
    nmo_guid_t block_guid,
    uint32_t block_version,
    bool clear_graph);

/* Renames a behavior of the document through edit; nmo_script_edit_rename_node
 * and the rewrites that hold only a document edit share it. */
nmo_status_t script_edit_rename_behavior(
    nmo_document_t *document,
    nmo_document_edit_t *edit,
    nmo_object_id_t behavior_id,
    const char *name);

nmo_status_t script_edit_parameterout_append_destination(
    nmo_script_edit_tx_t *tx,
    nmo_parameterout_state_t *state,
    nmo_object_id_t destination_id);

/* Undo for an output's list of destinations alone: the value it holds keeps
 * its own undo, which a restore of the whole struct would undercut. */
nmo_status_t script_edit_snapshot_parameterout_destinations(
    nmo_script_edit_tx_t *tx,
    nmo_parameterout_state_t *state);

/* Destination list edits on a pOut source. Sources that are not pOut are
 * left unchanged. */
nmo_status_t script_edit_add_parameter_destination(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t source_parameter_id,
    nmo_object_id_t destination_id);

nmo_status_t script_edit_remove_parameter_destination(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t source_parameter_id,
    nmo_object_id_t destination_id);

nmo_status_t script_edit_append_operation_slot_destroy_objects(
    nmo_script_edit_tx_t *tx,
    const nmo_parameteroperation_state_t *operation);

nmo_guid_t script_edit_parameter_type_guid_from_object(
    const nmo_type_registry_t *registry,
    nmo_object_t *object);

#endif /* NMO_SCRIPT_EDIT_INTERNAL_H */
