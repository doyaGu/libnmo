/**
 * @file narratives.c
 * @brief Object lifecycle, state and scene blocks.
 */

#include "../../block_util.h"
#include "narratives.h"

#include "engine/nmo_engine_object.h"
#include "engine/nmo_engine_scene.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"
#include "type/nmo_type_guids.h"

#include <stdlib.h>
#include <string.h>

/* The Dynamic setting of Object Load, Object Copy and Object Create (local 0, TRUE by default) */
static bool dynamic_setting(nmo_engine_block_t *b)
{
    int32_t dynamic = 1;
    nmo_engine_block_get_local_value(b, 0, &dynamic, sizeof(dynamic));
    return dynamic != 0;
}

static int cb_object_load(nmo_engine_block_t *b, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_RESET) nmo_engine_block_clear_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/*
 * Object Load (ObjectLoader): Load reads the file into the level, Loaded with
 * its objects (an object array output) and the master object (named, or the
 * last root entity of the filter class), or Failed. Unload destroys what the
 * last Load loaded. With Dynamic the objects load as dynamic objects.
 */
static int bb_object_load(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        const char *name = bb_input_c_string(b, 0);
        const char *master_name = bb_input_c_string(b, 1);
        uint32_t filter = (uint32_t)bb_input_int(b, 2, NMO_CID_3DOBJECT);
        bool add_to_scene = bb_input_int(b, 3, 1) != 0;
        int32_t file = -1;
        if (name == NULL ||
            nmo_engine_load_objects(engine, name, dynamic_setting(b), add_to_scene, &file) != NMO_OK) {
            bb_activate_output(b, 2);
            return NMO_ENGINE_BR_OK;
        }
        bb_activate_output(b, 0);
        int32_t count = nmo_engine_loaded_object_count(engine, file);
        uint32_t *ids = (uint32_t *)calloc(count > 0 ? (size_t)count : 1u, sizeof(uint32_t));
        if (ids == NULL) {
            return NMO_ENGINE_BR_GENERICERROR;
        }
        nmo_object_id_t master = 0;
        size_t kept = 0;
        for (int32_t i = 0; i < count; i++) {
            nmo_object_id_t id = nmo_engine_loaded_object(engine, file, i);
            uint32_t class_id = (uint32_t)nmo_engine_object_class(engine, id);
            /* CKFile::FinishLoading reports behavioral objects and animations.
               The loaded graph still owns its scripts, links and parameters. */
            if (!nmo_engine_class_is_derived_from(engine, class_id, NMO_CID_BEOBJECT) &&
                !nmo_engine_class_is_derived_from(engine, class_id, NMO_CID_OBJECTANIMATION) &&
                !nmo_engine_class_is_derived_from(engine, class_id, NMO_CID_ANIMATION))
                continue;
            ids[kept++] = id;
            if (class_id != filter && !nmo_engine_class_is_derived_from(engine, class_id, filter)) {
                continue;
            }
            if (master_name != NULL && master_name[0] != '\0') {
                const char *object_name = nmo_engine_object_name(engine, id);
                if (object_name != NULL && strcmp(object_name, master_name) == 0) {
                    master = id;
                }
            } else if (nmo_engine_object_has_root_placement(engine, id)) {
                master = id;
            }
        }
        if (kept > 0) {
            nmo_engine_block_set_output_value(b, 0, ids, kept * sizeof(*ids));
        } else {
            nmo_engine_block_clear_output(b, 0);
        }
        free(ids);
        uint32_t master_id = (uint32_t)master;
        nmo_engine_block_set_output_value(b, 1, &master_id, sizeof(master_id));
    }
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        size_t size;
        const uint8_t *loaded = nmo_engine_block_output_data(b, 0, &size);
        if (loaded != NULL) {
            for (size_t k = 0; loaded != NULL && k < size / sizeof(uint32_t); ++k) {
                uint32_t id;
                memcpy(&id, loaded + k * sizeof(id), sizeof(id));
                nmo_engine_destroy_object(engine, (nmo_object_id_t)id);
                loaded = nmo_engine_block_output_data(b, 0, &size);
            }
            nmo_engine_block_clear_output(b, 0);
        }
    }
    return NMO_ENGINE_BR_OK;
}

