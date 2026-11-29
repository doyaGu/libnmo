/** @file toolbox_state.c Shared toolbox debug, timer, texture and motor state. */
#include "../engine_toolbox.h"
#include "engine/nmo_engine_toolbox.h"
#include "time_internal.h"

static void toolbox_manager_destroy(nmo_engine_t *engine, void *state)
{
    (void)engine;
    toolbox_state_t *tt = state;
    eng_map_release(&tt->video_textures);
}

/* Debug, texture and motor state shared by the toolbox blocks. */
static const eng_manager_desc_t toolbox_manager = {
    .name = "TT Toolbox",
    .state_size = sizeof(toolbox_state_t),
    .destroy = toolbox_manager_destroy,
};

toolbox_state_t *eng_toolbox_state(const nmo_engine_t *engine)
{
    return (toolbox_state_t *)eng_manager_state(engine, &toolbox_manager);
}

static nmo_status_t register_toolbox_state(nmo_engine_t *engine)
{
    if (eng_toolbox_state(engine) != NULL) {
        return NMO_OK;
    }
    toolbox_state_t *tt = NULL;
    nmo_status_t status = eng_add_manager(engine, &toolbox_manager, (void **)&tt);
    if (status == NMO_OK) {
        tt->video_textures.allocator = engine->region_storage;
        /* Initialize the DLL's motor settings. */
        tt->motor_volume = 1.0f;
        tt->motor_global_volume = 1.0f;
        tt->motor_bands[0] = (motor_band_t){2.0f, 0.5f, 5.0f, 0.0f, 0.0f, 0.0f};
        tt->motor_bands[1] = (motor_band_t){2.0f, 0.5f, 10.0f, 5.0f, 0.0f, 0.0f};
        tt->motor_bands[2] = (motor_band_t){2.0f, 0.5f, 20.0f, 10.0f, 0.0f, 0.0f};
    }
    return status;
}

nmo_status_t nmo_engine_toolbox_register(nmo_engine_t *engine)
{
    nmo_status_t status = register_toolbox_state(engine);
    if (status == NMO_OK) status = eng_register_toolbox_timer(engine);
    if (status == NMO_OK) status = eng_toolbox_register_render(engine);
    return status;
}

bool nmo_engine_debug_mode(const nmo_engine_t *engine)
{
    const toolbox_state_t *state = eng_toolbox_state(engine);
    return state != NULL && state->debug_mode;
}

void nmo_engine_set_debug_mode(nmo_engine_t *engine, bool enabled)
{
    toolbox_state_t *state = eng_toolbox_state(engine);
    if (state != NULL) state->debug_mode = enabled;
}
