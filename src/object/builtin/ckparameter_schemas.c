/**
 * @file ckparameter_schemas.c
 * @brief CKParameter schema definitions with serialize/deserialize implementations
 *
 * Implements schema-driven deserialization for CKParameter (parameter values).
 * CKParameter extends CKObject and stores typed data in a buffer.
 * 
 * Based on official Virtools SDK (reference/src/CKParameter.cpp:245-450):
 * - CKParameter::Save writes: identifier(0x40), GUID, mode, data
 * - CKParameter::Load reads: GUID (with migration), mode, data
 * - Supports 5 storage modes: buffer, object reference, manager int, sub-chunk, none
 * - Preserves legacy GUID/payload pairs when runtime manager conversion is unavailable
 * 
 * Key design decisions:
 * - Store raw buffer data for round-trip safety
 * - Preserve original GUID before migration
 * - Support all 5 storage modes from reference implementation
 */

#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameterout_schemas.h"
#include "object/builtin/nmo_parameterlocal_schemas.h"
#include "object/nmo_deserialize_context.h"
#include "object/nmo_object_types.h"
#include "object/nmo_object_type_common.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_param_guids.h"
#include "object/nmo_serialize_context.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_guids.h"
#include "object/builtin/nmo_object_schemas.h"
#include "format/nmo_object.h"
#include "format/nmo_chunk.h"
#include "format/nmo_chunk_api.h"
#include "format/nmo_chunk_context.h"
#include "core/nmo_error.h"
#include "core/nmo_array.h"
#include "core/nmo_arena.h"
#include "core/nmo_utils.h"
#include "type/nmo_type_guids.h"
#include "type/nmo_type_string.h"
#include "type/nmo_type_system.h"
#include "type/nmo_reflection.h"
#include "object/nmo_object_repository.h"
#include "nmo_types.h"

#include <stddef.h>
#include <stdalign.h>
#include <stdlib.h>
#include <string.h>

/* =============================================================================
 * REFLECTION FIELDS
 * ============================================================================= */

static const nmo_type_field_t nmo_parameter_fields[] = {
    NMO_FIELD_NAMED("base", offsetof(nmo_parameter_state_t, base),
                    sizeof(nmo_object_state_t), CKPGUID_NONE,
                    NMO_FIELD_REQUIRED, 0),
    NMO_FIELD(nmo_parameter_state_t, type_guid, CKPGUID_GUID),
    NMO_FIELD(nmo_parameter_state_t, mode, NMO_GUID_ENUM_CK_PARAMETER_MODE),
    NMO_FIELD(nmo_parameter_state_t, has_state, CKPGUID_BOOL),
    NMO_FIELD_ARRAY(nmo_parameter_state_t, buffer_data, CKPGUID_UINT8),
    NMO_FIELD_REF_VALUE(nmo_parameter_state_t, object_ref),
    NMO_FIELD(nmo_parameter_state_t, manager_guid, CKPGUID_GUID),
    NMO_FIELD(nmo_parameter_state_t, manager_value, CKPGUID_UINT32),
    NMO_FIELD_OPT(nmo_parameter_state_t, subchunk, CKPGUID_STATECHUNK)
};

/* =============================================================================
 * CKParameter IDENTIFIER CONSTANTS
 * ============================================================================= */

/* From CKParameter.cpp */
#define CK_PARAM_IDENTIFIER         0x00000040u
#define CK_PARAM_OBJARRAY_ID        0x00000050u
#define CK_PARAM_2DCURVE_ID         0x0000000eu
#define CK_PARAM_2DCURVE_NEW_DATA   0x00000100u
#define CK_PARAM_2DCURVE_PT_SAVED   0x10000000u
#define CK_PARAM_STRUCT_ID          0x12348765u

nmo_guid_t nmo_parameter_effective_type_guid(
    const nmo_parameter_state_t *state)
{
    if (state == NULL) return NMO_GUID_NULL;
    const nmo_guid_t guid = state->type_guid;
    if (nmo_guid_equals(guid, CKPGUID_OLDMESSAGE)) return CKPGUID_MESSAGE;
    if (nmo_guid_equals(guid, CKPGUID_OLDATTRIBUTE)) return CKPGUID_ATTRIBUTE;
    if (nmo_guid_equals(guid, CKPGUID_ID)) {
        /* The engine maps the old id type to 30EC20AB-6DF6517D. */
        const nmo_guid_t mapped = NMO_GUID_INIT(0x30EC20ABu, 0x6DF6517Du);
        return mapped;
    }
    if (nmo_guid_equals(guid, CKPGUID_OLDTIME)) return CKPGUID_TIME;
    return guid;
}

