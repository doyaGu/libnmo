/**
 * @file script_edit_node.c
 * @brief Script edit primitives for behavior nodes and their IO ports.
 */

#include "script_edit_internal.h"
#include "format/nmo_chunk.h"
#include "format/nmo_chunk_api.h"
#include "format/nmo_id_remap.h"
#include "format/nmo_interface_chunk.h"

#include "extension/nmo_behavior_registry.h"
#include "edit/nmo_behavior_edit.h"
#include "object/nmo_class_ids.h"
#include "type/nmo_object_guids.h"
#include "object/nmo_statesave_ids.h"
#include "object/builtin/nmo_parameterlocal_schemas.h"
#include "object/builtin/nmo_behaviorio_schemas.h"
#include "object/nmo_object_edit.h"
#include "object/nmo_scene_edit.h"
#include "type/nmo_type_query.h"

#include <stdlib.h>

static bool script_edit_io_is_linked_in_repo(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    nmo_object_id_t io_id)
{
    if (!registry || !repo || io_id == 0u) {
        return false;
    }

    size_t object_count = nmo_object_repository_get_count(repo);
    for (size_t i = 0; i < object_count; ++i) {
        nmo_object_t *behavior_obj = nmo_object_repository_get_by_index(repo, i);
        const nmo_behavior_state_t *behavior_state =
            (const nmo_behavior_state_t *)script_edit_get_object_state(
                registry,
                behavior_obj,
                NMO_CID_BEHAVIOR,
                CKPGUID_BEHAVIOR);
        if (!behavior_state || !behavior_state->sub_behavior_links.data) {
            continue;
        }

        for (size_t j = 0; j < behavior_state->sub_behavior_links.count; ++j) {
            nmo_object_id_t link_id = nmo_behavior_ref_array_get_id(
                &behavior_state->sub_behavior_links, j);
            nmo_object_t *link_obj = link_id != 0u
                ? nmo_object_repository_find_by_id(repo, link_id)
                : NULL;
            const nmo_behaviorlink_state_t *link_state =
                (const nmo_behaviorlink_state_t *)script_edit_get_object_state(
                    registry,
                    link_obj,
                    NMO_CID_BEHAVIORLINK,
                    CKPGUID_BEHAVIORLINK);
            if (link_state &&
                (nmo_behaviorlink_in_io_id(link_state) == io_id ||
                 nmo_behaviorlink_out_io_id(link_state) == io_id)) {
                return true;
            }
        }
    }
    return false;
}

