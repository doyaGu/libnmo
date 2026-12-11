/**
 * @file nmo_material_schemas.h
 * @brief CKMaterial schema definitions
 * @author libnmo
 * @date 2025
 *
 * Schema for CKMaterial (ClassID 30) - Color and texture settings for objects.
 * Defines material properties including colors (ambient, diffuse, specular, emissive),
 * texture references, blend modes, filter settings, and rendering options.
 *
 * Reference: reference/include/CKMaterial.h
 */

#ifndef NMO_CKMATERIAL_SCHEMAS_H
#define NMO_CKMATERIAL_SCHEMAS_H

#include "nmo_types.h"
#include "core/nmo_color.h"
#include "core/nmo_arena.h"
#include "format/nmo_chunk.h"
#include "object/builtin/nmo_beobject_schemas.h"
#include "object/nmo_object_enum_defs.h"
#include "object/nmo_object_struct_defs.h"
#include "object/nmo_object_type_common.h"
#include "object/nmo_ref.h"

#define NMO_MATERIAL_SCHEMAS_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_MATERIAL_SCHEMAS_API_TIER NMO_API_TIER_PUBLIC_PROTOCOL

#ifdef __cplusplus
extern "C" {
#endif

/* Forward declarations */
typedef struct nmo_type_descriptor nmo_type_descriptor_t;

/* ========================================================================
 * Material State Structure
 * ======================================================================== */

/**
 * @brief Texture blend modes
 *
 * Canonical type is VXTEXTURE_BLENDMODE (registered in object enum registry).
 */
typedef VXTEXTURE_BLENDMODE nmo_texture_blend_mode_t;
#define NMO_TEXBLEND_DECAL VXTEXTUREBLEND_DECAL
#define NMO_TEXBLEND_MODULATE VXTEXTUREBLEND_MODULATE
#define NMO_TEXBLEND_DECALALPHA VXTEXTUREBLEND_DECALALPHA
#define NMO_TEXBLEND_MODULATEALPHA VXTEXTUREBLEND_MODULATEALPHA
#define NMO_TEXBLEND_DECALMASK VXTEXTUREBLEND_DECALMASK
#define NMO_TEXBLEND_MODULATEMASK VXTEXTUREBLEND_MODULATEMASK
#define NMO_TEXBLEND_COPY VXTEXTUREBLEND_COPY
#define NMO_TEXBLEND_ADD VXTEXTUREBLEND_ADD
#define NMO_TEXBLEND_DOTPRODUCT3 VXTEXTUREBLEND_DOTPRODUCT3
#define NMO_TEXBLEND_MAX VXTEXTUREBLEND_MAX

/**
 * @brief Texture filter modes
 *
 * Canonical type is VXTEXTURE_FILTERMODE (registered in object enum registry).
 */
typedef VXTEXTURE_FILTERMODE nmo_texture_filter_mode_t;
#define NMO_TEXFILTER_NEAREST VXTEXTUREFILTER_NEAREST
#define NMO_TEXFILTER_LINEAR VXTEXTUREFILTER_LINEAR
#define NMO_TEXFILTER_MIPNEAREST VXTEXTUREFILTER_MIPNEAREST
#define NMO_TEXFILTER_MIPLINEAR VXTEXTUREFILTER_MIPLINEAR
#define NMO_TEXFILTER_LINEARMIPNEAREST VXTEXTUREFILTER_LINEARMIPNEAREST
#define NMO_TEXFILTER_LINEARMIPLINEAR VXTEXTUREFILTER_LINEARMIPLINEAR
#define NMO_TEXFILTER_ANISOTROPIC VXTEXTUREFILTER_ANISOTROPIC

/**
 * @brief Texture address modes
 *
 * Canonical type is VXTEXTURE_ADDRESSMODE (registered in object enum registry).
 */
typedef VXTEXTURE_ADDRESSMODE nmo_texture_address_mode_t;
#define NMO_TEXADDR_WRAP VXTEXTURE_ADDRESSWRAP
#define NMO_TEXADDR_MIRROR VXTEXTURE_ADDRESSMIRROR
#define NMO_TEXADDR_CLAMP VXTEXTURE_ADDRESSCLAMP
#define NMO_TEXADDR_BORDER VXTEXTURE_ADDRESSBORDER

/**
 * @brief Shade modes
 *
 * Canonical type is VXSHADE_MODE (registered in object enum registry).
 */
typedef VXSHADE_MODE nmo_shade_mode_t;
#define NMO_SHADE_FLAT VXSHADE_FLAT
#define NMO_SHADE_GOURAUD VXSHADE_GOURAUD
#define NMO_SHADE_PHONG VXSHADE_PHONG

/**
 * @brief Fill modes
 *
 * Canonical type is VXFILL_MODE (registered in object enum registry).
 */
typedef VXFILL_MODE nmo_fill_mode_t;
#define NMO_FILL_POINT VXFILL_POINT
#define NMO_FILL_WIREFRAME VXFILL_WIREFRAME
#define NMO_FILL_SOLID VXFILL_SOLID

/**
 * @brief Alpha test comparison functions
 *
 * Canonical type is VXCMPFUNC (registered in object enum registry).
 */
typedef VXCMPFUNC nmo_alpha_func_t;
#define NMO_ALPHA_NEVER VXCMP_NEVER
#define NMO_ALPHA_LESS VXCMP_LESS
#define NMO_ALPHA_EQUAL VXCMP_EQUAL
#define NMO_ALPHA_LESSEQUAL VXCMP_LESSEQUAL
#define NMO_ALPHA_GREATER VXCMP_GREATER
#define NMO_ALPHA_NOTEQUAL VXCMP_NOTEQUAL
#define NMO_ALPHA_GREATEREQUAL VXCMP_GREATEREQUAL
#define NMO_ALPHA_ALWAYS VXCMP_ALWAYS

/**
 * @brief Source/destination blend factors
 *
 * Canonical type is VXBLEND_MODE (registered in object enum registry).
 */
typedef VXBLEND_MODE nmo_blend_factor_t;
#define NMO_BLEND_ZERO VXBLEND_ZERO
#define NMO_BLEND_ONE VXBLEND_ONE
#define NMO_BLEND_SRCCOLOR VXBLEND_SRCCOLOR
#define NMO_BLEND_INVSRCCOLOR VXBLEND_INVSRCCOLOR
#define NMO_BLEND_SRCALPHA VXBLEND_SRCALPHA
#define NMO_BLEND_INVSRCALPHA VXBLEND_INVSRCALPHA
#define NMO_BLEND_DESTALPHA VXBLEND_DESTALPHA
#define NMO_BLEND_INVDESTALPHA VXBLEND_INVDESTALPHA
#define NMO_BLEND_DESTCOLOR VXBLEND_DESTCOLOR
#define NMO_BLEND_INVDESTCOLOR VXBLEND_INVDESTCOLOR
#define NMO_BLEND_SRCALPHASAT VXBLEND_SRCALPHASAT

/**
 * @brief CKMaterial state
 *
 * Complete material state for rendering.
 * Size: ~200 bytes
 */
typedef struct nmo_material_state {
    nmo_beobject_state_t base;

    /* CKMaterial's colors (VxColor); a file of data version 5 or later stores
       each as ARGB bytes, read as byte / 255 and written back truncated
       (RGBAFTOCOLOR), which gives every byte back */
    nmo_color_t diffuse;
    nmo_color_t ambient;
    nmo_color_t specular;
    nmo_color_t emissive;

    /* Specular power */
    float power;

    /* Texture references */
    nmo_ref_t textures[4];

    /* Render settings, unpacked from the MATDATA section's two packed words */
    uint32_t border_color;   /**< Texture border color, ARGB */
    int32_t texture_blend;   /**< VXTEXTURE_BLENDMODE */
    int32_t min_filter;      /**< VXTEXTURE_FILTERMODE */
    int32_t mag_filter;      /**< VXTEXTURE_FILTERMODE */
    int32_t source_blend;    /**< VXBLEND_MODE */
    int32_t dest_blend;      /**< VXBLEND_MODE */
    int32_t shade_mode;      /**< VXSHADE_MODE */
    int32_t fill_mode;       /**< VXFILL_MODE */
    int32_t address_mode;    /**< VXTEXTURE_ADDRESSMODE */
    uint8_t two_sided;       /**< flag 0x01 */
    uint8_t z_write;         /**< flag 0x02 */
    uint8_t alpha_blend;     /**< flag 0x08 */
    uint8_t alpha_test;      /**< flag 0x10 */
    uint8_t other_flags;     /**< The flag byte's other bits (0x04, 0x20 and up), kept as they are */
    int32_t z_func;          /**< VXCMPFUNC */
    int32_t alpha_func;      /**< VXCMPFUNC */
    uint8_t alpha_ref;

    /* Effect data */
    uint32_t effect;
    nmo_ref_t effect_parameter;
    uint8_t has_material_data;
    uint8_t material_data_is_legacy;
    uint8_t has_effect;
    uint8_t has_effect_param;
    uint8_t has_additional_textures;
} nmo_material_state_t;

/** A material color as a file of data version 5 or later stores it: ARGB bytes,
    each channel truncated (RCKMaterial::Save's RGBAFTOCOLOR). */
NMO_API uint32_t nmo_material_color_argb(const nmo_color_t *color);

/** The MATDATA section's first packed word: texture blend, min and mag filter,
    source and destination blend, shade, fill and address mode, four bits each. */
NMO_API uint32_t nmo_material_packed_modes(const nmo_material_state_t *state);

/** Its second: the flag byte, the Z function, the alpha function and the alpha
    reference. */
NMO_API uint32_t nmo_material_packed_flags(const nmo_material_state_t *state);

/** The fields the first packed word stands for, set from one. */
NMO_API void nmo_material_set_packed_modes(nmo_material_state_t *state, uint32_t modes);

/** The fields the second packed word stands for, set from one. */
NMO_API void nmo_material_set_packed_flags(nmo_material_state_t *state, uint32_t flags);

static inline nmo_object_id_t nmo_material_texture_id(
    const nmo_material_state_t *state,
    size_t slot)
{
    return state != NULL && slot < 4
        ? nmo_ref_runtime_id(&state->textures[slot])
        : NMO_OBJECT_ID_NONE;
}

static inline void nmo_material_set_texture_id(
    nmo_material_state_t *state,
    size_t slot,
    nmo_object_id_t id)
{
    if (state != NULL && slot < 4) {
        state->textures[slot] = nmo_ref_from_id(id);
    }
}

/* ========================================================================
 * Public API
 * ======================================================================== */

NMO_API nmo_status_t nmo_material_deserialize(
    void *instance,
    nmo_chunk_t *chunk,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_API nmo_status_t nmo_material_serialize(
    const void *instance,
    nmo_chunk_t *out_chunk,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_DECLARE_OBJECT_SCHEMA(nmo_material_vtable, nmo_register_material_type)

NMO_API nmo_status_t nmo_material_prepare_dependencies(
    void *instance,
    const nmo_type_descriptor_t *type,
    void *context);

NMO_API nmo_status_t nmo_material_remap_dependencies(
    void *instance,
    const nmo_type_descriptor_t *type,
    void *context);

#ifdef __cplusplus
}
#endif

#endif /* NMO_CKMATERIAL_SCHEMAS_H */
