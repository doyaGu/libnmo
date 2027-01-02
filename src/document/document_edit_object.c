/**
 * @file document_edit_object.c
 * @brief Object edits: create, fields, rename, script binding.
 */

#include "object/nmo_object_edit.h"
#include "object/nmo_scene_edit.h"
#include "document_internal.h"
#include "document_edit_journal_internal.h"
#include "object/nmo_class_ids.h"
#include "type/nmo_object_guids.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/builtin/nmo_beobject_schemas.h"
#include "object/builtin/nmo_dataarray_schemas.h"
#include "object/builtin/nmo_group_schemas.h"
#include "type/nmo_reflection.h"

#include "document_edit_internal.h"
#include "../object/object_rename_internal.h"

#include <string.h>

static nmo_status_t rollback_rename_object(nmo_document_edit_t *edit, void *payload)
{
    nmo_repository_undo_name(nmo_document_internal_repository(edit->document), payload);
    return NMO_OK;
}

static nmo_status_t cleanup_rename_object(nmo_document_edit_t *edit, void *payload)
{
    nmo_repository_dispose_name(nmo_document_internal_repository(edit->document), payload);
    return NMO_OK;
}

/* RCKGrid::RCKGrid sets the attribute named "Grid" on a new grid, with no
   parameter, when an attribute type of that name is registered (the grid
   manager registers it; Ballance has none, and its grids get no attribute).
   The attribute manager of the document is where the name is looked up. */
static nmo_status_t document_edit_give_grid_its_attribute(
    nmo_document_edit_t *edit,
    nmo_object_id_t object_id)
{
    nmo_object_repository_t *repo = nmo_document_internal_repository(edit->document);
    const nmo_type_registry_t *registry =
        nmo_document_internal_type_registry(edit->document);
    nmo_object_t *object =
        repo != NULL ? nmo_object_repository_find_by_id(repo, object_id) : NULL;
    if (registry == NULL || object == NULL ||
        !document_edit_session_object_derives(registry, object, NMO_CID_GRID)) {
        return NMO_OK;
    }
    uint32_t grid_type = 0;
    const nmo_manager_entry_create_options_t lookup_only = {0};
    nmo_status_t status = nmo_object_edit_ensure_attribute_manager_entry(
        edit, "Grid", &lookup_only, &grid_type);
    if (status == NMO_ERR_NOMEM) {
        return status;
    }
    if (status != NMO_OK) {
        return NMO_OK;  /* no "Grid" attribute type: GetAttributeTypeByName gives -1 */
    }
    nmo_beobject_state_t *state =
        (nmo_beobject_state_t *)nmo_type_query_object_get_ancestor_state_by_guid(
            registry, object, CKPGUID_BEOBJECT);
    if (state == NULL) {
        return NMO_ERR_INVALID_STATE;
    }
    return nmo_beobject_attribute_array_append(&state->attributes, 0, grid_type, NULL);
}

nmo_status_t nmo_object_edit_create(
    nmo_document_edit_t *edit,
    const nmo_object_create_desc_t *desc,
    nmo_object_id_t *out_object_id)
{
    if (out_object_id != NULL) {
        *out_object_id = 0;
    }
    if (edit == NULL || edit->finished || desc == NULL || out_object_id == NULL ||
        desc->class_id == 0) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_object_id_t object_id = 0;
    nmo_status_t create_result =
        nmo_document_internal_create_object(
            edit->document,
            desc->class_id,
            desc->name,
            desc->type_guid,
            &object_id, NULL);
    if (create_result != NMO_OK) {
        return create_result;
    }

    nmo_status_t track_result =
        nmo_document_edit_track_created_object(edit, object_id);
    if (track_result != NMO_OK) {
        (void)nmo_document_internal_destroy_objects(
            edit->document,
            &object_id,
            1,
            NMO_RUNTIME_REQUEST_DEFAULT, NULL);
        return track_result;
    }

    nmo_status_t attribute_result = document_edit_give_grid_its_attribute(edit, object_id);
    if (attribute_result != NMO_OK) {
        (void)nmo_document_internal_destroy_objects(
            edit->document,
            &object_id,
            1,
            NMO_RUNTIME_REQUEST_DEFAULT, NULL);
        return attribute_result;
    }

    *out_object_id = object_id;
    return NMO_OK;
}