static nmo_status_t script_edit_remove_links_for_io(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t behavior_id,
    nmo_object_id_t deleted_root_id,
    nmo_object_id_t io_id)
{
    nmo_object_repository_t *repo = NULL;
    const nmo_type_registry_t *registry = NULL;
    typedef struct matched_link {
        nmo_object_id_t parent_behavior_id;
        nmo_object_id_t link_id;
    } matched_link_t;

    matched_link_t *matched_links = NULL;
    size_t matched_count = 0u;
    size_t matched_capacity = 0u;
    size_t object_count = 0u;
    nmo_status_t rc = NMO_OK;

    if (!tx || !tx->workspace || behavior_id == 0u || io_id == 0u) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    (void)behavior_id;

    repo = nmo_workspace_internal_repository(tx->workspace);
    registry = nmo_workspace_internal_type_registry(tx->workspace);
    if (repo == NULL) {
        return NMO_OK;
    }
    if (registry == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    object_count = nmo_object_repository_get_count(repo);
    for (size_t i = 0; i < object_count; ++i) {
        nmo_object_t *behavior_obj = nmo_object_repository_get_by_index(repo, i);
        nmo_behavior_state_t *behavior_state =
            (nmo_behavior_state_t *)script_edit_get_object_state(
                registry,
                behavior_obj,
                NMO_CID_BEHAVIOR,
                CKPGUID_BEHAVIOR);
        if (behavior_state == NULL ||
            behavior_state->sub_behavior_links.data == NULL) {
            continue;
        }

        for (size_t j = 0; j < behavior_state->sub_behavior_links.count; ++j) {
            nmo_object_id_t link_id = nmo_behavior_ref_array_get_id(
                &behavior_state->sub_behavior_links, j);
            if (link_id == 0) continue;
            nmo_object_t *link_obj =
                nmo_object_repository_find_by_id(repo, link_id);
            const nmo_behaviorlink_state_t *link_state =
                (const nmo_behaviorlink_state_t *)script_edit_get_object_state(
                    registry,
                    link_obj,
                    NMO_CID_BEHAVIORLINK,
                    CKPGUID_BEHAVIORLINK);
            if (!link_state ||
                (nmo_behaviorlink_in_io_id(link_state) != io_id &&
                 nmo_behaviorlink_out_io_id(link_state) != io_id)) {
                continue;
            }
            if (deleted_root_id != 0u &&
                script_edit_behavior_is_graph_member(
                    tx->session,
                    deleted_root_id,
                    nmo_object_get_id(behavior_obj))) {
                continue;
            }

            if (matched_count == matched_capacity) {
                size_t next_capacity =
                    matched_capacity == 0u ? 4u : matched_capacity * 2u;
                matched_link_t *next = (matched_link_t *)realloc(
                    matched_links, next_capacity * sizeof(*next));
                if (next == NULL) {
                    free(matched_links);
                    return NMO_ERR_NOMEM;
                }
                matched_links = next;
                matched_capacity = next_capacity;
            }
            matched_links[matched_count++] = (matched_link_t){
                .parent_behavior_id = nmo_object_get_id(behavior_obj),
                .link_id = link_id,
            };
        }
    }

    for (size_t i = 0; i < matched_count; ++i) {
        rc = nmo_script_edit_remove_behavior_link(
            tx,
            matched_links[i].parent_behavior_id,
            matched_links[i].link_id);
        if (rc != NMO_OK) {
            free(matched_links);
            return rc;
        }
    }

    free(matched_links);
    return NMO_OK;
}

static nmo_status_t script_edit_remove_links_for_behavior_ios(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t parent_behavior_id,
    nmo_object_id_t deleted_root_id,
    const nmo_behavior_state_t *behavior)
{
    if (!tx || !behavior) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    const nmo_array_t *io_arrays[] = {
        &behavior->inputs,
        &behavior->outputs,
    };
    for (size_t i = 0; i < sizeof(io_arrays) / sizeof(io_arrays[0]); ++i) {
        const nmo_array_t *array = io_arrays[i];
        for (size_t j = 0; array != NULL && j < array->count; ++j) {
            nmo_object_id_t id = nmo_behavior_ref_array_get_id(array, j);
            if (id == 0) continue;
            NMO_RETURN_IF_ERROR(script_edit_remove_links_for_io(
                tx,
                parent_behavior_id,
                deleted_root_id,
                id));
        }
    }
    for (size_t i = 0; i < behavior->sub_behaviors.count; ++i) {
        nmo_object_id_t sub_id = nmo_behavior_ref_array_get_id(
            &behavior->sub_behaviors, i);
        if (sub_id == 0) continue;
        nmo_behavior_state_t *sub_state = script_edit_find_behavior_state_in_repo(
            nmo_workspace_internal_type_registry(tx->workspace),
            nmo_workspace_internal_repository(tx->workspace),
            sub_id,
            NULL);
        if (sub_state == NULL) {
            continue;
        }
        NMO_RETURN_IF_ERROR(script_edit_remove_links_for_behavior_ios(
            tx,
            parent_behavior_id,
            deleted_root_id,
            sub_state));
    }
    return NMO_OK;
}

static nmo_status_t script_edit_append_behavior_owned_destroy_objects(
    nmo_script_edit_tx_t *tx,
    nmo_behavior_state_t *state)
{
    if (!tx || !state) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    for (size_t i = 0; i < state->operations.count; ++i) {
        const nmo_object_id_t operation_id =
            nmo_behavior_ref_array_get_id(&state->operations, i);
        const nmo_parameteroperation_state_t *operation =
            script_edit_find_operation_state_in_repo(
                nmo_workspace_internal_type_registry(tx->workspace),
                nmo_workspace_internal_repository(tx->workspace),
                operation_id,
                NULL);
        if (operation == NULL) {
            continue;
        }

        NMO_RETURN_IF_ERROR(
            script_edit_append_operation_slot_destroy_objects(tx, operation));
    }

    nmo_array_t *owned_arrays[] = {
        &state->inputs,
        &state->outputs,
        &state->in_parameters,
        &state->out_parameters,
        &state->local_parameters,
        &state->operations,
        &state->sub_behavior_links,
    };
    for (size_t i = 0; i < sizeof(owned_arrays) / sizeof(owned_arrays[0]); ++i) {
        for (size_t j = 0; j < owned_arrays[i]->count; ++j) {
            nmo_object_id_t id = nmo_behavior_ref_array_get_id(
                owned_arrays[i], j);
            if (id == 0) continue;
            nmo_status_t rc = script_edit_append_deferred_destroy(tx, id);
            if (rc != NMO_OK) {
                return rc;
            }
        }
    }

    for (size_t i = 0; i < state->sub_behaviors.count; ++i) {
        nmo_object_id_t sub_id = nmo_behavior_ref_array_get_id(
            &state->sub_behaviors, i);
        if (sub_id == 0) continue;
        nmo_behavior_state_t *sub_state = script_edit_find_behavior_state_in_repo(
            nmo_workspace_internal_type_registry(tx->workspace),
            nmo_workspace_internal_repository(tx->workspace),
            sub_id,
            NULL);
        if (sub_state == NULL) {
            continue;
        }
        /* the node itself too: a graph inside goes with what it holds */
        nmo_status_t rc = script_edit_append_deferred_destroy(tx, sub_id);
        if (rc != NMO_OK) {
            return rc;
        }
        rc = script_edit_append_behavior_owned_destroy_objects(tx, sub_state);
        if (rc != NMO_OK) {
            return rc;
        }
    }

    return NMO_OK;
}

NMO_API nmo_status_t nmo_script_edit_add_node(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t parent_behavior_id,
    nmo_guid_t bb_guid,
    const char *name,
    nmo_object_id_t *out_node_id)
{
    return nmo_script_edit_add_node_ex(
        tx, parent_behavior_id, bb_guid, name, NULL, out_node_id);
}

NMO_API nmo_status_t nmo_script_edit_add_node_ex(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t parent_behavior_id,
    nmo_guid_t bb_guid,
    const char *name,
    const nmo_script_edit_add_node_options_t *options,
    nmo_object_id_t *out_node_id)
{
    nmo_behavior_state_t *parent_state = NULL;
    nmo_behavior_state_t *node_state = NULL;
    const nmo_behavior_proto_t *proto = NULL;
    nmo_status_t rc = NMO_OK;
    nmo_object_id_t node_id = 0;
    nmo_manager_entry_options_t manager_entry =
        options != NULL ? options->manager_entry
                        : nmo_manager_entry_options_default();

    if (!tx || !tx->edit || parent_behavior_id == 0 || nmo_guid_is_null(bb_guid)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    parent_state = script_edit_find_behavior_state_in_repo(
        nmo_workspace_internal_type_registry(tx->workspace),
        nmo_workspace_internal_repository(tx->workspace),
        parent_behavior_id,
        NULL);
    if (!parent_state) {
        return NMO_ERR_NOT_FOUND;
    }

    proto = nmo_behavior_registry_find(nmo_context_get_bb_registry(tx->ctx), bb_guid);
    if (!proto) {
        return NMO_ERR_NOT_FOUND;
    }

    rc = nmo_workspace_edit_snapshot_behavior_state(tx->edit, parent_state);
    if (rc != NMO_OK) {
        return rc;
    }

    rc = script_edit_create_runtime_object(
        tx,
        NMO_CID_BEHAVIOR,
        (name && name[0] != '\0') ? name : proto->name,
        NMO_GUID_NULL,
        &node_id);
    if (rc != NMO_OK) {
        return rc;
    }

    node_state = script_edit_find_behavior_state_in_repo(
        nmo_workspace_internal_type_registry(tx->workspace),
        nmo_workspace_internal_repository(tx->workspace),
        node_id,
        NULL);
    if (!node_state) {
        return NMO_ERR_INVALID_STATE;
    }

    node_state->flags |= CKBEHAVIOR_BUILDINGBLOCK | CKBEHAVIOR_USEFUNCTION;
    node_state->flags &= ~CKBEHAVIOR_SCRIPT;
    node_state->flags |= proto->behavior_flags;
    node_state->compatible_class_id = proto->compatible_class_id;
    node_state->block_version = proto->version != 0u ? proto->version : 65536u;
    node_state->block_guid = bb_guid;
    node_state->priority = 0;
    nmo_behavior_set_owner_id(node_state, parent_behavior_id);

    {
        for (uint32_t i = 0; i < proto->input_count; ++i) {
            nmo_object_id_t io_id = 0;
            rc = script_edit_create_io_object(tx, proto->inputs[i],
                                              NMO_SCRIPT_EDIT_IO_INPUT,
                                              &io_id);
            if (rc != NMO_OK) {
                return rc;
            }
            rc = nmo_behavior_ref_array_append(&node_state->inputs, io_id, NULL);
            if (rc != NMO_OK) {
                return rc;
            }
        }
        for (uint32_t i = 0; i < proto->output_count; ++i) {
            nmo_object_id_t io_id = 0;
            rc = script_edit_create_io_object(tx, proto->outputs[i],
                                              NMO_SCRIPT_EDIT_IO_OUTPUT,
                                              &io_id);
            if (rc != NMO_OK) {
                return rc;
            }
            rc = nmo_behavior_ref_array_append(&node_state->outputs, io_id, NULL);
            if (rc != NMO_OK) {
                return rc;
            }
        }
        for (uint32_t i = 0; i < proto->input_param_count; ++i) {
            const nmo_behavior_param_desc_t *desc = &proto->input_params[i];
            nmo_object_id_t parameter_id = 0;
            rc = script_edit_create_parameter_object(
                tx, NMO_CID_PARAMETERIN, node_id, desc->name, desc->type_guid,
                NULL, &manager_entry, &parameter_id);
            if (rc != NMO_OK) {
                return rc;
            }
            rc = nmo_behavior_ref_array_append(
                &node_state->in_parameters, parameter_id, NULL);
            if (rc != NMO_OK) {
                return rc;
            }
            if (desc->default_value == NULL || (options != NULL && options->no_defaults)) {
                continue;
            }
            /* The default value, where Virtools Dev keeps it: a local of the
             * graph holding the block, named as the input. */
            nmo_object_id_t source_id = 0;
            rc = script_edit_create_parameter_object(
                tx, NMO_CID_PARAMETERLOCAL, parent_behavior_id, desc->name, desc->type_guid,
                desc->default_value, &manager_entry, &source_id);
            if (rc != NMO_OK) {
                return rc;
            }
            rc = nmo_behavior_ref_array_append(
                &parent_state->local_parameters, source_id, NULL);
            if (rc != NMO_OK) {
                return rc;
            }
            nmo_parameterin_state_t *input_state = script_edit_find_parameterin_state_in_repo(
                nmo_workspace_internal_type_registry(tx->workspace),
                nmo_workspace_internal_repository(tx->workspace), parameter_id, NULL);
            if (input_state == NULL) {
                return NMO_ERR_INVALID_STATE;
            }
            nmo_parameterin_set_source_id(input_state, source_id);
        }
        for (uint32_t i = 0; i < proto->output_param_count; ++i) {
            nmo_object_id_t parameter_id = 0;
            rc = script_edit_create_parameter_object(
                tx, NMO_CID_PARAMETEROUT, node_id,
                proto->output_params[i].name,
                proto->output_params[i].type_guid,
                proto->output_params[i].default_value,
                &manager_entry,
                &parameter_id);
            if (rc != NMO_OK) {
                return rc;
            }
            rc = nmo_behavior_ref_array_append(
                &node_state->out_parameters, parameter_id, NULL);
            if (rc != NMO_OK) {
                return rc;
            }
        }
        if ((proto->behavior_flags & CKBEHAVIOR_TARGETABLE) != 0u) {
            nmo_type_registry_t *registry = nmo_context_get_type_registry(tx->ctx);
            nmo_guid_t target_type_guid = NMO_GUID_NULL;
            nmo_object_id_t target_parameter_id = 0;
            uint32_t target_class_id = proto->compatible_class_id != 0
                ? (uint32_t)proto->compatible_class_id
                : (uint32_t)NMO_CID_BEOBJECT;
            if (!registry) {
                return NMO_ERR_INVALID_STATE;
            }
            rc = nmo_type_registry_class_id_to_guid(
                registry,
                target_class_id,
                &target_type_guid);
            if (rc != NMO_OK) {
                return rc;
            }
            rc = script_edit_create_parameter_object(
                tx, NMO_CID_PARAMETERIN, node_id, "Target", target_type_guid,
                NULL,
                &manager_entry,
                &target_parameter_id);
            if (rc != NMO_OK) {
                return rc;
            }
            nmo_behavior_set_target_parameter_id(
                node_state, target_parameter_id);
        }
        /* The locals and settings in the order the prototype declares them (all the locals,
           then the settings, without one) */
        uint32_t local_total = proto->local_param_count + proto->setting_count;
        bool ordered = proto->local_order != NULL && proto->local_order_count == local_total;
        uint32_t next_local = 0, next_setting = 0;
        for (uint32_t i = 0; i < local_total; ++i) {
            bool setting = ordered ? proto->local_order[i] != 0 : i >= proto->local_param_count;
            if (setting ? next_setting >= proto->setting_count
                        : next_local >= proto->local_param_count) {
                return NMO_ERR_INVALID_STATE;
            }
            const nmo_behavior_param_desc_t *desc =
                setting ? &proto->settings[next_setting++] : &proto->local_params[next_local++];
            nmo_object_id_t parameter_id = 0;
            rc = script_edit_create_parameter_object(
                tx, NMO_CID_PARAMETERLOCAL, node_id,
                desc->name,
                desc->type_guid,
                desc->default_value,
                &manager_entry,
                &parameter_id);
            if (rc != NMO_OK) {
                return rc;
            }
            if (setting && !(options != NULL && options->plain_settings)) {
                nmo_object_t *parameter_obj = nmo_object_repository_find_by_id(
                    nmo_workspace_internal_repository(tx->workspace),
                    parameter_id);
                nmo_parameterlocal_state_t *parameter_state = parameter_obj
                    ? (nmo_parameterlocal_state_t *)nmo_object_get_state(parameter_obj)
                    : NULL;
                if (!parameter_state) {
                    return NMO_ERR_INVALID_STATE;
                }
                parameter_state->is_setting = 1u;
            }
            rc = nmo_behavior_ref_array_append(
                &node_state->local_parameters, parameter_id, NULL);
            if (rc != NMO_OK) {
                return rc;
            }
        }
    }

    script_edit_update_behavior_save_flags(node_state);
    script_edit_update_behavior_save_flags(parent_state);
    (void)nmo_behavior_edit_mark_interface(tx->edit, parent_behavior_id);
    rc = nmo_behavior_ref_array_append(
        &parent_state->sub_behaviors, node_id, NULL);
    if (rc != NMO_OK) {
        return rc;
    }
    script_edit_update_behavior_save_flags(parent_state);

    nmo_script_edit_mark(
        tx,
        NMO_WORKSPACE_EDIT_OBJECT_STATE |
            NMO_WORKSPACE_EDIT_REFERENCES |
            NMO_WORKSPACE_EDIT_BEHAVIOR_GRAPH |
            NMO_WORKSPACE_EDIT_NAMES);

    if (out_node_id) {
        *out_node_id = node_id;
    }
    return NMO_OK;
}

/* A new empty script of object `owner_id` (0: of no object, as a behavior
 * file holds one), as Virtools Dev makes one: the script and topmost flags,
 * no prototype, its owner's class */
static nmo_status_t script_edit_add_script(nmo_script_edit_tx_t *tx, nmo_object_id_t owner_id,
                                           const char *name, nmo_object_id_t *out_script_id)
{
    nmo_object_repository_t *repo = nmo_workspace_internal_repository(tx->workspace);
    const nmo_type_registry_t *registry = nmo_workspace_internal_type_registry(tx->workspace);
    nmo_object_t *owner =
        owner_id != 0u ? nmo_object_repository_find_by_id(repo, owner_id) : NULL;
    if (owner_id != 0u && owner == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    if (owner != NULL &&
        (!nmo_type_query_object_is_derived_from_class(registry, owner, NMO_CID_BEOBJECT) ||
         nmo_type_query_object_is_derived_from_class(registry, owner, NMO_CID_BEHAVIOR))) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "a graph goes in a graph, or is a script of an object that has scripts");
    }
    nmo_object_id_t script_id = 0u;
    NMO_RETURN_IF_ERROR(script_edit_create_runtime_object(
        tx, NMO_CID_BEHAVIOR, (name && name[0] != '\0') ? name : "Script", NMO_GUID_NULL,
        &script_id));
    nmo_behavior_state_t *state =
        script_edit_find_behavior_state_in_repo(registry, repo, script_id, NULL);
    if (state == NULL) {
        return NMO_ERR_INVALID_STATE;
    }
    state->flags = CKBEHAVIOR_SCRIPT | CKBEHAVIOR_TOPMOST;
    state->block_guid = NMO_GUID_NULL;
    state->block_version = 0u;
    state->priority = 0;
    if (owner_id != 0u) {
        /* binding gives it its owner's class and puts it among its scripts */
        NMO_RETURN_IF_ERROR(nmo_object_edit_bind_script(tx->edit, owner_id, script_id));
    } else {
        /* a script of no object (a behavior file's) applies to any object with scripts */
        state->compatible_class_id = (int32_t)NMO_CID_BEOBJECT;
    }
    script_edit_update_behavior_save_flags(state);
    nmo_script_edit_mark(tx, NMO_WORKSPACE_EDIT_OBJECT_STATE | NMO_WORKSPACE_EDIT_REFERENCES |
                                 NMO_WORKSPACE_EDIT_BEHAVIOR_GRAPH | NMO_WORKSPACE_EDIT_NAMES);
    if (out_script_id) {
        *out_script_id = script_id;
    }
    return NMO_OK;
}

NMO_API nmo_status_t nmo_script_edit_add_graph(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t parent_behavior_id,
    const char *name,
    nmo_object_id_t *out_graph_id)
{
    if (!tx || !tx->edit) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (parent_behavior_id == 0u) {
        return script_edit_add_script(tx, 0u, name, out_graph_id); /* of no object */
    }
    nmo_behavior_state_t *parent_state = script_edit_find_behavior_state_in_repo(
        nmo_workspace_internal_type_registry(tx->workspace),
        nmo_workspace_internal_repository(tx->workspace),
        parent_behavior_id,
        NULL);
    if (!parent_state) {
        /* an object, not a graph: the new graph is a script of it */
        return script_edit_add_script(tx, parent_behavior_id, name, out_graph_id);
    }
    if ((parent_state->flags & CKBEHAVIOR_BUILDINGBLOCK) != 0u) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "a graph goes in a graph, not in a building block");
    }
    nmo_status_t rc = nmo_workspace_edit_snapshot_behavior_state(tx->edit, parent_state);
    if (rc != NMO_OK) {
        return rc;
    }
    nmo_object_id_t graph_id = 0;
    rc = script_edit_create_runtime_object(
        tx, NMO_CID_BEHAVIOR, (name && name[0] != '\0') ? name : "Graph", NMO_GUID_NULL,
        &graph_id);
    if (rc != NMO_OK) {
        return rc;
    }
    nmo_behavior_state_t *graph_state = script_edit_find_behavior_state_in_repo(
        nmo_workspace_internal_type_registry(tx->workspace),
        nmo_workspace_internal_repository(tx->workspace),
        graph_id,
        NULL);
    if (!graph_state) {
        return NMO_ERR_INVALID_STATE;
    }
    /* As Virtools Dev saves a graph: no flags, no prototype, the class its
       script applies to */
    graph_state->flags = 0u;
    graph_state->compatible_class_id = parent_state->compatible_class_id;
    graph_state->block_guid = NMO_GUID_NULL;
    graph_state->block_version = 0u;
    graph_state->priority = 0;
    nmo_behavior_set_owner_id(graph_state, parent_behavior_id);
    script_edit_update_behavior_save_flags(graph_state);

    (void)nmo_behavior_edit_mark_interface(tx->edit, parent_behavior_id);
    rc = nmo_behavior_ref_array_append(&parent_state->sub_behaviors, graph_id, NULL);
    if (rc != NMO_OK) {
        return rc;
    }
    script_edit_update_behavior_save_flags(parent_state);
    nmo_script_edit_mark(
        tx,
        NMO_WORKSPACE_EDIT_OBJECT_STATE |
            NMO_WORKSPACE_EDIT_REFERENCES |
            NMO_WORKSPACE_EDIT_BEHAVIOR_GRAPH |
            NMO_WORKSPACE_EDIT_NAMES);
    if (out_graph_id) {
        *out_graph_id = graph_id;
    }
    return NMO_OK;
}

