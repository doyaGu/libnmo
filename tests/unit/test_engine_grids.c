#include "engine_fixture.h"
#include "engine/sdk/nmo_engine_curve.h"
#include "engine/sdk/nmo_engine_grid_path.h"

#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/builtin/nmo_grid_schemas.h"
#include "object/builtin/nmo_layer_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/builtin/nmo_parameteroperation_schemas.h"
#include "object/nmo_ref.h"
#include "object/nmo_object_edit.h"
#include "type/nmo_operations.h"
#include "type/nmo_type_guids.h"
#include "../../src/engine/engine_internal.h"

#include <string.h>

#define GUID_NOP NMO_GUID(0x302561c4, 0x0d282980)
#define GUID_SET_GRID_PRIORITY NMO_GUID(0x74412551, 0x6146504c)
#define GUID_GET_SQUARE NMO_GUID(0x00a376e0, 0x326609e6)
#define GUID_SET_SQUARE NMO_GUID(0x73a67252, 0x1d5b39c1)
#define GUID_FILL_LAYER NMO_GUID(0x513344bb, 0x6b943d9f)
#define GUID_SWITCH_IF_SQUARE NMO_GUID(0x254074c1, 0x22c0397e)
#define GUID_GET_POS_FROM_VALUE NMO_GUID(0x670616ad, 0x2a5c54ac)
#define GUID_LAYER_SLIDER NMO_GUID(0x7bac6da2, 0x1cbe76ed)
#define GUID_ENTITY_FILL NMO_GUID(0x672f0997, 0x563644cc)
#define GUID_TT_SWITCH_ON_LAYER NMO_GUID(0x1a151160, 0x1be26257)

/* A grid of width x length squares at (x, 0, z), scaled (1, 10, 1) as CKGrid's constructor scales it */
static nmo_object_id_t grid_at(engine_fixture_t *f, const char *name, int32_t width, int32_t length,
                               int32_t priority, float x, float z)
{
    nmo_object_id_t id = fixture_create(f, NMO_CID_GRID, name);
    nmo_grid_state_t *state = id != 0 ? (nmo_grid_state_t *)fixture_state(f, id) : NULL;
    if (state == NULL) {
        return 0;
    }
    state->width = width;
    state->length = length;
    state->priority = priority;
    state->has_grid_data = 1;
    state->base.world_matrix[0] = 1.0f;
    state->base.world_matrix[5] = 10.0f;
    state->base.world_matrix[10] = 1.0f;
    state->base.world_matrix[15] = 1.0f;
    state->base.world_matrix[12] = x;
    state->base.world_matrix[14] = z;
    return id;
}

/* A layer of the grid named after its type, with these squares (row by row) */
static nmo_object_id_t layer_of(engine_fixture_t *f, nmo_object_id_t grid, const char *type,
                                const int32_t *squares, size_t count)
{
    nmo_object_id_t id = fixture_create(f, NMO_CID_LAYER, type);
    nmo_layer_state_t *state = id != 0 ? (nmo_layer_state_t *)fixture_state(f, id) : NULL;
    nmo_grid_state_t *owner = (nmo_grid_state_t *)fixture_state(f, grid);
    if (state == NULL || owner == NULL) {
        return 0;
    }
    state->has_layer_data = 1;
    state->grid = nmo_ref_from_id(grid);
    state->format = 0;
    state->square_data = nmo_arena_alloc(nmo_document_internal_arena(f->document), count * sizeof(int32_t),
                                         _Alignof(int32_t));
    if (state->square_data == NULL) {
        return 0;
    }
    memcpy(state->square_data, squares, count * sizeof(int32_t));
    state->square_data_size = count * sizeof(int32_t);
    state->has_square_data = 1;
    const nmo_grid_layer_t entry = {nmo_ref_from_id(id), NULL};
    return nmo_array_append(&owner->layers, &entry) == NMO_OK ? id : 0;
}

static nmo_object_id_t entity_at(engine_fixture_t *f, uint32_t cid, const char *name, float x, float y, float z)
{
    nmo_object_id_t id = fixture_create(f, cid, name);
    nmo_3dentity_state_t *state = id != 0 ? (nmo_3dentity_state_t *)fixture_state(f, id) : NULL;
    if (state == NULL) {
        return 0;
    }
    state->world_matrix[12] = x;
    state->world_matrix[13] = y;
    state->world_matrix[14] = z;
    return id;
}

static nmo_object_id_t started(engine_fixture_t *f, nmo_guid_t guid, const char *name)
{
    nmo_object_id_t block = fixture_block(f, guid, name);
    if (block != 0) {
        fixture_link(f, f->script_in, BLOCK_IN(f, block, 0), 0);
    }
    return block;
}

static void input_vector(engine_fixture_t *f, nmo_object_id_t pin, float x, float y, float z)
{
    const float v[3] = {x, y, z};
    fixture_input_value(f, pin, v, sizeof(v));
}

static int32_t output_int(engine_fixture_t *f, nmo_object_id_t block, size_t pos)
{
    int32_t value = -1;
    read_value(f, BLOCK_POUT(f, block, pos), &value, sizeof(value));
    return value;
}

static int32_t square(engine_fixture_t *f, nmo_object_id_t grid_id, const char *type, int32_t x, int32_t y)
{
    eng_grid_t *grid = eng_grid(f->engine, grid_id);
    eng_layer_t *layer = eng_grid_layer(f->engine, grid, eng_grid_type_from_name(f->engine, type));
    return grid != NULL && layer != NULL ? eng_layer_value(grid, layer, x, y) : -1;
}

TEST(engine_grids, squares_come_from_the_preferred_grid)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    /* Low: 4 x 4 at the origin; High: 2 x 2 from x = 2, of a higher priority */
    nmo_object_id_t low = grid_at(&f, "Low", 4, 4, 0, 0.0f, 0.0f);
    nmo_object_id_t high = grid_at(&f, "High", 2, 2, 5, 2.0f, 0.0f);
    int32_t low_water[16] = {0}, low_fire[16] = {0};
    const int32_t high_water[4] = {3, 3, 3, 3};
    low_water[2 * 4 + 1] = 7;
    ASSERT_TRUE(low && high);
    ASSERT_TRUE(layer_of(&f, low, "Water", low_water, 16) != 0);
    ASSERT_TRUE(layer_of(&f, low, "Fire", low_fire, 16) != 0);
    ASSERT_TRUE(layer_of(&f, high, "Water", high_water, 4) != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t both = started(&f, GUID_GET_SQUARE, "Both");
    nmo_object_id_t only_low = started(&f, GUID_GET_SQUARE, "Only Low");
    nmo_object_id_t set = started(&f, GUID_SET_SQUARE, "Set");
    nmo_object_id_t fill = started(&f, GUID_FILL_LAYER, "Fill");
    nmo_object_id_t found = started(&f, GUID_SWITCH_IF_SQUARE, "Found");
    nmo_object_id_t empty = started(&f, GUID_SWITCH_IF_SQUARE, "Empty");
    ASSERT_TRUE(both && only_low && set && fill && found && empty);
    /* The layer types: 1 "- default -", then the layers' names in their order */
    const int32_t water = 2, fire = 3;
    input_vector(&f, BLOCK_PIN(&f, both, 0), 2.5f, 1.0f, 0.5f);
    fixture_input_int(&f, BLOCK_PIN(&f, both, 2), water);
    input_vector(&f, BLOCK_PIN(&f, only_low, 0), 1.5f, 1.0f, 2.5f);
    fixture_input_int(&f, BLOCK_PIN(&f, only_low, 2), water);
    input_vector(&f, BLOCK_PIN(&f, set, 0), 3.5f, 1.0f, 1.5f);
    fixture_input_int(&f, BLOCK_PIN(&f, set, 2), water);
    fixture_input_int(&f, BLOCK_PIN(&f, set, 3), 300);
    fixture_input_int(&f, BLOCK_PIN(&f, fill, 0), fire);
    fixture_input_int(&f, BLOCK_PIN(&f, fill, 1), 9);
    input_vector(&f, BLOCK_PIN(&f, found, 0), 1.5f, 1.0f, 2.5f);
    fixture_input_int(&f, BLOCK_PIN(&f, found, 2), water);
    input_vector(&f, BLOCK_PIN(&f, empty, 0), 0.5f, 1.0f, 0.5f);
    fixture_input_int(&f, BLOCK_PIN(&f, empty, 2), water);
    nmo_object_id_t found_outs[2], empty_outs[2];
    for (size_t i = 0; i < 2; i++) {
        found_outs[i] = fixture_block(&f, GUID_NOP, "Found Out");
        empty_outs[i] = fixture_block(&f, GUID_NOP, "Empty Out");
        fixture_link(&f, BLOCK_OUT(&f, found, i), BLOCK_IN(&f, found_outs[i], 0), 0);
        fixture_link(&f, BLOCK_OUT(&f, empty, i), BLOCK_IN(&f, empty_outs[i], 0), 0);
    }
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(water, eng_grid_type_from_name(f.engine, "Water"));
    ASSERT_EQ(1, eng_grid_type_from_name(f.engine, "- default -"));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(3, output_int(&f, both, 0));     /* in both grids: High's priority wins */
    ASSERT_EQ(7, output_int(&f, only_low, 0)); /* square (1, 2) of Low */
    ASSERT_EQ(255, square(&f, high, "Water", 1, 1)); /* 300 clamped */
    ASSERT_EQ(3, square(&f, high, "Water", 0, 1));
    for (int32_t i = 0; i < 16; i++) {
        ASSERT_EQ(9, square(&f, low, "Fire", i % 4, i / 4));
    }
    ASSERT_EQ(1u, runs(&f, found_outs[1]));
    ASSERT_EQ(0u, runs(&f, found_outs[0]));
    ASSERT_EQ(7, output_int(&f, found, 0));
    ASSERT_EQ(1u, runs(&f, empty_outs[0])); /* None */
    ASSERT_EQ(0u, runs(&f, empty_outs[1]));
    fixture_end(&f);
}