static void nmo_parameter_check_object_ref(
    nmo_ref_t *ref,
    nmo_guid_t parameter_type_guid,
    void *context)
{
    const nmo_type_registry_t *types =
        nmo_deserialize_context_get_type_registry(context);
    const nmo_type_descriptor_t *parameter_type =
        types != NULL
            ? nmo_type_registry_find_by_guid(types, parameter_type_guid)
            : NULL;
    if (parameter_type == NULL || parameter_type->object_class_id == 0) {
        return;
    }
    nmo_ref_check_class(
        ref,
        (const nmo_object_repository_t *)
            nmo_deserialize_context_get_repository(context),
        types,
        parameter_type->object_class_id);
}

/* =============================================================================
 * CKParameter DESERIALIZATION
 * ============================================================================= */

/**
 * @brief Deserialize CKParameter state from chunk
 * 
 * Implements the symmetric read operation for CKParameter::Load.
 * Reads parameter GUID, storage mode, and data.
 * 
 * Reference: reference/src/CKParameter.cpp:300-450
 * 
 * @param chunk Chunk containing CKParameter data
 * @param arena Arena for allocations
 * @param out_state Output structure to fill
 * @return Result indicating success or error
 */
static nmo_status_t nmo_parameter_deserialize_internal(
    void *instance,
    nmo_chunk_t *chunk,
    const nmo_type_descriptor_t *type,
    void *context)
{
    (void)type;
    nmo_parameter_state_t *out_state = (nmo_parameter_state_t *)instance;
    if (chunk == NULL || out_state == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments to nmo_parameter_deserialize");
    }
    /* Read base CKObject state (merged into this chunk by AddChunkAndDelete) */
    nmo_status_t result = nmo_object_deserialize(&out_state->base, chunk, NULL, context);
    if (result != NMO_OK) return result;

    /* Reset parameter payload state */
    out_state->mode = CKPARAM_MODE_NONE;
    out_state->has_state = false;
    out_state->object_ref = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
    out_state->manager_guid = NMO_GUID_NULL;
    out_state->manager_value = 0;
    out_state->subchunk = NULL;
    nmo_array_clear(&out_state->buffer_data);

    /* Seek parameter identifier - optional section */
    size_t section_dwords = 0u;
    result = nmo_chunk_seek_identifier_with_size(
        chunk, CK_PARAM_IDENTIFIER, &section_dwords);
    if (result != NMO_OK) {
        /* No parameter data - valid for reference-only objects */
        return result == NMO_ERR_NOT_FOUND ? NMO_OK : result;
    }
    const size_t section_end =
        nmo_chunk_get_position(chunk) + section_dwords;
    if (section_dwords < 2u) return NMO_ERR_TRUNCATED_CHUNK;

    /* Read parameter type GUID */
    result = nmo_chunk_read_guid(chunk, &out_state->type_guid);
    if (result != NMO_OK) {
        return result;
    }
    /* If no more data in this section after GUID, preserve header-only state. */
    if (nmo_chunk_get_position(chunk) == section_end) {
        out_state->has_state = false;
        NMO_RETURN_OK();
    }
    if (nmo_chunk_get_position(chunk) > section_end) {
        return NMO_ERR_TRUNCATED_CHUNK;
    }

    /* Read parameter state */
    uint32_t param_state = 0;
    result = nmo_chunk_read_dword(chunk, &param_state);
    if (result != NMO_OK) {
        return result;
    }
    if (nmo_chunk_get_position(chunk) > section_end) {
        return NMO_ERR_TRUNCATED_CHUNK;
    }
    out_state->has_state = true;

    if (param_state == 3) {
        if (nmo_chunk_get_position(chunk) < section_end) {
            return NMO_ERR_INVALID_FORMAT;
        }
        out_state->mode = CKPARAM_MODE_NONE;
        NMO_RETURN_OK();
    }

    if (param_state == 0) {
        if (nmo_chunk_get_position(chunk) >= section_end) {
            return NMO_ERR_TRUNCATED_CHUNK;
        }
        nmo_chunk_t *subchunk = NULL;
        result = nmo_chunk_read_sub_chunk(chunk, &subchunk);
        if (result != NMO_OK) {
            return result;
        }
        if (nmo_chunk_get_position(chunk) > section_end) {
            if (subchunk != NULL) nmo_chunk_destroy(subchunk);
            return NMO_ERR_TRUNCATED_CHUNK;
        }
        if (nmo_chunk_get_position(chunk) < section_end) {
            if (subchunk != NULL) nmo_chunk_destroy(subchunk);
            return NMO_ERR_INVALID_FORMAT;
        }
        out_state->mode = CKPARAM_MODE_SUBCHUNK;
        out_state->subchunk = subchunk;
        return NMO_OK;
    }

    if (param_state == 2) {
        if (nmo_chunk_get_position(chunk) >= section_end) {
            return NMO_ERR_TRUNCATED_CHUNK;
        }
        nmo_ref_t object_ref = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
        result = nmo_ref_read(chunk, &object_ref);
        if (result != NMO_OK) return result;
        if (nmo_chunk_get_position(chunk) > section_end) {
            return NMO_ERR_TRUNCATED_CHUNK;
        }
        if (nmo_chunk_get_position(chunk) < section_end) {
            return NMO_ERR_INVALID_FORMAT;
        }
        nmo_parameter_check_object_ref(
            &object_ref, nmo_parameter_effective_type_guid(out_state), context);
        out_state->mode = CKPARAM_MODE_OBJECT;
        out_state->object_ref = object_ref;
        NMO_RETURN_OK();
    }

    if (param_state == 1) {
        if (nmo_guid_equals(out_state->type_guid, CKPGUID_PARAMETERTYPE)) {
            if (section_end - nmo_chunk_get_position(chunk) < 2u) {
                return NMO_ERR_TRUNCATED_CHUNK;
            }
            nmo_guid_t type_guid = NMO_GUID_NULL;
            result = nmo_chunk_read_guid(chunk, &type_guid);
            if (result != NMO_OK) {
                return result;
            }
            if (nmo_chunk_get_position(chunk) < section_end) {
                return NMO_ERR_INVALID_FORMAT;
            }
            result = nmo_array_resize(
                &out_state->buffer_data, sizeof(nmo_guid_t));
            if (result != NMO_OK) {
                return result;
            }
            memcpy(out_state->buffer_data.data, &type_guid, sizeof(nmo_guid_t));
            out_state->mode = CKPARAM_MODE_BUFFER;
            return NMO_OK;
        }

        if (nmo_chunk_get_position(chunk) >= section_end) {
            return NMO_ERR_TRUNCATED_CHUNK;
        }
        void *buffer_ptr = NULL;
        size_t buffer_size = 0;
        result = nmo_chunk_read_buffer(chunk, &buffer_ptr, &buffer_size);
        if (result != NMO_OK) {
            return result;
        }
        if (nmo_chunk_get_position(chunk) > section_end) {
            return NMO_ERR_TRUNCATED_CHUNK;
        }
        if (nmo_chunk_get_position(chunk) < section_end) {
            return NMO_ERR_INVALID_FORMAT;
        }
        if (buffer_size > 0) {
            result = nmo_array_resize(&out_state->buffer_data, buffer_size);
            if (result != NMO_OK) {
                return result;
            }
            memcpy(out_state->buffer_data.data, buffer_ptr, buffer_size);
        }
        out_state->mode = CKPARAM_MODE_BUFFER;
        return NMO_OK;
    }

    /* Manager-specific int mode: param_state is manager_guid.d1 */
    if (section_end - nmo_chunk_get_position(chunk) < 2u) {
        return NMO_ERR_TRUNCATED_CHUNK;
    }
    uint32_t manager_guid_d2 = 0u;
    uint32_t manager_value = 0u;
    result = nmo_chunk_read_dword(chunk, &manager_guid_d2);
    if (result != NMO_OK) {
        return result;
    }
    result = nmo_chunk_read_dword(chunk, &manager_value);
    if (result != NMO_OK) {
        return result;
    }
    if (nmo_chunk_get_position(chunk) < section_end) {
        return NMO_ERR_INVALID_FORMAT;
    }
    out_state->mode = CKPARAM_MODE_MANAGER;
    out_state->manager_guid.d1 = param_state;
    out_state->manager_guid.d2 = manager_guid_d2;
    out_state->manager_value = manager_value;

    NMO_RETURN_OK();
}

