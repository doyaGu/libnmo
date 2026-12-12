/**
 * @file script_edit_parameter_wiring.c
 * @brief Parameter ownership resolution, scope checks, and wiring primitives.
 */

#include "script_edit_internal.h"

#include "edit/nmo_behavior_edit.h"
#include "object/nmo_class_ids.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_query.h"

#include <stddef.h>

static bool script_edit_is_parameter_owner_kind(nmo_port_kind_t kind)
{
    return kind == NMO_PORT_PARAM_IN ||
           kind == NMO_PORT_PARAM_OUT ||
           kind == NMO_PORT_PARAM_LOCAL ||
           kind == NMO_PORT_PARAM_TARGET;
}

bool script_edit_find_parameter_owner(
    const nmo_behavior_index_t *index,
    nmo_object_id_t parameter_id,
    const nmo_port_owner_t **out_owner)
{
    const nmo_port_owner_t *owner = NULL;

    if (out_owner) {
        *out_owner = NULL;
    }
    if (!index || parameter_id == 0) {
        return false;
    }

    owner = nmo_behavior_index_find(index, parameter_id);
    if (!owner || !script_edit_is_parameter_owner_kind(owner->kind)) {
        return false;
    }
    if (out_owner) {
        *out_owner = owner;
    }
    return true;
}

/* A slot of an operation belongs to the graph that holds the operation. */
static bool script_edit_find_operation_slot_owner(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    const nmo_behavior_index_t *index,
    nmo_object_t *object,
    nmo_port_owner_t *out_owner)
{
    const nmo_parameterin_state_t *input = NULL;
    const nmo_parameterout_state_t *output = NULL;
    const nmo_parameteroperation_state_t *operation = NULL;
    const nmo_port_owner_t *operation_owner = NULL;
    nmo_object_id_t parameter_id = nmo_object_get_id(object);
    nmo_object_id_t operation_id = 0u;
    nmo_port_kind_t kind = NMO_PORT_PARAM_IN;

    input = (const nmo_parameterin_state_t *)script_edit_get_object_state(
        registry, object, NMO_CID_PARAMETERIN, CKPGUID_PARAMETERIN);
    if (input) {
        operation_id = nmo_parameterin_owner_id(input);
    } else {
        output = (const nmo_parameterout_state_t *)script_edit_get_object_state(
            registry, object, NMO_CID_PARAMETEROUT, CKPGUID_PARAMETEROUT);
        if (!output) {
            return false;
        }
        operation_id = nmo_parameterout_owner_id(output);
        kind = NMO_PORT_PARAM_OUT;
    }
    if (operation_id == 0u) {
        /* a slot saved without its owner: the operation that lists it */
        size_t count = nmo_object_repository_get_count(repo);
        for (size_t i = 0u; i < count && operation_id == 0u; ++i) {
            nmo_object_t *candidate = nmo_object_repository_get_by_index(repo, i);
            const nmo_parameteroperation_state_t *op = candidate != NULL
                ? script_edit_find_operation_state_in_repo(
                      registry, repo, nmo_object_get_id(candidate), NULL)
                : NULL;
            if (op != NULL &&
                (input ? (nmo_parameteroperation_in1_id(op) == parameter_id ||
                          nmo_parameteroperation_in2_id(op) == parameter_id)
                       : nmo_parameteroperation_out_id(op) == parameter_id)) {
                operation_id = nmo_object_get_id(candidate);
            }
        }
    }

    operation_owner = operation_id != 0u
        ? nmo_behavior_index_find(index, operation_id)
        : NULL;
    if (!operation_owner || operation_owner->kind != NMO_PORT_OPERATION) {
        return false;
    }
    operation = script_edit_find_operation_state_in_repo(
        registry, repo, operation_id, NULL);
    if (!operation ||
        (input && nmo_parameteroperation_in1_id(operation) != parameter_id &&
         nmo_parameteroperation_in2_id(operation) != parameter_id) ||
        (output && nmo_parameteroperation_out_id(operation) != parameter_id)) {
        return false;
    }

    out_owner->owner_id = operation_owner->owner_id;
    out_owner->index = -1;
    out_owner->kind = kind;
    return true;
}

