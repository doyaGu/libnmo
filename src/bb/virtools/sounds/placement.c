/**
 * @file placement.c
 * @brief Wave sound position, cone, range, priority and type blocks.
 */

#include "../../block_util.h"
#include "sounds.h"

#include "engine/sdk/nmo_engine_sound.h"

static nmo_object_id_t sound_target(nmo_engine_block_t *block, nmo_engine_sound_settings_t *settings)
{
    bb_deactivate_input(block, 0);
    bb_activate_output(block, 0);
    nmo_object_id_t target = nmo_engine_block_target(block);
    return nmo_engine_sound_get_settings(nmo_engine_block_engine(block), target, settings) ? target : 0;
}

static int report_sound_change(nmo_engine_block_t *block, nmo_object_id_t sound)
{
    nmo_engine_block_emit_event(block, NMO_ENGINE_EVENT_EFFECT, sound, 0);
    return NMO_ENGINE_BR_OK;
}

static int bb_position_sound(nmo_engine_block_t *block)
{
    nmo_object_id_t sound = sound_target(block, NULL);
    if (sound == 0) return NMO_ENGINE_BR_OK;
    nmo_engine_t *engine = nmo_engine_block_engine(block);

    /* Commit the attachment before evaluating the position and direction. */
    nmo_engine_sound_attach(engine, sound, nmo_engine_block_get_input_object(block, 0));
    float position[3], direction[3];
    bb_input_vector(block, 1, 0.0f, 0.0f, 0.0f, position);
    bb_input_vector(block, 2, 0.0f, 0.0f, 1.0f, direction);
    nmo_engine_sound_set_pose(engine, sound, position, direction);
    return report_sound_change(block, sound);
}

static int bb_set_sound_cone_values(nmo_engine_block_t *block)
{
    nmo_engine_sound_settings_t settings;
    nmo_object_id_t sound = sound_target(block, &settings);
    if (sound == 0) return NMO_ENGINE_BR_OK;
    nmo_engine_t *engine = nmo_engine_block_engine(block);

    /* The old cone angles are already in degrees and still pass through the conversion. */
    const float inside = bb_input_float(block, 0, settings.cone[0]);
    nmo_engine_sound_get_settings(engine, sound, &settings);
    const float outside = bb_input_float(block, 1, settings.cone[1]);
    nmo_engine_sound_get_settings(engine, sound, &settings);
    const float gain = bb_input_float(block, 2, settings.cone[2]);
    nmo_engine_sound_set_cone(engine, sound, (float)((double)inside * 57.295776),
                              (float)((double)outside * 57.295776), gain);
    return report_sound_change(block, sound);
}

static int bb_set_sound_range(nmo_engine_block_t *block)
{
    nmo_object_id_t sound = sound_target(block, NULL);
    if (sound == 0) return NMO_ENGINE_BR_OK;
    nmo_engine_t *engine = nmo_engine_block_engine(block);

    nmo_engine_sound_set_min_distance(engine, sound, bb_input_float(block, 0, 1.0f));
    nmo_engine_sound_set_max_distance(engine, sound, bb_input_float(block, 1, 100.0f), true);
    return report_sound_change(block, sound);
}

static int bb_set_priority(nmo_engine_block_t *block)
{
    nmo_engine_sound_settings_t settings;
    nmo_object_id_t sound = sound_target(block, &settings);
    if (sound == 0) return NMO_ENGINE_BR_OK;
    nmo_engine_t *engine = nmo_engine_block_engine(block);

    const float priority = bb_input_float(block, 0, settings.priority);
    nmo_engine_sound_set_control(engine, sound, NMO_ENGINE_SOUND_PRIORITY, priority);
    return report_sound_change(block, sound);
}

static int bb_set_sound_type(nmo_engine_block_t *block)
{
    nmo_engine_sound_settings_t settings;
    nmo_object_id_t sound = sound_target(block, &settings);
    if (sound == 0) return NMO_ENGINE_BR_OK;
    nmo_engine_t *engine = nmo_engine_block_engine(block);

    const uint32_t type = (uint32_t)bb_input_int(block, 0, (int32_t)settings.type);
    nmo_engine_sound_set_type(engine, sound, type);
    return report_sound_change(block, sound);
}

static const nmo_engine_block_desc_t placement_blocks[] = {
    {NMO_GUID_INIT(0x4ba42a5b, 0x3ca030dd), "Position Sound", bb_position_sound, NULL, NULL},
    {NMO_GUID_INIT(0xabf60a8c, 0x0ff91d0d), "Set Sound Cone Values", bb_set_sound_cone_values, NULL, NULL},
    {NMO_GUID_INIT(0x27f50a7c, 0x0ee91d0e), "Set Sound Range", bb_set_sound_range, NULL, NULL},
    {NMO_GUID_INIT(0x159630e5, 0x5a5a26c6), "Set Priority", bb_set_priority, NULL, NULL},
    {NMO_GUID_INIT(0x7734470d, 0x23b221f8), "Set Sound Type", bb_set_sound_type, NULL, NULL},
};

nmo_status_t bb_virtools_register_sound_placement(nmo_engine_t *engine)
{
    return bb_register_blocks(engine, placement_blocks, sizeof(placement_blocks) / sizeof(placement_blocks[0]));
}
