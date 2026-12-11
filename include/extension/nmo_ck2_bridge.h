#ifndef NMO_CK2_BRIDGE_H
#define NMO_CK2_BRIDGE_H

#include "core/nmo_error.h"

#define NMO_CK2_BRIDGE_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_CK2_BRIDGE_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nmo_ck2_bridge nmo_ck2_bridge_t;
typedef struct nmo_engine nmo_engine_t;

typedef struct nmo_ck2_bridge_options {
    const char *const *plugin_paths;
    size_t plugin_count;
    const char *scene_path; /* Optional CK2 file containing a Level. NULL creates an empty Level. */
} nmo_ck2_bridge_options_t;

/* The optional nmo::ck2_bridge target owns one native CK2 runtime per process.
 * Open, step and close from the same thread. Plugins and the Level run inside
 * that native context. Callers must serialize their use of the native CK2 SDK
 * with the bridge's lifetime. All paths are UTF-8 and needed only during open. */
NMO_API nmo_status_t nmo_ck2_bridge_open(const nmo_ck2_bridge_options_t *options,
                                       nmo_ck2_bridge_t **out_bridge);

/* Process one frame using the native context's clock. A failed native frame
 * must be followed by close before opening another context. */
NMO_API nmo_status_t nmo_ck2_bridge_step(nmo_ck2_bridge_t *bridge);

/* Unload a plugin opened by this bridge. Behavior functions and callbacks
 * located in the module are cleared before the library is released. */
NMO_API nmo_status_t nmo_ck2_bridge_unload_plugin(nmo_ck2_bridge_t *bridge, const char *path);

typedef struct nmo_ck2_array_cell {
    nmo_object_id_t engine_array;
    const char *native_array;
    int32_t row;
    int32_t column;
} nmo_ck2_array_cell_t;

/* Transfer the listed Data Array cells into the native context, step it once,
 * then transfer the resulting cells into the engine. Both arrays must have
 * the same Integer or Float type for each listed cell. A native array name
 * must identify exactly one Data Array. Rows and columns are zero-based.
 *
 * All cells are checked before committing inputs or outputs. If a native
 * coordinate is missing or has changed type after the frame, the frame has
 * still run, and no values are transferred back. Calls are synchronous. The caller
 * must own the idle engine and must keep the bindings valid for the call.
 * If bindings share an endpoint, writes to it follow binding order. */
NMO_API nmo_status_t nmo_ck2_bridge_step_arrays(nmo_ck2_bridge_t *bridge,
                                               nmo_engine_t *engine,
                                               const nmo_ck2_array_cell_t *cells,
                                               size_t cell_count);

/* Close the native context and shut down its plugin registry. */
NMO_API nmo_status_t nmo_ck2_bridge_close(nmo_ck2_bridge_t *bridge);

#ifdef __cplusplus
}
#endif
#endif
