/** @file animation.c Animation Recorder building block. */

#include "../../block_util.h"
#include "addons.h"
#include "core/nmo_allocator_util.h"
#include "engine/sdk/nmo_engine_animation.h"
#include "engine/sdk/nmo_engine_manager_sdk.h"

#include <string.h>

static void *recording_copy(nmo_allocator_t *alloc, const nmo_engine_block_t *block,
                            size_t *out_size, void *stack_buf, size_t stack_cap)
{
    size_t size = 0;
    const void *data = nmo_engine_block_local_data(block, 0, &size, NULL);
    if (!nmo_engine_animation_recording_active(data, size)) return NULL;
    void *buf = size <= stack_cap ? stack_buf : nmo_alloc(alloc, size, 0u);
    if (buf == NULL) return NULL;
    memcpy(buf, data, size);
    *out_size = size;
    return buf;
}

int bb_addons_animation_recorder(nmo_engine_block_t *block)
{
    bool grouped = bb_local_int(block, 1, 0) != 0;
    nmo_object_id_t input = nmo_engine_block_get_input_object(block, 0);
    if (input == 0) return NMO_ENGINE_BR_OK;

    nmo_engine_t *engine = nmo_engine_block_engine(block);
    nmo_allocator_t *alloc = nmo_engine_host_allocator(engine);
    if (bb_input_active(block, 0)) {
        bb_deactivate_input(block, 0);
        bb_activate_output(block, 0);
        if (!nmo_engine_block_has_parameter(block, NMO_ENGINE_PARAMETER_LOCAL, 0)) {
            return NMO_ENGINE_BR_OK;
        }
        size_t size = nmo_engine_animation_recording_size(engine, input, grouped);
        void *buf = size > 0 ? nmo_alloc_zeroed_array(alloc, 1u, size, 0u) : NULL;
        if (buf == NULL || nmo_engine_block_set_local_value(block, 0, buf, size) != NMO_OK) {
            nmo_free(alloc, buf);
            return NMO_ENGINE_BR_OK;
        }
        const char *name = bb_input_c_string(block, 1);
        if (!nmo_engine_animation_recording_begin(engine, buf, size, input, grouped, name)) {
            nmo_free(alloc, buf);
            return NMO_ENGINE_BR_OK;
        }
        nmo_engine_block_set_local_bytes(block, 0, 0, buf, size);
        nmo_free(alloc, buf);
    }

    uint64_t stack_buf[32];
    size_t size = 0;
    void *state = recording_copy(alloc, block, &size, stack_buf, sizeof(stack_buf));
    if (state == NULL) return NMO_ENGINE_BR_OK;

    if (bb_input_active(block, 1)) {
        bb_deactivate_input(block, 1);
        nmo_object_id_t result = 0;
        if (nmo_engine_animation_recording_finish(engine, state, size, grouped, &result)) {
            nmo_engine_block_set_local_bytes(block, 0, 0, state, size);
            nmo_engine_block_set_output_value(block, 0, &result, sizeof(result));
            bb_activate_output(block, 1);
        }
        if (state != stack_buf) nmo_free(alloc, state);
        return NMO_ENGINE_BR_OK;
    }

    nmo_engine_animation_recording_sample(engine, state, size, input, grouped, bb_input_int(block, 2, 1));
    nmo_engine_block_set_local_bytes(block, 0, 0, state, size);
    if (state != stack_buf) nmo_free(alloc, state);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}
