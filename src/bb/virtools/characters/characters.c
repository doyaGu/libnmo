/**
 * @file characters.c
 * @brief Pose, blending, animation LOD and object selection blocks.
 */

#include "../../block_util.h"
#include "characters.h"

#include "engine/sdk/nmo_engine_animation.h"
#include "engine/sdk/nmo_engine_camera.h"
#include "engine/sdk/nmo_engine_character.h"
#include "core/nmo_math.h"

static int bb_add_animation(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t character = nmo_engine_block_target(b), animation = nmo_engine_block_get_input_object(b, 0);
    if (character == 0 || !nmo_engine_animation_exists(nmo_engine_block_engine(b), animation))
        return NMO_ENGINE_BR_OK;
    return nmo_engine_character_bind_animation(nmo_engine_block_engine(b), character, animation) == NMO_OK
               ? NMO_ENGINE_BR_OK
               : NMO_ENGINE_BR_GENERICERROR;
}

static int bb_set_animation_frame(nmo_engine_block_t *b)
{
    if (nmo_engine_block_target(b) == 0) return NMO_ENGINE_BR_OWNERERROR;
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t animation = nmo_engine_block_get_input_object(b, 1);
    if (nmo_engine_animation_exists(nmo_engine_block_engine(b), animation))
        nmo_engine_animation_set_frame(nmo_engine_block_engine(b), animation, bb_input_float(b, 0, 0));
    return NMO_ENGINE_BR_OK;
}

