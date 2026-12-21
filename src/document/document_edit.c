/**
 * @file document_edit.c
 * @brief Document edit transactions: begin, snapshots, journal actions.
 */

#include "document_internal.h"
#include "document_edit_journal_internal.h"
#include "nmo_runtime_kernel.h"
#include "document/nmo_object_state_copy.h"
#include "object/nmo_class_ids.h"
#include "type/nmo_object_guids.h"
#include "object/builtin/nmo_level_schemas.h"
#include "object/builtin/nmo_scene_schemas.h"
#include "../core/arena_internal.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "format/nmo_interface_chunk.h"

#include <stdlib.h>
#include <string.h>

#include "document_edit_internal.h"

typedef struct object_chunk_snapshot {
    nmo_object_id_t id;
    nmo_chunk_t *chunk;
} object_chunk_snapshot_t;

typedef struct behavior_state_snapshot {
    nmo_behavior_state_t *target;
    nmo_behavior_state_t state;
    nmo_arena_t *layout;
    bool owns_state;
} behavior_state_snapshot_t;

static void document_edit_free(nmo_document_edit_t *edit)
{
    if (edit == NULL) {
        return;
    }
    if (edit->document->active_edit == edit) {
        edit->document->active_edit = NULL;
    }
    nmo_document_edit_journal_dispose(&edit->journal);
    free(edit->label);
    free(edit);
}

static void document_edit_finish(nmo_document_edit_t *edit)
{
    if (edit == NULL) {
        return;
    }
    edit->finished = true;
    nmo_document_edit_journal_cleanup_all(&edit->journal, edit);
    document_edit_free(edit);
}

static nmo_status_t document_edit_finish_status(
    nmo_document_edit_t *edit,
    nmo_status_t status)
{
    document_edit_finish(edit);
    return status;
}

static nmo_status_t document_edit_finish_rollback_status(
    nmo_document_edit_t *edit,
    nmo_status_t status)
{
    /* Later renames refer to intermediate tables which may already be gone.
     * The first swap restores the incremental name table at its journal slot. */
    if (edit->saved_indexes) {
        nmo_object_index_clear(edit->document->object_index, NMO_INDEX_BUILD_NAME);
    }
    nmo_document_edit_journal_rollback_all(&edit->journal, edit);
    if (edit->built_ref_graph) {
        nmo_document_internal_invalidate_ref_graph(edit->document);
    }
    nmo_document_internal_invalidate_behavior_index(edit->document);
    return document_edit_finish_status(edit, status);
}

static void document_edit_zero_behavior_arrays(nmo_behavior_state_t *state)
{
    if (state == NULL) {
        return;
    }
    memset(&state->sub_behaviors, 0, sizeof(state->sub_behaviors));
    memset(&state->sub_behavior_links, 0, sizeof(state->sub_behavior_links));
    memset(&state->operations, 0, sizeof(state->operations));
    memset(&state->in_parameters, 0, sizeof(state->in_parameters));
    memset(&state->out_parameters, 0, sizeof(state->out_parameters));
    memset(&state->local_parameters, 0, sizeof(state->local_parameters));
    memset(&state->inputs, 0, sizeof(state->inputs));
    memset(&state->outputs, 0, sizeof(state->outputs));
}

static void document_edit_dispose_behavior_arrays(nmo_behavior_state_t *state)
{
    if (state == NULL) {
        return;
    }
    nmo_array_dispose(&state->sub_behaviors);
    nmo_array_dispose(&state->sub_behavior_links);
    nmo_array_dispose(&state->operations);
    nmo_array_dispose(&state->in_parameters);
    nmo_array_dispose(&state->out_parameters);
    nmo_array_dispose(&state->local_parameters);
    nmo_array_dispose(&state->inputs);
    nmo_array_dispose(&state->outputs);
}

