#include "core/nmo_color.h"

#include <math.h>
#include <stddef.h>

static float nmo_color_clamp01(float value) {
    /* Treat NaN as 0.0 */
    if (!(value == value)) {
        return 0.0f;
    }
    if (value < 0.0f) {
        return 0.0f;
    }
    if (value > 1.0f) {
        return 1.0f;
    }
    return value;
}

static uint8_t nmo_color_to_u8(float value) {
    float clamped = nmo_color_clamp01(value);
    int rounded = (int)(clamped * 255.0f + 0.5f);
    if (rounded < 0) {
        return 0;
    }
    if (rounded > 255) {
        return 255;
    }
    return (uint8_t)rounded;
}

void nmo_color_from_argb32(uint32_t argb, nmo_color_t *out_color) {
    if (out_color == NULL) {
        return;
    }

    out_color->a = (float)((argb >> 24) & 0xFFu) / 255.0f;
    out_color->r = (float)((argb >> 16) & 0xFFu) / 255.0f;
    out_color->g = (float)((argb >> 8) & 0xFFu) / 255.0f;
    out_color->b = (float)(argb & 0xFFu) / 255.0f;
}

void nmo_color_from_argb32_vx(uint32_t argb, nmo_color_t *out_color)
{
    if (out_color == NULL) return;
    const float reciprocal = 0.0039215689f;
    *out_color = (nmo_color_t){
        (float)((argb >> 16) & 0xFFu) * reciprocal,
        (float)((argb >> 8) & 0xFFu) * reciprocal,
        (float)(argb & 0xFFu) * reciprocal,
        (float)(argb >> 24) * reciprocal,
    };
}

uint32_t nmo_color_to_argb32(const nmo_color_t *color) {
    if (color == NULL) {
        return 0;
    }

    uint8_t a = nmo_color_to_u8(color->a);
    uint8_t r = nmo_color_to_u8(color->r);
    uint8_t g = nmo_color_to_u8(color->g);
    uint8_t b = nmo_color_to_u8(color->b);

    return ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

uint32_t nmo_color_to_argb32_opaque(const nmo_color_t *color) {
    if (color == NULL) {
        return 0xFF000000u;
    }

    uint8_t r = nmo_color_to_u8(color->r);
    uint8_t g = nmo_color_to_u8(color->g);
    uint8_t b = nmo_color_to_u8(color->b);

    return 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static uint32_t truncated_byte(float channel) {
    float value = channel * 255.0f;
    if (!(value > -2147483648.0f && value < 2147483648.0f)) return 0u;
    if (value >= 255.0f) return 255u;
    return value > 0.0f ? (uint32_t)(int32_t)value : 0u;
}

uint32_t nmo_color_to_argb32_truncated(const nmo_color_t *color) {
    if (color == NULL) return 0;
    return (truncated_byte(color->a) << 24) | (truncated_byte(color->r) << 16) |
           (truncated_byte(color->g) << 8) | truncated_byte(color->b);
}

nmo_color_t nmo_color_quantize_truncated(nmo_color_t color) {
    const double reciprocal = 0.0039215689;
    return (nmo_color_t){
        (float)(truncated_byte(color.r) * reciprocal),
        (float)(truncated_byte(color.g) * reciprocal),
        (float)(truncated_byte(color.b) * reciprocal),
        (float)(truncated_byte(color.a) * reciprocal),
    };
}

uint32_t nmo_color_to_argb32_fixed(const nmo_color_t *color) {
    if (color == NULL) return 0;
    uint32_t r = (uint32_t)(int64_t)rint((double)color->r * 16711680.0);
    uint32_t g = (uint32_t)(int64_t)rint((double)color->g * 65280.0);
    uint32_t b = (uint32_t)(int64_t)rint((double)color->b * 255.0);
    uint32_t a = (uint32_t)(int64_t)rint((double)color->a * 255.0);
    return (g & 0xFF00u) | (r & 0xFF0000u) | (b & 0xFFu) | (a << 24);
}

uint32_t nmo_color_to_argb32_opaque_truncated(const nmo_color_t *color) {
    if (color == NULL) return 0xFF000000u;
    uint32_t r = (uint32_t)(nmo_color_clamp01(color->r) * 255.0f);
    uint32_t g = (uint32_t)(nmo_color_clamp01(color->g) * 255.0f);
    uint32_t b = (uint32_t)(nmo_color_clamp01(color->b) * 255.0f);
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}
