#ifndef NMO_CK2_BRIDGE_H
#define NMO_CK2_BRIDGE_H

#include "core/nmo_error.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nmo_ck2_bridge nmo_ck2_bridge_t;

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

/* Close the native context and shut down its plugin registry. */
NMO_API nmo_status_t nmo_ck2_bridge_close(nmo_ck2_bridge_t *bridge);

#ifdef __cplusplus
}
#endif
#endif