/* The value an input parameter holds as its own source belongs to that input's owner. */
static bool script_edit_find_input_source_owner(
    const nmo_type_registry_t *registry,
    nmo_object_repository_t *repo,
    const nmo_behavior_index_t *index,
    nmo_object_id_t parameter_id,
    nmo_port_owner_t *out_owner)
{
    size_t object_count = nmo_object_repository_get_count(repo);

    for (size_t i = 0; i < object_count; ++i) {
        nmo_object_t *object = nmo_object_repository_get_by_index(repo, i);
        const nmo_parameterin_state_t *input = NULL;
        const nmo_port_owner_t *owner = NULL;

        if (!object) {
            continue;
        }
        input = (const nmo_parameterin_state_t *)script_edit_get_object_state(
            registry, object, NMO_CID_PARAMETERIN, CKPGUID_PARAMETERIN);
        if (!input || input->is_shared ||
            nmo_parameterin_source_id(input) != parameter_id) {
            continue;
        }
        if (script_edit_find_parameter_owner(
                index, nmo_object_get_id(object), &owner)) {
            *out_owner = *owner;
            return true;
        }
        if (script_edit_find_operation_slot_owner(
                registry, repo, index, object, out_owner)) {
            return true;
        }
    }
    return false;
}

bool script_edit_resolve_parameter_owner(
    nmo_script_edit_tx_t *tx,
    const nmo_behavior_index_t *index,
    nmo_object_id_t parameter_id,
    nmo_port_owner_t *out_owner)
{
    const nmo_port_owner_t *owner = NULL;
    const nmo_type_registry_t *registry = NULL;
    nmo_object_repository_t *repo = NULL;
    nmo_object_t *object = NULL;
    nmo_port_owner_t resolved = {0};

    if (script_edit_find_parameter_owner(index, parameter_id, &owner)) {
        resolved = *owner;
    } else {
        /* The index records the parameters behaviors list, not the slots of
         * their operations or the values their inputs hold. */
        if (!tx || !index || parameter_id == 0u) {
            return false;
        }
        registry = nmo_document_internal_type_registry(tx->document);
        repo = nmo_document_internal_repository(tx->document);
        object = registry && repo
            ? nmo_object_repository_find_by_id(repo, parameter_id)
            : NULL;
        if (!object ||
            (!script_edit_find_operation_slot_owner(
                 registry, repo, index, object, &resolved) &&
             !script_edit_find_input_source_owner(
                 registry, repo, index, parameter_id, &resolved))) {
            return false;
        }
    }
    if (out_owner) {
        *out_owner = resolved;
    }
    return true;
}

static bool script_edit_behavior_has_ancestor(
    nmo_document_t *document,
    nmo_object_id_t start_parent,
    nmo_object_id_t target)
{
    nmo_object_id_t current = start_parent;
    for (int depth = 0; current != 0u && depth < 64; ++depth) {
        if (current == target) {
            return true;
        }
        nmo_object_id_t next = 0u;
        if (!script_edit_find_direct_parent_behavior(document, current, &next)) {
            break;
        }
        current = next;
    }
    return false;
}

static bool script_edit_resolve_common_parent_graph(
    nmo_document_t *document,
    nmo_object_id_t left_owner_id,
    nmo_object_id_t right_owner_id,
    nmo_object_id_t *out_parent_behavior_id)
{
    nmo_object_id_t left_parent_id = 0u;
    nmo_object_id_t right_parent_id = 0u;
    nmo_object_id_t resolved = 0u;

    if (out_parent_behavior_id) {
        *out_parent_behavior_id = 0u;
    }
    if (!document || left_owner_id == 0u || right_owner_id == 0u) {
        return false;
    }

    if (left_owner_id == right_owner_id) {
        resolved = left_owner_id;
    } else if (script_edit_behavior_is_direct_graph_member(
                   document, right_owner_id, left_owner_id)) {
        resolved = right_owner_id;
    } else if (script_edit_behavior_is_direct_graph_member(
                   document, left_owner_id, right_owner_id)) {
        resolved = left_owner_id;
    } else {
        /* a root (a script) has no parent */
        if (!script_edit_find_direct_parent_behavior(
                document, left_owner_id, &left_parent_id)) {
            left_parent_id = 0u;
        }
        if (!script_edit_find_direct_parent_behavior(
                document, right_owner_id, &right_parent_id)) {
            right_parent_id = 0u;
        }

        if (left_parent_id != 0u && left_parent_id == right_parent_id) {
            resolved = left_parent_id;
        } else if (script_edit_behavior_has_ancestor(
                       document, left_parent_id, right_owner_id)) {
            /* A block may read a parameter of any graph holding it (an
             * "ancestor local"), as Virtools does: one owner holds the other
             * further down */
            resolved = right_owner_id;
        } else if (script_edit_behavior_has_ancestor(
                       document, right_parent_id, left_owner_id)) {
            resolved = left_owner_id;
        } else if (left_parent_id != 0u &&
                   script_edit_behavior_has_ancestor(
                       document, right_parent_id, left_parent_id)) {
            /* ... or an output of a block in any graph holding it (Virtools
             * does not check where a source is; original files read such) */
            resolved = left_parent_id;
        } else if (right_parent_id != 0u &&
                   script_edit_behavior_has_ancestor(
                       document, left_parent_id, right_parent_id)) {
            resolved = right_parent_id;
        } else {
            return false;
        }
    }

    if (out_parent_behavior_id) {
        *out_parent_behavior_id = resolved;
    }
    return true;
}

