/** @file runtime.c Core runtime adapters for BuildingBlocksAddons1. */

#include "../../block_util.h"
#include "addons.h"
#include "core/nmo_allocator_util.h"
#include "engine/sdk/nmo_engine_manager_sdk.h"
#include "engine/sdk/nmo_engine_material.h"
#include "engine/sdk/nmo_engine_object.h"
#include "engine/sdk/nmo_engine_sound.h"
#include "engine/sdk/nmo_engine_time.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"

static bool connected_time_input(nmo_engine_block_t *b, int pos, void *out, size_t size)
{
    return nmo_engine_block_input_source(b, pos) != 0 &&
           nmo_engine_block_get_input_value(b, pos, out, size) == NMO_OK;
}

int bb_addons_time_settings(nmo_engine_block_t *b)
{
    nmo_engine_time_settings_update_t update = {0};
    update.has_frame = connected_time_input(b, 0, &update.frame, sizeof(update.frame));
    update.has_frame_limit = connected_time_input(b, 1, &update.frame_limit, sizeof(update.frame_limit));
    update.has_time_scale = connected_time_input(b, 2, &update.time_scale, sizeof(update.time_scale));
    update.has_behavior_limit =
        connected_time_input(b, 4, &update.behavior_limit, sizeof(update.behavior_limit));
    update.has_min_delta = connected_time_input(b, 5, &update.min_delta, sizeof(update.min_delta));
    update.has_max_delta = connected_time_input(b, 6, &update.max_delta, sizeof(update.max_delta));
    update.has_behavior = connected_time_input(b, 3, &update.behavior, sizeof(update.behavior));
    nmo_engine_apply_time_settings(nmo_engine_block_engine(b), &update);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, 0, 0);
    return NMO_ENGINE_BR_OK;
}

/* VxConfig's key: HKEY_CURRENT_USER\Software\Virtools\UserConfig\<section> */
static char *config_key(nmo_allocator_t *alloc, nmo_engine_block_t *b)
{
    const char *section = bb_input_c_string(b, 0);
    section = section != NULL ? section : "";
    size_t length = strlen(section);
    static const char base[] = "Software\\Virtools\\UserConfig\\";
    char *key = (char *)nmo_alloc(alloc, sizeof(base) + length, 0u);
    if (key != NULL) {
        memcpy(key, base, sizeof(base) - 1u);
        memcpy(key + sizeof(base) - 1u, section, length + 1u);
    }
    return key;
}

/* Read Config: entry Entry of Section into Data (its string value); Entry Not Present (and an
   empty Data) when it is missing or longer than 255 characters. */
int bb_addons_read_config(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_allocator_t *alloc = nmo_engine_host_allocator(engine);
    bb_deactivate_input(b, 0);
    char *key = config_key(alloc, b);
    const char *entry = bb_input_c_string(b, 1);
    const char *value = key != NULL ? nmo_engine_registry_root_value(
        engine, NMO_ENGINE_REGISTRY_CURRENT_USER, key, entry != NULL ? entry : "") : NULL;
    bool ok = value != NULL && strlen(value) < 256u;
    bb_activate_output(b, ok ? 0 : 1);
    if (nmo_engine_block_output_parameter_count(b) > 0) {
        nmo_engine_block_set_output_text(b, 0, ok ? value : "");
    }
    nmo_free(alloc, key);
    return NMO_ENGINE_BR_OK;
}

/* Write Config: Data as text into entry Entry of Section. */
int bb_addons_write_config(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_allocator_t *alloc = nmo_engine_host_allocator(engine);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    char *key = config_key(alloc, b);
    const char *entry = bb_input_c_string(b, 1);
    size_t size = nmo_engine_block_input_text(b, 2, NULL, 0);
    char *text = (char *)nmo_alloc(alloc, size > 0 ? size : 1u, 0u);
    if (key != NULL && text != NULL) {
        text[0] = '\0';
        if (size > 0) {
            nmo_engine_block_input_text(b, 2, text, size);
        }
        nmo_engine_set_registry_root_value(engine, NMO_ENGINE_REGISTRY_CURRENT_USER,
                                           key, entry != NULL ? entry : "", text);
    }
    nmo_free(alloc, text);
    nmo_free(alloc, key);
    return NMO_ENGINE_BR_OK;
}

/* Output To Console: the string, after "<target name> : " with Output Target? (a beep with
   Beep?). */