nmo_status_t nmo_parameter_deserialize(
    void *instance,
    nmo_chunk_t *chunk,
    const nmo_type_descriptor_t *type,
    void *context)
{
    nmo_parameter_state_t *out_state = (nmo_parameter_state_t *)instance;
    if (out_state == NULL || chunk == NULL) return NMO_ERR_INVALID_ARGUMENT;
    nmo_parameter_state_t decoded = {0};
    const nmo_allocator_t *allocator =
        out_state->buffer_data.allocator.alloc != NULL
            ? &out_state->buffer_data.allocator : NULL;
    nmo_status_t result = nmo_array_init(
        &decoded.buffer_data, sizeof(uint8_t), 0, allocator);
    if (result != NMO_OK) return result;
    result = nmo_parameter_deserialize_internal(
        &decoded, chunk, type, context);
    if (result != NMO_OK) {
        nmo_array_dispose(&decoded.buffer_data);
        return result;
    }
    nmo_array_dispose(&out_state->buffer_data);
    *out_state = decoded;
    return NMO_OK;
}

/* =============================================================================
 * CKParameter SERIALIZATION
 * ============================================================================= */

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
    if (sub == NULL) return NMO_ERR_NOMEM;
    sub->class_id = class_id;
    sub->data_version = data_version;
    if (file_ctx != NULL) nmo_chunk_set_file_context(sub, file_ctx);

    nmo_status_t result = nmo_chunk_start_write(sub);
    if (result != NMO_OK) goto fail;
    result = nmo_chunk_write_identifier(sub, CK_PARAM_OBJARRAY_ID);
    if (result != NMO_OK) goto fail;
    result = nmo_chunk_write_object_id_array(sub, ids, count);
    if (result != NMO_OK) goto fail;

    nmo_chunk_close(sub);
    if (file_ctx != NULL) nmo_chunk_set_file_context(sub, NULL);
    *out_chunk = sub;
    return NMO_OK;