bool script_edit_graph_can_read(
    nmo_script_edit_tx_t *tx,
    const nmo_behavior_index_t *index,
    nmo_object_id_t graph_id,
    nmo_object_id_t parameter_id)
{
    nmo_port_owner_t owner = {0};
    if (!script_edit_resolve_parameter_owner(tx, index, parameter_id, &owner)) {
        return false;
    }
    if (script_edit_resolve_common_parent_graph(
            tx->document, owner.owner_id, graph_id, NULL)) {
        return true;
    }
    nmo_object_repository_t *repo = nmo_document_internal_repository(tx->document);
    nmo_object_t *object = repo != NULL
        ? nmo_object_repository_find_by_id(repo, parameter_id)
        : NULL;
    return object != NULL &&
           nmo_object_get_class_id(object) == NMO_CID_PARAMETERLOCAL;
}

static bool script_edit_is_parameter_reference_class(nmo_class_id_t class_id)
{
    return class_id == NMO_CID_PARAMETER ||
           class_id == NMO_CID_PARAMETERIN ||
           class_id == NMO_CID_PARAMETEROUT ||
           class_id == NMO_CID_PARAMETERLOCAL ||
           class_id == NMO_CID_PARAMETEROPERATION;
}

bool script_edit_is_parameter_reference_object(
    const nmo_type_registry_t *registry,
    nmo_object_t *object)
{
    if (!registry || !object) {
        return false;
    }
    if (nmo_guid_is_null(nmo_object_get_type_guid(object)) &&
        script_edit_is_parameter_reference_class(
            nmo_object_get_class_id(object))) {
        return true;
    }
    return script_edit_get_object_state(
               registry,
               object,
               NMO_CID_PARAMETERIN,
               CKPGUID_PARAMETERIN) != NULL ||
           script_edit_get_object_state(
               registry,
               object,
               NMO_CID_PARAMETER,
               CKPGUID_PARAMETER) != NULL ||
           script_edit_get_object_state(
               registry,
               object,
               NMO_CID_PARAMETEROPERATION,
               CKPGUID_PARAMETEROPERATION) != NULL;
}

bool script_edit_parameterout_has_destination(
    const nmo_parameterout_state_t *state,
    nmo_object_id_t destination_id)
{
    if (!state || destination_id == 0u) {
        return false;
    }
    for (uint32_t i = 0; i < state->destination_count; ++i) {
        if (nmo_parameterout_destination_id(state, i) == destination_id) {
            return true;
        }
    }
    return false;
}

static nmo_status_t script_edit_parameterout_remove_destination(
    nmo_script_edit_tx_t *tx,
    nmo_parameterout_state_t *state,
    nmo_object_id_t destination_id)
{
    nmo_ref_t *new_ids = NULL;
    uint32_t kept = 0u;

    if (!tx || !state || destination_id == 0u) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (state->destination_count == 0u || !state->destination_ids) {
        return NMO_OK;
    }

    for (uint32_t i = 0; i < state->destination_count; ++i) {
        if (nmo_parameterout_destination_id(state, i) != destination_id) {
            kept++;
        }
    }
    if (kept == state->destination_count) {
        return NMO_OK;
    }
    if (kept > 0u) {
        uint32_t out_index = 0u;
        new_ids = (nmo_ref_t *)nmo_arena_alloc(
            nmo_document_internal_arena(tx->document),
            (size_t)kept * sizeof(*new_ids),
            _Alignof(nmo_ref_t));
        if (!new_ids) {
            return NMO_ERR_NOMEM;
        }
        for (uint32_t i = 0; i < state->destination_count; ++i) {
            if (nmo_parameterout_destination_id(state, i) != destination_id) {
                new_ids[out_index++] = state->destination_ids[i];
            }
        }
    }

    state->destination_ids = new_ids;
    state->destination_count = kept;
    return NMO_OK;
}

nmo_status_t script_edit_add_parameter_destination(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t source_parameter_id,
    nmo_object_id_t destination_id)
{
    nmo_parameterout_state_t *state = NULL;
    nmo_status_t rc = NMO_OK;

    if (!tx || !tx->edit || source_parameter_id == 0u || destination_id == 0u) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    state = script_edit_find_parameterout_state_in_repo(
        nmo_document_internal_type_registry(tx->document),
        nmo_document_internal_repository(tx->document),
        source_parameter_id,
        NULL);
    if (!state || script_edit_parameterout_has_destination(state, destination_id)) {
        return NMO_OK;
    }

    rc = script_edit_snapshot_parameterout_destinations(tx, state);
    if (rc != NMO_OK) {
        return rc;
    }
    rc = script_edit_parameterout_append_destination(tx, state, destination_id);
    if (rc != NMO_OK) {
        return rc;
    }
    nmo_script_edit_mark(tx, NMO_DOCUMENT_EDIT_REFERENCES);
    return NMO_OK;
}