NMO_API nmo_status_t nmo_script_edit_copy_attributes(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t target_id,
    nmo_object_id_t source_id)
{
    if (!tx || !tx->edit || target_id == 0u || source_id == 0u) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    const nmo_type_registry_t *registry = nmo_workspace_internal_type_registry(tx->workspace);
    nmo_object_repository_t *repo = nmo_workspace_internal_repository(tx->workspace);
    nmo_behavior_state_t *to = script_edit_find_behavior_state_in_repo(registry, repo, target_id, NULL);
    const nmo_behavior_state_t *from =
        script_edit_find_behavior_state_in_repo(registry, repo, source_id, NULL);
    if (to != NULL && from != NULL) {
        NMO_RETURN_IF_ERROR(nmo_workspace_edit_snapshot_behavior_state(tx->edit, to));
        to->flags = from->flags;
        to->priority = from->priority;
        to->compatible_class_id = from->compatible_class_id;
        to->block_version = from->block_version;
        /* a script's: whether it starts active, how its scene activates it */
        to->runtime_flags = from->runtime_flags;
        to->single_activity_flags = from->single_activity_flags;
        to->has_single_activity = from->has_single_activity;
        script_edit_update_behavior_save_flags(to);
        if ((from->flags & CKBEHAVIOR_SCRIPT) != 0u) {
            /* and the scenes it is in, the level's too: a composition starts a
               script as its scene says */
            NMO_RETURN_IF_ERROR(nmo_scene_edit_copy_membership(tx->edit, target_id, source_id));
        }
    } else if (script_edit_find_state_in_repo(registry, repo, target_id, NMO_CID_BEHAVIORIO,
                                              CKPGUID_BEHAVIORIO, NULL) != NULL) {
        /* an IO: whether it was active when saved (a script's start) */
        nmo_behaviorio_state_t *io_to = (nmo_behaviorio_state_t *)script_edit_find_state_in_repo(
            registry, repo, target_id, NMO_CID_BEHAVIORIO, CKPGUID_BEHAVIORIO, NULL);
        const nmo_behaviorio_state_t *io_from =
            (const nmo_behaviorio_state_t *)script_edit_find_state_in_repo(
                registry, repo, source_id, NMO_CID_BEHAVIORIO, CKPGUID_BEHAVIORIO, NULL);
        if (io_from == NULL) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                             "attributes are copied between behaviors, IOs or inputs");
        }
        NMO_RETURN_IF_ERROR(nmo_workspace_edit_snapshot_bytes(tx->edit, &io_to->old_flags,
                                                              sizeof(io_to->old_flags)));
        io_to->old_flags = (io_to->old_flags & ~NMO_BEHAVIORIO_OLD_ACTIVE) |
                           (io_from->old_flags & NMO_BEHAVIORIO_OLD_ACTIVE);
    } else {
        nmo_parameterin_state_t *in_to =
            script_edit_find_parameterin_state_in_repo(registry, repo, target_id, NULL);
        const nmo_parameterin_state_t *in_from =
            script_edit_find_parameterin_state_in_repo(registry, repo, source_id, NULL);
        if (in_to == NULL || in_from == NULL) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                             "attributes are copied between behaviors, IOs or inputs");
        }
        NMO_RETURN_IF_ERROR(nmo_workspace_edit_snapshot_bytes(tx->edit, in_to, sizeof(*in_to)));
        in_to->is_disabled = in_from->is_disabled;
    }
    nmo_script_edit_mark(tx, NMO_WORKSPACE_EDIT_OBJECT_STATE);
    return script_edit_note_changed_id(tx, target_id);
}

