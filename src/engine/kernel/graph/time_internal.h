/** @file time_internal.h Private TT time manager interface. */

#ifndef ENG_KERNEL_GRAPH_TIME_INTERNAL_H
#define ENG_KERNEL_GRAPH_TIME_INTERNAL_H

#include "../../engine_internal.h"
#include "engine/sdk/nmo_engine_time.h"

#define ENG_TT_TIME_MANAGER_GUID NMO_GUID_INIT(0x60632e28, 0x7d3b3c7d)

struct nmo_engine_timer {
    float elapsed;
    bool running;
};
typedef nmo_engine_timer_t eng_tt_clock_t;

typedef struct eng_tt_time_interface {
    eng_manager_interface_t base;
    eng_tt_clock_t *(*clock)(void *state);
} eng_tt_time_interface_t;

nmo_status_t eng_register_toolbox_timer(nmo_engine_t *engine);

#endif /* ENG_KERNEL_GRAPH_TIME_INTERNAL_H */
