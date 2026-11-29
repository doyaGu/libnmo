/**
 * @file subsystems.c
 * @brief The table of the engine's built-in subsystems (engine_subsystem.h).
 *
 * The forget_object order is the order object destruction has always
 * dropped references in: camera targets before the entity hierarchy lets
 * go of the object, then the render state, synchros and sounds.
 */

#include "../engine_internal.h"
#include "../engine_subsystem.h"

static const eng_subsystem_t subsystems[] = {
    {"cameras", eng_camera_forget_object, NULL},
    {"curves", eng_curve_forget_object, eng_free_curves},
    {"portals", eng_portals_forget_object, eng_free_portals},
    {"entities", eng_entity_destroy, eng_free_entities},
    {"2d entities", eng_2d_destroy, NULL},
    {"materials", eng_material_forget_texture, NULL},
    {"synchros", eng_synchros_forget_object, eng_free_synchros},
    {"sounds", eng_sound_forget_object, eng_free_sounds},
    {"midi", NULL, eng_free_midi},
    {"textures", NULL, eng_free_textures},
    {"animations", NULL, eng_free_animations},
    {"characters", NULL, eng_free_characters},
    {"kinematics", NULL, eng_free_kinematics},
    {"floors", NULL, eng_free_floors},
    {"grids", NULL, eng_free_grids},
    {"host", NULL, eng_free_host},
    {"render", NULL, eng_free_render},
};

void eng_subsystems_forget_object(nmo_engine_t *engine, nmo_object_id_t id)
{
    for (size_t i = 0; i < sizeof(subsystems) / sizeof(*subsystems); i++) {
        if (subsystems[i].forget_object != NULL) subsystems[i].forget_object(engine, id);
    }
}

void eng_subsystems_free(nmo_engine_t *engine)
{
    for (size_t i = 0; i < sizeof(subsystems) / sizeof(*subsystems); i++) {
        if (subsystems[i].free != NULL) subsystems[i].free(engine);
    }
}
