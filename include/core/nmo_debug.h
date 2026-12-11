#ifndef NMO_DEBUG_H
#define NMO_DEBUG_H

#include "nmo_types.h"

#define NMO_DEBUG_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_DEBUG_API_TIER NMO_API_TIER_ADVANCED_C

#include <assert.h>

#ifdef NMO_ENABLE_DEBUG_ASSERTS
#define NMO_DEBUG_ASSERT(condition) assert(condition)
#else
#define NMO_DEBUG_ASSERT(condition) ((void)0)
#endif

#endif /* NMO_DEBUG_H */