/* Pair the objects of the subtree of `source_id` with those of its copy
 * `target_id` (made by copying it: the same nodes, IOs, parameters, links and
 * operations in the same order). */
static nmo_status_t script_edit_pair_copy(nmo_script_edit_tx_t *tx, nmo_object_id_t source_id,
                                          nmo_object_id_t target_id, nmo_id_remap_t *pairs)
{
    const nmo_type_registry_t *registry = nmo_workspace_internal_type_registry(tx->workspace);
    nmo_object_repository_t *repo = nmo_workspace_internal_repository(tx->workspace);
    const nmo_behavior_state_t *from = script_edit_find_behavior_state_in_repo(registry, repo,
                                                                               source_id, NULL);
    const nmo_behavior_state_t *to = script_edit_find_behavior_state_in_repo(registry, repo,
                                                                             target_id, NULL);
    if (from == NULL || to == NULL) {
        return NMO_OK;
    }
    NMO_RETURN_IF_ERROR(nmo_id_remap_add(pairs, source_id, target_id));
    const nmo_array_t *lists[][2] = {
        {&from->inputs, &to->inputs},
        {&from->outputs, &to->outputs},
        {&from->in_parameters, &to->in_parameters},
        {&from->out_parameters, &to->out_parameters},
        {&from->sub_behavior_links, &to->sub_behavior_links},
    };
    for (size_t l = 0; l < sizeof(lists) / sizeof(lists[0]); ++l) {
        size_t count = lists[l][0]->count < lists[l][1]->count ? lists[l][0]->count
                                                               : lists[l][1]->count;
        for (size_t i = 0; i < count; ++i) {
            NMO_RETURN_IF_ERROR(nmo_id_remap_add(pairs,
                                                 nmo_behavior_ref_array_get_id(lists[l][0], i),
                                                 nmo_behavior_ref_array_get_id(lists[l][1], i)));
        }
    }
    if (nmo_behavior_target_parameter_id(from) != 0u && nmo_behavior_target_parameter_id(to) != 0u) {
        NMO_RETURN_IF_ERROR(nmo_id_remap_add(pairs, nmo_behavior_target_parameter_id(from),
                                             nmo_behavior_target_parameter_id(to)));
    }
    size_t locals = from->local_parameters.count < to->local_parameters.count
        ? from->local_parameters.count
        : to->local_parameters.count;
    for (size_t i = 0; i < locals; ++i) {
        NMO_RETURN_IF_ERROR(nmo_id_remap_add(
            pairs, nmo_behavior_ref_array_get_id(&from->local_parameters, i),
            nmo_behavior_ref_array_get_id(&to->local_parameters, i)));
    }
    size_t ops = from->operations.count < to->operations.count ? from->operations.count
                                                               : to->operations.count;
    for (size_t i = 0; i < ops; ++i) {
        nmo_object_id_t a = nmo_behavior_ref_array_get_id(&from->operations, i);
        nmo_object_id_t b = nmo_behavior_ref_array_get_id(&to->operations, i);
        NMO_RETURN_IF_ERROR(nmo_id_remap_add(pairs, a, b));
        const nmo_parameteroperation_state_t *op_a =
            script_edit_find_operation_state_in_repo(registry, repo, a, NULL);
        const nmo_parameteroperation_state_t *op_b =
            script_edit_find_operation_state_in_repo(registry, repo, b, NULL);
        if (op_a != NULL && op_b != NULL) {
            NMO_RETURN_IF_ERROR(nmo_id_remap_add(pairs, nmo_parameteroperation_in1_id(op_a),
                                                 nmo_parameteroperation_in1_id(op_b)));
            NMO_RETURN_IF_ERROR(nmo_id_remap_add(pairs, nmo_parameteroperation_in2_id(op_a),
                                                 nmo_parameteroperation_in2_id(op_b)));
            NMO_RETURN_IF_ERROR(nmo_id_remap_add(pairs, nmo_parameteroperation_out_id(op_a),
                                                 nmo_parameteroperation_out_id(op_b)));
        }
    }
    size_t subs = from->sub_behaviors.count < to->sub_behaviors.count ? from->sub_behaviors.count
                                                                      : to->sub_behaviors.count;
    for (size_t i = 0; i < subs; ++i) {
        NMO_RETURN_IF_ERROR(script_edit_pair_copy(
            tx, nmo_behavior_ref_array_get_id(&from->sub_behaviors, i),
            nmo_behavior_ref_array_get_id(&to->sub_behaviors, i), pairs));
    }
    return NMO_OK;
}

