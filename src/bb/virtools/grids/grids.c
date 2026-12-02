/** @file grids.c Grid layers, cell iteration and the Grids pack registration. */

#include "grids.h"
#include "engine/sdk/nmo_engine_grid.h"
#include "engine/sdk/nmo_engine_manager_sdk.h"
#include "object/nmo_object_enum_defs.h"

static int32_t clamp_value(int32_t value)
{
    return value > 255 ? 255 : value < 0 ? 0 : value;
}

/* The original block leaves its input active. */
static int bb_set_grid_priority(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t grid = nmo_engine_block_target(b);
    if (!nmo_engine_grid_exists(engine, grid)) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_engine_grid_set_priority(engine, grid, bb_input_int(b, 0, 0));
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/* Read the layer input before selecting the grid for a read or a write. */
static bool locate_square(nmo_engine_block_t *b, nmo_engine_grid_cell_t *cell, int32_t *layer)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_vector_t position = grid_input_vector(b, 0, 0.0f, 0.0f, 0.0f);
    nmo_object_id_t ref = nmo_engine_block_get_input_object(b, 1);
    nmo_engine_entity_handle_t reference;
    bool has_ref = nmo_engine_entity_handle(engine, ref, &reference);
    *layer = bb_input_int(b, 2, 1);
    ref = has_ref ? nmo_engine_entity_resolve(engine, reference) : 0;
    return nmo_engine_grid_locate(engine, &position, ref, cell);
}

static int bb_get_square(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_grid_cell_t cell;
    int32_t layer, value = 0;
    if (locate_square(b, &cell, &layer)) {
        nmo_engine_grid_get_value(nmo_engine_block_engine(b), &cell, layer, &value);
    }
    nmo_engine_block_set_output_value(b, 0, &value, sizeof(value));
    return NMO_ENGINE_BR_OK;
}

static int bb_set_square(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    int32_t value = bb_input_int(b, 3, 255);
    nmo_engine_grid_cell_t cell;
    int32_t layer;
    if (locate_square(b, &cell, &layer)) {
        nmo_engine_grid_set_value(nmo_engine_block_engine(b), &cell, layer, clamp_value(value));
    }
    return NMO_ENGINE_BR_OK;
}

static int bb_fill_layer(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    int32_t layer = bb_input_int(b, 0, 1);
    int32_t value = clamp_value(bb_input_int(b, 1, 255));
    nmo_engine_grid_fill_layer(nmo_engine_block_engine(b), layer, value);
    return NMO_ENGINE_BR_OK;
}

/* Select the grid once, then publish its enabled outputs in reverse layer order. */
static int bb_switch_if_square(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_vector_t position = grid_input_vector(b, 0, 0.0f, 0.0f, 0.0f);
    nmo_object_id_t ref = nmo_engine_block_get_input_object(b, 1);
    nmo_engine_grid_cell_t cell;
    bool none = true;
    if (nmo_engine_grid_locate(engine, &position, ref, &cell)) {
        int count = nmo_engine_block_input_parameter_count(b) - 2;
        while (count > 0) {
            --count;
            int32_t layer = bb_input_int(b, count + 2, 1);
            int32_t value;
            if (nmo_engine_grid_get_value(engine, &cell, layer, &value)) {
                nmo_engine_block_set_output_value(b, count, &value, sizeof(value));
                if (value != 0) {
                    bb_activate_output(b, count + 1);
                    none = false;
                }
            }
        }
    }
    if (none) {
        bb_activate_output(b, 0);
    }
    return NMO_ENGINE_BR_OK;
}

/* The cursor uses the original local's four-word layout. */
static int bb_get_pos_from_value(nmo_engine_block_t *b)
{
    int32_t type = bb_input_int(b, 0, 1);
    int32_t value = bb_input_int(b, 1, 255);
    nmo_engine_grid_search_t search = {.comparison = CKEQUAL};
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        search.comparison = bb_input_int(b, 2, CKEQUAL);
        nmo_engine_block_set_local_value(b, 0, &search, sizeof(search));
    } else {
        bb_deactivate_input(b, 1);
    }
    size_t size = 0;
    const void *data = nmo_engine_block_local_data(b, 0, &size, NULL);
    if (data != NULL && size >= sizeof(search)) {
        memcpy(&search, data, sizeof(search));
    }
    nmo_engine_grid_cell_t cell;
    if (nmo_engine_grid_find_value(nmo_engine_block_engine(b), type, value, &search, &cell)) {
        const nmo_vector_t position = {(float)cell.column + 0.5f, 0.5f, (float)cell.row + 0.5f};
        nmo_engine_block_set_output_value(b, 0, &position, sizeof(position));
        nmo_engine_block_set_output_value(b, 1, &cell.grid, sizeof(cell.grid));
        nmo_engine_block_set_local_value(b, 0, &search, sizeof(search));
        bb_activate_output(b, 1);
    } else {
        bb_activate_output(b, 0);
    }
    return NMO_ENGINE_BR_OK;
}

/* Layer Slider's locals, in the DLL's order */
#define SLIDER_REACTION 0
#define SLIDER_CONTACTS 1
#define SLIDER_OLD_POSITION 2
#define SLIDER_ACCURACY 3