/* Restore IC: the target's initial condition in the scene, if it has one. */
static int bb_restore_ic(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_engine_restore_initial_condition(nmo_engine_block_engine(b), target);
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, target, 0);
    return NMO_ENGINE_BR_OK;
}

/* The classes TT Restore IC and TT Save IC take the hierarchy of (the 3D entity classes, as such) */
static bool tt_ic_hierarchy_class(uint32_t class_id)
{
    switch (class_id) {
    case NMO_CID_3DENTITY:
    case NMO_CID_CAMERA:
    case NMO_CID_TARGETCAMERA:
    case NMO_CID_CURVEPOINT:
    case NMO_CID_SPRITE3D:
    case NMO_CID_LIGHT:
    case NMO_CID_TARGETLIGHT:
    case NMO_CID_CHARACTER:
    case NMO_CID_3DOBJECT:
    case NMO_CID_BODYPART:
    case NMO_CID_CURVE:
        return true;
    default:
        return false;
    }
}

static int tt_ic(nmo_engine_block_t *b, bool save)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    if (!save) {
        nmo_engine_restore_initial_condition(engine, target);
    } else {
        nmo_engine_save_initial_condition(engine, target);
    }
    nmo_engine_entity_handle_t entity;
    bool has_entity = nmo_engine_entity_handle(engine, target, &entity);
    uint8_t hierarchy = 0;
    nmo_engine_block_get_input_value(b, 0, &hierarchy, sizeof(hierarchy));
    if (has_entity && hierarchy != 0 &&
        tt_ic_hierarchy_class((uint32_t)nmo_engine_object_class(engine, target))) {
        nmo_engine_apply_descendant_initial_conditions(engine, target, save);
    }
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, target, 0);
    return NMO_ENGINE_BR_OK;
}

static int bb_tt_restore_ic(nmo_engine_block_t *b)
{
    return tt_ic(b, false);
}

static int bb_tt_save_ic(nmo_engine_block_t *b)
{
    return tt_ic(b, true);
}

/*
 * Object Create (ObjectCreator): a new object of the class and name, added
 * to the level, in the Object output (a dynamic object with Dynamic);
 * nothing for a level.
 */
static int bb_object_create(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    uint32_t class_id = (uint32_t)bb_input_int(b, 0, NMO_CID_3DENTITY);
    if (nmo_engine_class_is_derived_from(engine, class_id, NMO_CID_LEVEL)) {
        return NMO_ENGINE_BR_OK;
    }
    const char *name = bb_input_c_string(b, 1);
    nmo_object_id_t id = nmo_engine_object_create(engine, class_id, name, dynamic_setting(b));
    nmo_engine_block_set_output_value(b, 0, &id, sizeof(id));
    return NMO_ENGINE_BR_OK;
}

static int cb_object_copy(nmo_engine_block_t *b, uint32_t message)
{
    if (message != NMO_ENGINE_MSG_EDITED) return NMO_ENGINE_BR_OK;
    for (int i = 1; i < nmo_engine_block_input_parameter_count(b); ++i) {
        if (!nmo_engine_block_match_output_parameter(b, i - 1, i)) return NMO_ENGINE_BR_GENERICERROR;
    }
    return NMO_ENGINE_BR_OK;
}

/*
 * Object Copy (ObjectCopier): copies of the Original inputs (no level), and
 * of what the Dependency Options copy with them, in the outputs in order;
 * the copies active with Awake Object (always before version 2), dynamic
 * objects with Dynamic.
 */