/* An id of a layout: the one `user` (a remap) maps it to, or itself */
static nmo_object_id_t script_edit_layout_map_id(nmo_object_id_t id, void *user)
{
    nmo_object_id_t mapped = 0u;
    if (id != 0u && id != NMO_OBJECT_ID_INVALID &&
        nmo_id_remap_lookup_id((const nmo_id_remap_t *)user, id, &mapped) == NMO_OK &&
        mapped != 0u) {
        return mapped;
    }
    return id;
}

/* Give each behavior of the copy the editor layout of its original:
   `authored` maps the file's authored ids, `pairs` the original's runtime
   ids, to the ids the copy's layout names */
static nmo_status_t script_edit_copy_layouts(nmo_script_edit_tx_t *tx, nmo_object_id_t source_id,
                                             nmo_object_id_t target_id,
                                             const nmo_id_remap_t *authored,
                                             const nmo_id_remap_t *pairs)
{
    const nmo_type_registry_t *registry = nmo_workspace_internal_type_registry(tx->workspace);
    nmo_object_repository_t *repo = nmo_workspace_internal_repository(tx->workspace);
    const nmo_behavior_state_t *from = script_edit_find_behavior_state_in_repo(registry, repo,
                                                                               source_id, NULL);
    nmo_behavior_state_t *to = script_edit_find_behavior_state_in_repo(registry, repo, target_id,
                                                                       NULL);
    if (from == NULL || to == NULL) {
        return NMO_OK;
    }
    if (from->interface_data != NULL &&
        (from->interface_chunk == NULL || from->interface_chunk->ids.count == 0u)) {
        /* a layout without an id table (as a file saves one, naming file
           indices): its parsed form, its ids the copy's */
        nmo_interface_data_t *layout = NULL;
        NMO_RETURN_IF_ERROR(nmo_interface_data_copy(
            nmo_workspace_internal_document_arena(tx->workspace), &layout, from->interface_data));
        nmo_interface_data_map_ids(layout, script_edit_layout_map_id,
                                   (void *)(from->interface_ids_are_runtime ? pairs : authored));
        NMO_RETURN_IF_ERROR(nmo_workspace_edit_snapshot_behavior_state(tx->edit, to));
        to->has_interface = true;
        to->interface_chunk = NULL;
        to->interface_data = layout;
        to->interface_ids_are_runtime = true;
    } else if (from->has_interface || from->interface_chunk != NULL) {
        nmo_chunk_t *layout = NULL;
        if (from->interface_chunk != NULL) {
            layout = nmo_chunk_clone(from->interface_chunk,
                                     nmo_workspace_internal_document_arena(tx->workspace));
            if (layout == NULL) {
                return NMO_ERR_NOMEM;
            }
            /* its ids are the authored ones; make them runtime ids, the
               original's objects' the copy's (the save writes file indices) */
            NMO_RETURN_IF_ERROR(nmo_chunk_remap_object_ids(layout, authored));
            nmo_chunk_set_file_context(layout, NULL);
        }
        NMO_RETURN_IF_ERROR(nmo_workspace_edit_snapshot_behavior_state(tx->edit, to));
        to->has_interface = from->has_interface || layout != NULL;
        to->interface_chunk = layout;
        to->interface_data = NULL;
        to->interface_ids_are_runtime = layout != NULL;
    }
    size_t subs = from->sub_behaviors.count < to->sub_behaviors.count ? from->sub_behaviors.count
                                                                      : to->sub_behaviors.count;
    for (size_t i = 0; i < subs; ++i) {
        NMO_RETURN_IF_ERROR(script_edit_copy_layouts(
            tx, nmo_behavior_ref_array_get_id(&from->sub_behaviors, i),
            nmo_behavior_ref_array_get_id(&to->sub_behaviors, i), authored, pairs));
    }
    return NMO_OK;
}

