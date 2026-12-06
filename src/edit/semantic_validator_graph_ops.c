#include "semantic_validator_internal.h"

#include <string.h>

nmo_status_t semantic_check_behavior_parent(const semantic_op_env_t *env,
                                                   nmo_object_id_t behavior_id,
                                                   const nmo_edit_handle_ref_t *ref)
{
    if (ref->has_ref) {
        NMO_RETURN_IF_ERROR(semantic_validate_handle_ref(
            env->ctx, env->plan, env->op_index, ref->operation_index, ref->handle_name,
            env->op->primary_id, env->risks, env->risk_count));
        const nmo_edit_op_t *ref_op = nmo_edit_plan_get(env->plan, ref->operation_index);
        if (ref_op != NULL && ref->handle_name != NULL && strcmp(ref->handle_name, "node") == 0 &&
            (ref_op->kind == NMO_EDIT_OP_ADD_NODE || ref_op->kind == NMO_EDIT_OP_ADD_GRAPH)) {
            return NMO_OK;
        }
        return semantic_add_risk(env->risks, env->risk_count, NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
                                 "behavior_owner_type_mismatch",
                                 "Edit operation expects a behavior owner", env->op->primary_id);
    }
    NMO_RETURN_IF_ERROR(semantic_add_missing_ref_risk(
        env->repo, env->risks, env->risk_count, behavior_id));
    return semantic_add_behavior_owner_ref_risk(
        env->registry, env->repo, env->risks, env->risk_count, behavior_id);
}

static nmo_status_t semantic_validate_add_graph(const semantic_op_env_t *env)
{
    if (!env->op->data.add_node.parent_ref.has_ref &&
        env->op->data.add_node.parent_behavior_id == 0u) {
        return NMO_OK; /* a script of no object */
    }
    if (!env->op->data.add_node.parent_ref.has_ref) {
        /* a graph of a graph, or a script of an object */
        NMO_RETURN_IF_ERROR(semantic_add_missing_ref_risk(
            env->repo, env->risks, env->risk_count, env->op->data.add_node.parent_behavior_id));
        return semantic_add_graph_or_script_owner_ref_risk(
            env->registry, env->repo, env->risks, env->risk_count,
            env->op->data.add_node.parent_behavior_id);
    }
    return semantic_check_behavior_parent(env, env->op->data.add_node.parent_behavior_id,
                                          &env->op->data.add_node.parent_ref);
}

static nmo_status_t semantic_validate_add_node(const semantic_op_env_t *env)
{
    nmo_document_t *document = env->document;
    nmo_context_t *ctx = env->ctx;
    nmo_object_repository_t *repo = env->repo;
    const nmo_edit_op_t *op = env->op;
    nmo_behavior_semantic_risk_t **risks = env->risks;
    size_t *risk_count = env->risk_count;
    const nmo_type_registry_t *registry = env->registry;

    (void)repo;
    (void)registry;
    NMO_RETURN_IF_ERROR(semantic_check_behavior_parent(
        env, op->data.add_node.parent_behavior_id, &op->data.add_node.parent_ref));
    if (op->data.add_node.has_options && op->data.add_node.options.exact_structure) {
        return NMO_OK; /* caller builds every port explicitly; unknown BB GUIDs allowed */
    }
    NMO_RETURN_IF_ERROR(semantic_add_building_block_risk(
        ctx,
        risks,
        risk_count,
        op->data.add_node.parent_behavior_id,
        op->data.add_node.bb_guid));
    if (op->data.add_node.has_options && op->data.add_node.options.no_defaults) {
        return NMO_OK; /* no default values to find in the managers */
    }
    return semantic_add_manager_default_risks(
        document,
        ctx,
        env->plan,
        env->op_index,
        risks,
        risk_count,
        op->data.add_node.parent_behavior_id,
        op->data.add_node.bb_guid,
        op->data.add_node.has_options
            ? op->data.add_node.options.manager_entry
            : nmo_manager_entry_options_default());
}

