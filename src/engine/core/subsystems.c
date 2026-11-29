/**
 * @file subsystems.c
 * @brief The table of the engine's built-in subsystems (engine_subsystem.h).
 *
 * The forget_object order is the order object destruction has always
 * dropped references in: camera targets before the entity hierarchy lets
 * go of the object, then the render state, synchros and sounds. The frame
 * hooks run in the order the CK managers do: input, sound, then MIDI.
 */

#include "../engine_internal.h"
#include "../engine_subsystem.h"

static const eng_subsystem_t subsystems[] = {
    {.name = "cameras", .forget_object = eng_camera_forget_object},
    {.name = "curves", .forget_object = eng_curve_forget_object, .free = eng_free_curves},
    {.name = "portals", .forget_object = eng_portals_forget_object, .free = eng_free_portals},
    {.name = "entities", .forget_object = eng_entity_destroy, .free = eng_free_entities},
    {.name = "2d entities", .forget_object = eng_2d_destroy},
    {.name = "materials", .forget_object = eng_material_forget_texture},
    {.name = "synchros", .forget_object = eng_synchros_forget_object, .free = eng_free_synchros},
    /* CKInputManager::PreProcess samples the devices first */
    {.name = "input", .begin_frame = eng_input_begin_frame},
    /* DX7SoundManager: the sounds move on, then PostProcess places them */
    {.name = "sounds",
     .forget_object = eng_sound_forget_object,
     .free = eng_free_sounds,
     .begin_frame = eng_sounds_begin_frame,
     .post_process = eng_sounds_end_frame},
    /* MidiManager: its sounds move on, then PreProcess and PostProcess */
    {.name = "midi",
     .free = eng_free_midi,
     .begin_frame = eng_midi_sounds_begin_frame,
     .pre_process = eng_midi_pre_process,
     .post_process = eng_midi_post_process},
    {.name = "textures", .free = eng_free_textures},
    {.name = "animations", .free = eng_free_animations},
    {.name = "characters", .free = eng_free_characters},
    {.name = "kinematics", .free = eng_free_kinematics},
    {.name = "floors", .free = eng_free_floors},
    {.name = "grids", .free = eng_free_grids},
    {.name = "host", .free = eng_free_host},
    {.name = "render", .free = eng_free_render},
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

void eng_subsystems_begin_frame(nmo_engine_t *engine)
{
    for (size_t i = 0; i < sizeof(subsystems) / sizeof(*subsystems); i++) {
        if (subsystems[i].begin_frame != NULL) subsystems[i].begin_frame(engine);
    }
}

void eng_subsystems_pre_process(nmo_engine_t *engine)
{
    for (size_t i = 0; i < sizeof(subsystems) / sizeof(*subsystems); i++) {
        if (subsystems[i].pre_process != NULL) subsystems[i].pre_process(engine);
    }
}

void eng_subsystems_post_process(nmo_engine_t *engine)
{
    for (size_t i = 0; i < sizeof(subsystems) / sizeof(*subsystems); i++) {
        if (subsystems[i].post_process != NULL) subsystems[i].post_process(engine);
    }
}
