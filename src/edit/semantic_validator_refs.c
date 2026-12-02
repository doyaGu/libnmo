#include "semantic_validator_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

nmo_status_t semantic_add_risk(
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_behavior_semantic_risk_severity_t severity,
    const char *code,
    const char *message,
    nmo_object_id_t object_id)
{
    if (risks == NULL || risk_count == NULL || code == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_behavior_semantic_risk_t *next =
        (nmo_behavior_semantic_risk_t *)realloc(
            *risks, (*risk_count + 1u) * sizeof(**risks));
    if (next == NULL) {
        return NMO_ERR_NOMEM;
    }

    next[*risk_count] = (nmo_behavior_semantic_risk_t){
        .severity = severity,
        .code = code,
        .message = message,
        .object_id = object_id,
    };
    *risks = next;
    ++(*risk_count);
    return NMO_OK;
}

void *semantic_get_object_state(
    const nmo_type_registry_t *registry,
    nmo_object_t *object,
    nmo_class_id_t class_id,
    nmo_guid_t type_guid)
{
    if (registry == NULL || object == NULL) {
        return NULL;
    }
    if (nmo_guid_is_null(nmo_object_get_type_guid(object)) &&
        nmo_object_get_class_id(object) == class_id) {
        return nmo_object_get_state(object);
    }
    return nmo_type_query_object_get_ancestor_state_by_guid(
        registry, object, type_guid);
}

static bool semantic_object_exists(nmo_object_repository_t *repo,
                                   nmo_object_id_t object_id)
{
    return object_id == 0u ||
           (repo != NULL &&
            nmo_object_repository_find_by_id(repo, object_id) != NULL);
}

nmo_status_t semantic_add_missing_ref_risk(
    nmo_object_repository_t *repo,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t object_id)
{
    if (semantic_object_exists(repo, object_id)) {
        return NMO_OK;
    }
    return semantic_add_risk(
        risks,
        risk_count,
        NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
        "dangling_reference",
        "Edit operation references a missing object",
        object_id);
}

nmo_status_t semantic_add_class_ref_risk(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t object_id,
    nmo_class_id_t expected_class_id,
    const char *code,
    const char *message)
{
    if (object_id == 0u || repo == NULL) {
        return NMO_OK;
    }
    nmo_object_t *object = nmo_object_repository_find_by_id(repo, object_id);
    if (object == NULL) {
        return NMO_OK;
    }
    if (nmo_type_query_object_is_derived_from_class(
            registry, object, expected_class_id)) {
        return NMO_OK;
    }
    return semantic_add_risk(
        risks,
        risk_count,
        NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
        code,
        message,
        object_id);
}

nmo_status_t semantic_add_behavior_owner_ref_risk(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t object_id)
{
    return semantic_add_class_ref_risk(
        registry,
        repo,
        risks,
        risk_count,
        object_id,
        NMO_CID_BEHAVIOR,
        "behavior_owner_type_mismatch",
        "Edit operation expects a behavior owner");
}

/* A graph, or an object with scripts (the parent of a script) */
nmo_status_t semantic_add_graph_or_script_owner_ref_risk(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t object_id)
{
    nmo_object_t *object =
        (object_id != 0u && repo != NULL) ? nmo_object_repository_find_by_id(repo, object_id) : NULL;
    if (object != NULL &&
        nmo_type_query_object_is_derived_from_class(registry, object, NMO_CID_BEOBJECT)) {
        return NMO_OK;
    }
    return semantic_add_behavior_owner_ref_risk(registry, repo, risks, risk_count, object_id);
}

nmo_status_t semantic_add_behavior_io_ref_risk(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t object_id)
{
    return semantic_add_class_ref_risk(
        registry,
        repo,
        risks,
        risk_count,
        object_id,
        NMO_CID_BEHAVIORIO,
        "behavior_io_type_mismatch",
        "Edit operation expects a behavior IO");
}

static bool semantic_behavior_has_direct_child(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_object_id_t parent_behavior_id,
    nmo_object_id_t child_behavior_id)
{
    nmo_object_t *parent_obj = repo != NULL
        ? nmo_object_repository_find_by_id(repo, parent_behavior_id)
        : NULL;
    const nmo_behavior_state_t *parent =
        (const nmo_behavior_state_t *)semantic_get_object_state(
            registry, parent_obj, NMO_CID_BEHAVIOR, CKPGUID_BEHAVIOR);
    if (parent == NULL) {
        return false;
    }
    if (parent_behavior_id == child_behavior_id) {
        return true;
    }
    return nmo_behavior_ref_array_find(
        &parent->sub_behaviors, child_behavior_id, NULL);
}

static bool semantic_find_behavior_io_owner(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_object_id_t io_id,
    nmo_object_id_t *out_owner_id)
{
    size_t object_count = repo != NULL ? nmo_object_repository_get_count(repo) : 0u;
    if (out_owner_id != NULL) {
        *out_owner_id = 0u;
    }
    for (size_t i = 0; i < object_count; ++i) {
        nmo_object_t *object = nmo_object_repository_get_by_index(repo, i);
        const nmo_behavior_state_t *state =
            (const nmo_behavior_state_t *)semantic_get_object_state(
                registry, object, NMO_CID_BEHAVIOR, CKPGUID_BEHAVIOR);
        if (state == NULL) {
            continue;
        }
        if (nmo_behavior_ref_array_find(&state->inputs, io_id, NULL) ||
            nmo_behavior_ref_array_find(&state->outputs, io_id, NULL)) {
            if (out_owner_id != NULL) {
                *out_owner_id = nmo_object_get_id(object);
            }
            return true;
        }
    }
    return false;
}

bool semantic_find_behavior_link_owner(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_object_id_t link_id,
    nmo_object_id_t *out_owner_id)
{
    size_t object_count = repo != NULL ? nmo_object_repository_get_count(repo) : 0u;
    if (out_owner_id != NULL) {
        *out_owner_id = 0u;
    }
    for (size_t i = 0; i < object_count; ++i) {
        nmo_object_t *object = nmo_object_repository_get_by_index(repo, i);
        const nmo_behavior_state_t *state =
            (const nmo_behavior_state_t *)semantic_get_object_state(
                registry, object, NMO_CID_BEHAVIOR, CKPGUID_BEHAVIOR);
        if (state == NULL) {
            continue;
        }
        if (nmo_behavior_ref_array_find(
                &state->sub_behavior_links, link_id, NULL)) {
            if (out_owner_id != NULL) {
                *out_owner_id = nmo_object_get_id(object);
            }
            return true;
        }
    }
    return false;
}

nmo_status_t semantic_add_control_endpoint_scope_risk(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t parent_behavior_id,
    nmo_object_id_t io_id)
{
    if (repo == NULL || parent_behavior_id == 0u || io_id == 0u) {
        return NMO_OK;
    }
    nmo_object_t *io_obj = nmo_object_repository_find_by_id(repo, io_id);
    if (semantic_get_object_state(
            registry, io_obj, NMO_CID_BEHAVIORIO,
            CKPGUID_BEHAVIORIO) == NULL) {
        return NMO_OK;
    }

    nmo_object_id_t owner_id = 0u;
    if (!semantic_find_behavior_io_owner(
            registry, repo, io_id, &owner_id)) {
        return semantic_add_risk(
            risks,
            risk_count,
            NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
            "dangling_control_link",
            "Control-flow link endpoint is not owned by any behavior",
            io_id);
    }
    if (semantic_behavior_has_direct_child(
            registry, repo, parent_behavior_id, owner_id)) {
        return NMO_OK;
    }
    return semantic_add_risk(
        risks,
        risk_count,
        NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
        "control_endpoint_scope_mismatch",
        "Control-flow link endpoint is outside the parent behavior graph",
        io_id);
}

nmo_status_t semantic_add_behavior_node_ref_risk(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t object_id)
{
    return semantic_add_class_ref_risk(
        registry,
        repo,
        risks,
        risk_count,
        object_id,
        NMO_CID_BEHAVIOR,
        "behavior_node_type_mismatch",
        "Edit operation expects a behavior node");
}

nmo_status_t semantic_add_behavior_target_consistency_risk(
    nmo_context_t *ctx,
    nmo_object_repository_t *repo,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t behavior_id)
{
    const nmo_type_registry_t *type_registry =
        ctx != NULL ? nmo_context_get_type_registry(ctx) : NULL;
    nmo_object_t *object = repo != NULL
        ? nmo_object_repository_find_by_id(repo, behavior_id)
        : NULL;
    const nmo_behavior_state_t *state =
        (const nmo_behavior_state_t *)semantic_get_object_state(
            type_registry, object, NMO_CID_BEHAVIOR, CKPGUID_BEHAVIOR);
    if (state == NULL || (state->flags & CKBEHAVIOR_TARGETABLE) == 0u) {
        return NMO_OK;
    }
    const nmo_object_id_t target_parameter_id =
        nmo_behavior_target_parameter_id(state);
    if (target_parameter_id == 0u) {
        return semantic_add_risk(
            risks,
            risk_count,
            NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
            "target_parameter_missing",
            "Targetable behavior is missing its target parameter",
            behavior_id);
    }
    nmo_object_t *target = nmo_object_repository_find_by_id(
        repo, target_parameter_id);
    if (target == NULL) {
        return semantic_add_risk(
            risks,
            risk_count,
            NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
            "target_parameter_dangling_reference",
            "Targetable behavior references a missing target parameter",
            target_parameter_id);
    }
    if (semantic_get_object_state(
            type_registry, target, NMO_CID_PARAMETERIN,
            CKPGUID_PARAMETERIN) == NULL) {
        return semantic_add_risk(
            risks,
            risk_count,
            NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
            "target_parameter_type_mismatch",
            "Targetable behavior target must be a behavior input parameter",
            target_parameter_id);
    }
    uint32_t target_class_id = state->compatible_class_id > 0
        ? (uint32_t)state->compatible_class_id
        : (uint32_t)NMO_CID_BEOBJECT;
    nmo_guid_t expected_guid = NMO_GUID_NULL;
    nmo_guid_t actual_guid = NMO_GUID_NULL;
    if (type_registry != NULL &&
        nmo_type_registry_class_id_to_guid(
            type_registry, target_class_id, &expected_guid) == NMO_OK &&
        semantic_parameter_type_guid(
            type_registry, repo, target_parameter_id, &actual_guid) &&
        !nmo_guid_is_null(expected_guid) &&
        !nmo_guid_is_null(actual_guid) &&
        !nmo_guid_equals(expected_guid, actual_guid)) {
        return semantic_add_risk(
            risks,
            risk_count,
            NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
            "target_parameter_class_mismatch",
            "Targetable behavior target parameter type does not match its compatible class",
            target_parameter_id);
    }
    return NMO_OK;
}

nmo_status_t semantic_add_behavior_prototype_consistency_risk(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t behavior_id)
{
    nmo_object_t *object = repo != NULL
        ? nmo_object_repository_find_by_id(repo, behavior_id)
        : NULL;
    const nmo_behavior_state_t *state =
        (const nmo_behavior_state_t *)semantic_get_object_state(
            registry, object, NMO_CID_BEHAVIOR, CKPGUID_BEHAVIOR);
    if (state == NULL) {
        return NMO_OK;
    }

    const bool has_bb_flag =
        (state->flags & CKBEHAVIOR_BUILDINGBLOCK) != 0u;
    const bool has_block_guid = !nmo_guid_is_null(state->block_guid);
    if (has_block_guid && !has_bb_flag) {
        NMO_RETURN_IF_ERROR(semantic_add_risk(
            risks,
            risk_count,
            NMO_BEHAVIOR_SEMANTIC_RISK_WARN,
            "prototype_flag_mismatch",
            "Behavior has a prototype GUID but is not marked as a building block",
            behavior_id));
    }
    if (has_bb_flag && !has_block_guid) {
        NMO_RETURN_IF_ERROR(semantic_add_risk(
            risks,
            risk_count,
            NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
            "prototype_guid_missing",
            "Building block behavior is missing its prototype GUID",
            behavior_id));
    }
    if (has_bb_flag && has_block_guid && state->has_save_flags &&
        (state->save_flags & CK_STATESAVE_BEHAVIORPROTOGUID) == 0u) {
        NMO_RETURN_IF_ERROR(semantic_add_risk(
            risks,
            risk_count,
            NMO_BEHAVIOR_SEMANTIC_RISK_WARN,
            "prototype_save_flags_mismatch",
            "Building block behavior save flags do not include its prototype GUID",
            behavior_id));
    }
    return NMO_OK;
}

nmo_status_t semantic_add_interface_policy_risks(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t behavior_id,
    nmo_script_edit_interface_mode_t mode)
{
    nmo_object_t *object = repo != NULL
        ? nmo_object_repository_find_by_id(repo, behavior_id)
        : NULL;
    const nmo_behavior_state_t *state = object != NULL
        ? (const nmo_behavior_state_t *)
            nmo_type_query_object_get_ancestor_state_by_guid(
                registry, object, CKPGUID_BEHAVIOR)
        : NULL;
    if (state == NULL) {
        return NMO_OK;
    }
    if (state->has_interface && state->interface_data == NULL) {
        NMO_RETURN_IF_ERROR(semantic_add_risk(
            risks,
            risk_count,
            NMO_BEHAVIOR_SEMANTIC_RISK_WARN,
            "interface_chunk_unstructured",
            "Behavior interface chunk is present but not available as structured data",
            behavior_id));
    }
    if (state->interface_data != NULL && !state->interface_ids_are_runtime) {
        NMO_RETURN_IF_ERROR(semantic_add_risk(
            risks,
            risk_count,
            NMO_BEHAVIOR_SEMANTIC_RISK_WARN,
            "interface_chunk_raw_ids",
            "Behavior interface chunk still uses raw file identifiers",
            behavior_id));
    }
    if (mode != NMO_SCRIPT_EDIT_INTERFACE_PRESERVE &&
        (state->has_interface || state->interface_data != NULL)) {
        NMO_RETURN_IF_ERROR(semantic_add_risk(
            risks,
            risk_count,
            NMO_BEHAVIOR_SEMANTIC_RISK_WARN,
            "interface_chunk_policy",
            "Interface policy may rewrite or remove behavior interface chunk data",
            behavior_id));
    }
    return NMO_OK;
}

static bool semantic_is_parameter_object_class(nmo_class_id_t class_id)
{
    return class_id == NMO_CID_PARAMETER ||
           class_id == NMO_CID_PARAMETERIN ||
           class_id == NMO_CID_PARAMETEROUT ||
           class_id == NMO_CID_PARAMETERLOCAL ||
           class_id == NMO_CID_PARAMETEROPERATION;
}

bool semantic_is_parameter_object(
    const nmo_type_registry_t *registry,
    nmo_object_t *object)
{
    if (registry == NULL || object == NULL) {
        return false;
    }
    if (nmo_guid_is_null(nmo_object_get_type_guid(object)) &&
        semantic_is_parameter_object_class(nmo_object_get_class_id(object))) {
        return true;
    }
    return semantic_get_object_state(
               registry, object, NMO_CID_PARAMETERIN,
               CKPGUID_PARAMETERIN) != NULL ||
           semantic_get_object_state(
               registry, object, NMO_CID_PARAMETER,
               CKPGUID_PARAMETER) != NULL ||
           semantic_get_object_state(
               registry, object, NMO_CID_PARAMETEROPERATION,
               CKPGUID_PARAMETEROPERATION) != NULL;
}

nmo_status_t semantic_add_parameter_object_ref_risk(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t object_id)
{
    if (object_id == 0u || repo == NULL) {
        return NMO_OK;
    }
    nmo_object_t *object = nmo_object_repository_find_by_id(repo, object_id);
    if (object == NULL) {
        return NMO_OK;
    }
    if (!semantic_is_parameter_object(registry, object)) {
        return semantic_add_risk(
            risks,
            risk_count,
            NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
            "parameter_object_type_mismatch",
            "Edit operation expects a parameter object",
            object_id);
    }
    nmo_guid_t type_guid = NMO_GUID_NULL;
    if (semantic_parameter_type_guid(
            registry, repo, object_id, &type_guid) &&
        (nmo_guid_equals(type_guid, CKPGUID_SCENE) ||
         nmo_guid_equals(type_guid, CKPGUID_SCENEOBJECT))) {
        return semantic_add_risk(
            risks,
            risk_count,
            NMO_BEHAVIOR_SEMANTIC_RISK_WARN,
            "scene_sensitive_reference",
            "Edit operation touches a scene-sensitive parameter reference",
            object_id);
    }
    return NMO_OK;
}

nmo_status_t semantic_add_parameterin_ref_risk(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t object_id)
{
    if (object_id == 0u || repo == NULL) {
        return NMO_OK;
    }
    nmo_object_t *object = nmo_object_repository_find_by_id(repo, object_id);
    if (object == NULL) {
        return NMO_OK;
    }
    if (semantic_get_object_state(
            registry, object, NMO_CID_PARAMETERIN,
            CKPGUID_PARAMETERIN) != NULL) {
        return NMO_OK;
    }
    return semantic_add_risk(
        risks,
        risk_count,
        NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
        "parameter_target_type_mismatch",
        "Parameter connection target must be a behavior input parameter",
        object_id);
}

nmo_status_t semantic_add_plan_activation_delay_risk(
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t object_id,
    uint32_t activation_delay)
{
    if (activation_delay == 0u) {
        return NMO_OK;
    }
    return semantic_add_risk(
        risks,
        risk_count,
        NMO_BEHAVIOR_SEMANTIC_RISK_WARN,
        "activation_delay",
        "Edit operation creates or preserves activation delay",
        object_id);
}

static bool semantic_named_handle_matches(
    const char *handle_name,
    const char *prefix,
    const char *name)
{
    if (handle_name == NULL || prefix == NULL) {
        return false;
    }
    if (name == NULL || name[0] == '\0') {
        return strcmp(handle_name, prefix) == 0;
    }
    char expected[160];
    snprintf(expected, sizeof(expected), "%s:%s", prefix, name);
    return strcmp(handle_name, expected) == 0;
}

/* k for a positional handle "prefix#k" (1-based), 0 otherwise */
static uint32_t semantic_handle_position(const char *handle_name, const char *prefix)
{
    if (handle_name == NULL || prefix == NULL) {
        return 0u;
    }
    size_t prefix_len = strlen(prefix);
    if (strncmp(handle_name, prefix, prefix_len) != 0 || handle_name[prefix_len] != '#') {
        return 0u;
    }
    char *end = NULL;
    unsigned long position = strtoul(handle_name + prefix_len + 1u, &end, 10);
    return end != NULL && *end == '\0' && position > 0u && position <= UINT32_MAX
        ? (uint32_t)position : 0u;
}

static bool semantic_string_array_has_handle(
    const char *handle_name,
    const char *prefix,
    const char *const *names,
    uint32_t count)
{
    uint32_t position = semantic_handle_position(handle_name, prefix);
    if (position != 0u) {
        return position <= count;
    }
    for (uint32_t i = 0u; i < count; ++i) {
        if (semantic_named_handle_matches(handle_name, prefix, names[i])) {
            return true;
        }
    }
    return false;
}

static bool semantic_param_array_has_handle(
    const char *handle_name,
    const char *prefix,
    const nmo_behavior_param_desc_t *params,
    uint32_t count)
{
    uint32_t position = semantic_handle_position(handle_name, prefix);
    if (position != 0u) {
        return position <= count;
    }
    for (uint32_t i = 0u; i < count; ++i) {
        if (semantic_named_handle_matches(handle_name, prefix, params[i].name)) {
            return true;
        }
    }
    return false;
}

bool semantic_param_array_handle_type_guid(
    const char *handle_name,
    const char *prefix,
    const nmo_behavior_param_desc_t *params,
    uint32_t count,
    nmo_guid_t *out_type_guid)
{
    if (out_type_guid == NULL) {
        return false;
    }
    uint32_t position = semantic_handle_position(handle_name, prefix);
    if (position != 0u) {
        if (position > count) {
            return false;
        }
        *out_type_guid = params[position - 1u].type_guid;
        return true;
    }
    for (uint32_t i = 0u; i < count; ++i) {
        if (semantic_named_handle_matches(handle_name, prefix, params[i].name)) {
            *out_type_guid = params[i].type_guid;
            return true;
        }
    }
    return false;
}

static bool semantic_add_node_has_handle(
    nmo_context_t *ctx,
    const nmo_edit_op_t *op,
    const char *handle_name)
{
    if (op == NULL || handle_name == NULL) {
        return false;
    }
    if (strcmp(handle_name, "node") == 0) {
        return true;
    }
    const nmo_behavior_proto_t *proto =
        ctx != NULL
            ? nmo_behavior_registry_find(
                  nmo_context_get_bb_registry(ctx),
                  op->data.add_node.bb_guid)
            : NULL;
    if (proto == NULL) {
        return true;
    }
    if (strcmp(handle_name, "target") == 0) {
        return (proto->behavior_flags & CKBEHAVIOR_TARGETABLE) != 0u;
    }
    if (semantic_string_array_has_handle(
            handle_name, "input", proto->inputs, proto->input_count) ||
        semantic_string_array_has_handle(
            handle_name, "output", proto->outputs, proto->output_count) ||
        semantic_param_array_has_handle(
            handle_name, "input_param", proto->input_params,
            proto->input_param_count) ||
        semantic_param_array_has_handle(
            handle_name, "input_param_source", proto->input_params,
            proto->input_param_count) ||
        semantic_param_array_has_handle(
            handle_name, "input_param", proto->settings,
            proto->setting_count) ||
        semantic_param_array_has_handle(
            handle_name, "input_param_source", proto->settings,
            proto->setting_count) ||
        semantic_param_array_has_handle(
            handle_name, "output_param", proto->output_params,
            proto->output_param_count) ||
        semantic_param_array_has_handle(
            handle_name, "local_param", proto->local_params,
            proto->local_param_count)) {
        return true;
    }
    /* a block's locals are its locals and its settings, in the block's order */
    uint32_t local_position = semantic_handle_position(handle_name, "local_param");
    if (local_position != 0u &&
        local_position <= proto->local_param_count + proto->setting_count) {
        return true;
    }
    return false;
}

bool semantic_handle_has_prefix(const char *handle_name,
                                       const char *prefix)
{
    if (handle_name == NULL || prefix == NULL) {
        return false;
    }
    size_t prefix_len = strlen(prefix);
    return strncmp(handle_name, prefix, prefix_len) == 0 &&
           (handle_name[prefix_len] == ':' || handle_name[prefix_len] == '#');
}

static bool semantic_handle_ref_is_control_endpoint(
    const nmo_edit_plan_t *plan,
    size_t ref_index,
    const char *handle_name)
{
    const nmo_edit_op_t *ref_op = nmo_edit_plan_get(plan, ref_index);
    if (ref_op == NULL || handle_name == NULL) {
        return false;
    }
    if (ref_op->kind == NMO_EDIT_OP_ADD_IO) {
        return strcmp(handle_name, "io") == 0;
    }
    if (ref_op->kind == NMO_EDIT_OP_ADD_NODE) {
        return semantic_handle_has_prefix(handle_name, "input") ||
               semantic_handle_has_prefix(handle_name, "output");
    }
    return false;
}

nmo_status_t semantic_add_control_handle_ref_risk(
    const nmo_edit_plan_t *plan,
    size_t ref_index,
    const char *handle_name,
    nmo_object_id_t object_id,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count)
{
    if (semantic_handle_ref_is_control_endpoint(
            plan, ref_index, handle_name)) {
        return NMO_OK;
    }
    return semantic_add_risk(
        risks,
        risk_count,
        NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
        "control_endpoint_type_mismatch",
        "Control-flow link handle must resolve to a behavior IO",
        object_id);
}

static bool semantic_handle_ref_is_parameter(
    const nmo_edit_plan_t *plan,
    size_t ref_index,
    const char *handle_name)
{
    const nmo_edit_op_t *ref_op = nmo_edit_plan_get(plan, ref_index);
    if (ref_op == NULL || handle_name == NULL) {
        return false;
    }
    if (ref_op->kind == NMO_EDIT_OP_ADD_PARAMETER) {
        return strcmp(handle_name, "parameter") == 0;
    }
    if (ref_op->kind == NMO_EDIT_OP_ADD_OPERATION) {
        return strcmp(handle_name, "in1") == 0 || strcmp(handle_name, "in2") == 0 ||
               strcmp(handle_name, "out") == 0;
    }
    if (ref_op->kind == NMO_EDIT_OP_ADD_NODE) {
        return strcmp(handle_name, "target") == 0 ||
               semantic_handle_has_prefix(handle_name, "input_param") ||
               semantic_handle_has_prefix(handle_name, "input_param_source") ||
               semantic_handle_has_prefix(handle_name, "output_param") ||
               semantic_handle_has_prefix(handle_name, "local_param");
    }
    return false;
}

nmo_status_t semantic_add_parameter_handle_ref_risk(
    const nmo_edit_plan_t *plan,
    size_t ref_index,
    const char *handle_name,
    nmo_object_id_t object_id,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count)
{
    if (semantic_handle_ref_is_parameter(plan, ref_index, handle_name)) {
        return NMO_OK;
    }
    return semantic_add_risk(
        risks,
        risk_count,
        NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
        "parameter_object_type_mismatch",
        "Parameter handle must resolve to a parameter object",
        object_id);
}

static nmo_status_t semantic_add_invalid_handle_ref_risk(
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count,
    nmo_object_id_t object_id)
{
    return semantic_add_risk(
        risks,
        risk_count,
        NMO_BEHAVIOR_SEMANTIC_RISK_REJECT,
        "invalid_handle_reference",
        "Edit operation references an invalid operation handle",
        object_id);
}

nmo_status_t semantic_validate_handle_ref(
    nmo_context_t *ctx,
    const nmo_edit_plan_t *plan,
    size_t current_index,
    size_t ref_index,
    const char *handle_name,
    nmo_object_id_t object_id,
    nmo_behavior_semantic_risk_t **risks,
    size_t *risk_count)
{
    if (handle_name == NULL || handle_name[0] == '\0' ||
        ref_index >= current_index) {
        return semantic_add_invalid_handle_ref_risk(
            risks, risk_count, object_id);
    }

    const nmo_edit_op_t *ref_op = nmo_edit_plan_get(plan, ref_index);
    const char *expected = ref_op != NULL
        ? nmo_edit_op_kind_result_handle(ref_op->kind)
        : NULL;
    if (expected == NULL) {
        return semantic_add_invalid_handle_ref_risk(
            risks, risk_count, object_id);
    }

    if (ref_op->kind == NMO_EDIT_OP_ADD_NODE) {
        if (semantic_add_node_has_handle(ctx, ref_op, handle_name)) {
            return NMO_OK;
        }
        return semantic_add_invalid_handle_ref_risk(
            risks, risk_count, object_id);
    }
    /* an operation's slots, as well as the operation */
    if (ref_op->kind == NMO_EDIT_OP_ADD_OPERATION &&
        (strcmp(handle_name, "in1") == 0 || strcmp(handle_name, "in2") == 0 ||
         strcmp(handle_name, "out") == 0)) {
        return NMO_OK;
    }

    if (strcmp(handle_name, expected) != 0) {
        return semantic_add_invalid_handle_ref_risk(
            risks, risk_count, object_id);
    }
    return NMO_OK;
}
