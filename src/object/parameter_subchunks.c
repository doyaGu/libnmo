/**
 * @file parameter_subchunks.c
 * @brief Codecs and sub-chunk lifecycle helpers for CKParameter payloads
 *
 * Keeps CKPGUID_OBJECTARRAY, CKPGUID_2DCURVE, and CKStructSaver sub-chunk
 * encoding, decoding, ID remapping, and file-mode conversion in the object
 * layer, shared across schema serialization, document copy, and engine export.
 */

#include "parameter_subchunks_internal.h"
#include "object/builtin/nmo_parameterout_schemas.h"
#include "object/builtin/nmo_parameterlocal_schemas.h"
#include "object/nmo_class_ids.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_param_guids.h"
#include "core/nmo_arena.h"
#include "core/nmo_utils.h"
#include "format/nmo_chunk.h"
#include "format/nmo_chunk_api.h"
#include "format/nmo_chunk_context.h"
#include "format/nmo_id_remap.h"

#include <stdalign.h>
#include <string.h>

#define PARAMETER_SUBCHUNK_MAX_DEPTH 16u
#define PARAMETER_LIST_SEQUENCE_MARKER 0xFFFFFFFFu

nmo_parameter_state_t *nmo_parameter_state_from_raw(
    nmo_class_id_t class_id,
    void *raw_state)
{
    if (raw_state == NULL) {
        return NULL;
    }
    if (class_id == NMO_CID_PARAMETER) {
        return (nmo_parameter_state_t *)raw_state;
    }
    if (class_id == NMO_CID_PARAMETEROUT) {
        return &((nmo_parameterout_state_t *)raw_state)->base;
    }
    if (class_id == NMO_CID_PARAMETERLOCAL) {
        return &((nmo_parameterlocal_state_t *)raw_state)->base;
    }
    return NULL;
}

static void parameter_assign_subchunk(
    nmo_parameter_state_t *state,
    nmo_guid_t type_guid,
    nmo_chunk_t *subchunk)
{
    state->type_guid = type_guid;
    state->mode = CKPARAM_MODE_SUBCHUNK;
    state->has_state = true;
    state->subchunk = subchunk;
    state->object_ref = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
    state->manager_guid = NMO_GUID_NULL;
    state->manager_value = 0u;
    nmo_array_clear(&state->buffer_data);
}

static nmo_status_t parameter_convert_subchunk(
    nmo_guid_t type_guid,
    const nmo_chunk_t *src,
    nmo_parameter_id_map_fn id_map,
    void *id_map_user,
    const nmo_chunk_file_context_t *out_file_ctx,
    nmo_arena_t *out_arena,
    nmo_arena_t *temp_arena,
    uint32_t depth,
    nmo_chunk_t **out_sub);

static nmo_status_t parameter_build_object_array_chunk(
    nmo_arena_t *arena,
    nmo_class_id_t class_id,
    uint32_t data_version,
    const nmo_chunk_file_context_t *file_ctx,
    const nmo_object_id_t *ids,
    size_t count,
    nmo_chunk_t **out_chunk)
{
    nmo_chunk_t *sub = nmo_chunk_create(arena);
    if (sub == NULL) {
        return NMO_ERR_NOMEM;
    }
    sub->class_id = class_id;
    sub->data_version = data_version;
    if (file_ctx != NULL) {
        nmo_chunk_set_file_context(sub, file_ctx);
    }

    nmo_status_t result = nmo_chunk_start_write(sub);
    if (result != NMO_OK) goto fail;
    result = nmo_chunk_write_identifier(sub, CK_PARAM_OBJARRAY_ID);
    if (result != NMO_OK) goto fail;
    result = nmo_chunk_write_object_id_array(sub, ids, count);
    if (result != NMO_OK) goto fail;

    nmo_chunk_close(sub);
    nmo_chunk_clear_file_context_recursive(sub);
    *out_chunk = sub;
    return NMO_OK;

fail:
    nmo_chunk_clear_file_context_recursive(sub);
    nmo_chunk_destroy(sub);
    return result;
}

