/**
 * @file modules.c
 * @brief The engine's composition: the only file that names the modules
 *        (engine_internal.h). The kernel reaches them through the managers and
 *        object kinds this adds and never by name (tests/layering_calls_audit.py).
 */

#include "engine_internal.h"
#include "io/audio/audio.h"
#include "io/audio/audio_midi.h"
#include "io/input/input.h"
#include "kernel/entity3d/curve.h"
#include "kernel/graph/synchro.h"
#include "kernel/graph/toolbox.h"
#include "motion/animation/animation.h"
#include "motion/animation/animation_character.h"
#include "motion/floor/floor.h"
#include "motion/grid/grid.h"
#include "motion/kinematic/kinematic.h"
#include "objects/entity2d/entity2d.h"
#include "objects/material/material.h"
#include "objects/mesh/mesh.h"
#include "objects/sprite3d/sprite3d.h"
#include "objects/texture/texture.h"
#include "render/context/context.h"
#include "render/effects/effects.h"
#include "render/environment/environment.h"
#include "render/lighting/lighting.h"
#include "render/view/view.h"
#include "render/visibility/visibility.h"
#include "services/operations/operations.h"
#include "engine/sdk/nmo_engine_toolbox.h"

/* Engine hooks run by their explicit eng_engine_hooks_t::order (input, sound, then MIDI;
   and forget_object, objects_loaded, post_copy in their declared stage order), independent of
   this table's registration order. Built-in modules are still added before the CK managers so
   reverse-registration destroy runs CK managers first. */
static const eng_manager_desc_t *const builtin_managers[] = {
    &eng_cameras_desc,
    &eng_curves_desc,
    &eng_portals_desc,
    &eng_entities_desc,
    &eng_materials_desc,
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
    /* Added before the CK managers, so they are destroyed after them */
    for (size_t i = 0; i < sizeof(builtin_managers) / sizeof(*builtin_managers); i++) {
        nmo_status_t status = eng_add_manager(engine, builtin_managers[i], NULL);
        if (status != NMO_OK) return status;
    }
    if (!eng_grids_init(engine)) return NMO_ERR_NOMEM;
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
