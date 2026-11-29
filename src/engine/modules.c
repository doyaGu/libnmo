/**
 * @file modules.c
 * @brief The engine's composition: the only file that names the modules
 *        (engine_internal.h). The kernel reaches them through the managers and
 *        object kinds this adds and never by name (tests/layering_calls_audit.py).
 */

#include "engine_internal.h"
#include "services/operations/operations.h"
#include "kernel/graph/toolbox.h"
#include "engine/nmo_engine_toolbox.h"

/* The order the engine hooks run in. forget_object drops the references to a destroyed object
   (camera targets, curve points, portals, material textures, synchro participants) before the
   object's own state goes in its kind's pre_delete and the entity hierarchy lets go of it. The frame hooks run in the order the CK managers
   do: input, sound, then MIDI. A module loads sounds, animations, then characters, and a copy
   takes camera, portal, animation, kinematic and character state in that order. */
static const eng_manager_desc_t *const builtin_managers[] = {
    &eng_cameras_desc,
    &eng_curves_desc,
    &eng_portals_desc,
    &eng_entities_desc,
    &eng_materials_desc,
    &eng_sprites3d_desc,
    &eng_entities2d_desc,
    &eng_lights_desc,
    &eng_synchros_desc,
    /* CKInputManager::PreProcess samples the devices first */
    &eng_input_desc,
    /* DX7SoundManager: the sounds move on, then PostProcess places them */
    &eng_sounds_desc,
    /* MidiManager: its sounds move on, then PreProcess and PostProcess */
    &eng_midi_desc,
    &eng_textures_desc,
    &eng_meshes_desc,
    /* Animations load before characters; a copy takes an animation's state, then a kinematic
       chain's, then a character's */
    &eng_animations_desc,
    &eng_kinematics_desc,
    &eng_characters_desc,
    &eng_floors_desc,
    &eng_grids_desc,
    &eng_host_desc,
    &eng_render_desc,
    &eng_environment_desc,
};

/* The object kinds, in the order their hooks run for an object (a saved state's parts are
   taken and put back in this order) */
static const eng_object_kind_t *const builtin_kinds[] = {
    &eng_camera_kind,
    &eng_material_kind,
    &eng_light_kind,
    &eng_sprite3d_kind,
    &eng_entity_2d_kind,
    &eng_animation_kind,
    &eng_object_animation_kind,
    &eng_grid_kind,
    &eng_place_kind,
    &eng_mesh_kind,
    &eng_character_kind,
    &eng_sound_kind,
    &eng_texture_kind,
    &eng_layer_kind,
    &eng_kinematic_chain_kind,
};

nmo_status_t eng_modules_register(nmo_engine_t *engine)
{
    engine->builtin_operations = &eng_builtin_operations;
    eng_floors_init(engine);
    if (!eng_grids_init(engine)) return NMO_ERR_NOMEM;
    /* Added before the CK managers, so they are destroyed after them */
    for (size_t i = 0; i < sizeof(builtin_managers) / sizeof(*builtin_managers); i++) {
        nmo_status_t status = eng_add_manager(engine, builtin_managers[i], NULL);
        if (status != NMO_OK) return status;
    }
    for (size_t i = 0; i < sizeof(builtin_kinds) / sizeof(*builtin_kinds); i++) {
        nmo_status_t status = eng_add_object_kind(engine, builtin_kinds[i]);
        if (status != NMO_OK) return status;
    }
    nmo_status_t status = eng_register_lifecycle_managers(engine);
    if (status == NMO_OK) status = eng_register_sound_lifecycle(engine);
    if (status == NMO_OK) status = eng_register_input_lifecycle(engine);
    return status;
}

/* The TT toolbox (TT_Toolbox_RT): its state and timer, and the render effects its blocks draw */
nmo_status_t nmo_engine_toolbox_register(nmo_engine_t *engine)
{
    nmo_status_t status = eng_register_toolbox(engine);
    if (status == NMO_OK) status = eng_toolbox_register_render(engine);
    return status;
}