static nmo_status_t parameter_write_struct_member(
    nmo_chunk_t *member_chunk,
    const nmo_chunk_file_context_t *file_ctx,
    nmo_arena_t *out_arena,
    nmo_arena_t *temp_arena,
    uint32_t depth,
    const nmo_parameter_struct_member_t *member)
{
    if (file_ctx != NULL) {
        nmo_chunk_set_file_context(member_chunk, file_ctx);
    }

    nmo_status_t result = nmo_chunk_start_write(member_chunk);
    if (result != NMO_OK) goto fail;
    result = nmo_chunk_write_identifier(member_chunk, CK_PARAM_IDENTIFIER);
    if (result != NMO_OK) goto fail;
    result = nmo_chunk_write_guid(member_chunk, member->type_guid);
    if (result != NMO_OK) goto fail;

    switch (member->mode) {
    case CKPARAM_MODE_OBJECT:
        result = nmo_chunk_write_dword(member_chunk, 2u);
        if (result != NMO_OK) goto fail;
        result = nmo_chunk_write_object_id(member_chunk, member->object_id);
        if (result != NMO_OK) goto fail;
        break;

    case CKPARAM_MODE_BUFFER:
        if (member->buffer_size > 0u && member->buffer_data == NULL) {
            result = NMO_ERR_INVALID_ARGUMENT;
            goto fail;
        }
        result = nmo_chunk_write_dword(member_chunk, 1u);
        if (result != NMO_OK) goto fail;
        if (nmo_guid_equals(member->type_guid, CKPGUID_PARAMETERTYPE)) {
            if (member->buffer_size != 0u &&
                member->buffer_size != sizeof(nmo_guid_t)) {
                result = NMO_ERR_INVALID_ARGUMENT;
                goto fail;
            }
            nmo_guid_t param_guid = NMO_GUID_NULL;
            if (member->buffer_size == sizeof(nmo_guid_t) &&
                member->buffer_data != NULL) {
                memcpy(&param_guid, member->buffer_data, sizeof(param_guid));
            }
            result = nmo_chunk_write_guid(member_chunk, param_guid);
            if (result != NMO_OK) goto fail;
        } else {
            result = nmo_chunk_write_buffer(
                member_chunk, member->buffer_data, member->buffer_size);
            if (result != NMO_OK) goto fail;
        }
        break;

    case CKPARAM_MODE_NONE:
        result = nmo_chunk_write_dword(member_chunk, 3u);
        if (result != NMO_OK) goto fail;
        break;

    case CKPARAM_MODE_MANAGER:
        if (member->manager_guid.d1 <= CKPARAM_MODE_NONE) {
            result = NMO_ERR_INVALID_ARGUMENT;
            goto fail;
        }
        result = nmo_chunk_write_manager_int(
            member_chunk, member->manager_guid, member->manager_value);
        if (result != NMO_OK) goto fail;
        break;

    case CKPARAM_MODE_SUBCHUNK: {
        nmo_chunk_t *nested = NULL;
        if (member->subchunk != NULL) {
            result = parameter_convert_subchunk(
                member->type_guid,
                member->subchunk,
                NULL,
                NULL,
                file_ctx,
                out_arena,
                temp_arena,
                depth + 1u,
                &nested);
            if (result != NMO_OK) goto fail;
        }
        result = nmo_chunk_write_dword(member_chunk, 0u);
        if (result != NMO_OK) goto fail;
        result = nmo_chunk_write_sub_chunk(member_chunk, nested);
        if (result != NMO_OK) goto fail;
        break;
    }

    default:
        result = NMO_ERR_INVALID_ARGUMENT;
        goto fail;
    }

    nmo_chunk_close(member_chunk);
    nmo_chunk_clear_file_context_recursive(member_chunk);
    return NMO_OK;

fail:
    nmo_chunk_clear_file_context_recursive(member_chunk);
    return result;
}

static nmo_status_t parameter_build_struct_chunk(
    nmo_arena_t *arena,
    nmo_arena_t *temp_arena,
    nmo_class_id_t class_id,
    uint32_t data_version,
    const nmo_chunk_file_context_t *file_ctx,
    const nmo_parameter_struct_member_t *members,
    size_t member_count,
    uint32_t depth,
    nmo_chunk_t **out_chunk)
{
    if (depth >= PARAMETER_SUBCHUNK_MAX_DEPTH) {
        return NMO_ERR_CORRUPT;
    }
    nmo_chunk_t *struct_chunk = nmo_chunk_create(arena);
    if (struct_chunk == NULL) {
        return NMO_ERR_NOMEM;
    }
    struct_chunk->class_id = class_id;
    struct_chunk->data_version = data_version;
    if (file_ctx != NULL) {
        nmo_chunk_set_file_context(struct_chunk, file_ctx);
    }

    nmo_status_t result = nmo_chunk_start_write(struct_chunk);
    if (result != NMO_OK) goto fail;
    result = nmo_chunk_write_identifier(struct_chunk, CK_PARAM_STRUCT_ID);
    if (result != NMO_OK) goto fail;
    result = nmo_chunk_write_int(struct_chunk, (int32_t)member_count);
    if (result != NMO_OK) goto fail;

    for (size_t i = 0u; i < member_count; ++i) {
        nmo_chunk_t *member_chunk = nmo_chunk_create(arena);
        if (member_chunk == NULL) {
            result = NMO_ERR_NOMEM;
            goto fail;
        }
        result = parameter_write_struct_member(
            member_chunk, file_ctx, arena, temp_arena, depth, &members[i]);
        if (result != NMO_OK) {
            nmo_chunk_destroy(member_chunk);
            goto fail;
        }
        /* Pre-converted FILE_KEPT nested subchunks keep their own file_flag;
           if file_ctx != NULL and this member had no nested FILE_KEPT, mark it file. */
        if (file_ctx != NULL) {
            nmo_chunk_set_file_context(member_chunk, file_ctx);
        }
        result = nmo_chunk_write_sub_chunk(struct_chunk, member_chunk);
        nmo_chunk_clear_file_context_recursive(member_chunk);
        if (result != NMO_OK) {
            nmo_chunk_destroy(member_chunk);
            goto fail;
        }
    }

    nmo_chunk_close(struct_chunk);
    nmo_chunk_clear_file_context_recursive(struct_chunk);
    *out_chunk = struct_chunk;
    return NMO_OK;

fail:
    nmo_chunk_clear_file_context_recursive(struct_chunk);
    nmo_chunk_destroy(struct_chunk);
    return result;
}

