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
#include "engine/engine_internal.h"

#include <string.h>

#ifdef NMO_HAS_CHECKPOINTS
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

TEST(engine_grids, checkpoints_restore_layer_values_and_replaceable_save_handles)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    f.region_capacity = 2u * 1024u * 1024u;
    nmo_object_id_t id = grid_at(&f, "Grid", 2, 2, 1, 0, 0);
    ASSERT_TRUE(layer_of(&f, id, "Marks", (int32_t[]){1, 2, 3, 4}, 4) != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit_nop(&f, NULL);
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
#endif
TEST_MAIN_END()
