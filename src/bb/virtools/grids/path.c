/** @file path.c Grid route search and character following blocks. */

#include "grids.h"
#include "core/nmo_allocator_util.h"
#include "engine/sdk/nmo_engine_grid_path.h"
#include "engine/sdk/nmo_engine_manager_sdk.h"

/* Grid Path Init: the graph for the Layer inputs (Out), or Error when there is no grid */
static int bb_grid_path_init(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_allocator_t *alloc = nmo_engine_host_allocator(engine);
    bool available = nmo_engine_grid_path_available(engine);
    bb_deactivate_input(b, 0);
    int count = nmo_engine_block_input_parameter_count(b);
    int32_t *layers = (int32_t *)nmo_alloc(alloc, (size_t)(count > 0 ? count : 1) * sizeof(int32_t), 0u);
    if (!available || layers == NULL) {
        nmo_free(alloc, layers);
        return NMO_ENGINE_BR_GENERICERROR;
    }
    for (int i = 0; i < count; i++) {
        layers[i] = bb_input_int(b, i, 0);
    }
    bb_activate_output(b, nmo_engine_grid_path_build(engine, layers, count) ? 0 : 1);
    nmo_free(alloc, layers);
    return NMO_ENGINE_BR_OK;
}

#define SOLVER_PATH_TYPE 0
#define SOLVER_OPTIMIZE 1

/*
 * Grid Path Solver: On registers the target's problem (from Position In
 * Owner Ref to the Goal Position in its ref), which the manager solves
 * before the next frame's behaviors; then Found, with the path (an ID for
 * Character Grid Path Follow, a data array of positions, or a curve) and its
 * length, or Not Found. Reset gives the problem up.
 */
