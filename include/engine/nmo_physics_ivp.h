/**
 * @file nmo_physics_ivp.h
 * @brief A physics provider on libivp, the C17 port of Ipion's IVP that
 *        physics_RT simulates with.
 *
 * Built only when libnmo is configured with NMO_IVP_SOURCE_DIR (a libivp
 * source tree); the library then defines NMO_HAS_PHYSICS_IVP. Attaching it
 * gives the physics pack's blocks an IVP environment as CKIpionManager
 * keeps one: objects, constraints, springs, forces and pushes, stepped by
 * the engine each frame, the moving entities' matrices written back.
 */
#ifndef NMO_PHYSICS_IVP_H
#define NMO_PHYSICS_IVP_H

#include "engine/nmo_engine.h"

#define NMO_PHYSICS_IVP_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_PHYSICS_IVP_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nmo_physics_ivp nmo_physics_ivp_t;

#ifdef NMO_HAS_CHECKPOINTS
typedef struct nmo_physics_ivp_geometry_cache nmo_physics_ivp_geometry_cache_t;
/**
 * @brief Create an empty thread-safe cache of immutable, compiled IVP surfaces.
 * @return Owned cache or NULL on allocation failure.
 */
nmo_physics_ivp_geometry_cache_t *nmo_physics_ivp_geometry_cache_create(void);
/**
 * @brief Destroy a cache after releasing every attached world and its checkpoints.
 * @param cache Owned cache, or NULL.
 */
void nmo_physics_ivp_geometry_cache_destroy(nmo_physics_ivp_geometry_cache_t *cache);
/**
 * @brief Report live allocations for the shared index and its distinct geometry.
 * @param cache Cache to inspect.
 * @return Allocated bytes, or zero for NULL.
 */
size_t nmo_physics_ivp_geometry_cache_bytes(nmo_physics_ivp_geometry_cache_t *cache);
/**
 * @brief Attach a checkpoint provider that interns geometry in the supplied cache.
 * @param engine Worker-owned region engine.
 * @param cache Borrowed cache that must outlive the provider and its checkpoints.
 * @param out_physics Receives the owned provider on success.
 * @return NMO_OK on success or an attachment error.
 */
nmo_status_t nmo_physics_ivp_attach_shared(nmo_engine_t *engine,
        nmo_physics_ivp_geometry_cache_t *cache, nmo_physics_ivp_t **out_physics);
#endif

/** Last-PSI state, including static and sleeping bodies. Orientation is x,y,z,w.
 * Entity IDs remain comparable across runs. Provider enumeration order can change. */
typedef struct nmo_physics_ivp_body_state {
    nmo_object_id_t entity;
    bool present;
    bool fixed;
    uint32_t movement;
    double position[3], orientation[4], velocity[3], angular_velocity[3];
} nmo_physics_ivp_body_state_t;

/**
 * @brief Count the provider's body records, including static and sleeping bodies.
 * @param physics Attached provider to inspect between frames on its owning thread, or NULL.
 * @return Number of records, or zero for NULL.
 */
size_t nmo_physics_ivp_body_count(const nmo_physics_ivp_t *physics);
/** Reset the IVP clock between steps, keeping queued event offsets and body state. */
bool nmo_physics_ivp_reset_clock(nmo_physics_ivp_t *physics, double next_psi_seconds, float delta_ms);

/**
 * @brief Copy one body's last-PSI observation.
 * @param physics Attached provider to inspect between frames on its owning thread.
 * @param index Current enumeration index from zero to nmo_physics_ivp_body_count() minus one.
 * @param out Receives the entity ID and state. A record without an IVP object has present false.
 * @return True on success, or false for an invalid index or NULL argument.
 */
bool nmo_physics_ivp_body_state_at(const nmo_physics_ivp_t *physics, size_t index,
                                   nmo_physics_ivp_body_state_t *out);

/** Copy a contiguous range in the same order as body_state_at. The entire
 * range is checked before the first write. Returns false on invalid input. */
bool nmo_physics_ivp_body_states(const nmo_physics_ivp_t *physics, size_t first, size_t count,
                                 nmo_physics_ivp_body_state_t *out);

/** Address-independent IVP environment timing and controller diagnostics. */
typedef struct nmo_physics_ivp_diagnostic {
    uint64_t time_bits;              /* IEEE-754 binary64 bits of ivp_environment_get_time(env) */
    uint64_t next_psi_time_bits;     /* IEEE-754 binary64 bits of next PSI timestamp */
    int32_t movement_check_countdown;/* IVP movement check countdown (driven by IVP RNG) */
    uint32_t joint_count;            /* live constraints, springs and forces */
    uint32_t liquid_count;           /* live buoyancy liquid surfaces */
    bool has_env;
} nmo_physics_ivp_diagnostic_t;

/** Populate timing and structural diagnostics for an attached IVP provider. */
bool nmo_physics_ivp_diagnostic(const nmo_physics_ivp_t *physics,
                                nmo_physics_ivp_diagnostic_t *out);

#if defined(NMO_COW_ENABLED) && defined(NMO_HAS_CHECKPOINTS)
struct nmo_engine_transfer_codec;
/** Optional handle-world transfer codec. NULL for legacy providers. */
const struct nmo_engine_transfer_codec *nmo_physics_ivp_transfer_codec(void);
#endif

/** Make the provider and set it on `engine` (nmo_engine_set_physics_provider). */
nmo_status_t nmo_physics_ivp_attach(nmo_engine_t *engine, nmo_physics_ivp_t **out_physics);
/** Take the provider off its engine and free it when the engine is between callbacks. */
void nmo_physics_ivp_detach(nmo_physics_ivp_t *physics);
/** Detach with a status. NMO_ERR_INVALID_STATE leaves the provider and handle intact. */
nmo_status_t nmo_physics_ivp_try_detach(nmo_physics_ivp_t *physics);

#ifdef __cplusplus
}
#endif

#endif /* NMO_PHYSICS_IVP_H */