static nmo_status_t parameter_read_struct_member(
    nmo_chunk_t *src_member,
    nmo_arena_t *arena,
    nmo_parameter_struct_member_t *out_member)
{
    memset(out_member, 0, sizeof(*out_member));
    nmo_status_t result = nmo_chunk_start_read(src_member);
    if (result != NMO_OK) return result;
    result = nmo_chunk_seek_identifier(src_member, CK_PARAM_IDENTIFIER);
    if (result != NMO_OK) return result;

    result = nmo_chunk_read_guid(src_member, &out_member->type_guid);
    if (result != NMO_OK) return result;

    uint32_t member_state = 0u;
    result = nmo_chunk_read_dword(src_member, &member_state);
    if (result != NMO_OK) return result;

    if (member_state == 2u) {
        out_member->mode = CKPARAM_MODE_OBJECT;
        return nmo_chunk_read_object_id(src_member, &out_member->object_id);
    }
    if (member_state == 1u) {
        out_member->mode = CKPARAM_MODE_BUFFER;
        if (nmo_guid_equals(out_member->type_guid, CKPGUID_PARAMETERTYPE)) {
            nmo_guid_t param_guid = NMO_GUID_NULL;
            result = nmo_chunk_read_guid(src_member, &param_guid);
            if (result != NMO_OK) return result;
            void *copy = nmo_arena_alloc(
                arena, sizeof(param_guid), alignof(nmo_guid_t));
            if (copy == NULL) return NMO_ERR_NOMEM;
            memcpy(copy, &param_guid, sizeof(param_guid));
            out_member->buffer_data = copy;
            out_member->buffer_size = sizeof(param_guid);
            return NMO_OK;
        }
        void *buf_ptr = NULL;
        result = nmo_chunk_read_buffer(
            src_member, &buf_ptr, &out_member->buffer_size);
        out_member->buffer_data = buf_ptr;
        return result;
    }
    if (member_state == 3u) {
        out_member->mode = CKPARAM_MODE_NONE;
        return NMO_OK;
    }
    if (member_state == 0u) {
        nmo_chunk_t *nested = NULL;
        result = nmo_chunk_read_sub_chunk(src_member, &nested);
        if (result != NMO_OK) return result;
        out_member->mode = CKPARAM_MODE_SUBCHUNK;
        out_member->subchunk = nested;
        return NMO_OK;
    }

    uint32_t manager_d2 = 0u;
    uint32_t manager_value = 0u;
    result = nmo_chunk_read_dword(src_member, &manager_d2);
    if (result != NMO_OK) return result;
    result = nmo_chunk_read_dword(src_member, &manager_value);
    if (result != NMO_OK) return result;

    out_member->mode = CKPARAM_MODE_MANAGER;
    out_member->manager_guid.d1 = member_state;
    out_member->manager_guid.d2 = manager_d2;
    out_member->manager_value = manager_value;
    return NMO_OK;
}

static nmo_status_t parameter_decode_struct_members(
    nmo_chunk_t *clone,
    nmo_arena_t *arena,
    nmo_parameter_struct_member_t **out_members,
    size_t *out_count)
{
    int32_t member_count = 0;
    nmo_status_t result = nmo_chunk_read_int(clone, &member_count);
    if (result != NMO_OK) return result;
    if (member_count < 0) return NMO_ERR_INVALID_FORMAT;

    nmo_parameter_struct_member_t *members = NULL;
    if (member_count > 0) {
        size_t bytes = 0u;
        if (!nmo_safe_mul_size((size_t)member_count, sizeof(*members), &bytes)) {
            return NMO_ERR_LIMIT_EXCEEDED;
        }
        members = (nmo_parameter_struct_member_t *)nmo_arena_alloc(
            arena, bytes, alignof(nmo_parameter_struct_member_t));
        if (members == NULL) return NMO_ERR_NOMEM;
    }

    for (int32_t i = 0; i < member_count; ++i) {
        nmo_chunk_t *src_member = NULL;
        result = nmo_chunk_read_sub_chunk(clone, &src_member);
        if (result != NMO_OK) return result;
        if (src_member == NULL) return NMO_ERR_INVALID_FORMAT;

        result = parameter_read_struct_member(src_member, arena, &members[i]);
        if (result != NMO_OK) return result;
    }

    *out_members = members;
    *out_count = (size_t)member_count;
    return NMO_OK;
}

typedef struct parameter_embedded_subchunk {
    uint32_t child_chunk_version;
    uint32_t data_size;
    uint32_t file_flag;
    uint32_t id_count;
    uint32_t chunk_ref_count;
    size_t data_start;
    size_t ids_start;
    size_t refs_start;
} parameter_embedded_subchunk_t;

static nmo_status_t parameter_parse_embedded_subchunk(
    const uint32_t *parent_data,
    size_t parent_dwords,
    size_t header_pos,
    uint32_t parent_chunk_version,
    parameter_embedded_subchunk_t *out_view,
    bool *out_skip)
{
    *out_skip = false;
    if (header_pos >= parent_dwords) {
        return NMO_ERR_CORRUPT;
    }
    const uint32_t total_size = parent_data[header_pos];
    if (total_size == 0u) {
        *out_skip = true;
        return NMO_OK;
    }
    if (total_size > parent_dwords - header_pos - 1u) {
        return NMO_ERR_CORRUPT;
    }
    /* Skip old compact embedded sub-chunks (no ID/chunk_ref tables), matching chunk_remap.c. */
    if (total_size >= 4u && parent_data[header_pos + 2u] == total_size - 4u) {
        *out_skip = true;
        return NMO_OK;
    }
    const size_t header_dwords = parent_chunk_version > NMO_CHUNK_VERSION1 ? 8u : 7u;
    const size_t header_body = header_dwords - 1u;
    if (total_size < header_body) {
        return NMO_ERR_CORRUPT;
    }
    const uint32_t child_chunk_version = (parent_data[header_pos + 2u] >> 16) & 0xFFFFu;
    const uint32_t data_size = parent_data[header_pos + 3u];
    const uint32_t file_flag = parent_data[header_pos + 4u];
    const uint32_t id_count = parent_data[header_pos + 5u];
    const uint32_t chunk_ref_count = parent_data[header_pos + 6u];
    const uint32_t manager_count =
        parent_chunk_version > NMO_CHUNK_VERSION1 ? parent_data[header_pos + 7u] : 0u;
    if (data_size > total_size - header_body ||
        id_count > total_size - header_body - data_size ||
        chunk_ref_count > total_size - header_body - data_size - id_count ||
        manager_count > total_size - header_body - data_size - id_count - chunk_ref_count) {
        return NMO_ERR_CORRUPT;
    }
    const size_t data_start = header_pos + header_dwords;
    const size_t ids_start = data_start + data_size;
    *out_view = (parameter_embedded_subchunk_t){
        .child_chunk_version = child_chunk_version,
        .data_size = data_size,
        .file_flag = file_flag,
        .id_count = id_count,
        .chunk_ref_count = chunk_ref_count,
        .data_start = data_start,
        .ids_start = ids_start,
        .refs_start = ids_start + id_count,
    };
    return NMO_OK;
}