TEST(engine_grids, priority_and_positions_of_a_value)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t grid = grid_at(&f, "Grid", 3, 2, 0, 0.0f, 0.0f);
    nmo_object_id_t other = grid_at(&f, "Other", 3, 2, 1, 0.0f, 0.0f);
    const int32_t values[6] = {0, 5, 0, 5, 0, 5}, others[6] = {1, 1, 1, 1, 1, 1};
    ASSERT_TRUE(grid && other && layer_of(&f, grid, "Mark", values, 6) && layer_of(&f, other, "Mark", others, 6));
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t priority = started(&f, GUID_SET_GRID_PRIORITY, "Priority");
    nmo_object_id_t search = fixture_block(&f, GUID_GET_POS_FROM_VALUE, "Search");
    nmo_object_id_t each = fixture_block(&f, GUID_NOP, "Each");
    nmo_object_id_t done = fixture_block(&f, GUID_NOP, "Done");
    nmo_object_id_t get = fixture_block(&f, GUID_GET_SQUARE, "Get");
    ASSERT_TRUE(priority && search && each && done && get);
    fixture_input_int(&f, fixture_target(&f, priority), (int32_t)grid);
    fixture_input_int(&f, BLOCK_PIN(&f, priority, 0), 2);
    fixture_link(&f, BLOCK_OUT(&f, priority, 0), BLOCK_IN(&f, search, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, priority, 0), BLOCK_IN(&f, get, 0), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, search, 0), 2);
    fixture_input_int(&f, BLOCK_PIN(&f, search, 1), 5);
    fixture_input_int(&f, BLOCK_PIN(&f, search, 2), 1); /* Equal */
    fixture_link(&f, BLOCK_OUT(&f, search, 1), BLOCK_IN(&f, each, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, each, 0), BLOCK_IN(&f, search, 1), 0);
    fixture_link(&f, BLOCK_OUT(&f, search, 0), BLOCK_IN(&f, done, 0), 0);
    input_vector(&f, BLOCK_PIN(&f, get, 0), 1.5f, 1.0f, 0.5f);
    fixture_input_int(&f, BLOCK_PIN(&f, get, 2), 2);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(2, eng_grid(f.engine, grid)->priority);
    ASSERT_EQ(5, output_int(&f, get, 0)); /* Grid now above Other */
    /* The 5s of Grid, then none in Other's layer */
    ASSERT_EQ(3u, runs(&f, each));
    ASSERT_EQ(1u, runs(&f, done));
    float position[3] = {0};
    read_value(&f, BLOCK_POUT(&f, search, 0), position, sizeof(position));
    ASSERT_FLOAT_EQ(2.5f, position[0], 0.0f); /* square (2, 1), in the grid's space */
    ASSERT_FLOAT_EQ(0.5f, position[1], 0.0f);
    ASSERT_FLOAT_EQ(1.5f, position[2], 0.0f);
    ASSERT_EQ((int32_t)grid, output_int(&f, search, 1));
    fixture_end(&f);
}

TEST(engine_grids, layer_slider_keeps_the_entity_off_walls)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t grid = grid_at(&f, "Grid", 3, 3, 0, 0.0f, 0.0f);
    const int32_t walls[9] = {0, 0, 1, 0, 0, 1, 0, 0, 1}; /* column 2 */
    nmo_object_id_t mover = entity_at(&f, NMO_CID_3DENTITY, "Mover", 1.8f, 1.0f, 1.4f);
    ASSERT_TRUE(grid && mover && layer_of(&f, grid, "Wall", walls, 9));
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t slider = started(&f, GUID_LAYER_SLIDER, "Slider");
    nmo_object_id_t contact = fixture_block(&f, GUID_NOP, "Contact");
    nmo_object_id_t free_move = fixture_block(&f, GUID_NOP, "No Contact");
    ASSERT_TRUE(slider && contact && free_move);
    fixture_input_int(&f, fixture_target(&f, slider), (int32_t)mover);
    const float influence = 0.5f;
    fixture_input_value(&f, BLOCK_PIN(&f, slider, 0), &influence, sizeof(influence));
    fixture_input_int(&f, BLOCK_PIN(&f, slider, 1), 2);
    fixture_link(&f, BLOCK_OUT(&f, slider, 0), BLOCK_IN(&f, contact, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, slider, 1), BLOCK_IN(&f, free_move, 0), 0);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    /* The sphere reached 0.3 into column 2: pushed back to touch it */
    int32_t index = eng_entity_index(f.engine, mover);
    eng_vector_t at = eng_entity_position(f.engine, index, -1);
    ASSERT_FLOAT_EQ(1.5f, at.x, 1e-5f);
    ASSERT_FLOAT_EQ(1.4f, at.z, 1e-6f);
    ASSERT_EQ(1u, runs(&f, contact));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, free_move)); /* touching is no contact */
    ASSERT_TRUE(nmo_engine_behavior_is_active(f.engine, slider));
    fixture_end(&f);
}

typedef struct slider_layer_reads {
    nmo_engine_t *engine;
    nmo_object_id_t operation, mover;
    float x[2];
    size_t count;
} slider_layer_reads_t;

static void trace_slider_layer(const nmo_engine_event_t *event, void *user)
{
    slider_layer_reads_t *reads = user;
    if (event->kind == NMO_ENGINE_EVENT_OPERATION && event->object_id == reads->operation) {
        float world[16];
        if (reads->count < 2 && nmo_engine_entity_world_matrix(reads->engine, reads->mover, world)) {
            reads->x[reads->count] = world[12];
        }
        reads->count++;
    }
}

TEST(engine_grids, layer_slider_reads_the_layer_again_after_correcting_position)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t walls = grid_at(&f, "Walls", 3, 3, 0, 0.0f, 0.0f);
    nmo_object_id_t empty = grid_at(&f, "Empty", 3, 3, 0, 0.0f, 0.0f);
    const int32_t blocked[9] = {0, 0, 1, 0, 0, 1, 0, 0, 1};
    const int32_t clear[9] = {0};
    nmo_object_id_t mover = entity_at(&f, NMO_CID_3DENTITY, "Mover", 1.8f, 1.0f, 1.4f);
    ASSERT_TRUE(walls && empty && mover && layer_of(&f, walls, "Wall", blocked, 9) &&
                layer_of(&f, empty, "Wall", clear, 9));
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t slider = started(&f, GUID_LAYER_SLIDER, "Slider");
    ASSERT_TRUE(slider != 0);
    fixture_input_int(&f, fixture_target(&f, slider), (int32_t)mover);
    const float influence = 0.5f;
    fixture_input_value(&f, BLOCK_PIN(&f, slider, 0), &influence, sizeof(influence));
    nmo_object_id_t one = 0, operation = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
        CKPGUID_INT, "One", &one));
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_value(f.tx, one, "1"));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_operation(f.tx, f.script_id, NMO_OP_GUID_ADD, one, one, 0, &operation));
    const nmo_parameteroperation_state_t *sum = fixture_state(&f, operation);
    ASSERT_NOT_NULL(sum);
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, nmo_parameteroperation_out_id(sum),
        BLOCK_PIN(&f, slider, 1)));
    fixture_commit(&f, NULL);

    slider_layer_reads_t reads = {.engine = f.engine, .operation = operation, .mover = mover};
    nmo_engine_set_trace(f.engine, trace_slider_layer, &reads);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(2u, reads.count);
    ASSERT_FLOAT_EQ(1.8f, reads.x[0], 1e-6f);
    ASSERT_FLOAT_EQ(1.5f, reads.x[1], 1e-5f);
    fixture_end(&f);
}

TEST(engine_grids, switch_on_layer_and_entity_fill)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t grid = grid_at(&f, "Grid", 4, 4, 0, 0.0f, 0.0f);
    int32_t zone[16] = {0}, solid[16] = {0};
    zone[1 * 4 + 1] = 255;
    nmo_object_id_t mover = entity_at(&f, NMO_CID_3DENTITY, "Mover", 0.5f, 1.0f, 0.5f);
    nmo_object_id_t block = entity_at(&f, NMO_CID_3DOBJECT, "Block", 2.5f, 0.5f, 2.5f);
    nmo_object_id_t mesh = fixture_create(&f, NMO_CID_MESH, "Block Mesh");
    nmo_mesh_state_t *shape = mesh != 0 ? (nmo_mesh_state_t *)fixture_state(&f, mesh) : NULL;
    ASSERT_TRUE(grid && mover && block && shape);
    ASSERT_TRUE(layer_of(&f, grid, "Zone", zone, 16) && layer_of(&f, grid, "Solid", solid, 16));
    shape->vertices = (nmo_vertex_t *)nmo_arena_alloc(nmo_document_internal_arena(f.document), 8u * sizeof(nmo_vertex_t),
                                                      _Alignof(nmo_vertex_t));
    ASSERT_NOT_NULL(shape->vertices);
    memset(shape->vertices, 0, 8u * sizeof(nmo_vertex_t));
    for (int i = 0; i < 8; i++) {
        shape->vertices[i].position =
            (nmo_vector_t){(i & 1) ? 0.4f : -0.4f, (i & 2) ? 0.4f : -0.4f, (i & 4) ? 0.4f : -0.4f};
    }
    shape->vertex_count = 8;
    nmo_mesh_update_bounding_volumes(shape);
    ((nmo_3dentity_state_t *)fixture_state(&f, block))->current_mesh = nmo_ref_from_id(mesh);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t layer = started(&f, GUID_TT_SWITCH_ON_LAYER, "Layer");
    nmo_object_id_t fill = started(&f, GUID_ENTITY_FILL, "Fill");
    ASSERT_TRUE(layer && fill);
    fixture_input_int(&f, fixture_target(&f, layer), (int32_t)mover);
    fixture_input_int(&f, BLOCK_PIN(&f, layer, 1), 2); /* Zone */
    fixture_input_int(&f, BLOCK_PIN(&f, layer, 2), 255);
    /* In, Out, Enter, Exit */
    nmo_object_id_t outs[4];
    for (size_t i = 0; i < 4; i++) {
        outs[i] = fixture_block(&f, GUID_NOP, "Output");
        fixture_link(&f, BLOCK_OUT(&f, layer, i), BLOCK_IN(&f, outs[i], 0), 0);
    }
    fixture_input_int(&f, BLOCK_PIN(&f, fill, 0), (int32_t)block);
    fixture_input_int(&f, BLOCK_PIN(&f, fill, 1), 3); /* Solid */
    fixture_input_int(&f, BLOCK_PIN(&f, fill, 2), -1);
    fixture_input_int(&f, BLOCK_PIN(&f, fill, 3), 8);
    fixture_commit(&f, NULL);
    const int32_t box_only = 1;
    const nmo_behavior_state_t *fill_state = (const nmo_behavior_state_t *)fixture_state(&f, fill);
    ASSERT_TRUE(fill_state != NULL && fill_state->local_parameters.count > 0);
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine,
                                                 nmo_behavior_ref_array_get_id(&fill_state->local_parameters, 0),
                                                 &box_only, sizeof(box_only)));

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    int32_t index = eng_entity_index(f.engine, mover);
    /* In clears Was Inside only in part: outside on the first frame is an Exit, of no move */
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, outs[3]));
    float exit_vector[3] = {-1.0f, -1.0f, -1.0f};
    read_value(&f, BLOCK_POUT(&f, layer, 0), exit_vector, sizeof(exit_vector));
    ASSERT_FLOAT_EQ(0.0f, exit_vector[0], 0.0f);
    eng_entity_set_position(f.engine, index, &(eng_vector_t){1.5f, 1.0f, 1.5f}, -1, false);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, outs[2])); /* Enter */
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, outs[0])); /* In */
    eng_entity_set_position(f.engine, index, &(eng_vector_t){2.5f, 1.0f, 1.5f}, -1, false);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(2u, runs(&f, outs[3]));
    read_value(&f, BLOCK_POUT(&f, layer, 0), exit_vector, sizeof(exit_vector));
    ASSERT_FLOAT_EQ(1.0f, exit_vector[0], 1e-6f);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, outs[1])); /* Out */
    /* The block's box, 2.1 to 2.9, covers square (2, 2) only */
    ASSERT_EQ(8, square(&f, grid, "Solid", 2, 2));
    ASSERT_EQ(0, square(&f, grid, "Solid", 3, 2));
    ASSERT_EQ(0, square(&f, grid, "Solid", 1, 2));
    ASSERT_EQ(0, square(&f, grid, "Zone", 2, 2));
    fixture_end(&f);
}

