#include "semantic_validator_internal.h"

#include <string.h>

nmo_status_t semantic_validate_set_parameter(const semantic_op_env_t *env)
{
    nmo_document_t *document = env->document;
    nmo_context_t *ctx = env->ctx;
    nmo_object_repository_t *repo = env->repo;
    const nmo_edit_plan_t *plan = env->plan;
    size_t op_index = env->op_index;
    const nmo_edit_op_t *op = env->op;
    nmo_behavior_semantic_risk_t **risks = env->risks;
    size_t *risk_count = env->risk_count;
    const nmo_type_registry_t *registry = env->registry;

    if (op->kind == NMO_EDIT_OP_SET_PARAMETER_VALUE &&
        op->data.set_value.parameter_ref.has_ref) {
        NMO_RETURN_IF_ERROR(semantic_validate_handle_ref(
            ctx,
            plan,
            op_index,
            op->data.set_value.parameter_ref.operation_index,
            op->data.set_value.parameter_ref.handle_name,
            op->primary_id,
            risks,
            risk_count));
        NMO_RETURN_IF_ERROR(semantic_add_parameter_handle_ref_risk(
            plan,
            op->data.set_value.parameter_ref.operation_index,
            op->data.set_value.parameter_ref.handle_name,
            op->primary_id,
            risks,
            risk_count));
        nmo_manager_entry_options_t manager_entry =
            op->data.set_value.has_options
                ? op->data.set_value.options.manager_entry
                : nmo_manager_entry_options_default();
        const nmo_type_descriptor_t *type =
            semantic_parameter_handle_type_desc(
                ctx,
                plan,
                op->data.set_value.parameter_ref.operation_index,
                op->data.set_value.parameter_ref.handle_name);
        return semantic_add_manager_value_risk(
            document,
            risks,
            risk_count,
            op->primary_id,
            op->data.set_value.value,
            manager_entry,
            semantic_manager_target_for_type(type));
    }
    if (op->kind == NMO_EDIT_OP_SET_PARAMETER_BYTES &&
        op->data.set_bytes.parameter_ref.has_ref) {
        NMO_RETURN_IF_ERROR(semantic_validate_handle_ref(
            ctx,
            plan,
            op_index,
            op->data.set_bytes.parameter_ref.operation_index,
            op->data.set_bytes.parameter_ref.handle_name,
            op->primary_id,
            risks,
            risk_count));
        return semantic_add_parameter_handle_ref_risk(
            plan,
            op->data.set_bytes.parameter_ref.operation_index,
            op->data.set_bytes.parameter_ref.handle_name,
            op->primary_id,
            risks,
            risk_count);
    }
    if (op->kind == NMO_EDIT_OP_SET_PARAMETER_VALUE) {
        nmo_manager_entry_options_t manager_entry =
            op->data.set_value.has_options
                ? op->data.set_value.options.manager_entry
                : nmo_manager_entry_options_default();
        NMO_RETURN_IF_ERROR(semantic_add_manager_value_risk(
            document,
            risks,
            risk_count,
            op->primary_id,
            op->data.set_value.value,
            manager_entry,
            semantic_manager_target_for_parameter(
                registry, repo, op->primary_id)));
    }
    NMO_RETURN_IF_ERROR(semantic_add_missing_ref_risk(
        repo, risks, risk_count, op->primary_id));
    return semantic_add_parameter_object_ref_risk(
        registry, repo, risks, risk_count, op->primary_id);
}

/* The behavior an op adds to: an existing behavior, or the node or graph an
 * earlier operation made */

nmo_status_t semantic_validate_add_parameter(const semantic_op_env_t *env)
{
    nmo_object_repository_t *repo = env->repo;
    const nmo_edit_op_t *op = env->op;
    nmo_behavior_semantic_risk_t **risks = env->risks;
    size_t *risk_count = env->risk_count;
    const nmo_type_registry_t *registry = env->registry;
    const nmo_edit_handle_ref_t *owner_ref = &op->data.add_parameter.owner_ref;

    if (owner_ref->has_ref) {
        return semantic_validate_handle_ref(
            env->ctx, env->plan, env->op_index, owner_ref->operation_index,
            owner_ref->handle_name, op->primary_id, risks, risk_count);
    }
    NMO_RETURN_IF_ERROR(semantic_add_missing_ref_risk(
        repo, risks, risk_count,
        op->data.add_parameter.owner_behavior_id));
    return semantic_add_behavior_owner_ref_risk(
        registry, repo, risks, risk_count,
        op->data.add_parameter.owner_behavior_id);
}