static nmo_status_t document_edit_clone_behavior_ref_array(
    nmo_document_edit_t *edit,
    const nmo_array_t *source,
    nmo_array_t *destination)
{
    if (edit == NULL || source == NULL || destination == NULL ||
        source->element_size != sizeof(nmo_behavior_ref_t) ||
        source->count > source->capacity ||
        (source->count > 0u && source->data == NULL)) {
        return NMO_ERR_INVALID_STATE;
    }

    nmo_status_t status = nmo_array_init(
        destination,
        sizeof(nmo_behavior_ref_t),
        source->count,
        &source->allocator);
    if (status != NMO_OK) {
        return status;
    }
    nmo_array_set_lifecycle(destination, source->lifecycle);

    nmo_behavior_ref_t *destination_refs = NULL;
    status = nmo_array_extend(
        destination, source->count, (void **)&destination_refs);
    if (status != NMO_OK) {
        nmo_array_dispose(destination);
        return status;
    }

    const nmo_behavior_ref_t *source_refs =
        NMO_ARRAY_DATA(nmo_behavior_ref_t, source);
    nmo_arena_t *arena =
        nmo_document_internal_arena(edit->document);
    if (arena == NULL) {
        nmo_array_dispose(destination);
        return NMO_ERR_INVALID_STATE;
    }
    for (size_t i = 0u; i < source->count; ++i) {
        destination_refs[i].ref = source_refs[i].ref;
        if (source_refs[i].chunk != NULL) {
            destination_refs[i].chunk =
                nmo_chunk_clone(source_refs[i].chunk, arena);
            if (destination_refs[i].chunk == NULL) {
                nmo_array_dispose(destination);
                return NMO_ERR_NOMEM;
            }
        }
    }
    return NMO_OK;
}

