/**
 * @file terratools.c
 * @brief Registering the Terratools pack: the TT_* building block DLLs.
 */

#include "terratools.h"

#include <stdlib.h>

static void tt_manager_destroy(nmo_engine_t *engine, void *state)
{
    eng_tt_t *tt = (eng_tt_t *)state;
    eng_free_tt_interface(engine);
    eng_free_emitters(engine);
    eng_storage_free(engine->region_storage, tt->skies.data);
    eng_storage_free(engine->region_storage, tt->shadows.data);
    eng_storage_free(engine->region_storage, tt->real_shadows.data);
    eng_map_release(&tt->video_textures);
}

/* The Terratools interface and debug managers, and what TT Sky, TT Simple Shadow,
   TT_PreloadTextures and the particle systems keep */
static const eng_manager_desc_t tt_manager = {
    .name = "TT Managers",
    .state_size = sizeof(eng_tt_t),
    .destroy = tt_manager_destroy,
};

eng_tt_t *eng_tt(const nmo_engine_t *engine)
{
    return (eng_tt_t *)eng_manager_state(engine, &tt_manager);
}

nmo_status_t eng_tt_add(nmo_engine_t *engine)
{
    if (eng_tt(engine) != NULL) {
        return NMO_OK;
    }
    eng_tt_t *tt = NULL;
    nmo_status_t status = eng_add_manager(engine, &tt_manager, (void **)&tt);
    if (status == NMO_OK) {
        tt->video_textures.allocator = engine->region_storage;
        tt->task_switch = true; /* InterfaceManager's constructor */
        /* the DLL's initial motor settings */
        tt->motor_volume = 1.0f;
        tt->motor_global_volume = 1.0f;
        tt->motor_bands[0] = (eng_motor_band_t){2.0f, 0.5f, 5.0f, 0.0f, 0.0f, 0.0f};
        tt->motor_bands[1] = (eng_motor_band_t){2.0f, 0.5f, 10.0f, 5.0f, 0.0f, 0.0f};
        tt->motor_bands[2] = (eng_motor_band_t){2.0f, 0.5f, 20.0f, 10.0f, 0.0f, 0.0f};
    }
    return status;
}

/* The DLLs' blocks, in the order they are registered */
static nmo_status_t (*const terratools_sets[])(nmo_engine_t *engine) = {
    eng_register_tt_database,
    eng_register_tt_interface_manager,
    eng_register_tt_toolbox,
    eng_register_tt_gravity,
    eng_register_tt_particles,
};

nmo_status_t nmo_bb_terratools_register(nmo_engine_t *engine)
{
    if (engine == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_status_t status = NMO_OK;
    for (size_t i = 0; status == NMO_OK && i < sizeof(terratools_sets) / sizeof(terratools_sets[0]);
         i++) {
        status = terratools_sets[i](engine);
    }
    return status;
}
