/**
 * @file cklevel_schemas.c
 * @brief CKLevel schema definitions with serialize/deserialize implementations
 *
 * Implements schema-driven deserialization for CKLevel (level/world container).
 * CKLevel extends CKBeObject and manages scenes, global objects, and execution context.
 * 
 * Based on official Virtools SDK (reference/src/CKLevel.cpp:346-471):
 * - CKLevel::Save writes multiple identifier-based sections
 * - Scene list stored using XObjectPointerArray format
 * - Level scene embedded as sub-chunk
 * - Optional manager activation state
 */

#include "object/builtin/nmo_level_schemas.h"
#include "../level_scene_internal.h"
#include "object/builtin/nmo_scene_schemas.h"
#include "format/nmo_chunk_residue.h"
#include "object/nmo_deserialize_context.h"
#include "object/nmo_object_types.h"
#include "object/nmo_object_type_common.h"
#include "object/nmo_serialize_context.h"
#include "object/nmo_class_ids.h"
#include "format/nmo_chunk.h"
#include "format/nmo_chunk_api.h"
#include "core/nmo_error.h"
#include "core/nmo_array.h"
#include "core/nmo_arena.h"
#include "core/nmo_guid.h"
#include "object/nmo_object_repository.h"
#include "type/nmo_reflection.h"
#include "nmo_types.h"
#include <stddef.h>
#include <stdalign.h>
#include <string.h>

static void nmo_level_dispose_state_arrays(nmo_level_state_t *state);
static nmo_status_t nmo_level_validate(
    const void *instance,
    const nmo_type_descriptor_t *type,
    void *context);

/* One name of the duplicate manager list, as a record of its own. */
typedef struct nmo_level_manager_name {
    char *text;
} nmo_level_manager_name_t;

static const nmo_object_state_member_t nmo_level_manager_name_members[] = {
    NMO_STATE_STRING(nmo_level_manager_name_t, text)
};

static const nmo_object_state_layout_t nmo_level_manager_name_layout = {
    .size = sizeof(nmo_level_manager_name_t),
    .members = nmo_level_manager_name_members,
    .member_count = sizeof(nmo_level_manager_name_members) /
        sizeof(nmo_level_manager_name_members[0]),
};

static const nmo_object_state_member_t nmo_level_members[] = {
    NMO_STATE_ARRAY(nmo_level_state_t, legacy_object_ids, nmo_ref_t),
    NMO_STATE_ARRAY(nmo_level_state_t, legacy_pointer_ids, nmo_ref_t),
    NMO_STATE_ARRAY(nmo_level_state_t, scene_ids, nmo_ref_t),
    NMO_STATE_VALUE(nmo_level_state_t, current_scene),
    NMO_STATE_VALUE(nmo_level_state_t, level_scene),
    NMO_STATE_CHUNK(nmo_level_state_t, level_scene_chunk),
    NMO_STATE_VALUE(nmo_level_state_t, level_scene_id_count),
    NMO_STATE_COUNTED(nmo_level_state_t, level_scene_id_positions,
                      level_scene_id_count, uint32_t),
    NMO_STATE_VALUE(nmo_level_state_t, has_inactive_manager_section),
    NMO_STATE_ARRAY(nmo_level_state_t, inactive_manager_guids, nmo_guid_t),
    NMO_STATE_VALUE(nmo_level_state_t, has_duplicate_manager_section),
    NMO_STATE_RECORDS(nmo_level_state_t, duplicate_manager_names,
                      nmo_level_manager_name_layout),
    NMO_STATE_VALUE(nmo_level_state_t, duplicate_manager_tail_size),
    NMO_STATE_BYTES(nmo_level_state_t, duplicate_manager_tail,
                    duplicate_manager_tail_size)
};

static const nmo_object_state_layout_t nmo_level_layout = {
    .size = sizeof(nmo_level_state_t),
    .base_vtable = &nmo_beobject_vtable,
    .members = nmo_level_members,
    .member_count = sizeof(nmo_level_members) / sizeof(nmo_level_members[0]),
    .validate = nmo_level_validate,
};

NMO_DEFINE_OBJECT_LAYOUT_LIFECYCLE(level, nmo_level_layout)
NMO_DEFINE_OBJECT_LAYOUT_COPY(level, nmo_level_layout)

static void nmo_level_dispose_state_arrays(nmo_level_state_t *state)
{
    if (state == NULL) return;
    nmo_array_dispose(&state->legacy_object_ids);
    nmo_array_dispose(&state->legacy_pointer_ids);
    nmo_array_dispose(&state->scene_ids);
    nmo_array_dispose(&state->inactive_manager_guids);
    nmo_array_dispose(&state->duplicate_manager_names);
    if (state->level_scene_chunk != NULL) {
        nmo_chunk_destroy(state->level_scene_chunk);
        state->level_scene_chunk = NULL;
    }
    nmo_beobject_vtable.destroy(&state->base, NULL, NULL);
}

static const nmo_allocator_t *nmo_level_array_allocator(
    const nmo_array_t *array)
{
    return array->allocator.alloc != NULL ? &array->allocator : NULL;
}

static nmo_status_t nmo_level_init_staged_state(
    nmo_level_state_t *staged,
    const nmo_level_state_t *current)
{
    memset(staged, 0, sizeof(*staged));
    if (current->base.scripts.allocator.alloc != NULL) {
        staged->base.scripts.allocator = current->base.scripts.allocator;
    }
    if (current->base.attributes.allocator.alloc != NULL) {
        staged->base.attributes.allocator = current->base.attributes.allocator;
    }
    if (current->base.legacy_attributes.allocator.alloc != NULL) {
        staged->base.legacy_attributes.allocator =
            current->base.legacy_attributes.allocator;
    }
    nmo_status_t result = nmo_array_init(
        &staged->legacy_object_ids, sizeof(nmo_ref_t), 0,
        nmo_level_array_allocator(&current->legacy_object_ids));
    if (result != NMO_OK) return result;
    result = nmo_array_init(
        &staged->legacy_pointer_ids, sizeof(nmo_ref_t), 0,
        nmo_level_array_allocator(&current->legacy_pointer_ids));
    if (result != NMO_OK) {
        nmo_level_dispose_state_arrays(staged);
        return result;
    }
    result = nmo_array_init(
        &staged->scene_ids, sizeof(nmo_ref_t), 0,
        nmo_level_array_allocator(&current->scene_ids));
    if (result != NMO_OK) {
        nmo_level_dispose_state_arrays(staged);
        return result;
    }
    result = nmo_array_init(
        &staged->inactive_manager_guids, sizeof(nmo_guid_t), 0,
        nmo_level_array_allocator(&current->inactive_manager_guids));
    if (result != NMO_OK) {
        nmo_level_dispose_state_arrays(staged);
        return result;
    }
    result = nmo_array_init(
        &staged->duplicate_manager_names, sizeof(char *), 0,
        nmo_level_array_allocator(&current->duplicate_manager_names));
    if (result != NMO_OK) {
        nmo_level_dispose_state_arrays(staged);
        return result;
    }
    nmo_object_array_set_string_lifecycle(
        &staged->duplicate_manager_names);
    return NMO_OK;
}