nmo_status_t nmo_object_edit_copy(
    nmo_document_edit_t *edit,
    const nmo_object_id_t *ids,
    size_t count,
    uint32_t flags,
    nmo_object_id_t *out_ids)
{
    if (edit == NULL || edit->finished || ids == NULL || count == 0u || out_ids == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_runtime_request_t request;
    memset(&request, 0, sizeof(request));
    request.kind = NMO_RUNTIME_OP_COPY;
    request.flags = flags;
    request.payload.copy.ids = ids;
    request.payload.copy.count = count;
    request.payload.copy.out_ids = out_ids;
    nmo_status_t status =
        nmo_document_internal_execute_runtime_request(edit->document, &request, NULL);
    if (status != NMO_OK) {
        return status;
    }
    for (size_t i = 0; i < count; ++i) {
        if (out_ids[i] == 0u) {
            continue;
        }
        status = nmo_document_edit_track_created_object(edit, out_ids[i]);
        if (status != NMO_OK) {
            /* The copies tracked so far go with the rollback; remove the rest. */
            for (size_t j = i; j < count; ++j) {
                if (out_ids[j] != 0u) {
                    (void)nmo_document_internal_destroy_objects(
                        edit->document, &out_ids[j], 1, NMO_RUNTIME_REQUEST_DEFAULT, NULL);
                }
            }
            return status;
        }
    }
    nmo_document_edit_mark(edit, NMO_DOCUMENT_EDIT_REFERENCES | NMO_DOCUMENT_EDIT_NAMES);
    return NMO_OK;
}

static bool document_edit_ids_contain(const nmo_object_id_t *ids, size_t count, nmo_object_id_t id)
{
    for (size_t i = 0u; i < count; ++i) {
        if (ids[i] == id) {
            return true;
        }
    }
    return false;
}

static bool document_edit_is_queued_for_destroy(const nmo_document_edit_t *edit, nmo_object_id_t id)
{
    for (const nmo_runtime_request_t *req = edit->journal.delete_head;
         req != NULL; req = req->payload.destroy.next) {
        if (document_edit_ids_contain(req->payload.destroy.ids,
                                      req->payload.destroy.count, id)) {
            return true;
        }
    }
    return false;
}

nmo_status_t nmo_object_edit_destroy(
    nmo_document_edit_t *edit,
    const nmo_object_id_t *ids,
    size_t count,
    uint32_t flags,
    size_t *out_count)
{
    if (out_count != NULL) {
        *out_count = 0u;
    }
    if (edit == NULL || edit->finished || ids == NULL || count == 0u) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_arena_t *arena = nmo_arena_create(NULL, 0);
    if (arena == NULL) {
        return NMO_ERR_NOMEM;
    }
    nmo_object_id_t *expanded = NULL;
    size_t expanded_count = 0u;
    nmo_status_t status = nmo_document_internal_preview_destroy(
        edit->document, ids, count, flags, arena, &expanded, &expanded_count);
    if (status == NMO_OK) {
        /* Reject destroying a replacement target of an earlier redirect. */
        for (const nmo_document_edit_redirect_t *r = edit->journal.redirect_head;
             status == NMO_OK && r != NULL; r = r->next) {
            for (size_t i = 0u; i < r->count; ++i) {
                if (document_edit_ids_contain(expanded, expanded_count, r->to[i])) {
                    status = NMO_ERR_INVALID_ARGUMENT;
                    break;
                }
            }
        }
    }
    nmo_arena_destroy(arena);
    if (status != NMO_OK) {
        return status;
    }
    status = nmo_document_edit_defer_destroy_objects(edit, ids, count, flags);
    if (status == NMO_OK && out_count != NULL) {
        *out_count = expanded_count;
    }
    return status;
}

nmo_status_t nmo_object_edit_preview_destroy(
    nmo_document_t *document,
    const nmo_object_id_t *ids,
    size_t count,
    uint32_t flags,
    nmo_arena_t *arena,
    nmo_object_id_t **out_ids,
    size_t *out_count)
{
    if (arena == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    return nmo_document_internal_preview_destroy(
        document, ids, count, flags, arena, out_ids, out_count);
}

nmo_status_t nmo_object_edit_redirect(
    nmo_document_edit_t *edit,
    const nmo_object_id_t *from_ids,
    const nmo_object_id_t *to_ids,
    size_t count)
{
    if (edit == NULL || edit->finished || from_ids == NULL || to_ids == NULL || count == 0u ||
        count > SIZE_MAX / (2u * sizeof(*from_ids))) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_object_repository_t *repo = nmo_document_internal_repository(edit->document);
    const nmo_type_registry_t *registry = document_edit_type_registry(edit);
    if (repo == NULL || registry == NULL) {
        return NMO_ERR_INVALID_STATE;
    }
    for (size_t i = 0; i < count; ++i) {
        const nmo_object_t *from = nmo_object_repository_find_by_id(repo, from_ids[i]);
        const nmo_object_t *to = nmo_object_repository_find_by_id(repo, to_ids[i]);
        if (from == NULL || to == NULL) {
            return NMO_ERR_NOT_FOUND;
        }
        if (!document_edit_session_object_derives(registry, to, from->class_id)) {
            return NMO_ERR_INVALID_ARGUMENT;
        }
        if (document_edit_is_queued_for_destroy(edit, from_ids[i]) ||
            document_edit_is_queued_for_destroy(edit, to_ids[i])) {
            return NMO_ERR_INVALID_ARGUMENT;
        }
        for (size_t j = 0; j < count; ++j) {
            if ((j != i && from_ids[j] == from_ids[i]) || to_ids[j] == from_ids[i]) {
                return NMO_ERR_INVALID_ARGUMENT;
            }
        }
    }
    /* Earlier redirects of this edit must not chain into or out of these. */
    for (const nmo_document_edit_redirect_t *r = edit->journal.redirect_head; r != NULL; r = r->next) {
        for (size_t i = 0; i < r->count; ++i) {
            for (size_t j = 0; j < count; ++j) {
                if (r->from[i] == from_ids[j] || r->from[i] == to_ids[j] || r->to[i] == from_ids[j]) {
                    return NMO_ERR_INVALID_ARGUMENT;
                }
            }
        }
    }
    nmo_document_edit_redirect_t *redirect = nmo_document_edit_alloc(
        edit, sizeof(*redirect), _Alignof(nmo_document_edit_redirect_t));
    nmo_object_id_t *ids = nmo_document_edit_alloc(
        edit, 2u * count * sizeof(*ids), _Alignof(nmo_object_id_t));
    if (redirect == NULL || ids == NULL) {
        return NMO_ERR_NOMEM;
    }
    memcpy(ids, from_ids, count * sizeof(*ids));
    memcpy(ids + count, to_ids, count * sizeof(*ids));
    *redirect = (nmo_document_edit_redirect_t){.from = ids, .to = ids + count, .count = count};
    nmo_status_t status = nmo_document_edit_defer_destroy_objects(
        edit, ids, count, NMO_RUNTIME_REQUEST_DEFAULT);
    if (status != NMO_OK) {
        return status;
    }
    if (edit->journal.redirect_tail != NULL) {
        edit->journal.redirect_tail->next = redirect;
    } else {
        edit->journal.redirect_head = redirect;
    }
    edit->journal.redirect_tail = redirect;
    nmo_document_edit_mark(edit, NMO_DOCUMENT_EDIT_OBJECT_STATE | NMO_DOCUMENT_EDIT_REFERENCES);
    return NMO_OK;
}

nmo_status_t nmo_object_edit_bind_script(
    nmo_document_edit_t *edit,
    nmo_object_id_t object_id,
    nmo_object_id_t behavior_id)
{
    if (edit == NULL || edit->finished || object_id == 0u || behavior_id == 0u) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    document_edit_checkpoint_t checkpoint = document_edit_checkpoint(edit);
    nmo_object_repository_t *repo = nmo_document_internal_repository(edit->document);
    const nmo_type_registry_t *registry =
        nmo_document_internal_type_registry(edit->document);
    if (repo == NULL || registry == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    nmo_object_t *owner_object = nmo_object_repository_find_by_id(repo, object_id);
    nmo_object_t *behavior_object =
        nmo_object_repository_find_by_id(repo, behavior_id);
    if (owner_object == NULL || behavior_object == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    if (!document_edit_session_object_derives(registry, owner_object, NMO_CID_BEOBJECT) ||
        !document_edit_session_object_derives(registry, behavior_object, NMO_CID_BEHAVIOR)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_beobject_state_t *owner_state =
        (nmo_beobject_state_t *)nmo_type_query_object_get_ancestor_state_by_guid(
            registry, owner_object, CKPGUID_BEOBJECT);
    nmo_behavior_state_t *behavior_state =
        (nmo_behavior_state_t *)nmo_type_query_object_get_ancestor_state_by_guid(
            registry, behavior_object, CKPGUID_BEHAVIOR);
    if (owner_state == NULL || behavior_state == NULL) {
        return NMO_ERR_INVALID_STATE;
    }
    nmo_status_t arena_mark_result =
        document_edit_checkpoint_mark_arena(edit, &checkpoint);
    if (arena_mark_result != NMO_OK) {
        return arena_mark_result;
    }

    nmo_status_t status =
        nmo_document_edit_snapshot_behavior_state(edit, behavior_state);
    if (status != NMO_OK) {
        return document_edit_abort_arena_status(edit, checkpoint, status);
    }

    size_t existing_index = 0u;
    const bool added = nmo_beobject_script_array_find(
                           &owner_state->scripts, behavior_id, &existing_index) == 0;
    if (added) {
        status = document_edit_array_reserve(edit, &owner_state->scripts, 1u);
        if (status != NMO_OK) {
            return document_edit_abort_arena_status(edit, checkpoint, status);
        }
        status = nmo_beobject_script_array_append(
            &owner_state->scripts, behavior_id);
        if (status != NMO_OK) {
            return document_edit_abort_arena_status(edit, checkpoint, status);
        }

        array_id_action_t *rollback = NULL;
        status = document_edit_make_array_id_action(
            edit,
            &owner_state->scripts,
            behavior_id,
            owner_state->scripts.count - 1u,
            &rollback);
        if (status != NMO_OK) {
            return document_edit_abort_arena_status(edit, checkpoint, status);
        }
        status = document_edit_push_rollback_or_abort(
            edit, checkpoint, document_edit_rollback_remove_array_id, rollback);
        if (status != NMO_OK) {
            return document_edit_abort_arena_status(edit, checkpoint, status);
        }
    }

    behavior_state->flags |= CKBEHAVIOR_SCRIPT;
    behavior_state->flags &= ~(uint32_t)CKBEHAVIOR_BUILDINGBLOCK;
    const nmo_type_descriptor_t *owner_type =
        nmo_type_query_find_for_object(registry, owner_object);
    behavior_state->compatible_class_id = owner_type != NULL
        ? (int32_t)owner_type->class_id
        : (int32_t)nmo_object_get_class_id(owner_object);
    nmo_behavior_set_owner_id(behavior_state, object_id);
    if (added) {
        /* CKBeObject::AddScript: the script joins its owner's scenes */
        status = nmo_scene_edit_add_to_scenes_of(edit, behavior_id, object_id);
        if (status != NMO_OK) {
            return document_edit_abort_arena_status(edit, checkpoint, status);
        }
    }

    nmo_document_edit_mark(
        edit,
        NMO_DOCUMENT_EDIT_OBJECT_STATE |
            NMO_DOCUMENT_EDIT_REFERENCES |
            NMO_DOCUMENT_EDIT_BEHAVIOR_GRAPH);
    return document_edit_checkpoint_release_arena(edit, &checkpoint);
}

nmo_status_t nmo_object_edit_add_group_member(
    nmo_document_edit_t *edit,
    nmo_object_id_t group_id,
    nmo_object_id_t member_id)
{
    if (edit == NULL || edit->finished || group_id == 0u || member_id == 0u ||
        group_id == member_id) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    document_edit_checkpoint_t checkpoint = document_edit_checkpoint(edit);
    nmo_object_repository_t *repo = nmo_document_internal_repository(edit->document);
    const nmo_type_registry_t *registry = document_edit_type_registry(edit);
    if (repo == NULL || registry == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    nmo_object_t *group_object = nmo_object_repository_find_by_id(repo, group_id);
    nmo_object_t *member_object = nmo_object_repository_find_by_id(repo, member_id);
    if (group_object == NULL || member_object == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    /* CKGroup::AddObject takes CKBeObjects only. */
    if (!document_edit_session_object_derives(registry, group_object, NMO_CID_GROUP) ||
        !document_edit_session_object_derives(registry, member_object, NMO_CID_BEOBJECT)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_group_state_t *group = (nmo_group_state_t *)document_edit_object_state(
        registry, group_object, NMO_CID_GROUP, CKPGUID_GROUP);
    if (group == NULL) {
        return NMO_ERR_INVALID_STATE;
    }
    if (nmo_beobject_script_array_find(&group->object_ids, member_id, NULL) != 0) {
        return NMO_OK;
    }

    nmo_status_t status = document_edit_checkpoint_mark_arena(edit, &checkpoint);
    if (status != NMO_OK) {
        return status;
    }
    /* Only the flag: the array itself is undone by removing the id, since an
       append can move its data. */
    status = nmo_document_edit_snapshot_bytes(
        edit, &group->has_group_data, sizeof(group->has_group_data));
    if (status != NMO_OK) {
        return document_edit_abort_arena_status(edit, checkpoint, status);
    }
    status = document_edit_array_reserve(edit, &group->object_ids, 1u);
    if (status != NMO_OK) {
        return document_edit_abort_arena_status(edit, checkpoint, status);
    }
    status = nmo_beobject_script_array_append(&group->object_ids, member_id);
    if (status != NMO_OK) {
        return document_edit_abort_arena_status(edit, checkpoint, status);
    }
    array_id_action_t *rollback = NULL;
    status = document_edit_make_array_id_action(
        edit,
        &group->object_ids,
        member_id,
        group->object_ids.count - 1u,
        &rollback);
    if (status != NMO_OK) {
        (void)nmo_array_remove(&group->object_ids, group->object_ids.count - 1u, NULL);
        return document_edit_abort_arena_status(edit, checkpoint, status);
    }
    status = document_edit_push_rollback_or_abort(
        edit, checkpoint, document_edit_rollback_remove_array_id, rollback);
    if (status != NMO_OK) {
        return document_edit_abort_arena_status(edit, checkpoint, status);
    }
    group->has_group_data = 1u;

    nmo_document_edit_mark(
        edit,
        NMO_DOCUMENT_EDIT_OBJECT_STATE | NMO_DOCUMENT_EDIT_REFERENCES);
    return document_edit_checkpoint_release_arena(edit, &checkpoint);
}

nmo_status_t nmo_object_edit_remove_group_member(
    nmo_document_edit_t *edit,
    nmo_object_id_t group_id,
    nmo_object_id_t member_id)
{
    if (edit == NULL || edit->finished || group_id == 0u || member_id == 0u) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    document_edit_checkpoint_t checkpoint = document_edit_checkpoint(edit);
    nmo_object_repository_t *repo = nmo_document_internal_repository(edit->document);
    const nmo_type_registry_t *registry = document_edit_type_registry(edit);
    if (repo == NULL || registry == NULL) {
        return NMO_ERR_INVALID_STATE;
    }
    nmo_object_t *group_object = nmo_object_repository_find_by_id(repo, group_id);
    if (group_object == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    if (!document_edit_session_object_derives(registry, group_object, NMO_CID_GROUP)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_group_state_t *group = (nmo_group_state_t *)document_edit_object_state(
        registry, group_object, NMO_CID_GROUP, CKPGUID_GROUP);
    if (group == NULL) {
        return NMO_ERR_INVALID_STATE;
    }
    size_t index = 0u;
    if (nmo_beobject_script_array_find(&group->object_ids, member_id, &index) == 0) {
        return NMO_ERR_NOT_FOUND;
    }

    nmo_status_t status = document_edit_checkpoint_mark_arena(edit, &checkpoint);
    if (status != NMO_OK) {
        return status;
    }
    array_id_action_t *rollback = NULL;
    status = document_edit_make_array_id_action(
        edit, &group->object_ids, member_id, index, &rollback);
    if (status != NMO_OK) {
        return document_edit_abort_arena_status(edit, checkpoint, status);
    }
    status = nmo_array_remove(&group->object_ids, index, NULL);
    if (status != NMO_OK) {
        return document_edit_abort_arena_status(edit, checkpoint, status);
    }
    status = document_edit_push_rollback_or_abort(
        edit, checkpoint, document_edit_rollback_insert_array_id, rollback);
    if (status != NMO_OK) {
        /* No rollback to undo it later: put the member back now. */
        (void)document_edit_rollback_insert_array_id(edit, rollback);
        return document_edit_abort_arena_status(edit, checkpoint, status);
    }

    nmo_document_edit_mark(
        edit,
        NMO_DOCUMENT_EDIT_OBJECT_STATE | NMO_DOCUMENT_EDIT_REFERENCES);
    return document_edit_checkpoint_release_arena(edit, &checkpoint);
}

/* The scripts of object `object_id` (a BeObject) */
static nmo_status_t document_edit_owner_scripts(nmo_document_edit_t *edit,
                                                 nmo_object_id_t object_id,
                                                 nmo_array_t **out_scripts)
{
    nmo_object_repository_t *repo = nmo_document_internal_repository(edit->document);
    const nmo_type_registry_t *registry = document_edit_type_registry(edit);
    if (repo == NULL || registry == NULL) {
        return NMO_ERR_INVALID_STATE;
    }
    nmo_object_t *owner = nmo_object_repository_find_by_id(repo, object_id);
    if (owner == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    if (!document_edit_session_object_derives(registry, owner, NMO_CID_BEOBJECT)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_beobject_state_t *state =
        (nmo_beobject_state_t *)nmo_type_query_object_get_ancestor_state_by_guid(
            registry, owner, CKPGUID_BEOBJECT);
    if (state == NULL) {
        return NMO_ERR_INVALID_STATE;
    }
    *out_scripts = &state->scripts;
    return NMO_OK;
}

nmo_status_t nmo_object_edit_unbind_script(
    nmo_document_edit_t *edit,
    nmo_object_id_t object_id,
    nmo_object_id_t behavior_id)
{
    if (edit == NULL || edit->finished || object_id == 0u || behavior_id == 0u) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    document_edit_checkpoint_t checkpoint = document_edit_checkpoint(edit);
    nmo_array_t *scripts = NULL;
    NMO_RETURN_IF_ERROR(document_edit_owner_scripts(edit, object_id, &scripts));
    size_t index = 0u;
    if (nmo_beobject_script_array_find(scripts, behavior_id, &index) == 0) {
        return NMO_ERR_NOT_FOUND;
    }
    nmo_status_t status = document_edit_checkpoint_mark_arena(edit, &checkpoint);
    if (status != NMO_OK) {
        return status;
    }
    array_id_action_t *rollback = NULL;
    status = document_edit_make_array_id_action(edit, scripts, behavior_id, index, &rollback);
    if (status != NMO_OK) {
        return document_edit_abort_arena_status(edit, checkpoint, status);
    }
    status = nmo_array_remove(scripts, index, NULL);
    if (status != NMO_OK) {
        return document_edit_abort_arena_status(edit, checkpoint, status);
    }
    status = document_edit_push_rollback_or_abort(
        edit, checkpoint, document_edit_rollback_insert_array_id, rollback);
    if (status != NMO_OK) {
        /* No rollback to undo it later: put the script back now. */
        (void)document_edit_rollback_insert_array_id(edit, rollback);
        return document_edit_abort_arena_status(edit, checkpoint, status);
    }
    nmo_document_edit_mark(
        edit,
        NMO_DOCUMENT_EDIT_OBJECT_STATE | NMO_DOCUMENT_EDIT_REFERENCES |
            NMO_DOCUMENT_EDIT_BEHAVIOR_GRAPH);
    return document_edit_checkpoint_release_arena(edit, &checkpoint);
}

nmo_status_t nmo_object_edit_move_script(
    nmo_document_edit_t *edit,
    nmo_object_id_t object_id,
    nmo_object_id_t behavior_id,
    nmo_object_id_t before_id)
{
    if (edit == NULL || edit->finished || object_id == 0u || behavior_id == 0u ||
        before_id == 0u) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_array_t *scripts = NULL;
    NMO_RETURN_IF_ERROR(document_edit_owner_scripts(edit, object_id, &scripts));
    size_t from = 0u, to = 0u;
    if (nmo_beobject_script_array_find(scripts, behavior_id, &from) == 0 ||
        nmo_beobject_script_array_find(scripts, before_id, &to) == 0) {
        return NMO_ERR_NOT_FOUND;
    }
    if (from == to || from + 1u == to) {
        return NMO_OK;
    }
    if (scripts->element_size != sizeof(nmo_ref_t)) {
        return NMO_ERR_INVALID_STATE;
    }
    /* the elements only: a reorder keeps the storage where it is */
    NMO_RETURN_IF_ERROR(nmo_document_edit_snapshot_bytes(
        edit, scripts->data, scripts->count * sizeof(nmo_ref_t)));
    nmo_ref_t *items = (nmo_ref_t *)scripts->data;
    nmo_ref_t moved = items[from];
    if (from < to) {
        memmove(&items[from], &items[from + 1u], (to - 1u - from) * sizeof(items[0]));
        items[to - 1u] = moved;
    } else {
        memmove(&items[to + 1u], &items[to], (from - to) * sizeof(items[0]));
        items[to] = moved;
    }
    nmo_document_edit_mark(edit, NMO_DOCUMENT_EDIT_OBJECT_STATE |
                                      NMO_DOCUMENT_EDIT_BEHAVIOR_GRAPH);
    return NMO_OK;
}

nmo_status_t nmo_object_edit_find_script_owner(
    nmo_document_edit_t *edit,
    nmo_object_id_t behavior_id,
    nmo_object_id_t *out_object_id)
{
    if (edit == NULL || edit->finished || behavior_id == 0u || out_object_id == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    *out_object_id = 0u;
    nmo_object_repository_t *repo = nmo_document_internal_repository(edit->document);
    const nmo_type_registry_t *registry = document_edit_type_registry(edit);
    if (repo == NULL || registry == NULL) {
        return NMO_ERR_INVALID_STATE;
    }
    size_t count = nmo_object_repository_get_count(repo);
    for (size_t i = 0u; i < count; ++i) {
        nmo_object_t *object = nmo_object_repository_get_by_index(repo, i);
        if (object == NULL ||
            !document_edit_session_object_derives(registry, object, NMO_CID_BEOBJECT)) {
            continue;
        }
        const nmo_beobject_state_t *state =
            (const nmo_beobject_state_t *)nmo_type_query_object_get_ancestor_state_by_guid(
                registry, object, CKPGUID_BEOBJECT);
        if (state != NULL && nmo_beobject_script_array_find(&state->scripts, behavior_id,
                                                            NULL) != 0) {
            *out_object_id = nmo_object_get_id(object);
            return NMO_OK;
        }
    }
    return NMO_ERR_NOT_FOUND;
}

nmo_status_t nmo_object_edit_set_fields(
    nmo_document_edit_t *edit,
    nmo_object_id_t object_id,
    const nmo_object_field_edit_t *fields,
    size_t field_count,
    nmo_object_field_edit_result_t *out_result)
{
    nmo_object_field_edit_result_t result = {0, 0};
    if (out_result != NULL) {
        *out_result = result;
    }
    if (edit == NULL || edit->finished || fields == NULL || field_count == 0) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    document_edit_checkpoint_t checkpoint = document_edit_checkpoint(edit);
    nmo_object_repository_t *repo = nmo_document_internal_repository(edit->document);
    const nmo_type_registry_t *registry = document_edit_type_registry(edit);
    if (repo == NULL || registry == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    nmo_object_t *object = nmo_object_repository_find_by_id(repo, object_id);
    if (object == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    void *state = nmo_object_get_state(object);
    if (state == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    const nmo_type_descriptor_t *type =
        nmo_type_query_find_for_object(registry, object);
    if (type == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    nmo_status_t arena_mark_result =
        document_edit_checkpoint_mark_arena(edit, &checkpoint);
    if (arena_mark_result != NMO_OK) {
        return arena_mark_result;
    }

    for (size_t i = 0; i < field_count; i++) {
        if (fields[i].field_name == NULL || fields[i].value_str == NULL) {
            result.failed++;
            if (out_result != NULL) {
                *out_result = result;
            }
            return document_edit_abort_arena_status(
                edit, checkpoint, NMO_ERR_INVALID_ARGUMENT);
        }

        const nmo_type_field_t *field =
            nmo_type_get_field_by_name(type, fields[i].field_name);
        if (field == NULL) {
            result.failed++;
            if (out_result != NULL) {
                *out_result = result;
            }
            return document_edit_abort_arena_status(
                edit, checkpoint, NMO_ERR_NOT_FOUND);
        }

        void *field_ptr = (uint8_t *)state + field->offset;
        nmo_status_t snapshot_result =
            document_edit_push_bytes_snapshot_or_abort(
                edit, checkpoint, field_ptr, field->size);
        if (snapshot_result != NMO_OK) {
            result.failed++;
            if (out_result != NULL) {
                *out_result = result;
            }
            return document_edit_abort_arena_status(
                edit, checkpoint, snapshot_result);
        }

        nmo_status_t set_result =
            nmo_type_set_field(
                state, type, registry, fields[i].field_name, fields[i].value_str);
        if (set_result != NMO_OK) {
            result.failed++;
            if (out_result != NULL) {
                *out_result = result;
            }
            return document_edit_abort_arena_status(
                edit, checkpoint, set_result);
        }

        result.applied++;
        nmo_document_edit_mark(edit, NMO_DOCUMENT_EDIT_OBJECT_STATE);
        if (nmo_field_is_reference(field)) {
            nmo_document_edit_mark(edit, NMO_DOCUMENT_EDIT_REFERENCES);
        }
        if (strcmp(field->name, "name") == 0) {
            nmo_document_edit_mark(edit, NMO_DOCUMENT_EDIT_NAMES);
        }
    }

    if (out_result != NULL) {
        *out_result = result;
    }
    return document_edit_checkpoint_release_arena(edit, &checkpoint);
}

nmo_status_t nmo_object_edit_rename(
    nmo_document_edit_t *edit,
    nmo_object_id_t object_id,
    const char *new_name)
{
    if (edit == NULL || edit->finished) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    document_edit_checkpoint_t checkpoint = document_edit_checkpoint(edit);
    nmo_object_repository_t *repo = nmo_document_internal_repository(edit->document);
    if (repo == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    nmo_object_t *object = nmo_object_repository_find_by_id(repo, object_id);
    if (object == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    nmo_status_t arena_mark_result =
        document_edit_checkpoint_mark_arena(edit, &checkpoint);
    if (arena_mark_result != NMO_OK) {
        return arena_mark_result;
    }

    nmo_name_change_t *change = nmo_document_edit_alloc(
        edit, sizeof(*change), _Alignof(nmo_name_change_t));
    if (!change) return document_edit_abort_arena_status(edit, checkpoint, NMO_ERR_NOMEM);
    *change = (nmo_name_change_t){0};
    nmo_status_t status = nmo_document_edit_journal_push_rollback_cleanup(
        &edit->journal, edit, rollback_rename_object, cleanup_rename_object, change);
    if (status == NMO_OK) {
        status = nmo_repository_change_name(repo, object, new_name, change);
    }
    if (status != NMO_OK) {
        return document_edit_abort_arena_status(edit, checkpoint, status);
    }

    if (change->object) edit->renamed_since_rebuild = true;
    nmo_document_edit_mark(edit, NMO_DOCUMENT_EDIT_NAMES);
    return document_edit_checkpoint_release_arena(edit, &checkpoint);
}