static int32_t slide_layer(void *user, int layer)
{
    return bb_input_int(user, layer + 1, 0);
}

static void slide_contact(void *user, int32_t index, const nmo_vector_t *position)
{
    nmo_engine_block_set_output_value(user, index, position, sizeof(*position));
}

static int bb_layer_slider(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t target = nmo_engine_block_target(b);
    nmo_engine_entity_handle_t handle;
    if (!nmo_engine_entity_handle(engine, target, &handle)) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_engine_grid_slide_settings_t settings = {0};
    size_t size = 0;
    const void *data = nmo_engine_block_local_data(b, SLIDER_OLD_POSITION, &size, NULL);
    if (data != NULL && size >= sizeof(settings.previous)) {
        memcpy(&settings.previous, data, sizeof(settings.previous));
    }
    float position[3];
    if (nmo_engine_block_entity_position(b, target, 0, position) != NMO_OK) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    settings.initial = (nmo_vector_t){position[0], position[1], position[2]};
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        settings.previous = settings.initial;
        nmo_engine_block_set_local_value(b, SLIDER_OLD_POSITION, &settings.previous,
                                         sizeof(settings.previous));
    }
    nmo_object_id_t *grids;
    size_t grid_count = nmo_engine_grid_scene_ids(engine, &grids);
    if (grid_count == 0) {
        nmo_free(nmo_engine_host_allocator(engine), grids);
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }

    settings.contact_limit = bb_local_int(b, SLIDER_CONTACTS, 0);
    settings.accumulate_reaction = settings.contact_limit != 0 || bb_local_int(b, SLIDER_REACTION, 0) != 0;
    settings.influence = bb_input_float(b, 0, 0.5f);
    settings.scale_reference = nmo_engine_block_target(b);
    settings.accuracy = bb_local_int(b, SLIDER_ACCURACY, 0);
    settings.layer_count = nmo_engine_block_input_parameter_count(b) - 1;
    nmo_vector_t reaction;
    bool contact = nmo_engine_grid_slide(engine, handle, grids, grid_count, &settings, slide_layer,
                                         slide_contact, b, &reaction);
    nmo_free(nmo_engine_host_allocator(engine), grids);
    if (settings.accuracy > 0 && nmo_engine_entity_resolve(engine, handle) != 0 &&
        nmo_engine_block_entity_position(b, target, 0, position) == NMO_OK) {
        nmo_engine_block_set_local_value(b, SLIDER_OLD_POSITION, position, sizeof(position));
    }
    if (contact) {
        bb_activate_output(b, 0);
        if (settings.accumulate_reaction) {
            nmo_engine_block_set_output_value(b, 0, &reaction, sizeof(reaction));
        }
    } else {
        bb_activate_output(b, 1);
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

static int bb_entity_fill(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t entity = nmo_engine_block_get_input_object(b, 0);
    nmo_engine_entity_handle_t handle;
    if (!nmo_engine_entity_handle(engine, entity, &handle)) {
        return NMO_ENGINE_BR_OK;
    }
    int32_t solid = bb_input_int(b, 1, -1);
    int32_t shape = bb_input_int(b, 2, -1);
    int32_t value = bb_input_int(b, 3, 255);
    if (nmo_engine_entity_resolve(engine, handle) != 0) {
        nmo_engine_grid_fill_entity(engine, entity, solid, shape, value, bb_local_int(b, 0, 0) != 0);
    }
    return NMO_ENGINE_BR_OK;
}

static const nmo_engine_block_desc_t grids_blocks[] = {
    {NMO_GUID_INIT(0x74412551, 0x6146504c), "Set Grid Priority", bb_set_grid_priority, NULL, NULL},
    {NMO_GUID_INIT(0x00a376e0, 0x326609e6), "Get Square From 3D Pos", bb_get_square, NULL, NULL},
    {NMO_GUID_INIT(0x73a67252, 0x1d5b39c1), "Set Square From 3D Pos", bb_set_square, NULL, NULL},
    {NMO_GUID_INIT(0x513344bb, 0x6b943d9f), "Fill Layer", bb_fill_layer, NULL, NULL},
    {NMO_GUID_INIT(0x254074c1, 0x22c0397e), "Switch If Square", bb_switch_if_square, NULL, NULL},
    {NMO_GUID_INIT(0x670616ad, 0x2a5c54ac), "Get Pos From Value", bb_get_pos_from_value, NULL, NULL},
    {NMO_GUID_INIT(0x7bac6da2, 0x1cbe76ed), "Layer Slider", bb_layer_slider, NULL, NULL},
    {NMO_GUID_INIT(0x672f0997, 0x563644cc), "3D Entity Fill", bb_entity_fill, NULL, NULL},
};

nmo_status_t bb_virtools_register_grids(nmo_engine_t *engine)
{
    nmo_status_t status =
        bb_register_blocks(engine, grids_blocks, sizeof(grids_blocks) / sizeof(grids_blocks[0]));
    return status == NMO_OK ? bb_virtools_register_grid_path(engine) : status;
}