/* The class of a parameter an op names by id or by a handle of an earlier
 * operation; 0 when not known */
static nmo_class_id_t semantic_parameter_class(const semantic_op_env_t *env,
                                               nmo_object_id_t id,
                                               const nmo_edit_handle_ref_t *ref)
{
    if (!ref->has_ref) {
        nmo_object_t *object = env->repo != NULL && id != 0u
            ? nmo_object_repository_find_by_id(env->repo, id)
            : NULL;
        return object != NULL ? nmo_object_get_class_id(object) : 0;
    }
    const nmo_edit_op_t *ref_op = nmo_edit_plan_get(env->plan, ref->operation_index);
    const char *handle = ref->handle_name;
    if (ref_op == NULL || handle == NULL) {
        return 0;
    }
    if (ref_op->kind == NMO_EDIT_OP_ADD_PARAMETER && strcmp(handle, "parameter") == 0) {
        switch (ref_op->data.add_parameter.kind) {
        case NMO_SCRIPT_EDIT_PARAM_IN:
        case NMO_SCRIPT_EDIT_PARAM_SHARED:
        case NMO_SCRIPT_EDIT_PARAM_TARGET:
            return NMO_CID_PARAMETERIN;
        case NMO_SCRIPT_EDIT_PARAM_OUT:
            return NMO_CID_PARAMETEROUT;
        default:
            return NMO_CID_PARAMETERLOCAL;
        }
    }
    if (ref_op->kind == NMO_EDIT_OP_ADD_NODE) {
        if (semantic_handle_has_prefix(handle, "output_param")) {
            return NMO_CID_PARAMETEROUT;
        }
        if (semantic_handle_has_prefix(handle, "local_param")) {
            return NMO_CID_PARAMETERLOCAL;
        }
        return NMO_CID_PARAMETERIN;
    }
    if (ref_op->kind == NMO_EDIT_OP_ADD_OPERATION) {
        return strcmp(handle, "out") == 0 ? NMO_CID_PARAMETEROUT : NMO_CID_PARAMETERIN;
    }
    return 0;
}

/* connect_parameter of an output into a local or an output: a write (a
 * destination of the output), of any type */
static bool semantic_connect_is_write(const semantic_op_env_t *env)
{
    const nmo_edit_op_t *op = env->op;
    nmo_class_id_t source = semantic_parameter_class(
        env, op->data.connect_parameter.source_parameter_id,
        &op->data.connect_parameter.source_parameter_ref);
    nmo_class_id_t target = semantic_parameter_class(
        env, op->data.connect_parameter.target_parameter_id,
        &op->data.connect_parameter.target_parameter_ref);
    return source == NMO_CID_PARAMETEROUT &&
           (target == NMO_CID_PARAMETERLOCAL || target == NMO_CID_PARAMETEROUT);
}

nmo_status_t semantic_validate_parameter_end(const semantic_op_env_t *env,
                                                    nmo_object_id_t id,
                                                    const nmo_edit_handle_ref_t *ref)
{
    if (ref->has_ref) {
        NMO_RETURN_IF_ERROR(semantic_validate_handle_ref(
            env->ctx, env->plan, env->op_index, ref->operation_index, ref->handle_name,
            env->op->primary_id, env->risks, env->risk_count));
        return semantic_add_parameter_handle_ref_risk(
            env->plan, ref->operation_index, ref->handle_name, env->op->primary_id, env->risks,
            env->risk_count);
    }
    NMO_RETURN_IF_ERROR(semantic_add_missing_ref_risk(env->repo, env->risks, env->risk_count, id));
    return semantic_add_parameter_object_ref_risk(env->registry, env->repo, env->risks,
                                                  env->risk_count, id);
}

