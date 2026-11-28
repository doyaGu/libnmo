#include "../block_util.h"

static bool matrix_target(nmo_engine_block_t *block, nmo_engine_entity_handle_t *target)
{
    nmo_object_id_t id = nmo_engine_block_target(block);
    return nmo_engine_entity_handle(nmo_engine_block_engine(block), id, target);
}

static void set_matrix(nmo_engine_block_t *block, nmo_engine_entity_handle_t target,
                       float matrix[16], bool local_space)
{
    nmo_engine_block_get_input_value(block, 0, matrix, 16 * sizeof(float));
    bool keep_children = bb_keep_children(block, 1);
    nmo_object_id_t id = nmo_engine_entity_resolve(nmo_engine_block_engine(block), target);
    if (id != 0) {
        nmo_engine_block_set_entity_matrix(block, id, matrix, keep_children, local_space);
    }
}

static int bb_set_world_matrix(nmo_engine_block_t *block)
{
    bb_deactivate_input(block, 0);
    bb_activate_output(block, 0);
    nmo_engine_entity_handle_t target;
    if (!matrix_target(block, &target)) {
        return NMO_ENGINE_BR_OWNERERROR;
    }

    float matrix[16] = {[0] = 1.0f, [5] = 1.0f, [10] = 1.0f, [15] = 1.0f};
    set_matrix(block, target, matrix, false);
    return NMO_ENGINE_BR_OK;
}

static int bb_set_local_matrix(nmo_engine_block_t *block)
{
    nmo_engine_entity_handle_t target;
    if (!matrix_target(block, &target)) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    bb_deactivate_input(block, 0);
    bb_activate_output(block, 0);

    float matrix[16] = {0}; /* VxMatrix's default constructor clears all elements. */
    set_matrix(block, target, matrix, true);
    return NMO_ENGINE_BR_OK;
}

nmo_status_t bb_virtools_register_matrix(nmo_engine_t *engine)
{
    static const nmo_engine_block_desc_t blocks[] = {
        {NMO_GUID_INIT(0xaa4aa6f0, 0xddefdef4), "Set World Matrix", bb_set_world_matrix, NULL, NULL},
        {NMO_GUID_INIT(0x21f5f30d, 0x08d5a1db), "Set Local Matrix", bb_set_local_matrix, NULL, NULL},
    };
    return bb_register_blocks(engine, blocks, sizeof(blocks) / sizeof(blocks[0]));
}