static nmo_status_t parameter_record_remap_entry(
    nmo_object_id_t raw,
    bool is_file_mode,
    const nmo_id_remap_t *file_to_runtime,
    nmo_parameter_id_map_fn id_map,
    void *id_map_user,
    nmo_id_remap_t *out_table)
{
    if ((is_file_mode && raw == NMO_OBJECT_ID_INVALID) ||
        (!is_file_mode && raw == NMO_OBJECT_ID_NONE)) {
        return NMO_OK;
    }
    nmo_object_id_t existing = NMO_OBJECT_ID_NONE;
    if (nmo_id_remap_lookup_id(out_table, raw, &existing) == NMO_OK) {
        return NMO_OK;
    }
    nmo_object_id_t rt = raw;
    if (is_file_mode) {
        rt = NMO_OBJECT_ID_NONE;
        if (file_to_runtime != NULL &&
            nmo_id_remap_lookup_id(file_to_runtime, raw, &rt) != NMO_OK) {
            rt = NMO_OBJECT_ID_NONE;
        }
    }
    const nmo_object_id_t mapped =
        (id_map != NULL && rt != NMO_OBJECT_ID_NONE) ? id_map(id_map_user, rt) : rt;
    return nmo_id_remap_add(out_table, raw, mapped);
}

static nmo_status_t parameter_collect_id_range(
    const uint32_t *data,
    size_t data_count,
    const uint32_t *ids,
    size_t id_count,
    bool is_file_mode,
    const nmo_id_remap_t *file_to_runtime,
    nmo_parameter_id_map_fn id_map,
    void *id_map_user,
    nmo_id_remap_t *out_table)
{
    for (size_t i = 0u; i < id_count; ++i) {
        const uint32_t entry = ids[i];
        if (entry == PARAMETER_LIST_SEQUENCE_MARKER) {
            if (i + 1u >= id_count) {
                return NMO_ERR_CORRUPT;
            }
            const size_t seq_pos = (size_t)ids[++i];
            if (seq_pos >= data_count) {
                return NMO_ERR_CORRUPT;
            }
            const uint32_t seq_count = data[seq_pos];
            const size_t seq_start = seq_pos + 1u;
            if ((size_t)seq_count > data_count - seq_start) {
                return NMO_ERR_CORRUPT;
            }
            for (uint32_t k = 0u; k < seq_count; ++k) {
                NMO_RETURN_IF_ERROR(parameter_record_remap_entry(
                    (nmo_object_id_t)data[seq_start + k],
                    is_file_mode, file_to_runtime, id_map, id_map_user, out_table));
            }
            continue;
        }
        if ((size_t)entry >= data_count) {
            return NMO_ERR_CORRUPT;
        }
        NMO_RETURN_IF_ERROR(parameter_record_remap_entry(
            (nmo_object_id_t)data[entry],
            is_file_mode, file_to_runtime, id_map, id_map_user, out_table));
    }
    return NMO_OK;
}

static nmo_status_t parameter_collect_chunk_remap(
    const uint32_t *parent_data,
    size_t parent_dwords,
    size_t header_pos,
    uint32_t parent_chunk_version,
    const nmo_id_remap_t *file_to_runtime,
    nmo_parameter_id_map_fn id_map,
    void *id_map_user,
    nmo_id_remap_t *file_table,
    nmo_id_remap_t *object_table,
    uint32_t depth)
{
    if (depth >= PARAMETER_SUBCHUNK_MAX_DEPTH) {
        return NMO_ERR_CORRUPT;
    }
    parameter_embedded_subchunk_t view;
    bool skip = false;
    NMO_RETURN_IF_ERROR(parameter_parse_embedded_subchunk(
        parent_data, parent_dwords, header_pos, parent_chunk_version, &view, &skip));
    if (skip) {
        return NMO_OK;
    }

    if (view.id_count > 0u) {
        NMO_RETURN_IF_ERROR(parameter_collect_id_range(
            &parent_data[view.data_start], view.data_size,
            &parent_data[view.ids_start], view.id_count,
            view.file_flag == 1u, file_to_runtime, id_map, id_map_user,
            view.file_flag == 1u ? file_table : object_table));
    }

    for (size_t i = 0u; i < (size_t)view.chunk_ref_count; ++i) {
        const uint32_t entry = parent_data[view.refs_start + i];
        if (entry == PARAMETER_LIST_SEQUENCE_MARKER) {
            if (i + 1u >= (size_t)view.chunk_ref_count) {
                return NMO_ERR_CORRUPT;
            }
            const uint32_t seq_pos = parent_data[view.refs_start + (++i)];
            const size_t seq_abs = view.data_start + (size_t)seq_pos;
            if (seq_abs >= view.ids_start) {
                return NMO_ERR_CORRUPT;
            }
            const uint32_t seq_count = parent_data[seq_abs];
            size_t cursor = seq_abs + 1u;
            for (uint32_t s = 0u; s < seq_count; ++s) {
                if (cursor >= view.ids_start) {
                    return NMO_ERR_CORRUPT;
                }
                const uint32_t payload = parent_data[cursor];
                NMO_RETURN_IF_ERROR(parameter_collect_chunk_remap(
                    parent_data, view.ids_start, cursor, view.child_chunk_version,
                    file_to_runtime, id_map, id_map_user,
                    file_table, object_table, depth + 1u));
                cursor += 1u + (size_t)payload;
            }
            continue;
        }
        NMO_RETURN_IF_ERROR(parameter_collect_chunk_remap(
            parent_data, view.ids_start, view.data_start + (size_t)entry,
            view.child_chunk_version, file_to_runtime, id_map, id_map_user,
            file_table, object_table, depth + 1u));
    }
    return NMO_OK;
}

