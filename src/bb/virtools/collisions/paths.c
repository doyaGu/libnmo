/** @file paths.c Node network creation, queries and character navigation blocks. */

#include "collisions.h"

#include "engine/sdk/nmo_engine_curve.h"
#include "engine/sdk/nmo_engine_nodal_path.h"
#include "engine/sdk/nmo_engine_object.h"
#include "object/nmo_class_ids.h"

#include <math.h>

static nmo_object_id_t input_network(nmo_engine_block_t *b)
{
    nmo_object_id_t group = nmo_engine_block_get_input_object(b, 0);
    return nmo_engine_nodal_exists(nmo_engine_block_engine(b), group) ? group : 0;
}

static int cb_create_nodal_path(nmo_engine_block_t *b, uint32_t message)
{
    nmo_object_id_t group = nmo_engine_block_owner(b);
    if (message == NMO_ENGINE_MSG_LOAD) {
        nmo_engine_nodal_load(nmo_engine_block_engine(b), group, nmo_engine_block_local_parameter_id(b, 2));
    } else if (message == NMO_ENGINE_MSG_RESET) {
        nmo_engine_nodal_reset(nmo_engine_block_engine(b), group);
    }
    return NMO_ENGINE_BR_OK;
}
static int bb_activate_link(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t network = input_network(b);
    if (network == 0) {
        return NMO_ENGINE_BR_PARAMETERERROR; /* "Given Group isn't a Network" */
    }
    nmo_object_id_t s = nmo_engine_block_get_input_object(b, 1), e = nmo_engine_block_get_input_object(b, 2);
    bool active = bb_input_int(b, 3, 0) != 0;
    nmo_engine_nodal_set_link(nmo_engine_block_engine(b), network, s, e, active);
    if (bb_input_int(b, 4, 0) != 0) {
        nmo_engine_nodal_set_link(nmo_engine_block_engine(b), network, e, s, active);
    }
    return NMO_ENGINE_BR_OK;
}

static int bb_activate_node(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t network = input_network(b);
    if (network == 0) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    nmo_object_id_t node = nmo_engine_block_get_input_object(b, 1);
    bool active = bb_input_int(b, 2, 0) != 0;
    nmo_engine_nodal_set_node(nmo_engine_block_engine(b), network, node, active);
    return NMO_ENGINE_BR_OK;
}

static nmo_object_id_t output_object(nmo_engine_block_t *b, int pos)
{
    nmo_object_id_t id = 0;
    nmo_engine_block_get_output_value(b, pos, &id, sizeof(id));
    return id;
}

static int path_into(nmo_engine_block_t *b, nmo_object_id_t network, nmo_object_id_t from, nmo_object_id_t to)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t group = output_object(b, 0);
    if (!nmo_engine_nodal_route(engine, network, from, to, group)) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    bb_activate_output(b, nmo_engine_group_count(engine, group) > 0 ? 0 : 1);
    return NMO_ENGINE_BR_OK;
}

static int bb_find_path(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    nmo_object_id_t network = input_network(b);
    if (network == 0) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    nmo_object_id_t from = nmo_engine_block_get_input_object(b, 1),
                    to = nmo_engine_block_get_input_object(b, 2);
    return path_into(b, network, from, to);
}

static int bb_entity_find_nodal_path(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    nmo_object_id_t network = input_network(b);
    if (network == 0) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    nmo_object_id_t entity = collision_target_entity(b);
    if (entity == 0) {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    nmo_object_id_t from = nmo_engine_nodal_nearest(nmo_engine_block_engine(b), network, entity);
    nmo_object_id_t to = nmo_engine_block_get_input_object(b, 1);
    return path_into(b, network, from, to);
}

static nmo_object_id_t made_group(nmo_engine_block_t *b)
{
    return nmo_engine_object_create(nmo_engine_block_engine(b), NMO_CID_GROUP, "FindPathGroup", false);
}

static int cb_find_path(nmo_engine_block_t *b, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_LOAD && nmo_engine_block_owner(b) != 0) {
        nmo_object_id_t group = made_group(b);
        nmo_engine_block_set_output_value(b, 0, &group, sizeof(group));
    }
    return NMO_ENGINE_BR_OK;
}