#define GUID_GRID_PATH_INIT NMO_GUID(0x74d12456, 0x6f481719)
#define GUID_GRID_PATH_SOLVER NMO_GUID(0x17e75566, 0x0c5625a6)
#define GUID_CHARACTER_GRID_PATH_FOLLOW NMO_GUID(0x6d0a6dd3, 0x43765df4)

static nmo_object_id_t local_param(engine_fixture_t *f, nmo_object_id_t block, size_t pos)
{
    const nmo_behavior_state_t *state = (const nmo_behavior_state_t *)fixture_state(f, block);
    return state != NULL && pos < state->local_parameters.count
               ? nmo_behavior_ref_array_get_id(&state->local_parameters, pos)
               : 0;
}

/* A solver of the walker towards the goal, on layer 2 */
static nmo_object_id_t solver_of(engine_fixture_t *f, nmo_object_id_t walker, float gx, float gz, nmo_object_id_t after)
{
    nmo_object_id_t solver = fixture_block(f, GUID_GRID_PATH_SOLVER, "Solver");
    if (solver == 0) {
        return 0;
    }
    fixture_link(f, after, BLOCK_IN(f, solver, 0), 0);
    fixture_input_int(f, fixture_target(f, solver), (int32_t)walker);
    input_vector(f, BLOCK_PIN(f, solver, 0), 0.0f, 0.0f, 0.0f);
    input_vector(f, BLOCK_PIN(f, solver, 1), gx, 1.0f, gz);
    fixture_input_int(f, BLOCK_PIN(f, solver, 3), 1);
    const float factor = 2.0f, slowing = 1.0f, ms = 1.0f;
    fixture_input_value(f, BLOCK_PIN(f, solver, 4), &factor, sizeof(factor));
    fixture_input_int(f, BLOCK_PIN(f, solver, 5), 0);
    fixture_input_int(f, BLOCK_PIN(f, solver, 6), 2);
    fixture_input_int(f, BLOCK_PIN(f, solver, 7), 0);
    fixture_input_value(f, BLOCK_PIN(f, solver, 8), &slowing, sizeof(slowing));
    fixture_input_int(f, BLOCK_PIN(f, solver, 9), 1);
    fixture_input_int(f, BLOCK_PIN(f, solver, 10), 0);
    fixture_input_value(f, BLOCK_PIN(f, solver, 11), &ms, sizeof(ms));
    return solver;
}

TEST(engine_grids, path_solver_goes_round_the_wall)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t grid = grid_at(&f, "Grid", 5, 5, 0, 0.0f, 0.0f);
    int32_t walls[25] = {0};
    for (int y = 0; y < 4; y++) {
        walls[y * 5 + 2] = 255; /* column 2, open at row 4 */
    }
    nmo_object_id_t walker = entity_at(&f, NMO_CID_3DENTITY, "Walker", 0.5f, 1.0f, 0.5f);
    nmo_object_id_t other = entity_at(&f, NMO_CID_3DENTITY, "Other", 0.5f, 1.0f, 0.5f);
    ASSERT_TRUE(grid && walker && other && layer_of(&f, grid, "Wall", walls, 25));
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t init = started(&f, GUID_GRID_PATH_INIT, "Init");
    ASSERT_TRUE(init != 0);
    fixture_input_int(&f, BLOCK_PIN(&f, init, 0), 2);
    nmo_object_id_t solver = solver_of(&f, walker, 4.5f, 0.5f, BLOCK_OUT(&f, init, 0));
    nmo_object_id_t blocked = solver_of(&f, other, 2.5f, 1.5f, BLOCK_OUT(&f, init, 0)); /* a wall */
    nmo_object_id_t found = fixture_block(&f, GUID_NOP, "Found"), not_found = fixture_block(&f, GUID_NOP, "Not Found");
    ASSERT_TRUE(solver && blocked && found && not_found);
    fixture_link(&f, BLOCK_OUT(&f, solver, 0), BLOCK_IN(&f, found, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, blocked, 1), BLOCK_IN(&f, not_found, 0), 0);
    fixture_commit(&f, NULL);
    const int32_t list_of_points = 2;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, local_param(&f, solver, 0), &list_of_points,
                                                 sizeof(list_of_points)));

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f)); /* registered */
    ASSERT_EQ(0u, runs(&f, found));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f)); /* solved before the behaviors */
    ASSERT_EQ(1u, runs(&f, found));
    ASSERT_EQ(1u, runs(&f, not_found));
    nmo_object_id_t array = (nmo_object_id_t)output_int(&f, solver, 0);
    ASSERT_TRUE(array != 0);
    int32_t rows = nmo_engine_array_row_count(f.engine, array);
    ASSERT_TRUE(rows >= 3);
    bool through_gap = false;
    float first[3] = {0}, last[3] = {0};
    for (int32_t r = 0; r < rows; r++) {
        nmo_engine_cell_t cell;
        ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(f.engine, array, r, 0, &cell));
        ASSERT_TRUE(cell.data != NULL && cell.size >= 12u);
        float p[3];
        memcpy(p, cell.data, sizeof(p));
        ASSERT_EQ(0, square(&f, grid, "Wall", (int32_t)p[0], (int32_t)p[2])); /* never on the wall */
        through_gap = through_gap || p[2] > 4.0f;
        if (r == 0) {
            memcpy(first, p, sizeof(p));
        }
        memcpy(last, p, sizeof(p));
    }
    ASSERT_TRUE(through_gap);
    ASSERT_FLOAT_EQ(0.5f, first[0], 1e-6f); /* from the walker's square */
    ASSERT_FLOAT_EQ(0.5f, first[2], 1e-6f);
    ASSERT_FLOAT_EQ(4.5f, last[0], 1e-6f); /* to the goal's */
    ASSERT_FLOAT_EQ(0.5f, last[2], 1e-6f);
    float length = 0.0f;
    read_value(&f, BLOCK_POUT(&f, solver, 1), &length, sizeof(length));
    ASSERT_TRUE(length > 8.0f); /* the way round, not the 4 squares across */
    fixture_end(&f);
}

typedef struct path_test_heap {
    nmo_allocator_t base;
    bool armed;
    size_t attempts, fail_at, live;
} path_test_heap_t;

static void *path_test_alloc(void *user, size_t bytes, size_t alignment)
{
    path_test_heap_t *heap = user;
    if (heap->armed && heap->attempts++ == heap->fail_at) return NULL;
    void *data = nmo_alloc(&heap->base, bytes, alignment);
    if (data != NULL) ++heap->live;
    return data;
}

static void path_test_free(void *user, void *data)
{
    path_test_heap_t *heap = user;
    --heap->live;
    nmo_free(&heap->base, data);
}

/* Call the registered BB with its normal IO bits. The manager's pre-process
 * hook can then be run independently of the script that consumes its result. */
static int call_path_solver(nmo_engine_block_t *block, bool start)
{
    nmo_engine_block_activate_output(block, 0, false);
    nmo_engine_block_activate_output(block, 1, false);
    nmo_engine_block_activate_input(block, 0, start);
    return eng_block_call(block->engine, block->node, NMO_ARRAY_DATA(eng_node_t, &block->engine->nodes)[block->node].fn);
}

static nmo_object_id_t begin_open_grid(engine_fixture_t *f, const nmo_allocator_t *allocator)
{
    fixture_begin_document_with_allocator(f, allocator);
    nmo_object_id_t grid = grid_at(f, "Grid", 5, 5, 0, 0, 0);
    const int32_t floor[25] = {0};
    if (!grid || !layer_of(f, grid, "Floor", floor, 25)) return 0;
    nmo_object_id_t walker = entity_at(f, NMO_CID_3DENTITY, "Walker", 0.5f, 1, 0.5f);
    f->script_id = fixture_add_script(f, "Script", &f->script_in);
    fixture_begin_edit(f);
    return walker;
}