static nmo_status_t parameter_mark_embedded_file_flags(
    uint32_t *parent_data,
    size_t parent_dwords,
    size_t header_pos,
    uint32_t parent_chunk_version,
    uint32_t file_flag_value,
    uint32_t depth)
{
    if (depth >= PARAMETER_SUBCHUNK_MAX_DEPTH) {
        return NMO_ERR_CORRUPT;
    }
    parameter_embedded_subchunk_t view;
    bool skip = false;
    NMO_RETURN_IF_ERROR(parameter_parse_embedded_subchunk(
        parent_data, parent_dwords, header_pos, parent_chunk_version, &view, &skip));
    if (skip) {
        return NMO_OK;
    }

    parent_data[header_pos + 4u] = file_flag_value;

    for (size_t i = 0u; i < (size_t)view.chunk_ref_count; ++i) {
        const uint32_t entry = parent_data[view.refs_start + i];
        if (entry == PARAMETER_LIST_SEQUENCE_MARKER) {
            if (i + 1u >= (size_t)view.chunk_ref_count) {
                return NMO_ERR_CORRUPT;
            }
            const uint32_t seq_pos = parent_data[view.refs_start + (++i)];
            const size_t seq_abs = view.data_start + (size_t)seq_pos;
            if (seq_abs >= view.ids_start) {
                return NMO_ERR_CORRUPT;
            }
            const uint32_t seq_count = parent_data[seq_abs];
            size_t cursor = seq_abs + 1u;
            for (uint32_t s = 0u; s < seq_count; ++s) {
                if (cursor >= view.ids_start) {
                    return NMO_ERR_CORRUPT;
                }
                const uint32_t payload = parent_data[cursor];
                NMO_RETURN_IF_ERROR(parameter_mark_embedded_file_flags(
                    parent_data, view.ids_start, cursor, view.child_chunk_version,
                    file_flag_value, depth + 1u));
                cursor += 1u + (size_t)payload;
            }
            continue;
        }
        NMO_RETURN_IF_ERROR(parameter_mark_embedded_file_flags(
            parent_data, view.ids_start, view.data_start + (size_t)entry,
            view.child_chunk_version, file_flag_value, depth + 1u));
    }
    return NMO_OK;
}

static nmo_status_t parameter_mark_chunk_tree_file_flags(
    nmo_chunk_t *chunk,
    uint32_t file_flag_value)
{
    if (chunk->chunk_refs.count == 0u || chunk->data.count == 0u) {
        return NMO_OK;
    }
    uint32_t *data = (uint32_t *)chunk->data.data;
    const uint32_t *refs = (const uint32_t *)chunk->chunk_refs.data;
    for (size_t i = 0u; i < chunk->chunk_refs.count; ++i) {
        const uint32_t entry = refs[i];
        if (entry == PARAMETER_LIST_SEQUENCE_MARKER) {
            if (i + 1u >= chunk->chunk_refs.count) {
                return NMO_ERR_CORRUPT;
            }
            const size_t seq_abs = (size_t)refs[++i];
            if (seq_abs >= chunk->data.count) {
                return NMO_ERR_CORRUPT;
            }
            const uint32_t seq_count = data[seq_abs];
            size_t cursor = seq_abs + 1u;
            for (uint32_t s = 0u; s < seq_count; ++s) {
                if (cursor >= chunk->data.count) {
                    return NMO_ERR_CORRUPT;
                }
                const uint32_t payload = data[cursor];
                NMO_RETURN_IF_ERROR(parameter_mark_embedded_file_flags(
                    data, chunk->data.count, cursor, chunk->chunk_version,
                    file_flag_value, 1u));
                cursor += 1u + (size_t)payload;
            }
            continue;
        }
        NMO_RETURN_IF_ERROR(parameter_mark_embedded_file_flags(
            data, chunk->data.count, (size_t)entry, chunk->chunk_version,
            file_flag_value, 1u));
    }
    return NMO_OK;
}

static nmo_status_t parameter_encode_object_array(
    nmo_chunk_t *clone,
    const nmo_chunk_t *src,
    nmo_parameter_id_map_fn id_map,
    void *id_map_user,
    const nmo_chunk_file_context_t *file_ctx,
    nmo_arena_t *out_arena,
    nmo_arena_t *temp_arena,
    nmo_chunk_t **out_sub)
{
    nmo_status_t result = nmo_chunk_start_read(clone);
    if (result != NMO_OK) return result;

    result = nmo_chunk_seek_identifier(clone, CK_PARAM_OBJARRAY_ID);
    if (result != NMO_OK && result != NMO_ERR_NOT_FOUND) return result;

    nmo_object_id_t *ids = NULL;
    size_t count = 0u;
    if (result == NMO_OK) {
        result = nmo_chunk_read_object_id_array(clone, &ids, &count, temp_arena);
        if (result != NMO_OK) return result;
        if (id_map != NULL) {
            for (size_t i = 0u; i < count; ++i) {
                if (ids[i] != NMO_OBJECT_ID_NONE) {
                    ids[i] = id_map(id_map_user, ids[i]);
                }
            }
        }
    }

    return parameter_build_object_array_chunk(
        out_arena, src->class_id, src->data_version, file_ctx, ids, count, out_sub);
}

