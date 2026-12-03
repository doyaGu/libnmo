/**
 * @file ckbehaviormanager_schemas.c
 * @brief CKBehaviorManager schema implementation
 *
 * Implements schema-driven serialization/deserialization for CKBehaviorManager
 * manager chunks (NMO_MANAGER_GUID_BEHAVIOR = {0x58d621ae, 0x00000000}).
 */

#include "object/builtin/nmo_behaviormanager_schemas.h"

#include "core/nmo_error.h"
#include "format/nmo_chunk.h"
#include "format/nmo_chunk_api.h"
#include "object/nmo_manager_guids.h"
#include "object/nmo_object_type_common.h"
#include "object/nmo_object_types.h"
#include "type/nmo_reflection.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define CK_STATESAVE_BEHAVIORMANAGER 0x58d621aeu
#define CK_BEHAVIORMANAGER_DEFAULT_MAX_ITERATIONS 8000

static const nmo_type_field_t nmo_behaviormanager_fields[] = {
    NMO_FIELD(nmo_behaviormanager_state_t, max_iterations, CKPGUID_INT)
};

static nmo_status_t nmo_behaviormanager_validate(
    const void *instance,
    const nmo_type_descriptor_t *type,
    void *context);

static void nmo_behaviormanager_set_defaults(void *instance)
{
    nmo_behaviormanager_state_t *state = (nmo_behaviormanager_state_t *)instance;
    if (state != NULL) {
        state->max_iterations = CK_BEHAVIORMANAGER_DEFAULT_MAX_ITERATIONS;
    }
}

static nmo_status_t nmo_behaviormanager_deserialize_internal(
    void *instance,
    nmo_chunk_t *chunk,
    const nmo_type_descriptor_t *type,
    void *context)
{
    (void)type;
    (void)context;
    nmo_behaviormanager_state_t *out_state = (nmo_behaviormanager_state_t *)instance;
    if (chunk == NULL || out_state == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Invalid arguments to nmo_behaviormanager_deserialize");
    }

    size_t section_dwords = 0u;
    nmo_status_t result = nmo_chunk_seek_identifier_with_size(
        chunk, CK_STATESAVE_BEHAVIORMANAGER, &section_dwords);
    if (result == NMO_ERR_NOT_FOUND) {
        NMO_RETURN_OK();
    }
    if (result != NMO_OK) {
        return result;
    }
    if (section_dwords < 1u) {
        return NMO_ERR_TRUNCATED_CHUNK;
    }

    const size_t section_end = nmo_chunk_get_position(chunk) + section_dwords;
    int32_t max_iterations = CK_BEHAVIORMANAGER_DEFAULT_MAX_ITERATIONS;
    result = nmo_chunk_read_int(chunk, &max_iterations);
    if (result != NMO_OK) {
        return result;
    }
    if (nmo_chunk_get_position(chunk) > section_end) {
        return NMO_ERR_TRUNCATED_CHUNK;
    }

    out_state->max_iterations = max_iterations;
    NMO_RETURN_OK();
}

nmo_status_t nmo_behaviormanager_deserialize(
    void *instance,
    nmo_chunk_t *chunk,
    const nmo_type_descriptor_t *type,
    void *context)
{
    nmo_behaviormanager_state_t *out_state = (nmo_behaviormanager_state_t *)instance;
    if (out_state == NULL || chunk == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_behaviormanager_state_t decoded = {
        .max_iterations = CK_BEHAVIORMANAGER_DEFAULT_MAX_ITERATIONS,
    };
    nmo_status_t result = nmo_behaviormanager_deserialize_internal(
        &decoded, chunk, type, context);
    if (result != NMO_OK) {
        return result;
    }

    *out_state = decoded;
    return NMO_OK;
}

static nmo_status_t nmo_behaviormanager_serialize_internal(
    const void *instance,
    nmo_chunk_t *out_chunk,
    const nmo_type_descriptor_t *type,
    void *context)
{
    (void)type;
    (void)context;
    const nmo_behaviormanager_state_t *in_state =
        (const nmo_behaviormanager_state_t *)instance;
    if (in_state == NULL || out_chunk == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Invalid arguments to nmo_behaviormanager_serialize");
    }

    nmo_status_t result = nmo_chunk_write_identifier(
        out_chunk, CK_STATESAVE_BEHAVIORMANAGER);
    if (result != NMO_OK) {
        return result;
    }

    result = nmo_chunk_write_int(out_chunk, in_state->max_iterations);
    if (result != NMO_OK) {
        return result;
    }

    NMO_RETURN_OK();
}

NMO_DEFINE_OBJECT_STAGED_SERIALIZE(nmo_behaviormanager)

NMO_DEFINE_OBJECT_PREPARE_VIA_VALIDATE(nmo_behaviormanager)

nmo_status_t nmo_behaviormanager_remap_dependencies(
    void *instance,
    const nmo_type_descriptor_t *type,
    void *context)
{
    (void)type;
    (void)context;
    if (instance == NULL) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Invalid arguments to nmo_behaviormanager_remap_dependencies");
    }
    return nmo_behaviormanager_validate(instance, NULL, NULL);
}

static const nmo_object_state_member_t nmo_behaviormanager_members[] = {
    NMO_STATE_VALUE(nmo_behaviormanager_state_t, max_iterations)
};

static const nmo_object_state_layout_t nmo_behaviormanager_layout = {
    .size = sizeof(nmo_behaviormanager_state_t),
    .members = nmo_behaviormanager_members,
    .member_count = sizeof(nmo_behaviormanager_members) /
        sizeof(nmo_behaviormanager_members[0]),
    .set_defaults = nmo_behaviormanager_set_defaults,
    .validate = nmo_behaviormanager_validate,
};

NMO_DEFINE_OBJECT_LAYOUT_OPS(behaviormanager, nmo_behaviormanager_layout)

static nmo_status_t nmo_behaviormanager_validate(
    const void *instance,
    const nmo_type_descriptor_t *type,
    void *context)
{
    (void)type;
    (void)context;
    if (instance == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    return NMO_OK;
}

nmo_type_vtable_t nmo_behaviormanager_vtable = {
    .prepare_dependencies = nmo_behaviormanager_prepare_dependencies,
    .remap_dependencies = nmo_behaviormanager_remap_dependencies,
    .pre_delete = nmo_object_pre_delete_checked,
    .post_delete = nmo_object_post_delete_noop,
    NMO_OBJECT_VTABLE(
        nmo_behaviormanager_create,
        nmo_behaviormanager_destroy,
        nmo_behaviormanager_serialize,
        nmo_behaviormanager_deserialize,
        nmo_behaviormanager_copy,
        nmo_behaviormanager_validate,
        nmo_behaviormanager_equals,
        nmo_behaviormanager_hash)
};

NMO_DEFINE_OBJECT_REGISTRATION_RUNTIME_FIELDS(
    nmo_register_behaviormanager_type,
    NMO_MANAGER_GUID_BEHAVIOR,
    "CKBehaviorManager",
    0,
    NMO_GUID_NULL,
    nmo_behaviormanager_state_t,
    &nmo_behaviormanager_vtable,
    nmo_behaviormanager_fields)