nmo_status_t script_edit_remove_parameter_destination(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t source_parameter_id,
    nmo_object_id_t destination_id)
{
    nmo_parameterout_state_t *state = NULL;
    nmo_status_t rc = NMO_OK;

    if (!tx || !tx->edit || source_parameter_id == 0u || destination_id == 0u) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    state = script_edit_find_parameterout_state_in_repo(
        nmo_document_internal_type_registry(tx->document),
        nmo_document_internal_repository(tx->document),
        source_parameter_id,
        NULL);
    if (!state || !script_edit_parameterout_has_destination(state, destination_id)) {
        return NMO_OK;
    }

    rc = script_edit_snapshot_parameterout_destinations(tx, state);
    if (rc != NMO_OK) {
        return rc;
    }
    rc = script_edit_parameterout_remove_destination(tx, state, destination_id);
    if (rc != NMO_OK) {
        return rc;
    }
    nmo_script_edit_mark(tx, NMO_DOCUMENT_EDIT_REFERENCES);
    return NMO_OK;
}

nmo_guid_t script_edit_parameter_type_guid_from_object(
    const nmo_type_registry_t *registry,
    nmo_object_t *object)
{
    if (!registry || !object) {
        return NMO_GUID_NULL;
    }
    const nmo_parameterin_state_t *input_state =
        (const nmo_parameterin_state_t *)script_edit_get_object_state(
            registry,
            object,
            NMO_CID_PARAMETERIN,
            CKPGUID_PARAMETERIN);
    if (input_state) {
        return input_state->type_guid;
    }

    const nmo_parameter_state_t *state =
        (const nmo_parameter_state_t *)script_edit_get_object_state(
            registry,
            object,
            NMO_CID_PARAMETER,
            CKPGUID_PARAMETER);
    return state ? state->type_guid : NMO_GUID_NULL;
}

static nmo_status_t script_edit_disconnect_parameter_internal(
    nmo_script_edit_tx_t *tx,
    nmo_parameterin_state_t *target_state,
    nmo_object_id_t target_parameter_id)
{
    nmo_status_t rc = NMO_OK;

    if (!tx || !tx->edit || !target_state || target_parameter_id == 0u) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    const nmo_object_id_t source_id =
        nmo_parameterin_source_id(target_state);
    if (source_id == 0u) {
        return NMO_OK;
    }

    rc = nmo_document_edit_snapshot_bytes(tx->edit, target_state,
                                          sizeof(*target_state));
    if (rc != NMO_OK) {
        return rc;
    }
    nmo_parameterin_set_source_id(target_state, NMO_OBJECT_ID_NONE);
    target_state->is_shared = 0u;
    nmo_script_edit_mark(tx, NMO_DOCUMENT_EDIT_OBJECT_STATE |
                               NMO_DOCUMENT_EDIT_REFERENCES);
    return NMO_OK;
}

bool script_edit_parameter_has_live_connections(
    const nmo_script_edit_tx_t *tx,
    nmo_object_id_t parameter_id)
{
    nmo_object_repository_t *repo = NULL;
    const nmo_type_registry_t *registry = NULL;
    size_t object_count = 0;

    if (!tx || !tx->document || parameter_id == 0u) {
        return false;
    }

    repo = nmo_document_internal_repository(tx->document);
    registry = nmo_document_internal_type_registry(tx->document);
    if (!repo || !registry) {
        return false;
    }

    object_count = nmo_object_repository_get_count(repo);
    for (size_t i = 0; i < object_count; ++i) {
        nmo_object_t *object = nmo_object_repository_get_by_index(repo, i);
        void *connection_state = NULL;
        if (!object ||
            script_edit_is_pending_destroy(tx, nmo_object_get_id(object))) {
            continue;
        }

        switch (script_edit_get_parameter_connection_state(
            registry, object, &connection_state)) {
        case NMO_CID_PARAMETERIN: {
            const nmo_parameterin_state_t *state =
                (const nmo_parameterin_state_t *)connection_state;
            const nmo_object_id_t source_id =
                nmo_parameterin_source_id(state);
            if (nmo_object_get_id(object) == parameter_id && source_id != 0u) {
                return true;
            }
            if (source_id == parameter_id) {
                return true;
            }
            break;
        }
        case NMO_CID_PARAMETEROUT: {
            const nmo_parameterout_state_t *state =
                (const nmo_parameterout_state_t *)connection_state;
            if (nmo_object_get_id(object) == parameter_id &&
                nmo_parameterout_valid_destination_count(state) > 0u) {
                return true;
            }
            for (uint32_t j = 0; j < state->destination_count; ++j) {
                if (nmo_parameterout_destination_id(state, j) == parameter_id) {
                    return true;
                }
            }
            break;
        }
        case NMO_CID_PARAMETEROPERATION: {
            const nmo_parameteroperation_state_t *state =
                (const nmo_parameteroperation_state_t *)connection_state;
            if ((state->has_in1 &&
                 nmo_parameteroperation_in1_id(state) == parameter_id) ||
                (state->has_in2 &&
                 nmo_parameteroperation_in2_id(state) == parameter_id) ||
                (state->has_out &&
                 nmo_parameteroperation_out_id(state) == parameter_id)) {
                return true;
            }
            break;
        }
        default:
            break;
        }
    }

    return false;
}

