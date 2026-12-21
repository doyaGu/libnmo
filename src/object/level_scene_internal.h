#ifndef NMO_LEVEL_SCENE_INTERNAL_H
#define NMO_LEVEL_SCENE_INTERNAL_H

#include "core/nmo_arena.h"
#include "object/builtin/nmo_level_schemas.h"
#include "object/builtin/nmo_scene_schemas.h"

/* Decode a level's editable embedded scene into an initialized `out_scene`.
 * Returns NMO_ERR_NOT_FOUND when the level has no scene whose runtime IDs it
 * knows. */
nmo_status_t nmo_level_scene_read_editable(
    const nmo_level_state_t *state,
    nmo_arena_t *arena,
    nmo_scene_state_t *out_scene);

#endif /* NMO_LEVEL_SCENE_INTERNAL_H */