fail:
    nmo_chunk_set_file_context(sub, NULL);
    nmo_chunk_destroy(sub);
    return result;
}

static nmo_status_t parameter_write_struct_member(
    nmo_chunk_t *member_chunk,
    const nmo_chunk_file_context_t *file_ctx,
    const nmo_parameter_struct_member_t *member)
{
    if (file_ctx != NULL) nmo_chunk_set_file_context(member_chunk, file_ctx);
    nmo_status_t result = nmo_chunk_start_write(member_chunk);
    NMO_RETURN_IF_ERROR(result);
    result = nmo_chunk_write_identifier(member_chunk, CK_PARAM_IDENTIFIER);
    NMO_RETURN_IF_ERROR(result);
    result = nmo_chunk_write_guid(member_chunk, member->type_guid);
    NMO_RETURN_IF_ERROR(result);

    if (member->mode == CKPARAM_MODE_OBJECT) {
        result = nmo_chunk_write_dword(member_chunk, 2u);
        NMO_RETURN_IF_ERROR(result);
        result = nmo_chunk_write_object_id(member_chunk, member->object_id);
        NMO_RETURN_IF_ERROR(result);
    } else if (member->mode == CKPARAM_MODE_BUFFER) {
        if (member->buffer_size > 0u && member->buffer_data == NULL) {
            return NMO_ERR_INVALID_ARGUMENT;
        }
        result = nmo_chunk_write_dword(member_chunk, 1u);
        NMO_RETURN_IF_ERROR(result);
        result = nmo_chunk_write_buffer(
            member_chunk, member->buffer_data, member->buffer_size);
        NMO_RETURN_IF_ERROR(result);
    } else if (member->mode == CKPARAM_MODE_NONE) {
        result = nmo_chunk_write_dword(member_chunk, 3u);
        NMO_RETURN_IF_ERROR(result);
    } else {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_chunk_close(member_chunk);
    if (file_ctx != NULL) nmo_chunk_set_file_context(member_chunk, NULL);
    return NMO_OK;
}

static nmo_status_t parameter_build_struct_chunk(
    nmo_arena_t *arena,
    nmo_class_id_t class_id,
    uint32_t data_version,
    const nmo_chunk_file_context_t *file_ctx,
    const nmo_parameter_struct_member_t *members,
    size_t member_count,
    nmo_chunk_t **out_chunk)
{
    nmo_chunk_t *struct_chunk = nmo_chunk_create(arena);
    if (struct_chunk == NULL) return NMO_ERR_NOMEM;
    struct_chunk->class_id = class_id;
    struct_chunk->data_version = data_version;
    if (file_ctx != NULL) nmo_chunk_set_file_context(struct_chunk, file_ctx);

    nmo_status_t result = nmo_chunk_start_write(struct_chunk);
    if (result != NMO_OK) {
        nmo_chunk_set_file_context(struct_chunk, NULL);
        nmo_chunk_destroy(struct_chunk);
        return result;
    }
    result = nmo_chunk_write_identifier(struct_chunk, CK_PARAM_STRUCT_ID);
    if (result != NMO_OK) {
        nmo_chunk_set_file_context(struct_chunk, NULL);
        nmo_chunk_destroy(struct_chunk);
        return result;
    }
    result = nmo_chunk_write_int(struct_chunk, (int32_t)member_count);
    if (result != NMO_OK) {
        nmo_chunk_set_file_context(struct_chunk, NULL);
        nmo_chunk_destroy(struct_chunk);
        return result;
    }

    for (size_t i = 0u; i < member_count; ++i) {
        nmo_chunk_t *member_chunk = nmo_chunk_create(arena);
        if (member_chunk == NULL) {
            nmo_chunk_set_file_context(struct_chunk, NULL);
            nmo_chunk_destroy(struct_chunk);
            return NMO_ERR_NOMEM;
        }
        result = parameter_write_struct_member(member_chunk, file_ctx, &members[i]);
        if (result != NMO_OK) {
            nmo_chunk_set_file_context(member_chunk, NULL);
            nmo_chunk_destroy(member_chunk);
            nmo_chunk_set_file_context(struct_chunk, NULL);
            nmo_chunk_destroy(struct_chunk);
            return result;
        }
        result = nmo_chunk_write_sub_chunk(struct_chunk, member_chunk);
        if (result != NMO_OK) {
            nmo_chunk_set_file_context(member_chunk, NULL);
            nmo_chunk_destroy(member_chunk);
            nmo_chunk_set_file_context(struct_chunk, NULL);
            nmo_chunk_destroy(struct_chunk);
            return result;
        }
    }

    nmo_chunk_close(struct_chunk);
    if (file_ctx != NULL) nmo_chunk_set_file_context(struct_chunk, NULL);
    *out_chunk = struct_chunk;
    return NMO_OK;
}

static nmo_status_t parameter_encode_object_array_for_file(
    nmo_chunk_t *clone,
    const nmo_chunk_t *src,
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
    }

    return parameter_build_object_array_chunk(
        out_arena, src->class_id, src->data_version, file_ctx, ids, count, out_sub);
}