static nmo_status_t semantic_validate_remove_node(const semantic_op_env_t *env)
{
    nmo_object_repository_t *repo = env->repo;
    const nmo_edit_op_t *op = env->op;
    nmo_behavior_semantic_risk_t **risks = env->risks;
    size_t *risk_count = env->risk_count;
    const nmo_type_registry_t *registry = env->registry;

    if (op->data.remove_node.parent_behavior_id == 0u) {
        /* a script of no object */
        NMO_RETURN_IF_ERROR(semantic_add_missing_ref_risk(
            repo, risks, risk_count, op->data.remove_node.node_id));
        return semantic_add_behavior_node_ref_risk(
            registry, repo, risks, risk_count, op->data.remove_node.node_id);
    }
    NMO_RETURN_IF_ERROR(semantic_add_missing_ref_risk(
        repo, risks, risk_count,
        op->data.remove_node.parent_behavior_id));
    NMO_RETURN_IF_ERROR(semantic_add_graph_or_script_owner_ref_risk(
        registry,
        repo,
        risks,
        risk_count,
        op->data.remove_node.parent_behavior_id));
    NMO_RETURN_IF_ERROR(semantic_add_missing_ref_risk(
        repo, risks, risk_count, op->data.remove_node.node_id));
    return semantic_add_behavior_node_ref_risk(
        registry, repo, risks, risk_count, op->data.remove_node.node_id);
}

static nmo_status_t semantic_validate_add_io(const semantic_op_env_t *env)
{
    nmo_object_repository_t *repo = env->repo;
    const nmo_edit_op_t *op = env->op;
    nmo_behavior_semantic_risk_t **risks = env->risks;
    size_t *risk_count = env->risk_count;
    const nmo_type_registry_t *registry = env->registry;

    (void)repo;
    (void)risks;
    (void)risk_count;
    (void)registry;
    return semantic_check_behavior_parent(env, op->data.add_io.behavior_id,
                                          &op->data.add_io.behavior_ref);
}

static nmo_status_t semantic_validate_rename_io(const semantic_op_env_t *env)
{
    nmo_object_repository_t *repo = env->repo;
    const nmo_edit_op_t *op = env->op;
    nmo_behavior_semantic_risk_t **risks = env->risks;
    size_t *risk_count = env->risk_count;
    const nmo_type_registry_t *registry = env->registry;

    NMO_RETURN_IF_ERROR(semantic_add_missing_ref_risk(
        repo, risks, risk_count, op->data.rename_io.io_id));
    return semantic_add_behavior_io_ref_risk(
        registry, repo, risks, risk_count, op->data.rename_io.io_id);
}

static nmo_status_t semantic_validate_remove_io(const semantic_op_env_t *env)
{
    nmo_object_repository_t *repo = env->repo;
    const nmo_edit_op_t *op = env->op;
    nmo_behavior_semantic_risk_t **risks = env->risks;
    size_t *risk_count = env->risk_count;
    const nmo_type_registry_t *registry = env->registry;

    if (op->data.remove_io.io_ref.has_ref) {
        NMO_RETURN_IF_ERROR(semantic_validate_handle_ref(
            env->ctx, env->plan, env->op_index, op->data.remove_io.io_ref.operation_index,
            op->data.remove_io.io_ref.handle_name, op->primary_id, risks, risk_count));
        return semantic_add_control_handle_ref_risk(
            env->plan, op->data.remove_io.io_ref.operation_index,
            op->data.remove_io.io_ref.handle_name, op->primary_id, risks, risk_count);
    }
    NMO_RETURN_IF_ERROR(semantic_add_missing_ref_risk(
        repo, risks, risk_count, op->data.remove_io.io_id));
    return semantic_add_behavior_io_ref_risk(
        registry, repo, risks, risk_count, op->data.remove_io.io_id);
}