nmo_status_t semantic_validate_connect_parameter(const semantic_op_env_t *env)
{
    if (semantic_connect_is_write(env)) {
        NMO_RETURN_IF_ERROR(semantic_validate_parameter_end(
            env, env->op->data.connect_parameter.source_parameter_id,
            &env->op->data.connect_parameter.source_parameter_ref));
        return semantic_validate_parameter_end(
            env, env->op->data.connect_parameter.target_parameter_id,
            &env->op->data.connect_parameter.target_parameter_ref);
    }

    nmo_context_t *ctx = env->ctx;
    nmo_object_repository_t *repo = env->repo;
    const nmo_edit_plan_t *plan = env->plan;
    size_t op_index = env->op_index;
    const nmo_edit_op_t *op = env->op;
    nmo_behavior_semantic_risk_t **risks = env->risks;
    size_t *risk_count = env->risk_count;
    const nmo_type_registry_t *registry = env->registry;
    const nmo_edit_handle_ref_t *source_ref =
        &op->data.connect_parameter.source_parameter_ref;

    if (source_ref->has_ref) {
        /* The source is an earlier operation's parameter: check that handle,
         * and the target as an id or a handle */
        NMO_RETURN_IF_ERROR(semantic_validate_handle_ref(
            ctx, plan, op_index, source_ref->operation_index, source_ref->handle_name,
            op->primary_id, risks, risk_count));
        NMO_RETURN_IF_ERROR(semantic_add_parameter_handle_ref_risk(
            plan, source_ref->operation_index, source_ref->handle_name,
            op->primary_id, risks, risk_count));
        const nmo_edit_handle_ref_t *target_ref =
            &op->data.connect_parameter.target_parameter_ref;
        if (target_ref->has_ref) {
            return semantic_validate_handle_ref(
                ctx, plan, op_index, target_ref->operation_index, target_ref->handle_name,
                op->primary_id, risks, risk_count);
        }
        NMO_RETURN_IF_ERROR(semantic_add_missing_ref_risk(
            repo, risks, risk_count,
            op->data.connect_parameter.target_parameter_id));
        return semantic_add_parameterin_ref_risk(
            registry, repo, risks, risk_count,
            op->data.connect_parameter.target_parameter_id);
    }
    NMO_RETURN_IF_ERROR(semantic_add_missing_ref_risk(
        repo, risks, risk_count,
        op->data.connect_parameter.source_parameter_id));
    NMO_RETURN_IF_ERROR(semantic_add_parameter_object_ref_risk(
        registry, repo, risks, risk_count,
        op->data.connect_parameter.source_parameter_id));
    if (op->data.connect_parameter.target_parameter_ref.has_ref) {
        NMO_RETURN_IF_ERROR(semantic_validate_handle_ref(
            ctx,
            plan,
            op_index,
            op->data.connect_parameter.target_parameter_ref.operation_index,
            op->data.connect_parameter.target_parameter_ref.handle_name,
            op->primary_id,
            risks,
            risk_count));
        NMO_RETURN_IF_ERROR(semantic_add_parameter_handle_ref_risk(
            plan,
            op->data.connect_parameter.target_parameter_ref.operation_index,
            op->data.connect_parameter.target_parameter_ref.handle_name,
            op->primary_id,
            risks,
            risk_count));
        return semantic_add_parameter_type_desc_mismatch_risk(
            registry,
            semantic_parameter_type_desc(ctx, plan, repo,
                op->data.connect_parameter.source_parameter_id),
            semantic_parameter_handle_type_desc(
                ctx,
                plan,
                op->data.connect_parameter.target_parameter_ref.operation_index,
                op->data.connect_parameter.target_parameter_ref.handle_name),
            risks,
            risk_count,
            op->primary_id);
    }
    NMO_RETURN_IF_ERROR(semantic_add_missing_ref_risk(
        repo, risks, risk_count,
        op->data.connect_parameter.target_parameter_id));
    NMO_RETURN_IF_ERROR(semantic_add_parameter_object_ref_risk(
        registry, repo, risks, risk_count,
        op->data.connect_parameter.target_parameter_id));
    NMO_RETURN_IF_ERROR(semantic_add_parameterin_ref_risk(
        registry, repo, risks, risk_count,
        op->data.connect_parameter.target_parameter_id));
    return semantic_add_parameter_type_mismatch_risk(
        registry,
        repo,
        risks,
        risk_count,
        op->data.connect_parameter.source_parameter_id,
        op->data.connect_parameter.target_parameter_id);
}

