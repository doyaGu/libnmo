/** @file layers.c Runtime grid cell lookup, search and shape filling. */

#include "../../engine_internal.h"
#include "grid.h"
#include "engine/sdk/nmo_engine_grid.h"
#include "object/nmo_object_enum_defs.h"

#include <math.h>
#include <stdlib.h>

size_t nmo_engine_grid_scene_ids(nmo_engine_t *engine, nmo_object_id_t **out)
{
    if (out == NULL) {
        return 0;
    }
    size_t total = engine != NULL ? eng_grid_count(engine) : 0;
    size_t count = 0;
    nmo_object_id_t *ids =
        total > 0 ? (nmo_object_id_t *)eng_storage_calloc(engine->host_allocator, total, sizeof(*ids)) : NULL;
    for (size_t i = 0; ids != NULL && i < total; i++) {
        const eng_grid_t *grid = eng_grid_at(engine, i);
        if (grid != NULL && eng_in_scene(engine, grid->id)) {
            ids[count++] = grid->id;
        }
    }
    *out = ids;
    return count;
}

bool nmo_engine_grid_exists(nmo_engine_t *engine, nmo_object_id_t grid)
{
    return engine != NULL && eng_grid(engine, grid) != NULL;
}

bool nmo_engine_grid_set_priority(nmo_engine_t *engine, nmo_object_id_t id, int32_t priority)
{
    eng_grid_t *grid = engine != NULL ? eng_grid(engine, id) : NULL;
    if (grid == NULL) {
        return false;
    }
    grid->priority = priority;
    return true;
}

bool nmo_engine_grid_locate(nmo_engine_t *engine, const nmo_vector_t *position, nmo_object_id_t reference,
                            nmo_engine_grid_cell_t *cell)
{
    if (engine == NULL || position == NULL || cell == NULL) {
        return false;
    }
    int32_t ref = eng_entity_index(engine, reference);
    const eng_grid_t *grid = eng_grid_preferred(engine, position, ref);
    if (grid == NULL) {
        return false;
    }
    nmo_vector_t local = eng_grid_local(engine, grid, position, ref);
    *cell = (nmo_engine_grid_cell_t){grid->id, (int32_t)local.x, (int32_t)local.z};
    return true;
}

bool nmo_engine_grid_get_value(nmo_engine_t *engine, const nmo_engine_grid_cell_t *cell, int32_t type,
                               int32_t *value)
{
    if (engine == NULL || cell == NULL || value == NULL) {
        return false;
    }
    const eng_grid_t *grid = eng_grid(engine, cell->grid);
    const eng_layer_t *layer = grid != NULL ? eng_grid_layer(engine, grid, type) : NULL;
    if (layer == NULL) {
        return false;
    }
    *value = eng_layer_value(grid, layer, cell->column, cell->row);
    return true;
}

void nmo_engine_grid_set_value(nmo_engine_t *engine, const nmo_engine_grid_cell_t *cell, int32_t type,
                               int32_t value)
{
    if (engine == NULL || cell == NULL) {
        return;
    }
    const eng_grid_t *grid = eng_grid(engine, cell->grid);
    eng_layer_t *layer = grid != NULL ? eng_grid_layer(engine, grid, type) : NULL;
    if (layer != NULL) {
        eng_layer_set_value(grid, layer, cell->column, cell->row, value);
    }
}

void nmo_engine_grid_fill_layer(nmo_engine_t *engine, int32_t type, int32_t value)
{
    if (engine == NULL) {
        return;
    }
    nmo_object_id_t *grids;
    size_t count = nmo_engine_grid_scene_ids(engine, &grids);
    for (size_t i = 0; i < count; i++) {
        const eng_grid_t *grid = eng_grid(engine, grids[i]);
        eng_layer_t *layer = eng_grid_active(engine, grid) ? eng_grid_layer(engine, grid, type) : NULL;
        if (layer != NULL) {
            int64_t squares = (int64_t)grid->width * grid->length;
            for (int64_t s = 0; s < squares && s < layer->count; ++s) {
                layer->squares[s] = value;
            }
        }
    }
    eng_storage_free(engine->host_allocator, grids);
}