static nmo_status_t semantic_validate_add_behavior_link(const semantic_op_env_t *env)
{
    nmo_context_t *ctx = env->ctx;
    nmo_object_repository_t *repo = env->repo;
    const nmo_edit_plan_t *plan = env->plan;
    size_t op_index = env->op_index;
    const nmo_edit_op_t *op = env->op;
    nmo_behavior_semantic_risk_t **risks = env->risks;
    size_t *risk_count = env->risk_count;
    const nmo_type_registry_t *registry = env->registry;

    NMO_RETURN_IF_ERROR(semantic_check_behavior_parent(
        env, op->data.add_link.parent_behavior_id, &op->data.add_link.parent_ref));
    if (!op->data.add_link.from_io_ref.has_ref) {
        NMO_RETURN_IF_ERROR(semantic_add_missing_ref_risk(
            repo, risks, risk_count, op->data.add_link.from_io_id));
        NMO_RETURN_IF_ERROR(semantic_add_class_ref_risk(
            registry,
            repo,
            risks,
            risk_count,
            op->data.add_link.from_io_id,
            NMO_CID_BEHAVIORIO,
            "control_endpoint_type_mismatch",
            "Control-flow link endpoint must be a behavior IO"));
        NMO_RETURN_IF_ERROR(semantic_add_control_endpoint_scope_risk(
            registry,
            repo,
            risks,
            risk_count,
            op->data.add_link.parent_behavior_id,
            op->data.add_link.from_io_id));
    } else {
        NMO_RETURN_IF_ERROR(semantic_validate_handle_ref(
            ctx,
            plan,
            op_index,
            op->data.add_link.from_io_ref.operation_index,
            op->data.add_link.from_io_ref.handle_name,
            op->primary_id,
            risks,
            risk_count));
        NMO_RETURN_IF_ERROR(semantic_add_control_handle_ref_risk(
            plan,
            op->data.add_link.from_io_ref.operation_index,
            op->data.add_link.from_io_ref.handle_name,
            op->primary_id,
            risks,
            risk_count));
    }
    if (!op->data.add_link.to_io_ref.has_ref) {
        NMO_RETURN_IF_ERROR(semantic_add_missing_ref_risk(
            repo, risks, risk_count, op->data.add_link.to_io_id));
        NMO_RETURN_IF_ERROR(semantic_add_class_ref_risk(
            registry,
            repo,
            risks,
            risk_count,
            op->data.add_link.to_io_id,
            NMO_CID_BEHAVIORIO,
            "control_endpoint_type_mismatch",
            "Control-flow link endpoint must be a behavior IO"));
        NMO_RETURN_IF_ERROR(semantic_add_control_endpoint_scope_risk(
            registry,
            repo,
            risks,
            risk_count,
            op->data.add_link.parent_behavior_id,
            op->data.add_link.to_io_id));
    } else {
        NMO_RETURN_IF_ERROR(semantic_validate_handle_ref(
            ctx,
            plan,
            op_index,
            op->data.add_link.to_io_ref.operation_index,
            op->data.add_link.to_io_ref.handle_name,
            op->primary_id,
            risks,
            risk_count));
        NMO_RETURN_IF_ERROR(semantic_add_control_handle_ref_risk(
            plan,
            op->data.add_link.to_io_ref.operation_index,
            op->data.add_link.to_io_ref.handle_name,
            op->primary_id,
            risks,
            risk_count));
    }
    return semantic_add_plan_activation_delay_risk(
        risks,
        risk_count,
        op->data.add_link.parent_behavior_id,
        op->data.add_link.activation_delay);
}