static int bb_object_copy(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    int count = nmo_engine_block_input_parameter_count(b);
    nmo_object_id_t *originals =
        count > 1 ? (nmo_object_id_t *)malloc((size_t)(count - 1) * sizeof(nmo_object_id_t)) : NULL;
    nmo_object_id_t *copies =
        count > 1 ? (nmo_object_id_t *)malloc((size_t)(count - 1) * sizeof(nmo_object_id_t)) : NULL;
    if (count > 1 && (originals == NULL || copies == NULL)) {
        free(originals);
        free(copies);
        return NMO_ENGINE_BR_GENERICERROR;
    }
    int32_t n = 0;
    for (int i = 1; i < count; i++) {
        nmo_object_id_t id = nmo_engine_block_get_input_object(b, i);
        int32_t class_id = id != 0 ? nmo_engine_object_class(engine, id) : 0;
        if (class_id == 0 || nmo_engine_class_is_derived_from(engine, (uint32_t)class_id, NMO_CID_LEVEL)) {
            continue;
        }
        originals[n++] = id;
    }
    nmo_object_id_t options = nmo_engine_block_input_source(b, 0);
    int32_t awake_setting = 1;
    nmo_engine_block_get_local_value(b, 1, &awake_setting, sizeof(awake_setting));
    bool awake = awake_setting != 0 || nmo_engine_block_version(b) < 0x00020000u;
    if (n > 0 && nmo_engine_copy_objects_with_options(engine, originals, n, options, awake,
                                                      dynamic_setting(b), copies) == NMO_OK) {
        for (int32_t i = 0; i < n; i++) {
            uint32_t copy = (uint32_t)copies[i];
            nmo_engine_block_set_output_value(b, i, &copy, sizeof(copy));
        }
    }
    free(originals);
    free(copies);
    return NMO_ENGINE_BR_OK;
}

/*
 * Object Delete (ObjectDeleter): destroys the object (the target, before
 * version 2) with what its Dependency Options delete along.
 */