NMO_API nmo_status_t nmo_script_edit_move_node(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t node_id,
    nmo_object_id_t before_id)
{
    if (!tx || !tx->edit || node_id == 0u || before_id == 0u) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_object_id_t parent_id = 0u, node_parent_id = 0u;
    const bool before_nested =
        script_edit_find_direct_parent_behavior(tx->session, before_id, &parent_id);
    const bool node_nested =
        script_edit_find_direct_parent_behavior(tx->session, node_id, &node_parent_id);
    if (!before_nested && !node_nested) {
        /* two scripts: among the scripts of the object they share */
        nmo_object_id_t owner_id = 0u, before_owner_id = 0u;
        const bool node_owned =
            nmo_object_edit_find_script_owner(tx->edit, node_id, &owner_id) == NMO_OK;
        const bool before_owned =
            nmo_object_edit_find_script_owner(tx->edit, before_id, &before_owner_id) == NMO_OK;
        if (node_owned && before_owned && owner_id == before_owner_id) {
            NMO_RETURN_IF_ERROR(nmo_object_edit_move_script(tx->edit, owner_id, node_id,
                                                            before_id));
            nmo_script_edit_mark(tx, NMO_WORKSPACE_EDIT_OBJECT_STATE);
            return NMO_OK;
        }
        if (!node_owned && !before_owned) {
            return NMO_OK; /* scripts of no object: no list orders them */
        }
    }
    if (!before_nested || !node_nested || parent_id != node_parent_id) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "a node moves among the nodes of its own graph, a script among the "
                         "scripts of its object");
    }
    nmo_behavior_state_t *parent = script_edit_find_behavior_state_in_repo(
        nmo_workspace_internal_type_registry(tx->workspace),
        nmo_workspace_internal_repository(tx->workspace), parent_id, NULL);
    size_t from = 0u, to = 0u;
    if (parent == NULL || !nmo_behavior_ref_array_find(&parent->sub_behaviors, node_id, &from) ||
        !nmo_behavior_ref_array_find(&parent->sub_behaviors, before_id, &to)) {
        return NMO_ERR_NOT_FOUND;
    }
    if (from == to || from + 1u == to) {
        return NMO_OK;
    }
    NMO_RETURN_IF_ERROR(nmo_workspace_edit_snapshot_behavior_state(tx->edit, parent));
    nmo_behavior_ref_t *items = (nmo_behavior_ref_t *)parent->sub_behaviors.data;
    nmo_behavior_ref_t moved = items[from];
    if (from < to) {
        memmove(&items[from], &items[from + 1u], (to - 1u - from) * sizeof(items[0]));
        items[to - 1u] = moved;
    } else {
        memmove(&items[to + 1u], &items[to], (from - to) * sizeof(items[0]));
        items[to] = moved;
    }
    (void)nmo_behavior_edit_mark_interface(tx->edit, parent_id);
    nmo_script_edit_mark(tx, NMO_WORKSPACE_EDIT_OBJECT_STATE | NMO_WORKSPACE_EDIT_BEHAVIOR_GRAPH);
    return script_edit_note_changed_id(tx, parent_id);
}

NMO_API nmo_status_t nmo_script_edit_list_parameter(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t behavior_id,
    nmo_object_id_t parameter_id)
{
    if (!tx || !tx->edit || behavior_id == 0u || parameter_id == 0u) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    const nmo_type_registry_t *registry = nmo_workspace_internal_type_registry(tx->workspace);
    nmo_object_repository_t *repo = nmo_workspace_internal_repository(tx->workspace);
    nmo_behavior_state_t *behavior =
        script_edit_find_behavior_state_in_repo(registry, repo, behavior_id, NULL);
    nmo_object_t *parameter = nmo_object_repository_find_by_id(repo, parameter_id);
    if (behavior == NULL || parameter == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    nmo_array_t *list = NULL;
    switch (nmo_object_get_class_id(parameter)) {
    case NMO_CID_PARAMETERIN:
        list = &behavior->in_parameters;
        break;
    case NMO_CID_PARAMETEROUT:
        list = &behavior->out_parameters;
        break;
    default:
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "a behavior lists input and output parameters");
    }
    if (nmo_behavior_ref_array_find(list, parameter_id, NULL)) {
        return NMO_OK;
    }
    NMO_RETURN_IF_ERROR(nmo_workspace_edit_snapshot_behavior_state(tx->edit, behavior));
    NMO_RETURN_IF_ERROR(nmo_behavior_ref_array_append(list, parameter_id, NULL));
    script_edit_update_behavior_save_flags(behavior);
    (void)nmo_behavior_edit_mark_interface(tx->edit, behavior_id);
    nmo_script_edit_mark(tx, NMO_WORKSPACE_EDIT_OBJECT_STATE | NMO_WORKSPACE_EDIT_REFERENCES |
                                 NMO_WORKSPACE_EDIT_BEHAVIOR_GRAPH);
    return script_edit_note_changed_id(tx, behavior_id);
}

NMO_API nmo_status_t nmo_script_edit_copy_interface(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t target_id,
    nmo_object_id_t source_id)
{
    return nmo_script_edit_copy_interface_ex(tx, target_id, source_id, NULL, 0u);
}