static nmo_status_t semantic_validate_rewire_behavior_link(const semantic_op_env_t *env)
{
    nmo_object_repository_t *repo = env->repo;
    const nmo_edit_op_t *op = env->op;
    nmo_behavior_semantic_risk_t **risks = env->risks;
    size_t *risk_count = env->risk_count;
    const nmo_type_registry_t *registry = env->registry;

    nmo_object_id_t link_owner_id = 0u;
    NMO_RETURN_IF_ERROR(semantic_add_missing_ref_risk(
        repo, risks, risk_count, op->data.rewire_link.link_id));
    NMO_RETURN_IF_ERROR(semantic_add_class_ref_risk(
        registry,
        repo,
        risks,
        risk_count,
        op->data.rewire_link.link_id,
        NMO_CID_BEHAVIORLINK,
        "control_link_type_mismatch",
        "Control-flow link operation expects a behavior link"));
    (void)semantic_find_behavior_link_owner(
        registry, repo, op->data.rewire_link.link_id, &link_owner_id);
    if (op->data.rewire_link.from_io_ref.has_ref) {
        NMO_RETURN_IF_ERROR(semantic_validate_handle_ref(
            env->ctx, env->plan, env->op_index, op->data.rewire_link.from_io_ref.operation_index,
            op->data.rewire_link.from_io_ref.handle_name, op->primary_id, risks, risk_count));
        NMO_RETURN_IF_ERROR(semantic_add_control_handle_ref_risk(
            env->plan, op->data.rewire_link.from_io_ref.operation_index,
            op->data.rewire_link.from_io_ref.handle_name, op->primary_id, risks, risk_count));
    } else {
        NMO_RETURN_IF_ERROR(semantic_add_missing_ref_risk(
            repo, risks, risk_count, op->data.rewire_link.from_io_id));
        NMO_RETURN_IF_ERROR(semantic_add_class_ref_risk(
            registry,
            repo,
            risks,
            risk_count,
            op->data.rewire_link.from_io_id,
            NMO_CID_BEHAVIORIO,
            "control_endpoint_type_mismatch",
            "Control-flow link endpoint must be a behavior IO"));
        NMO_RETURN_IF_ERROR(semantic_add_control_endpoint_scope_risk(
            registry,
            repo,
            risks,
            risk_count,
            link_owner_id,
            op->data.rewire_link.from_io_id));
    }
    if (op->data.rewire_link.to_io_ref.has_ref) {
        NMO_RETURN_IF_ERROR(semantic_validate_handle_ref(
            env->ctx, env->plan, env->op_index, op->data.rewire_link.to_io_ref.operation_index,
            op->data.rewire_link.to_io_ref.handle_name, op->primary_id, risks, risk_count));
        return semantic_add_control_handle_ref_risk(
            env->plan, op->data.rewire_link.to_io_ref.operation_index,
            op->data.rewire_link.to_io_ref.handle_name, op->primary_id, risks, risk_count);
    }
    NMO_RETURN_IF_ERROR(semantic_add_missing_ref_risk(
        repo, risks, risk_count, op->data.rewire_link.to_io_id));
    NMO_RETURN_IF_ERROR(semantic_add_class_ref_risk(
        registry,
        repo,
        risks,
        risk_count,
        op->data.rewire_link.to_io_id,
        NMO_CID_BEHAVIORIO,
        "control_endpoint_type_mismatch",
        "Control-flow link endpoint must be a behavior IO"));
    NMO_RETURN_IF_ERROR(semantic_add_control_endpoint_scope_risk(
        registry,
        repo,
        risks,
        risk_count,
        link_owner_id,
        op->data.rewire_link.to_io_id));
    return NMO_OK;
}