static int bb_object_delete(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    bool has_object = nmo_engine_block_input_parameter_count(b) > 1;
    nmo_object_id_t object =
        has_object ? nmo_engine_block_get_input_object(b, 0) : nmo_engine_block_target(b);
    if (object == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_object_id_t options = nmo_engine_block_input_source(b, has_object ? 1 : 0);
    nmo_engine_destroy_object_with_options(engine, object, options);
    return NMO_ENGINE_BR_OK;
}

/*
 * Delete Dynamic Objects (DynamicDeleter): every dynamic object (one Object
 * Load, Object Copy or Object Create made with Dynamic) destroyed at the end
 * of the frame (CKContext::DestroyAllDynamicObjects).
 */
static int bb_delete_dynamic_objects(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_destroy_dynamic_objects(nmo_engine_block_engine(b));
    return NMO_ENGINE_BR_OK;
}

/*
 * Activate Global State, Deactivate Global State and Is Global State Active:
 * CKStateObject::EnterState, LeaveState and IsStateActive. Without a state
 * object the DLL throws; the block stops with a parameter error.
 */
static int set_global_state(nmo_engine_block_t *b, bool active)
{
    bb_deactivate_input(b, 0);
    nmo_object_id_t state = nmo_engine_block_get_input_object(b, 0);
    if (!nmo_engine_set_global_state(nmo_engine_block_engine(b), state, active))
        return NMO_ENGINE_BR_PARAMETERERROR;
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

static int bb_activate_global_state(nmo_engine_block_t *b)
{
    return set_global_state(b, true);
}

static int bb_deactivate_global_state(nmo_engine_block_t *b)
{
    return set_global_state(b, false);
}

static int bb_is_global_state_active(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    nmo_object_id_t state = nmo_engine_block_get_input_object(b, 0);
    bool active;
    if (!nmo_engine_global_state(nmo_engine_block_engine(b), state, &active))
        return NMO_ENGINE_BR_PARAMETERERROR;
    bb_activate_output(b, active ? 0 : 1);
    return NMO_ENGINE_BR_OK;
}

/* Set IC: the target's state now is its initial value in the current scene, when it is in it */
static int bb_set_ic(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_engine_save_initial_condition(nmo_engine_block_engine(b), target);
    return NMO_ENGINE_BR_OK;
}

/*
 * Save State and Read State: CKSaveObjectState of the target into the
 * Object State output (the engine's state, by its number), and
 * CKReadObjectState of the Object State input onto the target.
 */
static int bb_save_state(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    uint32_t handle = (uint32_t)bb_output_int(b, 0);
    handle = nmo_engine_object_save_state(nmo_engine_block_engine(b), target, handle);
    if (handle == 0) return NMO_ENGINE_BR_GENERICERROR;
    bb_set_output_int(b, 0, (int32_t)handle);
    return NMO_ENGINE_BR_OK;
}

static int bb_read_state(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    uint32_t handle = (uint32_t)bb_input_int(b, 0, 0);
    if (handle != 0) {
        nmo_engine_object_read_state(nmo_engine_block_engine(b), target, handle);
        nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, target, 0);
    }
    return NMO_ENGINE_BR_OK;
}

/* Object Rename: CKObject::SetName */
static int bb_object_rename(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t target = nmo_engine_block_target(b);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (nmo_engine_object_class(engine, target) == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_engine_object_rename(engine, target, bb_input_c_string(b, 0));
    return NMO_ENGINE_BR_OK;
}

/*
 * Attach Script: a copy of Script (dynamic with Dynamic) moved to the
 * target, in Created Script; with Activate it is activated in the current
 * scene (reset with Reset), and the target too when it is not active.
 */
static int bb_attach_script(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    bool dynamic = bb_input_int(b, 0, 1) != 0;
    nmo_object_id_t script = nmo_engine_block_get_input_object(b, 1);
    if (script == 0) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    nmo_object_id_t copy = 0;
    if (nmo_engine_copy_objects_with_options(engine, &script, 1, 0, false, dynamic, &copy) != NMO_OK ||
        copy == 0) {
        return NMO_ENGINE_BR_GENERICERROR;
    }
    nmo_engine_block_set_output_value(b, 0, &copy, sizeof(copy));
    nmo_engine_attach_copied_script(engine, copy, target);
    bool activate = bb_input_int(b, 2, 1) != 0;
    bool reset = bb_input_int(b, 3, 1) != 0;
    if (activate) {
        nmo_engine_activate_script(engine, copy, true, reset);
        if (!nmo_engine_object_is_active(engine, target)) {
            nmo_engine_activate_object(engine, target, true);
        }
    }
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, target, 0);
    return NMO_ENGINE_BR_OK;
}

/* Dummy0: a prototype without inputs, outputs or function */
static int bb_dummy0(nmo_engine_block_t *b)
{
    (void)b;
    return NMO_ENGINE_BR_OK;
}

static int bb_get_current_scene(nmo_engine_block_t *b)
{
    nmo_object_id_t scene = nmo_engine_current_scene(nmo_engine_block_engine(b));
    nmo_engine_block_set_output_value(b, 0, &scene, sizeof(scene));
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* Add Object To Scene and Remove Object From Scene: the target, in the Scene (the current one) */
static int scene_object(nmo_engine_block_t *b, bool add)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target == 0) return NMO_ENGINE_BR_OWNERERROR;
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t scene = nmo_engine_block_get_input_object(b, 0);
    nmo_object_id_t current = nmo_engine_current_scene(engine);
    if (scene == 0) scene = current;
    if (!nmo_engine_scene_exists(engine, scene)) return NMO_ENGINE_BR_PARAMETERERROR;
    if (nmo_engine_object_class(engine, target) == NMO_CID_SCENE) return NMO_ENGINE_BR_OK;
    bool copy = add && scene != current && bb_input_int(b, 1, 0) != 0;
    nmo_engine_scene_set_membership(engine, scene, target, add, copy);
    if (add && !copy) {
        int32_t activity = bb_input_int(b, 2, CK_SCENEOBJECTACTIVITY_SCENEDEFAULT);
        nmo_engine_scene_set_start_activity(engine, scene, target, activity);
    }
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, target, 0);
    return NMO_ENGINE_BR_OK;
}

static int bb_add_object_to_scene(nmo_engine_block_t *b)
{
    return scene_object(b, true);
}

static int bb_remove_object_from_scene(nmo_engine_block_t *b)
{
    return scene_object(b, false);
}

/*
 * Launch Scene: CKLevel::SetNextActiveScene of the Scene (the level scene
 * without one) with the Activity and Reset options, when it is not the
 * current scene or the reset option is Reset; an old block's boolean
 * activity resets as the scene says when TRUE, does nothing when FALSE.
 */
