#include "object/builtin/nmo_timemanager_schemas.h"
#include "format/nmo_chunk_api.h"

#define CK_STATESAVE_TIMEMANAGER 0x80u

nmo_status_t nmo_timemanager_read(nmo_chunk_t *chunk, nmo_timemanager_state_t *state)
{
    if (chunk == NULL || state == NULL) return NMO_ERR_INVALID_ARGUMENT;
    size_t words;
    NMO_RETURN_IF_ERROR(nmo_chunk_seek_identifier_with_size(chunk, CK_STATESAVE_TIMEMANAGER, &words));
    if (words < 5u) return NMO_ERR_TRUNCATED_CHUNK;
    nmo_timemanager_state_t value = *state;
    NMO_RETURN_IF_ERROR(nmo_chunk_read_float(chunk, &value.frame_rate));
    NMO_RETURN_IF_ERROR(nmo_chunk_read_float(chunk, &value.behavior_rate));
    NMO_RETURN_IF_ERROR(nmo_chunk_read_float(chunk, &value.max_delta_rate));
    NMO_RETURN_IF_ERROR(nmo_chunk_read_float(chunk, &value.time_scale));
    NMO_RETURN_IF_ERROR(nmo_chunk_read_dword(chunk, &value.limit_options));
    value.has_min_delta = words > 5u;
    if (value.has_min_delta) {
        NMO_RETURN_IF_ERROR(nmo_chunk_read_float(chunk, &value.min_delta));
    }
    *state = value;
    return NMO_OK;
}

nmo_status_t nmo_timemanager_write(nmo_chunk_t *chunk, const nmo_timemanager_state_t *state)
{
    if (chunk == NULL || state == NULL) return NMO_ERR_INVALID_ARGUMENT;
    NMO_RETURN_IF_ERROR(nmo_chunk_write_identifier(chunk, CK_STATESAVE_TIMEMANAGER));
    NMO_RETURN_IF_ERROR(nmo_chunk_write_float(chunk, state->frame_rate));
    NMO_RETURN_IF_ERROR(nmo_chunk_write_float(chunk, state->behavior_rate));
    NMO_RETURN_IF_ERROR(nmo_chunk_write_float(chunk, state->max_delta_rate));
    NMO_RETURN_IF_ERROR(nmo_chunk_write_float(chunk, state->time_scale));
    NMO_RETURN_IF_ERROR(nmo_chunk_write_dword(chunk, state->limit_options));
    return state->has_min_delta ? nmo_chunk_write_float(chunk, state->min_delta) : NMO_OK;
}