TEST(engine_grids, solver_starts_a_new_route_after_an_export_error)
{
    engine_fixture_t f;
    nmo_object_id_t walker = begin_open_grid(&f, NULL);
    ASSERT_TRUE(walker != 0);
    nmo_object_id_t solver = solver_of(&f, walker, 3.5f, 0.5f, f.script_in);
    nmo_object_id_t goal = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_ensure_input_parameter_source(f.tx, BLOCK_PIN(&f, solver, 1), &goal));
    fixture_commit(&f, NULL);
    int32_t form = NMO_ENGINE_GRID_PATH_ARRAY;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, local_param(&f, solver, 0), &form, sizeof(form)));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_TRUE(nmo_engine_grid_path_build(f.engine, (int32_t[]){2}, 1));
    nmo_engine_block_t block = {f.engine, eng_map_get(&f.engine->node_map, solver)};
    ASSERT_EQ(NMO_ENGINE_BR_ACTIVATENEXTFRAME, call_path_solver(&block, true));
    ASSERT_EQ(NMO_OK, eng_managers_pre_process(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_block_set_output_value(&block, 0, &walker, sizeof(walker)));
    ASSERT_EQ(NMO_ENGINE_BR_GENERICERROR, call_path_solver(&block, false));
    ASSERT_TRUE(nmo_engine_block_is_output_active(&block, 1));

    const float next[3] = {0.5f, 1, 3.5f};
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, goal, next, sizeof(next)));
    uint32_t array = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_block_set_output_value(&block, 0, &array, sizeof(array)));
    ASSERT_EQ(NMO_ENGINE_BR_ACTIVATENEXTFRAME, call_path_solver(&block, true));
    ASSERT_EQ(NMO_OK, eng_managers_pre_process(f.engine));
    ASSERT_EQ(NMO_ENGINE_BR_OK, call_path_solver(&block, false));
    array = (uint32_t)output_int(&f, solver, 0);
    nmo_engine_cell_t cell;
    int32_t last = nmo_engine_array_row_count(f.engine, array) - 1;
    ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(f.engine, array, last, 0, &cell));
    float point[3];
    ASSERT_EQ(sizeof(point), cell.size);
    memcpy(point, cell.data, sizeof(point));
    ASSERT_FLOAT_EQ(next[0], point[0], 0);
    ASSERT_FLOAT_EQ(next[2], point[2], 0);

    /* A missing output pin must not turn a failed publication into Found. */
    ASSERT_EQ(NMO_ENGINE_BR_ACTIVATENEXTFRAME, call_path_solver(&block, true));
    ASSERT_EQ(NMO_OK, eng_managers_pre_process(f.engine));
    nmo_engine_block_remove_parameter(&block, NMO_ENGINE_PARAMETER_OUTPUT, 1);
    ASSERT_EQ(NMO_ENGINE_BR_GENERICERROR, call_path_solver(&block, false));
    ASSERT_FALSE(nmo_engine_block_is_output_active(&block, 0));
    ASSERT_TRUE(nmo_engine_block_is_output_active(&block, 1));
    ASSERT_EQ(NMO_ENGINE_GRID_PATH_NONE, nmo_engine_grid_path_status(f.engine, walker));
    fixture_end(&f);
}

static void ignore_follow_event(nmo_engine_block_t *block, nmo_engine_grid_follow_event_t event,
                                nmo_object_id_t entity)
{
    (void)block;
    (void)event;
    (void)entity;
}

TEST(engine_grids, solver_reports_failure_when_cost_cannot_reach_its_destination)
{
    path_test_heap_t heap = {.base = nmo_allocator_default()};
    nmo_allocator_t allocator = nmo_allocator_custom(path_test_alloc, path_test_free, &heap);
    engine_fixture_t f;
    nmo_object_id_t walker = begin_open_grid(&f, &allocator);
    ASSERT_TRUE(walker != 0);
    nmo_object_id_t solver = solver_of(&f, walker, 3.5f, 0.5f, f.script_in);
    nmo_object_id_t cost = BLOCK_POUT(&f, solver, 1), last = cost;
    /* A long forwarding chain makes publication itself allocate. */
    for (unsigned i = 0; i < 20; ++i) {
        nmo_object_id_t output = 0;
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id,
                  NMO_SCRIPT_EDIT_PARAM_OUT, CKPGUID_FLOAT, "Forward", &output));
        ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, last, output));
        last = output;
    }
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_TRUE(nmo_engine_grid_path_build(f.engine, (int32_t[]){2}, 1));
    nmo_engine_block_t block = {f.engine, eng_map_get(&f.engine->node_map, solver)};
    const nmo_engine_grid_follow_settings_t settings = {.min_distance_factor = 1};
    const int32_t sentinel = -7;
    ASSERT_EQ(NMO_OK, nmo_engine_block_set_output_value(&block, 0, &sentinel, sizeof(sentinel)));
    for (heap.fail_at = 0;; ++heap.fail_at) {
        float source = -1, destination = -1;
        ASSERT_EQ(NMO_OK, nmo_engine_block_set_output_value(&block, 1, &source, sizeof(source)));
        ASSERT_EQ(NMO_ENGINE_BR_ACTIVATENEXTFRAME, call_path_solver(&block, true));
        ASSERT_EQ(NMO_OK, eng_managers_pre_process(f.engine));
        heap.attempts = 0;
        heap.armed = true;
        int rc = call_path_solver(&block, false);
        heap.armed = false;
        read_value(&f, cost, &source, sizeof(source));
        read_value(&f, last, &destination, sizeof(destination));
        if (rc == NMO_ENGINE_BR_OK) {
            ASSERT_TRUE(heap.fail_at > 0);
            ASSERT_EQ(0, output_int(&f, solver, 0));
            ASSERT_TRUE(source > 0);
            ASSERT_FLOAT_EQ(source, destination, 0);
            ASSERT_TRUE(nmo_engine_grid_follow_start(&block, walker, 0, &settings, ignore_follow_event));
            nmo_engine_grid_follow_cancel(f.engine, 0);
            ASSERT_FALSE(nmo_engine_grid_follow_start(&block, walker, 0, &settings, ignore_follow_event));
            break;
        }
        ASSERT_TRUE(heap.attempts > heap.fail_at);
        ASSERT_EQ(NMO_ENGINE_BR_GENERICERROR, rc);
        ASSERT_FALSE(nmo_engine_block_is_output_active(&block, 0));
        ASSERT_TRUE(nmo_engine_block_is_output_active(&block, 1));
        ASSERT_EQ(NMO_ENGINE_GRID_PATH_NONE, nmo_engine_grid_path_status(f.engine, walker));
        /* No failure may consume even the first follower ID or publish half a result. */
        ASSERT_FALSE(nmo_engine_grid_follow_start(&block, walker, 0, &settings, ignore_follow_event));
        ASSERT_EQ(sentinel, output_int(&f, solver, 0));
        ASSERT_FLOAT_EQ(-1, source, 0);
        ASSERT_FLOAT_EQ(-1, destination, 0);
    }
    fixture_end(&f);
    ASSERT_EQ(0u, heap.live);
}

static void add_door_layer(engine_fixture_t *f, nmo_object_id_t grid, const char *name, const int32_t *cells, size_t count)
{
    nmo_object_id_t door = layer_of(f, grid, name, cells, count);
    ASSERT_TRUE(door != 0);
    nmo_layer_state_t *layer = fixture_state(f, door);
    layer->has_version = true;
    layer->version = 3;
    layer->param_guid = NMO_GUID(0x16a90c1bu, 0x740d0f12u);
}

static void add_door_attribute(engine_fixture_t *f, const char *name, uint32_t *attribute)
{
    nmo_manager_entry_create_options_t door_type = {
        .enabled = true, .attribute_type_guid = CKPGUID_FLOAT, .category = "Test",
        .has_compatible_class_id = true, .compatible_class_id = NMO_CID_3DENTITY, .has_flags = true,
    };
    ASSERT_EQ(NMO_OK, nmo_object_edit_ensure_attribute_manager_entry(
        nmo_script_edit_document_edit(f->tx), name, &door_type, attribute));
}

static void exercise_path_registration(size_t existing, size_t fail_at, size_t *attempts, bool dispose_on_failure)
{
    path_test_heap_t heap = {.base = nmo_allocator_default(), .fail_at = fail_at};
    nmo_allocator_t allocator = nmo_allocator_custom(path_test_alloc, path_test_free, &heap);
    engine_fixture_t f;
    fixture_begin_document_with_allocator(&f, &allocator);
    /* The goal is on a second grid. The search must use both door linkers. */
    const int32_t floor[6] = {0}, doors[6] = {0, 0, 0, 4, 0, 0};
    for (int i = 0; i < 2; ++i) {
        nmo_object_id_t grid = grid_at(&f, "Grid", 3, 2, 0, 4.0f * (float)i, 0.0f);
        ASSERT_TRUE(layer_of(&f, grid, "Floor", floor, 6) != 0);
        add_door_layer(&f, grid, "Door", doors, 6);
    }
    nmo_object_id_t targets[9];
    ASSERT_TRUE(existing < sizeof(targets) / sizeof(targets[0]));
    for (size_t i = 0; i <= existing; ++i) {
        targets[i] = entity_at(&f, NMO_CID_3DENTITY, "Walker", 0.5f, 1.0f, 0.5f);
        ASSERT_TRUE(targets[i] != 0);
    }
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    uint32_t attribute = 0;
    add_door_attribute(&f, "Door", &attribute);
    nmo_object_id_t solver = solver_of(&f, targets[0], 6.5f, 0.5f, f.script_in);
    nmo_object_id_t source = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_ensure_input_parameter_source(f.tx, fixture_target(&f, solver), &source));
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(2u, eng_grid_count(f.engine));
    for (size_t i = 0; i <= existing; ++i) {
        ASSERT_TRUE(nmo_engine_object_set_attribute(f.engine, targets[i], (int32_t)attribute));
    }
    nmo_engine_block_t block = {f.engine, eng_map_get(&f.engine->node_map, solver)};
    ASSERT_TRUE(block.node >= 0 && NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[block.node].fn != NULL);
    for (size_t i = 0; i < existing; ++i) {
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, source, &targets[i], sizeof(targets[i])));
        ASSERT_EQ(NMO_ENGINE_BR_ACTIVATENEXTFRAME, call_path_solver(&block, true));
    }
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, source, &targets[existing], sizeof(targets[0])));
    heap.armed = true;
    int rc = call_path_solver(&block, true);
    heap.armed = false;
    if (attempts != NULL) *attempts = heap.attempts;

    if (fail_at != SIZE_MAX) {
        ASSERT_EQ(NMO_ENGINE_BR_OWNERERROR, rc);
        ASSERT_TRUE(nmo_engine_block_is_output_active(&block, 1));
        ASSERT_FALSE(nmo_engine_block_is_output_active(&block, 0));
        ASSERT_EQ(NMO_ENGINE_BR_OK, call_path_solver(&block, false));
        ASSERT_TRUE(nmo_engine_block_is_output_active(&block, 1)); /* no pending request */
        if (dispose_on_failure) {
            fixture_end(&f);
            ASSERT_EQ(0u, heap.live);
            return;
        }
        eng_managers_pre_process(f.engine); /* finish the old searches before retry */
        rc = call_path_solver(&block, true);
    }
    ASSERT_EQ(NMO_ENGINE_BR_ACTIVATENEXTFRAME, rc);
    eng_managers_pre_process(f.engine);
    for (size_t i = 0; i <= existing; ++i) {
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, source, &targets[i], sizeof(targets[i])));
        ASSERT_EQ(NMO_ENGINE_BR_OK, call_path_solver(&block, false));
        ASSERT_TRUE(nmo_engine_block_is_output_active(&block, 0)); /* Found consumes the path */
        ASSERT_FALSE(nmo_engine_block_is_output_active(&block, 1));
        ASSERT_EQ((int32_t)i, output_int(&f, solver, 0));
        float length = 0;
        read_value(&f, BLOCK_POUT(&f, solver, 1), &length, sizeof(length));
        ASSERT_TRUE(length > 0.0f);
    }
    heap.attempts = heap.fail_at = 0;
    heap.armed = true;
    rc = call_path_solver(&block, true); /* reclaimed context */
    heap.armed = false;
    ASSERT_EQ(NMO_ENGINE_BR_ACTIVATENEXTFRAME, rc);
    ASSERT_EQ(0u, heap.attempts);
    fixture_end(&f);
    ASSERT_EQ(0u, heap.live);
}