static int bb_launch_scene(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    int32_t activity = 0, reset = 0;
    if (nmo_guid_equals(nmo_engine_block_input_parameter_type(b, 1), CKPGUID_BOOL)) {
        reset = bb_input_int(b, 1, 0) != 0 ? 0 : 2;
    } else {
        activity = bb_input_int(b, 1, 0);
        reset = bb_input_int(b, 2, 0);
    }
    nmo_engine_request_scene(nmo_engine_block_engine(b), nmo_engine_block_get_input_object(b, 0), activity,
                             reset);
    return NMO_ENGINE_BR_OK;
}

static const nmo_engine_block_desc_t blocks[] = {
    {NMO_GUID_INIT(0x7bd977d7, 0x26396c0c), "Object Load", bb_object_load, cb_object_load, NULL},
    {NMO_GUID_INIT(0x766e4e44, 0x4fac6d52), "Restore IC", bb_restore_ic, NULL, NULL},
    {NMO_GUID_INIT(0x7e0f2f58, 0x232d3109), "TT Restore IC", bb_tt_restore_ic, NULL, NULL},
    {NMO_GUID_INIT(0x30362f34, 0x1935316f), "TT Save IC", bb_tt_save_ic, NULL, NULL},
    {NMO_GUID_INIT(0x271538e6, 0x2fae49ac), "Object Create", bb_object_create, NULL, NULL},
    {NMO_GUID_INIT(0x3f6b0ac7, 0x47d20f78), "Object Copy", bb_object_copy, cb_object_copy, NULL},
    {NMO_GUID_INIT(0x74120ded, 0x76524673), "Object Delete", bb_object_delete, NULL, NULL},
    {NMO_GUID_INIT(0x0cba3195, 0x53440e4c), "Delete Dynamic Objects", bb_delete_dynamic_objects, NULL, NULL},
    {NMO_GUID_INIT(0x373a615b, 0x769a6d53), "Activate Global State", bb_activate_global_state, NULL, NULL},
    {NMO_GUID_INIT(0x520d14a5, 0x797502ae), "Deactivate Global State", bb_deactivate_global_state, NULL,
     NULL},
    {NMO_GUID_INIT(0x04e65bdd, 0x473c3681), "Is Global State Active", bb_is_global_state_active, NULL, NULL},
    {NMO_GUID_INIT(0x72671a24, 0x161a2347), "Set IC", bb_set_ic, NULL, NULL},
    {NMO_GUID_INIT(0x200123d8, 0x65f802b6), "Save State", bb_save_state, NULL, NULL},
    {NMO_GUID_INIT(0x3ab6273f, 0x578f7118), "Read State", bb_read_state, NULL, NULL},
    {NMO_GUID_INIT(0x4cae18cc, 0x03520c5a), "Object Rename", bb_object_rename, NULL, NULL},
    {NMO_GUID_INIT(0x4ca718cc, 0x03520c5a), "Object Rename", bb_object_rename, NULL, NULL},
    {NMO_GUID_INIT(0x1dba5f4a, 0x14481212), "Attach Script", bb_attach_script, NULL, NULL},
    {NMO_GUID_INIT(0xd0b7adf3, 0xd3ff3cf6), "Dummy0", bb_dummy0, NULL, NULL},
    {NMO_GUID_INIT(0x00dc125f, 0x592b00a8), "Get Current Scene", bb_get_current_scene, NULL, NULL},
    {NMO_GUID_INIT(0x4f7d5221, 0x4c852520), "Add Object To Scene", bb_add_object_to_scene, NULL, NULL},
    {NMO_GUID_INIT(0x683925f3, 0x6fdd3f16), "Remove Object From Scene", bb_remove_object_from_scene, NULL,
     NULL},
    {NMO_GUID_INIT(0x188d6d43, 0x169613dd), "Launch Scene", bb_launch_scene, NULL, NULL},
};

nmo_status_t bb_virtools_register_narratives(nmo_engine_t *engine)
{
    nmo_status_t status = bb_virtools_register_narratives_media(engine);
    if (status == NMO_OK) status = bb_virtools_register_narratives_scripts(engine);
    if (status != NMO_OK) return status;
    return bb_register_blocks(engine, blocks, sizeof(blocks) / sizeof(blocks[0]));
}