static nmo_status_t nmo_chunk_identifier_payload_size_bytes(nmo_chunk_t *chunk, size_t *out_size) {
    if (chunk == NULL || out_size == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Invalid arguments to identifier size helper");
    }

    nmo_chunk_parser_state_t *state = (nmo_chunk_parser_state_t *)chunk->parser_state;
    if (state == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_STATE, NMO_SEVERITY_ERROR,
                         "Chunk parser state not initialized");
    }

    const uint32_t *data = NMO_ARENA_ARRAY_DATA(uint32_t, &chunk->data);
    const size_t data_count = chunk->data.count;
    const size_t start_pos = state->current_pos;
    size_t end_pos = data_count;

    if (state->prev_identifier_pos + 1 < data_count) {
        const uint32_t next_pos = data[state->prev_identifier_pos + 1];
        if (next_pos != 0) {
            if (next_pos > data_count || next_pos < start_pos) {
                return NMO_ERR_INVALID_FORMAT;
            }
            end_pos = next_pos;
        }
    }

    if (end_pos < start_pos) {
        end_pos = start_pos;
    }

    *out_size = (end_pos - start_pos) * sizeof(uint32_t);
    return NMO_OK;
}

/* =============================================================================
 * REFLECTION FIELDS
 * ============================================================================= */

static const nmo_type_field_t nmo_level_fields[] = {
    NMO_FIELD_NAMED("base", offsetof(nmo_level_state_t, base),
                       sizeof(nmo_beobject_state_t), CKPGUID_BEOBJECT,
                    NMO_FIELD_REQUIRED, 0),
    NMO_FIELD_REF_RECORD_ARRAY(nmo_level_state_t, legacy_object_ids),
    NMO_FIELD_REF_RECORD_ARRAY(nmo_level_state_t, legacy_pointer_ids),
    NMO_FIELD_REF_RECORD_ARRAY(nmo_level_state_t, scene_ids),
    NMO_FIELD_REF_VALUE(nmo_level_state_t, current_scene),
    NMO_FIELD_REF_VALUE(nmo_level_state_t, level_scene),
    NMO_FIELD_OPT(nmo_level_state_t, level_scene_chunk, CKPGUID_STATECHUNK),
    NMO_FIELD(nmo_level_state_t, has_inactive_manager_section, CKPGUID_UINT8),
    NMO_FIELD_ARRAY(nmo_level_state_t, inactive_manager_guids, CKPGUID_GUID),
    NMO_FIELD(nmo_level_state_t, has_duplicate_manager_section, CKPGUID_UINT8),
    NMO_FIELD_ARRAY(nmo_level_state_t, duplicate_manager_names, CKPGUID_STRING),
    NMO_FIELD_ARRAY_COUNTED_FLAGS(
        nmo_level_state_t, duplicate_manager_tail,
        duplicate_manager_tail_size, 1, CKPGUID_UINT8,
        NMO_FIELD_OPTIONAL, 0),
    NMO_FIELD(nmo_level_state_t, duplicate_manager_tail_size, CKPGUID_UINT64)
};

static nmo_status_t nmo_level_validate(
    const void *instance,
    const nmo_type_descriptor_t *type,
    void *context);

static nmo_status_t nmo_level_read_ref_sequence(
    nmo_chunk_t *chunk,
    const nmo_allocator_t *allocator,
    nmo_array_t *out_refs)
{
    size_t count = 0;
    NMO_RETURN_IF_ERROR(nmo_chunk_read_object_sequence_start(
        chunk, &count));
    if (count > SIZE_MAX / sizeof(nmo_ref_t)) {
        return NMO_ERR_NOMEM;
    }
    if (count > nmo_chunk_identifier_remaining_dwords(chunk)) {
        return NMO_ERR_TRUNCATED_CHUNK;
    }

    nmo_array_t refs;
    nmo_status_t result = nmo_array_init(
        &refs, sizeof(nmo_ref_t), count, allocator);
    if (result != NMO_OK) return result;
    nmo_ref_t *items = NULL;
    result = nmo_array_extend(&refs, count, (void **)&items);
    if (result != NMO_OK) {
        nmo_array_dispose(&refs);
        return result;
    }
    for (size_t i = 0; i < count; ++i) {
        result = nmo_ref_read(chunk, &items[i]);
        if (result != NMO_OK) {
            nmo_array_dispose(&refs);
            return result;
        }
    }
    *out_refs = refs;
    return NMO_OK;
}

/* =============================================================================
 * CKLevel DESERIALIZATION
 * ============================================================================= */

/* The positions in a scene chunk written without a file (`probe`, which
 * tracks its ids) of the object ids it holds: one per id, a sequence giving
 * its elements. */
static nmo_status_t nmo_level_scene_positions(const nmo_chunk_t *probe, nmo_arena_t *arena,
                                      uint32_t **out_positions, uint32_t *out_count)
{
    const uint32_t *ids = probe->ids.count > 0 ? (const uint32_t *)probe->ids.data : NULL;
    const uint32_t *probe_data = (const uint32_t *)probe->data.data;
    size_t total = 0;
    for (size_t i = 0; i < probe->ids.count; ++i) {
        if (ids[i] == 0xFFFFFFFFu) {
            if (++i >= probe->ids.count || ids[i] >= probe->data.count) return NMO_ERR_INVALID_STATE;
            const size_t count = probe_data[ids[i]];
            if (count > probe->data.count - ids[i] - 1u || count > UINT32_MAX - total) return NMO_ERR_INVALID_STATE;
            total += count;
        } else {
            if (ids[i] >= probe->data.count || total == UINT32_MAX) return NMO_ERR_INVALID_STATE;
            total++;
        }
    }
    *out_positions = NULL;
    *out_count = 0;
    if (total == 0) return NMO_OK;
    if (total > SIZE_MAX / sizeof(uint32_t)) return NMO_ERR_LIMIT_EXCEEDED;
    uint32_t *positions = nmo_arena_alloc(arena, total * sizeof(uint32_t), _Alignof(uint32_t));
    if (positions == NULL) return NMO_ERR_NOMEM;
    size_t count = 0;
    for (size_t i = 0; i < probe->ids.count; ++i) {
        if (ids[i] == 0xFFFFFFFFu) {
            const size_t header = ids[++i];
            for (size_t k = 0; k < probe_data[header]; ++k) positions[count++] = (uint32_t)(header + 1u + k);
        } else {
            positions[count++] = ids[i];
        }
    }
    *out_positions = positions;
    *out_count = (uint32_t)count;
    return NMO_OK;
}

/* The level scene is a chunk in the format of CKScene, written with a file, so
 * its object ids are plain file indices and nothing records where they are.
 * Reading it as a scene finds them: the scene is written again without a file,
 * which tracks the ids (as runtime ids, since reading converts them). Their
 * positions are kept and the runtime ids put into the chunk, so that saving
 * can write them as the file indices of the file being written. Nothing
 * changes when the scene is not reproduced exactly by that. */