static bool compare_square(int32_t op, int32_t square, int32_t value)
{
    switch (op) {
    case CKEQUAL:
        return square == value;
    case CKNOTEQUAL:
        return square != value;
    case CKLESSER:
        return square < value;
    case CKLESSEREQUAL:
        return square <= value;
    case CKGREATER:
        return square > value;
    case CKGREATEREQUAL:
        return square >= value;
    default:
        return false;
    }
}

bool nmo_engine_grid_find_value(nmo_engine_t *engine, int32_t type, int32_t value,
                                nmo_engine_grid_search_t *next, nmo_engine_grid_cell_t *cell)
{
    if (engine == NULL || next == NULL || cell == NULL || next->grid_index < 0) {
        return false;
    }
    nmo_object_id_t *grids;
    size_t count = nmo_engine_grid_scene_ids(engine, &grids);
    int32_t column = next->column, row = next->row;
    for (int32_t c = next->grid_index; (size_t)c < count; ++c) {
        const eng_grid_t *grid = eng_grid(engine, grids[c]);
        const eng_layer_t *layer = eng_grid_active(engine, grid) ? eng_grid_layer(engine, grid, type) : NULL;
        if (layer != NULL) {
            for (; row < grid->length; ++row, column = 0) {
                for (; column < grid->width; ++column) {
                    if (compare_square(next->comparison, eng_layer_value(grid, layer, column, row), value)) {
                        *cell = (nmo_engine_grid_cell_t){grid->id, column, row};
                        next->column = column + 1;
                        next->row = row;
                        next->grid_index = c;
                        eng_storage_free(engine->host_allocator, grids);
                        return true;
                    }
                }
            }
        }
        column = row = 0;
    }
    eng_storage_free(engine->host_allocator, grids);
    return false;
}

/* The grid's world box: its local box, 0 to its size and a unit high, transformed */
static void grid_world_box(nmo_engine_t *engine, const eng_grid_t *grid, eng_vector_t *min, eng_vector_t *max)
{
    int32_t index = eng_entity_index(engine, grid->id);
    for (int corner = 0; corner < 8; corner++) {
        eng_vector_t local = {(corner & 1) ? (float)grid->width : 0.0f, (corner & 2) ? 1.0f : 0.0f,
                              (corner & 4) ? (float)grid->length : 0.0f};
        eng_vector_t world = local;
        if (index >= 0) {
            eng_entity_transform(engine, index, &world, &local, -1);
        }
        if (corner == 0) {
            *min = *max = world;
            continue;
        }
        min->x = fminf(min->x, world.x);
        min->y = fminf(min->y, world.y);
        min->z = fminf(min->z, world.z);
        max->x = fmaxf(max->x, world.x);
        max->y = fmaxf(max->y, world.y);
        max->z = fmaxf(max->z, world.z);
    }
}

static bool boxes_meet(const eng_vector_t *min1, const eng_vector_t *max1, const eng_vector_t *min2,
                       const eng_vector_t *max2)
{
    return min1->x <= max2->x && max1->x >= min2->x && min1->y <= max2->y && max1->y >= min2->y &&
           min1->z <= max2->z && max1->z >= min2->z;
}

/* Get2dCoordsFrom3dPos of the corners of a world box, as squares */
static void box_squares(nmo_engine_t *engine, const eng_grid_t *grid, const eng_vector_t *min,
                        const eng_vector_t *max, int32_t tx[8], int32_t ty[8])
{
    for (int corner = 0; corner < 8; corner++) {
        eng_vector_t point = {(corner & 4) ? max->x : min->x, (corner & 2) ? max->y : min->y,
                              (corner & 1) ? max->z : min->z};
        eng_vector_t local = eng_grid_local(engine, grid, &point, -1);
        tx[corner] = (int32_t)local.x;
        ty[corner] = (int32_t)local.z;
    }
}

