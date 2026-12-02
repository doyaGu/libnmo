/** @file objects.c TT Toolbox objects blocks. */

#include "blocks.h"
#include "engine/sdk/nmo_engine_object.h"
#include "engine/nmo_engine_render.h"

/* TT_GetZOrder: the target's rendering priority */
int tt_toolbox_get_z_order(nmo_engine_block_t *b)
{
    nmo_object_id_t target = toolbox_target_entity(b);
    if (target == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    bb_set_output_int(b, 0, nmo_engine_entity_hierarchy_z_order(nmo_engine_block_engine(b), target));
    return NMO_ENGINE_BR_OK;
}

/* TT ChildrenIterator: Reset counts the target's children, then each Next gives the next one */
int tt_toolbox_children_iterator(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t target = toolbox_target_entity(b);
    if (target == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    int32_t index = bb_output_int(b, 2);
    int32_t count = nmo_engine_entity_immediate_child_count(engine, target);
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        index = 0;
        bb_set_output_int(b, 0, count);
    } else {
        bb_deactivate_input(b, 1);
        index++;
    }
    nmo_object_id_t id = nmo_engine_entity_immediate_child(engine, target, index);
    if (index >= 0 && index < count && id != 0) {
        nmo_engine_block_set_output_value(b, 1, &id, sizeof(id));
        bb_set_output_int(b, 2, index);
        bb_activate_output(b, 1);
    } else {
        bb_activate_output(b, 0);
    }
    return NMO_ENGINE_BR_OK;
}

/* Yes (with No off) or No (with Yes off) */
static int yes_or_no(nmo_engine_block_t *b, bool yes)
{
    bb_deactivate_input(b, 0);
    nmo_engine_block_activate_output(b, 0, yes);
    nmo_engine_block_activate_output(b, 1, !yes);
    return NMO_ENGINE_BR_OK;
}

/* TT_IsObjectActive: whether the object is active in the scene */
int tt_toolbox_is_object_active(nmo_engine_block_t *b)
{
    nmo_object_id_t object = nmo_engine_block_get_input_object(b, 0);
    if (object == 0) return NMO_ENGINE_BR_PARAMETERERROR;
    return yes_or_no(b, nmo_engine_object_is_active(nmo_engine_block_engine(b), object));
}

/* TT_IsObjectVisible: whether the object is shown */
int tt_toolbox_is_object_visible(nmo_engine_block_t *b)
{
    nmo_object_id_t object = nmo_engine_block_get_input_object(b, 0);
    if (object == 0) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    return yes_or_no(b, nmo_engine_object_is_visible(nmo_engine_block_engine(b), object));
}

/* TT_IsScriptActive: whether the script is active; a parameter error ("No script") without one */
int tt_toolbox_is_script_active(nmo_engine_block_t *b)
{
    nmo_object_id_t script = nmo_engine_block_get_input_object(b, 0);
    if (script == 0) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    return yes_or_no(b, nmo_engine_behavior_is_active(nmo_engine_block_engine(b), script));
}

/* TT Activate Object: the object active in the scene; with Activate All Scripts its scripts, reset when asked */
int tt_toolbox_activate_object(nmo_engine_block_t *b)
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
    if (bb_input_int(b, 2, 0) != 0) {
        nmo_engine_activate_object_scripts(engine, object, reset);
    }
    return NMO_ENGINE_BR_OK;
}

/*
 * TT Restore Dynamic IC: the target's initial condition read back (a dynamic
 * object keeping its mesh); with Hierarchy, as in the DLL, its first child's,
 * once for each child (a dynamic one put back under the target). The DLL
 * loops forever when that child has no initial condition: here it stops.
 */
int tt_toolbox_restore_dynamic_ic(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    bool restore_children = nmo_engine_restore_dynamic_condition(engine, target);
    uint8_t hierarchy = 0;
    nmo_engine_block_get_input_value(b, 0, &hierarchy, sizeof(hierarchy));
    if (restore_children && hierarchy != 0) {
        nmo_engine_restore_first_child_conditions(engine, target);
    }
    return NMO_ENGINE_BR_OK;
}
