/** @file nmo_engine_grid.h Operations on runtime grids and their layers. */

#ifndef NMO_ENGINE_GRID_PUBLIC_H
#define NMO_ENGINE_GRID_PUBLIC_H

#include "engine/nmo_engine.h"
#include "core/nmo_math.h"

#define NMO_ENGINE_GRID_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_EXCLUDED
#define NMO_ENGINE_GRID_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nmo_engine_grid_cell {
    nmo_object_id_t grid;
    int32_t column, row;
} nmo_engine_grid_cell_t;

NMO_API bool nmo_engine_grid_exists(nmo_engine_t *engine, nmo_object_id_t grid);
NMO_API bool nmo_engine_grid_set_priority(nmo_engine_t *engine, nmo_object_id_t grid, int32_t priority);
/** Find the highest-priority active grid over a point. Reference 0 means world space. */
NMO_API bool nmo_engine_grid_locate(nmo_engine_t *engine, const nmo_vector_t *position,
                                    nmo_object_id_t reference, nmo_engine_grid_cell_t *cell);
/** Read a cell. Return false when the layer is absent. */
NMO_API bool nmo_engine_grid_get_value(nmo_engine_t *engine, const nmo_engine_grid_cell_t *cell,
                                       int32_t layer, int32_t *value);
NMO_API void nmo_engine_grid_set_value(nmo_engine_t *engine, const nmo_engine_grid_cell_t *cell,
                                       int32_t layer, int32_t value);
/** Set every cell of the named layer on all active grids in the scene. */
NMO_API void nmo_engine_grid_fill_layer(nmo_engine_t *engine, int32_t layer, int32_t value);

/** Position of the next cell to test, in scene grid and row order. */
typedef struct nmo_engine_grid_search {
    int32_t column, row, grid_index;
    int32_t comparison; /* CK_COMPOPERATOR */
} nmo_engine_grid_search_t;

/** Find the next matching cell and advance the cursor on success. */
NMO_API bool nmo_engine_grid_find_value(nmo_engine_t *engine, int32_t layer, int32_t value,
                                        nmo_engine_grid_search_t *next, nmo_engine_grid_cell_t *cell);
/** Fill layers below the entity using its bounds, or its projected shape and outline. */
NMO_API void nmo_engine_grid_fill_entity(nmo_engine_t *engine, nmo_object_id_t entity, int32_t solid_layer,
                                         int32_t outline_layer, int32_t value, bool bounds_only);

/** Copy the grid IDs in scene order, including inactive grids. Free with nmo_free(nmo_engine_host_allocator(engine), ...). */
NMO_API size_t nmo_engine_grid_scene_ids(nmo_engine_t *engine, nmo_object_id_t **ids);

typedef struct nmo_engine_grid_slide_settings {
    nmo_object_id_t scale_reference;
    nmo_vector_t previous, initial;
    float influence;
    int32_t accuracy, contact_limit;
    int layer_count;
    bool accumulate_reaction;
} nmo_engine_grid_slide_settings_t;

typedef int32_t (*nmo_engine_grid_layer_reader_fn)(void *user, int layer_index);
typedef void (*nmo_engine_grid_contact_fn)(void *user, int32_t index, const nmo_vector_t *point);
/** Resolve a move against the selected scene grids and return whether it made contact.
 * Layer indices start at zero and are read each time they are used. Contact indices
 * start at one and are reported immediately after each correction. */
NMO_API bool nmo_engine_grid_slide(nmo_engine_t *engine, nmo_engine_entity_handle_t entity,
                                   const nmo_object_id_t *grids, size_t grid_count,
                                   const nmo_engine_grid_slide_settings_t *settings,
                                   nmo_engine_grid_layer_reader_fn read_layer,
                                   nmo_engine_grid_contact_fn report_contact, void *user,
                                   nmo_vector_t *reaction);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_GRID_PUBLIC_H */
