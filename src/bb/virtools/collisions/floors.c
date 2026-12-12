/** @file floors.c Floor declaration, queries and motion blocks. */

#include "collisions.h"
#include "engine/sdk/nmo_engine_floor.h"
#include "object/nmo_object_enum_defs.h"

/*
 * Declare Floors: every 3D entity of the level whose name holds Key Substring
 * gets the Floor attribute, with the Attributes structure's fields.
 */
static int bb_declare_floors(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    const char *key = bb_input_c_string(b, 0);
    int32_t fields[] = {CKFLOOR_FACES, 1, 0, 0, 1};
    nmo_status_t status = nmo_engine_block_read_input_fields_checked(b, 1, NMO_GUID_NULL, fields, 5);
    if (status != NMO_OK && status != NMO_ERR_NOT_FOUND) {
        bb_deactivate_input(b, 0);
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    nmo_engine_floor_settings_t settings = {fields[0], fields[1], fields[2], fields[3], fields[4]};
    nmo_engine_floor_declare(engine, key, &settings);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* Floor Manager Setup: the limit angle (the cache settings do nothing) */
static int bb_floor_manager_setup(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    float angle = bb_input_float(b, 0, 0.0f);
    nmo_engine_floor_set_cache_size(nmo_engine_block_engine(b), bb_input_int(b, 1, 8));
    nmo_engine_floor_set_cache_threshold(nmo_engine_block_engine(b), bb_input_float(b, 2, 0.1f));
    nmo_engine_floor_set_limit_angle(nmo_engine_block_engine(b), angle);
    return NMO_ENGINE_BR_OK;
}

/*
 * Get Nearest Floors: the floors above and below Position (in Referential's
 * space); both floors' outputs are written whichever is nearer, the Floor
 * Type of a missing one being the other's.
 */
static int bb_get_nearest_floors(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (collision_target_entity(b) == 0) {
        bb_activate_output(b, 0);
        return NMO_ENGINE_BR_OWNERERROR;
    }
    bb_deactivate_input(b, 0);
    nmo_vector_t pos = collision_input_vector(b, 0, 0.0f, 0.0f, 0.0f);
    nmo_object_id_t ref = collision_input_entity(b, 1);
    nmo_engine_floor_contact_t point;
    int nearest = nmo_engine_floor_nearest(engine, &pos, ref, &point);
    if (nearest == CKFLOOR_NOFLOOR) {
        bb_activate_output(b, 0);
        return NMO_ENGINE_BR_OK;
    }
    nmo_engine_floor_settings_t settings = {0, 0, 0, 0, 0};
    nmo_engine_block_set_output_value(b, 0, &point.down_floor, sizeof(point.down_floor));
    nmo_engine_floor_settings(engine, point.down_floor, &settings);
    bb_set_output_int(b, 1, settings.type);
    nmo_engine_block_set_output_value(b, 2, &point.down_normal, sizeof(point.down_normal));
    bb_set_output_float(b, 3, point.down_distance);
    bb_set_output_int(b, 4, point.down_face);
    nmo_engine_block_set_output_value(b, 5, &point.up_floor, sizeof(point.up_floor));
    nmo_engine_floor_settings(engine, point.up_floor, &settings);
    bb_set_output_int(b, 6, settings.type);
    nmo_engine_block_set_output_value(b, 7, &point.up_normal, sizeof(point.up_normal));
    bb_set_output_float(b, 8, point.up_distance);
    bb_set_output_int(b, 9, point.up_face);
    bb_activate_output(b, nearest == CKFLOOR_DOWN ? 1 : 2);
    return NMO_ENGINE_BR_OK;
}

/* Object Keep On Floor: the object moved up or down onto the floor nearest its box's bottom center */
static int bb_object_keep_on_floor(nmo_engine_block_t *b)
{
    nmo_object_id_t entity = collision_target_entity(b);
    if (entity == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_floor_snap(nmo_engine_block_engine(b), entity, false);
    return NMO_ENGINE_BR_OK;
}

/* The character uses its floor reference and prefers the upper surface. */
static int bb_character_keep_on_floor(nmo_engine_block_t *b)
{
    nmo_object_id_t owner = nmo_engine_block_owner(b);
    bb_deactivate_input(b, 0);
    nmo_engine_floor_snap(nmo_engine_block_engine(b), owner, true);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/*
 * Floor Slider (later SDK, not in Ballance's DLL): the object kept a Radius
 * inside the borders of the floors it moves over, from where it was last
 * frame (the local, at the origin at first).
 */
static int bb_floor_slider(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    nmo_object_id_t ball = collision_target_entity(b);
    nmo_vector_t pos;
    if (!collision_position(b, ball, &pos)) {
        if (bb_input_active(b, 0)) {
            bb_deactivate_input(b, 0);
        }
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_vector_t old = pos, next;
    nmo_engine_block_get_local_value(b, 0, &old, sizeof(old));
    float radius = bb_input_float(b, 0, 1.0f);
    bool touched = nmo_engine_floor_slide(engine, ball, &old, &pos, radius, &next);
    nmo_engine_block_set_local_value(b, 0, &next, sizeof(next));
    bb_activate_output(b, touched ? 0 : 1);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

static void floor_transition(void *user, nmo_engine_floor_transition_t transition)
{
    bb_activate_output(user, transition);
}

static int bb_object_keep_on_floor_v2(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t entity = collision_target_entity(b);
    if (entity == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
    }
    nmo_engine_floor_fit_t in;
    in.follow = bb_input_int(b, 0, 0) != 0;
    in.offset = bb_input_float(b, 1, 0.0f);
    in.keep_children = bb_input_int(b, 2, 1) == 0;
    in.keep_in = bb_input_int(b, 3, 0) != 0;
    in.det = bb_input_float(b, 4, 0.0f);
    in.attenuation = bb_input_float(b, 5, 0.9f);
    nmo_engine_floor_contact_t fp;
    float distance = 0.0f;
    bool corners = bb_local_int(b, 0, 1) == 2;
    int floorn = nmo_engine_floor_fit(engine, entity, corners, &in, &fp, &distance, floor_transition, b);
    nmo_engine_floor_settings_t settings = {0, 0, 0, 0, 0};
    float slope = 0.0f;
    if (floorn != CKFLOOR_NOFLOOR) {
        nmo_object_id_t floor = floorn == CKFLOOR_UP ? fp.up_floor : fp.down_floor;
        nmo_engine_block_set_output_value(b, 0, &floor, sizeof(floor));
        nmo_engine_floor_settings(engine, floor, &settings);
        slope = nmo_engine_floor_slope(floorn == CKFLOOR_UP ? &fp.up_normal : &fp.down_normal);
    }
    bb_set_output_int(b, 1, settings.type);
    bb_set_output_float(b, 2, slope);
    bb_set_output_float(b, 3, distance);
    if (in.keep_in) {
        nmo_engine_floor_track_last_frame(engine, entity);
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

static int bb_enhanced_character_keep_on_floor(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t owner = nmo_engine_block_owner(b);
    if (collision_entity(engine, owner) == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    float offset = bb_input_float(b, 1, 0.0f);
    nmo_vector_t velocity;
    if (nmo_engine_block_get_output_value(b, 4, &velocity, sizeof(velocity)) != NMO_OK) {
        return NMO_ENGINE_BR_PARAMETERERROR; /* "Obsolete Version" */
    }
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
        velocity = (nmo_vector_t){0};
    } else if (offset > 0.0f) {
        const float move[] = {0.0f, -offset, 0.0f};
        nmo_engine_block_translate_entity(b, owner, 0, move, false);
    }
    float weight = bb_input_float(b, 6, 0.0f);
    const float movement[] = {velocity.x, velocity.y, velocity.z};
    nmo_engine_block_translate_entity(b, owner, 0, movement, false);
    velocity.y -= weight * nmo_engine_block_delta_time(b) * 0.001f; /* gravity */
    nmo_engine_character_floor_fit_t fit = {.offset = offset, .weight = weight, .extents = {1.0f, 1.0f}};
    fit.follow = bb_input_int(b, 0, 0) != 0;
    fit.keep_in = bb_input_int(b, 2, 0) != 0;
    fit.det = bb_input_float(b, 3, 0.0f);
    nmo_engine_block_get_input_value(b, 4, &fit.extents, sizeof(fit.extents));
    fit.attenuation = bb_input_float(b, 5, 0.9f);
    nmo_engine_character_floor_state_t *state = nmo_engine_block_character_floor_state(b);
    nmo_engine_floor_support_t support;
    if (state == NULL || !nmo_engine_floor_character_support(engine, owner, &support)) {
        return NMO_ENGINE_BR_GENERICERROR;
    }
    fit.direction = bb_input_int(b, 7, 1);
    nmo_engine_character_floor_result_t result;
    nmo_engine_floor_fit_character(engine, owner, &support, &fit, state, &velocity, &result, floor_transition,
                                   b);
    nmo_engine_floor_settings_t settings = {0};
    nmo_engine_floor_settings(engine, result.floor, &settings);
    nmo_engine_block_set_output_value(b, 0, &result.floor, sizeof(result.floor));
    bb_set_output_int(b, 1, settings.type);
    nmo_engine_block_set_output_value(b, 2, &result.normal, sizeof(result.normal));
    bb_set_output_float(b, 3, result.distance);
    if (fit.keep_in) {
        nmo_engine_floor_track_last_frame(engine, owner);
    }
    if (offset > 0.0f) {
        const float move[] = {0.0f, offset, 0.0f};
        nmo_engine_block_translate_entity(b, owner, 0, move, false);
    }
    nmo_engine_block_set_output_value(b, 4, &velocity, sizeof(velocity));
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

static int bb_character_keep_on_floor_limits(nmo_engine_block_t *b)
{
    nmo_object_id_t owner = collision_entity(nmo_engine_block_engine(b), nmo_engine_block_owner(b));
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
    }
    if (owner == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_vector_t previous = {0};
    nmo_engine_block_get_local_value(b, 0, &previous, sizeof(previous));
    if (nmo_engine_floor_limit_character(nmo_engine_block_engine(b), owner, &previous)) {
        nmo_engine_block_set_local_value(b, 0, &previous, sizeof(previous));
    }
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

static int cb_character_keep_on_floor_limits(nmo_engine_block_t *b, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_LOAD) {
        nmo_vector_t pos;
        if (!collision_position(b, nmo_engine_block_owner(b), &pos)) {
            return NMO_ENGINE_BR_OWNERERROR;
        }
        nmo_engine_block_set_local_value(b, 0, &pos, sizeof(pos));
    }
    return NMO_ENGINE_BR_OK;
}

static const nmo_engine_block_desc_t floors_blocks[] = {
    {NMO_GUID_INIT(0x8e43cd12, 0x98dc215d), "Declare Floors", bb_declare_floors, NULL, NULL},
    {NMO_GUID_INIT(0x3a271561, 0x1d8c4b45), "Floor Manager Setup", bb_floor_manager_setup, NULL, NULL},
    {NMO_GUID_INIT(0x6dad424e, 0x54b6003d), "Get Nearest Floors", bb_get_nearest_floors, NULL, NULL},
    {NMO_GUID_INIT(0x43617677, 0x7de15e12), "Object Keep On Floor", bb_object_keep_on_floor, NULL, NULL},
    {NMO_GUID_INIT(0xdbac2124, 0x6adcbfa4), "Character Keep On Floor", bb_character_keep_on_floor, NULL,
     NULL},
    {NMO_GUID_INIT(0x136044b0, 0x1c59b21a), "Floor Slider", bb_floor_slider, NULL, NULL},
    {NMO_GUID_INIT(0x3de853bd, 0x133d0d2e), "Object Keep On Floor V2", bb_object_keep_on_floor_v2, NULL,
     NULL},
    {NMO_GUID_INIT(0xdbde2424, 0x6addef12), "Enhanced Character Keep On Floor",
     bb_enhanced_character_keep_on_floor, NULL, NULL},
    {NMO_GUID_INIT(0x788061fb, 0x249f29a1), "Character Keep On Floor Limits",
     bb_character_keep_on_floor_limits, cb_character_keep_on_floor_limits, NULL},
};

nmo_status_t bb_virtools_register_collision_floors(nmo_engine_t *engine)
{
    return bb_register_blocks(engine, floors_blocks, sizeof(floors_blocks) / sizeof(floors_blocks[0]));
}
