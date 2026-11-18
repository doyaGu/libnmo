/** Host run state; graph activation and document construction stay independent. */
#include "../engine_internal.h"

void eng_lifecycle_notify(nmo_engine_t *engine, uint32_t message)
{
    for (size_t i = 0; i < engine->nodes.count; i++) {
        if (engine->nodes.data[i].uses_function && engine->nodes.data[i].owner != 0 &&
            eng_map_get(&engine->destroyed, engine->nodes.data[i].id) < 0) {
            eng_block_callback(engine, (int32_t)i, message);
        }
    }
}

bool nmo_engine_is_playing(const nmo_engine_t *engine)
{
    return engine != NULL && engine->started && engine->playing;
}

nmo_status_t nmo_engine_pause(nmo_engine_t *engine)
{
    if (engine == NULL) return NMO_ERR_INVALID_ARGUMENT;
    if (!engine->started) return NMO_ERR_INVALID_STATE;
    if (engine->playing) {
        eng_lifecycle_notify(engine, NMO_ENGINE_MSG_PAUSE);
        engine->playing = false;
    }
    return NMO_OK;
}

nmo_status_t nmo_engine_play(nmo_engine_t *engine)
{
    if (engine == NULL) return NMO_ERR_INVALID_ARGUMENT;
    if (!engine->started) return NMO_ERR_INVALID_STATE;
    if (!engine->playing) {
        engine->playing = true;
        eng_lifecycle_notify(engine, NMO_ENGINE_MSG_RESUME);
    }
    return NMO_OK;
}