static int bb_grid_path_solver(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    bool available = nmo_engine_grid_path_available(engine);
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target == 0 || !available) {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OWNERERROR;
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        if (nmo_engine_grid_path_status(engine, target) == NMO_ENGINE_GRID_PATH_NONE) {
            nmo_engine_grid_path_request_t s = {0};
            s.start = grid_input_vector(b, 0, 0.0f, 0.0f, 0.0f);
            if (nmo_engine_block_version(b) == 0x00020000u) {
                s.goal_reference = nmo_engine_block_get_input_object(b, 2);
                s.goal = grid_input_vector(b, 1, 0.0f, 0.0f, 0.0f);
            } else {
                s.goal_reference = nmo_engine_block_get_input_object(b, 1);
                s.goal = grid_input_vector(b, 2, 0.0f, 0.0f, 0.0f);
            }
            s.heuristic = bb_input_int(b, 3, 1);
            s.diagonal = bb_input_int(b, 5, 0) != 0;
            s.obstacle_layer = bb_input_int(b, 6, 0);
            s.obstacle_threshold = bb_input_int(b, 7, 0);
            s.slowing_factor = bb_input_float(b, 8, 1.0f);
            s.use_linkers = bb_input_int(b, 9, 1) != 0;
            s.avoid_linker_obstacles = bb_input_int(b, 10, 0) != 0;
            s.heuristic_weight = bb_input_float(b, 4, 2.0f);
            s.optimize = bb_local_int(b, SOLVER_OPTIMIZE, 1) != 0;
            if (!nmo_engine_grid_path_start(engine, target, &s)) {
                bb_activate_output(b, 1);
                return NMO_ENGINE_BR_OWNERERROR;
            }
        }
        return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    }
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        nmo_engine_grid_path_cancel(engine, target);
        return NMO_ENGINE_BR_OK;
    }
    nmo_engine_grid_path_status_t state = nmo_engine_grid_path_status(engine, target);
    if (state == NMO_ENGINE_GRID_PATH_NONE) {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    if (state == NMO_ENGINE_GRID_PATH_FOUND) {
        int32_t form = bb_local_int(b, SOLVER_PATH_TYPE, NMO_ENGINE_GRID_PATH_FOLLOW_ID);
        float cost = -1.0f;
        uint32_t path = 0;
        bool reuse = form == NMO_ENGINE_GRID_PATH_ARRAY || form == NMO_ENGINE_GRID_PATH_CURVE;
        if (!nmo_engine_block_has_parameter(b, NMO_ENGINE_PARAMETER_OUTPUT, 0) ||
            !nmo_engine_block_has_parameter(b, NMO_ENGINE_PARAMETER_OUTPUT, 1) ||
            (reuse && nmo_engine_block_get_output_value(b, 0, &path, sizeof(path)) != NMO_OK) ||
            !nmo_engine_grid_path_take(engine, target, (nmo_engine_grid_path_form_t)form, &path, &cost)) {
            /* The SDK allows a retry, but this block ends the request on Error.
               The next Start must read its own goal. */
            nmo_engine_grid_path_cancel(engine, target);
            bb_activate_output(b, 1);
            return NMO_ENGINE_BR_GENERICERROR;
        }
        if (nmo_engine_block_set_output_value(b, 0, &path, sizeof(path)) != NMO_OK ||
            nmo_engine_block_set_output_value(b, 1, &cost, sizeof(cost)) != NMO_OK) {
            bb_activate_output(b, 1);
            return NMO_ENGINE_BR_GENERICERROR;
        }
        bb_activate_output(b, 0);
        return NMO_ENGINE_BR_OK;
    }
    if (state == NMO_ENGINE_GRID_PATH_NOT_FOUND) {
        nmo_engine_grid_path_cancel(engine, target);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

#define FOLLOW_MANAGE_TELEPORTERS 0

static void follow_emit_output(nmo_engine_block_t *block, int pos)
{
    if (pos >= 0 && pos < nmo_engine_block_output_count(block)) {
        bb_activate_output(block, pos);
    }
}

static void follow_on_event_impl(nmo_engine_block_t *block,
                                 nmo_engine_grid_follow_event_t event,
                                 nmo_object_id_t entity, bool teleports)
{
    switch (event) {
    case NMO_ENGINE_GRID_FOLLOW_EVENT_COLLISION:
        follow_emit_output(block, 2);
        nmo_engine_block_set_output_value(block, 0, &entity, sizeof(entity));
        break;
    case NMO_ENGINE_GRID_FOLLOW_EVENT_AVOIDANCE:
        follow_emit_output(block, 3);
        nmo_engine_block_set_output_value(block, 1, &entity, sizeof(entity));
        break;
    case NMO_ENGINE_GRID_FOLLOW_EVENT_ENTERING_TELEPORTER:
        if (teleports) {
            follow_emit_output(block, 4);
        }
        break;
    case NMO_ENGINE_GRID_FOLLOW_EVENT_TRAVELING_TELEPORTER:
        if (teleports) {
            follow_emit_output(block, 5);
        }
        break;
    case NMO_ENGINE_GRID_FOLLOW_EVENT_EXITING_TELEPORTER:
        if (teleports) {
            follow_emit_output(block, 6);
        }
        break;
    }
}

static void follow_on_event_basic(nmo_engine_block_t *block,
                                  nmo_engine_grid_follow_event_t event,
                                  nmo_object_id_t entity)
{
    follow_on_event_impl(block, event, entity, false);
}

static void follow_on_event_teleporters(nmo_engine_block_t *block,
                                        nmo_engine_grid_follow_event_t event,
                                        nmo_object_id_t entity)
{
    follow_on_event_impl(block, event, entity, true);
}

/*
 * Character Grid Path Follow: On follows the path of Path ID (one the
 * solver gave), or turns a follow that Off stopped back on; Out at its end,
 * Can't Follow Path when it cannot (or stays blocked), Collision and Avoid
 * on meeting others; with Manage Teleporters, the teleporter outputs.
 * Reset gives the follow up.
 */
static int bb_character_grid_path_follow(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t target = nmo_engine_block_target(b);
    int32_t path_id = bb_input_int(b, 0, 0);
    bool available = nmo_engine_grid_path_available(engine);
    if (target == 0 || path_id < 0 || !available) {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OWNERERROR;
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        if (nmo_engine_grid_follow_set_paused(engine, path_id, false)) {
            return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
        }
        nmo_engine_grid_follow_settings_t s = {0};
        if (bb_local_int(b, FOLLOW_MANAGE_TELEPORTERS, 0) != 0) {
            s.teleporter_enter_ms = bb_input_float(b, 8, 0.0f);
            s.teleporter_travel_ms = bb_input_float(b, 9, 0.0f);
            s.teleporter_exit_ms = bb_input_float(b, 10, 0.0f);
        }
        s.direction = bb_input_int(b, 1, 1);
        s.min_distance_factor = bb_input_float(b, 2, 0.2f);
        s.limit_angle = bb_input_float(b, 3, 1.2217305f);
        s.fuzziness = bb_input_float(b, 4, 0.0f);
        s.pingpong = bb_input_int(b, 5, 0) != 0;
        s.max_blocked_ms = bb_input_float(b, 6, 10000.0f);
        s.distance_blocked = bb_input_float(b, 7, 0.0f);
        bool teleports = nmo_engine_block_output_count(b) == 7;
        nmo_engine_grid_follow_event_fn on_event =
            teleports ? follow_on_event_teleporters : follow_on_event_basic;
        if (!nmo_engine_grid_follow_start(b, target, path_id, &s, on_event)) {
            bb_activate_output(b, 1);
            return NMO_ENGINE_BR_OK;
        }
        return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    }
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        nmo_engine_grid_follow_set_paused(engine, path_id, true);
    }
    if (bb_input_active(b, 2)) {
        bb_deactivate_input(b, 2);
        nmo_engine_grid_follow_cancel(engine, path_id);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    nmo_engine_grid_follow_status_t state = nmo_engine_grid_follow_status(engine, path_id);
    if (state == NMO_ENGINE_GRID_FOLLOW_FINISHED) {
        nmo_engine_grid_follow_cancel(engine, path_id);
        bb_activate_output(b, 0);
        return NMO_ENGINE_BR_OK;
    }
    if (state == NMO_ENGINE_GRID_FOLLOW_TIMED_OUT) {
        nmo_engine_grid_follow_cancel(engine, path_id);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

static const nmo_engine_block_desc_t grid_path_blocks[] = {
    {NMO_GUID_INIT(0x74d12456, 0x6f481719), "Grid Path Init", bb_grid_path_init, NULL, NULL},
    {NMO_GUID_INIT(0x17e75566, 0x0c5625a6), "Grid Path Solver", bb_grid_path_solver, NULL, NULL},
    {NMO_GUID_INIT(0x6d0a6dd3, 0x43765df4), "Character Grid Path Follow", bb_character_grid_path_follow, NULL,
     NULL},
};

nmo_status_t bb_virtools_register_grid_path(nmo_engine_t *engine)
{
    nmo_status_t status = nmo_engine_grid_path_register(engine);
    return status == NMO_OK ? bb_register_blocks(engine, grid_path_blocks,
                                                 sizeof(grid_path_blocks) / sizeof(grid_path_blocks[0]))
                            : status;
}
