/**
 * @file workspace_edit_common.c
 * @brief Helpers shared by the workspace edit families.
 */

#include "runtime_internal.h"
#include "workspace_edit_journal_internal.h"
#include "object/nmo_class_ids.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/builtin/nmo_dataarray_schemas.h"
#include "object/nmo_manager_guids.h"
#include "format/nmo_chunk_api.h"
#include "format/nmo_data.h"

#include "workspace_edit_internal.h"
#include "core/nmo_allocator.h"
#include "core/nmo_utils.h"

#include <stdio.h>
#include <string.h>

nmo_status_t workspace_edit_push_action(
    nmo_workspace_edit_t *edit,
    nmo_workspace_edit_action_phase_t phase,
    nmo_workspace_edit_action_fn fn,
    void *payload)
{
    if (edit == NULL || edit->finished) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    return nmo_workspace_edit_journal_push(&edit->journal, phase, fn, payload);
}

nmo_status_t workspace_edit_push_rollback(
    nmo_workspace_edit_t *edit,
    nmo_workspace_edit_action_fn fn,
    void *payload)
{
    return workspace_edit_push_action(
        edit,
        NMO_WORKSPACE_EDIT_ACTION_ROLLBACK,
        fn,
        payload);
}

nmo_status_t workspace_edit_push_commit(
    nmo_workspace_edit_t *edit,
    nmo_workspace_edit_action_fn fn,
    void *payload)
{
    return workspace_edit_push_action(
        edit,
        NMO_WORKSPACE_EDIT_ACTION_COMMIT,
        fn,
        payload);
}

workspace_edit_checkpoint_t workspace_edit_checkpoint(
    const nmo_workspace_edit_t *edit)
{
    return (workspace_edit_checkpoint_t){
        .journal = nmo_workspace_edit_journal_checkpoint(
            edit != NULL ? &edit->journal : NULL),
        .flags = edit != NULL ? edit->flags : 0u,
    };
}