static int bb_find_curved_nodal_path(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    bb_deactivate_input(b, 0);
    nmo_object_id_t network = input_network(b);
    if (network == 0) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    nmo_object_id_t from = nmo_engine_block_get_input_object(b, 1),
                    to = nmo_engine_block_get_input_object(b, 2);
    nmo_object_id_t group = 0;
    nmo_engine_block_get_local_value(b, 0, &group, sizeof(group));
    if (!nmo_engine_nodal_route(engine, network, from, to, group)) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    if (nmo_engine_group_count(engine, group) == 0) {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    nmo_object_id_t curve = output_object(b, 0);
    if (!nmo_engine_nodal_curve(engine, group, curve)) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    nmo_engine_curve_properties_t properties = {0};
    nmo_engine_curve_get_properties(engine, curve, &properties);
    properties.fitting_coeff = bb_input_float(b, 3, 0.0f);
    nmo_engine_curve_set_properties(engine, curve, &properties);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

static int cb_find_curved_nodal_path(nmo_engine_block_t *b, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_LOAD) {
        nmo_object_id_t group = made_group(b);
        nmo_engine_block_set_local_value(b, 0, &group, sizeof(group));
        nmo_object_id_t curve =
            nmo_engine_object_create(nmo_engine_block_engine(b), NMO_CID_CURVE, "FindCurvedPath", false);
        nmo_engine_block_set_output_value(b, 0, &curve, sizeof(curve));
    }
    return NMO_ENGINE_BR_OK;
}

static int bb_update_nodal_path(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t network = input_network(b);
    if (network == 0) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    nmo_engine_nodal_refresh(nmo_engine_block_engine(b), network);
    return NMO_ENGINE_BR_OK;
}

static void visited_node(void *user, nmo_object_id_t node)
{
    nmo_engine_block_set_local_value(user, 2, &node, sizeof(node));
}

static int bb_character_go_to_node(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_engine_nodal_travel_t travel = {0};
    travel.character = collision_target_entity(b);
    if (travel.character == 0) {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_object_id_t network = input_network(b);
    if (network == 0) {
        return NMO_ENGINE_BR_PARAMETERERROR;
    }

    travel.mark_occupation = bb_input_int(b, 5, 0) != 0;
    nmo_object_id_t driver = nmo_engine_nodal_driver(engine, travel.character, &travel.position);
    if (driver == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    travel.goal = nmo_engine_block_get_input_object(b, 1);
    nmo_engine_block_get_local_value(b, 1, &travel.next, sizeof(travel.next));
    nmo_engine_block_get_local_value(b, 2, &travel.previous, sizeof(travel.previous));
    if (bb_input_active(b, 2)) {
        bb_deactivate_input(b, 1);
        bb_deactivate_input(b, 2);
        if (travel.previous != 0 && travel.next != 0) {
            nmo_engine_nodal_set_link(engine, network, travel.previous, travel.next, true);
            nmo_engine_nodal_set_link(engine, network, travel.next, travel.previous, true);
        }
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        if (travel.previous != 0 && travel.mark_occupation) {
            nmo_engine_nodal_release_node(engine, network, travel.previous);
        }
        bb_deactivate_input(b, 0);
        nmo_object_id_t nearest =
            nmo_engine_nodal_nearest_reachable(engine, network, &travel.position, travel.goal);
        if (nearest == 0) {
            bb_activate_output(b, 1);
            return NMO_ENGINE_BR_OK;
        }
        const nmo_object_id_t none = 0;
        nmo_engine_block_set_local_value(b, 1, &nearest, sizeof(nearest));
        nmo_engine_block_set_local_value(b, 2, &none, sizeof(none));
        bb_activate_output(b, 2);
        return NMO_ENGINE_BR_OK;
    }
    bb_deactivate_input(b, 1);
    travel.guard_distance = bb_input_float(b, 2, 1.0f);
    nmo_engine_nodal_leg_t leg;
    nmo_engine_nodal_progress_t progress =
        nmo_engine_nodal_advance(engine, network, &travel, &leg, visited_node, b);
    switch (progress) {
    case NMO_ENGINE_NODAL_REACHED:
        bb_activate_output(b, 0);
        return NMO_ENGINE_BR_OK;
    case NMO_ENGINE_NODAL_BLOCKED:
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    case NMO_ENGINE_NODAL_WAITING:
        bb_activate_output(b, 2);
        return NMO_ENGINE_BR_OK;
    case NMO_ENGINE_NODAL_INVALID:
        return NMO_ENGINE_BR_PARAMETERERROR;
    case NMO_ENGINE_NODAL_MOVING:
        break;
    }
    if (leg.next_changed) {
        nmo_engine_block_set_local_value(b, 1, &leg.next, sizeof(leg.next));
    }
    int32_t direction = bb_input_int(b, 3, 1);
    nmo_engine_nodal_heading_t heading = {0};
    nmo_engine_nodal_heading(engine, travel.character, direction, &leg, &heading);
    float limit = bb_input_float(b, 4, 1.22f);
    int32_t joy_up = nmo_engine_register_message_type(engine, "Joy_Up");
    int32_t joy_left = nmo_engine_register_message_type(engine, "Joy_Left");
    int32_t joy_right = nmo_engine_register_message_type(engine, "Joy_Right");
    nmo_engine_register_message_type(engine, "Joy_Down");
    if (leg.distance > travel.guard_distance && heading.ahead > cosf(limit)) {
        nmo_engine_block_send_message(b, joy_up, driver, driver);
    }
    bool messages = bb_local_int(b, 3, 1) != 0;
    float speed = bb_local_float(b, 4, 1.0f);
    if (heading.ahead < 0.999f) {
        if (messages) {
            nmo_engine_block_send_message(b, heading.side >= 0.0f ? joy_right : joy_left, driver, driver);
        } else {
            nmo_engine_block_rotate_entity(b, travel.character, 0, &heading.up, -(speed * heading.side),
                                           false);
        }
    }
    bb_activate_output(b, 2);
    return NMO_ENGINE_BR_OK;
}

static const nmo_engine_block_desc_t paths_blocks[] = {
    {NMO_GUID_INIT(0x435b3d9c, 0x3a8e41f6), "Create Nodal Path", NULL, cb_create_nodal_path, NULL},
    {NMO_GUID_INIT(0x51df79d8, 0x294163a3), "Activate Link", bb_activate_link, NULL, NULL},
    {NMO_GUID_INIT(0x092a4e59, 0x4009769c), "Activate Node", bb_activate_node, NULL, NULL},
    {NMO_GUID_INIT(0x078c60de, 0x6c744614), "Find Path", bb_find_path, cb_find_path, NULL},
    {NMO_GUID_INIT(0x170a5187, 0x42f10a3a), "Entity Find Nodal Path", bb_entity_find_nodal_path, cb_find_path,
     NULL},
    {NMO_GUID_INIT(0x72542b8a, 0x6fe901c7), "Find Curved Nodal Path", bb_find_curved_nodal_path,
     cb_find_curved_nodal_path, NULL},
    {NMO_GUID_INIT(0x21647449, 0x51126c00), "Update Nodal Path", bb_update_nodal_path, NULL, NULL},
    {NMO_GUID_INIT(0x4c710f65, 0x32ed4ea6), "Character Go To Node", bb_character_go_to_node, NULL, NULL},
};

nmo_status_t bb_virtools_register_collision_paths(nmo_engine_t *engine)
{
    return bb_register_blocks(engine, paths_blocks, sizeof(paths_blocks) / sizeof(paths_blocks[0]));
}
