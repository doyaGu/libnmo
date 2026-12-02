/** @file slide.c Collision response against occupied grid cells. */

#include "../../engine_internal.h"
#include "grid.h"
#include "../../render/view/view.h"
#include "engine/sdk/nmo_engine_grid.h"
#include "object/nmo_class_ids.h"

#include <math.h>

/* A_Calculate_Ellipse_Vector: how far (x, y) is inside the ellipse of radii r1, r2 */
static bool ellipse_vector(float x, float y, float r1, float r2, float *out_x, float *out_y)
{
    float x_over_y = x / y;
    float ratio = r1 / r2;
    float ey = r1 / sqrtf(x_over_y * x_over_y + ratio * ratio);
    if (ey <= y) {
        return false;
    }
    *out_x = ey * x_over_y - x;
    *out_y = ey - y;
    return true;
}

static float row_length(const eng_matrix_t *m, int row)
{
    return sqrtf(m->m[row][0] * m->m[row][0] + m->m[row][1] * m->m[row][1] + m->m[row][2] * m->m[row][2]);
}

bool nmo_engine_grid_slide(nmo_engine_t *engine, nmo_engine_entity_handle_t handle,
                           const nmo_object_id_t *grids, size_t grid_count,
                           const nmo_engine_grid_slide_settings_t *settings,
                           nmo_engine_grid_layer_reader_fn read_layer,
                           nmo_engine_grid_contact_fn report_contact, void *user, nmo_vector_t *out_reaction)
{
    if (out_reaction != NULL) {
        *out_reaction = (nmo_vector_t){0};
    }
    if (engine == NULL || settings == NULL || grids == NULL || read_layer == NULL ||
        nmo_engine_entity_resolve(engine, handle) == 0) {
        return false;
    }
    int32_t entity = eng_entity_index(engine, handle.id);
    int32_t contact_count = settings->contact_limit;
    int32_t index_contact = 0;
    bool reaction = settings->accumulate_reaction;
    float influence = settings->influence;
    nmo_object_id_t target = settings->scale_reference;
    nmo_vector_t init_position = settings->initial, old_position = settings->previous;
    nmo_class_id_t class_id = nmo_world_class(engine->world, target);
    if (class_id == NMO_CID_CAMERA || class_id == NMO_CID_TARGETCAMERA) {
        float fov = 0.0f, front = 0.0f, back = 0.0f;
        eng_camera_fov(engine, target, &fov);
        eng_camera_planes(engine, target, &front, &back);
        influence = front * acosf(fov * 0.5f) * 1.2f * influence;
        if (influence < 0.5f) {
            influence = 0.5f;
        }
    } else if (class_id != NMO_CID_SPRITE3D && class_id != NMO_CID_3DENTITY) {
        influence *= eng_entity_radius(engine, entity);
    }
    int32_t precision = settings->accuracy;
    if (precision < 0) {
        precision = 0;
    }
    int32_t steps = precision;
    eng_vector_t step = {0.0f, 0.0f, 0.0f}, current;
    if (precision != 0) {
        eng_vector_t moved = {init_position.x - old_position.x, init_position.y - old_position.y,
                              init_position.z - old_position.z};
        steps =
            (int32_t)(sqrtf(moved.x * moved.x + moved.y * moved.y + moved.z * moved.z) / (influence - 0.1f));
        if (steps > precision) {
            steps = precision;
        }
        float parts = (float)steps + 1.0f;
        step = (eng_vector_t){moved.x / parts, moved.y / parts, moved.z / parts};
        current = old_position;
    } else {
        current = init_position;
    }
    bool contact = false;
    eng_vector_t total = {0.0f, 0.0f, 0.0f}, t = {0.0f, 0.0f, 0.0f}, is = {0.0f, 0.0f, 0.0f};
    bool has_parent = false;
    do {
        if (precision != 0) {
            current.x += step.x;
            current.y += step.y;
            current.z += step.z;
            eng_entity_set_position(engine, entity, &current, -1, false);
        }
        for (size_t g = 0; g < grid_count; g++) {
            nmo_object_id_t grid_id = grids[g];
            const eng_grid_t *grid = eng_grid(engine, grid_id);
            int32_t grid_entity = eng_entity_index(engine, grid_id);
            if (!eng_grid_active(engine, grid) || grid_entity < 0) {
                continue;
            }
            bool have_position = false, have_y = false, have_x = false, have_z = false;
            eng_vector_t pos = {0.0f, 0.0f, 0.0f};
            for (int input = 0; input < settings->layer_count; ++input) {
                int32_t type = read_layer(user, input);
                /* An active layer input may grow the engine's grid storage. */
                grid = eng_grid(engine, grid_id);
                if (nmo_engine_entity_resolve(engine, handle) == 0) {
                    if (out_reaction != NULL) {
                        *out_reaction = total;
                    }
                    return contact;
                }
                eng_layer_t *layer = grid != NULL ? eng_grid_layer(engine, grid, type) : NULL;
                if (layer == NULL) {
                    continue;
                }
                if (!have_position) {
                    pos = eng_grid_local(engine, grid, &current, -1);
                    have_position = true;
                }
                const eng_matrix_t *world = &eng_entity_at(engine, grid_entity)->world;
                if (!have_y) {
                    has_parent = eng_entity_at(engine, grid_entity)->parent >= 0;
                    if (has_parent) {
                        is.y = row_length(world, 1);
                    } else {
                        is = eng_entity_scale(engine, grid_entity, true);
                    }
                    is.y = influence / is.y;
                    have_y = true;
                }
                if (!(pos.y >= -is.y && pos.y < 1.0f + is.y)) {
                    continue;
                }
                int32_t w = grid->width;
                if (!have_x) {
                    if (has_parent) {
                        is.x = row_length(world, 0);
                    }
                    is.x = influence / is.x;
                    have_x = true;
                }
                float min_x = pos.x - is.x, max_x = pos.x + is.x;
                if (!(min_x < (float)w && max_x >= 0.0f)) {
                    continue;
                }
                int32_t l = grid->length;
                if (!have_z) {
                    if (has_parent) {
                        is.z = row_length(world, 2);
                    }
                    is.z = influence / is.z;
                    have_z = true;
                }
                float min_z = pos.z - is.z, max_z = pos.z + is.z;
                if (!(min_z < (float)l && max_z >= 0.0f)) {
                    continue;
                }
                int32_t x = pos.x >= 0.0f ? (int32_t)pos.x : (int32_t)(pos.x - 1.0f);
                int32_t y = pos.z >= 0.0f ? (int32_t)pos.z : (int32_t)(pos.z - 1.0f);
                /* how far it reaches into the next column or row; <= 0 is into it */
                float p1 = 1.0f, p3 = 1.0f, p5 = 1.0f, p7 = 1.0f;
                if (min_x >= 0.0f) {
                    p7 = min_x - (float)x;
                }
                if (max_x < (float)w) {
                    p3 = (float)(x + 1) - max_x;
                }
                if (min_z >= 0.0f) {
                    p5 = min_z - (float)y;
                }
                if (max_z < (float)l) {
                    p1 = (float)(y + 1) - max_z;
                }
                int flags = 0;
                t.x = 0.0f;
                t.z = 0.0f;
                if (p7 <= 0.0f) {
                    if (y >= 0 && y < l && eng_layer_value(grid, layer, x - 1, y) != 0) {
                        t.x = -p7;
                    } else {
                        flags |= 0x0001;
                    }
                } else if (p3 <= 0.0f) {
                    if (y >= 0 && y < l && eng_layer_value(grid, layer, x + 1, y) != 0) {
                        t.x = p3;
                    } else {
                        flags |= 0x0010;
                    }
                }
                if (p1 <= 0.0f) {
                    if (x >= 0 && x < w && eng_layer_value(grid, layer, x, y + 1) != 0) {
                        t.z = p1;
                    } else {
                        flags |= 0x0100;
                    }
                } else if (p5 <= 0.0f) {
                    if (x >= 0 && x < w && eng_layer_value(grid, layer, x, y - 1) != 0) {
                        t.z = -p5;
                    } else {
                        flags |= 0x1000;
                    }
                }
                float ex = 0.0f, ey = 0.0f;
                switch (flags) {
                case 0x0101: /* left, top */
                    if (eng_layer_value(grid, layer, x - 1, y + 1) != 0 &&
                        ellipse_vector(pos.x - (float)x, (float)(y + 1) - pos.z, is.x, is.z, &ex, &ey)) {
                        t.x = ex;
                        t.z = -ey;
                    }
                    break;
                case 0x1001: /* left, bottom */
                    if (eng_layer_value(grid, layer, x - 1, y - 1) != 0 &&
                        ellipse_vector(pos.x - (float)x, pos.z - (float)y, is.x, is.z, &ex, &ey)) {
                        t.x = ex;
                        t.z = ey;
                    }
                    break;
                case 0x0110: /* right, top */
                    if (eng_layer_value(grid, layer, x + 1, y + 1) != 0 &&
                        ellipse_vector((float)(x + 1) - pos.x, (float)(y + 1) - pos.z, is.x, is.z, &ex,
                                       &ey)) {
                        t.x = -ex;
                        t.z = -ey;
                    }
                    break;
                case 0x1010: /* right, bottom */
                    if (eng_layer_value(grid, layer, x + 1, y - 1) != 0 &&
                        ellipse_vector((float)(x + 1) - pos.x, pos.z - (float)y, is.x, is.z, &ex, &ey)) {
                        t.x = -ex;
                        t.z = ey;
                    }
                    break;
                default:
                    break;
                }
                if (t.x != 0.0f || t.z != 0.0f) {
                    eng_entity_translate(engine, entity, &t, grid_entity, false);
                    contact = true;
                    if (reaction) {
                        eng_entity_transform_vector(engine, grid_entity, &t, &t, -1, false);
                        total.x += t.x;
                        total.y += t.y;
                        total.z += t.z;
                    }
                    if (report_contact != NULL && index_contact < contact_count) {
                        index_contact++;
                        eng_vector_normalize(&t);
                        t.x *= influence;
                        t.y *= influence;
                        t.z *= influence;
                        eng_vector_t at = eng_entity_position(engine, entity, -1);
                        at.x -= t.x;
                        at.y -= t.y;
                        at.z -= t.z;
                        report_contact(user, index_contact, &at);
                    }
                    steps = 0;
                }
            }
        }
    } while (steps-- > 0);
    if (out_reaction != NULL) {
        *out_reaction = total;
    }
    return contact;
}
