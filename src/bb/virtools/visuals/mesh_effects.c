/** @file mesh_effects.c Visuals blocks for floor shadows, trails, marks, and vertex sprites. */

#include "visuals.h"
#include "engine/sdk/nmo_engine_material.h"

int visuals_simple_shadow(nmo_engine_block_t *b)
{
    if (!nmo_engine_block_prepare_floor_shadow(b)) {
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, nmo_engine_block_output_count(b) >= 2 ? 1 : 0);
        nmo_engine_block_remove_floor_shadow(b);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
    }
    nmo_object_id_t texture = nmo_engine_block_get_input_object(b, 0);
    nmo_engine_block_floor_shadow_texture(b, texture);
    nmo_object_id_t owner = nmo_engine_block_owner(b);
    float depth = bb_input_float(b, 1, 2.0f);
    float distance = bb_input_float(b, 2, 100.0f);
    nmo_engine_block_place_floor_shadow(b, owner, depth, distance);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

int visuals_simple_shadow_callback(nmo_engine_block_t *b, uint32_t message)
{
    if (nmo_engine_block_prepare_floor_shadow(b) && (message == NMO_ENGINE_MSG_PAUSE || message == NMO_ENGINE_MSG_RESET ||
                           message == NMO_ENGINE_MSG_DEACTIVATESCRIPT)) {
        nmo_engine_block_remove_floor_shadow(b);
    }
    return NMO_ENGINE_BR_OK;
}

static nmo_engine_trail_state_t trail_state(const nmo_engine_block_t *b)
{
    return (nmo_engine_trail_state_t){
        .entity = (nmo_object_id_t)bb_local_int(b, 0, 0),
        .first_vertex = bb_local_int(b, 1, 0),
        .second_vertex = bb_local_int(b, 2, 0),
    };
}

int visuals_solid_trail(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_engine_trail_state_t state = trail_state(b);
    nmo_object_id_t owner = nmo_engine_block_owner(b);
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        nmo_engine_object_set_visible(engine, state.entity, false);
        bb_set_local_int(b, 4, 0);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        nmo_engine_trail_reset(engine, owner, &state);
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
        nmo_engine_object_set_visible(engine, state.entity, true);
        bb_set_local_int(b, 4, 1);
    }
    int32_t count = bb_local_int(b, 3, 0);
    if (count != 0) {
        bb_set_local_int(b, 3, count - 1);
        return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    }
    int32_t delay = bb_input_int(b, 3, 1);
    bb_set_local_int(b, 3, (delay != 0 ? delay : 1) - 1);
    float width = bb_input_float(b, 0, 0.02f), length = bb_input_float(b, 1, 0.9f);
    float color[4] = {1.0f, 0.0f, 0.0f, 0.0f};
    nmo_engine_block_get_input_value(b, 2, color, sizeof(color));
    bool has_material = false;
    if (nmo_engine_trail_can_update(engine, owner, &state, &has_material)) {
        nmo_object_id_t texture = has_material ? nmo_engine_block_get_input_object(b, 4) : 0;
        nmo_engine_trail_update(engine, owner, &state, width, length, color, texture);
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

int visuals_solid_trail_callback(nmo_engine_block_t *b, uint32_t message)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_engine_trail_state_t state = trail_state(b);
    nmo_object_id_t owner = nmo_engine_block_owner(b);
    switch (message) {
    case NMO_ENGINE_MSG_LOAD:
        if (nmo_engine_trail_can_create(engine, owner)) {
            float color[4] = {1.0f, 0.0f, 0.0f, 0.0f};
            nmo_engine_block_get_input_value(b, 2, color, sizeof(color));
            nmo_engine_trail_state_t created = {0};
            if (nmo_engine_trail_create(engine, owner, color, &created)) {
                bb_set_local_int(b, 0, (int32_t)created.entity);
                bb_set_local_int(b, 1, created.first_vertex);
                bb_set_local_int(b, 2, created.second_vertex);
                bb_set_local_int(b, 4, 0);
            }
        }
        break;
    case NMO_ENGINE_MSG_PAUSE:
        nmo_engine_object_set_visible(engine, state.entity, false);
        break;
    case NMO_ENGINE_MSG_RESUME:
    case NMO_ENGINE_MSG_ACTIVATESCRIPT:
        if (bb_local_int(b, 4, 0) != 0) {
            nmo_engine_object_set_visible(engine, state.entity, true);
        }
        nmo_engine_trail_reset(engine, owner, &state);
        break;
    case NMO_ENGINE_MSG_RESET:
        nmo_engine_trail_reset(engine, owner, &state);
        break;
    case NMO_ENGINE_MSG_DEACTIVATESCRIPT:
        if (bb_local_int(b, 4, 0) != 0) {
            nmo_engine_object_set_visible(engine, state.entity, false);
        }
        break;
    default:
        break;
    }
    return NMO_ENGINE_BR_OK;
}