static nmo_status_t parameter_encode_struct(
    nmo_chunk_t *clone,
    const nmo_chunk_t *src,
    nmo_parameter_id_map_fn id_map,
    void *id_map_user,
    const nmo_chunk_file_context_t *file_ctx,
    nmo_arena_t *out_arena,
    nmo_arena_t *temp_arena,
    uint32_t depth,
    nmo_chunk_t **out_sub)
{
    nmo_parameter_struct_member_t *members = NULL;
    size_t member_count = 0u;
    nmo_status_t result = parameter_decode_struct_members(
        clone, temp_arena, &members, &member_count);
    if (result != NMO_OK) return result;

    for (size_t i = 0u; i < member_count; ++i) {
        if (id_map != NULL &&
            members[i].mode == CKPARAM_MODE_OBJECT &&
            members[i].object_id != NMO_OBJECT_ID_NONE) {
            members[i].object_id = id_map(id_map_user, members[i].object_id);
        } else if (members[i].mode == CKPARAM_MODE_SUBCHUNK &&
                   members[i].subchunk != NULL &&
                   (id_map != NULL || file_ctx == NULL)) {
            nmo_chunk_t *mapped_sub = NULL;
            result = parameter_convert_subchunk(
                members[i].type_guid,
                members[i].subchunk,
                id_map,
                id_map_user,
                NULL,
                temp_arena,
                temp_arena,
                depth + 1u,
                &mapped_sub);
            if (result != NMO_OK) return result;
            members[i].subchunk = mapped_sub;
        }
    }

    return parameter_build_struct_chunk(
        out_arena, temp_arena, src->class_id, src->data_version, file_ctx,
        members, member_count, depth, out_sub);
}

static nmo_status_t parameter_remap_generic_runtime_copy(
    const nmo_chunk_t *src,
    nmo_parameter_id_map_fn id_map,
    void *id_map_user,
    nmo_arena_t *out_arena,
    nmo_arena_t *temp_arena,
    nmo_chunk_t **out_sub)
{
    nmo_chunk_t *copy = nmo_chunk_clone(src, out_arena);
    if (copy == NULL) {
        return NMO_ERR_NOMEM;
    }

    const nmo_chunk_file_context_t *src_ctx = src->file_context;
    const nmo_id_remap_t *file_to_rt = src_ctx != NULL ? src_ctx->file_to_runtime : NULL;
    const bool has_ids = src->ids.count > 0u || src->chunk_refs.count > 0u;

    if (has_ids && (id_map != NULL || ((src->chunk_options & NMO_CHUNK_OPTION_FILE) != 0u && file_to_rt != NULL))) {
        nmo_id_remap_t *file_table = nmo_id_remap_create(temp_arena);
        nmo_id_remap_t *obj_table = nmo_id_remap_create(temp_arena);
        if (file_table == NULL || obj_table == NULL) {
            return NMO_ERR_NOMEM;
        }

        const bool top_file = (src->chunk_options & NMO_CHUNK_OPTION_FILE) != 0u;
        if (src->ids.count > 0u) {
            NMO_RETURN_IF_ERROR(parameter_collect_id_range(
                (const uint32_t *)src->data.data, src->data.count,
                (const uint32_t *)src->ids.data, src->ids.count,
                top_file, file_to_rt, id_map, id_map_user,
                top_file ? file_table : obj_table));
        }
        if (src->chunk_refs.count > 0u && src->data.count > 0u) {
            const uint32_t *data = (const uint32_t *)src->data.data;
            const uint32_t *refs = (const uint32_t *)src->chunk_refs.data;
            for (size_t i = 0u; i < src->chunk_refs.count; ++i) {
                const uint32_t entry = refs[i];
                if (entry == PARAMETER_LIST_SEQUENCE_MARKER) {
                    if (i + 1u >= src->chunk_refs.count) return NMO_ERR_CORRUPT;
                    const size_t seq_abs = (size_t)refs[++i];
                    if (seq_abs >= src->data.count) return NMO_ERR_CORRUPT;
                    const uint32_t seq_count = data[seq_abs];
                    size_t cursor = seq_abs + 1u;
                    for (uint32_t s = 0u; s < seq_count; ++s) {
                        if (cursor >= src->data.count) return NMO_ERR_CORRUPT;
                        const uint32_t payload = data[cursor];
                        NMO_RETURN_IF_ERROR(parameter_collect_chunk_remap(
                            data, src->data.count, cursor, src->chunk_version,
                            file_to_rt, id_map, id_map_user,
                            file_table, obj_table, 1u));
                        cursor += 1u + (size_t)payload;
                    }
                    continue;
                }
                NMO_RETURN_IF_ERROR(parameter_collect_chunk_remap(
                    data, src->data.count, (size_t)entry, src->chunk_version,
                    file_to_rt, id_map, id_map_user,
                    file_table, obj_table, 1u));
            }
        }

        if (nmo_id_remap_get_count(file_table) > 0u ||
            nmo_id_remap_get_count(obj_table) > 0u) {
            nmo_chunk_remap_info_t info = {0};
            NMO_RETURN_IF_ERROR(nmo_chunk_analyze_remap(copy, NMO_CHUNK_REMAP_DEFAULT, &info));
            if ((info.needs_file_index_remap && nmo_id_remap_get_count(file_table) > 0u) ||
                (info.needs_object_id_remap && nmo_id_remap_get_count(obj_table) > 0u)) {
                NMO_RETURN_IF_ERROR(nmo_chunk_remap_mixed_ids(
                    copy, file_table, obj_table, NMO_CHUNK_REMAP_DEFAULT, temp_arena));
                /* Remapped file indices have been converted to 1-based runtime IDs. */
                if ((copy->chunk_options & NMO_CHUNK_OPTION_FILE) != 0u && file_to_rt != NULL) {
                    copy->chunk_options &= ~(NMO_CHUNK_OPTION_FILE | NMO_CHUNK_OPTION_FILE_KEPT);
                    if (copy->ids.count > 0u) {
                        copy->chunk_options |= NMO_CHUNK_OPTION_IDS;
                    }
                    NMO_RETURN_IF_ERROR(parameter_mark_chunk_tree_file_flags(copy, 0u));
                }
            }
        }
    }

    nmo_chunk_clear_file_context_recursive(copy);
    *out_sub = copy;
    return NMO_OK;
}

