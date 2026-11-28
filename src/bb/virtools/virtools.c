/**
 * @file virtools.c
 * @brief Registering the Virtools pack: the stock building block DLLs.
 */

#include "virtools.h"
#include "../toolbox_registration.h"

/* The DLLs' blocks, in the order they are registered */
static nmo_status_t (*const virtools_sets[])(nmo_engine_t *engine) = {
    bb_virtools_register_logics_streaming,
    bb_virtools_register_logics_test,
    bb_virtools_register_logics_calculator,
    bb_virtools_register_logics_interpolator,
    bb_virtools_register_logics_loops,
    bb_virtools_register_logics_message,
    bb_virtools_register_logics_array,
    bb_virtools_register_logics_groups,
    bb_virtools_register_logics_strings,
    bb_virtools_register_logics_attribute,
    bb_virtools_register_narratives,
    bb_virtools_register_cameras,
    bb_virtools_register_characters,
    bb_virtools_register_lights,
    bb_virtools_register_world_environments,
    bb_virtools_register_controllers,
    bb_virtools_register_interface,
    bb_virtools_register_sounds,
    bb_virtools_register_sound_spectrum,
    bb_virtools_register_midi,
    bb_virtools_register_materials,
    bb_virtools_register_visuals,
    eng_register_addons,
    bb_virtools_register_lightmap,
    bb_virtools_register_3dtransfo,
    bb_virtools_register_collisions,
    bb_virtools_register_grids,
    bb_virtools_register_mesh_modifiers,
    bb_tt_register_legacy_toolbox,
};

/* Explicit non-default CKBehaviorPrototype masks from the matching NeMo2
 * declarations. The default for the other registrations is CKCB_BEHAVIORALL. */
#define LOAD_CREATE_SETTINGS (NMO_ENGINE_CB_LOAD | NMO_ENGINE_CB_CREATE | NMO_ENGINE_CB_SETTINGSEDITED)
#define LOADER_CALLBACKS (NMO_ENGINE_CB_RESET | NMO_ENGINE_CB_SETTINGSEDITED | NMO_ENGINE_CB_DETACH)
#define MODIFY_COMPONENT_CALLBACKS (NMO_ENGINE_CB_ATTACH | NMO_ENGINE_CB_DETACH | NMO_ENGINE_CB_DELETE | \
                                    NMO_ENGINE_CB_EDITED | NMO_ENGINE_CB_SETTINGSEDITED | NMO_ENGINE_CB_CREATE)

static const struct {
    nmo_guid_t guid;
    uint32_t mask;
} virtools_callback_masks[] = {
    {NMO_GUID_INIT(0x07610f4d, 0x69747b9d), LOAD_CREATE_SETTINGS}, /* Keyboard Camera Orbit */
    {NMO_GUID_INIT(0x2356342f, 0x9542674f), LOAD_CREATE_SETTINGS}, /* Mouse Camera Orbit */
    {NMO_GUID_INIT(0x400f0e6f, 0x72822162), LOAD_CREATE_SETTINGS}, /* Joystick Camera Orbit */
    {NMO_GUID_INIT(0x104d0913, 0x766563dd), LOAD_CREATE_SETTINGS}, /* Generic Camera Orbit */
    {NMO_GUID_INIT(0x055b29fe, 0x662d5ca0), LOAD_CREATE_SETTINGS}, /* 2D Text */
    {NMO_GUID_INIT(0x1f5b2fe7, 0x6d355175), LOAD_CREATE_SETTINGS}, /* 3D Text */
    {NMO_GUID_INIT(0x473167b6, 0x48f75a1d), LOAD_CREATE_SETTINGS}, /* Pixel Value */
    {NMO_GUID_INIT(0x5fb70201, 0x65595af3), NMO_ENGINE_CB_LOAD | NMO_ENGINE_CB_SETTINGSEDITED}, /* Statistics */
    {NMO_GUID_INIT(0x4bcd2f9d, 0x382652e2), NMO_ENGINE_CB_LOAD | NMO_ENGINE_CB_EDITED}, /* Create String */
    {NMO_GUID_INIT(0xe5b234f3, 0x35fbacf7), MODIFY_COMPONENT_CALLBACKS}, /* Modify Component */
    {NMO_GUID_INIT(0x3bd73009, 0x7aa01dac), NMO_ENGINE_CB_EDITED}, /* Set Material Effect */
    {NMO_GUID_INIT(0x3f6b0ac7, 0x47d20f78), NMO_ENGINE_CB_EDITED}, /* Object Copy */
    {NMO_GUID_INIT(0x02bc537c, 0x147c22e0), LOADER_CALLBACKS}, /* Sound Load */
    {NMO_GUID_INIT(0x00e85ab1, 0x312a731c), LOADER_CALLBACKS}, /* Texture Load */
    {NMO_GUID_INIT(0x00e85ae1, 0x317a771c), LOADER_CALLBACKS}, /* sprite Load */
};

nmo_status_t nmo_bb_virtools_register(nmo_engine_t *engine)
{
    if (engine == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_status_t status = NMO_OK;
    for (size_t i = 0; status == NMO_OK && i < sizeof(virtools_sets) / sizeof(virtools_sets[0]); i++) {
        status = virtools_sets[i](engine);
    }
    for (size_t i = 0; status == NMO_OK &&
         i < sizeof(virtools_callback_masks) / sizeof(virtools_callback_masks[0]); i++) {
        status = nmo_engine_configure_block_callback(engine, virtools_callback_masks[i].guid,
                                                     virtools_callback_masks[i].mask, NULL);
    }
    return status;
}