int visuals_mark_system(nmo_engine_block_t *b)
{
    if (!nmo_engine_block_prepare_marks(b)) {
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
        nmo_engine_block_clear_marks(b);
    } else if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    nmo_object_id_t frame = (nmo_object_id_t)bb_local_int(b, 3, 0);
    if (frame != 0) {
        nmo_engine_block_draw_marks_after_entity(b, frame);
    } else {
        nmo_engine_block_queue_marks(b);
    }
    bool end_mark = false;
    if (nmo_engine_block_input_count(b) > 3 && bb_input_active(b, 3)) {
        bb_deactivate_input(b, 3);
        bb_activate_output(b, 3);
        end_mark = true;
    } else if (!bb_input_active(b, 2)) {
        return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    }
    if (bb_input_active(b, 2)) {
        bb_deactivate_input(b, 2);
        bb_activate_output(b, 2);
    }
    nmo_vector_t point = visuals_input_vector(b, 0, 0.0f, 0.0f, 0.0f);
    nmo_object_id_t ref = nmo_engine_block_get_input_object(b, 2);
    nmo_vector_t normal = visuals_input_vector(b, 1, 0.0f, 0.0f, 0.0f);
    float color[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    nmo_engine_block_get_input_value(b, 3, color, sizeof(color));
    float size = bb_input_float(b, 4, 1.0f), life = bb_input_float(b, 6, 5000.0f);
    float offset = bb_input_float(b, 9, 0.0f);
    nmo_object_id_t material = nmo_engine_block_get_input_object(b, 5);
    float fade_time = bb_input_float(b, 7, 1000.0f);
    float uvs[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    nmo_engine_block_get_input_value(b, 8, uvs, sizeof(uvs));
    const nmo_engine_surface_mark_t mark = {
        .point = point, .normal = normal, .reference = ref, .size = size,
        .color = {color[0], color[1], color[2], color[3]},
        .lifespan = life, .offset = offset, .material = material, .fade_time = fade_time,
        .uv = {uvs[0], uvs[1], uvs[2], uvs[3]}, .band = bb_local_int(b, 2, 0) != 0,
        .end_band = end_mark,
    };
    nmo_engine_block_add_mark(b, &mark);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

int visuals_mark_system_callback(nmo_engine_block_t *b, uint32_t message)
{
    if (nmo_engine_block_prepare_marks(b) && (message == NMO_ENGINE_MSG_LOAD || message == NMO_ENGINE_MSG_RESET)) {
        nmo_engine_block_clear_marks(b);
        nmo_engine_block_resize_marks(b, bb_local_int(b, 1, 200));
    }
    return NMO_ENGINE_BR_OK;
}

static void vertex_render_off(nmo_engine_block_t *b, nmo_object_id_t target)
{
    bb_set_local_int(b, 2, 0);
    nmo_engine_block_draw_vertex_sprites(b, target, false);
}

int visuals_vertex_render(nmo_engine_block_t *b)
{
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (bb_local_int(b, 2, 0) == 0) {
        nmo_engine_block_draw_vertex_sprites(b, target, true);
        bb_set_local_int(b, 2, 1);
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
        nmo_engine_t *engine = nmo_engine_block_engine(b);
        nmo_object_id_t material = (nmo_object_id_t)bb_local_int(b, 1, 0);
        if (nmo_engine_material_prepare(engine, material)) {
            nmo_engine_material_set_texture(engine, material, nmo_engine_block_get_input_object(b, 0));
        }
    }
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 0);
        vertex_render_off(b, target);
        return NMO_ENGINE_BR_OK;
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

int visuals_vertex_render_callback(nmo_engine_block_t *b, uint32_t message)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (message == NMO_ENGINE_MSG_LOAD) {
        bb_set_local_int(b, 2, 0);
        nmo_object_id_t id = nmo_engine_vertex_sprite_material_create(engine);
        if (id == 0) {
            return NMO_ENGINE_BR_OK;
        }
        bb_set_local_int(b, 1, (int32_t)id);
        if (nmo_engine_material_prepare(engine, id)) {
            nmo_engine_material_set_texture(engine, id, nmo_engine_block_get_input_object(b, 0));
        }
    } else if (message == NMO_ENGINE_MSG_PAUSE || message == NMO_ENGINE_MSG_RESET ||
               message == NMO_ENGINE_MSG_DEACTIVATESCRIPT) {
        nmo_object_id_t target = nmo_engine_block_target(b);
        if (target != 0 && bb_local_int(b, 2, 0) != 0) {
            vertex_render_off(b, target);
        }
    }
    return NMO_ENGINE_BR_OK;
}

static void motion_blur_off(nmo_engine_block_t *b, nmo_object_id_t target)
{
    bb_set_local_int(b, 1, 0);
    nmo_engine_block_draw_motion_trail(b, target, false);
}

int visuals_motion_blur(nmo_engine_block_t *b)
{
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (!nmo_engine_block_prepare_motion_trail(b, target)) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    if (bb_local_int(b, 1, 0) == 0) {
        bb_set_local_int(b, 1, 1);
        nmo_engine_block_draw_motion_trail(b, target, true);
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
    }
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        motion_blur_off(b, target);
        return NMO_ENGINE_BR_OK;
    }
    nmo_engine_block_sample_motion_trail(b, target, bb_input_int(b, 0, 10));
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

int visuals_motion_blur_callback(nmo_engine_block_t *b, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_LOAD) {
        bb_set_local_int(b, 1, 0);
    } else if (message == NMO_ENGINE_MSG_PAUSE || message == NMO_ENGINE_MSG_RESET ||
               message == NMO_ENGINE_MSG_DEACTIVATESCRIPT) {
        nmo_object_id_t target = nmo_engine_block_target(b);
        if (target != 0 && bb_local_int(b, 1, 0) != 0) {
            motion_blur_off(b, target);
        }
    }
    return NMO_ENGINE_BR_OK;
}
