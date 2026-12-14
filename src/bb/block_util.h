/** @file block_util.h Small public-API helpers shared by block packs. */

#ifndef NMO_BB_BLOCK_UTIL_H
#define NMO_BB_BLOCK_UTIL_H

#include "engine/sdk/nmo_engine_block.h"

#include <string.h>

static inline bool bb_input_active(const nmo_engine_block_t *block, int pos)
{
    return nmo_engine_block_is_input_active(block, pos);
}

static inline void bb_deactivate_input(nmo_engine_block_t *block, int pos)
{
    nmo_engine_block_activate_input(block, pos, false);
}

static inline void bb_activate_output(nmo_engine_block_t *block, int pos)
{
    nmo_engine_block_activate_output(block, pos, true);
}

static inline int32_t bb_input_int(nmo_engine_block_t *block, int pos, int32_t fallback)
{
    int32_t value = fallback;
    nmo_engine_block_get_input_value(block, pos, &value, sizeof(value));
    return value;
}

/** Read a terminated string from a parameter, including an empty string. */
static inline const char *bb_input_c_string(nmo_engine_block_t *block, int pos)
{
    size_t size = 0;
    const char *text = nmo_engine_block_input_data(block, pos, &size);
    return text != NULL && memchr(text, '\0', size) != NULL ? text : NULL;
}

static inline bool bb_keep_children(nmo_engine_block_t *block, int pos)
{
    return bb_input_int(block, pos, 1) == 0;
}

static inline float bb_input_float(nmo_engine_block_t *block, int pos, float fallback)
{
    float value = fallback;
    nmo_engine_block_get_input_value(block, pos, &value, sizeof(value));
    return value;
}

static inline void bb_input_vector(nmo_engine_block_t *block, int pos,
                                   float x, float y, float z, float out[3])
{
    out[0] = x;
    out[1] = y;
    out[2] = z;
    nmo_engine_block_get_input_value(block, pos, out, 3u * sizeof(float));
}

static inline int32_t bb_local_int(const nmo_engine_block_t *block, int pos, int32_t fallback)
{
    int32_t value = fallback;
    nmo_engine_block_get_local_value(block, pos, &value, sizeof(value));
    return value;
}

static inline float bb_local_float(const nmo_engine_block_t *block, int pos, float fallback)
{
    float value = fallback;
    nmo_engine_block_get_local_value(block, pos, &value, sizeof(value));
    return value;
}

static inline nmo_status_t bb_set_local_int(nmo_engine_block_t *block, int pos, int32_t value)
{
    return nmo_engine_block_set_local_value(block, pos, &value, sizeof(value));
}

static inline int32_t bb_output_int(const nmo_engine_block_t *block, int pos)
{
    int32_t value = 0;
    nmo_engine_block_get_output_value(block, pos, &value, sizeof(value));
    return value;
}

static inline float bb_output_float(const nmo_engine_block_t *block, int pos)
{
    float value = 0.0f;
    nmo_engine_block_get_output_value(block, pos, &value, sizeof(value));
    return value;
}

static inline nmo_status_t bb_set_output_int(nmo_engine_block_t *block, int pos, int32_t value)
{
    return nmo_engine_block_set_output_value(block, pos, &value, sizeof(value));
}

static inline void bb_set_output_float(nmo_engine_block_t *block, int pos, float value)
{
    nmo_engine_block_set_output_value(block, pos, &value, sizeof(value));
}

typedef struct bb_intrinsic {
    nmo_engine_block_fn function;
    nmo_engine_block_intrinsic_t kind;
    uint32_t caps;
} bb_intrinsic_t;

#define BB_LEAF_CAPS (NMO_ENGINE_BLOCK_NO_TOPOLOGY_MUTATION | NMO_ENGINE_BLOCK_NO_GRAPH_STATE_READ | NMO_ENGINE_BLOCK_NO_REENTRY)

static inline nmo_status_t bb_register_intrinsics(nmo_engine_t *engine,
                                                  const nmo_engine_block_desc_t *blocks, size_t count,
                                                  const bb_intrinsic_t *known, size_t known_count)
{
    for (size_t i = 0; i < count; ++i) {
        uint32_t flags = NMO_ENGINE_BLOCK_CHECKPOINT_SAFE;
        nmo_engine_block_intrinsic_t kind = NMO_ENGINE_INTRINSIC_NONE;
        for (size_t j = 0; j < known_count; ++j) {
            if (blocks[i].function != known[j].function) continue;
            flags |= known[j].caps;
            kind = known[j].kind;
            break;
        }
        nmo_status_t status = nmo_engine_register_block_intrinsic(engine, &blocks[i], flags, kind);
        if (status != NMO_OK) return status;
    }
    return NMO_OK;
}

static inline nmo_status_t bb_register_blocks(nmo_engine_t *engine,
                                              const nmo_engine_block_desc_t *blocks,
                                              size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        nmo_status_t status = nmo_engine_register_block_ex(
            engine, &blocks[i], NMO_ENGINE_BLOCK_CHECKPOINT_SAFE);
        if (status != NMO_OK) return status;
    }
    return NMO_OK;
}

#endif /* NMO_BB_BLOCK_UTIL_H */
