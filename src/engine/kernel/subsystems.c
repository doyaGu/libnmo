/**
 * @file subsystems.c
 * @brief The table of the engine's built-in subsystems (engine_subsystem.h).
 *
 * The forget_object order is the order object destruction has always
 * dropped references in: camera targets before the entity hierarchy lets
 * go of the object, then the render state, synchros and sounds. The frame
 * hooks run in the order the CK managers do: input, sound, then MIDI. A
 * module loads sounds, animations, then characters, and a copy takes camera,
 * portal, animation, kinematic and character state in that order.
 */

#include "../engine_internal.h"
#include "../engine_subsystem.h"

static const eng_subsystem_t subsystems[] = {
    {.name = "cameras", .forget_object = eng_camera_forget_object, .copy_state = eng_cameras_copy_state},
    {.name = "curves", .forget_object = eng_curve_forget_object, .free = eng_free_curves},
    {.name = "portals",
     .forget_object = eng_portals_forget_object,
     .free = eng_free_portals,
     .copy_state = eng_portals_copy_state},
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
     .load = eng_load_sounds,
     .copy_values = eng_sounds_copy_values,
     .begin_frame = eng_sounds_begin_frame,
     .post_process = eng_sounds_end_frame},
    /* MidiManager: its sounds move on, then PreProcess and PostProcess */
    {.name = "midi",
     .free = eng_free_midi,
     .begin_frame = eng_midi_sounds_begin_frame,
     .pre_process = eng_midi_pre_process,
     .post_process = eng_midi_post_process},
    {.name = "textures", .free = eng_free_textures, .copy_values = eng_textures_copy_values},
    {.name = "meshes", .copy_values = eng_meshes_copy_values},
    /* Animations load before characters; a copy takes an animation's state,
       then a kinematic chain's, then a character's */
    {.name = "animations",
     .free = eng_free_animations,
     .load = eng_load_animations,
     .copy_state = eng_animations_copy_state},
    {.name = "kinematics", .free = eng_free_kinematics, .copy_state = eng_kinematics_copy_state},
    {.name = "characters",
     .free = eng_free_characters,
     .load = eng_load_characters,
     .copy_state = eng_characters_copy_state},
    {.name = "floors", .free = eng_free_floors},
    {.name = "grids", .free = eng_free_grids, .copy_values = eng_grids_copy_values},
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

nmo_status_t eng_subsystems_load(nmo_engine_t *engine, const eng_range_t *range)
{
    for (size_t i = 0; i < sizeof(subsystems) / sizeof(*subsystems); i++) {
        if (subsystems[i].load == NULL) continue;
        nmo_status_t status = subsystems[i].load(engine, range);
        if (status != NMO_OK) return status;
    }
    return NMO_OK;
}

bool eng_subsystems_copy_values(nmo_engine_t *engine, nmo_object_id_t original, nmo_object_id_t copy)
{
    for (size_t i = 0; i < sizeof(subsystems) / sizeof(*subsystems); i++) {
        if (subsystems[i].copy_values != NULL && !subsystems[i].copy_values(engine, original, copy)) {
            return false;
        }
    }
    return true;
}

void eng_subsystems_copy_state(nmo_engine_t *engine, nmo_object_id_t original, nmo_object_id_t copy,
                               const eng_copy_t *set)
{
    for (size_t i = 0; i < sizeof(subsystems) / sizeof(*subsystems); i++) {
        if (subsystems[i].copy_state != NULL) subsystems[i].copy_state(engine, original, copy, set);
    }
}