nmo_status_t semantic_validate_disconnect_parameter(const semantic_op_env_t *env)
{
    nmo_object_repository_t *repo = env->repo;
    const nmo_edit_op_t *op = env->op;
    nmo_behavior_semantic_risk_t **risks = env->risks;
    size_t *risk_count = env->risk_count;
    const nmo_type_registry_t *registry = env->registry;

    if (op->data.disconnect_parameter.target_parameter_ref.has_ref) {
        return semantic_add_parameter_handle_ref_risk(
            env->plan, op->data.disconnect_parameter.target_parameter_ref.operation_index,
            op->data.disconnect_parameter.target_parameter_ref.handle_name, op->primary_id, risks,
            risk_count);
    }
    NMO_RETURN_IF_ERROR(semantic_add_missing_ref_risk(
        repo, risks, risk_count,
        op->data.disconnect_parameter.target_parameter_id));
    NMO_RETURN_IF_ERROR(semantic_add_parameter_object_ref_risk(
        registry, repo, risks, risk_count,
        op->data.disconnect_parameter.target_parameter_id));
    return semantic_add_parameterin_ref_risk(
        registry, repo, risks, risk_count,
        op->data.disconnect_parameter.target_parameter_id);
}

nmo_status_t semantic_validate_remove_parameter(const semantic_op_env_t *env)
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
    return semantic_validate_parameter_end(env, op->data.remove_parameter.parameter_id,
                                           &op->data.remove_parameter.parameter_ref);
}

