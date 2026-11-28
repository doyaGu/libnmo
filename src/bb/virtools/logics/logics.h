/** @file logics.h Registration of the Logics.dll building blocks by category. */

#ifndef NMO_BB_VIRTOOLS_LOGICS_H
#define NMO_BB_VIRTOOLS_LOGICS_H

#include "engine/nmo_engine.h"

nmo_status_t bb_virtools_register_logics_streaming(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_logics_test(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_logics_calculator(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_logics_interpolator(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_logics_loops(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_logics_message(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_logics_array(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_logics_groups(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_logics_strings(nmo_engine_t *engine);
nmo_status_t bb_virtools_register_logics_attribute(nmo_engine_t *engine);

#endif /* NMO_BB_VIRTOOLS_LOGICS_H */
