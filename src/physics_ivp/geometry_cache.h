#ifndef NMO_IVP_GEOMETRY_CACHE_H
#define NMO_IVP_GEOMETRY_CACHE_H
#include "physics_ivp_internal.h"
#ifdef NMO_IVP_QBVH
#include <ivp/geometry/ivp_qbvh.h>
void nmo_ivp_geometry_bind_qbvh(nmo_ivp_shape_t *shape);
#endif

#ifdef NMO_IVP_HANDLE_WORLD
ivp_shape_t *nmo_ivp_retain_polygon(nmo_ivp_shape_t *shape);
#endif

/* Intern the completed, relocatable IVP blob. The local surface manager and all
 * dynamic state remain world-owned. On failure the input stays with the caller. */
struct nmo_ivp_geometry_entry;
struct nmo_ivp_geometry_entry *nmo_ivp_geometry_retain(nmo_physics_ivp_geometry_cache_t *cache,
        ivp_compact_surface_t **surface, const nmo_allocator_t *allocator, size_t allocated);
#if defined(NMO_COW_ENABLED) && defined(NMO_IVP_HANDLE_WORLD)
bool nmo_ivp_geometry_pin(struct nmo_ivp_geometry_entry *entry);
nmo_ivp_shape_t *nmo_ivp_geometry_local(nmo_physics_ivp_t *p,
                                        struct nmo_ivp_geometry_entry *entry, const char *name);
#endif
void nmo_ivp_geometry_release(struct nmo_ivp_geometry_entry *entry);
nmo_physics_ivp_geometry_cache_t *nmo_ivp_geometry_cache(const nmo_physics_ivp_t *physics);
#endif
