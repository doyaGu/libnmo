/**
 * @file behavior_op_block.c
 * @brief The parameter operation an "Op" building block runs
 */

#include "behavior/nmo_behavior_analyze.h"

#include "format/nmo_object.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_repository.h"
#include "type/nmo_type_guids.h"
#include "behavior_internal.h"

#include <stdint.h>
#include <string.h>

/* Logics/Calculator "Op": local 1 and local 2 hold the operation GUID. */
#define NMO_BEHAVIOR_OP_BLOCK_GUID NMO_GUID(0x2D5D6D01u, 0x6A353EB0u)

static bool op_block_read_local_dword(const nmo_object_source_t *source,
                                      const nmo_behavior_state_t *state,
                                      size_t index,
                                      uint32_t *out_value)
{
    nmo_object_id_t id = nmo_behavior_ref_array_get_id(&state->local_parameters, index);
    const nmo_parameter_state_t *param =
        id != 0 ? (const nmo_parameter_state_t *)source->state(source->user, id) : NULL;
    if (param == NULL || !param->has_state || param->mode != CKPARAM_MODE_BUFFER ||
        !nmo_guid_equals(param->type_guid, CKPGUID_INT) ||
        param->buffer_data.data == NULL || param->buffer_data.count < sizeof(uint32_t)) {
        return false;
    }
    memcpy(out_value, param->buffer_data.data, sizeof(*out_value));
    return true;
}

nmo_status_t nmo_behavior_op_block_operation_guid_from(const nmo_object_source_t *source,
                                                       nmo_object_id_t behavior_id,
                                                       nmo_guid_t *out_guid)
{
    if (source == NULL || out_guid == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    *out_guid = NMO_GUID(0u, 0u);
    if (behavior_id == 0 || source->class_of(source->user, behavior_id) != NMO_CID_BEHAVIOR) {
        return NMO_ERR_NOT_FOUND;
    }
    const nmo_behavior_state_t *state =
        (const nmo_behavior_state_t *)source->state(source->user, behavior_id);
    if (state == NULL || !nmo_guid_equals(state->block_guid, NMO_BEHAVIOR_OP_BLOCK_GUID) ||
        state->local_parameters.count < 3) {
        return NMO_ERR_NOT_FOUND;
    }

    nmo_guid_t guid = NMO_GUID(0u, 0u);
    if (!op_block_read_local_dword(source, state, 1, &guid.d1) ||
        !op_block_read_local_dword(source, state, 2, &guid.d2) ||
        nmo_guid_is_null(guid)) {
        return NMO_ERR_NOT_FOUND;
    }
    *out_guid = guid;
    return NMO_OK;
}

nmo_status_t nmo_behavior_op_block_operation_guid(
    nmo_document_t *document,
    nmo_object_id_t behavior_id,
    nmo_guid_t *out_guid)
{
    if (document == NULL || out_guid == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    *out_guid = NMO_GUID(0u, 0u);
    nmo_object_source_t source;
    nmo_status_t status = nmo_document_object_source(document, &source);
    /* A document whose objects cannot be read holds no Op block */
    return status == NMO_OK
               ? nmo_behavior_op_block_operation_guid_from(&source, behavior_id, out_guid)
               : NMO_ERR_NOT_FOUND;
}
