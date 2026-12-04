/** @file motion.c Object slide, obstacle avoidance and homing blocks. */

#include "collisions.h"
#include "engine/sdk/nmo_engine_collision.h"

static int bb_object_slider(nmo_engine_block_t *b)
{
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    nmo_object_id_t ball = collision_target_entity(b);
    if (ball == 0) {
        if (bb_input_active(b, 0)) {
            bb_deactivate_input(b, 0);
        }
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_vector_t *previous = nmo_engine_block_state(b, sizeof(*previous));
    if (previous == NULL) {
        return NMO_ENGINE_BR_GENERICERROR;
    }
    nmo_engine_object_slide_t settings = {0};
    collision_position(b, ball, &settings.initial);
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        *previous = settings.initial;
    }
    settings.radius = bb_input_float(b, 0, 1.0f);
    settings.use_places = bb_local_int(b, 3, 0) != 0;
    settings.obstacles = nmo_engine_block_get_input_object(b, 1);
    if (settings.obstacles == 0) {
        return NMO_ENGINE_BR_OK;
    }
    nmo_engine_block_get_local_value(b, 2, &settings.contacts, sizeof(settings.contacts));
    settings.accuracy = bb_local_int(b, 0, 0);
    settings.previous = *previous;
    nmo_vector_t reaction;
    bool touched = nmo_engine_collision_slide(nmo_engine_block_engine(b), ball, &settings, &reaction);
    nmo_engine_block_set_output_value(b, 0, &reaction, sizeof(reaction));
    if (settings.accuracy > 0) {
        collision_position(b, ball, previous);
    }
    bb_activate_output(b, touched ? 0 : 1);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

static int bb_avoid_obstacles(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    bb_deactivate_input(b, bb_input_active(b, 0) ? 0 : 1);
    nmo_object_id_t entity = collision_target_entity(b);
    if (entity == 0) {
        bb_activate_output(b, 0);
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_vector_t dir = collision_input_vector(b, 0, 0.0f, 0.0f, 1.0f);
    nmo_object_id_t ref = collision_input_entity(b, 1);
    float matrix[16];
    if (ref != 0 && nmo_engine_entity_world_matrix(engine, ref, matrix)) {
        nmo_matrix_t world;
        memcpy(world.m, matrix, sizeof(matrix));
        nmo_vector_transform_direction(&dir, &world, &dir);
    }
    nmo_vector_normalize(&dir);
    float inertia = bb_input_float(b, 2, 0.5f), factor = bb_input_float(b, 3, 2.0f);
    bool keep = bb_input_int(b, 4, 1) != 0;
    nmo_engine_collision_avoid(engine, entity, ref, &dir, inertia, factor, keep);
    nmo_engine_block_set_output_value(b, 0, &dir, sizeof(dir));
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

static int bb_home_on_entity(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
    } else if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
    }
    nmo_object_id_t missile = collision_target_entity(b), target = collision_input_entity(b, 0);
    if (missile == 0 || target == 0) {
        nmo_engine_block_activate_output(b, 2, false);
        return NMO_ENGINE_BR_OWNERERROR;
    }
    float speed = bb_input_float(b, 1, 0.0f);
    float inertia = 0.9f + bb_input_float(b, 2, 0.5f) / 10.0f;
    float factor = bb_input_float(b, 3, 1.5f);
    nmo_object_id_t contact = 0;
    nmo_engine_homing_result_t result =
        nmo_engine_collision_home(engine, missile, target, speed, inertia, factor, &contact);
    if (result != NMO_ENGINE_HOMING_TRAVELING) {
        nmo_engine_block_set_output_value(b, 0, &contact, sizeof(contact));
    }
    bb_activate_output(b, result);
    return NMO_ENGINE_BR_OK;
}

static const nmo_engine_block_desc_t motion_blocks[] = {
    {NMO_GUID_INIT(0x13603db0, 0x16bc321a), "Object Slider", bb_object_slider, NULL, NULL},
    {NMO_GUID_INIT(0x39460907, 0x30f329af), "Avoid Obstacles", bb_avoid_obstacles, NULL, NULL},
    {NMO_GUID_INIT(0x71234f96, 0x34321e45), "Home on Entity", bb_home_on_entity, NULL, NULL},
};

nmo_status_t bb_virtools_register_collision_motion(nmo_engine_t *engine)
{
    return bb_register_blocks(engine, motion_blocks, sizeof(motion_blocks) / sizeof(motion_blocks[0]));
}