static void fail_each_registration_allocation(size_t existing)
{
    size_t attempts = 0;
    exercise_path_registration(existing, SIZE_MAX, &attempts, false);
    ASSERT_TRUE(attempts > 0);
    for (size_t fail_at = 0; fail_at < attempts; ++fail_at) {
        exercise_path_registration(existing, fail_at, NULL, false);
    }
    exercise_path_registration(existing, attempts - 1u, NULL, true);
}

static void check_straight_path(engine_fixture_t *f, nmo_engine_grid_path_form_t form,
                                uint32_t id, int32_t count, float x, float z)
{
    if (form == NMO_ENGINE_GRID_PATH_CURVE) {
        float length;
        ASSERT_EQ(NMO_OK, nmo_engine_curve_length(f->engine, id, &length));
        ASSERT_FLOAT_EQ((float)(count - 1), length, 0.001f);
    } else {
        ASSERT_EQ(count, nmo_engine_array_row_count(f->engine, id));
    }
    for (int32_t i = 0; i < count; ++i) {
        float point[3], t = (float)i / (float)(count - 1);
        if (form == NMO_ENGINE_GRID_PATH_CURVE) {
            ASSERT_TRUE(nmo_engine_curve_position(f->engine, id, t, point));
        } else {
            nmo_engine_cell_t cell;
            ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(f->engine, id, i, 0, &cell));
            ASSERT_EQ(sizeof(point), cell.size);
            memcpy(point, cell.data, sizeof(point));
        }
        ASSERT_FLOAT_EQ(0.5f + t * (x - 0.5f), point[0], 0.001f);
        ASSERT_FLOAT_EQ(0.5f + t * (z - 0.5f), point[2], 0.001f);
    }
}

static void find_two_point_path(engine_fixture_t *f, nmo_object_id_t walker)
{
    fixture_commit(f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f->engine, NMO_ENGINE_START_ALL));
    ASSERT_TRUE(nmo_engine_grid_path_build(f->engine, (int32_t[]){2}, 1));
    nmo_engine_grid_path_request_t request = {
        .goal = {1.5f, 1, 0.5f}, .obstacle_layer = 2, .heuristic = 1,
        .heuristic_weight = 2, .slowing_factor = 1, .use_linkers = true,
    };
    ASSERT_TRUE(nmo_engine_grid_path_start(f->engine, walker, &request));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f->engine, 20));
    ASSERT_EQ(NMO_ENGINE_GRID_PATH_FOUND, nmo_engine_grid_path_status(f->engine, walker));
}

TEST(engine_grids, shared_cells_cannot_collapse_a_path_to_its_endpoint)
{
    engine_fixture_t f;
    nmo_object_id_t walker = begin_open_grid(&f, NULL);
    nmo_object_id_t array = fixture_create(&f, NMO_CID_DATAARRAY, "Shared cells");
    nmo_object_id_t point = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_OUT,
                                                   CKPGUID_VECTOR, "Shared point", &point));
    bind_saved_parameter_cells(&f, array, point, CKPGUID_VECTOR, 2);
    find_two_point_path(&f, walker);
    nmo_vector_t before = {-1, -2, -3}, after;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, point, &before, sizeof(before)));
    uint32_t result = array;
    float cost = -1;
    ASSERT_FALSE(nmo_engine_grid_path_take(f.engine, walker, NMO_ENGINE_GRID_PATH_ARRAY, &result, &cost));
    ASSERT_EQ(array, result);
    ASSERT_FLOAT_EQ(-1, cost, 0);
    ASSERT_EQ(NMO_ENGINE_GRID_PATH_FOUND, nmo_engine_grid_path_status(f.engine, walker));
    ASSERT_EQ(2, nmo_engine_array_row_count(f.engine, array));
    ASSERT_EQ(point, nmo_engine_array_cell_parameter(f.engine, array, 0, 0));
    ASSERT_EQ(point, nmo_engine_array_cell_parameter(f.engine, array, 1, 0));
    read_value(&f, point, &after, sizeof(after));
    ASSERT_EQ(0, memcmp(&before, &after, sizeof(before)));
    result = 0;
    ASSERT_TRUE(nmo_engine_grid_path_take(f.engine, walker, NMO_ENGINE_GRID_PATH_ARRAY, &result, &cost));
    check_straight_path(&f, NMO_ENGINE_GRID_PATH_ARRAY, result, 2, 1.5f, 0.5f);
    fixture_end(&f);
}

/* What a parameter trace saw of one route. */
typedef struct route_trace {
    nmo_engine_t *engine;
    unsigned writes, copies;
} route_trace_t;

static void count_route_events(const nmo_engine_event_t *e, void *user)
{
    route_trace_t *seen = user;
    if (e->kind == NMO_ENGINE_EVENT_PARAMETER_WRITE) ++seen->writes;
    if (e->kind != NMO_ENGINE_EVENT_PARAMETER_COPY) return;
    ++seen->copies;
    /* All slots of a batch are stored before the first of its events. */
    const void *from, *to;
    size_t from_size, to_size;
    ASSERT_EQ(NMO_OK, nmo_engine_param_value(seen->engine, (nmo_object_id_t)e->result, &from, &from_size, NULL));
    ASSERT_EQ(NMO_OK, nmo_engine_param_value(seen->engine, e->object_id, &to, &to_size, NULL));
    ASSERT_EQ(from_size, to_size);
    ASSERT_EQ(0, memcmp(from, to, to_size));
}

static void trace_route(engine_fixture_t *f, route_trace_t *seen, uint64_t events)
{
    *seen = (route_trace_t){.engine = f->engine};
    nmo_engine_set_trace(f->engine, events ? count_route_events : NULL, seen);
    if (events) nmo_engine_set_trace_events(f->engine, events);
}
#define ROUTE_WRITES (UINT64_C(1) << NMO_ENGINE_EVENT_PARAMETER_WRITE)
#define ROUTE_COPIES (UINT64_C(1) << NMO_ENGINE_EVENT_PARAMETER_COPY)

static void take_connected_path(size_t fail_at, size_t *attempts, uint64_t events)
{
    path_test_heap_t heap = {.base = nmo_allocator_default(), .fail_at = fail_at};
    nmo_allocator_t allocator = nmo_allocator_custom(path_test_alloc, path_test_free, &heap);
    engine_fixture_t f;
    nmo_object_id_t walker = begin_open_grid(&f, &allocator);
    nmo_object_id_t array = fixture_create(&f, NMO_CID_DATAARRAY, "Forwarded path");
    nmo_object_id_t outputs[21] = {0};
    for (int i = 0; i <= 20; ++i) {
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_OUT,
                                                       CKPGUID_VECTOR, "Point", &outputs[i]));
        if (i) ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, outputs[i - 1], outputs[i]));
    }
    bind_saved_parameter_cells(&f, array, outputs[0], CKPGUID_VECTOR, 1);
    find_two_point_path(&f, walker);
    ASSERT_EQ(NMO_OK, nmo_engine_array_insert_row(f.engine, array, -1, NULL));
    nmo_object_id_t last = nmo_engine_array_cell_parameter(f.engine, array, 1, 0);
    nmo_vector_t sentinel = {-1, -2, -3};
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, outputs[0], &sentinel, sizeof(sentinel)));
    float cost = -1;
    uint32_t id = array;
    route_trace_t seen;
    trace_route(&f, &seen, events);
    heap.armed = true;
    bool taken = nmo_engine_grid_path_take(f.engine, walker, NMO_ENGINE_GRID_PATH_ARRAY, &id, &cost);
    heap.armed = false;
    if (attempts) *attempts = heap.attempts;
    ASSERT_EQ(array, id);
    ASSERT_EQ(outputs[0], nmo_engine_array_cell_parameter(f.engine, array, 0, 0));
    ASSERT_EQ(last, nmo_engine_array_cell_parameter(f.engine, array, 1, 0));
    if (!taken) {
        ASSERT_TRUE(heap.attempts > fail_at);
        ASSERT_FLOAT_EQ(-1, cost, 0);
        ASSERT_EQ(NMO_ENGINE_GRID_PATH_FOUND, nmo_engine_grid_path_status(f.engine, walker));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20));
        for (int i = 0; i <= 20; ++i) {
            nmo_vector_t actual;
            read_value(&f, outputs[i], &actual, sizeof(actual));
            ASSERT_EQ(0, memcmp(&sentinel, &actual, sizeof(actual)));
        }
        ASSERT_TRUE(nmo_engine_grid_path_take(f.engine, walker, NMO_ENGINE_GRID_PATH_ARRAY, &id, &cost));
    }
    check_straight_path(&f, NMO_ENGINE_GRID_PATH_ARRAY, id, 2, 1.5f, 0.5f);
    for (int i = 0; i <= 20; ++i) {
        nmo_vector_t actual;
        read_value(&f, outputs[i], &actual, sizeof(actual));
        ASSERT_FLOAT_EQ(0.5f, actual.x, 0);
        ASSERT_FLOAT_EQ(0.5f, actual.z, 0);
    }
    ASSERT_EQ(events & ROUTE_WRITES ? 2u : 0u, seen.writes);
    ASSERT_EQ(events & ROUTE_COPIES ? 20u : 0u, seen.copies);
    fixture_end(&f);
    ASSERT_EQ(0u, heap.live);
}

TEST(engine_grids, failed_path_take_preserves_every_forwarded_point)
{
    /* Some allocations have fallbacks. Try every site in a fresh world. */
    size_t attempts = 0;
    take_connected_path(SIZE_MAX, &attempts, 0);
    ASSERT_TRUE(attempts > 0);
    for (size_t i = 0; i < attempts; ++i) take_connected_path(i, NULL, 0);
}

TEST(engine_grids, route_points_forward_the_same_under_a_parameter_trace)
{
    take_connected_path(SIZE_MAX, NULL, ROUTE_WRITES);
    take_connected_path(SIZE_MAX, NULL, ROUTE_COPIES);
}

