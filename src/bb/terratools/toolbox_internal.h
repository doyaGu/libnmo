/** @file toolbox_internal.h Private TT time manager interface. */

#ifndef NMO_BB_TT_TOOLBOX_INTERNAL_H
#define NMO_BB_TT_TOOLBOX_INTERNAL_H

#include "../bb_sdk.h"

#define ENG_TT_TIME_MANAGER_GUID NMO_GUID_INIT(0x60632e28, 0x7d3b3c7d)

typedef struct eng_tt_clock {
    float elapsed;
    bool running;
} eng_tt_clock_t;

typedef struct eng_tt_time_interface {
    eng_manager_interface_t base;
    eng_tt_clock_t *(*clock)(void *state);
} eng_tt_time_interface_t;

#endif /* NMO_BB_TT_TOOLBOX_INTERNAL_H */