static int32_t clamp_square(int32_t v, int32_t size)
{
    return v < 0 ? 0 : v >= size ? size - 1 : v;
}

/* FillBoundingBox: the squares under the box, on each active grid of the scene it meets */
static void fill_bounding_box(nmo_engine_t *engine, const nmo_object_id_t *grids, size_t count,
                              const eng_vector_t *min, const eng_vector_t *max, int32_t type, int32_t value)
{
    for (size_t i = 0; i < count; i++) {
        eng_grid_t *grid = eng_grid(engine, grids[i]);
        if (!eng_grid_active(engine, grid)) {
            continue;
        }
        eng_vector_t grid_min, grid_max;
        grid_world_box(engine, grid, &grid_min, &grid_max);
        if (!boxes_meet(min, max, &grid_min, &grid_max)) {
            continue;
        }
        int32_t left = grid->width - 1, right = 0, top = grid->length - 1, bottom = 0;
        int32_t tx[8], ty[8];
        box_squares(engine, grid, min, max, tx, ty);
        for (int c = 0; c < 8; c++) {
            left = tx[c] < left ? tx[c] : left;
            right = tx[c] > right ? tx[c] : right;
            top = ty[c] < top ? ty[c] : top;
            bottom = ty[c] > bottom ? ty[c] : bottom;
        }
        left = clamp_square(left, grid->width);
        right = clamp_square(right, grid->width);
        top = clamp_square(top, grid->length);
        bottom = clamp_square(bottom, grid->length);
        eng_layer_t *layer = type != -1 ? eng_grid_layer(engine, grid, type) : NULL;
        for (int32_t x = left; layer != NULL && x <= right; ++x) {
            for (int32_t y = top; y <= bottom; ++y) {
                eng_layer_set_value(grid, layer, x, y, value);
            }
        }
    }
}

/*
 * FillGridWithObjectShape: on each active grid of the scene the entity's box
 * meets, the squares round its box (one more on each side, two more after)
 * whose centre's upward ray in the grid hits the entity within a unit are
 * its surface (the solid layer); the squares beside them its outline (the
 * shape layer). The DLL's table runs a row one wider than the squares.
 */