static void exercise_reused_path(nmo_engine_grid_path_form_t form)
{
    path_test_heap_t heap = {.base = nmo_allocator_default()};
    nmo_allocator_t allocator = nmo_allocator_custom(path_test_alloc, path_test_free, &heap);
    engine_fixture_t f;
    nmo_object_id_t walker = begin_open_grid(&f, &allocator);
    ASSERT_TRUE(walker != 0);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_TRUE(nmo_engine_grid_path_build(f.engine, (int32_t[]){2}, 1));
    nmo_engine_grid_path_request_t request = {
        .goal = {3.5f, 1, 0.5f}, .obstacle_layer = 2, .heuristic = 1,
        .heuristic_weight = 2, .slowing_factor = 1, .use_linkers = true,
    };
    ASSERT_TRUE(nmo_engine_grid_path_start(f.engine, walker, &request));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20));
    uint32_t id = 0;
    float cost;
    ASSERT_TRUE(nmo_engine_grid_path_take(f.engine, walker, form, &id, &cost));
    const uint32_t original = id;
    check_straight_path(&f, form, id, 4, 3.5f, 0.5f);

    request.goal.x = 0.5f;
    request.goal.z = 4.5f;
    ASSERT_TRUE(nmo_engine_grid_path_start(f.engine, walker, &request));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20));
    /* Fail successively later allocations, including those after the common prefix. */
    for (heap.fail_at = 0;; ++heap.fail_at) {
        heap.attempts = 0;
        heap.armed = true;
        cost = -1;
        bool taken = nmo_engine_grid_path_take(f.engine, walker, form, &id, &cost);
        heap.armed = false;
        ASSERT_EQ(original, id);
        if (taken) break;
        ASSERT_TRUE(heap.attempts > heap.fail_at);
        ASSERT_FLOAT_EQ(-1, cost, 0);
        ASSERT_EQ(NMO_ENGINE_GRID_PATH_FOUND, nmo_engine_grid_path_status(f.engine, walker));
        check_straight_path(&f, form, id, 4, 3.5f, 0.5f);
    }
    check_straight_path(&f, form, id, 5, 0.5f, 4.5f);
    fixture_end(&f);
    ASSERT_EQ(0u, heap.live);
}

TEST(engine_grids, failed_curve_reuse_preserves_control_points)
{
    exercise_reused_path(NMO_ENGINE_GRID_PATH_CURVE);
}

TEST(engine_grids, failed_array_reuse_preserves_rows)
{
    exercise_reused_path(NMO_ENGINE_GRID_PATH_ARRAY);
}

TEST(engine_grids, shorter_routes_replace_the_whole_array)
{
    engine_fixture_t f;
    nmo_object_id_t walker = begin_open_grid(&f, NULL);
    ASSERT_TRUE(walker != 0);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_TRUE(nmo_engine_grid_path_build(f.engine, (int32_t[]){2}, 1));
    uint32_t id = 0, original = 0;
    for (int i = 0; i < 3; ++i) {
        int32_t count = i == 1 ? 2 : 4;
        nmo_engine_grid_path_request_t request = {
            .goal = {(float)count - 0.5f, 1, 0.5f}, .obstacle_layer = 2, .heuristic = 1,
            .heuristic_weight = 2, .slowing_factor = 1, .use_linkers = true,
        };
        ASSERT_TRUE(nmo_engine_grid_path_start(f.engine, walker, &request));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20));
        float cost;
        ASSERT_TRUE(nmo_engine_grid_path_take(f.engine, walker, NMO_ENGINE_GRID_PATH_ARRAY, &id, &cost));
        if (!i) original = id;
        ASSERT_EQ(original, id);
        check_straight_path(&f, NMO_ENGINE_GRID_PATH_ARRAY, id, count, request.goal.x, request.goal.z);
    }
    fixture_end(&f);
}

/* Path and cost are stored as one batch. Observing it must not refuse it. */
TEST(engine_grids, solver_finds_the_same_route_under_a_parameter_trace)
{
    const uint64_t masks[] = {0, ROUTE_WRITES, ROUTE_COPIES, ROUTE_WRITES | ROUTE_COPIES};
    for (int form = NMO_ENGINE_GRID_PATH_FOLLOW_ID; form <= NMO_ENGINE_GRID_PATH_CURVE; ++form) {
        int32_t expected_path = 0;
        float expected_cost = 0;
        for (size_t mode = 0; mode < 4; ++mode) {
            engine_fixture_t f;
            nmo_object_id_t walker = begin_open_grid(&f, NULL);
            nmo_object_id_t solver = solver_of(&f, walker, 3.5f, 0.5f, f.script_in), dest = 0;
            ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                           CKPGUID_FLOAT, "Cost", &dest));
            ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, BLOCK_POUT(&f, solver, 1), dest));
            fixture_commit(&f, NULL);
            ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, local_param(&f, solver, 0), &form, sizeof(form)));
            ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
            ASSERT_TRUE(nmo_engine_grid_path_build(f.engine, (int32_t[]){2}, 1));
            nmo_engine_block_t block = {f.engine, eng_map_get(&f.engine->node_map, solver)};
            ASSERT_EQ(NMO_ENGINE_BR_ACTIVATENEXTFRAME, call_path_solver(&block, true));
            ASSERT_EQ(NMO_OK, eng_managers_pre_process(f.engine));
            route_trace_t seen;
            trace_route(&f, &seen, masks[mode]);
            ASSERT_EQ(NMO_ENGINE_BR_OK, call_path_solver(&block, false));
            ASSERT_TRUE(nmo_engine_block_is_output_active(&block, 0));
            ASSERT_FALSE(nmo_engine_block_is_output_active(&block, 1));
            float cost, copied;
            read_value(&f, BLOCK_POUT(&f, solver, 1), &cost, sizeof(cost));
            read_value(&f, dest, &copied, sizeof(copied));
            if (!mode) {
                expected_path = output_int(&f, solver, 0);
                expected_cost = cost;
            }
            ASSERT_EQ(expected_path, output_int(&f, solver, 0));
            ASSERT_FLOAT_EQ(expected_cost, cost, 0);
            ASSERT_FLOAT_EQ(cost, copied, 0);
            /* The path and its cost, and each point an array holds as a parameter. */
            const unsigned points = form == NMO_ENGINE_GRID_PATH_ARRAY
                ? (unsigned)nmo_engine_array_row_count(f.engine, (nmo_object_id_t)expected_path) : 0u;
            ASSERT_EQ(masks[mode] & ROUTE_WRITES ? 2u + points : 0u, seen.writes);
            ASSERT_EQ(masks[mode] & ROUTE_COPIES ? 1u : 0u, seen.copies);
            fixture_end(&f);
        }
    }
}

TEST(engine_grids, a_failed_path_export_can_be_retried)
{
    path_test_heap_t heap = {.base = nmo_allocator_default()};
    nmo_allocator_t allocator = nmo_allocator_custom(path_test_alloc, path_test_free, &heap);
    engine_fixture_t f;
    nmo_object_id_t walker = begin_open_grid(&f, &allocator);
    ASSERT_TRUE(walker != 0);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_TRUE(nmo_engine_grid_path_build(f.engine, (int32_t[]){2}, 1));
    const nmo_engine_grid_path_request_t request = {
        .goal = {3.5f, 1, 0.5f}, .obstacle_layer = 2, .heuristic = 1,
        .heuristic_weight = 2, .slowing_factor = 1, .use_linkers = true,
    };
    const nmo_engine_grid_path_form_t forms[] = {
        NMO_ENGINE_GRID_PATH_CURVE, NMO_ENGINE_GRID_PATH_ARRAY, NMO_ENGINE_GRID_PATH_FOLLOW_ID,
    };
    for (size_t i = 0; i < 3; i++) {
        ASSERT_TRUE(nmo_engine_grid_path_start(f.engine, walker, &request));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20));
        ASSERT_EQ(NMO_ENGINE_GRID_PATH_FOUND, nmo_engine_grid_path_status(f.engine, walker));
        uint32_t value = walker;
        float cost = -1;
        if (forms[i] != NMO_ENGINE_GRID_PATH_FOLLOW_ID) {
            ASSERT_FALSE(nmo_engine_grid_path_take(f.engine, walker, forms[i], &value, &cost));
            ASSERT_EQ(walker, value);
            ASSERT_EQ(NMO_ENGINE_GRID_PATH_FOUND, nmo_engine_grid_path_status(f.engine, walker));
        }
        if (i == 0) {
            nmo_world_iter_t it;
            nmo_world_query_begin(nmo_engine_world(f.engine),
                                  &(nmo_world_query_desc_t){.class_id = NMO_CID_CURVEPOINT}, &it);
            ASSERT_FALSE(nmo_world_query_next(&it));
        }
        value = 0;
        heap.armed = true;
        heap.attempts = heap.fail_at = 0;
        bool taken = nmo_engine_grid_path_take(f.engine, walker, forms[i], &value, &cost);
        heap.armed = false;
        ASSERT_FALSE(taken);
        ASSERT_EQ(0u, value);
        ASSERT_FLOAT_EQ(-1.0f, cost, 0);
        ASSERT_EQ(NMO_ENGINE_GRID_PATH_FOUND, nmo_engine_grid_path_status(f.engine, walker));
        ASSERT_TRUE(nmo_engine_grid_path_take(f.engine, walker, forms[i], &value, &cost));
        ASSERT_TRUE(cost > 0);
        ASSERT_EQ(NMO_ENGINE_GRID_PATH_NONE, nmo_engine_grid_path_status(f.engine, walker));
        if (forms[i] == NMO_ENGINE_GRID_PATH_CURVE) {
            float length;
            ASSERT_EQ(NMO_OK, nmo_engine_curve_length(f.engine, value, &length));
            ASSERT_FLOAT_EQ(3.0f, length, 0.001f);
        } else if (forms[i] == NMO_ENGINE_GRID_PATH_ARRAY) {
            ASSERT_EQ(4, nmo_engine_array_row_count(f.engine, value));
        } else {
            ASSERT_EQ(0u, value);
        }
    }
    fixture_end(&f);
    ASSERT_EQ(0u, heap.live);
}

TEST(engine_grids, first_path_registration_recovers_from_allocation_failure)
{
    fail_each_registration_allocation(0);
}

TEST(engine_grids, path_context_growth_preserves_active_searches_on_allocation_failure)
{
    /* The ninth concurrent target also grows the problem list, target map and free queue. */
    fail_each_registration_allocation(8);
}

enum indoor_scenario { BUILD_BRIDGE, DIRECT_EDGE, FIRST_DOOR_EDGE, GROW_DOOR_EDGES };

/* East and West have distinct door types. Crossing the middle grid requires
 * its precomputed indoor edge. On one grid the solver adds a direct edge. */