nmo_status_t script_edit_drop_unused_value_local(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t holder_id,
    nmo_object_id_t local_id)
{
    nmo_behavior_state_t *holder = script_edit_find_behavior_state_in_repo(
        nmo_document_internal_type_registry(tx->document),
        nmo_document_internal_repository(tx->document), holder_id, NULL);
    size_t index = 0;
    if (holder == NULL || local_id == 0u ||
        !nmo_behavior_ref_array_find(&holder->local_parameters, local_id, &index) ||
        script_edit_parameter_has_live_connections(tx, local_id)) {
        return NMO_OK;
    }
    NMO_RETURN_IF_ERROR(nmo_document_edit_snapshot_behavior_state(tx->edit, holder));
    NMO_RETURN_IF_ERROR(nmo_array_remove(&holder->local_parameters, index, NULL));
    script_edit_update_behavior_save_flags(holder);
    (void)nmo_behavior_edit_mark_interface(tx->edit, holder_id);
    return script_edit_append_deferred_destroy(tx, local_id);
}

nmo_object_id_t script_edit_input_value_holder(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t input_owner_id)
{
    const nmo_type_registry_t *registry =
        nmo_document_internal_type_registry(tx->document);
    nmo_object_repository_t *repo =
        nmo_document_internal_repository(tx->document);
    nmo_object_id_t holder_id = 0u;
    if (script_edit_find_behavior_state_in_repo(
            registry, repo, input_owner_id, NULL) != NULL) {
        if (!script_edit_find_direct_parent_behavior(
                tx->document, input_owner_id, &holder_id)) {
            holder_id = input_owner_id;
        }
        return holder_id;
    }
    return nmo_parameteroperation_owner_id(
        script_edit_find_operation_state_in_repo(
            registry, repo, input_owner_id, NULL));
}

