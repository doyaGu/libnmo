/**
 * @file nmo_bb_virtools.h
 * @brief The Virtools building block pack: the blocks of the stock
 *        building block DLLs (Logics, Narratives, 3D Transformations,
 *        Interface, Visuals, ...) and the managers they bring along, such as
 *        the font manager.
 */

#ifndef NMO_BB_VIRTOOLS_H
#define NMO_BB_VIRTOOLS_H

#include "engine/nmo_engine.h"

#define NMO_BB_VIRTOOLS_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_BB_VIRTOOLS_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

/** Register the stock building blocks and add their managers to `engine`. */
NMO_API nmo_status_t nmo_bb_virtools_register(nmo_engine_t *engine);

/** After pack registration and before start, omit draw-only overlay work. */
NMO_API nmo_status_t nmo_bb_virtools_enable_headless_search(nmo_engine_t *engine);

#ifdef __cplusplus
}
#endif

#endif /* NMO_BB_VIRTOOLS_H */
