/**
 * @file document_edit_internal.h
 * @brief Types and helpers shared by the document edit sources.
 */

#ifndef NMO_DOCUMENT_EDIT_INTERNAL_H
#define NMO_DOCUMENT_EDIT_INTERNAL_H

#include "document_internal.h"
#include "document_edit_journal_internal.h"
#include "core/nmo_array.h"

typedef struct document_edit_checkpoint {
    nmo_document_edit_journal_checkpoint_t journal;
    uint32_t flags;
} document_edit_checkpoint_t;

struct nmo_document_edit {
    nmo_document_t *document;
    nmo_document_edit_journal_t journal;
    char *label;
    uint32_t flags;
    bool finished;
    bool ref_graph_dirty;       /* References changed since the last read. */
    bool built_ref_graph;       /* Discard speculative reads on rollback. */
    bool renamed_since_rebuild; /* Undo records refer to slots in the current index. */
    bool saved_indexes;        /* The journal owns the first displaced tables. */
    bool file_state_saved; /* the journal holds a file-state snapshot */
};

typedef struct array_id_action {
    nmo_array_t *array;
    nmo_object_id_t id;
    size_t index;
} array_id_action_t;

typedef struct object_id_action {
    nmo_object_id_t id;
} object_id_action_t;

/* Helpers in document_edit_common.c. */
nmo_status_t document_edit_push_action(
    nmo_document_edit_t *edit,
    nmo_document_edit_action_phase_t phase,
    nmo_document_edit_action_fn fn,
    void *payload);
nmo_status_t document_edit_push_rollback(
    nmo_document_edit_t *edit,
    nmo_document_edit_action_fn fn,
    void *payload);
document_edit_checkpoint_t document_edit_checkpoint(
    const nmo_document_edit_t *edit);
nmo_status_t document_edit_checkpoint_mark_arena(
    nmo_document_edit_t *edit,
    document_edit_checkpoint_t *checkpoint);
nmo_status_t document_edit_checkpoint_release_arena(
    nmo_document_edit_t *edit,
    const document_edit_checkpoint_t *checkpoint);
void document_edit_abort_to(
    nmo_document_edit_t *edit,
    document_edit_checkpoint_t checkpoint);
nmo_status_t document_edit_abort_status(
    nmo_document_edit_t *edit,
    document_edit_checkpoint_t checkpoint,
    nmo_status_t status);
nmo_status_t document_edit_abort_arena_status(
    nmo_document_edit_t *edit,
    document_edit_checkpoint_t checkpoint,
    nmo_status_t status);
nmo_status_t document_edit_push_rollback_or_abort(
    nmo_document_edit_t *edit,
    document_edit_checkpoint_t checkpoint,
    nmo_document_edit_action_fn fn,
    void *payload);
nmo_status_t document_edit_push_bytes_snapshot(
    nmo_document_edit_t *edit,
    void *target,
    size_t size);
nmo_status_t document_edit_push_bytes_snapshot_or_abort(
    nmo_document_edit_t *edit,
    document_edit_checkpoint_t checkpoint,
    void *target,
    size_t size);
nmo_status_t document_edit_rollback_remove_array_id(nmo_document_edit_t *edit, void *payload);
/* Make room in `array` for `additional` more elements. Storage it outgrows
 * stays alive until the edit ends, freed only when it commits: an undo that
 * restores a whole object state (a raw copy, pointer and all) then brings
 * back storage that still exists. The array itself is undone too. */
nmo_status_t document_edit_array_reserve(
    nmo_document_edit_t *edit,
    nmo_array_t *array,
    size_t additional);
/* Put `replacement` (left empty) in place of `array`. The array replaced,
 * its storage and elements, stays alive until the edit ends: disposed when
 * it commits, while a rollback disposes the replacement instead, so an undo
 * restoring a raw copy of the object state finds it whole. */
nmo_status_t document_edit_replace_array(
    nmo_document_edit_t *edit,
    nmo_array_t *array,
    nmo_array_t *replacement);
/* Undo a removal: put the id back at its index (the end if the array shrank). */
nmo_status_t document_edit_rollback_insert_array_id(nmo_document_edit_t *edit, void *payload);
nmo_status_t document_edit_action_remove_object(nmo_document_edit_t *edit, void *payload);
nmo_status_t document_edit_make_object_id_action(
    nmo_document_edit_t *edit,
    nmo_object_id_t id,
    object_id_action_t **out_action);
nmo_status_t document_edit_make_array_id_action(
    nmo_document_edit_t *edit,
    nmo_array_t *array,
    nmo_object_id_t id,
    size_t index,
    array_id_action_t **out_action);
const nmo_type_registry_t *document_edit_type_registry(
    const nmo_document_edit_t *edit);
bool document_edit_session_object_derives(
    const nmo_type_registry_t *registry,
    const nmo_object_t *object,
    nmo_class_id_t base_class_id);
void *document_edit_object_state(
    const nmo_type_registry_t *registry,
    nmo_object_t *object,
    nmo_class_id_t class_id,
    nmo_guid_t type_guid);
nmo_status_t document_edit_seek_message_manager_identifier(
    nmo_chunk_t *chunk,
    size_t *out_section_end);
uint8_t document_edit_float_color_channel(float value);
uint32_t document_edit_pack_argb(float r, float g, float b, float a);
bool document_edit_class_is_entity_target(nmo_class_id_t class_id);
bool document_edit_object_is_entity_target(
    const nmo_type_registry_t *registry,
    const nmo_object_t *object);
nmo_status_t document_edit_read_message_manager_names(
    nmo_document_t *document,
    const nmo_manager_data_t *manager,
    const char ***out_names,
    uint32_t *out_count);

#endif /* NMO_DOCUMENT_EDIT_INTERNAL_H */