static nmo_status_t document_edit_clone_behavior_state(
    nmo_document_edit_t *edit,
    const nmo_behavior_state_t *source,
    behavior_state_snapshot_t *snapshot)
{
    if (edit == NULL || source == NULL || snapshot == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_behavior_state_t *destination = &snapshot->state;
    *destination = *source;
    document_edit_zero_behavior_arrays(destination);

    const nmo_array_t *source_arrays[] = {
        &source->sub_behaviors,
        &source->sub_behavior_links,
        &source->operations,
        &source->in_parameters,
        &source->out_parameters,
        &source->local_parameters,
        &source->inputs,
        &source->outputs,
    };
    nmo_array_t *destination_arrays[] = {
        &destination->sub_behaviors,
        &destination->sub_behavior_links,
        &destination->operations,
        &destination->in_parameters,
        &destination->out_parameters,
        &destination->local_parameters,
        &destination->inputs,
        &destination->outputs,
    };

    for (size_t i = 0u;
         i < sizeof(source_arrays) / sizeof(source_arrays[0]);
         ++i) {
        nmo_status_t status = document_edit_clone_behavior_ref_array(
            edit, source_arrays[i], destination_arrays[i]);
        if (status != NMO_OK) {
            document_edit_dispose_behavior_arrays(destination);
            return status;
        }
    }

    /* Layout commands edit nested data in place. Keep the copy in transferable
     * blocks so commit frees it and rollback never needs another allocation. */
    destination->interface_data = NULL;
    if (source->interface_data != NULL) {
        snapshot->layout = nmo_arena_create(&edit->document->allocator, 4096);
        nmo_status_t status = snapshot->layout
            ? nmo_interface_data_copy(snapshot->layout, &destination->interface_data,
                                      source->interface_data)
            : NMO_ERR_NOMEM;
        if (status != NMO_OK) {
            nmo_arena_destroy(snapshot->layout);
            document_edit_dispose_behavior_arrays(destination);
            return status;
        }
    }
    return NMO_OK;
}

static nmo_status_t rollback_behavior_state(
    nmo_document_edit_t *edit,
    void *payload)
{
    behavior_state_snapshot_t *snapshot =
        (behavior_state_snapshot_t *)payload;
    if (snapshot == NULL || snapshot->target == NULL ||
        !snapshot->owns_state) {
        return NMO_ERR_INVALID_STATE;
    }

    if (snapshot->layout) {
        nmo_arena_adopt_blocks(edit->document->arena, snapshot->layout);
    }

    document_edit_dispose_behavior_arrays(snapshot->target);
    *snapshot->target = snapshot->state;
    memset(&snapshot->state, 0, sizeof(snapshot->state));
    snapshot->owns_state = false;
    return NMO_OK;
}

static nmo_status_t cleanup_behavior_state_snapshot(
    nmo_document_edit_t *edit,
    void *payload)
{
    (void)edit;
    behavior_state_snapshot_t *snapshot =
        (behavior_state_snapshot_t *)payload;
    if (snapshot == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (snapshot->owns_state) {
        document_edit_dispose_behavior_arrays(&snapshot->state);
        snapshot->owns_state = false;
    }
    nmo_arena_destroy(snapshot->layout);
    snapshot->layout = NULL;
    return NMO_OK;
}

static nmo_status_t rollback_object_chunk(nmo_document_edit_t *edit, void *payload)
{
    object_chunk_snapshot_t *snapshot = (object_chunk_snapshot_t *)payload;
    if (edit == NULL || snapshot == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_object_repository_t *repo = nmo_document_internal_repository(edit->document);
    if (repo == NULL) {
        return NMO_ERR_INVALID_STATE;
    }
    nmo_object_t *object = nmo_object_repository_find_by_id(repo, snapshot->id);
    if (object == NULL) {
        return NMO_OK;
    }
    return nmo_object_set_chunk(object, snapshot->chunk);
}

nmo_status_t nmo_document_edit_begin(
    nmo_document_t *document,
    const char *label,
    nmo_document_edit_t **out_edit)
{
    if (document == NULL || out_edit == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    *out_edit = NULL;
    if (document->active_edit || nmo_document_is_partial_load(document)) {
        return NMO_ERR_INVALID_STATE;
    }

    nmo_document_edit_t *edit = (nmo_document_edit_t *)calloc(1, sizeof(*edit));
    if (edit == NULL) {
        return NMO_ERR_NOMEM;
    }
    nmo_status_t journal_result =
        nmo_document_edit_journal_init(&edit->journal);
    if (journal_result != NMO_OK) {
        free(edit);
        return journal_result;
    }
    edit->document = document;

    if (label != NULL) {
        size_t len = strlen(label);
        edit->label = (char *)malloc(len + 1u);
        if (edit->label == NULL) {
            document_edit_free(edit);
            return NMO_ERR_NOMEM;
        }
        memcpy(edit->label, label, len + 1u);
    }

    document->active_edit = edit;
    *out_edit = edit;
    return NMO_OK;
}

static nmo_object_id_t document_edit_same_id(void *user, nmo_object_id_t id)
{
    (void)user;
    return id;
}

/* A scene's entry for `to` goes when it has one for `from`, which becomes
 * the entry for `to`. */
static nmo_status_t document_edit_redirect_scene(nmo_scene_state_t *scene, nmo_object_id_t from,
                                                 nmo_object_id_t to)
{
    nmo_scene_object_desc_t *descs = NMO_ARRAY_DATA(nmo_scene_object_desc_t, &scene->object_descs);
    size_t count = nmo_array_size(&scene->object_descs), replaced = SIZE_MAX, own = SIZE_MAX;
    for (size_t i = 0u; i < count; ++i) {
        const nmo_object_id_t id = nmo_ref_runtime_id(&descs[i].ref);
        if (id == from && replaced == SIZE_MAX) replaced = i;
        if (id == to && own == SIZE_MAX) own = i;
    }
    if (replaced == SIZE_MAX || own == SIZE_MAX) {
        return NMO_OK;
    }
    nmo_scene_object_desc_t gone;
    return nmo_array_remove(&scene->object_descs, own, &gone);
}

/* Every reference to from[i] points at to[i]. An object that holds one gets
 * a copy of its state with the references redirected, and a rollback brings
 * its old state back. In a scene, to[i] takes the place, flags and initial
 * value of from[i]. */
static nmo_status_t document_edit_apply_redirect(nmo_document_edit_t *edit,
                                                 const nmo_document_edit_redirect_t *r)
{
    nmo_object_repository_t *repo = nmo_document_internal_repository(edit->document);
    nmo_arena_t *document_arena = nmo_document_internal_arena(edit->document);
    const nmo_type_registry_t *registry = document_edit_type_registry(edit);
    if (repo == NULL || document_arena == NULL || registry == NULL) {
        return NMO_ERR_INVALID_STATE;
    }
    const size_t count = nmo_object_repository_get_count(repo);
    for (size_t i = 0u; i < count; ++i) {
        nmo_object_t *object = nmo_object_repository_get_by_index(repo, i);
        if (object == NULL || object->state == NULL || object->state_size == 0u) {
            continue;
        }
        const nmo_type_descriptor_t *type = nmo_type_query_find_for_object(registry, object);
        if (type == NULL) {
            continue;
        }
        bool holds = false;
        NMO_RETURN_IF_ERROR(nmo_runtime_refs_hold(type, object->state, r->from, r->count, &holds));
        const bool level = nmo_object_get_class_id(object) == NMO_CID_LEVEL;
        const nmo_level_state_t *saved_level = level
            ? document_edit_object_state(registry, object, NMO_CID_LEVEL, CKPGUID_LEVEL) : NULL;
        for (size_t k = 0u; saved_level != NULL && !holds && k < r->count; ++k) {
            holds = nmo_level_scene_contains(saved_level, r->from[k]);
        }
        if (!holds) {
            continue;
        }
        /* The copy's buffers live as long as the object, the old ones too:
         * a rollback puts the old state's bytes back. */
        nmo_arena_t *arena = object->storage_arena != NULL ? object->storage_arena : document_arena;
        void *copy = nmo_arena_alloc(arena, object->state_size, _Alignof(max_align_t));
        if (copy == NULL) {
            return NMO_ERR_NOMEM;
        }
        memset(copy, 0, object->state_size);
        NMO_RETURN_IF_ERROR(nmo_object_state_copy(registry, object, arena, document_edit_same_id, NULL, 0u,
                                                  copy, object->state_size));
        NMO_RETURN_IF_ERROR(nmo_document_edit_snapshot_bytes(edit, object->state, object->state_size));
        memcpy(object->state, copy, object->state_size);
        nmo_scene_state_t *scene = nmo_object_get_class_id(object) == NMO_CID_SCENE
            ? document_edit_object_state(registry, object, NMO_CID_SCENE, CKPGUID_SCENE) : NULL;
        nmo_level_state_t *copied_level = level
            ? document_edit_object_state(registry, object, NMO_CID_LEVEL, CKPGUID_LEVEL) : NULL;
        for (size_t k = 0u; k < r->count; ++k) {
            if (scene != NULL) {
                NMO_RETURN_IF_ERROR(document_edit_redirect_scene(scene, r->from[k], r->to[k]));
            }
            if (copied_level != NULL) {
                const nmo_status_t status = nmo_level_scene_replace(copied_level, arena, r->from[k], r->to[k]);
                if (status != NMO_OK && status != NMO_ERR_NOT_FOUND) {
                    return status;
                }
            }
        }
        const nmo_status_t redirected = nmo_runtime_redirect_refs(type, object->state, r->from, r->to, r->count);
        if (redirected == NMO_ERR_VALIDATION_FAILED) {
            nmo_last_error_setf(redirected, NMO_SEVERITY_ERROR, __FILE__, __LINE__,
                                "Object %u ('%s') holds a replaced object where its class is not expected",
                                object->id, object->name ? object->name : "");
        }
        NMO_RETURN_IF_ERROR(redirected);
    }
    return NMO_OK;
}

nmo_status_t nmo_document_edit_commit(nmo_document_edit_t *edit)
{
    if (edit == NULL || edit->finished) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    if ((edit->flags & ~NMO_DOCUMENT_EDIT_KNOWN_FLAGS) != 0u) {
        return document_edit_finish_rollback_status(
            edit, NMO_ERR_INVALID_ARGUMENT);
    }

    /* Rebuilding the name index can fail. Do it while all objects still
     * exist. Repository removal updates that index incrementally. */
    nmo_status_t status = NMO_OK;
    for (const nmo_document_edit_redirect_t *r = edit->journal.redirect_head;
         status == NMO_OK && r != NULL; r = r->next) {
        status = document_edit_apply_redirect(edit, r);
    }
    if (status == NMO_OK) {
        status = nmo_document_apply_edit_flags(edit->document, edit->flags);
    }
    if (status == NMO_OK && edit->journal.delete_head != NULL) {
        status = nmo_document_internal_execute_runtime_request(
            edit->document, edit->journal.delete_head, NULL);
    }
    if (status != NMO_OK) {
        return document_edit_finish_rollback_status(edit, status);
    }
    return document_edit_finish_status(edit, NMO_OK);
}

void nmo_document_edit_rollback(nmo_document_edit_t *edit)
{
    if (edit == NULL || edit->finished) {
        return;
    }
    /* A rollback is cleanup after a failure: it keeps that failure's error. */
    nmo_last_error_saved_t *error = nmo_last_error_save();
    (void)document_edit_finish_rollback_status(edit, NMO_OK);
    nmo_last_error_restore(error);
}

void *nmo_document_edit_alloc(
    nmo_document_edit_t *edit,
    size_t size,
    size_t align)
{
    if (edit == NULL || edit->finished || size == 0u) {
        return NULL;
    }
    return nmo_document_edit_journal_alloc(&edit->journal, size, align);
}

nmo_status_t nmo_document_edit_snapshot_bytes(
    nmo_document_edit_t *edit,
    void *target,
    size_t size)
{
    if (edit == NULL || edit->finished || target == NULL || size == 0) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    return document_edit_push_bytes_snapshot(edit, target, size);
}

nmo_status_t nmo_document_edit_snapshot_behavior_state(
    nmo_document_edit_t *edit,
    nmo_behavior_state_t *state)
{
    if (edit == NULL || edit->finished || state == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    behavior_state_snapshot_t *snapshot =
        (behavior_state_snapshot_t *)nmo_document_edit_alloc(
            edit,
            sizeof(*snapshot),
            _Alignof(behavior_state_snapshot_t));
    if (snapshot == NULL) {
        return NMO_ERR_NOMEM;
    }
    memset(snapshot, 0, sizeof(*snapshot));
    snapshot->target = state;

    nmo_status_t status = document_edit_clone_behavior_state(edit, state, snapshot);
    if (status != NMO_OK) {
        return status;
    }
    snapshot->owns_state = true;

    status = nmo_document_edit_journal_push_rollback_cleanup(
        &edit->journal,
        edit,
        rollback_behavior_state,
        cleanup_behavior_state_snapshot,
        snapshot);
    if (status != NMO_OK && snapshot->owns_state) {
        cleanup_behavior_state_snapshot(edit, snapshot);
    }
    return status;
}

nmo_status_t nmo_document_edit_track_created_object(
    nmo_document_edit_t *edit,
    nmo_object_id_t object_id)
{
    if (edit == NULL || edit->finished || object_id == 0) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_object_repository_t *repo = nmo_document_internal_repository(edit->document);
    if (repo == NULL) {
        return NMO_ERR_INVALID_STATE;
    }
    if (nmo_object_repository_find_by_id(repo, object_id) == NULL) {
        return NMO_ERR_NOT_FOUND;
    }

    object_id_action_t *rollback = NULL;
    nmo_status_t action_result =
        document_edit_make_object_id_action(edit, object_id, &rollback);
    if (action_result != NMO_OK) {
        return action_result;
    }

    nmo_status_t push_result =
        document_edit_push_rollback(edit, document_edit_action_remove_object, rollback);
    if (push_result != NMO_OK) {
        return push_result;
    }
    nmo_document_edit_mark(
        edit,
        NMO_DOCUMENT_EDIT_OBJECT_STATE |
        NMO_DOCUMENT_EDIT_REFERENCES |
        NMO_DOCUMENT_EDIT_NAMES);
    return NMO_OK;
}

nmo_status_t nmo_document_edit_defer_destroy_objects(
    nmo_document_edit_t *edit,
    const nmo_object_id_t *object_ids,
    size_t object_count,
    uint32_t flags)
{
    if (edit == NULL || edit->finished || object_ids == NULL ||
        object_count == 0u) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    if (object_count > SIZE_MAX / sizeof(*object_ids)) return NMO_ERR_NOMEM;
    nmo_runtime_request_t *request = nmo_document_edit_alloc(
        edit, sizeof(*request), _Alignof(nmo_runtime_request_t));
    nmo_object_id_t *ids = nmo_document_edit_alloc(
        edit, object_count * sizeof(*ids), _Alignof(nmo_object_id_t));
    if (request == NULL || ids == NULL) return NMO_ERR_NOMEM;
    memcpy(ids, object_ids, object_count * sizeof(*ids));
    *request = (nmo_runtime_request_t){
        .kind = NMO_RUNTIME_OP_DELETE,
        .flags = flags,
        .payload.destroy = {.ids = ids, .count = object_count},
    };
    if (edit->journal.delete_tail != NULL) {
        edit->journal.delete_tail->payload.destroy.next = request;
    } else {
        edit->journal.delete_head = request;
    }
    edit->journal.delete_tail = request;
    return NMO_OK;
}

nmo_status_t nmo_document_edit_snapshot_object_chunk(
    nmo_document_edit_t *edit,
    nmo_object_id_t object_id)
{
    if (edit == NULL || edit->finished || object_id == 0) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_object_repository_t *repo = nmo_document_internal_repository(edit->document);
    if (repo == NULL) {
        return NMO_ERR_INVALID_STATE;
    }
    nmo_object_t *object = nmo_object_repository_find_by_id(repo, object_id);
    if (object == NULL) {
        return NMO_ERR_NOT_FOUND;
    }

    nmo_chunk_t *current = nmo_object_get_chunk(object);
    nmo_chunk_t *snapshot_chunk = NULL;
    if (current != NULL) {
        snapshot_chunk = nmo_chunk_clone(
            current, nmo_document_internal_arena(edit->document));
        if (snapshot_chunk == NULL) {
            return NMO_ERR_NOMEM;
        }
    }

    object_chunk_snapshot_t *snapshot =
        (object_chunk_snapshot_t *)nmo_document_edit_alloc(
            edit, sizeof(*snapshot), _Alignof(object_chunk_snapshot_t));
    if (snapshot == NULL) {
        return NMO_ERR_NOMEM;
    }
    snapshot->id = object_id;
    snapshot->chunk = snapshot_chunk;

    nmo_status_t push_result =
        document_edit_push_rollback(edit, rollback_object_chunk, snapshot);
    if (push_result != NMO_OK) {
        return push_result;
    }
    nmo_document_edit_mark(
        edit,
        NMO_DOCUMENT_EDIT_OBJECT_STATE |
        NMO_DOCUMENT_EDIT_REFERENCES |
        NMO_DOCUMENT_EDIT_RESOURCES);
    return NMO_OK;
}

void nmo_document_edit_mark(nmo_document_edit_t *edit, uint32_t flags)
{
    if (edit != NULL) {
        edit->flags |= flags;
        /* A rollback can keep the original graph if nobody read the edit. */
        if (flags & (NMO_DOCUMENT_EDIT_REFERENCES | NMO_DOCUMENT_EDIT_BEHAVIOR_GRAPH)) {
            edit->ref_graph_dirty = true;
        }
    }
}

nmo_status_t nmo_document_apply_edit_flags(nmo_document_t *document, uint32_t flags)
{
    if (document == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    return nmo_document_internal_apply_edit_flags(document, flags);
}
