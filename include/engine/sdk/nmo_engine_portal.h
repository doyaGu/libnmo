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

/* Parameter positions of a block that configures and observes portal visibility. */
typedef struct nmo_engine_portal_ports {
    int cameras_input;
    int depth_input;
    int transparent_input;
    int current_output;
    int rendered_output;
    int transparent_output;
} nmo_engine_portal_ports_t;

NMO_API nmo_status_t nmo_engine_portal_manager_register(nmo_engine_t *engine);
/** Read the camera group and depth now, and bind the remaining ports for rendering. */
NMO_API nmo_status_t nmo_engine_portal_manager_bind(nmo_engine_block_t *block,
    const nmo_engine_portal_ports_t *ports);
/** Enable the portal traversal, optionally generating links. Disabling shows linked places. */
NMO_API void nmo_engine_portal_manager_set_enabled(nmo_engine_t *engine, bool enabled,
    bool generate_portals);

#ifdef __cplusplus
}
#endif

#endif