NMO_API nmo_status_t nmo_script_edit_copy_interface_ex(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t target_id,
    nmo_object_id_t source_id,
    const nmo_object_id_t *others,
    size_t other_count)
{
    if (!tx || !tx->edit || target_id == 0u || source_id == 0u ||
        (other_count > 0u && others == NULL)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_arena_t *arena = nmo_workspace_internal_document_arena(tx->workspace);
    nmo_id_remap_t *pairs = nmo_id_remap_create(arena);
    nmo_id_remap_t *authored = nmo_id_remap_create(arena);
    if (pairs == NULL || authored == NULL) {
        return NMO_ERR_NOMEM;
    }
    /* the other subtrees first: this one's pairs win where they overlap */
    for (size_t i = 0u; i < other_count; ++i) {
        NMO_RETURN_IF_ERROR(script_edit_pair_copy(tx, others[2u * i + 1u], others[2u * i],
                                                  pairs));
    }
    NMO_RETURN_IF_ERROR(script_edit_pair_copy(tx, source_id, target_id, pairs));
    /* every authored id of the file -> the runtime id the copy's layout names */
    nmo_object_repository_t *repo = nmo_workspace_internal_repository(tx->workspace);
    size_t count = nmo_object_repository_get_count(repo);
    for (size_t i = 0; i < count; ++i) {
        nmo_object_t *object = nmo_object_repository_get_by_index(repo, i);
        if (object == NULL || object->file_id == 0u) {
            continue;
        }
        nmo_object_id_t runtime_id = object->id;
        nmo_object_id_t copy_id = 0u;
        if (nmo_id_remap_lookup_id(pairs, runtime_id, &copy_id) == NMO_OK && copy_id != 0u) {
            runtime_id = copy_id;
        }
        NMO_RETURN_IF_ERROR(nmo_id_remap_add(authored, object->file_id, runtime_id));
    }
    NMO_RETURN_IF_ERROR(script_edit_copy_layouts(tx, source_id, target_id, authored, pairs));
    nmo_script_edit_mark(tx, NMO_WORKSPACE_EDIT_OBJECT_STATE | NMO_WORKSPACE_EDIT_REFERENCES);
    return script_edit_note_changed_id(tx, target_id);
}

/* Remove script `script_id` of object `owner_id` (0: of no object): off its
 * owner's scripts, then destroyed with every object it holds, as a removed
 * node is */
static nmo_status_t script_edit_remove_script(nmo_script_edit_tx_t *tx, nmo_object_id_t owner_id,
                                              nmo_object_id_t script_id,
                                              nmo_behavior_state_t *script_state,
                                              uint32_t delete_flags)
{
    if (owner_id != 0u) {
        NMO_RETURN_IF_ERROR(nmo_object_edit_unbind_script(tx->edit, owner_id, script_id));
    } else {
        nmo_object_id_t holder = 0u;
        if ((script_state->flags & CKBEHAVIOR_SCRIPT) == 0u ||
            nmo_object_edit_find_script_owner(tx->edit, script_id, &holder) == NMO_OK ||
            script_edit_find_direct_parent_behavior(tx->session, script_id, &holder)) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                             "only a script of no object is removed without a parent");
        }
    }
    NMO_RETURN_IF_ERROR(script_edit_append_behavior_owned_destroy_objects(tx, script_state));
    nmo_object_id_t *expanded_ids = NULL;
    size_t expanded_count = 0u;
    NMO_RETURN_IF_ERROR(nmo_workspace_internal_preview_destroy(
        tx->workspace, &script_id, 1, delete_flags,
        nmo_workspace_internal_document_arena(tx->workspace), &expanded_ids, &expanded_count));
    for (size_t i = 0u; i < expanded_count; ++i) {
        NMO_RETURN_IF_ERROR(script_edit_append_deferred_destroy(tx, expanded_ids[i]));
    }
    nmo_script_edit_mark(tx, NMO_WORKSPACE_EDIT_OBJECT_STATE | NMO_WORKSPACE_EDIT_REFERENCES |
                                 NMO_WORKSPACE_EDIT_BEHAVIOR_GRAPH);
    return NMO_OK;
}

NMO_API nmo_status_t nmo_script_edit_remove_node(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t parent_behavior_id,
    nmo_object_id_t node_id,
    uint32_t delete_flags)
{
    nmo_behavior_state_t *parent_state = NULL;
    nmo_behavior_state_t *node_state = NULL;
    nmo_object_id_t *expanded_ids = NULL;
    size_t expanded_count = 0;
    size_t node_index = 0;
    nmo_status_t rc = NMO_OK;

    if (!tx || !tx->edit || node_id == 0) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    parent_state = script_edit_find_behavior_state_in_repo(
        nmo_workspace_internal_type_registry(tx->workspace),
        nmo_workspace_internal_repository(tx->workspace),
        parent_behavior_id,
        NULL);
    node_state = script_edit_find_behavior_state_in_repo(
        nmo_workspace_internal_type_registry(tx->workspace),
        nmo_workspace_internal_repository(tx->workspace),
        node_id,
        NULL);
    if (!node_state) {
        return NMO_ERR_NOT_FOUND;
    }
    if (!parent_state) {
        /* the parent is an object, the node one of its scripts */
        return script_edit_remove_script(tx, parent_behavior_id, node_id, node_state,
                                         delete_flags);
    }
    if (!nmo_behavior_ref_array_find(
            &parent_state->sub_behaviors, node_id, &node_index)) {
        return NMO_ERR_NOT_FOUND;
    }

    rc = script_edit_remove_links_for_behavior_ios(
        tx, parent_behavior_id, node_id, node_state);
    if (rc != NMO_OK) {
        return rc;
    }

    rc = script_edit_append_behavior_owned_destroy_objects(tx, node_state);
    if (rc != NMO_OK) {
        return rc;
    }

    rc = nmo_workspace_internal_preview_destroy(
        tx->workspace,
        &node_id,
        1,
        delete_flags,
        nmo_workspace_internal_document_arena(tx->workspace),
        &expanded_ids,
        &expanded_count);
    if (rc != NMO_OK) {
        return rc;
    }

    rc = nmo_workspace_edit_snapshot_behavior_state(tx->edit, parent_state);
    if (rc != NMO_OK) {
        return rc;
    }
    rc = nmo_array_remove(&parent_state->sub_behaviors, node_index, NULL);
    if (rc != NMO_OK) {
        return rc;
    }
    /* The locals that held the values of the node's inputs (where add_node
     * and Virtools Dev keep them) go with it, unless something else uses them. */
    {
        const nmo_type_registry_t *registry = nmo_workspace_internal_type_registry(tx->workspace);
        nmo_object_repository_t *repo = nmo_workspace_internal_repository(tx->workspace);
        size_t input_count = node_state->in_parameters.count;
        for (size_t i = 0; i <= input_count; ++i) {
            nmo_object_id_t input_id = i < input_count
                ? nmo_behavior_ref_array_get_id(&node_state->in_parameters, i)
                : nmo_behavior_target_parameter_id(node_state);
            rc = script_edit_drop_unused_value_local(
                tx, parent_behavior_id,
                nmo_parameterin_source_id(
                    script_edit_find_parameterin_state_in_repo(registry, repo, input_id, NULL)));
            if (rc != NMO_OK) {
                return rc;
            }
        }
    }
    script_edit_update_behavior_save_flags(parent_state);

    for (size_t i = 0; i < expanded_count; ++i) {
        rc = script_edit_append_deferred_destroy(tx, expanded_ids[i]);
        if (rc != NMO_OK) {
            return rc;
        }
    }

    nmo_script_edit_mark(
        tx,
        NMO_WORKSPACE_EDIT_OBJECT_STATE |
            NMO_WORKSPACE_EDIT_REFERENCES |
            NMO_WORKSPACE_EDIT_BEHAVIOR_GRAPH);
    return NMO_OK;
}

