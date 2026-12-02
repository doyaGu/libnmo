/**
 * @file semantic_validator_internal.h
 * @brief Internal declarations shared across semantic validator translation units.
 */

#ifndef NMO_SEMANTIC_VALIDATOR_INTERNAL_H
#define NMO_SEMANTIC_VALIDATOR_INTERNAL_H

#include "edit/nmo_semantic_validator.h"

#include "edit_op_kind_internal.h"
#include "edit_plan_internal.h"

#include "edit/nmo_behavior_edit.h"
#include "extension/nmo_behavior_registry.h"
#include "edit/nmo_edit_plan.h"
#include "core/nmo_error.h"
#include "core/nmo_parse.h"
#include "format/nmo_chunk.h"
#include "format/nmo_chunk_api.h"
#include "format/nmo_data.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/builtin/nmo_dataarray_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameterin_schemas.h"
#include "object/builtin/nmo_parameterlocal_schemas.h"
#include "object/builtin/nmo_parameteroperation_schemas.h"
#include "object/builtin/nmo_parameterout_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_manager_guids.h"
#include "type/nmo_param_guids.h"
#include "object/nmo_statesave_ids.h"
#include "object/nmo_object_enum_defs.h"
#include "type/nmo_object_guids.h"
#include "object/nmo_object_repository.h"
#include "../document/document_internal.h"
#include "object/nmo_context.h"
#include "type/nmo_operation_system.h"
#include "type/nmo_type_query.h"
#include "type/nmo_type_system.h"
#include "type/nmo_type_guids.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct semantic_manager_target {
    bool has_parameter_state;
    bool is_manager_parameter;
    nmo_guid_t type_guid;
    nmo_guid_t manager_guid;
} semantic_manager_target_t;

typedef struct semantic_op_env_t {
    nmo_document_t *document;
    nmo_context_t *ctx;
    nmo_object_repository_t *repo;
    const nmo_edit_plan_t *plan;
    size_t op_index;
    const nmo_edit_op_t *op;
    nmo_behavior_semantic_risk_t **risks;
    size_t *risk_count;
    const nmo_type_registry_t *registry;
} semantic_op_env_t;

/* Reference & scope helpers (semantic_validator_refs.c) */
nmo_status_t semantic_add_risk(
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_behavior_semantic_risk_severity_t severity,
    const char *code,
    const char *message,
    nmo_object_id_t object_id);
void *semantic_get_object_state(
    const nmo_type_registry_t *registry,
    nmo_object_t *object,
    nmo_class_id_t class_id,
    nmo_guid_t type_guid);
nmo_status_t semantic_add_missing_ref_risk(
    nmo_object_repository_t *repo,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t object_id);
nmo_status_t semantic_add_class_ref_risk(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t object_id,
    nmo_class_id_t expected_class_id,
    const char *code,
    const char *message);
nmo_status_t semantic_add_behavior_owner_ref_risk(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t object_id);
nmo_status_t semantic_add_graph_or_script_owner_ref_risk(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t object_id);
nmo_status_t semantic_add_behavior_io_ref_risk(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t object_id);
bool semantic_find_behavior_link_owner(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_object_id_t link_id,
    nmo_object_id_t *out_owner_id);
nmo_status_t semantic_add_control_endpoint_scope_risk(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t parent_behavior_id,
    nmo_object_id_t io_id);
nmo_status_t semantic_add_behavior_node_ref_risk(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t object_id);
nmo_status_t semantic_add_behavior_target_consistency_risk(
    nmo_context_t *ctx,
    nmo_object_repository_t *repo,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t behavior_id);
nmo_status_t semantic_add_behavior_prototype_consistency_risk(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t behavior_id);
nmo_status_t semantic_add_interface_policy_risks(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t behavior_id,
    nmo_script_edit_interface_mode_t mode);
bool semantic_is_parameter_object(
    const nmo_type_registry_t *registry,
    nmo_object_t *object);
nmo_status_t semantic_add_parameter_object_ref_risk(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t object_id);
nmo_status_t semantic_add_parameterin_ref_risk(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t object_id);
nmo_status_t semantic_add_plan_activation_delay_risk(
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t object_id,
    uint32_t activation_delay);
bool semantic_param_array_handle_type_guid(
    const char *handle_name,
    const char *prefix,
    const nmo_behavior_param_desc_t *params,
    uint32_t count,
    nmo_guid_t *out_type_guid);
bool semantic_handle_has_prefix(const char *handle_name, const char *prefix);
nmo_status_t semantic_add_control_handle_ref_risk(
    const nmo_edit_plan_t *plan,
    size_t ref_index,
    const char *handle_name,
    nmo_object_id_t object_id,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count);
