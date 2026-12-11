/** @file nmo_timemanager_schemas.h
 *  @brief CKTimeManager level settings (section 0x80). */
#ifndef NMO_TIMEMANAGER_SCHEMAS_H
#define NMO_TIMEMANAGER_SCHEMAS_H
#include "format/nmo_chunk.h"

#define NMO_TIMEMANAGER_SCHEMAS_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_TIMEMANAGER_SCHEMAS_API_TIER NMO_API_TIER_PUBLIC_PROTOCOL

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nmo_timemanager_state {
    float frame_rate, behavior_rate, max_delta_rate, time_scale;
    uint32_t limit_options;
    float min_delta;
    bool has_min_delta;
} nmo_timemanager_state_t;

/** Read the settings into an initialized state. Older records omit min_delta. */
NMO_API nmo_status_t nmo_timemanager_read(nmo_chunk_t *chunk, nmo_timemanager_state_t *state);
NMO_API nmo_status_t nmo_timemanager_write(nmo_chunk_t *chunk, const nmo_timemanager_state_t *state);

#ifdef __cplusplus
}
#endif
#endif
