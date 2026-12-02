/**
 * @file share_animation.c
 * @brief Editor behavior for sharing animation keys.
 */

#include "../../block_util.h"
#include "characters.h"

#include "engine/sdk/nmo_engine_character.h"

static int share_edited(nmo_engine_block_t *b, uint32_t message)
{
    if (message != NMO_ENGINE_MSG_EDITED) return NMO_ENGINE_BR_OK;
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t source = nmo_engine_block_target(b);
    if (live_entity(b, source) == 0 || !nmo_engine_object_is_derived_from(engine, source, NMO_CID_CHARACTER))
        return NMO_ENGINE_BR_OK;
    nmo_object_id_t group = nmo_engine_block_get_input_object(b, 0);
    uint32_t shared = 0;
    const nmo_status_t status = nmo_engine_character_share_animation_keys(engine, source, group, &shared);
    if (status == NMO_ERR_NOT_FOUND) return NMO_ENGINE_BR_OK;
    if (status != NMO_OK) return NMO_ENGINE_BR_GENERICERROR;
    nmo_engine_block_set_output_value(b, 0, &shared, sizeof(shared));
    return NMO_ENGINE_BR_OK;
}

nmo_status_t bb_virtools_register_share_animation(nmo_engine_t *engine)
{
    const nmo_engine_block_desc_t block = {NMO_GUID_INIT(0x1c0d5e24, 0xde47b706),
                                           "Share Character Animation Keys", NULL, share_edited, NULL};
    return bb_register_blocks(engine, &block, 1);
}