NMO_API nmo_status_t nmo_script_edit_add_io(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t behavior_id,
    nmo_script_edit_io_kind_t kind,
    const char *name,
    nmo_object_id_t *out_io_id)
{
    nmo_behavior_state_t *behavior = NULL;
    nmo_array_t *array = NULL;
    nmo_object_id_t io_id = 0;
    nmo_status_t rc = NMO_OK;

    if (!tx || !tx->edit || behavior_id == 0 || !name || name[0] == '\0') {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    behavior = script_edit_find_behavior_state_in_repo(
        nmo_workspace_internal_type_registry(tx->workspace),
        nmo_workspace_internal_repository(tx->workspace),
        behavior_id,
        NULL);
    if (!behavior) {
        return NMO_ERR_NOT_FOUND;
    }

    rc = nmo_workspace_edit_snapshot_behavior_state(tx->edit, behavior);
    if (rc != NMO_OK) {
        return rc;
    }

    rc = script_edit_create_io_object(tx, name, kind, &io_id);
    if (rc != NMO_OK) {
        return rc;
    }

    array = kind == NMO_SCRIPT_EDIT_IO_INPUT ? &behavior->inputs
                                             : &behavior->outputs;
    rc = nmo_behavior_ref_array_append(array, io_id, NULL);
    if (rc != NMO_OK) {
        return rc;
    }
    script_edit_update_behavior_save_flags(behavior);
    nmo_behavior_edit_mark_interface(tx->edit, behavior_id);
    nmo_script_edit_mark(
        tx,
        NMO_WORKSPACE_EDIT_OBJECT_STATE |
            NMO_WORKSPACE_EDIT_REFERENCES |
            NMO_WORKSPACE_EDIT_BEHAVIOR_GRAPH |
            NMO_WORKSPACE_EDIT_NAMES);
    rc = script_edit_note_changed_id(tx, behavior_id);
    if (rc != NMO_OK) {
        return rc;
    }

    if (out_io_id) {
        *out_io_id = io_id;
    }
    return NMO_OK;
}

nmo_status_t script_edit_rename_behavior(
    nmo_workspace_t *workspace,
    nmo_workspace_edit_t *edit,
    nmo_object_id_t behavior_id,
    const char *name)
{
    if (!workspace || !edit || behavior_id == 0 || !name || name[0] == '\0') {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (!script_edit_find_behavior_state_in_repo(
            nmo_workspace_internal_type_registry(workspace),
            nmo_workspace_internal_repository(workspace),
            behavior_id,
            NULL)) {
        return NMO_ERR_NOT_FOUND;
    }
    return nmo_object_edit_rename(edit, behavior_id, name);
}

NMO_API nmo_status_t nmo_script_edit_rename_node(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t node_id,
    const char *name)
{
    if (!tx) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    return script_edit_rename_behavior(tx->workspace, tx->edit, node_id, name);
}

NMO_API nmo_status_t nmo_script_edit_rename_io(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t io_id,
    const char *name)
{
    const nmo_behavior_index_t *index = NULL;
    const nmo_port_owner_t *owner = NULL;
    nmo_status_t rc = NMO_OK;

    if (!tx || !tx->edit || io_id == 0 || !name || name[0] == '\0') {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    rc = script_edit_require_behavior_index(tx, &index);
    if (rc != NMO_OK) {
        return rc;
    }

    owner = nmo_behavior_index_find(index, io_id);
    if (!owner || (owner->kind != NMO_PORT_IO_IN && owner->kind != NMO_PORT_IO_OUT)) {
        return NMO_ERR_NOT_FOUND;
    }

    rc = nmo_object_edit_rename(tx->edit, io_id, name);
    if (rc != NMO_OK) {
        return rc;
    }
    (void)nmo_behavior_edit_mark_interface(tx->edit, owner->owner_id);
    return NMO_OK;
}

NMO_API nmo_status_t nmo_script_edit_remove_io(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t io_id,
    bool detach_links)
{
    const nmo_behavior_index_t *index = NULL;
    const nmo_port_owner_t *owner = NULL;
    nmo_behavior_state_t *behavior = NULL;
    nmo_array_t *array = NULL;
    nmo_status_t rc = NMO_OK;

    if (!tx || !tx->edit || io_id == 0) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    rc = script_edit_require_behavior_index(tx, &index);
    if (rc != NMO_OK) {
        return rc;
    }

    owner = nmo_behavior_index_find(index, io_id);
    if (!owner || (owner->kind != NMO_PORT_IO_IN && owner->kind != NMO_PORT_IO_OUT)) {
        return NMO_ERR_NOT_FOUND;
    }
    if (!detach_links &&
        script_edit_io_is_linked_in_repo(
            nmo_workspace_internal_type_registry(tx->workspace),
            nmo_workspace_internal_repository(tx->workspace),
            io_id)) {
        return NMO_ERR_VALIDATION_FAILED;
    }
    if (detach_links) {
        rc = script_edit_remove_links_for_io(tx, owner->owner_id, 0u, io_id);
        if (rc != NMO_OK) {
            return rc;
        }
    }

    behavior = script_edit_find_behavior_state_in_repo(
        nmo_workspace_internal_type_registry(tx->workspace),
        nmo_workspace_internal_repository(tx->workspace),
        owner->owner_id,
        NULL);
    if (!behavior) {
        return NMO_ERR_INVALID_STATE;
    }

    rc = nmo_workspace_edit_snapshot_behavior_state(tx->edit, behavior);
    if (rc != NMO_OK) {
        return rc;
    }

    array = owner->kind == NMO_PORT_IO_IN ? &behavior->inputs : &behavior->outputs;
    rc = nmo_array_remove(array, (size_t)owner->index, NULL);
    if (rc != NMO_OK) {
        return rc;
    }
    script_edit_update_behavior_save_flags(behavior);

    rc = script_edit_append_removed_io_ref(tx,
                                           owner->owner_id,
                                           owner->kind,
                                           (size_t)owner->index);
    if (rc != NMO_OK) {
        return rc;
    }

    rc = script_edit_append_deferred_destroy(tx, io_id);
    if (rc != NMO_OK) {
        return rc;
    }
    (void)nmo_behavior_edit_mark_interface(tx->edit, owner->owner_id);
    nmo_script_edit_mark(
        tx,
        NMO_WORKSPACE_EDIT_OBJECT_STATE |
            NMO_WORKSPACE_EDIT_REFERENCES |
            NMO_WORKSPACE_EDIT_BEHAVIOR_GRAPH);
    return NMO_OK;
}

nmo_status_t script_edit_make_building_block(
    nmo_workspace_edit_t *edit,
    nmo_behavior_state_t *state,
    nmo_guid_t block_guid,
    uint32_t block_version,
    bool clear_graph)
{
    nmo_status_t rc = NMO_OK;

    if (!edit || !state) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    rc = nmo_workspace_edit_snapshot_behavior_state(edit, state);
    if (rc != NMO_OK) {
        return rc;
    }

    state->flags |= CKBEHAVIOR_BUILDINGBLOCK | CKBEHAVIOR_USEFUNCTION;
    state->flags &= ~CKBEHAVIOR_SCRIPT;
    state->priority = 0;
    state->block_guid = block_guid;
    state->block_version = block_version != 0u ? block_version : 65536u;

    if (clear_graph) {
        nmo_array_clear(&state->sub_behaviors);
        nmo_array_clear(&state->sub_behavior_links);
        nmo_array_clear(&state->operations);
        nmo_array_clear(&state->local_parameters);
        state->save_flags &= ~(CK_STATESAVE_BEHAVIORSUBBEHAV |
                               CK_STATESAVE_BEHAVIORSUBLINKS |
                               CK_STATESAVE_BEHAVIOROPERATIONS |
                               CK_STATESAVE_BEHAVIORLOCALPARAMS);
        state->has_save_flags = true;
    }

    nmo_workspace_edit_mark(
        edit, NMO_WORKSPACE_EDIT_OBJECT_STATE |
              (clear_graph ? (NMO_WORKSPACE_EDIT_BEHAVIOR_GRAPH |
                              NMO_WORKSPACE_EDIT_REFERENCES)
                           : 0u));
    return NMO_OK;
}
