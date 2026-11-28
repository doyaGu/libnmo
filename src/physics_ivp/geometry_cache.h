#ifndef NMO_IVP_GEOMETRY_CACHE_H
#define NMO_IVP_GEOMETRY_CACHE_H
#include "physics_ivp_internal.h"

/* Intern the completed, relocatable IVP blob. The local surface manager and all
 * dynamic state remain world-owned. On failure the input stays with the caller. */
struct nmo_ivp_geometry_entry;
struct nmo_ivp_geometry_entry *nmo_ivp_geometry_retain(nmo_physics_ivp_geometry_cache_t *cache,
        ivp_compact_surface_t **surface, const nmo_allocator_t *allocator, size_t allocated);
void nmo_ivp_geometry_release(struct nmo_ivp_geometry_entry *entry);
nmo_physics_ivp_geometry_cache_t *nmo_ivp_geometry_cache(const nmo_physics_ivp_t *physics);
#endif
