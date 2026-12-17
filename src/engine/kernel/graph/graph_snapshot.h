#ifndef ENG_KERNEL_GRAPH_GRAPH_SNAPSHOT_H
#define ENG_KERNEL_GRAPH_GRAPH_SNAPSHOT_H

#include "graph_hot.h"

#ifdef NMO_COW_ENABLED
/* Only the seven pointer-free columns travel. A caller must keep the graph's
 * slot mapping fixed. This is not a checkpoint of the other CK managers. */
typedef struct eng_graph_snapshot eng_graph_snapshot_t;
eng_graph_snapshot_t *eng_graph_snapshot_capture(const eng_graph_hot_state_t *hot,
                                                 const eng_graph_snapshot_t *parent);
void eng_graph_snapshot_release(eng_graph_snapshot_t *image);
size_t eng_graph_snapshot_shared_pages(const eng_graph_snapshot_t *image);

/* Install into an empty, separately owned hot state. The receiving engine
 * supplies the allocator for directories and first writes. Do not install
 * shared pointers into a raw region. Release the fork with eng_hot_destroy. */
bool eng_graph_snapshot_fork(nmo_engine_t *owner, const eng_graph_snapshot_t *image,
                             eng_graph_hot_state_t *out);
#endif
#endif
