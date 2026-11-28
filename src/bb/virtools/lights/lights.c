/** @file lights.c Registration for the Lights.dll block suite. */

#include "lights.h"

nmo_status_t bb_virtools_register_lights(nmo_engine_t *engine)
{
    nmo_status_t status = bb_virtools_register_light_settings(engine);
    if (status == NMO_OK) status = bb_virtools_register_light_progression(engine);
    if (status == NMO_OK) status = bb_virtools_register_light_sprite(engine);
    return status;
}
