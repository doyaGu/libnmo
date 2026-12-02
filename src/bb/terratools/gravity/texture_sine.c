/** @file texture_sine.c UV wave controls and phase tracking. */

#include "gravity.h"
#include "engine/sdk/nmo_engine_mesh.h"

#include <math.h>

static nmo_vector2_t read_amplitudes(nmo_engine_block_t *b)
{
    float x = bb_input_float(b, 0, 0.1f);
    float y = bb_input_float(b, 1, 0.1f);
    return (nmo_vector2_t){x, y};
}

int tt_gravity_texture_sine(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    float velocity = bb_input_float(b, 2, 1.0f);
    nmo_object_id_t mesh = nmo_engine_block_target(b);
    int32_t channels = nmo_engine_mesh_authored_channel_count(engine, mesh);
    if (channels < 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    int32_t channel = bb_input_int(b, 3, -1);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    if (channel < -1 || channel >= channels) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, mesh, 0);
    float time = 0.0f;
    nmo_engine_block_get_local_value(b, 1, &time, sizeof(time));
    size_t size = 0;
    int32_t uv_count = 0;
    if (nmo_engine_block_local_data(b, 0, &size, NULL) != NULL &&
        nmo_engine_mesh_prepare_uv_channel(engine, mesh, channel, &uv_count)) {
        const nmo_vector2_t amp = read_amplitudes(b);
        const void *saved = nmo_engine_block_local_data(b, 0, &size, NULL);
        nmo_engine_mesh_sway_uv_precise(engine, mesh, channel, saved, size, &amp, time, velocity);
    }
    time += nmo_engine_block_delta_time(b) * 0.001f;
    const float period = 6.28318530717958647692f;
    if (velocity != 0.0f && fabsf(time * velocity) > period) {
        time -= period / velocity;
    }
    nmo_engine_block_set_local_value(b, 1, &time, sizeof(time));
    return NMO_ENGINE_BR_OK;
}