nmo_status_t script_edit_detach_parameter_references(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t parameter_id)
{
    nmo_object_repository_t *repo = NULL;
    const nmo_type_registry_t *registry = NULL;
    nmo_object_t *object = NULL;
    size_t object_count = 0;

    if (!tx || !tx->edit || !tx->document || parameter_id == 0u) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    repo = nmo_document_internal_repository(tx->document);
    registry = nmo_document_internal_type_registry(tx->document);
    object = repo ? nmo_object_repository_find_by_id(repo, parameter_id) : NULL;
    if (!object || !registry) {
        return NMO_ERR_NOT_FOUND;
    }

    nmo_parameterin_state_t *target_state = (nmo_parameterin_state_t *)
        script_edit_get_object_state(
            registry,
            object,
            NMO_CID_PARAMETERIN,
            CKPGUID_PARAMETERIN);
    if (target_state) {
        nmo_status_t rc = script_edit_disconnect_parameter_internal(
            tx, target_state, parameter_id);
        if (rc != NMO_OK) {
            return rc;
        }
    }

    object_count = nmo_object_repository_get_count(repo);
    for (size_t i = 0; i < object_count; ++i) {
        nmo_object_t *other = nmo_object_repository_get_by_index(repo, i);
        void *connection_state = NULL;
        nmo_status_t rc = NMO_OK;

        if (!other || nmo_object_get_id(other) == parameter_id ||
            script_edit_is_pending_destroy(tx, nmo_object_get_id(other))) {
            continue;
        }

        switch (script_edit_get_parameter_connection_state(
            registry, other, &connection_state)) {
        case NMO_CID_PARAMETERIN: {
            nmo_parameterin_state_t *state =
                (nmo_parameterin_state_t *)connection_state;
            if (nmo_parameterin_source_id(state) == parameter_id) {
                rc = nmo_document_edit_snapshot_bytes(
                    tx->edit, state, sizeof(*state));
                if (rc != NMO_OK) {
                    return rc;
                }
                nmo_parameterin_set_source_id(state, NMO_OBJECT_ID_NONE);
                state->is_shared = 0u;
            }
            break;
        }
        case NMO_CID_PARAMETEROUT: {
            nmo_parameterout_state_t *state =
                (nmo_parameterout_state_t *)connection_state;
            if (script_edit_parameterout_has_destination(state, parameter_id)) {
                rc = script_edit_snapshot_parameterout_destinations(tx, state);
                if (rc != NMO_OK) {
                    return rc;
                }
                rc = script_edit_parameterout_remove_destination(
                    tx, state, parameter_id);
                if (rc != NMO_OK) {
                    return rc;
                }
            }
            break;
        }
        case NMO_CID_PARAMETEROPERATION: {
            nmo_parameteroperation_state_t *state =
                (nmo_parameteroperation_state_t *)connection_state;
            if ((state->has_in1 &&
                 nmo_parameteroperation_in1_id(state) == parameter_id) ||
                (state->has_in2 &&
                 nmo_parameteroperation_in2_id(state) == parameter_id) ||
                (state->has_out &&
                 nmo_parameteroperation_out_id(state) == parameter_id)) {
                rc = nmo_document_edit_snapshot_bytes(
                    tx->edit, state, sizeof(*state));
                if (rc != NMO_OK) {
                    return rc;
                }
                if (state->has_in1 &&
                    nmo_parameteroperation_in1_id(state) == parameter_id) {
                    state->has_in1 = 0u;
                    nmo_parameteroperation_set_in1_id(state, 0u);
                }
                if (state->has_in2 &&
                    nmo_parameteroperation_in2_id(state) == parameter_id) {
                    state->has_in2 = 0u;
                    nmo_parameteroperation_set_in2_id(state, 0u);
                }
                if (state->has_out &&
                    nmo_parameteroperation_out_id(state) == parameter_id) {
                    state->has_out = 0u;
                    nmo_parameteroperation_set_out_id(state, 0u);
                }
            }
            break;
        }
        default:
            break;
        }
    }

    nmo_script_edit_mark(tx, NMO_DOCUMENT_EDIT_OBJECT_STATE |
                               NMO_DOCUMENT_EDIT_REFERENCES);
    return NMO_OK;
}

