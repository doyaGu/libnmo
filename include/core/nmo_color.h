/**
 * @file nmo_color.h
 * @brief RGBA color utilities (core layer)
 */

#ifndef NMO_COLOR_H
#define NMO_COLOR_H

#include "nmo_types.h"
#include <stdint.h>

#define NMO_COLOR_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_COLOR_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief RGBA color (float components)
 *
 * Components are expected in the range [0, 1].
 */
typedef struct nmo_color {
    float r;
    float g;
    float b;
    float a;
} nmo_color_t;

/** Convert packed ARGB (0xAARRGGBB) into a float color. */
NMO_API void nmo_color_from_argb32(uint32_t argb, nmo_color_t *out_color);

/** Expand ARGB using the legacy VxColor float reciprocal of 255. */
NMO_API void nmo_color_from_argb32_vx(uint32_t argb, nmo_color_t *out_color);

/** Clamp and round each channel to the nearest byte, then pack ARGB. */
NMO_API uint32_t nmo_color_to_argb32(const nmo_color_t *color);

/** Clamp and round the RGB channels, with alpha set to 0xFF. */
NMO_API uint32_t nmo_color_to_argb32_opaque(const nmo_color_t *color);

/** Truncate scaled channels as in Virtools' VxColor overload. Integer overflow gives zero. */
NMO_API uint32_t nmo_color_to_argb32_truncated(const nmo_color_t *color);
/** Quantize each channel to a truncated byte and expand it with Virtools' reciprocal of 255. */
NMO_API nmo_color_t nmo_color_quantize_truncated(nmo_color_t color);
/** Virtools' scalar overload. Round fixed-point channels before masking. */
NMO_API uint32_t nmo_color_to_argb32_fixed(const nmo_color_t *color);
/** Clamp and truncate the RGB channels, with alpha set to 0xFF. */
NMO_API uint32_t nmo_color_to_argb32_opaque_truncated(const nmo_color_t *color);

#ifdef __cplusplus
}
#endif

#endif /* NMO_COLOR_H */