static nmo_status_t parameter_convert_subchunk(
    nmo_guid_t type_guid,
    const nmo_chunk_t *src,
    nmo_parameter_id_map_fn id_map,
    void *id_map_user,
    const nmo_chunk_file_context_t *out_file_ctx,
    nmo_arena_t *out_arena,
    nmo_arena_t *temp_arena,
    uint32_t depth,
    nmo_chunk_t **out_sub)
{
    if (depth >= PARAMETER_SUBCHUNK_MAX_DEPTH) {
        return NMO_ERR_CORRUPT;
    }
    nmo_chunk_t *clone = nmo_chunk_clone(src, temp_arena);
    if (clone == NULL) {
        return NMO_ERR_NOMEM;
    }

    if (nmo_guid_equals(type_guid, CKPGUID_OBJECTARRAY)) {
        return parameter_encode_object_array(
            clone, src, id_map, id_map_user, out_file_ctx, out_arena, temp_arena, out_sub);
    }

    nmo_status_t result = nmo_chunk_start_read(clone);
    if (result != NMO_OK) return result;
    result = nmo_chunk_seek_identifier(clone, CK_PARAM_STRUCT_ID);
    if (result != NMO_OK && result != NMO_ERR_NOT_FOUND) return result;
    if (result == NMO_OK) {
        return parameter_encode_struct(
            clone, src, id_map, id_map_user, out_file_ctx, out_arena, temp_arena, depth, out_sub);
    }

    if (out_file_ctx == NULL) {
        return parameter_remap_generic_runtime_copy(
            src, id_map, id_map_user, out_arena, temp_arena, out_sub);
    }

    nmo_chunk_t *file_copy = nmo_chunk_clone(src, out_arena);
    if (file_copy == NULL) {
        return NMO_ERR_NOMEM;
    }
    nmo_chunk_clear_file_context_recursive(file_copy);

    if (file_copy->ids.count == 0u && file_copy->chunk_refs.count == 0u) {
        /* No object IDs anywhere: keep file_flag=0 via FILE_KEPT so an
           untracked 0 dword never gets interpreted as file index 0. */
        file_copy->chunk_options &= ~NMO_CHUNK_OPTION_FILE;
        file_copy->chunk_options |= NMO_CHUNK_OPTION_FILE_KEPT;
        *out_sub = file_copy;
        return NMO_OK;
    }

    result = nmo_chunk_remap_file_indices(
        file_copy, out_file_ctx->runtime_to_file, NMO_OBJECT_ID_INVALID, temp_arena);
    if (result != NMO_OK) return result;

    if (file_copy->chunk_refs.count > 0u) {
        result = parameter_mark_chunk_tree_file_flags(file_copy, 1u);
        if (result != NMO_OK) return result;
    }
    file_copy->ids.count = 0u;
    file_copy->chunk_options &= ~NMO_CHUNK_OPTION_IDS;
    file_copy->chunk_options |= NMO_CHUNK_OPTION_FILE;
    *out_sub = file_copy;
    return NMO_OK;
}