static void fill_shape(nmo_engine_t *engine, int32_t entity, const nmo_object_id_t *grids, size_t count,
                       const eng_vector_t *min, const eng_vector_t *max, int32_t solid, int32_t shape,
                       int32_t value)
{
    for (size_t i = 0; i < count; i++) {
        eng_grid_t *grid = eng_grid(engine, grids[i]);
        if (!eng_grid_active(engine, grid)) {
            continue;
        }
        eng_vector_t grid_min, grid_max;
        grid_world_box(engine, grid, &grid_min, &grid_max);
        int32_t grid_entity = eng_entity_index(engine, grid->id);
        if (grid_entity < 0 || !boxes_meet(min, max, &grid_min, &grid_max)) {
            continue;
        }
        float min_x = (float)grid->width, min_y = (float)grid->length, max_x = 0.0f, max_y = 0.0f;
        int32_t tx[8], ty[8];
        box_squares(engine, grid, min, max, tx, ty);
        for (int c = 0; c < 8; c++) {
            min_x = tx[c] < (int32_t)min_x ? (float)tx[c] : min_x;
            max_x = tx[c] > (int32_t)max_x ? (float)tx[c] : max_x;
            min_y = ty[c] < (int32_t)min_y ? (float)ty[c] : min_y;
            max_y = ty[c] > (int32_t)max_y ? (float)ty[c] : max_y;
        }
        float width = (float)grid->width, length = (float)grid->length;
        min_x--;
        min_y--;
        max_x += 2.0f;
        max_y += 2.0f;
        min_x = min_x < 0.0f ? 0.0f : min_x >= width ? width - 1.0f : min_x;
        max_x = max_x < 0.0f ? 0.0f : max_x >= width ? width - 1.0f : max_x;
        min_y = min_y < 0.0f ? 0.0f : min_y >= length ? length - 1.0f : min_y;
        max_y = max_y < 0.0f ? 0.0f : max_y >= length ? length - 1.0f : max_y;
        int32_t columns = (int32_t)(max_x - min_x + 1.0f), rows = (int32_t)(max_y - min_y + 1.0f);
        if (columns <= 0 || rows <= 0) {
            continue;
        }
        size_t cells = (size_t)rows * (size_t)(columns + 1) + 1u;
        unsigned char *table = (unsigned char *)eng_storage_calloc(engine->host_allocator, cells, 1u);
        if (table == NULL) {
            continue;
        }
        size_t at = 0;
        float iz = min_y + 0.5f;
        for (int32_t r = (int32_t)min_y; (float)r <= max_y; r++, iz += 1.0f, at++) {
            float ix = min_x + 0.5f;
            for (int32_t c = (int32_t)min_x; (float)c <= max_x; c++, ix += 1.0f, at++) {
                eng_vector_t from_local = {ix, 0.0f, iz}, to_local = {ix, 1.0f, iz}, from, to;
                eng_entity_transform(engine, grid_entity, &from, &from_local, -1);
                eng_entity_transform(engine, grid_entity, &to, &to_local, -1);
                eng_ray_hit_t hit;
                if (eng_entity_ray_intersection(engine, entity, &from, &to, &hit) > 0) {
                    eng_vector_t world, in_grid;
                    eng_entity_transform(engine, entity, &world, &hit.point, -1);
                    in_grid = eng_grid_local(engine, grid, &world, -1);
                    float dx = in_grid.x - ix, dy = in_grid.y, dz = in_grid.z - iz;
                    if (sqrtf(dx * dx + dy * dy + dz * dz) < 1.0f) {
                        table[at] = 1;
                    }
                }
            }
        }
        eng_layer_t *layer = solid != -1 ? eng_grid_layer(engine, grid, solid) : NULL;
        at = 0;
        for (int32_t r = (int32_t)min_y; layer != NULL && (float)r <= max_y; r++, at++) {
            for (int32_t c = (int32_t)min_x; (float)c <= max_x; c++, at++) {
                if (table[at] == 1) {
                    eng_layer_set_value(grid, layer, c, r, value);
                }
            }
        }
        layer = shape != -1 ? eng_grid_layer(engine, grid, shape) : NULL;
        size_t stride = (size_t)columns + 1u;
        at = 0;
        for (int32_t r = (int32_t)min_y; layer != NULL && (float)r <= max_y; r++, at++) {
            for (int32_t c = (int32_t)min_x; (float)c <= max_x; c++, at++) {
                if (table[at] != 0) {
                    continue;
                }
                if (((float)c < max_x && table[at + 1] == 1) || ((float)c > min_x && table[at - 1] == 1)) {
                    eng_layer_set_value(grid, layer, c, r, value);
                }
                if (((float)r < max_y && at + stride < cells && table[at + stride] == 1) ||
                    ((float)r > min_y && at >= stride && table[at - stride] == 1)) {
                    eng_layer_set_value(grid, layer, c, r, value);
                }
            }
        }
        eng_storage_free(engine->host_allocator, table);
    }
}

void nmo_engine_grid_fill_entity(nmo_engine_t *engine, nmo_object_id_t object, int32_t solid, int32_t shape,
                                 int32_t value, bool bounds_only)
{
    if (engine == NULL) {
        return;
    }
    int32_t entity = eng_entity_index(engine, object);
    nmo_vector_t min, max;
    if (entity < 0 || !eng_entity_world_box(engine, entity, &min, &max) || min.x > max.x || min.y > max.y ||
        min.z > max.z) {
        return;
    }
    nmo_object_id_t *grids;
    size_t count = nmo_engine_grid_scene_ids(engine, &grids);
    if (bounds_only) {
        fill_bounding_box(engine, grids, count, &min, &max, solid, value);
    } else {
        fill_shape(engine, entity, grids, count, &min, &max, solid, shape, value);
    }
    eng_storage_free(engine->host_allocator, grids);
}