NMO_API nmo_status_t nmo_script_edit_ensure_input_parameter_source(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t parameter_in_id,
    nmo_object_id_t *out_source_parameter_id)
{
    nmo_object_repository_t *repo = NULL;
    const nmo_type_registry_t *registry = NULL;
    nmo_object_t *input_object = NULL;
    nmo_parameterin_state_t *input_state = NULL;
    nmo_object_id_t source_id = 0u;
    nmo_status_t rc = NMO_OK;

    if (out_source_parameter_id != NULL) {
        *out_source_parameter_id = 0u;
    }
    if (tx == NULL || tx->edit == NULL || parameter_in_id == 0u) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    repo = nmo_document_internal_repository(tx->document);
    registry = nmo_document_internal_type_registry(tx->document);
    input_object = repo ? nmo_object_repository_find_by_id(repo, parameter_in_id) : NULL;
    if (input_object == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    input_state = (nmo_parameterin_state_t *)script_edit_get_object_state(
        registry,
        input_object,
        NMO_CID_PARAMETERIN,
        CKPGUID_PARAMETERIN);
    if (input_state == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    const nmo_object_id_t existing_source_id =
        nmo_parameterin_source_id(input_state);
    if (existing_source_id != 0u) {
        if (out_source_parameter_id != NULL) {
            *out_source_parameter_id = existing_source_id;
        }
        return NMO_OK;
    }

    rc = nmo_document_edit_snapshot_bytes(tx->edit, input_state, sizeof(*input_state));
    if (rc != NMO_OK) {
        return rc;
    }
    /* As Virtools Dev does when a value is typed into an input: a local of the
     * graph holding the block (or the operation), named as the input. */
    const nmo_object_id_t input_owner_id = nmo_parameterin_owner_id(input_state);
    const nmo_object_id_t holder_id = script_edit_input_value_holder(tx, input_owner_id);
    const char *input_name = nmo_object_get_name(input_object);
    if (holder_id != 0u && input_name != NULL && input_name[0] != '\0') {
        rc = nmo_script_edit_add_parameter(tx, holder_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                           input_state->type_guid, input_name, &source_id);
    } else {
        rc = script_edit_create_parameter_object(
            tx, NMO_CID_PARAMETER, input_owner_id, input_name,
            input_state->type_guid, NULL, NULL, &source_id);
    }
    if (rc != NMO_OK) {
        return rc;
    }

    nmo_parameterin_set_source_id(input_state, source_id);
    input_state->is_shared = 0u;
    nmo_script_edit_mark(tx, NMO_DOCUMENT_EDIT_OBJECT_STATE |
                               NMO_DOCUMENT_EDIT_REFERENCES);

    if (out_source_parameter_id != NULL) {
        *out_source_parameter_id = source_id;
    }
    return NMO_OK;
}

/* A shared input has at most one successor. During validation, tag each visited
 * input with the walk that reached it. A previous walk has already verified
 * its entire suffix. A single proposed connection needs no scratch table. */
nmo_status_t script_edit_check_shared_source(
    const nmo_type_registry_t *registry, nmo_object_repository_t *repo,
    nmo_object_id_t target_id, nmo_object_id_t source_id, nmo_hash_table_t *visited)
{
    size_t remaining = nmo_object_repository_get_count(repo);
    while (source_id != 0) {
        if (source_id == target_id || remaining == 0) return NMO_ERR_VALIDATION_FAILED;
        --remaining;
        if (visited) {
            nmo_object_id_t start;
            if (nmo_hash_table_lookup(visited, &source_id, &start))
                return start == target_id ? NMO_ERR_VALIDATION_FAILED : NMO_OK;
            NMO_RETURN_IF_ERROR(nmo_hash_table_insert(visited, &source_id, &target_id));
        }
        const nmo_parameterin_state_t *input = script_edit_find_state_in_repo(
            registry, repo, source_id, NMO_CID_PARAMETERIN, CKPGUID_PARAMETERIN, NULL);
        if (!input) return NMO_ERR_VALIDATION_FAILED;
        source_id = nmo_parameterin_source_id(input);
        if (!input->is_shared) {
            if (source_id && script_edit_find_state_in_repo(
                    registry, repo, source_id, NMO_CID_PARAMETERIN, CKPGUID_PARAMETERIN, NULL))
                return NMO_ERR_VALIDATION_FAILED;
            break;
        }
    }
    return NMO_OK;
}

NMO_API nmo_status_t nmo_script_edit_connect_parameter(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t source_parameter_id,
    nmo_object_id_t target_parameter_id)
{
    const nmo_behavior_index_t *index = NULL;
    nmo_port_owner_t source_owner = {0};
    nmo_port_owner_t target_owner = {0};
    nmo_object_repository_t *repo = NULL;
    const nmo_type_registry_t *registry = NULL;
    nmo_object_t *source_object = NULL;
    nmo_object_t *target_object = NULL;
    nmo_parameterin_state_t *target_state = NULL;
    nmo_guid_t source_type = NMO_GUID_NULL;
    nmo_guid_t target_type = NMO_GUID_NULL;
    nmo_object_id_t common_parent_id = 0u;
    nmo_status_t rc = NMO_OK;

    if (!tx || !tx->edit || source_parameter_id == 0u || target_parameter_id == 0u) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    rc = script_edit_require_behavior_index(tx, &index);
    if (rc != NMO_OK) {
        return rc;
    }
    if (!script_edit_resolve_parameter_owner(tx, index, source_parameter_id,
                                             &source_owner) ||
        !script_edit_resolve_parameter_owner(tx, index, target_parameter_id,
                                             &target_owner)) {
        return NMO_ERR_NOT_FOUND;
    }
    repo = nmo_document_internal_repository(tx->document);
    registry = nmo_document_internal_type_registry(tx->document);
    source_object = repo ? nmo_object_repository_find_by_id(repo, source_parameter_id) : NULL;
    target_object = repo ? nmo_object_repository_find_by_id(repo, target_parameter_id) : NULL;
    /* An output writing into a local or another output: a destination of it */
    bool write = source_object != NULL && target_object != NULL &&
                 nmo_object_get_class_id(source_object) == NMO_CID_PARAMETEROUT &&
                 nmo_object_get_class_id(target_object) != NMO_CID_PARAMETERIN;
    /* a block reads a parameter of its graphs, of a block next to it, or a
     * local of any behavior (a "foreign local"), as Virtools allows; an
     * output writes into the same, or into a local of any behavior */
    if (!script_edit_resolve_common_parent_graph(tx->document,
                                                 source_owner.owner_id,
                                                 target_owner.owner_id,
                                                 &common_parent_id) &&
        (write ? nmo_object_get_class_id(target_object) != NMO_CID_PARAMETERLOCAL
               : (source_object == NULL ||
                  nmo_object_get_class_id(source_object) != NMO_CID_PARAMETERLOCAL))) {
        NMO_RETURN_ERROR(NMO_ERR_VALIDATION_FAILED, NMO_SEVERITY_ERROR,
                         write ? "the target is not a parameter the output's graph can write"
                               : "the source is not a parameter the input's graph can read");
    }
    if (write) {
        if (nmo_object_get_class_id(target_object) != NMO_CID_PARAMETERLOCAL &&
            nmo_object_get_class_id(target_object) != NMO_CID_PARAMETEROUT) {
            return NMO_ERR_INVALID_ARGUMENT;
        }
        rc = script_edit_add_parameter_destination(tx, source_parameter_id,
                                                   target_parameter_id);
        if (rc != NMO_OK) {
            return rc;
        }
        tx->report.rewired_parameters++;
        return NMO_OK;
    }

    if (!source_object || !target_object || !registry) {
        return NMO_ERR_NOT_FOUND;
    }
    if (!script_edit_is_parameter_reference_object(
            registry, source_object)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    target_state = (nmo_parameterin_state_t *)script_edit_get_object_state(
        registry,
        target_object,
        NMO_CID_PARAMETERIN,
        CKPGUID_PARAMETERIN);
    if (!target_state) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    source_type = script_edit_parameter_type_guid_from_object(
        registry, source_object);
    target_type = script_edit_parameter_type_guid_from_object(
        registry, target_object);
    /* an untyped source is a graph's "This", the script's owner: any object input reads it */
    if (!nmo_guid_is_null(source_type) &&
        !nmo_type_guids_compatible(registry, source_type, target_type)) {
        const char *source_name = nmo_type_registry_guid_to_name(registry, source_type);
        const char *target_name = nmo_type_registry_guid_to_name(registry, target_type);
        NMO_RETURN_ERROR(NMO_ERR_VALIDATION_FAILED, NMO_SEVERITY_ERROR,
                         "parameter_type_mismatch: the source is %s, the input %s",
                         source_name != NULL ? source_name : "?",
                         target_name != NULL ? target_name : "?");
    }

    const bool shared = script_edit_get_object_state(
        registry, source_object, NMO_CID_PARAMETERIN, CKPGUID_PARAMETERIN) != NULL;
    if (shared) {
        NMO_RETURN_IF_ERROR(script_edit_check_shared_source(
            registry, repo, target_parameter_id, source_parameter_id, NULL));
    }
    const nmo_object_id_t existing_source_id =
        nmo_parameterin_source_id(target_state);
    if (existing_source_id != 0u &&
        existing_source_id != source_parameter_id) {
        rc = script_edit_disconnect_parameter_internal(tx, target_state,
                                                       target_parameter_id);
        if (rc != NMO_OK) {
            return rc;
        }
    }

    rc = nmo_document_edit_snapshot_bytes(tx->edit, target_state, sizeof(*target_state));
    if (rc != NMO_OK) {
        return rc;
    }
    nmo_parameterin_set_source_id(target_state, source_parameter_id);
    target_state->is_shared = shared;

    (void)common_parent_id;
    nmo_script_edit_mark(tx, NMO_DOCUMENT_EDIT_OBJECT_STATE |
                               NMO_DOCUMENT_EDIT_REFERENCES);
    tx->report.rewired_parameters++;
    /* The local that held the input's own value goes, as in Virtools Dev,
     * unless something else uses it. */
    if (existing_source_id != 0u && existing_source_id != source_parameter_id) {
        rc = script_edit_drop_unused_value_local(
            tx,
            script_edit_input_value_holder(tx, nmo_parameterin_owner_id(target_state)),
            existing_source_id);
        if (rc != NMO_OK) {
            return rc;
        }
    }
    return NMO_OK;
}

NMO_API nmo_status_t nmo_script_edit_disconnect_parameter(
    nmo_script_edit_tx_t *tx,
    nmo_object_id_t target_parameter_id)
{
    const nmo_behavior_index_t *index = NULL;
    nmo_parameterin_state_t *target_state = NULL;
    nmo_status_t rc = NMO_OK;

    if (!tx || !tx->edit || target_parameter_id == 0u) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    rc = script_edit_require_behavior_index(tx, &index);
    if (rc != NMO_OK) {
        return rc;
    }
    if (!script_edit_resolve_parameter_owner(tx, index, target_parameter_id,
                                             NULL)) {
        return NMO_ERR_NOT_FOUND;
    }

    target_state = script_edit_find_parameterin_state_in_repo(
        nmo_document_internal_type_registry(tx->document),
        nmo_document_internal_repository(tx->document),
        target_parameter_id,
        NULL);
    if (!target_state) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    const nmo_object_id_t old_source_id = nmo_parameterin_source_id(target_state);
    rc = script_edit_disconnect_parameter_internal(tx, target_state,
                                                   target_parameter_id);
    if (rc == NMO_OK) {
        tx->report.rewired_parameters++;
        /* the local that held the input's value goes too, unless something else uses it */
        if (old_source_id != 0u) {
            rc = script_edit_drop_unused_value_local(
                tx,
                script_edit_input_value_holder(tx, nmo_parameterin_owner_id(target_state)),
                old_source_id);
        }
    }
    return rc;
}