static nmo_status_t parameter_read_struct_member(
    nmo_chunk_t *src_member,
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
        result = nmo_chunk_read_object_id(src_member, &out_member->object_id);
        return result;
    }
    if (member_state == 1u) {
        void *buf_ptr = NULL;
        out_member->mode = CKPARAM_MODE_BUFFER;
        result = nmo_chunk_read_buffer(src_member, &buf_ptr, &out_member->buffer_size);
        out_member->buffer_data = buf_ptr;
        return result;
    }
    if (member_state == 3u) {
        out_member->mode = CKPARAM_MODE_NONE;
        return NMO_OK;
    }
    return NMO_ERR_INVALID_FORMAT;
}

static nmo_status_t parameter_encode_struct_for_file(
    nmo_chunk_t *clone,
    const nmo_chunk_t *src,
    const nmo_chunk_file_context_t *file_ctx,
    nmo_arena_t *out_arena,
    nmo_arena_t *temp_arena,
    nmo_chunk_t **out_sub)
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
            temp_arena, bytes, _Alignof(nmo_parameter_struct_member_t));
        if (members == NULL) return NMO_ERR_NOMEM;
    }

    for (int32_t i = 0; i < member_count; ++i) {
        nmo_chunk_t *src_member = NULL;
        result = nmo_chunk_read_sub_chunk(clone, &src_member);
        if (result != NMO_OK) return result;
        if (src_member == NULL) return NMO_ERR_INVALID_FORMAT;

        result = parameter_read_struct_member(src_member, &members[i]);
        if (result != NMO_OK) return result;
    }

    return parameter_build_struct_chunk(
        out_arena, src->class_id, src->data_version, file_ctx,
        members, (size_t)member_count, out_sub);
}

static nmo_status_t parameter_encode_runtime_subchunk_for_file(
    nmo_guid_t type_guid,
    const nmo_chunk_t *src,
    const nmo_chunk_file_context_t *file_ctx,
    nmo_arena_t *out_arena,
    nmo_arena_t *temp_arena,
    nmo_chunk_t **out_sub)
{
    nmo_chunk_t *clone = nmo_chunk_clone(src, temp_arena);
    if (clone == NULL) return NMO_ERR_NOMEM;

    if (nmo_guid_equals(type_guid, CKPGUID_OBJECTARRAY)) {
        return parameter_encode_object_array_for_file(
            clone, src, file_ctx, out_arena, temp_arena, out_sub);
    }

    nmo_status_t result = nmo_chunk_start_read(clone);
    if (result != NMO_OK) return result;
    result = nmo_chunk_seek_identifier(clone, CK_PARAM_STRUCT_ID);
    if (result != NMO_OK && result != NMO_ERR_NOT_FOUND) return result;
    if (result == NMO_OK) {
        return parameter_encode_struct_for_file(
            clone, src, file_ctx, out_arena, temp_arena, out_sub);
    }

    nmo_chunk_t *file_copy = nmo_chunk_clone(src, out_arena);
    if (file_copy == NULL) return NMO_ERR_NOMEM;
    if (file_copy->ids.count > 0u) {
        result = nmo_chunk_remap_file_indices(
            file_copy, file_ctx->runtime_to_file, NMO_OBJECT_ID_INVALID, temp_arena);
        if (result != NMO_OK) return result;
        file_copy->ids.count = 0u;
        file_copy->chunk_options &= ~NMO_CHUNK_OPTION_IDS;
    }
    file_copy->chunk_options |= NMO_CHUNK_OPTION_FILE;
    *out_sub = file_copy;
    return NMO_OK;
}

