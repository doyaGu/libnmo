/** @file obstacles.c Obstacle declaration, collision sweeps and pair iteration. */

#include "collisions.h"

#include "engine/sdk/nmo_engine_collision.h"
#include "object/nmo_object_enum_defs.h"
#include "type/nmo_param_guids.h"

static int bb_declare_obstacles(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    const char *key = bb_input_c_string(b, 0);
    bool moving = bb_input_int(b, 1, 0) != 0;
    int32_t fields[] = {CKCOLLISION_BOX, 0};
    nmo_status_t status = nmo_engine_block_read_input_fields_checked(b, 2, CKPGUID_OBSTACLE, fields, 2);
    if (status != NMO_OK && status != NMO_ERR_NOT_FOUND) {
        bb_deactivate_input(b, 0);
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    nmo_engine_collision_declare_obstacles(engine, key, moving, fields[0], fields[1]);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

static int bb_add_obstacle(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t entity = collision_target_entity(b);
    if (entity == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_engine_collision_add_obstacle(nmo_engine_block_engine(b), entity, false, CKCOLLISION_BOX, 0);
    return NMO_ENGINE_BR_OK;
}

static int bb_collision_detection(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    nmo_object_id_t entity = collision_target_entity(b);
    if (entity == 0) {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OWNERERROR;
    }
    int32_t precision = bb_input_int(b, 0, CKCOLLISION_NONE);
    int32_t detecting = bb_input_int(b, 1, 0), replacing = bb_input_int(b, 2, 0);
    uint32_t flags = (uint32_t)bb_local_int(b, 0, 0);
    nmo_engine_collision_impact_t imp;
    if (!nmo_engine_collision_detect(nmo_engine_block_engine(b), entity, precision, detecting, replacing,
                                     flags, &imp)) {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    if (flags & OWNERENTITY) {
        nmo_engine_block_set_output_value(b, 0, &imp.owner, sizeof(imp.owner));
    }
    if (flags & OBSTACLETOUCHED) {
        nmo_engine_block_set_output_value(b, 1, &imp.obstacle, sizeof(imp.obstacle));
    }
    if (flags & SUBOBSTACLETOUCHED) {
        nmo_engine_block_set_output_value(b, 2, &imp.sub_obstacle, sizeof(imp.sub_obstacle));
    }
    if (flags & TOUCHEDFACE) {
        bb_set_output_int(b, 3, imp.touched_face);
    }
    if (flags & TOUCHINGFACE) {
        bb_set_output_int(b, 4, imp.touching_face);
    }
    if (flags & TOUCHEDVERTEX) {
        bb_set_output_int(b, 5, imp.touched_vertex);
    }
    if (flags & TOUCHINGVERTEX) {
        bb_set_output_int(b, 6, imp.touching_vertex);
    }
    if (flags & IMPACTPOINT) {
        nmo_engine_block_set_output_value(b, 7, &imp.point, sizeof(imp.point));
    }
    if (flags & IMPACTNORMAL) {
        nmo_engine_block_set_output_value(b, 8, &imp.normal, sizeof(imp.normal));
    }
    if (flags & IMPACTWORLDMATRIX) {
        nmo_engine_block_set_output_value(b, 9, imp.matrix.m, sizeof(imp.matrix.m));
    }
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

static int bb_prevent_collision(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t entity = collision_target_entity(b);
    if (entity == 0) {
        if (bb_input_active(b, 1)) {
            bb_deactivate_input(b, 1);
        } else if (bb_input_active(b, 0)) {
            bb_deactivate_input(b, 0);
        }
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OWNERERROR;
    }
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        nmo_engine_collision_mark_moving(engine, entity, false);
    }
    int32_t precision = bb_input_int(b, 0, 0);
    int32_t replacing = bb_input_int(b, 2, 0);
    int32_t detecting = bb_input_int(b, 1, 0);
    bool collision = nmo_engine_collision_prevent(engine, entity, precision, detecting, replacing);
    nmo_engine_block_activate_output(b, 0, collision);
    nmo_engine_block_activate_output(b, 1, !collision);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

static int bb_multi_collision_detection(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    bool available = nmo_engine_collision_available(engine);
    int32_t index = bb_output_int(b, 0);
    uint32_t flags = (uint32_t)bb_local_int(b, 0, 0);
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        index = 0;
        if (available) {
            nmo_engine_collision_find_pairs(engine, bb_input_int(b, 0, 0), flags);
        }
    } else {
        bb_deactivate_input(b, 1);
        index++;
    }
    nmo_engine_collision_impact_t imp;
    if (!nmo_engine_collision_pair(engine, index, &imp)) {
        bb_activate_output(b, 0);
        return NMO_ENGINE_BR_OK;
    }
    nmo_engine_block_set_output_value(b, 1, &imp.entity, sizeof(imp.entity));
    nmo_engine_block_set_output_value(b, 2, &imp.obstacle, sizeof(imp.obstacle));
    if (flags & OWNERENTITY) {
        nmo_engine_block_set_output_value(b, 3, &imp.owner, sizeof(imp.owner));
    }
    if (flags & SUBOBSTACLETOUCHED) {
        nmo_engine_block_set_output_value(b, 4, &imp.sub_obstacle, sizeof(imp.sub_obstacle));
    }
    if (flags & TOUCHEDFACE) {
        bb_set_output_int(b, 5, imp.touched_face);
    }
    if (flags & TOUCHINGFACE) {
        bb_set_output_int(b, 6, imp.touching_face);
    }
    if (flags & TOUCHEDVERTEX) {
        bb_set_output_int(b, 7, imp.touched_vertex);
    }
    if (flags & TOUCHINGVERTEX) {
        bb_set_output_int(b, 8, imp.touching_vertex);
    }
    if (flags & IMPACTPOINT) {
        nmo_engine_block_set_output_value(b, 9, &imp.point, sizeof(imp.point));
    }
    if (flags & IMPACTNORMAL) {
        nmo_engine_block_set_output_value(b, 10, &imp.normal, sizeof(imp.normal));
    }
    bb_set_output_int(b, 0, index);
    bb_activate_output(b, 1);
    return NMO_ENGINE_BR_OK;
}

static int bb_character_prevent_from_collision(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t entity = collision_target_entity(b);
    if (entity == 0) {
        bb_deactivate_input(b, bb_input_active(b, 1) ? 1 : 0);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OWNERERROR;
    }
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        if (!nmo_engine_collision_mark_moving(engine, entity, true)) {
            return NMO_ENGINE_BR_OK;
        }
    }
    int32_t precision = bb_input_int(b, 0, 0);
    int32_t replacing = bb_input_int(b, 2, 0);
    int32_t detecting = bb_input_int(b, 1, 0);
    nmo_engine_collision_impact_t imp;
    if (!nmo_engine_collision_prevent_character(engine, entity, precision, detecting, replacing,
                                                nmo_engine_block_delta_time(b), &imp)) {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    }
    nmo_engine_block_set_output_value(b, 0, &imp.owner, sizeof(imp.owner));
    nmo_engine_block_set_output_value(b, 1, &imp.obstacle, sizeof(imp.obstacle));
    nmo_engine_block_set_output_value(b, 2, &imp.sub_obstacle, sizeof(imp.sub_obstacle));
    bb_activate_output(b, 0);
    nmo_engine_block_activate_output(b, 1, false);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

static const nmo_engine_block_desc_t obstacles_blocks[] = {
    {NMO_GUID_INIT(0x21dc34e8, 0xd512cd89), "Declare Obstacles", bb_declare_obstacles, NULL, NULL},
    {NMO_GUID_INIT(0x321a42c4, 0x006133d5), "Add Obstacle", bb_add_obstacle, NULL, NULL},
    {NMO_GUID_INIT(0x56204f19, 0x682801e8), "Collision Detection", bb_collision_detection, NULL, NULL},
    {NMO_GUID_INIT(0x301971f0, 0x7919343f), "Prevent Collision", bb_prevent_collision, NULL, NULL},
    {NMO_GUID_INIT(0x56204f09, 0x611101e8), "Multi Collision Detection", bb_multi_collision_detection, NULL,
     NULL},
};

nmo_status_t bb_virtools_register_collision_obstacles(nmo_engine_t *engine)
{
    return bb_register_blocks(engine, obstacles_blocks,
                              sizeof(obstacles_blocks) / sizeof(obstacles_blocks[0]));
}

static const nmo_engine_block_desc_t character_blocks[] = {
    {NMO_GUID_INIT(0x319971f0, 0x7919193f), "Character Prevent From Collision",
     bb_character_prevent_from_collision, NULL, NULL},
};

nmo_status_t bb_virtools_register_collision_character(nmo_engine_t *engine)
{
    return bb_register_blocks(engine, character_blocks,
                              sizeof(character_blocks) / sizeof(character_blocks[0]));
}
