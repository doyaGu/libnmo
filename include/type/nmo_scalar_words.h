/** @file nmo_scalar_words.h Float-to-32-bit scalar truncation helper. */

#ifndef NMO_TYPE_SCALAR_WORDS_H
#define NMO_TYPE_SCALAR_WORDS_H

#include "nmo_types.h"

#include <stdint.h>

#define NMO_SCALAR_WORDS_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_EXCLUDED
#define NMO_SCALAR_WORDS_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

/* FLOAT-to-INT parameters retain the low 32 bits of a truncated value.
 * Guard the signed conversion for non-finite and out-of-range inputs. */
static inline uint32_t trunc_low_word(float value)
{
    return value >= -0x1p63 && value < 0x1p63 ? (uint32_t)(int64_t)value : 0;
}

#ifdef __cplusplus
}
#endif

#endif /* NMO_TYPE_SCALAR_WORDS_H */
