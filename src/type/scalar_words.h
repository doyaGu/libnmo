#ifndef NMO_SCALAR_WORDS_H
#define NMO_SCALAR_WORDS_H

#include <stdint.h>

/* FLOAT-to-INT parameters retain the low 32 bits of a truncated value.
 * Guard the signed conversion for non-finite and out-of-range inputs. */
static inline uint32_t trunc_low_word(float value)
{
    return value >= -0x1p63 && value < 0x1p63 ? (uint32_t)(int64_t)value : 0;
}

#endif
