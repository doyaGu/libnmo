#include "../block_util.h"

#include "type/nmo_type_guids.h"

#include <math.h>

/* Set Position uses the point's coordinates in the reference entity's space. */
static int bb_set_position(nmo_engine_block_t *block)
{
    bb_deactivate_input(block, 0);
    bb_activate_output(block, 0);
    nmo_object_id_t target = nmo_engine_block_target(block);
    float position[3];
    if (nmo_engine_block_entity_position(block, target, 0, position) != NMO_OK) {
        return NMO_ENGINE_BR_OWNERERROR;
    }

    bb_input_vector(block, 0, 0.0f, 0.0f, 0.0f, position);
    nmo_object_id_t reference = nmo_engine_block_get_input_object(block, 1);
    bool keep_children = bb_keep_children(block, 2);
    nmo_engine_block_set_entity_position(block, target, reference, position, keep_children);
    return NMO_ENGINE_BR_OK;
}

/* Translate uses the reference entity's axes and scale for the displacement. */
static int bb_translate(nmo_engine_block_t *block)
{
    nmo_object_id_t target = nmo_engine_block_target(block);
    float displacement[3];
    if (nmo_engine_block_entity_position(block, target, 0, displacement) != NMO_OK) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    bb_deactivate_input(block, 0);
    bb_activate_output(block, 0);

    bb_input_vector(block, 0, 0.0f, 0.0f, 0.0f, displacement);
    nmo_object_id_t reference = nmo_engine_block_get_input_object(block, 1);
    bool keep_children = bb_keep_children(block, 2);
    nmo_engine_block_translate_entity(block, target, reference, displacement, keep_children);
    return NMO_ENGINE_BR_OK;
}

static void distance_anchor(nmo_engine_block_t *block, int reference_pin, float anchor[3])
{
    float point[3] = {0.0f, 0.0f, 0.0f};
    if (reference_pin != 0) {
        bb_input_vector(block, 0, 0.0f, 0.0f, 0.0f, point);
    }
    nmo_object_id_t reference = nmo_engine_block_get_input_object(block, reference_pin);
    if (point[0] == 0.0f && point[1] == 0.0f && point[2] == 0.0f) {
        /* Use the reference's origin directly, even if its basis is non-finite. */
        anchor[0] = point[0];
        anchor[1] = point[1];
        anchor[2] = point[2];
        nmo_engine_block_entity_position(block, reference, 0, anchor);
    } else {
        nmo_engine_block_entity_point_to_world(block, reference, point, anchor);
    }
}

/* Keep At Constant Distance also accepts the old layout without Position. */
static int bb_keep_at_constant_distance(nmo_engine_block_t *block)
{
    bb_deactivate_input(block, 0);
    bb_activate_output(block, 0);
    nmo_object_id_t target = nmo_engine_block_target(block);
    float position[3];
    if (nmo_engine_block_entity_position(block, target, 0, position) != NMO_OK) {
        return NMO_ENGINE_BR_OWNERERROR;
    }

    int offset = nmo_guid_equals(nmo_engine_block_input_parameter_type(block, 0), CKPGUID_VECTOR) ? 1 : 0;
    float anchor[3];
    distance_anchor(block, offset, anchor);
    nmo_engine_block_entity_position(block, target, 0, position);
    float distance = bb_input_float(block, 1 + offset, 1.0f);
    float travel[3] = {anchor[0] - position[0], anchor[1] - position[1], anchor[2] - position[2]};
    const double x = travel[0], y = travel[1], z = travel[2];
    float current = (float)sqrt((x * x + y * y) + z * z);
    if (current < 0.001f) {
        current = 0.001f;
        travel[0] = 0.0f;
        travel[1] = 0.0f;
        travel[2] = 0.001f;
    }

    float attenuation = bb_input_float(block, 2 + offset, 0.0f);
    if (attenuation < 0.0f) {
        attenuation = 0.0f;
    }
    if (bb_local_int(block, 0, 0) != 0) {
        attenuation /= nmo_engine_block_delta_time(block) * 0.1f;
    }
    float denominator = current * (attenuation + 1.0f);
    if (denominator != 0.0f) {
        float factor = (current - distance) / denominator;
        for (int axis = 0; axis < 3; ++axis) {
            travel[axis] *= factor;
        }
    }
    bool keep_children = bb_keep_children(block, 3 + offset);
    nmo_engine_block_translate_entity(block, target, 0, travel, keep_children);
    return NMO_ENGINE_BR_OK;
}

nmo_status_t bb_virtools_register_position(nmo_engine_t *engine)
{
    static const nmo_engine_block_desc_t blocks[] = {
        {NMO_GUID_INIT(0xe456e78a, 0x456789aa), "Set Position", bb_set_position, NULL, NULL},
        {NMO_GUID_INIT(0x000d000d, 0x000d000d), "Translate", bb_translate, NULL, NULL},
        {NMO_GUID_INIT(0xb7e6398a, 0x113c66dd), "Keep At Constant Distance",
         bb_keep_at_constant_distance, NULL, NULL},
    };
    return bb_register_blocks(engine, blocks, sizeof(blocks) / sizeof(blocks[0]));
}
