#ifndef NMO_ENGINE_PORTAL_PUBLIC_H
#define NMO_ENGINE_PORTAL_PUBLIC_H

#include "engine/sdk/nmo_engine_block.h"

#define NMO_ENGINE_PORTAL_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_EXCLUDED
#define NMO_ENGINE_PORTAL_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

/** Mark an entity as a portal before it is used to connect two places. */
NMO_API bool nmo_engine_portal_mark(nmo_engine_t *engine, nmo_object_id_t entity);
/** Link two places in both directions. Portal 0 permits unrestricted visibility. */
NMO_API bool nmo_engine_portal_link(nmo_engine_t *engine, nmo_object_id_t first,
    nmo_object_id_t second, nmo_object_id_t portal);
/** Set a portal's world pose to the best fit of the two places. */
NMO_API bool nmo_engine_portal_fit(nmo_engine_t *engine, nmo_object_id_t portal,
    nmo_object_id_t first, nmo_object_id_t second);

/* Output collections written during portal visibility rendering. */
typedef enum nmo_engine_portal_output {
    NMO_ENGINE_PORTAL_OUTPUT_CURRENT,
    NMO_ENGINE_PORTAL_OUTPUT_RENDERED,
    NMO_ENGINE_PORTAL_OUTPUT_TRANSPARENT,
} nmo_engine_portal_output_t;

/**
 * Block callbacks invoked during portal visibility rendering.
 * The table pointer must remain valid for the engine and checkpoint lifetime
 * (typically a static const table).
 */
typedef struct nmo_engine_portal_callbacks {
    nmo_object_id_t (*transparent_group)(nmo_engine_block_t *block);
    void (*write_places)(nmo_engine_block_t *block, nmo_engine_portal_output_t which,
                         const nmo_object_id_t *ids, size_t count, bool notify);
} nmo_engine_portal_callbacks_t;

NMO_API nmo_status_t nmo_engine_portal_manager_register(nmo_engine_t *engine);
/** Bind the camera group, traversal depth, and render-time callbacks for portal visibility. */
NMO_API nmo_status_t nmo_engine_portal_manager_bind(nmo_engine_block_t *block,
    nmo_object_id_t cameras, int32_t depth,
    const nmo_engine_portal_callbacks_t *callbacks);
/** Write an object ID collection to output parameter `pos`, optionally notifying destinations. */
NMO_API nmo_status_t nmo_engine_portal_write_output(nmo_engine_block_t *block, int pos,
    const nmo_object_id_t *ids, size_t count, bool notify);
/** Enable the portal traversal, optionally generating links. Disabling shows linked places. */
NMO_API void nmo_engine_portal_manager_set_enabled(nmo_engine_t *engine, bool enabled,
    bool generate_portals);

#ifdef __cplusplus
}
#endif

#endif