/**
 * @brief Serialize CKParameter state to chunk
 * 
 * Implements the symmetric write operation for CKParameter::Save.
 * Writes parameter GUID, storage mode, and data.
 * 
 * Reference: reference/src/CKParameter.cpp:245-298
 * 
 * @param chunk Chunk to write to
 * @param state Input state structure
 * @return Result indicating success or error
 */
static nmo_status_t nmo_parameter_serialize_internal(
    const void *instance,
    nmo_chunk_t *out_chunk,
    const nmo_type_descriptor_t *type,
    void *context)
{
    (void)type;
    const nmo_parameter_state_t *in_state = (const nmo_parameter_state_t *)instance;
    nmo_status_t result;

    if (in_state == NULL || out_chunk == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments to nmo_parameter_serialize");
    }

    /* Write base CKObject state (merged into this chunk by AddChunkAndDelete) */
    result = nmo_object_serialize(&in_state->base, out_chunk, NULL, context);
    if (result != NMO_OK) return result;

    /* Write parameter identifier */
    result = nmo_chunk_write_identifier(out_chunk, CK_PARAM_IDENTIFIER);
    if (result != NMO_OK) return result;

    /* Write parameter type GUID */
    result = nmo_chunk_write_guid(out_chunk, in_state->type_guid);
    if (result != NMO_OK) return result;

    /* Write parameter state and payload if present */
    if (!in_state->has_state) {
        bool inferred_has_state = false;
        if (in_state->mode != CKPARAM_MODE_NONE ||
            in_state->buffer_data.count > 0 ||
            nmo_ref_serialized_id(&in_state->object_ref) != NMO_OBJECT_ID_NONE ||
            in_state->subchunk != NULL ||
            in_state->manager_guid.d1 != 0 ||
            in_state->manager_guid.d2 != 0 ||
            in_state->manager_value != 0) {
            inferred_has_state = true;
        }
        if (!inferred_has_state) {
            NMO_RETURN_OK();
        }
    }

    /* Write parameter state and payload */
    switch (in_state->mode) {
        case CKPARAM_MODE_NONE:
            result = nmo_chunk_write_dword(out_chunk, 3);
            if (result != NMO_OK) return result;
            break;

        case CKPARAM_MODE_SUBCHUNK: {
            nmo_chunk_t *sub_to_write = in_state->subchunk;
            if (sub_to_write != NULL &&
                (sub_to_write->chunk_options &
                 (NMO_CHUNK_OPTION_FILE_KEPT | NMO_CHUNK_OPTION_FILE)) == 0u &&
                out_chunk->file_context != NULL &&
                out_chunk->file_context->runtime_to_file != NULL) {
                const nmo_serialize_context_t *ser_ctx =
                    (const nmo_serialize_context_t *)context;
                nmo_arena_t *temp_arena =
                    (ser_ctx != NULL && ser_ctx->scratch != NULL)
                        ? ser_ctx->scratch
                        : out_chunk->arena;
                nmo_chunk_t *encoded_sub = NULL;
                result = parameter_encode_runtime_subchunk_for_file(
                    in_state->type_guid,
                    in_state->subchunk,
                    out_chunk->file_context,
                    out_chunk->arena,
                    temp_arena,
                    &encoded_sub);
                if (result != NMO_OK) return result;
                sub_to_write = encoded_sub;
            }
            result = nmo_chunk_write_dword(out_chunk, 0);
            if (result != NMO_OK) return result;
            result = nmo_chunk_write_sub_chunk(out_chunk, sub_to_write);
            if (result != NMO_OK) return result;
            break;
        }

        case CKPARAM_MODE_OBJECT:
            result = nmo_chunk_write_dword(out_chunk, 2);
            if (result != NMO_OK) return result;
            result = nmo_ref_write(out_chunk, &in_state->object_ref);
            if (result != NMO_OK) return result;
            break;

        case CKPARAM_MODE_MANAGER:
            result = nmo_chunk_write_manager_int(
                out_chunk, in_state->manager_guid, in_state->manager_value);
            if (result != NMO_OK) return result;
            break;

        case CKPARAM_MODE_BUFFER:
        default:
            result = nmo_chunk_write_dword(out_chunk, 1);
            if (result != NMO_OK) return result;
            if (nmo_guid_equals(in_state->type_guid, CKPGUID_PARAMETERTYPE)) {
                if (in_state->buffer_data.count != 0 &&
                    in_state->buffer_data.count != sizeof(nmo_guid_t)) {
                    NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                                     "CKParameter: invalid PARAMETERTYPE payload size");
                }
                nmo_guid_t type_guid = NMO_GUID_NULL;
                if (in_state->buffer_data.count == sizeof(nmo_guid_t) && in_state->buffer_data.data) {
                    memcpy(&type_guid, in_state->buffer_data.data, sizeof(nmo_guid_t));
                }
                result = nmo_chunk_write_guid(out_chunk, type_guid);
                if (result != NMO_OK) return result;
            } else {
                result = nmo_chunk_write_buffer(out_chunk,
                    (in_state->buffer_data.data && in_state->buffer_data.count > 0)
                        ? in_state->buffer_data.data
                        : NULL,
                    in_state->buffer_data.count);
                if (result != NMO_OK) return result;
            }
            break;
    }

    NMO_RETURN_OK();
}