static void exercise_indoor_route(enum indoor_scenario scenario, size_t fail_at, size_t *out_calls)
{
    bool fail_build = scenario == BUILD_BRIDGE;
    path_test_heap_t heap = {.base = nmo_allocator_default(), .fail_at = fail_at};
    nmo_allocator_t allocator = nmo_allocator_custom(path_test_alloc, path_test_free, &heap);
    engine_fixture_t f;
    fixture_begin_document_with_allocator(&f, &allocator);
    const int32_t floor[10] = {0}, east[10] = {[5] = 4}, west[10] = {[9] = 4};
    const int32_t nine_doors[10] = {0, 4, 4, 4, 4, 4, 4, 4, 4, 4};
    for (int i = 0; i < 3; ++i) {
        nmo_object_id_t grid = grid_at(&f, "Grid", 5, 2, 0, 6.0f * (float)i, 0.0f);
        ASSERT_TRUE(layer_of(&f, grid, "Floor", floor, 10) != 0);
        if (i <= 1) {
            const int32_t *doors = i == 0 && scenario == GROW_DOOR_EDGES ? nine_doors : east;
            add_door_layer(&f, grid, "East", doors, 10);
        }
        if (i >= 1) add_door_layer(&f, grid, "West", west, 10);
    }
    nmo_object_id_t walkers[2], solvers[2];
    for (size_t i = 0; i < 2; ++i) {
        walkers[i] = entity_at(&f, NMO_CID_3DENTITY, "Walker", 0.5f, 1.0f, 0.5f);
    }
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    uint32_t east_attr = 0, west_attr = 0;
    add_door_attribute(&f, "East", &east_attr);
    add_door_attribute(&f, "West", &west_attr);
    for (size_t i = 0; i < 2; ++i) {
        solvers[i] = solver_of(&f, walkers[i], scenario == DIRECT_EDGE ? 2.5f : 16.5f, 0.5f, f.script_in);
    }
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(3u, eng_grid_count(f.engine));
    nmo_engine_block_t blocks[2];
    for (size_t i = 0; i < 2; ++i) {
        ASSERT_TRUE(nmo_engine_object_set_attribute(f.engine, walkers[i], (int32_t)east_attr));
        ASSERT_TRUE(nmo_engine_object_set_attribute(f.engine, walkers[i], (int32_t)west_attr));
        blocks[i] = (nmo_engine_block_t){f.engine, eng_map_get(&f.engine->node_map, solvers[i])};
    }

    heap.armed = fail_build;
    int rc = call_path_solver(&blocks[0], true);
    heap.armed = false;
    if (fail_build && out_calls != NULL) *out_calls = heap.attempts;
    if (fail_build && fail_at != SIZE_MAX) {
        ASSERT_EQ(NMO_ENGINE_BR_OWNERERROR, rc);
        ASSERT_TRUE(nmo_engine_block_is_output_active(&blocks[0], 1));
        ASSERT_FALSE(nmo_engine_block_is_output_active(&blocks[0], 0));
        rc = call_path_solver(&blocks[0], true);
    }
    ASSERT_EQ(NMO_ENGINE_BR_ACTIVATENEXTFRAME, rc);
    ASSERT_EQ(NMO_ENGINE_BR_ACTIVATENEXTFRAME, call_path_solver(&blocks[1], true));
    heap.armed = !fail_build;
    eng_managers_pre_process(f.engine);
    heap.armed = false;
    if (!fail_build && out_calls != NULL) *out_calls = heap.attempts;
    if (!fail_build && fail_at != SIZE_MAX) {
        ASSERT_TRUE(heap.attempts > fail_at);
        ASSERT_EQ(NMO_ENGINE_BR_OK, call_path_solver(&blocks[0], false));
        ASSERT_TRUE(nmo_engine_block_is_output_active(&blocks[0], 1));
        ASSERT_FALSE(nmo_engine_block_is_output_active(&blocks[0], 0));
    }
    ASSERT_EQ(NMO_ENGINE_BR_OK, call_path_solver(&blocks[1], false));
    ASSERT_TRUE(nmo_engine_block_is_output_active(&blocks[1], 0));
    float expected = 0;
    read_value(&f, BLOCK_POUT(&f, solvers[1], 1), &expected, sizeof(expected));
    ASSERT_TRUE(expected > 0);
    if (!fail_build && fail_at != SIZE_MAX) {
        ASSERT_EQ(NMO_ENGINE_BR_ACTIVATENEXTFRAME, call_path_solver(&blocks[0], true));
        eng_managers_pre_process(f.engine);
    }
    ASSERT_EQ(NMO_ENGINE_BR_OK, call_path_solver(&blocks[0], false));
    ASSERT_TRUE(nmo_engine_block_is_output_active(&blocks[0], 0));
    ASSERT_FALSE(nmo_engine_block_is_output_active(&blocks[0], 1));
    float cost = 0;
    read_value(&f, BLOCK_POUT(&f, solvers[0], 1), &cost, sizeof(cost));
    ASSERT_FLOAT_EQ(expected, cost, 1e-6f);
    fixture_end(&f);
    ASSERT_EQ(0u, heap.live);
}

TEST(engine_grids, indoor_graph_construction_retries_after_each_allocation_failure)
{
    size_t calls = 0;
    exercise_indoor_route(BUILD_BRIDGE, SIZE_MAX, &calls);
    ASSERT_TRUE(calls > 0);
    for (size_t i = 0; i < calls; ++i) exercise_indoor_route(BUILD_BRIDGE, i, NULL);
}

TEST(engine_grids, indoor_search_failure_is_local_and_retryable)
{
    const enum indoor_scenario scenarios[] = {DIRECT_EDGE, FIRST_DOOR_EDGE, GROW_DOOR_EDGES};
    for (size_t s = 0; s < sizeof(scenarios) / sizeof(scenarios[0]); ++s) {
        size_t calls = 0;
        exercise_indoor_route(scenarios[s], SIZE_MAX, &calls);
        ASSERT_TRUE(calls >= 2u && (calls % 2u) == 0u);
        for (size_t i = 0; i < calls / 2u; ++i) {
            exercise_indoor_route(scenarios[s], i, NULL);
        }
    }
}

/* The messages sent to one object, by type */
typedef struct sent_log {
    nmo_object_id_t object;
    int32_t counts[8];
} sent_log_t;

static void on_sent(const nmo_engine_event_t *event, void *user_data)
{
    sent_log_t *log = (sent_log_t *)user_data;
    if (event->kind == NMO_ENGINE_EVENT_MESSAGE_SENT && event->object_id == log->object && event->result >= 0 &&
        event->result < 8) {
        log->counts[event->result]++;
    }
}

static void set_path_obstacle(nmo_engine_t *engine, nmo_object_id_t object, int32_t type)
{
    ASSERT_TRUE(nmo_engine_object_set_attribute(engine, object, type));
    eng_attribute_t *attribute = eng_attribute_find(engine, object, type);
    ASSERT_NOT_NULL(attribute);
    attribute->fields = eng_storage_calloc(engine->world_allocator, 3, sizeof(*attribute->fields));
    ASSERT_NOT_NULL(attribute->fields);
    attribute->field_count = 3;
    attribute->fields[0] = 1;
    const float radius = 0.25f;
    memcpy(&attribute->fields[1], &radius, sizeof(radius));
    memcpy(&attribute->fields[2], &radius, sizeof(radius));
}

static void exercise_grid_follower(bool rewind)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
#ifdef NMO_HAS_CHECKPOINTS
    if (rewind) f.region_capacity = 4u * 1024u * 1024u;
#endif
    nmo_object_id_t grid = grid_at(&f, "Grid", 5, 5, 0, 0.0f, 0.0f);
    const int32_t open[25] = {0};
    nmo_object_id_t walker = entity_at(&f, NMO_CID_CHARACTER, "Walker", 0.5f, 1.0f, 0.5f);
    nmo_object_id_t obstacle = rewind ? entity_at(&f, NMO_CID_3DENTITY, "Obstacle", 0.5f, 1.0f, 4.5f) : 0;
    ASSERT_TRUE(grid && walker && layer_of(&f, grid, "Floor", open, 25));
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t init = started(&f, GUID_GRID_PATH_INIT, "Init");
    ASSERT_TRUE(init != 0);
    fixture_input_int(&f, BLOCK_PIN(&f, init, 0), 2);
    nmo_object_id_t solver = solver_of(&f, walker, 3.5f, 0.5f, BLOCK_OUT(&f, init, 0));
    nmo_object_id_t follow = fixture_block(&f, GUID_CHARACTER_GRID_PATH_FOLLOW, "Follow");
    nmo_object_id_t done = fixture_block(&f, GUID_NOP, "Done");
    ASSERT_TRUE(solver && follow && done);
    fixture_link(&f, BLOCK_OUT(&f, solver, 0), BLOCK_IN(&f, follow, 0), 0);
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, BLOCK_POUT(&f, solver, 0), BLOCK_PIN(&f, follow, 0)));
    fixture_input_int(&f, fixture_target(&f, follow), (int32_t)walker);
    fixture_input_int(&f, BLOCK_PIN(&f, follow, 1), 1);
    const float change = 0.2f, angle = 1.2217305f, fuzzy = 0.0f, blocked_time = 10000.0f, blocked_distance = 0.0f;
    fixture_input_value(&f, BLOCK_PIN(&f, follow, 2), &change, sizeof(change));
    fixture_input_value(&f, BLOCK_PIN(&f, follow, 3), &angle, sizeof(angle));
    fixture_input_value(&f, BLOCK_PIN(&f, follow, 4), &fuzzy, sizeof(fuzzy));
    fixture_input_int(&f, BLOCK_PIN(&f, follow, 5), 0);
    fixture_input_value(&f, BLOCK_PIN(&f, follow, 6), &blocked_time, sizeof(blocked_time));
    fixture_input_value(&f, BLOCK_PIN(&f, follow, 7), &blocked_distance, sizeof(blocked_distance));
    fixture_link(&f, BLOCK_OUT(&f, follow, 0), BLOCK_IN(&f, done, 0), 0);
    nmo_object_id_t collision = 0, avoidance = 0;
    uint32_t obstacle_type = 0;
    if (rewind) {
        ASSERT_TRUE(obstacle != 0);
        collision = fixture_block(&f, GUID_NOP, "Collision");
        avoidance = fixture_block(&f, GUID_NOP, "Avoidance");
        ASSERT_TRUE(collision && avoidance);
        fixture_link(&f, BLOCK_OUT(&f, follow, 2), BLOCK_IN(&f, collision, 0), 0);
        fixture_link(&f, BLOCK_OUT(&f, follow, 3), BLOCK_IN(&f, avoidance, 0), 0);
        const nmo_manager_entry_create_options_t options = {
            .enabled = true, .attribute_type_guid = CKPGUID_INT, .category = "Grid Path",
            .has_compatible_class_id = true, .compatible_class_id = NMO_CID_3DENTITY, .has_flags = true,
        };
        ASSERT_EQ(NMO_OK, nmo_object_edit_ensure_attribute_manager_entry(
            nmo_script_edit_document_edit(f.tx), "Path Finding Obstacle", &options, &obstacle_type));
    }
    fixture_commit(&f, NULL);
    if (rewind) {
        set_path_obstacle(f.engine, walker, (int32_t)obstacle_type);
        set_path_obstacle(f.engine, obstacle, (int32_t)obstacle_type);
    }

    sent_log_t log = {walker, {0}};
    nmo_engine_set_trace(f.engine, on_sent, &log);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