nmo_status_t workspace_edit_checkpoint_mark_arena(
    nmo_workspace_edit_t *edit,
    workspace_edit_checkpoint_t *checkpoint)
{
    if (edit == NULL || checkpoint == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    return nmo_workspace_edit_journal_mark_arena(
        &edit->journal, &checkpoint->journal);
}

nmo_status_t workspace_edit_checkpoint_release_arena(
    nmo_workspace_edit_t *edit,
    const workspace_edit_checkpoint_t *checkpoint)
{
    if (edit == NULL || checkpoint == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    return nmo_workspace_edit_journal_release_arena(
        &edit->journal, &checkpoint->journal);
}

void workspace_edit_abort_to(
    nmo_workspace_edit_t *edit,
    workspace_edit_checkpoint_t checkpoint)
{
    if (edit == NULL) {
        return;
    }
    nmo_workspace_edit_journal_abort(
        &edit->journal, edit, checkpoint.journal);
    edit->flags = checkpoint.flags;
}

nmo_status_t workspace_edit_abort_status(
    nmo_workspace_edit_t *edit,
    workspace_edit_checkpoint_t checkpoint,
    nmo_status_t status)
{
    workspace_edit_abort_to(edit, checkpoint);
    return status;
}

nmo_status_t workspace_edit_abort_arena_status(
    nmo_workspace_edit_t *edit,
    workspace_edit_checkpoint_t checkpoint,
    nmo_status_t status)
{
    workspace_edit_abort_to(edit, checkpoint);
    if (!checkpoint.journal.arena_mark_active) {
        return status;
    }
    nmo_status_t rewind_status =
        nmo_workspace_edit_journal_rewind_arena(
            &edit->journal, &checkpoint.journal);
    return rewind_status == NMO_OK ? status : rewind_status;
}

nmo_status_t workspace_edit_push_rollback_or_abort(
    nmo_workspace_edit_t *edit,
    workspace_edit_checkpoint_t checkpoint,
    nmo_workspace_edit_action_fn fn,
    void *payload)
{
    nmo_status_t status = workspace_edit_push_rollback(edit, fn, payload);
    if (status != NMO_OK) {
        return workspace_edit_abort_status(edit, checkpoint, status);
    }
    return NMO_OK;
}

nmo_status_t workspace_edit_push_bytes_snapshot(
    nmo_workspace_edit_t *edit,
    void *target,
    size_t size)
{
    if (edit == NULL || edit->finished || target == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    return nmo_workspace_edit_journal_snapshot_bytes(
        &edit->journal, edit, target, size);
}

typedef struct array_storage_keep {
    nmo_allocator_t allocator;
    void *old_data; /* freed when the edit commits */
    void *new_data; /* freed when it rolls back */
    bool rolled_back;
} array_storage_keep_t;

static nmo_status_t rollback_array_storage(nmo_workspace_edit_t *edit, void *payload)
{
    (void)edit;
    array_storage_keep_t *keep = (array_storage_keep_t *)payload;
    if (keep == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (keep->new_data != NULL) {
        nmo_free(&keep->allocator, keep->new_data);
        keep->new_data = NULL;
    }
    keep->rolled_back = true;
    return NMO_OK;
}

static nmo_status_t cleanup_array_storage(nmo_workspace_edit_t *edit, void *payload)
{
    (void)edit;
    array_storage_keep_t *keep = (array_storage_keep_t *)payload;
    if (keep == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (!keep->rolled_back && keep->old_data != NULL) {
        nmo_free(&keep->allocator, keep->old_data);
    }
    keep->old_data = NULL;
    return NMO_OK;
}

nmo_status_t workspace_edit_array_reserve(
    nmo_workspace_edit_t *edit,
    nmo_array_t *array,
    size_t additional)
{
    if (edit == NULL || edit->finished || array == NULL || array->element_size == 0u) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    size_t required = 0u;
    if (!nmo_safe_add_size(array->count, additional, &required)) {
        return NMO_ERR_NOMEM;
    }
    if (required <= array->capacity) {
        return NMO_OK;
    }
    if (array->lifecycle != NULL) {
        /* elements with hooks move by them: the array grows as it does */
        return nmo_array_ensure_space(array, additional);
    }
    size_t capacity = array->capacity == 0u ? 4u : array->capacity;
    while (capacity < required) {
        capacity = capacity > SIZE_MAX / 2u ? required : capacity * 2u;
    }
    size_t bytes = 0u;
    if (!nmo_safe_mul_size(capacity, array->element_size, &bytes)) {
        return NMO_ERR_NOMEM;
    }

    NMO_RETURN_IF_ERROR(workspace_edit_push_bytes_snapshot(edit, array, sizeof(*array)));
    array_storage_keep_t *keep = (array_storage_keep_t *)nmo_workspace_edit_alloc(
        edit, sizeof(*keep), _Alignof(array_storage_keep_t));
    if (keep == NULL) {
        return NMO_ERR_NOMEM;
    }
    void *data = nmo_alloc(&array->allocator, bytes, nmo_elem_alignment(array->element_size));
    if (data == NULL) {
        return NMO_ERR_NOMEM;
    }
    *keep = (array_storage_keep_t){.allocator = array->allocator, .new_data = data};
    nmo_status_t status = nmo_workspace_edit_journal_push_rollback_cleanup(
        &edit->journal, edit, rollback_array_storage, cleanup_array_storage, keep);
    if (status != NMO_OK) {
        nmo_free(&array->allocator, data);
        return status;
    }
    keep->old_data = array->data; /* only now: a failed push cleans up what it holds */
    if (array->data != NULL && array->count > 0u) {
        memcpy(data, array->data, array->count * array->element_size);
    }
    array->data = data;
    array->capacity = capacity;
    return NMO_OK;
}

typedef struct array_replace_keep {
    nmo_array_t replaced;    /* disposed when the edit commits */
    nmo_array_t replacement; /* disposed when it rolls back */
    bool rolled_back;
} array_replace_keep_t;

static nmo_status_t rollback_array_replace(nmo_workspace_edit_t *edit, void *payload)
{
    (void)edit;
    array_replace_keep_t *keep = (array_replace_keep_t *)payload;
    if (keep == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_array_dispose(&keep->replacement);
    keep->rolled_back = true;
    return NMO_OK;
}

static nmo_status_t cleanup_array_replace(nmo_workspace_edit_t *edit, void *payload)
{
    (void)edit;
    array_replace_keep_t *keep = (array_replace_keep_t *)payload;
    if (keep == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (!keep->rolled_back) {
        nmo_array_dispose(&keep->replaced);
    }
    memset(&keep->replaced, 0, sizeof(keep->replaced));
    return NMO_OK;
}

nmo_status_t workspace_edit_replace_array(
    nmo_workspace_edit_t *edit,
    nmo_array_t *array,
    nmo_array_t *replacement)
{
    if (edit == NULL || edit->finished || array == NULL || replacement == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    NMO_RETURN_IF_ERROR(workspace_edit_push_bytes_snapshot(edit, array, sizeof(*array)));
    array_replace_keep_t *keep = (array_replace_keep_t *)nmo_workspace_edit_alloc(
        edit, sizeof(*keep), _Alignof(array_replace_keep_t));
    if (keep == NULL) {
        return NMO_ERR_NOMEM;
    }
    memset(keep, 0, sizeof(*keep)); /* empty until pushed: a failed push disposes nothing */
    NMO_RETURN_IF_ERROR(nmo_workspace_edit_journal_push_rollback_cleanup(
        &edit->journal, edit, rollback_array_replace, cleanup_array_replace, keep));
    keep->replaced = *array;
    *array = *replacement;
    keep->replacement = *array;
    memset(replacement, 0, sizeof(*replacement));
    return NMO_OK;
}

nmo_status_t workspace_edit_push_bytes_snapshot_or_abort(
    nmo_workspace_edit_t *edit,
    workspace_edit_checkpoint_t checkpoint,
    void *target,
    size_t size)
{
    nmo_status_t status = workspace_edit_push_bytes_snapshot(edit, target, size);
    if (status != NMO_OK) {
        return workspace_edit_abort_status(edit, checkpoint, status);
    }
    return NMO_OK;
}

nmo_status_t workspace_edit_rollback_remove_array_id(nmo_workspace_edit_t *edit, void *payload)
{
    (void)edit;
    array_id_action_t *action = (array_id_action_t *)payload;
    if (action == NULL || action->array == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    size_t index = 0;
    int found = 0;
    if (action->array->element_size == sizeof(nmo_behavior_ref_t)) {
        found = nmo_behavior_ref_array_find(
            action->array, action->id, &index);
    } else if (action->array->element_size == sizeof(nmo_ref_t)) {
        found = nmo_beobject_script_array_find(
            action->array, action->id, &index);
    } else {
        found = nmo_array_find(action->array, &action->id, &index);
    }
    if (found != 0) {
        return nmo_array_remove(action->array, index, NULL);
    }
    return NMO_OK;
}

nmo_status_t workspace_edit_rollback_insert_array_id(nmo_workspace_edit_t *edit, void *payload)
{
    (void)edit;
    array_id_action_t *action = (array_id_action_t *)payload;
    if (action == NULL || action->array == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (action->array->element_size == sizeof(nmo_behavior_ref_t)) {
        nmo_behavior_ref_t value = nmo_behavior_ref_from_id(action->id);
        if (action->index <= action->array->count) {
            return nmo_array_insert(action->array, action->index, &value);
        }
        return nmo_array_append(action->array, &value);
    }
    if (action->array->element_size == sizeof(nmo_ref_t)) {
        nmo_ref_t value = nmo_ref_from_id(action->id);
        if (action->index <= action->array->count) {
            return nmo_array_insert(action->array, action->index, &value);
        }
        return nmo_array_append(action->array, &value);
    }
    if (action->index <= action->array->count) {
        return nmo_array_insert(action->array, action->index, &action->id);
    }
    return nmo_array_append(action->array, &action->id);
}
nmo_status_t workspace_edit_action_remove_object(nmo_workspace_edit_t *edit, void *payload)
{
    object_id_action_t *action = (object_id_action_t *)payload;
    if (edit == NULL || action == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_object_repository_t *repo = nmo_workspace_internal_repository(edit->workspace);
    if (repo == NULL) {
        return NMO_ERR_INVALID_STATE;
    }
    if (nmo_object_repository_find_by_id(repo, action->id) == NULL) {
        return NMO_OK;
    }

    nmo_object_t *object = NULL;
    nmo_status_t status =
        nmo_object_repository_take(repo, action->id, &object);
    if (status != NMO_OK) {
        return status;
    }
    nmo_runtime_destroy_object_state(
        nmo_workspace_internal_session(edit->workspace), object);
    nmo_object_destroy(object);
    return NMO_OK;
}

nmo_status_t workspace_edit_make_object_id_action(
    nmo_workspace_edit_t *edit,
    nmo_object_id_t id,
    object_id_action_t **out_action)
{
    if (out_action == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    *out_action = NULL;
    if (edit == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    object_id_action_t *action =
        (object_id_action_t *)nmo_workspace_edit_alloc(
            edit, sizeof(*action), _Alignof(object_id_action_t));
    if (action == NULL) {
        return NMO_ERR_NOMEM;
    }
    action->id = id;
    *out_action = action;
    return NMO_OK;
}

nmo_status_t workspace_edit_make_array_id_action(
    nmo_workspace_edit_t *edit,
    nmo_array_t *array,
    nmo_object_id_t id,
    size_t index,
    array_id_action_t **out_action)
{
    if (out_action == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    *out_action = NULL;
    if (edit == NULL || array == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    array_id_action_t *action =
        (array_id_action_t *)nmo_workspace_edit_alloc(
            edit, sizeof(*action), _Alignof(array_id_action_t));
    if (action == NULL) {
        return NMO_ERR_NOMEM;
    }
    action->array = array;
    action->id = id;
    action->index = index;
    *out_action = action;
    return NMO_OK;
}

const nmo_type_registry_t *workspace_edit_type_registry(
    const nmo_workspace_edit_t *edit)
{
    return edit != NULL
        ? nmo_workspace_internal_type_registry(edit->workspace)
        : NULL;
}

bool workspace_edit_session_object_derives(
    const nmo_type_registry_t *registry,
    const nmo_object_t *object,
    nmo_class_id_t base_class_id)
{
    if (object == NULL) {
        return false;
    }
    if (nmo_guid_is_null(nmo_object_get_type_guid(object)) &&
        nmo_object_get_class_id(object) == base_class_id) {
        return true;
    }
    return nmo_type_query_object_is_derived_from_class(
        registry, object, base_class_id);
}

void *workspace_edit_object_state(
    const nmo_type_registry_t *registry,
    nmo_object_t *object,
    nmo_class_id_t class_id,
    nmo_guid_t type_guid)
{
    if (object == NULL) {
        return NULL;
    }
    if (nmo_guid_is_null(nmo_object_get_type_guid(object)) &&
        nmo_object_get_class_id(object) == class_id) {
        return nmo_object_get_state(object);
    }
    return nmo_type_query_object_get_ancestor_state_by_guid(
        registry, object, type_guid);
}

nmo_status_t workspace_edit_seek_message_manager_identifier(
    nmo_chunk_t *chunk,
    size_t *out_section_end)
{
    if (chunk == NULL || out_section_end == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    NMO_RETURN_IF_ERROR(nmo_chunk_start_read(chunk));
    size_t section_dwords = 0u;
    NMO_RETURN_IF_ERROR(nmo_chunk_seek_identifier_with_size(
        chunk, 0x53u, &section_dwords));
    *out_section_end = nmo_chunk_get_position(chunk) + section_dwords;
    return NMO_OK;
}

uint8_t workspace_edit_float_color_channel(float value)
{
    if (value <= 0.0f) {
        return 0u;
    }
    if (value >= 1.0f) {
        return 255u;
    }
    return (uint8_t)(value * 255.0f + 0.5f);
}

uint32_t workspace_edit_pack_argb(float r, float g, float b, float a)
{
    uint32_t alpha = workspace_edit_float_color_channel(a);
    uint32_t red = workspace_edit_float_color_channel(r);
    uint32_t green = workspace_edit_float_color_channel(g);
    uint32_t blue = workspace_edit_float_color_channel(b);
    return (alpha << 24) | (red << 16) | (green << 8) | blue;
}

bool workspace_edit_class_is_entity_target(nmo_class_id_t class_id)
{
    switch (class_id) {
    case NMO_CID_3DENTITY:
    case NMO_CID_3DOBJECT:
    case NMO_CID_CAMERA:
    case NMO_CID_TARGETCAMERA:
    case NMO_CID_LIGHT:
    case NMO_CID_TARGETLIGHT:
    case NMO_CID_CHARACTER:
    case NMO_CID_SPRITE3D:
    case NMO_CID_CURVE:
    case NMO_CID_CURVEPOINT:
    case NMO_CID_BODYPART:
        return true;
    default:
        return false;
    }
}

bool workspace_edit_object_is_entity_target(
    const nmo_type_registry_t *registry,
    const nmo_object_t *object)
{
    if (object == NULL) {
        return false;
    }
    if (nmo_guid_is_null(nmo_object_get_type_guid(object))) {
        return workspace_edit_class_is_entity_target(
            nmo_object_get_class_id(object));
    }
    return workspace_edit_session_object_derives(registry, object, NMO_CID_3DENTITY);
}

/* The message names of `manager`, allocated in `arena`. */
static nmo_status_t workspace_edit_read_message_names_in(
    nmo_arena_t *arena,
    const nmo_manager_data_t *manager,
    const char ***out_names,
    uint32_t *out_count)
{
    *out_names = NULL;
    *out_count = 0u;
    if (manager->chunk == NULL) {
        return NMO_OK;
    }

    nmo_chunk_t *chunk = nmo_chunk_clone(manager->chunk, arena);
    if (chunk == NULL) {
        return NMO_ERR_NOMEM;
    }
    size_t section_end = 0u;
    NMO_RETURN_IF_ERROR(workspace_edit_seek_message_manager_identifier(
        chunk, &section_end));

    int32_t count = 0;
    NMO_RETURN_IF_ERROR(nmo_chunk_read_int(chunk, &count));
    if (nmo_chunk_get_position(chunk) > section_end) {
        return NMO_ERR_TRUNCATED_CHUNK;
    }
    if (count < 0) {
        return NMO_ERR_VALIDATION_FAILED;
    }
    if (count == 0) {
        return NMO_OK;
    }
    if ((size_t)count > section_end - nmo_chunk_get_position(chunk)) {
        return NMO_ERR_TRUNCATED_CHUNK;
    }
    if ((size_t)count > SIZE_MAX / sizeof(const char *)) {
        return NMO_ERR_VALIDATION_FAILED;
    }

    const char **names = (const char **)nmo_arena_alloc(
        arena, (size_t)count * sizeof(*names), _Alignof(const char *));
    if (names == NULL) {
        return NMO_ERR_NOMEM;
    }
    memset(names, 0, (size_t)count * sizeof(*names));
    for (int32_t i = 0; i < count; ++i) {
        char *entry_name = NULL;
        size_t entry_length = 0;
        NMO_RETURN_IF_ERROR(nmo_chunk_read_string_checked(
            chunk, &entry_name, &entry_length));
        if (nmo_chunk_get_position(chunk) > section_end) {
            return NMO_ERR_TRUNCATED_CHUNK;
        }
        (void)entry_length;
        names[i] = nmo_arena_strdup(arena, entry_name ? entry_name : "");
        if (names[i] == NULL) {
            return NMO_ERR_NOMEM;
        }
    }

    *out_names = names;
    *out_count = (uint32_t)count;
    return NMO_OK;
}

nmo_status_t workspace_edit_read_message_manager_names(
    nmo_session_t *session,
    const nmo_manager_data_t *manager,
    const char ***out_names,
    uint32_t *out_count)
{
    if (session == NULL || manager == NULL || out_names == NULL ||
        out_count == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    return workspace_edit_read_message_names_in(
        nmo_session_get_arena(session), manager, out_names, out_count);
}

nmo_status_t nmo_document_message_names(
    const nmo_document_t *document,
    nmo_arena_t *arena,
    const char ***out_names,
    uint32_t *out_count)
{
    if (document == NULL || arena == NULL || out_names == NULL || out_count == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    *out_names = NULL;
    *out_count = 0u;
    const nmo_session_t *session = nmo_document_internal_session_const(document);
    const nmo_file_state_t *file_state =
        session != NULL ? nmo_session_get_file_state(session) : NULL;
    if (file_state == NULL || file_state->manager_data == NULL) {
        return NMO_ERR_NOT_FOUND;
    }

    for (uint32_t i = 0; i < file_state->manager_data_count; ++i) {
        const nmo_manager_data_t *manager = &file_state->manager_data[i];
        if (nmo_guid_equals(manager->guid, NMO_MANAGER_GUID_MESSAGE)) {
            return workspace_edit_read_message_names_in(arena, manager, out_names, out_count);
        }
    }
    return NMO_ERR_NOT_FOUND;
}

nmo_status_t nmo_workspace_internal_message_name(
    nmo_workspace_t *workspace,
    uint32_t index,
    char *buffer,
    size_t buffer_size)
{
    if (workspace == NULL || buffer == NULL || buffer_size == 0u) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    buffer[0] = '\0';
    /* A scratch arena keeps repeated lookups from growing the session's. */
    nmo_arena_t *arena = nmo_arena_create(NULL, 4096u);
    if (arena == NULL) {
        return NMO_ERR_NOMEM;
    }
    const char **names = NULL;
    uint32_t count = 0u;
    nmo_status_t status = nmo_document_message_names(nmo_workspace_get_document(workspace), arena, &names, &count);
    if (status == NMO_OK) {
        if (index < count && names[index] != NULL) {
            snprintf(buffer, buffer_size, "%s", names[index]);
        } else {
            status = NMO_ERR_NOT_FOUND;
        }
    }
    nmo_arena_destroy(arena);
    return status;
}
