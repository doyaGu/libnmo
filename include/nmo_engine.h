#ifndef NMO_ENGINE_UMBRELLA_H
#define NMO_ENGINE_UMBRELLA_H

/**
 * @file nmo_engine.h
 * @brief Umbrella header of the engine component (library nmo_engine).
 *
 * The behavior engine runs the behavior graphs of a document frame by frame.
 * It lives outside the core library. Link nmo_engine in addition to nmo
 * (CMake: nmo::engine, pkg-config: libnmo-engine).
 */

#define NMO_ENGINE_UMBRELLA_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_MIXED_TIER

#include "nmo.h"

#include "engine/nmo_engine.h"
#include "region/nmo_memory_region.h"

#endif /* NMO_ENGINE_UMBRELLA_H */