static void nmo_level_locate_scene_ids(
    nmo_level_state_t *state,
    nmo_chunk_t *sub,
    nmo_arena_t *arena,
    void *context)
{
    if (sub == NULL || arena == NULL || sub->class_id != NMO_CID_SCENE) return;
    if ((sub->chunk_options & NMO_CHUNK_OPTION_FILE) == 0 || sub->ids.count != 0) return;

    /* Not a stack object: GCC (MinGW) wrongly relates the level lifecycle's
     * memset to this local through the inlined destroy and rejects the build. */
    nmo_scene_state_t *scene = nmo_arena_alloc(
        arena, sizeof(*scene), _Alignof(nmo_scene_state_t));
    if (scene == NULL || nmo_scene_vtable.create(scene, NULL, NULL) != NMO_OK) return;
    nmo_chunk_t *probe = NULL;
    if (nmo_chunk_start_read(sub) == NMO_OK &&
        nmo_scene_deserialize(scene, sub, NULL, context) == NMO_OK) {
        probe = nmo_chunk_create(arena);
    }
    bool faithful = false;
    if (probe != NULL) {
        probe->class_id = sub->class_id;
        probe->chunk_class_id = sub->chunk_class_id;
        probe->data_version = sub->data_version;
        probe->chunk_version = sub->chunk_version;
        probe->chunk_options = sub->chunk_options & ~(uint32_t)NMO_CHUNK_OPTION_IDS;
        nmo_serialize_context_t ser_ctx = nmo_serialize_context_create(
            arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
        if (nmo_chunk_start_write(probe) == NMO_OK &&
            nmo_scene_serialize(scene, probe, NULL, &ser_ctx) == NMO_OK) {
            nmo_chunk_close(probe);
            faithful = nmo_chunk_equivalent_to_tracked(sub, probe);
        }
    }
    nmo_scene_vtable.destroy(scene, NULL, NULL);
    (void)nmo_chunk_start_read(sub);
    if (!faithful) return;

    uint32_t *positions = NULL;
    uint32_t count = 0;
    if (nmo_level_scene_positions(probe, arena, &positions, &count) != NMO_OK) return;
    for (uint32_t k = 0; k < count; ++k) {
        if (positions[k] >= sub->data.count) return;
    }
    uint32_t *data = (uint32_t *)sub->data.data;
    const uint32_t *probe_data = (const uint32_t *)probe->data.data;
    for (uint32_t k = 0; k < count; ++k) data[positions[k]] = probe_data[positions[k]];
    state->level_scene_id_positions = positions;
    state->level_scene_id_count = count;
}

/* The embedded scene retains its file layout (including CKBeObject
 * priority). Only the reference slots have already become runtime IDs.
 * Read those without a file mapping, with the same layout as scene_set. */
static nmo_status_t nmo_level_read_edit_scene(
    const nmo_chunk_t *sub,
    nmo_arena_t *arena,
    nmo_scene_state_t *scene)
{
    nmo_chunk_t *runtime = nmo_chunk_clone(sub, arena);
    if (runtime == NULL) return NMO_ERR_NOMEM;
    runtime->chunk_options &= ~(uint32_t)NMO_CHUNK_OPTION_FILE;
    nmo_chunk_set_file_context(runtime, NULL);
    NMO_RETURN_IF_ERROR(nmo_chunk_start_read(runtime));
    nmo_deserialize_context_t ctx =
        nmo_deserialize_context_create(arena, NULL, NULL, NMO_DESER_FLAG_FILE_MODE);
    return nmo_scene_deserialize(scene, runtime, NULL, &ctx);
}

nmo_status_t nmo_level_scene_join(
    nmo_level_state_t *state,
    nmo_arena_t *arena,
    nmo_object_id_t object_id,
    nmo_object_id_t of_id,
    const uint32_t *flags)
{
    if (state == NULL || arena == NULL || object_id == 0u || of_id == 0u) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_chunk_t *sub = state->level_scene_chunk;
    if (sub == NULL || state->level_scene_id_count == 0) {
        return NMO_ERR_NOT_FOUND; /* not a scene whose ids are known (runtime ids) */
    }
    nmo_scene_state_t *scene = nmo_arena_alloc(arena, sizeof(*scene), _Alignof(nmo_scene_state_t));
    if (scene == NULL || nmo_scene_vtable.create(scene, NULL, NULL) != NMO_OK) {
        return NMO_ERR_NOMEM;
    }
    nmo_status_t status = nmo_level_read_edit_scene(sub, arena, scene);
    const nmo_scene_object_desc_t *of = NULL;
    nmo_scene_object_desc_t *present = NULL;
    nmo_scene_object_desc_t *descs =
        status == NMO_OK ? (nmo_scene_object_desc_t *)scene->object_descs.data : NULL;
    for (size_t i = 0; descs != NULL && i < scene->object_descs.count; ++i) {
        nmo_object_id_t id = nmo_ref_runtime_id(&descs[i].ref);
        if (id == object_id) present = &descs[i];
        if (id == of_id) of = &descs[i];
    }
    if (status == NMO_OK && of == NULL) {
        status = NMO_ERR_NOT_FOUND;
    }
    if (status == NMO_OK && present != NULL && flags != NULL) {
        nmo_scene_vtable.destroy(scene, NULL, NULL);
        return NMO_OK; /* in it already, as it is */
    }
    nmo_scene_object_desc_t entry;
    memset(&entry, 0, sizeof(entry));
    if (status == NMO_OK) {
        entry.ref = nmo_ref_from_id(object_id);
        if (flags != NULL) {
            entry.flags = *flags;
        } else {
            entry.flags = of->flags;
            entry.initial_value =
                of->initial_value != NULL ? nmo_chunk_clone(of->initial_value, arena) : NULL;
            entry.reserved = of->reserved != NULL ? nmo_chunk_clone(of->reserved, arena) : NULL;
            if ((of->initial_value != NULL && entry.initial_value == NULL) ||
                (of->reserved != NULL && entry.reserved == NULL)) {
                status = NMO_ERR_NOMEM;
            }
        }
    }
    if (status == NMO_OK) {
        if (present != NULL) {
            /* released as the array's lifecycle releases an entry */
            if (present->initial_value != NULL) nmo_chunk_destroy(present->initial_value);
            if (present->reserved != NULL) nmo_chunk_destroy(present->reserved);
            *present = entry;
        } else {
            status = nmo_array_append(&scene->object_descs, &entry);
        }
    }
    if (status == NMO_OK) status = nmo_level_scene_set(state, arena, scene);
    nmo_scene_vtable.destroy(scene, NULL, NULL);
    return status;
}

nmo_status_t nmo_level_scene_add_like(
    nmo_level_state_t *state,
    nmo_arena_t *arena,
    nmo_object_id_t object_id,
    nmo_object_id_t like_id)
{
    return nmo_level_scene_join(state, arena, object_id, like_id, NULL);
}

static bool nmo_level_scene_has_runtime_ids(const nmo_level_state_t *state)
{
    if (state == NULL || state->level_scene_chunk == NULL) {
        return false;
    }
    if (state->level_scene_id_count != 0u && state->level_scene_id_positions != NULL) {
        return true;
    }
    const nmo_chunk_t *sub = state->level_scene_chunk;
    return sub->ids.count != 0u &&
           (sub->chunk_options & (NMO_CHUNK_OPTION_FILE | NMO_CHUNK_OPTION_FILE_KEPT)) ==
               NMO_CHUNK_OPTION_FILE;
}

nmo_status_t nmo_level_scene_read_editable(
    const nmo_level_state_t *state,
    nmo_arena_t *arena,
    nmo_scene_state_t *out_scene)
{
    if (state == NULL || arena == NULL || out_scene == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (!nmo_level_scene_has_runtime_ids(state)) {
        return NMO_ERR_NOT_FOUND;
    }
    return nmo_level_read_edit_scene(state->level_scene_chunk, arena, out_scene);
}

bool nmo_level_scene_contains(const nmo_level_state_t *state, nmo_object_id_t object_id)
{
    const nmo_chunk_t *sub = state != NULL ? state->level_scene_chunk : NULL;
    if (sub == NULL || object_id == 0u) {
        return false;
    }
    const uint32_t *data = (const uint32_t *)sub->data.data;
    if (state->level_scene_id_positions != NULL && state->level_scene_id_count != 0u) {
        for (uint32_t i = 0; i < state->level_scene_id_count; ++i) {
            const uint32_t pos = state->level_scene_id_positions[i];
            if (pos < sub->data.count && data[pos] == object_id) return true;
        }
        return false;
    }
    if (sub->ids.count == 0u ||
        (sub->chunk_options & (NMO_CHUNK_OPTION_FILE | NMO_CHUNK_OPTION_FILE_KEPT)) !=
            NMO_CHUNK_OPTION_FILE) {
        return false;
    }
    const uint32_t *ids = (const uint32_t *)sub->ids.data;
    for (size_t i = 0; i < sub->ids.count; ++i) {
        if (ids[i] == 0xFFFFFFFFu) {
            if (++i >= sub->ids.count || ids[i] >= sub->data.count) return false;
            const size_t header = ids[i];
            const size_t count = data[header];
            if (count > sub->data.count - header - 1u) return false;
            for (size_t k = 0; k < count; ++k) {
                if (data[header + 1u + k] == object_id) return true;
            }
        } else if (ids[i] < sub->data.count && data[ids[i]] == object_id) {
            return true;
        }
    }
    return false;
}

nmo_status_t nmo_level_scene_replace(
    nmo_level_state_t *state,
    nmo_arena_t *arena,
    nmo_object_id_t from_id,
    nmo_object_id_t to_id)
{
    if (state == NULL || arena == NULL || from_id == 0u || to_id == 0u || from_id == to_id) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (!nmo_level_scene_has_runtime_ids(state)) {
        return NMO_ERR_NOT_FOUND;
    }
    nmo_scene_state_t *scene = nmo_arena_alloc(arena, sizeof(*scene), _Alignof(nmo_scene_state_t));
    if (scene == NULL || nmo_scene_vtable.create(scene, NULL, NULL) != NMO_OK) {
        return NMO_ERR_NOMEM;
    }
    nmo_status_t status = nmo_level_read_edit_scene(state->level_scene_chunk, arena, scene);
    nmo_scene_object_desc_t *descs =
        status == NMO_OK ? (nmo_scene_object_desc_t *)scene->object_descs.data : NULL;
    size_t from = SIZE_MAX, to = SIZE_MAX;
    for (size_t i = 0; descs != NULL && i < scene->object_descs.count; ++i) {
        nmo_object_id_t id = nmo_ref_runtime_id(&descs[i].ref);
        if (id == from_id && from == SIZE_MAX) from = i;
        if (id == to_id && to == SIZE_MAX) to = i;
    }
    if (status == NMO_OK && from == SIZE_MAX) {
        status = NMO_ERR_NOT_FOUND;
    }
    if (status == NMO_OK) {
        /* The replacement takes the place, flags and initial value the
         * replaced object has; an entry of its own goes. */
        descs[from].ref = nmo_ref_from_id(to_id);
        if (to != SIZE_MAX) {
            status = nmo_array_remove(&scene->object_descs, to, NULL);
        }
    }
    if (status == NMO_OK) status = nmo_level_scene_set(state, arena, scene);
    nmo_scene_vtable.destroy(scene, NULL, NULL);
    return status;
}

nmo_status_t nmo_level_scene_set_object_flags(
    nmo_level_state_t *state,
    nmo_arena_t *arena,
    nmo_object_id_t object_id,
    uint32_t flags)
{
    if (state == NULL || arena == NULL || object_id == 0u) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_chunk_t *sub = state->level_scene_chunk;
    if (sub == NULL || state->level_scene_id_count == 0) {
        return NMO_ERR_NOT_FOUND;
    }
    nmo_scene_state_t *scene = nmo_arena_alloc(arena, sizeof(*scene), _Alignof(nmo_scene_state_t));
    if (scene == NULL || nmo_scene_vtable.create(scene, NULL, NULL) != NMO_OK) {
        return NMO_ERR_NOMEM;
    }
    nmo_status_t status = nmo_level_read_edit_scene(sub, arena, scene);
    nmo_scene_object_desc_t *present = NULL;
    nmo_scene_object_desc_t *descs =
        status == NMO_OK ? (nmo_scene_object_desc_t *)scene->object_descs.data : NULL;
    for (size_t i = 0; descs != NULL && i < scene->object_descs.count; ++i) {
        if (nmo_ref_runtime_id(&descs[i].ref) == object_id) {
            present = &descs[i];
            break;
        }
    }
    if (status == NMO_OK && present == NULL) {
        status = NMO_ERR_NOT_FOUND;
    }
    if (status == NMO_OK) {
        present->flags = flags;
        status = nmo_level_scene_set(state, arena, scene);
    }
    nmo_scene_vtable.destroy(scene, NULL, NULL);
    return status;
}

nmo_status_t nmo_level_scene_set(
    nmo_level_state_t *state,
    nmo_arena_t *arena,
    const nmo_scene_state_t *scene)
{
    if (state == NULL || arena == NULL || scene == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    /* The header of the chunk it replaces, else a new scene chunk's. */
    const nmo_chunk_t *sub = state->level_scene_chunk;
    nmo_chunk_t *probe = nmo_chunk_create(arena);
    if (probe == NULL) return NMO_ERR_NOMEM;
    probe->class_id = NMO_CID_SCENE;
    probe->chunk_class_id = sub != NULL ? sub->chunk_class_id : 0;
    probe->data_version = sub != NULL ? sub->data_version : NMO_CHUNK_DATA_VERSION_CURRENT;
    probe->chunk_version = sub != NULL ? sub->chunk_version : NMO_CHUNK_VERSION4;
    const uint32_t options =
        sub != NULL ? sub->chunk_options : (uint32_t)NMO_CHUNK_OPTION_FILE;
    /* written without a file, which tracks the ids, as loading does */
    probe->chunk_options = options & ~(uint32_t)NMO_CHUNK_OPTION_IDS;
    nmo_serialize_context_t ser_ctx =
        nmo_serialize_context_create(arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    nmo_status_t status = nmo_chunk_start_write(probe);
    if (status == NMO_OK) status = nmo_scene_serialize(scene, probe, NULL, &ser_ctx);
    if (status != NMO_OK) return status;
    nmo_chunk_close(probe);
    uint32_t *positions = NULL;
    uint32_t count = 0;
    NMO_RETURN_IF_ERROR(nmo_level_scene_positions(probe, arena, &positions, &count));
    /* a chunk of the file: no ids of its own */
    probe->chunk_options = options;
    probe->ids.count = 0;
    (void)nmo_chunk_start_read(probe);
    state->level_scene_chunk = probe;
    state->level_scene_id_positions = positions;
    state->level_scene_id_count = count;
    return NMO_OK;
}

/* Writes the level scene with its object ids as file indices of this file. */
static nmo_status_t nmo_level_write_scene(
    const nmo_level_state_t *state,
    nmo_chunk_t *out_chunk,
    nmo_arena_t *arena)
{
    const nmo_chunk_t *raw = state->level_scene_chunk;
    uint32_t count = state->level_scene_id_count;
    uint32_t *positions = state->level_scene_id_positions;
    if (count == 0 && raw != NULL && arena != NULL && raw->ids.count != 0 &&
        (raw->chunk_options & (NMO_CHUNK_OPTION_FILE | NMO_CHUNK_OPTION_FILE_KEPT)) ==
            NMO_CHUNK_OPTION_FILE) {
        /* A scene authored without a file context still tracks runtime IDs. */
        NMO_RETURN_IF_ERROR(nmo_level_scene_positions(raw, arena, &positions, &count));
    }
    if (count == 0 || raw == NULL || arena == NULL) {
        return nmo_chunk_write_sub_chunk(out_chunk, state->level_scene_chunk);
    }
    nmo_chunk_t *sub = nmo_chunk_clone(raw, arena);
    if (sub == NULL) return NMO_ERR_NOMEM;
    uint32_t *data = (uint32_t *)sub->data.data;
    sub->ids.count = 0;
    sub->chunk_options &= ~(uint32_t)NMO_CHUNK_OPTION_IDS;
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t pos = positions[i];
        if (pos >= sub->data.count) return NMO_ERR_INVALID_STATE;
        uint32_t encoded = 0;
        /* An object that is gone has no index: the engine reads -1 as no object. */
        if (nmo_chunk_encode_object_id(out_chunk, data[pos], &encoded) != NMO_OK) {
            encoded = 0xFFFFFFFFu;
        }
        data[pos] = encoded;
    }
    return nmo_chunk_write_sub_chunk(out_chunk, sub);
}

/**
 * @brief Deserialize CKLevel state from chunk
 * 
 * Implements the symmetric read operation for CKLevel::Load.
 * Reads scene list, current scene, level scene chunk, and manager state.
 * 
 * Reference: reference/src/CKLevel.cpp:405-471
 * 
 * @param chunk Chunk containing CKLevel data
 * @param arena Arena for allocations
 * @param out_state Output structure to fill
 * @return Result indicating success or error
 */
static nmo_status_t nmo_level_deserialize_internal(
    void *instance,
    nmo_chunk_t *chunk,
    const nmo_type_descriptor_t *type,
    void *context)
{
    (void)type;
    nmo_level_state_t *out_state = (nmo_level_state_t *)instance;
    if (chunk == NULL || out_state == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments to nmo_level_deserialize");
    }

    /* Deserialize base CKBeObject state first */
    nmo_status_t result = nmo_beobject_deserialize(&out_state->base, chunk, NULL, context);
    if (result != NMO_OK) return result;

    const bool is_file = nmo_object_deserialize_is_file(chunk, context);
    if (!is_file) {
        NMO_RETURN_OK();
    }

    out_state->has_inactive_manager_section = 0;

    /* Section 1: LEVELDEFAULTDATA - Legacy arrays + scene list */
    size_t default_section_dwords = 0;
    result = nmo_chunk_seek_identifier_with_size(
        chunk, CK_STATESAVE_LEVELDEFAULTDATA, &default_section_dwords);
    if (result == NMO_OK) {
        if (default_section_dwords < 3u) return NMO_ERR_TRUNCATED_CHUNK;
        const size_t default_section_end =
            nmo_chunk_get_position(chunk) + default_section_dwords;
        nmo_array_t legacy_object_ids = {0};
        nmo_array_t legacy_pointer_ids = {0};
        nmo_array_t scene_ids = {0};
        result = nmo_level_read_ref_sequence(
            chunk,
            nmo_level_array_allocator(&out_state->legacy_object_ids),
            &legacy_object_ids);
        if (result != NMO_OK) goto default_data_fail;
        result = nmo_level_read_ref_sequence(
            chunk,
            nmo_level_array_allocator(&out_state->legacy_pointer_ids),
            &legacy_pointer_ids);
        if (result != NMO_OK) goto default_data_fail;
        result = nmo_level_read_ref_sequence(
            chunk, nmo_level_array_allocator(&out_state->scene_ids),
            &scene_ids);
        if (result != NMO_OK) goto default_data_fail;
        if (nmo_chunk_get_position(chunk) > default_section_end) {
            result = NMO_ERR_TRUNCATED_CHUNK;
            goto default_data_fail;
        }
        if (nmo_chunk_get_position(chunk) != default_section_end) {
            result = NMO_ERR_INVALID_FORMAT;
            goto default_data_fail;
        }

        nmo_ref_t *scenes = NMO_ARRAY_DATA(nmo_ref_t, &scene_ids);
        for (size_t i = 0; i < scene_ids.count; ++i) {
            nmo_ref_check_class(
                &scenes[i],
                (const nmo_object_repository_t *)
                    nmo_deserialize_context_get_repository(context),
                nmo_deserialize_context_get_type_registry(context),
                NMO_CID_SCENE);
        }

        nmo_array_t old_legacy_object_ids = out_state->legacy_object_ids;
        nmo_array_t old_legacy_pointer_ids = out_state->legacy_pointer_ids;
        nmo_array_t old_scene_ids = out_state->scene_ids;
        out_state->legacy_object_ids = legacy_object_ids;
        out_state->legacy_pointer_ids = legacy_pointer_ids;
        out_state->scene_ids = scene_ids;
        legacy_object_ids = old_legacy_object_ids;
        legacy_pointer_ids = old_legacy_pointer_ids;
        scene_ids = old_scene_ids;
        nmo_array_dispose(&legacy_object_ids);
        nmo_array_dispose(&legacy_pointer_ids);
        nmo_array_dispose(&scene_ids);
        goto default_data_done;

default_data_fail:
        nmo_array_dispose(&legacy_object_ids);
        nmo_array_dispose(&legacy_pointer_ids);
        nmo_array_dispose(&scene_ids);
        return result;
default_data_done:;
    } else if (result != NMO_ERR_NOT_FOUND) return result;

    /* Section 2: LEVELSCENE - Current scene + level scene */
    size_t scene_section_dwords = 0;
    result = nmo_chunk_seek_identifier_with_size(
        chunk, CK_STATESAVE_LEVELSCENE, &scene_section_dwords);
    if (result == NMO_OK) {
        if (scene_section_dwords < 3u) return NMO_ERR_TRUNCATED_CHUNK;
        const size_t scene_section_end =
            nmo_chunk_get_position(chunk) + scene_section_dwords;
        nmo_ref_t current_scene = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
        nmo_ref_t level_scene = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
        nmo_chunk_t *level_scene_chunk = NULL;

        /* Read current scene ID */
        result = nmo_ref_read(chunk, &current_scene);
        if (result != NMO_OK) return result;

        /* Read level scene ID */
        result = nmo_ref_read(chunk, &level_scene);
        if (result != NMO_OK) return result;

        /* Read level scene sub-chunk */
        result = nmo_chunk_read_sub_chunk(chunk, &level_scene_chunk);
        if (result != NMO_OK) return result;
        if (nmo_chunk_get_position(chunk) > scene_section_end) {
            return NMO_ERR_TRUNCATED_CHUNK;
        }
        if (nmo_chunk_get_position(chunk) < scene_section_end) {
            return NMO_ERR_INVALID_FORMAT;
        }

        nmo_ref_check_class(
            &current_scene,
            (const nmo_object_repository_t *)
                nmo_deserialize_context_get_repository(context),
            nmo_deserialize_context_get_type_registry(context),
            NMO_CID_SCENE);
        nmo_ref_check_class(
            &level_scene,
            (const nmo_object_repository_t *)
                nmo_deserialize_context_get_repository(context),
            nmo_deserialize_context_get_type_registry(context),
            NMO_CID_SCENE);
        out_state->current_scene = current_scene;
        out_state->level_scene = level_scene;
        out_state->level_scene_chunk = level_scene_chunk;
        nmo_level_locate_scene_ids(
            out_state, level_scene_chunk, nmo_deserialize_context_get_arena(context), context);
    } else if (result != NMO_ERR_NOT_FOUND) return result;

    /* Section 3: LEVELINACTIVEMAN (optional) - Inactive manager GUIDs */
    result = nmo_chunk_seek_identifier(chunk, CK_STATESAVE_LEVELINACTIVEMAN);
    if (result == NMO_OK) {
        size_t section_size_bytes = 0;
        result = nmo_chunk_identifier_payload_size_bytes(chunk, &section_size_bytes);
        if (result != NMO_OK) return result;
        if (section_size_bytes % sizeof(nmo_guid_t) != 0) {
            NMO_RETURN_ERROR(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR,
                             "Inactive manager section has a partial GUID");
        }

        const uint32_t guid_count =
            (uint32_t)(section_size_bytes / sizeof(nmo_guid_t));

        nmo_array_t inactive_guids;
        result = nmo_array_init(&inactive_guids, sizeof(nmo_guid_t), guid_count,
                                &out_state->inactive_manager_guids.allocator);
        if (result != NMO_OK) return result;
        if (guid_count > 0) {
            nmo_guid_t *guids = NULL;
            result = nmo_array_extend(&inactive_guids, guid_count, (void **)&guids);
            if (result != NMO_OK) {
                nmo_array_dispose(&inactive_guids);
                return result;
            }
            for (uint32_t i = 0; i < guid_count; i++) {
                result = nmo_chunk_read_guid(chunk, &guids[i]);
                if (result != NMO_OK) {
                    nmo_array_dispose(&inactive_guids);
                    return result;
                }
            }
        }

        /* Section 4: LEVELDUPLICATEMAN (optional) - Duplicate manager names */
        size_t duplicate_section_dwords = 0u;
        result = nmo_chunk_seek_identifier_with_size(
            chunk, CK_STATESAVE_LEVELDUPLICATEMAN,
            &duplicate_section_dwords);
        if (result == NMO_OK) {
            const size_t duplicate_section_start =
                nmo_chunk_get_position(chunk);
            if (duplicate_section_dwords >
                SIZE_MAX - duplicate_section_start) {
                nmo_array_dispose(&inactive_guids);
                return NMO_ERR_INVALID_FORMAT;
            }
            const size_t duplicate_section_end =
                duplicate_section_start + duplicate_section_dwords;
            nmo_array_t duplicate_names;
            result = nmo_array_init(
                &duplicate_names, sizeof(char *), 0,
                &out_state->duplicate_manager_names.allocator);
            if (result != NMO_OK) {
                nmo_array_dispose(&inactive_guids);
                return result;
            }
            nmo_array_set_lifecycle(
                &duplicate_names, out_state->duplicate_manager_names.lifecycle);
            for (;;) {
                if (nmo_chunk_get_position(chunk) >= duplicate_section_end) {
                    nmo_array_dispose(&duplicate_names);
                    nmo_array_dispose(&inactive_guids);
                    return NMO_ERR_TRUNCATED_CHUNK;
                }
                char *name = NULL;
                size_t len = 0;
                result = nmo_chunk_read_string_checked(chunk, &name, &len);
                if (result != NMO_OK) {
                    nmo_array_dispose(&duplicate_names);
                    nmo_array_dispose(&inactive_guids);
                    return result;
                }
                if (nmo_chunk_get_position(chunk) > duplicate_section_end) {
                    nmo_array_dispose(&duplicate_names);
                    nmo_array_dispose(&inactive_guids);
                    return NMO_ERR_TRUNCATED_CHUNK;
                }
                if (len == 0 || name == NULL) {
                    break;
                }

                char **slot = NULL;
                result = nmo_array_extend(&duplicate_names, 1, (void **)&slot);
                if (result != NMO_OK) {
                    nmo_array_dispose(&duplicate_names);
                    nmo_array_dispose(&inactive_guids);
                    return result;
                }
                *slot = name;
            }

            const size_t tail_dwords = duplicate_section_end -
                nmo_chunk_get_position(chunk);
            if (tail_dwords > SIZE_MAX / sizeof(uint32_t)) {
                nmo_array_dispose(&duplicate_names);
                nmo_array_dispose(&inactive_guids);
                return NMO_ERR_NOMEM;
            }
            const size_t tail_size = tail_dwords * sizeof(uint32_t);
            uint8_t *tail = NULL;
            if (tail_size > 0u) {
                tail = nmo_arena_alloc(
                    chunk->arena, tail_size, alignof(uint32_t));
                if (tail == NULL) {
                    nmo_array_dispose(&duplicate_names);
                    nmo_array_dispose(&inactive_guids);
                    return NMO_ERR_NOMEM;
                }
                result = nmo_chunk_read_and_fill_buffer_nosize_checked(
                    chunk, tail, tail_size);
                if (result != NMO_OK) {
                    nmo_array_dispose(&duplicate_names);
                    nmo_array_dispose(&inactive_guids);
                    return result;
                }
            }
            result = nmo_array_swap(
                &out_state->duplicate_manager_names, &duplicate_names);
            nmo_array_dispose(&duplicate_names);
            if (result != NMO_OK) {
                nmo_array_dispose(&inactive_guids);
                return result;
            }
            out_state->duplicate_manager_tail = tail;
            out_state->duplicate_manager_tail_size = tail_size;
            out_state->has_duplicate_manager_section = 1;
        } else if (result != NMO_ERR_NOT_FOUND) {
            nmo_array_dispose(&inactive_guids);
            return result;
        }
        NMO_RETURN_IF_ERROR(nmo_array_swap(
            &out_state->inactive_manager_guids, &inactive_guids));
        nmo_array_dispose(&inactive_guids);
        out_state->has_inactive_manager_section = 1;
    } else if (result != NMO_ERR_NOT_FOUND) return result;

    NMO_RETURN_OK();
}

nmo_status_t nmo_level_deserialize(
    void *instance,
    nmo_chunk_t *chunk,
    const nmo_type_descriptor_t *type,
    void *context)
{
    nmo_level_state_t *out_state = (nmo_level_state_t *)instance;
    if (out_state == NULL || chunk == NULL) return NMO_ERR_INVALID_ARGUMENT;
    nmo_level_state_t decoded;
    nmo_status_t result = nmo_level_init_staged_state(&decoded, out_state);
    if (result != NMO_OK) return result;
    result = nmo_level_deserialize_internal(
        &decoded, chunk, type, context);
    if (result != NMO_OK) {
        nmo_level_dispose_state_arrays(&decoded);
        return result;
    }
    nmo_level_dispose_state_arrays(out_state);
    *out_state = decoded;
    return NMO_OK;
}

/* =============================================================================
 * CKLevel SERIALIZATION
 * ============================================================================= */

/**
 * @brief Serialize CKLevel state to chunk
 * 
 * Implements the symmetric write operation for CKLevel::Save.
 * Writes scene list, current scene, level scene chunk, and manager state.
 * 
 * Reference: reference/src/CKLevel.cpp:346-403
 * 
 * @param chunk Chunk to write to
 * @param state Input state structure
 * @return Result indicating success or error
 */
static nmo_status_t nmo_level_serialize_internal(
    const void *instance,
    nmo_chunk_t *out_chunk,
    const nmo_type_descriptor_t *type,
    void *context)
{
    (void)type;
    const nmo_level_state_t *in_state = (const nmo_level_state_t *)instance;

    if (in_state == NULL || out_chunk == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments to nmo_level_serialize");
    }
    NMO_RETURN_IF_ERROR(nmo_level_validate(in_state, type, context));

    /* Write base class (CKBeObject) data */
    nmo_status_t result = nmo_beobject_serialize(&in_state->base, out_chunk, NULL, context);
    if (result != NMO_OK) return result;

    const bool is_file = nmo_object_serialize_is_file(out_chunk, context);
    if (!is_file) {
        NMO_RETURN_OK();
    }

    /* Section 1: LEVELDEFAULTDATA */
    result = nmo_chunk_write_identifier(out_chunk, CK_STATESAVE_LEVELDEFAULTDATA);
    if (result != NMO_OK) return result;

    /* 1) Legacy CKObjectArray */
    result = nmo_chunk_write_object_sequence_start(
        out_chunk, in_state->legacy_object_ids.count);
    if (result != NMO_OK) return result;
    const nmo_ref_t *legacy_object_ids = NMO_ARRAY_DATA(
        nmo_ref_t, &in_state->legacy_object_ids);
    for (size_t i = 0; i < in_state->legacy_object_ids.count; ++i) {
        NMO_RETURN_IF_ERROR(nmo_ref_write_sequence_item(
            out_chunk, &legacy_object_ids[i]));
    }

    /* 2) Legacy XObjectPointerArray */
    result = nmo_chunk_write_object_sequence_start(
        out_chunk, in_state->legacy_pointer_ids.count);
    if (result != NMO_OK) return result;
    const nmo_ref_t *legacy_pointer_ids = NMO_ARRAY_DATA(
        nmo_ref_t, &in_state->legacy_pointer_ids);
    for (size_t i = 0; i < in_state->legacy_pointer_ids.count; ++i) {
        NMO_RETURN_IF_ERROR(nmo_ref_write_sequence_item(
            out_chunk, &legacy_pointer_ids[i]));
    }

    /* 3) Scene list */
    result = nmo_chunk_write_object_sequence_start(out_chunk, in_state->scene_ids.count);
    if (result != NMO_OK) return result;

    const nmo_ref_t *scene_ids = NMO_ARRAY_DATA(nmo_ref_t, &in_state->scene_ids);
    for (uint32_t i = 0; i < in_state->scene_ids.count; i++) {
        result = nmo_ref_write_sequence_item(out_chunk, &scene_ids[i]);
        if (result != NMO_OK) return result;
    }

    /* Section 2: LEVELSCENE */
    result = nmo_chunk_write_identifier(out_chunk, CK_STATESAVE_LEVELSCENE);
    if (result != NMO_OK) return result;

    result = nmo_ref_write(out_chunk, &in_state->current_scene);
    if (result != NMO_OK) return result;

    result = nmo_ref_write(out_chunk, &in_state->level_scene);
    if (result != NMO_OK) return result;

    /* Write level scene sub-chunk (may be NULL) */
    result = nmo_level_write_scene(
        in_state, out_chunk, nmo_serialize_context_get_arena(context));
    if (result != NMO_OK) return result;

    /* Section 3: LEVELINACTIVEMAN (optional) */
    const bool write_inactive_manager_section =
        (in_state->has_inactive_manager_section != 0) ||
        (in_state->inactive_manager_guids.count > 0 && in_state->inactive_manager_guids.data) ||
        (in_state->duplicate_manager_names.count > 0 && in_state->duplicate_manager_names.data) ||
        in_state->duplicate_manager_tail_size > 0u;

    if (write_inactive_manager_section) {
        result = nmo_chunk_write_identifier(out_chunk, CK_STATESAVE_LEVELINACTIVEMAN);
        if (result != NMO_OK) return result;

        const nmo_guid_t *inactive_guids = NMO_ARRAY_DATA(nmo_guid_t, &in_state->inactive_manager_guids);
        for (size_t i = 0; i < in_state->inactive_manager_guids.count; ++i) {
            result = nmo_chunk_write_guid(out_chunk, inactive_guids[i]);
            if (result != NMO_OK) return result;
        }

        const bool write_duplicate_manager_section =
            in_state->has_duplicate_manager_section ||
            (in_state->duplicate_manager_names.count > 0 &&
             in_state->duplicate_manager_names.data) ||
            in_state->duplicate_manager_tail_size > 0u;
        if (write_duplicate_manager_section) {
            /* Section 4: LEVELDUPLICATEMAN (optional) */
            result = nmo_chunk_write_identifier(
                out_chunk, CK_STATESAVE_LEVELDUPLICATEMAN);
            if (result != NMO_OK) return result;

            if (in_state->duplicate_manager_names.count > 0 && in_state->duplicate_manager_names.data) {
                const char *const *dup_names = NMO_ARRAY_DATA(const char *, &in_state->duplicate_manager_names);
                for (size_t i = 0;
                     i < in_state->duplicate_manager_names.count;
                     ++i) {
                    result = nmo_chunk_write_string(out_chunk, dup_names[i]);
                    if (result != NMO_OK) return result;
                }
            }

            /* Write NULL terminator */
            result = nmo_chunk_write_string(out_chunk, NULL);
            if (result != NMO_OK) return result;

            result = nmo_chunk_write_buffer_no_size(
                out_chunk, in_state->duplicate_manager_tail,
                in_state->duplicate_manager_tail_size);
            if (result != NMO_OK) return result;
        }
    }

    NMO_RETURN_OK();
}

NMO_DEFINE_OBJECT_STAGED_SERIALIZE(nmo_level)

static nmo_status_t nmo_level_validate(
    const void *instance,
    const nmo_type_descriptor_t *type,
    void *context)
{
    (void)type;
    const nmo_level_state_t *s = instance;
    if (s == NULL) return NMO_ERR_INVALID_ARGUMENT;
    NMO_RETURN_IF_ERROR(nmo_beobject_vtable.validate(
        &s->base, NULL, context));
    if (s->has_inactive_manager_section > 1u ||
        s->has_duplicate_manager_section > 1u ||
        (s->has_duplicate_manager_section &&
         !s->has_inactive_manager_section)) {
        return NMO_ERR_VALIDATION_FAILED;
    }
    NMO_VALIDATE_COUNT(
        s->legacy_object_ids.data, s->legacy_object_ids.count,
        "legacy_object_ids");
    if (s->legacy_object_ids.element_size != sizeof(nmo_ref_t) ||
        s->legacy_object_ids.count > INT32_MAX) {
        return NMO_ERR_VALIDATION_FAILED;
    }
    NMO_VALIDATE_COUNT(
        s->legacy_pointer_ids.data, s->legacy_pointer_ids.count,
        "legacy_pointer_ids");
    if (s->legacy_pointer_ids.element_size != sizeof(nmo_ref_t) ||
        s->legacy_pointer_ids.count > INT32_MAX) {
        return NMO_ERR_VALIDATION_FAILED;
    }
    NMO_VALIDATE_COUNT(s->scene_ids.data, s->scene_ids.count, "scene_ids");
    if (s->scene_ids.element_size != sizeof(nmo_ref_t) ||
        s->scene_ids.count > INT32_MAX) {
        return NMO_ERR_VALIDATION_FAILED;
    }
    NMO_VALIDATE_COUNT(s->inactive_manager_guids.data, s->inactive_manager_guids.count,
                       "inactive_manager_guids");
    if (s->inactive_manager_guids.element_size != sizeof(nmo_guid_t)) {
        return NMO_ERR_VALIDATION_FAILED;
    }
    NMO_VALIDATE_COUNT(s->duplicate_manager_names.data, s->duplicate_manager_names.count,
                       "duplicate_manager_names");
    if (s->duplicate_manager_names.element_size != sizeof(char *)) {
        return NMO_ERR_VALIDATION_FAILED;
    }
    const char *const *duplicate_names = NMO_ARRAY_DATA(
        const char *, &s->duplicate_manager_names);
    for (size_t i = 0; i < s->duplicate_manager_names.count; ++i) {
        if (duplicate_names[i] == NULL) {
            return NMO_ERR_VALIDATION_FAILED;
        }
    }
    NMO_VALIDATE_BYTES(
        s->duplicate_manager_tail, s->duplicate_manager_tail_size,
        "duplicate_manager_tail");
    if ((s->duplicate_manager_tail_size & 3u) != 0u) {
        return NMO_ERR_VALIDATION_FAILED;
    }
    NMO_RETURN_OK();
}

nmo_status_t nmo_level_remap_dependencies(
    void *instance,
    const nmo_type_descriptor_t *type,
    void *context)
{
    (void)type;

    if (!instance) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Invalid arguments to nmo_level_remap_dependencies");
    }

    nmo_level_state_t *state = (nmo_level_state_t *)instance;
    (void)context;

    if (state->scene_ids.count > 0 && state->scene_ids.data == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Level scene_ids missing");
    }

    /* Keep unresolved scene references and original ordering intact. */
    return nmo_level_validate(state, NULL, NULL);
}

NMO_DEFINE_OBJECT_PREPARE_VIA_VALIDATE(nmo_level)

static nmo_status_t nmo_level_pre_delete(
    void *instance,
    const nmo_type_descriptor_t *type,
    void *context)
{
    (void)type;
    (void)context;
    if (instance == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Invalid arguments to nmo_level_pre_delete");
    }
    nmo_level_state_t *state = (nmo_level_state_t *)instance;
    state->legacy_object_ids.count = 0;
    state->legacy_pointer_ids.count = 0;
    state->scene_ids.count = 0;
    state->current_scene = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
    state->level_scene = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
    state->level_scene_chunk = NULL;
    state->level_scene_id_positions = NULL;
    state->level_scene_id_count = 0;
    state->inactive_manager_guids.count = 0;
    state->duplicate_manager_names.count = 0;
    state->duplicate_manager_tail = NULL;
    state->duplicate_manager_tail_size = 0;
    state->has_inactive_manager_section = 0;
    state->has_duplicate_manager_section = 0;
    NMO_RETURN_OK();
}

/* ============================================================================
 * Vtable + registration
 * ============================================================================ */

static const nmo_object_serialize_pass_t nmo_level_compare_pass = {
    .class_id = NMO_CID_LEVEL,
    .data_version = 7,
    .chunk_options = NMO_CHUNK_OPTION_FILE,
};

static bool nmo_level_equals(const void *a, const void *b)
{
    return nmo_object_serialized_state_equals(
        a, b, nmo_level_serialize, &nmo_level_compare_pass, 1, 4096);
}

static uint32_t nmo_level_hash(const void *instance)
{
    return nmo_object_serialized_state_hash(
        instance, nmo_level_serialize, &nmo_level_compare_pass, 1, 4096);
}

nmo_type_vtable_t nmo_level_vtable = {
    .prepare_dependencies = nmo_level_prepare_dependencies,
    .remap_dependencies = nmo_level_remap_dependencies,
    .pre_delete = nmo_level_pre_delete,
    .post_delete = nmo_object_post_delete_noop,
    NMO_OBJECT_VTABLE(
        nmo_level_create,
        nmo_level_destroy,
        nmo_level_serialize,
        nmo_level_deserialize,
        nmo_level_copy,
        nmo_level_validate,
        nmo_level_equals,
        nmo_level_hash)
};

NMO_DEFINE_OBJECT_REGISTRATION_RUNTIME_FIELDS(
    nmo_register_level_type,
    CKPGUID_LEVEL,
    "CKLevel",
    NMO_CID_LEVEL,
    CKPGUID_BEOBJECT,
    nmo_level_state_t,
    &nmo_level_vtable,
    nmo_level_fields)