static nmo_status_t semantic_validate_set_behavior_link_delay(const semantic_op_env_t *env)
{
    nmo_object_repository_t *repo = env->repo;
    const nmo_edit_op_t *op = env->op;
    nmo_behavior_semantic_risk_t **risks = env->risks;
    size_t *risk_count = env->risk_count;
    const nmo_type_registry_t *registry = env->registry;

    NMO_RETURN_IF_ERROR(semantic_add_missing_ref_risk(
        repo, risks, risk_count, op->data.set_link_delay.link_id));
    NMO_RETURN_IF_ERROR(semantic_add_class_ref_risk(
        registry,
        repo,
        risks,
        risk_count,
        op->data.set_link_delay.link_id,
        NMO_CID_BEHAVIORLINK,
        "control_link_type_mismatch",
        "Control-flow link operation expects a behavior link"));
    return semantic_add_plan_activation_delay_risk(
        risks,
        risk_count,
        op->data.set_link_delay.link_id,
        op->data.set_link_delay.activation_delay);
}

static nmo_status_t semantic_validate_remove_behavior_link(const semantic_op_env_t *env)
{
    nmo_object_repository_t *repo = env->repo;
    const nmo_edit_op_t *op = env->op;
    nmo_behavior_semantic_risk_t **risks = env->risks;
    size_t *risk_count = env->risk_count;
    const nmo_type_registry_t *registry = env->registry;

    NMO_RETURN_IF_ERROR(semantic_add_missing_ref_risk(
        repo, risks, risk_count, op->data.remove_link.parent_behavior_id));
    NMO_RETURN_IF_ERROR(semantic_add_behavior_owner_ref_risk(
        registry,
        repo,
        risks,
        risk_count,
        op->data.remove_link.parent_behavior_id));
    NMO_RETURN_IF_ERROR(semantic_add_missing_ref_risk(
        repo, risks, risk_count, op->data.remove_link.link_id));
    return semantic_add_class_ref_risk(
        registry,
        repo,
        risks,
        risk_count,
        op->data.remove_link.link_id,
        NMO_CID_BEHAVIORLINK,
        "control_link_type_mismatch",
        "Control-flow link operation expects a behavior link");
}

static nmo_status_t semantic_validate_interface_policy(const semantic_op_env_t *env)
{
    nmo_object_repository_t *repo = env->repo;
    const nmo_edit_op_t *op = env->op;
    nmo_behavior_semantic_risk_t **risks = env->risks;
    size_t *risk_count = env->risk_count;
    const nmo_type_registry_t *registry = env->registry;

    NMO_RETURN_IF_ERROR(semantic_add_missing_ref_risk(
        repo, risks, risk_count, op->data.interface_policy.behavior_id));
    NMO_RETURN_IF_ERROR(semantic_add_behavior_owner_ref_risk(
        registry, repo, risks, risk_count,
        op->data.interface_policy.behavior_id));
    return semantic_add_interface_policy_risks(
        registry,
        repo,
        risks,
        risk_count,
        op->data.interface_policy.behavior_id,
        op->data.interface_policy.mode);
}

static nmo_status_t semantic_validate_set_data_cell(const semantic_op_env_t *env)
{
    nmo_document_t *document = env->document;
    nmo_object_repository_t *repo = env->repo;
    const nmo_edit_op_t *op = env->op;
    nmo_behavior_semantic_risk_t **risks = env->risks;
    size_t *risk_count = env->risk_count;

    return semantic_add_data_cell_risk(
        nmo_document_internal_type_registry(document),
        repo,
        risks,
        risk_count,
        op->data.data_cell.dataarray_id,
        op->data.data_cell.row,
        op->data.data_cell.col,
        op->data.data_cell.value);
}

