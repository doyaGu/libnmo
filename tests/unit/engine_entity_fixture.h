#ifndef NMO_TEST_ENGINE_ENTITY_FIXTURE_H
#define NMO_TEST_ENGINE_ENTITY_FIXTURE_H

#include "engine_fixture.h"
#include "object/builtin/nmo_3dentity_schemas.h"

/* An entity saved at `x, y, z` with unit axes, under `parent` (0 for none) */
static inline nmo_object_id_t place_entity(engine_fixture_t *f, nmo_object_id_t id, float x, float y,
                                           float z, nmo_object_id_t parent)
{
    nmo_3dentity_state_t *state = (nmo_3dentity_state_t *)fixture_state(f, id);
    if (state == NULL) {
        return 0;
    }
    memset(state->world_matrix, 0, sizeof(state->world_matrix));
    state->world_matrix[0] = state->world_matrix[5] = state->world_matrix[10] = 1.0f;
    state->world_matrix[15] = 1.0f;
    state->world_matrix[12] = x;
    state->world_matrix[13] = y;
    state->world_matrix[14] = z;
    if (parent != 0) {
        state->parent = nmo_ref_from_id(parent);
    }
    return id;
}

#endif