static nmo_status_t nmo_parameter_validate(
    const void *instance,
    const nmo_type_descriptor_t *type,
    void *context);

static void nmo_parameter_set_defaults(void *instance)
{
    nmo_parameter_state_t *state = instance;
    state->mode = CKPARAM_MODE_NONE;
    state->has_state = false;
    state->object_ref = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
}

static const nmo_object_state_member_t nmo_parameter_members[] = {
    NMO_STATE_VALUE(nmo_parameter_state_t, type_guid),
    NMO_STATE_VALUE(nmo_parameter_state_t, mode),
    NMO_STATE_VALUE(nmo_parameter_state_t, has_state),
    NMO_STATE_ARRAY(nmo_parameter_state_t, buffer_data, uint8_t),
    NMO_STATE_VALUE(nmo_parameter_state_t, object_ref),
    NMO_STATE_VALUE(nmo_parameter_state_t, manager_guid),
    NMO_STATE_VALUE(nmo_parameter_state_t, manager_value),
    NMO_STATE_CHUNK(nmo_parameter_state_t, subchunk)
};

static const nmo_object_state_layout_t nmo_parameter_layout = {
    .size = sizeof(nmo_parameter_state_t),
    .base_vtable = &nmo_object_vtable,
    .base_size = sizeof(nmo_object_state_t),
    .members = nmo_parameter_members,
    .member_count = sizeof(nmo_parameter_members) / sizeof(nmo_parameter_members[0]),
    .set_defaults = nmo_parameter_set_defaults,
    .validate = nmo_parameter_validate,
};

NMO_DEFINE_OBJECT_LAYOUT_OPS(parameter, nmo_parameter_layout)

NMO_DEFINE_OBJECT_STAGED_SERIALIZE_VALIDATED(nmo_parameter)

static nmo_status_t nmo_parameter_validate(
    const void *instance,
    const nmo_type_descriptor_t *type,
    void *context)
{
    (void)type;
    (void)context;
    const nmo_parameter_state_t *s = instance;
    if (s == NULL) return NMO_ERR_INVALID_ARGUMENT;
    NMO_VALIDATE_BYTES(s->buffer_data.data, s->buffer_data.count, "buffer_data");
    if ((s->buffer_data.element_size != 0 &&
         s->buffer_data.element_size != sizeof(uint8_t)) ||
        (s->buffer_data.count > 0 &&
         s->buffer_data.element_size != sizeof(uint8_t))) {
        return NMO_ERR_VALIDATION_FAILED;
    }
    if (s->mode < CKPARAM_MODE_SUBCHUNK ||
        s->mode > CKPARAM_MODE_MANAGER) {
        return NMO_ERR_VALIDATION_FAILED;
    }
    if (s->mode == CKPARAM_MODE_MANAGER &&
        s->manager_guid.d1 <= CKPARAM_MODE_NONE) {
        return NMO_ERR_VALIDATION_FAILED;
    }
    NMO_RETURN_OK();
}

NMO_DEFINE_OBJECT_PREPARE_CHECKED(nmo_parameter)

nmo_status_t nmo_parameter_remap_dependencies(
    void *instance,
    const nmo_type_descriptor_t *type,
    void *context)
{
    (void)type;
    if (!instance) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Invalid arguments to nmo_parameter_remap_dependencies");
    }

    nmo_parameter_state_t *state = (nmo_parameter_state_t *)instance;

    NMO_RETURN_IF_ERROR(nmo_object_remap_dependencies(&state->base, NULL, context));

    /* Preserve the selected payload lane and unresolved object ID. */
    return nmo_parameter_validate(state, NULL, NULL);
}