nmo_status_t semantic_validate_add_operation(const semantic_op_env_t *env)
{
    nmo_context_t *ctx = env->ctx;
    nmo_object_repository_t *repo = env->repo;
    const nmo_edit_plan_t *plan = env->plan;
    size_t op_index = env->op_index;
    const nmo_edit_op_t *op = env->op;
    nmo_behavior_semantic_risk_t **risks = env->risks;
    size_t *risk_count = env->risk_count;
    const nmo_type_registry_t *registry = env->registry;

    const nmo_type_descriptor_t *in1_type = NULL;
    const nmo_type_descriptor_t *in2_type = NULL;
    const nmo_type_descriptor_t *out_type = NULL;
    bool has_in1 = false;
    bool has_in2 = false;
    bool has_out = false;

    NMO_RETURN_IF_ERROR(semantic_check_behavior_parent(
        env, op->data.add_operation.parent_behavior_id, &op->data.add_operation.parent_ref));
    if (op->data.add_operation.in1_parameter_ref.has_ref) {
        NMO_RETURN_IF_ERROR(semantic_validate_handle_ref(
            ctx,
            plan,
            op_index,
            op->data.add_operation.in1_parameter_ref.operation_index,
            op->data.add_operation.in1_parameter_ref.handle_name,
            op->primary_id,
            risks,
            risk_count));
        NMO_RETURN_IF_ERROR(semantic_add_parameter_handle_ref_risk(
            plan,
            op->data.add_operation.in1_parameter_ref.operation_index,
            op->data.add_operation.in1_parameter_ref.handle_name,
            op->primary_id,
            risks,
            risk_count));
        in1_type = semantic_parameter_handle_type_desc(
            ctx,
            plan,
            op->data.add_operation.in1_parameter_ref.operation_index,
            op->data.add_operation.in1_parameter_ref.handle_name);
        has_in1 = true;
    } else {
        NMO_RETURN_IF_ERROR(semantic_add_missing_ref_risk(
            repo, risks, risk_count,
            op->data.add_operation.in1_parameter_id));
        NMO_RETURN_IF_ERROR(semantic_add_parameter_object_ref_risk(
            registry, repo, risks, risk_count,
            op->data.add_operation.in1_parameter_id));
        in1_type = semantic_parameter_type_desc(ctx, plan, repo, op->data.add_operation.in1_parameter_id);
        has_in1 = op->data.add_operation.in1_parameter_id != 0u;
    }
    if (op->data.add_operation.in2_parameter_ref.has_ref) {
        NMO_RETURN_IF_ERROR(semantic_validate_handle_ref(
            ctx,
            plan,
            op_index,
            op->data.add_operation.in2_parameter_ref.operation_index,
            op->data.add_operation.in2_parameter_ref.handle_name,
            op->primary_id,
            risks,
            risk_count));
        NMO_RETURN_IF_ERROR(semantic_add_parameter_handle_ref_risk(
            plan,
            op->data.add_operation.in2_parameter_ref.operation_index,
            op->data.add_operation.in2_parameter_ref.handle_name,
            op->primary_id,
            risks,
            risk_count));
        in2_type = semantic_parameter_handle_type_desc(
            ctx,
            plan,
            op->data.add_operation.in2_parameter_ref.operation_index,
            op->data.add_operation.in2_parameter_ref.handle_name);
        has_in2 = true;
    } else {
        NMO_RETURN_IF_ERROR(semantic_add_missing_ref_risk(
            repo, risks, risk_count,
            op->data.add_operation.in2_parameter_id));
        NMO_RETURN_IF_ERROR(semantic_add_parameter_object_ref_risk(
            registry, repo, risks, risk_count,
            op->data.add_operation.in2_parameter_id));
        in2_type = semantic_parameter_type_desc(ctx, plan, repo, op->data.add_operation.in2_parameter_id);
        has_in2 = op->data.add_operation.in2_parameter_id != 0u;
    }
    if (op->data.add_operation.out_parameter_ref.has_ref) {
        NMO_RETURN_IF_ERROR(semantic_validate_handle_ref(
            ctx,
            plan,
            op_index,
            op->data.add_operation.out_parameter_ref.operation_index,
            op->data.add_operation.out_parameter_ref.handle_name,
            op->primary_id,
            risks,
            risk_count));
        NMO_RETURN_IF_ERROR(semantic_add_parameter_handle_ref_risk(
            plan,
            op->data.add_operation.out_parameter_ref.operation_index,
            op->data.add_operation.out_parameter_ref.handle_name,
            op->primary_id,
            risks,
            risk_count));
        out_type = semantic_parameter_handle_type_desc(
            ctx,
            plan,
            op->data.add_operation.out_parameter_ref.operation_index,
            op->data.add_operation.out_parameter_ref.handle_name);
        has_out = true;
    } else {
        NMO_RETURN_IF_ERROR(semantic_add_missing_ref_risk(
            repo, risks, risk_count,
            op->data.add_operation.out_parameter_id));
        NMO_RETURN_IF_ERROR(semantic_add_parameter_object_ref_risk(
            registry, repo, risks, risk_count,
            op->data.add_operation.out_parameter_id));
        out_type = semantic_parameter_type_desc(ctx, plan, repo, op->data.add_operation.out_parameter_id);
        has_out = op->data.add_operation.out_parameter_id != 0u;
    }
    if (!nmo_guid_is_null(op->data.add_operation.result_type_guid)) {
        out_type = semantic_type_desc_from_guid(ctx, op->data.add_operation.result_type_guid);
        has_out = true;
    }
    return semantic_add_operation_signature_type_risk(
        ctx,
        risks,
        risk_count,
        op->primary_id,
        op->data.add_operation.operation_guid,
        in1_type,
        has_in1,
        in2_type,
        has_in2,
        out_type,
        has_out);
}