int bb_addons_output_to_console(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_allocator_t *alloc = nmo_engine_host_allocator(engine);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    const char *text = bb_input_c_string(b, 0);
    text = text != NULL ? text : "";
    bool with_target = bb_input_int(b, 1, 0) != 0, beep = bb_input_int(b, 2, 0) != 0;
    if (!with_target) {
        nmo_engine_console_write(engine, text, beep);
        return NMO_ENGINE_BR_OK;
    }
    nmo_object_id_t target = nmo_engine_block_target(b);
    const char *name = target != 0 ? nmo_engine_object_name(engine, target) : NULL;
    name = name != NULL ? name : "No Target";
    size_t a = strlen(name), c = strlen(text);
    char *line = (char *)nmo_alloc(alloc, a + c + 4u, 0u);
    if (line != NULL) {
        memcpy(line, name, a);
        memcpy(line + a, " : ", 3);
        memcpy(line + a + 3, text, c + 1u);
        nmo_engine_console_write(engine, line, beep);
    }
    nmo_free(alloc, line);
    return NMO_ENGINE_BR_OK;
}

/* Hardware Level: TL and Hardware: the host renders with hardware transform and lighting. */
int bb_addons_hardware_level(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    bb_activate_output(b, 1);
    return NMO_ENGINE_BR_OK;
}

int bb_addons_set_listener_properties(nmo_engine_block_t *b)
{
    nmo_engine_t *rt = nmo_engine_block_engine(b);
    nmo_engine_sound_manager_handle_t manager;
    if (!nmo_engine_sound_manager_capture(rt, &manager)) return NMO_ENGINE_BR_OK;
    nmo_engine_sound_listener_settings_t settings = {0};
    uint32_t mask = 0;
    if (nmo_engine_block_get_input_value(b, 0, &settings.global_gain, sizeof(settings.global_gain)) == NMO_OK) {
        mask |= NMO_ENGINE_SOUND_LISTENER_GAIN;
    }
    if (nmo_engine_block_get_input_value(b, 1, &settings.rolloff_factor, sizeof(settings.rolloff_factor)) == NMO_OK) {
        mask |= NMO_ENGINE_SOUND_LISTENER_ROLLOFF;
    }
    if (nmo_engine_block_get_input_value(b, 2, &settings.doppler_factor, sizeof(settings.doppler_factor)) == NMO_OK) {
        mask |= NMO_ENGINE_SOUND_LISTENER_DOPPLER;
    }
    if (nmo_engine_block_get_input_value(b, 3, &settings.distance_factor, sizeof(settings.distance_factor)) == NMO_OK) {
        mask |= NMO_ENGINE_SOUND_LISTENER_DISTANCE;
    }
    if (!nmo_engine_update_sound_manager_listener(&manager, mask, &settings)) return NMO_ENGINE_BR_OK;
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

int bb_addons_set_material_effect_callback(nmo_engine_block_t *b, uint32_t message)
{
    if (message != NMO_ENGINE_MSG_EDITED) return NMO_ENGINE_BR_OK;
    nmo_engine_material_effect_port_t port;
    if (!nmo_engine_material_effect_port(nmo_engine_block_engine(b), bb_input_int(b, 0, 0), &port)) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    if (nmo_guid_is_null(port.type)) {
        nmo_engine_block_remove_parameter(b, NMO_ENGINE_PARAMETER_INPUT, 4);
        return NMO_ENGINE_BR_OK;
    }
    bool ok = nmo_engine_block_input_parameter_count(b) > 4
        ? nmo_engine_block_retype_input_chain(b, 4, port.type, port.name)
        : nmo_engine_block_insert_parameter(b, NMO_ENGINE_PARAMETER_INPUT, UINT32_MAX, port.type, port.name, false);
    return ok ? NMO_ENGINE_BR_OK : NMO_ENGINE_BR_GENERICERROR;
}

int bb_addons_set_material_effect(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (!nmo_engine_material_prepare(engine, target)) {
        return NMO_ENGINE_BR_OK;
    }
    int32_t effect = bb_input_int(b, 0, 0);
    int32_t generation = 0;
    if (effect == 1 /* VXEFFECT_TEXGEN */ && nmo_engine_block_input_parameter_count(b) > 4) {
        generation = bb_input_int(b, 4, 0);
    }
    nmo_engine_material_set_texgen(engine, target, generation, 0);
    return NMO_ENGINE_BR_OK;
}