nmo_status_t semantic_add_parameter_handle_ref_risk(
    const nmo_edit_plan_t *plan,
    size_t ref_index,
    const char *handle_name,
    nmo_object_id_t object_id,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count);
nmo_status_t semantic_validate_handle_ref(
    nmo_context_t *ctx,
    const nmo_edit_plan_t *plan,
    size_t current_index,
    size_t ref_index,
    const char *handle_name,
    nmo_object_id_t object_id,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count);

/* Type & signature helpers (semantic_validator_types.c) */
bool semantic_parameter_type_guid(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_object_id_t parameter_id,
    nmo_guid_t *out_guid);
nmo_status_t semantic_add_parameter_type_mismatch_risk(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t source_parameter_id,
    nmo_object_id_t target_parameter_id);
nmo_status_t semantic_add_parameter_type_desc_mismatch_risk(
    const nmo_type_registry_t *registry,
    const nmo_type_descriptor_t *source_type,
    const nmo_type_descriptor_t *target_type,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t object_id);
const nmo_type_descriptor_t *semantic_parameter_type_desc(
    nmo_context_t *ctx,
    const nmo_edit_plan_t *plan,
    nmo_object_repository_t *repo,
    nmo_object_id_t parameter_id);
const nmo_type_descriptor_t *semantic_type_desc_from_guid(
    nmo_context_t *ctx,
    nmo_guid_t type_guid);
const nmo_type_descriptor_t *semantic_parameter_handle_type_desc(
    nmo_context_t *ctx,
    const nmo_edit_plan_t *plan,
    size_t ref_index,
    const char *handle_name);
nmo_status_t semantic_add_operation_signature_type_risk(
    nmo_context_t *ctx,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t object_id,
    nmo_guid_t operation_guid,
    const nmo_type_descriptor_t *in1_type,
    bool has_in1,
    const nmo_type_descriptor_t *in2_type,
    bool has_in2,
    const nmo_type_descriptor_t *out_type,
    bool has_out);
const nmo_parameteroperation_state_t *semantic_parameteroperation_state(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_object_id_t operation_id);
nmo_status_t semantic_add_operation_slot_ref_risk(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t parameter_id);
nmo_status_t semantic_add_data_cell_risk(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t dataarray_id,
    uint32_t row,
    uint32_t col,
    const char *value);
nmo_status_t semantic_add_building_block_risk(
    nmo_context_t *ctx,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t parent_behavior_id,
    nmo_guid_t bb_guid);

/* Manager checks (semantic_validator_managers.c) */
semantic_manager_target_t semantic_manager_target_for_parameter(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_object_id_t parameter_id);
semantic_manager_target_t semantic_manager_target_for_type(
    const nmo_type_descriptor_t *type);
nmo_status_t semantic_add_manager_default_risks(
    nmo_document_t *document,
    nmo_context_t *ctx,
    const nmo_edit_plan_t *plan,
    size_t op_index,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t parent_behavior_id,
    nmo_guid_t bb_guid,
    nmo_manager_entry_options_t manager_entry);
nmo_status_t semantic_add_manager_value_risk(
    nmo_document_t *document,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t object_id,
    const char *value,
    nmo_manager_entry_options_t manager_entry,
    semantic_manager_target_t target);

/* Parameter & operation validators (semantic_validator_param_ops.c) */
nmo_status_t semantic_validate_set_parameter(const semantic_op_env_t *env);
nmo_status_t semantic_validate_add_parameter(const semantic_op_env_t *env);
nmo_status_t semantic_validate_parameter_end(
    const semantic_op_env_t *env,
    nmo_object_id_t id,
    const nmo_edit_handle_ref_t *ref);
nmo_status_t semantic_validate_connect_parameter(const semantic_op_env_t *env);
nmo_status_t semantic_validate_disconnect_parameter(const semantic_op_env_t *env);
nmo_status_t semantic_validate_remove_parameter(const semantic_op_env_t *env);
nmo_status_t semantic_validate_add_operation(const semantic_op_env_t *env);
nmo_status_t semantic_validate_rewire_operation(const semantic_op_env_t *env);
nmo_status_t semantic_validate_remove_operation(const semantic_op_env_t *env);

/* Graph, IO, and basic edit op dispatch (semantic_validator_graph_ops.c) */
nmo_status_t semantic_check_behavior_parent(
    const semantic_op_env_t *env,
    nmo_object_id_t behavior_id,
    const nmo_edit_handle_ref_t *ref);
nmo_status_t semantic_validate_basic_edit_op(
    nmo_document_t *document,
    nmo_context_t *ctx,
    nmo_object_repository_t *repo,
    const nmo_edit_plan_t *plan,
    size_t op_index,
    const nmo_edit_op_t *op,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count);

#endif /* NMO_SEMANTIC_VALIDATOR_INTERNAL_H */