static nmo_status_t semantic_validate_replace_bb(const semantic_op_env_t *env)
{
    nmo_context_t *ctx = env->ctx;
    nmo_object_repository_t *repo = env->repo;
    const nmo_edit_op_t *op = env->op;
    nmo_behavior_semantic_risk_t **risks = env->risks;
    size_t *risk_count = env->risk_count;
    const nmo_type_registry_t *registry = env->registry;

    NMO_RETURN_IF_ERROR(semantic_add_missing_ref_risk(
        repo, risks, risk_count,
        op->data.replace_bb.desc.behavior_id));
    NMO_RETURN_IF_ERROR(semantic_add_behavior_owner_ref_risk(
        registry,
        repo,
        risks,
        risk_count,
        op->data.replace_bb.desc.behavior_id));
    NMO_RETURN_IF_ERROR(semantic_add_behavior_target_consistency_risk(
        ctx,
        repo,
        risks,
        risk_count,
        op->data.replace_bb.desc.behavior_id));
    NMO_RETURN_IF_ERROR(semantic_add_behavior_prototype_consistency_risk(
        registry,
        repo,
        risks,
        risk_count,
        op->data.replace_bb.desc.behavior_id));
    return semantic_add_building_block_risk(
        ctx,
        risks,
        risk_count,
        op->data.replace_bb.desc.behavior_id,
        op->data.replace_bb.desc.block_guid);
}