#ifdef NMO_HAS_CHECKPOINTS
    nmo_region_image_t *searching = rewind ? nmo_region_image_create(f.engine->runtime_region) : NULL;
    if (rewind) ASSERT_NOT_NULL(searching);
#endif
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f)); /* found: the follow starts */
#ifdef NMO_HAS_CHECKPOINTS
    nmo_region_image_t *following = rewind ? nmo_region_image_create(f.engine->runtime_region) : NULL;
    if (rewind) ASSERT_NOT_NULL(following);
#endif
    for (unsigned pass = 0; pass < (rewind ? 4u : 1u); pass++) {
#ifdef NMO_HAS_CHECKPOINTS
        if (rewind) {
            bool before_handoff = (pass % 2) == 0;
            ASSERT_EQ(NMO_OK, nmo_memory_region_restore(f.engine->runtime_region, before_handoff ? searching : following));
            if (before_handoff) ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
            memset(log.counts, 0, sizeof(log.counts));
        }
#endif
        ASSERT_EQ(0, output_int(&f, solver, 0));             /* the first path ID */
        ASSERT_TRUE(nmo_engine_behavior_is_active(f.engine, follow));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f)); /* steered */
        /* Character Direction 1 makes +X forward, the way to the goal: Joy_Up only */
        int32_t up = eng_message_type_add(f.engine, "Joy_Up"), left = eng_message_type_add(f.engine, "Joy_Left"),
                right = eng_message_type_add(f.engine, "Joy_Right");
        ASSERT_TRUE(up >= 0 && up < 8 && left >= 0 && left < 8 && right >= 0 && right < 8);
        ASSERT_EQ(1, log.counts[up]);
        ASSERT_EQ(0, log.counts[left] + log.counts[right]);
        if (rewind) {
            const float nearby[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0.25f, 1, 0.5f, 1};
            ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, obstacle, nearby, false));
            ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
            ASSERT_EQ(obstacle, (nmo_object_id_t)output_int(&f, follow, 0));
            ASSERT_EQ(obstacle, (nmo_object_id_t)output_int(&f, follow, 1));
            ASSERT_EQ(1u, runs(&f, collision));
            ASSERT_EQ(1u, runs(&f, avoidance));
        }
        int32_t index = eng_entity_index(f.engine, walker);
        eng_entity_set_position(f.engine, index, &(eng_vector_t){3.5f, 1.0f, 0.5f}, -1, false);
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f)); /* at the goal */
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(1u, runs(&f, done));
        ASSERT_FALSE(nmo_engine_behavior_is_active(f.engine, follow));
    }
#ifdef NMO_HAS_CHECKPOINTS
    nmo_region_image_destroy(following);
    nmo_region_image_destroy(searching);
#endif
    fixture_end(&f);
}

TEST(engine_grids, follower_steers_along_the_path_to_its_end)
{
    exercise_grid_follower(false);
}

#ifdef NMO_HAS_CHECKPOINTS
TEST(engine_grids, publishing_an_array_after_restore_reuses_the_same_route_and_id)
{
    engine_fixture_t f;
    nmo_object_id_t walker = begin_open_grid(&f, NULL);
    nmo_object_id_t solver = solver_of(&f, walker, 3.5f, 0.5f, f.script_in);
    f.region_capacity = 8u * 1024u * 1024u;
    fixture_commit(&f, NULL);
    fixture_attach_stub_checkpoint_provider(&f);
    int32_t form = NMO_ENGINE_GRID_PATH_ARRAY;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, local_param(&f, solver, 0), &form, sizeof(form)));
    int32_t optimize = 0; /* Keep the intermediate cells of this straight route. */
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, local_param(&f, solver, 1), &optimize, sizeof(optimize)));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_TRUE(nmo_engine_grid_path_build(f.engine, (int32_t[]){2}, 1));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20));
    nmo_engine_checkpoint_t *root = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_capture_sector_root(f.engine, 0, &root));
    uint32_t first = 0;
    for (int branch = 0; branch < 2; ++branch) {
        if (branch) ASSERT_EQ(NMO_OK, nmo_engine_checkpoint_restore(f.engine, root));
        ASSERT_EQ(0, output_int(&f, solver, 0));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20));
        uint32_t id = (uint32_t)output_int(&f, solver, 0);
        ASSERT_TRUE(id != 0);
        if (branch) ASSERT_EQ(first, id);
        first = id;
        float cost;
        read_value(&f, BLOCK_POUT(&f, solver, 1), &cost, sizeof(cost));
        ASSERT_FLOAT_EQ(3.0f, cost, 0);
        check_straight_path(&f, NMO_ENGINE_GRID_PATH_ARRAY, id, 4, 3.5f, 0.5f);
    }
    nmo_engine_checkpoint_destroy(root);
    fixture_end(&f);
}

TEST(engine_grids, checkpoints_resume_grid_search_and_follower_across_handoff)
{
    exercise_grid_follower(true);
}
#endif

#ifdef NMO_HAS_CHECKPOINTS
TEST(engine_grids, checkpoints_restore_layer_values_and_replaceable_save_handles)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    f.region_capacity = 2u * 1024u * 1024u;
    nmo_object_id_t id = grid_at(&f, "Grid", 2, 2, 1, 0, 0);
    ASSERT_TRUE(layer_of(&f, id, "Marks", (int32_t[]){1, 2, 3, 4}, 4) != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit(&f, NULL);
    nmo_engine_t *engine = f.engine;
    ASSERT_EQ(NMO_OK, nmo_engine_start(engine, NMO_ENGINE_START_NONE));
    eng_grid_t *grid = eng_grid(engine, id);
    ASSERT_NOT_NULL(grid);
    eng_layer_t *layer = eng_grid_layer(engine, grid, eng_grid_type_from_name(engine, "Marks"));
    ASSERT_NOT_NULL(layer);
    uint32_t handle = eng_save_state(engine, id, 0);
    ASSERT_TRUE(handle != 0);
    eng_layer_set_value(grid, layer, 1, 1, 8);
    nmo_region_image_t *root = nmo_region_image_create(engine->runtime_region);
    ASSERT_NOT_NULL(root);
    ASSERT_EQ(handle, eng_save_state(engine, id, handle));
    eng_layer_set_value(grid, layer, 1, 1, 16);
    int32_t added = eng_grid_register_type(engine, "Branch type");
    ASSERT_TRUE(added > 0);
    nmo_region_image_t *branch = nmo_region_image_create(engine->runtime_region);
    ASSERT_NOT_NULL(branch);
    for (unsigned pass = 0; pass < 4; pass++) {
        bool child = (pass % 2) != 0;
        ASSERT_EQ(NMO_OK, nmo_memory_region_restore(engine->runtime_region, child ? branch : root));
        ASSERT_EQ(child ? added : 0, eng_grid_type_from_name(engine, "Branch type"));
        ASSERT_EQ(child ? 16 : 8, eng_layer_value(grid, layer, 1, 1));
        ASSERT_TRUE(eng_read_state(engine, id, handle));
        ASSERT_EQ(child ? 8 : 4, eng_layer_value(grid, layer, 1, 1));
        ASSERT_EQ(added, eng_grid_register_type(engine, "Branch type"));
        ASSERT_EQ(handle, eng_save_state(engine, id, handle));
    }
    nmo_region_image_destroy(root);
    nmo_region_image_destroy(branch);
    fixture_end(&f);
}
#endif

TEST_MAIN_BEGIN()
#ifdef NMO_HAS_CHECKPOINTS
REGISTER_TEST(engine_grids, checkpoints_restore_layer_values_and_replaceable_save_handles);
REGISTER_TEST(engine_grids, publishing_an_array_after_restore_reuses_the_same_route_and_id);
REGISTER_TEST(engine_grids, checkpoints_resume_grid_search_and_follower_across_handoff);
#endif
REGISTER_TEST(engine_grids, squares_come_from_the_preferred_grid);
REGISTER_TEST(engine_grids, priority_and_positions_of_a_value);
REGISTER_TEST(engine_grids, layer_slider_keeps_the_entity_off_walls);
REGISTER_TEST(engine_grids, layer_slider_reads_the_layer_again_after_correcting_position);
REGISTER_TEST(engine_grids, switch_on_layer_and_entity_fill);
REGISTER_TEST(engine_grids, path_solver_goes_round_the_wall);
REGISTER_TEST(engine_grids, solver_starts_a_new_route_after_an_export_error);
REGISTER_TEST(engine_grids, solver_reports_failure_when_cost_cannot_reach_its_destination);
REGISTER_TEST(engine_grids, shared_cells_cannot_collapse_a_path_to_its_endpoint);
REGISTER_TEST(engine_grids, failed_path_take_preserves_every_forwarded_point);
REGISTER_TEST(engine_grids, failed_curve_reuse_preserves_control_points);
REGISTER_TEST(engine_grids, failed_array_reuse_preserves_rows);
REGISTER_TEST(engine_grids, shorter_routes_replace_the_whole_array);
REGISTER_TEST(engine_grids, solver_finds_the_same_route_under_a_parameter_trace);
REGISTER_TEST(engine_grids, route_points_forward_the_same_under_a_parameter_trace);
REGISTER_TEST(engine_grids, follower_steers_along_the_path_to_its_end);
REGISTER_TEST(engine_grids, a_failed_path_export_can_be_retried);
REGISTER_TEST(engine_grids, first_path_registration_recovers_from_allocation_failure);
REGISTER_TEST(engine_grids, path_context_growth_preserves_active_searches_on_allocation_failure);
REGISTER_TEST(engine_grids, indoor_graph_construction_retries_after_each_allocation_failure);
REGISTER_TEST(engine_grids, indoor_search_failure_is_local_and_retryable);
TEST_MAIN_END()