static int bb_set_blended_animation_factor(nmo_engine_block_t *b)
{
    nmo_object_id_t animation = nmo_engine_block_get_input_object(b, 0);
    if (nmo_engine_animation_exists(nmo_engine_block_engine(b), animation) &&
        !nmo_engine_animation_set_merge_factor(nmo_engine_block_engine(b), animation,
                                               bb_input_float(b, 1, .5f)))
        return NMO_ENGINE_BR_GENERICERROR;
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

static int bb_create_blended_animation(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t first = nmo_engine_block_get_input_object(b, 0),
                    second = nmo_engine_block_get_input_object(b, 1);
    nmo_object_id_t result = (nmo_object_id_t)bb_output_int(b, 0), character = nmo_engine_block_target(b);
    if (!nmo_engine_animation_exists(nmo_engine_block_engine(b), result)) result = 0;
    if (nmo_engine_animation_exists(nmo_engine_block_engine(b), first) &&
        nmo_engine_animation_exists(nmo_engine_block_engine(b), second))
        result = nmo_engine_keyed_animation_merge(nmo_engine_block_engine(b), first, second,
                                                  bb_local_int(b, 0, 1) != 0);
    if (result != 0 && live_entity(b, character) != 0 && bb_local_int(b, 1, 1) != 0 &&
        nmo_engine_character_add_animation(nmo_engine_block_engine(b), character, result) != NMO_OK)
        return NMO_ENGINE_BR_GENERICERROR;
    return nmo_engine_block_set_output_value(b, 0, &result, sizeof(result)) == NMO_OK
               ? NMO_ENGINE_BR_OK
               : NMO_ENGINE_BR_GENERICERROR;
}

static int bb_create_blended_animation_edited(nmo_engine_block_t *b, uint32_t message)
{
    if (message != NMO_ENGINE_MSG_EDITED) return NMO_ENGINE_BR_OK;
    nmo_object_id_t result = (nmo_object_id_t)bb_output_int(b, 0);
    if (nmo_engine_object_class(nmo_engine_block_engine(b), result) != 0) return NMO_ENGINE_BR_OK;
    nmo_object_id_t first = nmo_engine_block_get_input_object(b, 0),
                    second = nmo_engine_block_get_input_object(b, 1);
    if (!nmo_engine_animation_exists(nmo_engine_block_engine(b), first) ||
        !nmo_engine_animation_exists(nmo_engine_block_engine(b), second))
        return NMO_ENGINE_BR_OK;
    /* The obsolete editor callback omits the factory's boolean argument: its
     * native default is FALSE, which keeps the union of both channel lists. */
    result = nmo_engine_keyed_animation_merge(nmo_engine_block_engine(b), first, second, false);
    if (result != 0 && nmo_engine_character_add_animation(nmo_engine_block_engine(b), nmo_engine_block_owner(b),
                                                          result) != NMO_OK)
        return NMO_ENGINE_BR_GENERICERROR;
    return nmo_engine_block_set_output_value(b, 0, &result, sizeof(result)) == NMO_OK
               ? NMO_ENGINE_BR_OK
               : NMO_ENGINE_BR_GENERICERROR;
}

static int bb_set_animation_step(nmo_engine_block_t *b)
{
    if (nmo_engine_block_target(b) == 0) return NMO_ENGINE_BR_OWNERERROR;
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t animation = nmo_engine_block_get_input_object(b, 1);
    if (nmo_engine_animation_exists(nmo_engine_block_engine(b), animation))
        nmo_engine_animation_set_step(nmo_engine_block_engine(b), animation, bb_input_float(b, 0, 0));
    return NMO_ENGINE_BR_OK;
}

static int bb_set_bodypart_animation_frame(nmo_engine_block_t *b)
{
    nmo_object_id_t body = nmo_engine_block_target(b);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t animation = nmo_engine_block_get_input_object(b, 1);
    if (!nmo_engine_animation_exists(nmo_engine_block_engine(b), animation) ||
        nmo_engine_object_class(nmo_engine_block_engine(b), animation) != NMO_CID_KEYEDANIMATION)
        return NMO_ENGINE_BR_PARAMETERERROR;
    nmo_object_id_t part = nmo_engine_keyed_animation_part(nmo_engine_block_engine(b), animation, body);
    if (part != 0)
        nmo_engine_object_animation_set_frame(nmo_engine_block_engine(b), part, bb_input_float(b, 0, 0), true);
    return NMO_ENGINE_BR_OK;
}

static int bb_exclude_from_animation(nmo_engine_block_t *b)
{
    nmo_object_id_t entity = live_entity(b, nmo_engine_block_target(b));
    if (entity == 0) return NMO_ENGINE_BR_OWNERERROR;
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_entity_ignore_animations(nmo_engine_block_engine(b), entity, bb_input_int(b, 0, 1) != 0,
                                        bb_input_int(b, 1, 1) != 0);
    return NMO_ENGINE_BR_OK;
}

static int bb_animation_lod(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t character = nmo_engine_block_target(b);
    if (live_entity(b, character) == 0) return NMO_ENGINE_BR_OWNERERROR;
    float minimum_distance = bb_input_float(b, 0, 100), maximum_distance = bb_input_float(b, 1, 1000);
    float minimum = bb_input_float(b, 2, 1);
    nmo_vector_t position = {0};
    nmo_engine_entity_position_in_camera_space(nmo_engine_block_engine(b), character, &position);
    float lod =
        1 - (nmo_vector_magnitude(&position) - minimum_distance) / (maximum_distance - minimum_distance);
    if (lod < minimum)
        lod = minimum;
    else if (lod > 1)
        lod = 1;
    nmo_engine_character_set_animation_lod(nmo_engine_block_engine(b), character, lod);
    return NMO_ENGINE_BR_OK;
}

static int bb_set_floor_reference(nmo_engine_block_t *b)
{
    nmo_object_id_t character = nmo_engine_block_target(b);
    if (character == 0) return NMO_ENGINE_BR_OWNERERROR;
    nmo_object_id_t floor = nmo_engine_block_get_input_object(b, 0);
    if (floor != 0) nmo_engine_character_set_floor_reference(nmo_engine_block_engine(b), character, floor);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

static int bb_get_nearest_object(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    float origin[3];
    if (nmo_engine_block_entity_position(b, nmo_engine_block_target(b), 0, origin) != NMO_OK)
        return NMO_ENGINE_BR_OWNERERROR;
    const nmo_object_id_t group = nmo_engine_block_get_input_object(b, 0);
    const nmo_object_id_t nearest =
        nmo_engine_group_nearest_entity(nmo_engine_block_engine(b), group, origin, 100000000.0f);
    return nmo_engine_block_set_output_value(b, 0, &nearest, sizeof(nearest)) == NMO_OK
               ? NMO_ENGINE_BR_OK
               : NMO_ENGINE_BR_GENERICERROR;
}

static const nmo_engine_block_desc_t character_blocks[] = {
    {NMO_GUID_INIT(0x6a794228, 0x77197f5e), "Add Animation", bb_add_animation, NULL, NULL},
    {NMO_GUID_INIT(0x7afc20a3, 0x6d367a99), "Set Blended Animation Factor", bb_set_blended_animation_factor,
     NULL, NULL},
    {NMO_GUID_INIT(0x248a56ed, 0x2c232967), "Create Blended Animation", NULL,
     bb_create_blended_animation_edited, NULL},
    {NMO_GUID_INIT(0x56864d6d, 0x159b5d1e), "Create Blended Animation 2", bb_create_blended_animation, NULL,
     NULL},
    {NMO_GUID_INIT(0x0e579636, 0xa3b6e7f0), "Set Animation Frame", bb_set_animation_frame, NULL, NULL},
    {NMO_GUID_INIT(0x120127aa, 0x960added), "Set Animation Step", bb_set_animation_step, NULL, NULL},
    {NMO_GUID_INIT(0x55f045c7, 0x6cb3417b), "Set Bodypart Animation Frame", bb_set_bodypart_animation_frame,
     NULL, NULL},
    {NMO_GUID_INIT(0x4d3f515b, 0x450c20c6), "Exclude From Animation", bb_exclude_from_animation, NULL, NULL},
    {NMO_GUID_INIT(0x200d6501, 0x4cf61e52), "LOD Character Animation", bb_animation_lod, NULL, NULL},
    {NMO_GUID_INIT(0x0ad75ccb, 0x0cd1369a), "Set Floor Reference Object", bb_set_floor_reference, NULL, NULL},
    {NMO_GUID_INIT(0x4321abcd, 0x0eeaabdd), "Get Nearest Object", bb_get_nearest_object, NULL, NULL},
};

nmo_status_t bb_virtools_register_characters(nmo_engine_t *engine)
{
    nmo_status_t status =
        bb_register_blocks(engine, character_blocks, sizeof(character_blocks) / sizeof(character_blocks[0]));
    if (status == NMO_OK) status = bb_virtools_register_share_animation(engine);
    if (status == NMO_OK) status = bb_virtools_register_character_goto(engine);
    if (status == NMO_OK) status = bb_virtools_register_character_curve(engine);
    if (status == NMO_OK) status = bb_virtools_register_character_controller(engine);
    if (status == NMO_OK) status = bb_virtools_register_ik_position(engine);
    if (status == NMO_OK) status = bb_virtools_register_unlimited_controller(engine);
    return status == NMO_OK ? bb_virtools_register_animation_sync(engine) : status;
}
