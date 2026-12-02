/** @file shadows.c TT floor shadow controls and projected point outputs. */

#include "gravity.h"
#include "engine/sdk/nmo_engine_scene_effects.h"
#include "object/nmo_object_enum_defs.h"

static nmo_engine_floor_shadow_params_t read_floor_shadow(nmo_engine_block_t *b)
{
    return (nmo_engine_floor_shadow_params_t){
        .texture = nmo_engine_block_get_input_object(b, 0),
        .zoom = bb_input_float(b, 1, 2.0f),
        .max_height = bb_input_float(b, 2, 100.0f),
    };
}

int tt_gravity_simple_shadow(nmo_engine_block_t *b)
{
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        nmo_engine_block_clear_rendered_floor_shadow(b);
        nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, target, 0);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
        if (!nmo_engine_block_create_rendered_floor_shadow(b, "TT_SimpleShadow Material")) {
            return NMO_ENGINE_BR_PARAMETERERROR;
        }
        nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, target, 1);
    }
    nmo_engine_block_request_floor_shadow(b, target, read_floor_shadow);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

int tt_gravity_simple_shadow_callback(nmo_engine_block_t *b, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_RESET || message == NMO_ENGINE_MSG_DEACTIVATESCRIPT) {
        nmo_engine_block_clear_rendered_floor_shadow(b);
    }
    return NMO_ENGINE_BR_OK;
}

static void publish_projection_point(nmo_engine_block_t *block, int index, const nmo_vector_t *point)
{
    nmo_engine_block_set_output_value(block, index, point, sizeof(*point));
}

static void project_shadow(nmo_engine_block_t *block)
{
    nmo_engine_floor_projection_t *projection = nmo_engine_block_floor_projection(block);
    nmo_object_id_t target = nmo_engine_block_target(block);
    if (projection == NULL || !gravity_has_entity(block, target)) {
        return;
    }
    nmo_engine_t *engine = nmo_engine_block_engine(block);
    int32_t stopped = bb_local_int(block, 1, 0) != 0;
    nmo_engine_floor_projection_previous_t previous = nmo_engine_floor_projection_previous(engine, projection);
    if (bb_input_active(block, 1)) {
        bb_deactivate_input(block, 1);
        bb_activate_output(block, 1);
        /* The Off path removes the first previous receiver before this pass places the shadow. */
        nmo_engine_floor_projection_clear_first(engine, previous);
        stopped = 1;
    }
    if (bb_input_active(block, 0)) {
        bb_deactivate_input(block, 0);
        bb_activate_output(block, 0);
        stopped = 0;
    }
    nmo_object_id_t texture = nmo_engine_block_get_input_object(block, 1);
    nmo_engine_floor_projection_set_texture(engine, projection, texture);
    nmo_engine_floor_projection_view_t view = {0};
    view.source_blend = bb_input_int(block, 3, VXBLEND_ZERO);
    view.dest_blend = bb_input_int(block, 4, VXBLEND_SRCCOLOR);
    nmo_engine_block_get_input_value(block, 0, &view.light_offset, sizeof(view.light_offset));
    nmo_engine_block_get_input_value(block, 2, &view.size, sizeof(view.size));
    nmo_engine_block_project_floor_shadow(block, projection, target, previous, &view, publish_projection_point);
    bb_set_local_int(block, 1, stopped);
}

int tt_gravity_real_shadow_mapping(nmo_engine_block_t *block)
{
    if (nmo_engine_block_target(block) == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_engine_floor_projection_t *projection =
        nmo_engine_block_prepare_floor_projection(block, "SimpleShadow Material", project_shadow, false);
    if (projection == NULL) {
        return NMO_ENGINE_BR_OK;
    }
    nmo_engine_block_request_floor_projection(block, projection, true);
    if (bb_local_int(block, 1, 0) == 0) {
        return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    }
    nmo_engine_block_request_floor_projection(block, projection, false);
    return NMO_ENGINE_BR_OK;
}

int tt_gravity_real_shadow_mapping_callback(nmo_engine_block_t *block, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_LOAD) {
        nmo_engine_block_prepare_floor_projection(block, "SimpleShadow Material", project_shadow, true);
    } else {
        nmo_engine_floor_projection_t *projection = nmo_engine_block_floor_projection(block);
        if (projection != NULL && (message == NMO_ENGINE_MSG_PAUSE || message == NMO_ENGINE_MSG_RESET ||
            message == NMO_ENGINE_MSG_NEWSCENE || message == NMO_ENGINE_MSG_DEACTIVATESCRIPT)) {
            nmo_engine_floor_projection_clear(nmo_engine_block_engine(block), projection);
        }
    }
    return NMO_ENGINE_BR_OK;
}