/* ============================================================================
 * Vtable + registration
 * ============================================================================ */

nmo_type_vtable_t nmo_parameter_vtable = {
    .prepare_dependencies = nmo_parameter_prepare_dependencies,
    .remap_dependencies = nmo_parameter_remap_dependencies,
    .pre_delete = nmo_object_pre_delete_checked,
    .post_delete = nmo_object_post_delete_noop,
    NMO_OBJECT_VTABLE(
        nmo_parameter_create,
        nmo_parameter_destroy,
        nmo_parameter_serialize,
        nmo_parameter_deserialize,
        nmo_parameter_copy,
        nmo_parameter_validate,
        nmo_parameter_equals,
        nmo_parameter_hash)
};

NMO_DEFINE_OBJECT_REGISTRATION_RUNTIME_FIELDS(
    nmo_register_parameter_type,
    CKPGUID_PARAMETER,
    "CKParameter",
    NMO_CID_PARAMETER,
    CKPGUID_OBJECT,
    nmo_parameter_state_t,
    &nmo_parameter_vtable,
    nmo_parameter_fields)

/* =============================================================================
 * PARAMETER STATE HELPERS
 * ============================================================================= */

nmo_parameter_state_t *nmo_parameter_get_mutable_state(nmo_object_t *obj)
{
    if (!obj) return NULL;
    void *raw = nmo_object_get_state(obj);
    if (!raw) return NULL;

    nmo_class_id_t cid = nmo_object_get_class_id(obj);
    if (cid == NMO_CID_PARAMETER)
        return (nmo_parameter_state_t *)raw;
    if (cid == NMO_CID_PARAMETEROUT)
        return &((nmo_parameterout_state_t *)raw)->base;
    if (cid == NMO_CID_PARAMETERLOCAL)
        return &((nmo_parameterlocal_state_t *)raw)->base;
    return NULL;
}

const nmo_parameter_state_t *nmo_parameter_get_state(const nmo_object_t *obj)
{
    return nmo_parameter_get_mutable_state((nmo_object_t *)obj);
}

nmo_status_t nmo_parameter_get_value(const nmo_object_t *obj,
                                     const nmo_type_registry_t *registry,
                                     char *out_buf,
                                     size_t buf_size)
{
    const nmo_parameter_state_t *pstate = nmo_parameter_get_state(obj);
    if (!pstate || !registry || !out_buf || buf_size == 0)
        return NMO_ERR_INVALID_ARGUMENT;
    if (!pstate->buffer_data.data || pstate->buffer_data.count == 0)
        return NMO_ERR_INVALID_STATE;

    const nmo_type_descriptor_t *type =
        nmo_type_registry_find_by_guid(registry, pstate->type_guid);
    if (!type) return NMO_ERR_NOT_FOUND;

    return nmo_type_value_to_string(pstate->buffer_data.data,
                                    type, registry, out_buf, buf_size);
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
    if (result != NMO_OK) return result;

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
        if (curve_chunk != NULL) nmo_chunk_destroy(curve_chunk);
        if (param_subchunk != NULL) nmo_chunk_destroy(param_subchunk);
        return NMO_ERR_NOMEM;
    }

    nmo_status_t result = parameter_write_2d_curve_payload(
        curve_chunk, points, count, fitting_coeff);
    if (result != NMO_OK) {
        nmo_chunk_destroy(curve_chunk);
        nmo_chunk_destroy(param_subchunk);
        return result;
    }

    result = nmo_chunk_start_write(param_subchunk);
    if (result != NMO_OK) {
        nmo_chunk_destroy(curve_chunk);
        nmo_chunk_destroy(param_subchunk);
        return result;
    }
    result = nmo_chunk_write_identifier(param_subchunk, CK_PARAM_2DCURVE_ID);
    if (result != NMO_OK) {
        nmo_chunk_destroy(curve_chunk);
        nmo_chunk_destroy(param_subchunk);
        return result;
    }
    result = nmo_chunk_write_sub_chunk(param_subchunk, curve_chunk);
    if (result != NMO_OK) {
        nmo_chunk_destroy(curve_chunk);
        nmo_chunk_destroy(param_subchunk);
        return result;
    }
    nmo_chunk_close(param_subchunk);

    parameter_assign_subchunk(state, CKPGUID_2DCURVE, param_subchunk);
    return NMO_OK;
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

    nmo_chunk_t *struct_chunk = NULL;
    nmo_status_t result = parameter_build_struct_chunk(
        arena, 0u, 0u, NULL, members, member_count, &struct_chunk);
    if (result != NMO_OK) return result;

    parameter_assign_subchunk(state, struct_type_guid, struct_chunk);
    return NMO_OK;
}


