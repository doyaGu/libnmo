/**
 * @file script_activity.c
 * @brief Script and object scheduling blocks.
 */

#include "../../block_util.h"
#include "narratives.h"

#include "type/nmo_type_guids.h"

/* Activate `script`, and with `awake` its owner when it is not active in the scene. */
static void activate_script(nmo_engine_t *engine, nmo_object_id_t script, bool reset, bool awake)
{
    nmo_engine_activate_script(engine, script, true, reset);
    nmo_object_id_t owner = nmo_engine_behavior_owner(engine, script);
    if (awake && owner != 0 && !nmo_engine_object_is_active(engine, owner)) {
        nmo_engine_activate_object(engine, owner, true);
    }
}

static int bb_activate_script(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    if (nmo_guid_equals(nmo_engine_block_input_parameter_type(b, 0), CKPGUID_BOOL)) {
        bool reset = bb_input_int(b, 0, 1) != 0;
        int32_t awake = 1;
        nmo_engine_block_get_local_value(b, 0, &awake, sizeof(awake));
        for (int i = 1; i < nmo_engine_block_input_parameter_count(b); i++) {
            nmo_object_id_t script = nmo_engine_block_get_input_object(b, i);
            if (script != 0) {
                activate_script(engine, script, reset, awake != 0);
            }
        }
        return NMO_ENGINE_BR_OK;
    }
    /* The old version stores the script first but reads Reset before resolving it. */
    bool reset = bb_input_int(b, 1, 1) != 0;
    nmo_object_id_t script = nmo_engine_block_get_input_object(b, 0);
    if (script == 0) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    activate_script(engine, script, reset, true);
    return NMO_ENGINE_BR_OK;
}

static int bb_deactivate_script(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    for (int i = 0; i < nmo_engine_block_input_parameter_count(b); i++) {
        nmo_object_id_t script = nmo_engine_block_get_input_object(b, i);
        if (script != 0) {
            nmo_engine_activate_script(engine, script, false, false);
        }
    }
    return NMO_ENGINE_BR_OK;
}

/* Activate the script, then stay active until it has finished. */
static int bb_execute_script(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t script = nmo_engine_block_get_input_object(b, 1);
    if (script == 0) {
        bb_activate_output(b, 0);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        nmo_engine_block_activate_output(b, 0, false);
        int32_t awake = 1;
        nmo_engine_block_get_local_value(b, 0, &awake, sizeof(awake));
        activate_script(engine, script, bb_input_int(b, 0, 0) != 0, awake != 0);
        return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    }
    if (!nmo_engine_behavior_is_active(engine, script)) {
        bb_activate_output(b, 0);
        return NMO_ENGINE_BR_OK;
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/* Activate Object: the object in the scene, and with "Activate All Scripts" its scripts. */
static int bb_activate_object(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t object = nmo_engine_block_get_input_object(b, 0);
    if (object == 0) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    bool reset = bb_input_int(b, 1, 0) != 0;
    nmo_engine_activate_object(engine, object, true);
    if (bb_input_int(b, 2, 0) == 0) {
        return NMO_ENGINE_BR_OK;
    }
    bool reset_scripts = bb_input_int(b, 3, reset ? 1 : 0) != 0; /* "Reset ?" before version 2 */
    nmo_engine_activate_object_scripts(engine, object, reset_scripts);
    return NMO_ENGINE_BR_OK;
}

static int bb_deactivate_object(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t object = nmo_engine_block_get_input_object(b, 0);
    if (object == 0) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    nmo_engine_activate_object(nmo_engine_block_engine(b), object, false);
    return NMO_ENGINE_BR_OK;
}

/*
 * Call Script: run the referenced Behavior now, within this block. With "Wait For
 * Completion?" until it ends (deactivating it after too many runs or an
 * infinite loop), else one frame of it; either way it ends inactive.
 */
static int bb_call_script(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t script_id = nmo_engine_block_get_input_object(b, 1);
    if (script_id == 0 || !nmo_engine_behavior_exists(engine, script_id)) {
        bb_activate_output(b, 0);
        return NMO_ENGINE_BR_OK; /* In stays active, as in CK2 */
    }
    if (bb_input_int(b, 0, 0) != 0) {
        nmo_engine_reset_behavior_for_call(engine, script_id);
    }
    nmo_engine_call_behavior(engine, script_id, bb_input_int(b, 2, 1) != 0);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

static const nmo_engine_block_desc_t blocks[] = {
    {NMO_GUID_INIT(0x4c7e7bc3, 0x0b693155), "Activate Script", bb_activate_script, NULL, NULL},
    {NMO_GUID_INIT(0x14367c05, 0x635b24f9), "Deactivate Script", bb_deactivate_script, NULL, NULL},
    {NMO_GUID_INIT(0x706c5a40, 0x5bb31a0b), "Execute Script", bb_execute_script, NULL, NULL},
    {NMO_GUID_INIT(0x5f003fba, 0x5e574f60), "Activate Object", bb_activate_object, NULL, NULL},
    {NMO_GUID_INIT(0x160f4b7d, 0x67de224e), "Deactivate Object", bb_deactivate_object, NULL, NULL},
    {NMO_GUID_INIT(0x1a7d5b17, 0x70630fed), "Call Script", bb_call_script, NULL, NULL},
};

nmo_status_t bb_virtools_register_narratives_scripts(nmo_engine_t *engine)
{
    return bb_register_blocks(engine, blocks, sizeof(blocks) / sizeof(blocks[0]));
}