nmo_status_t semantic_validate_rewire_operation(const semantic_op_env_t *env)
{
    nmo_context_t *ctx = env->ctx;
    nmo_object_repository_t *repo = env->repo;
    const nmo_edit_plan_t *plan = env->plan;
    size_t op_index = env->op_index;
    const nmo_edit_op_t *op = env->op;
    nmo_behavior_semantic_risk_t **risks = env->risks;
    size_t *risk_count = env->risk_count;
    const nmo_type_registry_t *registry = env->registry;

    const nmo_parameteroperation_state_t *state = NULL;
    const nmo_type_descriptor_t *in1_type = NULL;
    const nmo_type_descriptor_t *in2_type = NULL;
    const nmo_type_descriptor_t *out_type = NULL;
    bool has_in1 = false;
    bool has_in2 = false;
    bool has_out = false;

    NMO_RETURN_IF_ERROR(semantic_add_missing_ref_risk(
        repo, risks, risk_count,
        op->data.rewire_operation.operation_id));
    NMO_RETURN_IF_ERROR(semantic_add_class_ref_risk(
        registry,
        repo,
        risks,
        risk_count,
        op->data.rewire_operation.operation_id,
        NMO_CID_PARAMETEROPERATION,
        "operation_object_type_mismatch",
        "Edit operation expects a parameter operation"));
    state = semantic_parameteroperation_state(
        registry, repo, op->data.rewire_operation.operation_id);
    if (state == NULL) {
        return NMO_OK;
    }

    if ((op->data.rewire_operation.slot_flags &
         NMO_SCRIPT_EDIT_OP_SLOT_IN1) != 0u) {
        if (op->data.rewire_operation.in1_parameter_ref.has_ref) {
            NMO_RETURN_IF_ERROR(semantic_validate_handle_ref(
                ctx,
                plan,
                op_index,
                op->data.rewire_operation.in1_parameter_ref.operation_index,
                op->data.rewire_operation.in1_parameter_ref.handle_name,
                op->primary_id,
                risks,
                risk_count));
            NMO_RETURN_IF_ERROR(semantic_add_parameter_handle_ref_risk(
                plan,
                op->data.rewire_operation.in1_parameter_ref.operation_index,
                op->data.rewire_operation.in1_parameter_ref.handle_name,
                op->primary_id,
                risks,
                risk_count));
            in1_type = semantic_parameter_handle_type_desc(
                ctx,
                plan,
                op->data.rewire_operation.in1_parameter_ref.operation_index,
                op->data.rewire_operation.in1_parameter_ref.handle_name);
            has_in1 = true;
        } else {
            NMO_RETURN_IF_ERROR(semantic_add_missing_ref_risk(
                repo, risks, risk_count,
                op->data.rewire_operation.in1_parameter_id));
            NMO_RETURN_IF_ERROR(semantic_add_parameter_object_ref_risk(
                registry, repo, risks, risk_count,
                op->data.rewire_operation.in1_parameter_id));
            in1_type = semantic_parameter_type_desc(ctx, plan, repo, op->data.rewire_operation.in1_parameter_id);
            has_in1 = op->data.rewire_operation.in1_parameter_id != 0u;
        }
    } else {
        const nmo_object_id_t existing_in1_id =
            state->has_in1
                ? nmo_parameteroperation_in1_id(state)
                : 0u;
        NMO_RETURN_IF_ERROR(semantic_add_operation_slot_ref_risk(
            registry,
            repo,
            risks,
            risk_count,
            existing_in1_id));
        in1_type = semantic_parameter_type_desc(ctx, plan, repo, existing_in1_id);
        has_in1 = existing_in1_id != 0u;
    }

    if ((op->data.rewire_operation.slot_flags &
         NMO_SCRIPT_EDIT_OP_SLOT_IN2) != 0u) {
        if (op->data.rewire_operation.in2_parameter_ref.has_ref) {
            NMO_RETURN_IF_ERROR(semantic_validate_handle_ref(
                ctx,
                plan,
                op_index,
                op->data.rewire_operation.in2_parameter_ref.operation_index,
                op->data.rewire_operation.in2_parameter_ref.handle_name,
                op->primary_id,
                risks,
                risk_count));
            NMO_RETURN_IF_ERROR(semantic_add_parameter_handle_ref_risk(
                plan,
                op->data.rewire_operation.in2_parameter_ref.operation_index,
                op->data.rewire_operation.in2_parameter_ref.handle_name,
                op->primary_id,
                risks,
                risk_count));
            in2_type = semantic_parameter_handle_type_desc(
                ctx,
                plan,
                op->data.rewire_operation.in2_parameter_ref.operation_index,
                op->data.rewire_operation.in2_parameter_ref.handle_name);
            has_in2 = true;
        } else {
            NMO_RETURN_IF_ERROR(semantic_add_missing_ref_risk(
                repo, risks, risk_count,
                op->data.rewire_operation.in2_parameter_id));
            NMO_RETURN_IF_ERROR(semantic_add_parameter_object_ref_risk(
                registry, repo, risks, risk_count,
                op->data.rewire_operation.in2_parameter_id));
            in2_type = semantic_parameter_type_desc(ctx, plan, repo, op->data.rewire_operation.in2_parameter_id);
            has_in2 = op->data.rewire_operation.in2_parameter_id != 0u;
        }
    } else {
        const nmo_object_id_t existing_in2_id =
            state->has_in2
                ? nmo_parameteroperation_in2_id(state)
                : 0u;
        NMO_RETURN_IF_ERROR(semantic_add_operation_slot_ref_risk(
            registry,
            repo,
            risks,
            risk_count,
            existing_in2_id));
        in2_type = semantic_parameter_type_desc(ctx, plan, repo, existing_in2_id);
        has_in2 = existing_in2_id != 0u;
    }

    if ((op->data.rewire_operation.slot_flags &
         NMO_SCRIPT_EDIT_OP_SLOT_OUT) != 0u) {
        if (op->data.rewire_operation.out_parameter_ref.has_ref) {
            NMO_RETURN_IF_ERROR(semantic_validate_handle_ref(
                ctx,
                plan,
                op_index,
                op->data.rewire_operation.out_parameter_ref.operation_index,
                op->data.rewire_operation.out_parameter_ref.handle_name,
                op->primary_id,
                risks,
                risk_count));
            NMO_RETURN_IF_ERROR(semantic_add_parameter_handle_ref_risk(
                plan,
                op->data.rewire_operation.out_parameter_ref.operation_index,
                op->data.rewire_operation.out_parameter_ref.handle_name,
                op->primary_id,
                risks,
                risk_count));
            out_type = semantic_parameter_handle_type_desc(
                ctx,
                plan,
                op->data.rewire_operation.out_parameter_ref.operation_index,
                op->data.rewire_operation.out_parameter_ref.handle_name);
            has_out = true;
        } else {
            NMO_RETURN_IF_ERROR(semantic_add_missing_ref_risk(
                repo, risks, risk_count,
                op->data.rewire_operation.out_parameter_id));
            NMO_RETURN_IF_ERROR(semantic_add_parameter_object_ref_risk(
                registry, repo, risks, risk_count,
                op->data.rewire_operation.out_parameter_id));
            out_type = semantic_parameter_type_desc(ctx, plan, repo, op->data.rewire_operation.out_parameter_id);
            has_out = op->data.rewire_operation.out_parameter_id != 0u;
        }
    } else {
        const nmo_object_id_t existing_out_id =
            state->has_out
                ? nmo_parameteroperation_out_id(state)
                : 0u;
        NMO_RETURN_IF_ERROR(semantic_add_operation_slot_ref_risk(
            registry,
            repo,
            risks,
            risk_count,
            existing_out_id));
        out_type = semantic_parameter_type_desc(ctx, plan, repo, existing_out_id);
        has_out = existing_out_id != 0u;
    }

    return semantic_add_operation_signature_type_risk(
        ctx,
        risks,
        risk_count,
        op->data.rewire_operation.operation_id,
        state->operation_guid,
        in1_type,
        has_in1,
        in2_type,
        has_in2,
        out_type,
        has_out);
}

nmo_status_t semantic_validate_remove_operation(const semantic_op_env_t *env)
{
    nmo_object_repository_t *repo = env->repo;
    const nmo_edit_op_t *op = env->op;
    nmo_behavior_semantic_risk_t **risks = env->risks;
    size_t *risk_count = env->risk_count;
    const nmo_type_registry_t *registry = env->registry;

    NMO_RETURN_IF_ERROR(semantic_add_missing_ref_risk(
        repo, risks, risk_count,
        op->data.remove_operation.operation_id));
    return semantic_add_class_ref_risk(
        registry,
        repo,
        risks,
        risk_count,
        op->data.remove_operation.operation_id,
        NMO_CID_PARAMETEROPERATION,
        "operation_object_type_mismatch",
        "Edit operation expects a parameter operation");
}