nmo_status_t nmo_parameter_encode_runtime_subchunk_for_file(
    nmo_guid_t type_guid,
    const nmo_chunk_t *src,
    const nmo_chunk_file_context_t *file_ctx,
    nmo_arena_t *out_arena,
    nmo_arena_t *temp_arena,
    nmo_chunk_t **out_sub)
{
    if (src == NULL || file_ctx == NULL || file_ctx->runtime_to_file == NULL ||
        out_arena == NULL || temp_arena == NULL || out_sub == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    return parameter_convert_subchunk(
        type_guid, src, NULL, NULL, file_ctx, out_arena, temp_arena, 0u, out_sub);
}

nmo_status_t nmo_parameter_remap_subchunk(
    nmo_parameter_state_t *state,
    nmo_arena_t *arena,
    nmo_parameter_id_map_fn id_map,
    void *id_map_user)
{
    if (state == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (state->mode != CKPARAM_MODE_SUBCHUNK || state->subchunk == NULL) {
        return NMO_OK;
    }
    nmo_arena_t *out_arena = arena != NULL ? arena : state->subchunk->arena;
    if (out_arena == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_arena_t *scratch = nmo_arena_create(NULL, 16u * 1024u);
    if (scratch == NULL) {
        return NMO_ERR_NOMEM;
    }

    nmo_chunk_t *mapped = NULL;
    nmo_status_t status = parameter_convert_subchunk(
        state->type_guid,
        state->subchunk,
        id_map,
        id_map_user,
        NULL,
        out_arena,
        scratch,
        0u,
        &mapped);
    nmo_arena_destroy(scratch);
    if (status != NMO_OK) {
        return status;
    }

    state->subchunk = mapped;
    return NMO_OK;
}

nmo_status_t nmo_parameter_set_object_array(
    nmo_parameter_state_t *state,
    nmo_arena_t *arena,
    const nmo_object_id_t *ids,
    size_t count)
{
    if (state == NULL || arena == NULL ||
        (count > 0u && ids == NULL) || count > (size_t)INT32_MAX) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_chunk_t *sub = NULL;
    nmo_status_t result = parameter_build_object_array_chunk(
        arena, NMO_CID_OBJECTARRAY, 0u, NULL, ids, count, &sub);
    if (result != NMO_OK) {
        return result;
    }

    parameter_assign_subchunk(state, CKPGUID_OBJECTARRAY, sub);
    return NMO_OK;
}

static nmo_status_t parameter_write_2d_curve_payload(
    nmo_chunk_t *curve_chunk,
    const nmo_curve2d_point_t *points,
    size_t count,
    float fitting_coeff)
{
    curve_chunk->data_version = 1u;
    nmo_status_t result = nmo_chunk_start_write(curve_chunk);
    NMO_RETURN_IF_ERROR(result);
    result = nmo_chunk_write_identifier(curve_chunk, CK_PARAM_2DCURVE_NEW_DATA);
    NMO_RETURN_IF_ERROR(result);
    result = nmo_chunk_write_int(curve_chunk, (int32_t)count);
    NMO_RETURN_IF_ERROR(result);

    for (size_t i = 0u; i < count; ++i) {
        result = nmo_chunk_write_int(curve_chunk, 0);
        NMO_RETURN_IF_ERROR(result);
    }

    const float coeff = fitting_coeff > 0.0f ? fitting_coeff : 10.0f;
    result = nmo_chunk_write_float(curve_chunk, coeff);
    NMO_RETURN_IF_ERROR(result);

    for (size_t i = 0u; i < count; ++i) {
        const nmo_curve2d_point_t *p = &points[i];
        const int32_t encoded_flags =
            (int32_t)(p->flags | CK_PARAM_2DCURVE_PT_SAVED);
        const float values[11] = {
            p->x, p->y, p->tension, p->continuity, p->bias,
            0.0f, 0.0f, p->in_x, p->in_y, p->out_x, p->out_y,
        };
        result = nmo_chunk_write_int(curve_chunk, encoded_flags);
        NMO_RETURN_IF_ERROR(result);
        for (size_t k = 0u; k < sizeof(values) / sizeof(values[0]); ++k) {
            result = nmo_chunk_write_float(curve_chunk, values[k]);
            NMO_RETURN_IF_ERROR(result);
        }
    }

    nmo_chunk_close(curve_chunk);
    return NMO_OK;
}

nmo_status_t nmo_parameter_set_2d_curve(
    nmo_parameter_state_t *state,
    nmo_arena_t *arena,
    const nmo_curve2d_point_t *points,
    size_t count,
    float fitting_coeff)
{
    if (state == NULL || arena == NULL ||
        (count > 0u && points == NULL) || count > (size_t)INT32_MAX) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_chunk_t *curve_chunk = nmo_chunk_create(arena);
    nmo_chunk_t *param_subchunk = nmo_chunk_create(arena);
    if (curve_chunk == NULL || param_subchunk == NULL) {
        nmo_status_t result = NMO_ERR_NOMEM;
        if (curve_chunk != NULL) nmo_chunk_destroy(curve_chunk);
        if (param_subchunk != NULL) nmo_chunk_destroy(param_subchunk);
        return result;
    }

    nmo_status_t result = parameter_write_2d_curve_payload(
        curve_chunk, points, count, fitting_coeff);
    if (result != NMO_OK) goto fail;

    result = nmo_chunk_start_write(param_subchunk);
    if (result != NMO_OK) goto fail;
    result = nmo_chunk_write_identifier(param_subchunk, CK_PARAM_2DCURVE_ID);
    if (result != NMO_OK) goto fail;
    result = nmo_chunk_write_sub_chunk(param_subchunk, curve_chunk);
    if (result != NMO_OK) goto fail;
    nmo_chunk_close(param_subchunk);

    parameter_assign_subchunk(state, CKPGUID_2DCURVE, param_subchunk);
    return NMO_OK;

fail:
    nmo_chunk_destroy(curve_chunk);
    nmo_chunk_destroy(param_subchunk);
    return result;
}

nmo_status_t nmo_parameter_set_struct(
    nmo_parameter_state_t *state,
    nmo_arena_t *arena,
    nmo_guid_t struct_type_guid,
    const nmo_parameter_struct_member_t *members,
    size_t member_count)
{
    if (state == NULL || arena == NULL ||
        (member_count > 0u && members == NULL) ||
        member_count > (size_t)INT32_MAX) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_arena_t *scratch = nmo_arena_create(NULL, 8u * 1024u);
    if (scratch == NULL) {
        return NMO_ERR_NOMEM;
    }

    nmo_chunk_t *struct_chunk = NULL;
    nmo_status_t result = parameter_build_struct_chunk(
        arena, scratch, 0u, 0u, NULL, members, member_count, 0u, &struct_chunk);
    nmo_arena_destroy(scratch);
    if (result != NMO_OK) {
        return result;
    }

    parameter_assign_subchunk(state, struct_type_guid, struct_chunk);
    return NMO_OK;
}

nmo_status_t nmo_parameter_read_struct(
    const nmo_parameter_state_t *state,
    nmo_arena_t *arena,
    nmo_parameter_struct_member_t **out_members,
    size_t *out_count)
{
    if (out_members != NULL) *out_members = NULL;
    if (out_count != NULL) *out_count = 0u;
    if (state == NULL || arena == NULL || out_members == NULL || out_count == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (state->mode != CKPARAM_MODE_SUBCHUNK || state->subchunk == NULL) {
        return NMO_ERR_NOT_FOUND;
    }

    nmo_chunk_t *clone = nmo_chunk_clone(state->subchunk, arena);
    if (clone == NULL) {
        return NMO_ERR_NOMEM;
    }
    nmo_status_t result = nmo_chunk_start_read(clone);
    if (result != NMO_OK) {
        return result;
    }
    result = nmo_chunk_seek_identifier(clone, CK_PARAM_STRUCT_ID);
    if (result != NMO_OK) {
        return result;
    }

    return parameter_decode_struct_members(clone, arena, out_members, out_count);
}