nmo_status_t semantic_validate_basic_edit_op(
    nmo_document_t *document,
    nmo_context_t *ctx,
    nmo_object_repository_t *repo,
    const nmo_edit_plan_t *plan,
    size_t op_index,
    const nmo_edit_op_t *op,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count)
{
    if (op == NULL) {
        return NMO_OK;
    }
    const nmo_type_registry_t *registry =
        nmo_document_internal_type_registry(document);
    const semantic_op_env_t env = {
        .document = document,
        .ctx = ctx,
        .repo = repo,
        .plan = plan,
        .op_index = op_index,
        .op = op,
        .risks = risks,
        .risk_count = risk_count,
        .registry = registry,
    };

    switch (op->kind) {
    case NMO_EDIT_OP_SET_PARAMETER_VALUE:
    case NMO_EDIT_OP_SET_PARAMETER_BYTES:
        return semantic_validate_set_parameter(&env);
    case NMO_EDIT_OP_ADD_NODE:
        return semantic_validate_add_node(&env);
    case NMO_EDIT_OP_ADD_GRAPH:
        return semantic_validate_add_graph(&env);
    case NMO_EDIT_OP_COPY_PARAMETER_VALUE:
        NMO_RETURN_IF_ERROR(semantic_validate_parameter_end(
            &env, op->primary_id, &op->data.copy_value.target_ref));
        return semantic_validate_parameter_end(&env, op->data.copy_value.source_id,
                                               &op->data.copy_value.source_ref);
    case NMO_EDIT_OP_MOVE_NODE:
        NMO_RETURN_IF_ERROR(semantic_check_behavior_parent(&env, op->primary_id,
                                                           &op->data.copy_value.target_ref));
        return semantic_check_behavior_parent(&env, op->data.copy_value.source_id,
                                              &op->data.copy_value.source_ref);
    case NMO_EDIT_OP_SET_PARAMETER_OBJECT:
        /* the object may be of any class: checked when the step runs */
        NMO_RETURN_IF_ERROR(semantic_validate_parameter_end(
            &env, op->primary_id, &op->data.copy_value.target_ref));
        return semantic_add_missing_ref_risk(repo, risks, risk_count,
                                             op->data.copy_value.source_id);
    case NMO_EDIT_OP_LIST_PARAMETER:
        NMO_RETURN_IF_ERROR(semantic_check_behavior_parent(&env, op->primary_id,
                                                           &op->data.copy_value.target_ref));
        return semantic_validate_parameter_end(&env, op->data.copy_value.source_id,
                                               &op->data.copy_value.source_ref);
    case NMO_EDIT_OP_COPY_ATTRIBUTES:
    case NMO_EDIT_OP_COPY_INTERFACE:
        /* a behavior or an input: its kind is checked when the step runs */
        if (op->data.copy_value.target_ref.has_ref) {
            NMO_RETURN_IF_ERROR(semantic_validate_handle_ref(
                ctx, plan, env.op_index, op->data.copy_value.target_ref.operation_index,
                op->data.copy_value.target_ref.handle_name, op->primary_id, risks, risk_count));
        } else {
            NMO_RETURN_IF_ERROR(semantic_add_missing_ref_risk(repo, risks, risk_count,
                                                              op->primary_id));
        }
        return semantic_add_missing_ref_risk(repo, risks, risk_count,
                                             op->data.copy_value.source_id);
    case NMO_EDIT_OP_SET_PARAMETER_SUBCHUNK:
        return semantic_validate_parameter_end(&env, op->primary_id,
                                               &op->data.set_bytes.parameter_ref);
    case NMO_EDIT_OP_SET_ATTRIBUTES:
    case NMO_EDIT_OP_SET_INTERFACE: {
        /* a behavior, an IO or an input: its kind is checked when the step runs */
        const nmo_edit_handle_ref_t *target_ref = op->kind == NMO_EDIT_OP_SET_ATTRIBUTES
            ? &op->data.set_attributes.target_ref
            : &op->data.set_interface.node_ref;
        if (target_ref->has_ref) {
            return semantic_validate_handle_ref(ctx, plan, env.op_index,
                                                target_ref->operation_index,
                                                target_ref->handle_name, op->primary_id, risks,
                                                risk_count);
        }
        return semantic_add_missing_ref_risk(repo, risks, risk_count, op->primary_id);
    }
    case NMO_EDIT_OP_REMOVE_NODE:
        return semantic_validate_remove_node(&env);
    case NMO_EDIT_OP_ADD_IO:
        return semantic_validate_add_io(&env);
    case NMO_EDIT_OP_RENAME_IO:
        return semantic_validate_rename_io(&env);
    case NMO_EDIT_OP_REMOVE_IO:
        return semantic_validate_remove_io(&env);
    case NMO_EDIT_OP_ADD_BEHAVIOR_LINK:
        return semantic_validate_add_behavior_link(&env);
    case NMO_EDIT_OP_REWIRE_BEHAVIOR_LINK:
        return semantic_validate_rewire_behavior_link(&env);
    case NMO_EDIT_OP_SET_BEHAVIOR_LINK_DELAY:
        return semantic_validate_set_behavior_link_delay(&env);
    case NMO_EDIT_OP_REMOVE_BEHAVIOR_LINK:
        return semantic_validate_remove_behavior_link(&env);
    case NMO_EDIT_OP_ADD_PARAMETER:
        return semantic_validate_add_parameter(&env);
    case NMO_EDIT_OP_CONNECT_PARAMETER:
        return semantic_validate_connect_parameter(&env);
    case NMO_EDIT_OP_DISCONNECT_PARAMETER:
        return semantic_validate_disconnect_parameter(&env);
    case NMO_EDIT_OP_REMOVE_PARAMETER:
        return semantic_validate_remove_parameter(&env);
    case NMO_EDIT_OP_ADD_OPERATION:
        return semantic_validate_add_operation(&env);
    case NMO_EDIT_OP_REWIRE_OPERATION:
        return semantic_validate_rewire_operation(&env);
    case NMO_EDIT_OP_REMOVE_OPERATION:
        return semantic_validate_remove_operation(&env);
    case NMO_EDIT_OP_INTERFACE_POLICY:
        return semantic_validate_interface_policy(&env);
    case NMO_EDIT_OP_SET_DATA_CELL:
        return semantic_validate_set_data_cell(&env);
    case NMO_EDIT_OP_FOLD:
        return NMO_OK;
    case NMO_EDIT_OP_REPLACE_BB:
        return semantic_validate_replace_bb(&env);
    case NMO_EDIT_OP_SET_PARAMETER_TYPE:
        return op->data.set_type.parameter_ref.has_ref
            ? semantic_add_parameter_handle_ref_risk(
                  plan, op->data.set_type.parameter_ref.operation_index,
                  op->data.set_type.parameter_ref.handle_name, op->primary_id, risks, risk_count)
            : NMO_OK;
    default:
        return NMO_OK;
    }
}
