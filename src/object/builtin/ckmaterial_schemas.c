/**
 * @file ckmaterial_schemas.c
 * @brief CKMaterial schema implementation
 * @author libnmo
 * @date 2025
 *
 * Implementation of CKMaterial (ClassID 30) deserialization, serialization,
 * and runtime dependency hooks.
 *
 * Reference: reference/include/CKMaterial.h
 */

#include "object/builtin/nmo_material_schemas.h"
#include "object/nmo_deserialize_context.h"
#include "object/nmo_object_types.h"
#include "object/nmo_object_type_common.h"
#include "object/nmo_serialize_context.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_struct_guids.h"
#include "format/nmo_chunk.h"
#include "format/nmo_chunk_api.h"
#include "object/nmo_object_repository.h"
#include "core/nmo_color.h"
#include "core/nmo_utils.h"
#include "core/nmo_error.h"
#include "core/nmo_arena.h"
#include "type/nmo_reflection.h"
#include "nmo_types.h"
#include <string.h>
#include <stddef.h>
#include <stdalign.h>

/* The MATDATA section's first packed word: the texture blend, filters, blends,
   shade and fill modes and the address mode, four bits each */
void nmo_material_set_packed_modes(nmo_material_state_t *state, uint32_t modes)
{
    state->texture_blend = (int32_t)(modes & 0xFu);
    state->min_filter = (int32_t)((modes >> 4) & 0xFu);
    state->mag_filter = (int32_t)((modes >> 8) & 0xFu);
    state->source_blend = (int32_t)((modes >> 12) & 0xFu);
    state->dest_blend = (int32_t)((modes >> 16) & 0xFu);
    state->shade_mode = (int32_t)((modes >> 20) & 0xFu);
    state->fill_mode = (int32_t)((modes >> 24) & 0xFu);
    state->address_mode = (int32_t)((modes >> 28) & 0xFu);
}

uint32_t nmo_material_packed_modes(const nmo_material_state_t *state)
{
    return ((uint32_t)state->texture_blend & 0xFu) |
           (((uint32_t)state->min_filter & 0xFu) << 4) |
           (((uint32_t)state->mag_filter & 0xFu) << 8) |
           (((uint32_t)state->source_blend & 0xFu) << 12) |
           (((uint32_t)state->dest_blend & 0xFu) << 16) |
           (((uint32_t)state->shade_mode & 0xFu) << 20) |
           (((uint32_t)state->fill_mode & 0xFu) << 24) |
           (((uint32_t)state->address_mode & 0xFu) << 28);
}

/* The second: a flag byte, the Z function, the alpha function and the alpha
   reference (bits 12-15 and 20-23 are never kept) */
void nmo_material_set_packed_flags(nmo_material_state_t *state, uint32_t flags)
{
    const uint32_t low = flags & 0xFFu;
    state->two_sided = (low & 0x01u) != 0;
    state->z_write = (low & 0x02u) != 0;
    state->alpha_blend = (low & 0x08u) != 0;
    state->alpha_test = (low & 0x10u) != 0;
    state->other_flags = (uint8_t)(low & ~0x1Bu);
    state->z_func = (int32_t)((flags >> 8) & 0xFu);
    state->alpha_func = (int32_t)((flags >> 16) & 0xFu);
    state->alpha_ref = (uint8_t)(flags >> 24);
}

uint32_t nmo_material_packed_flags(const nmo_material_state_t *state)
{
    const uint32_t low = (state->two_sided ? 0x01u : 0u) | (state->z_write ? 0x02u : 0u) |
                         (state->alpha_blend ? 0x08u : 0u) | (state->alpha_test ? 0x10u : 0u) |
                         ((uint32_t)state->other_flags & ~0x1Bu & 0xFFu);
    return low | (((uint32_t)state->z_func & 0xFu) << 8) |
           (((uint32_t)state->alpha_func & 0xFu) << 16) |
           ((uint32_t)state->alpha_ref << 24);
}

/* A color byte as CKMaterial reads it, and back as RCKMaterial::Save writes it
   (RGBAFTOCOLOR truncates rather than rounding to the nearest byte; every byte
   comes back, unlike nmo_color_to_argb32's round to nearest) */
static void nmo_material_color_from_argb(uint32_t argb, nmo_color_t *out)
{
    *out = (nmo_color_t){(float)((argb >> 16) & 0xFFu) / 255.0f, (float)((argb >> 8) & 0xFFu) / 255.0f,
                         (float)(argb & 0xFFu) / 255.0f, (float)(argb >> 24) / 255.0f};
}

static uint32_t nmo_material_color_byte(float value)
{
    if (!(value > 0.0f)) return 0u;
    if (value >= 1.0f) return 255u;
    return (uint32_t)(value * 255.0f);
}

uint32_t nmo_material_color_argb(const nmo_color_t *color)
{
    return (nmo_material_color_byte(color->a) << 24) |
           (nmo_material_color_byte(color->r) << 16) |
           (nmo_material_color_byte(color->g) << 8) |
           nmo_material_color_byte(color->b);
}

static void nmo_material_set_defaults(void *instance)
{
    nmo_material_state_t *state = instance;
    if (state == NULL) return;

    /* RCKMaterial constructor: diffuse 0.7, ambient 0.3 and the stored
       specular color 0.5 */
    state->diffuse = (nmo_color_t){0.7f, 0.7f, 0.7f, 1.0f};
    state->ambient = (nmo_color_t){0.3f, 0.3f, 0.3f, 1.0f};
    state->specular = (nmo_color_t){0.5f, 0.5f, 0.5f, 1.0f};
    state->emissive = (nmo_color_t){0.0f, 0.0f, 0.0f, 1.0f};
    state->power = 0.0f;
    for (size_t i = 0; i < 4; ++i) {
        state->textures[i] = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
    }
    state->texture_blend = VXTEXTUREBLEND_MODULATEALPHA;
    state->min_filter = state->mag_filter = VXTEXTUREFILTER_LINEAR;
    state->source_blend = VXBLEND_ONE;
    state->dest_blend = VXBLEND_ZERO;
    state->shade_mode = VXSHADE_GOURAUD;
    state->fill_mode = VXFILL_SOLID;
    state->address_mode = VXTEXTURE_ADDRESSWRAP;
    state->two_sided = 0;
    state->z_write = 1;
    state->alpha_blend = state->alpha_test = 0;
    state->other_flags = 0x04u;
    state->z_func = VXCMP_LESSEQUAL;
    state->alpha_func = VXCMP_ALWAYS;
    state->alpha_ref = 0;
    state->effect_parameter = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
    state->has_material_data = 1;
}

static void nmo_material_dispose_base_arrays(nmo_material_state_t *state)
{
    if (state == NULL) return;
    nmo_array_dispose(&state->base.scripts);
    nmo_array_dispose(&state->base.attributes);
    nmo_array_dispose(&state->base.legacy_attributes);
}

static const nmo_object_state_member_t nmo_material_members[] = {
    NMO_STATE_VALUE(nmo_material_state_t, diffuse),
    NMO_STATE_VALUE(nmo_material_state_t, ambient),
    NMO_STATE_VALUE(nmo_material_state_t, specular),
    NMO_STATE_VALUE(nmo_material_state_t, emissive),
    NMO_STATE_VALUE(nmo_material_state_t, power),
    NMO_STATE_VALUE(nmo_material_state_t, textures),
    NMO_STATE_VALUE(nmo_material_state_t, border_color),
    NMO_STATE_VALUE(nmo_material_state_t, texture_blend),
    NMO_STATE_VALUE(nmo_material_state_t, min_filter),
    NMO_STATE_VALUE(nmo_material_state_t, mag_filter),
    NMO_STATE_VALUE(nmo_material_state_t, source_blend),
    NMO_STATE_VALUE(nmo_material_state_t, dest_blend),
    NMO_STATE_VALUE(nmo_material_state_t, shade_mode),
    NMO_STATE_VALUE(nmo_material_state_t, fill_mode),
    NMO_STATE_VALUE(nmo_material_state_t, address_mode),
    NMO_STATE_VALUE(nmo_material_state_t, two_sided),
    NMO_STATE_VALUE(nmo_material_state_t, z_write),
    NMO_STATE_VALUE(nmo_material_state_t, alpha_blend),
    NMO_STATE_VALUE(nmo_material_state_t, alpha_test),
    NMO_STATE_VALUE(nmo_material_state_t, other_flags),
    NMO_STATE_VALUE(nmo_material_state_t, z_func),
    NMO_STATE_VALUE(nmo_material_state_t, alpha_func),
    NMO_STATE_VALUE(nmo_material_state_t, alpha_ref),
    NMO_STATE_VALUE(nmo_material_state_t, effect),
    NMO_STATE_VALUE(nmo_material_state_t, effect_parameter),
    NMO_STATE_VALUE(nmo_material_state_t, has_material_data),
    NMO_STATE_VALUE(nmo_material_state_t, material_data_is_legacy),
    NMO_STATE_VALUE(nmo_material_state_t, has_effect),
    NMO_STATE_VALUE(nmo_material_state_t, has_effect_param),
    NMO_STATE_VALUE(nmo_material_state_t, has_additional_textures)
};

static const nmo_object_state_layout_t nmo_material_layout = {
    .size = sizeof(nmo_material_state_t),
    .base_vtable = &nmo_beobject_vtable,
    .base_size = sizeof(nmo_beobject_state_t),
    .members = nmo_material_members,
    .member_count =
        sizeof(nmo_material_members) / sizeof(nmo_material_members[0]),
    .set_defaults = nmo_material_set_defaults,
};

NMO_DEFINE_OBJECT_LAYOUT_OPS(material, nmo_material_layout)

static nmo_status_t nmo_material_validate(
    const void *instance,
    const nmo_type_descriptor_t *type,
    void *context);

/* =============================================================================
 * REFLECTION FIELDS
 * ============================================================================= */

static const nmo_type_field_t nmo_material_fields[] = {
    /* Base class */
    NMO_FIELD_NAMED("base", offsetof(nmo_material_state_t, base),
                    sizeof(nmo_beobject_state_t), CKPGUID_BEOBJECT,
                    NMO_FIELD_REQUIRED, 0),
    /* Colors (VxColor) */
    NMO_FIELD(nmo_material_state_t, diffuse, CKPGUID_COLORF),
    NMO_FIELD(nmo_material_state_t, ambient, CKPGUID_COLORF),
    NMO_FIELD(nmo_material_state_t, specular, CKPGUID_COLORF),
    NMO_FIELD(nmo_material_state_t, emissive, CKPGUID_COLORF),
    /* Specular power */
    NMO_FIELD(nmo_material_state_t, power, CKPGUID_FLOAT),
    /* Fixed texture slots are reflected separately so generic reference
     * traversal treats each nmo_ref_t atomically. */
    NMO_FIELD_NAMED("texture_0", offsetof(nmo_material_state_t, textures[0]),
                    sizeof(nmo_ref_t), CKPGUID_ID,
                    NMO_FIELD_REFERENCE | NMO_FIELD_REF_RECORD, 0),
    NMO_FIELD_NAMED("texture_1", offsetof(nmo_material_state_t, textures[1]),
                    sizeof(nmo_ref_t), CKPGUID_ID,
                    NMO_FIELD_REFERENCE | NMO_FIELD_REF_RECORD, 0),
    NMO_FIELD_NAMED("texture_2", offsetof(nmo_material_state_t, textures[2]),
                    sizeof(nmo_ref_t), CKPGUID_ID,
                    NMO_FIELD_REFERENCE | NMO_FIELD_REF_RECORD, 0),
    NMO_FIELD_NAMED("texture_3", offsetof(nmo_material_state_t, textures[3]),
                    sizeof(nmo_ref_t), CKPGUID_ID,
                    NMO_FIELD_REFERENCE | NMO_FIELD_REF_RECORD, 0),
    /* Render settings */
    NMO_FIELD(nmo_material_state_t, border_color, CKPGUID_COLOR),
    NMO_FIELD(nmo_material_state_t, texture_blend, CKPGUID_INT),
    NMO_FIELD(nmo_material_state_t, min_filter, CKPGUID_INT),
    NMO_FIELD(nmo_material_state_t, mag_filter, CKPGUID_INT),
    NMO_FIELD(nmo_material_state_t, source_blend, CKPGUID_INT),
    NMO_FIELD(nmo_material_state_t, dest_blend, CKPGUID_INT),
    NMO_FIELD(nmo_material_state_t, shade_mode, CKPGUID_INT),
    NMO_FIELD(nmo_material_state_t, fill_mode, CKPGUID_INT),
    NMO_FIELD(nmo_material_state_t, address_mode, CKPGUID_INT),
    NMO_FIELD(nmo_material_state_t, two_sided, CKPGUID_UINT8),
    NMO_FIELD(nmo_material_state_t, z_write, CKPGUID_UINT8),
    NMO_FIELD(nmo_material_state_t, alpha_blend, CKPGUID_UINT8),
    NMO_FIELD(nmo_material_state_t, alpha_test, CKPGUID_UINT8),
    NMO_FIELD(nmo_material_state_t, other_flags, CKPGUID_UINT8),
    NMO_FIELD(nmo_material_state_t, z_func, CKPGUID_INT),
    NMO_FIELD(nmo_material_state_t, alpha_func, CKPGUID_INT),
    NMO_FIELD(nmo_material_state_t, alpha_ref, CKPGUID_UINT8),
    /* Effect */
    NMO_FIELD(nmo_material_state_t, effect, CKPGUID_UINT32),
    NMO_FIELD_REF_VALUE(nmo_material_state_t, effect_parameter),
    NMO_FIELD(nmo_material_state_t, has_material_data, CKPGUID_UINT8),
    NMO_FIELD(nmo_material_state_t, material_data_is_legacy, CKPGUID_UINT8),
    NMO_FIELD(nmo_material_state_t, has_effect, CKPGUID_UINT8),
    NMO_FIELD(nmo_material_state_t, has_effect_param, CKPGUID_UINT8),
    NMO_FIELD(nmo_material_state_t, has_additional_textures, CKPGUID_UINT8)
};

static uint32_t nmo_material_normalize_packed_flags(uint32_t packed_flags)
{
    return (packed_flags & 0xFFu) |
           (((packed_flags >> 8) & 0xFu) << 8) |
           (((packed_flags >> 16) & 0xFu) << 16) |
           (packed_flags & 0xFF000000u);
}

/* Legacy colors are size-prefixed raw float records. Short prefixes retain
 * constructor bytes; oversized records would overwrite the native object. */
static nmo_status_t nmo_material_read_legacy_color(
    nmo_chunk_t *chunk, nmo_color_t *out_color, size_t trailing_dwords)
{
    uint32_t size = 0;
    NMO_RETURN_IF_ERROR(nmo_chunk_read_dword(chunk, &size));
    if (size > 4u * sizeof(float)) {
        return NMO_ERR_INVALID_FORMAT;
    }
    const size_t remaining = nmo_chunk_identifier_remaining_dwords(chunk);
    const size_t payload_dwords = (size + 3u) / 4u;
    if (trailing_dwords > remaining || payload_dwords > remaining - trailing_dwords) {
        return NMO_ERR_TRUNCATED_CHUNK;
    }
    float values[4] = {out_color->r, out_color->g, out_color->b, out_color->a};
    uint8_t bytes[4u * sizeof(float)];
    for (size_t i = 0; i < 4u; ++i) {
        uint32_t bits = 0u;
        memcpy(&bits, &values[i], sizeof(bits));
        nmo_write_u32_le(bytes + i * sizeof(bits), bits);
    }
    NMO_RETURN_IF_ERROR(nmo_chunk_read_and_fill_buffer_nosize_checked(chunk, bytes, size));
    for (size_t i = 0; i < 4u; ++i) {
        uint32_t bits = nmo_read_u32_le(bytes + i * sizeof(bits));
        memcpy(&values[i], &bits, sizeof(bits));
    }
    *out_color = (nmo_color_t){values[0], values[1], values[2], values[3]};
    return NMO_OK;
}

static nmo_status_t nmo_material_write_legacy_color(
    nmo_chunk_t *chunk, const nmo_color_t *color)
{
    NMO_RETURN_IF_ERROR(nmo_chunk_write_dword(chunk, 4u * sizeof(float)));
    NMO_RETURN_IF_ERROR(nmo_chunk_write_float(chunk, color->r));
    NMO_RETURN_IF_ERROR(nmo_chunk_write_float(chunk, color->g));
    NMO_RETURN_IF_ERROR(nmo_chunk_write_float(chunk, color->b));
    NMO_RETURN_IF_ERROR(nmo_chunk_write_float(chunk, color->a));
    return NMO_OK;
}

static nmo_status_t nmo_material_deserialize_internal(
    void *instance,
    nmo_chunk_t *chunk,
    const nmo_type_descriptor_t *type,
    void *context)
{
    (void)type;
    nmo_material_state_t *out_state = (nmo_material_state_t *)instance;

    if (!chunk || !out_state) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments to nmo_material_deserialize");
    }

    {
        nmo_status_t result = nmo_beobject_deserialize(&out_state->base, chunk, NULL, context);
            if (result != NMO_OK) return result;
    }

    nmo_material_state_t decoded = *out_state;
    for (size_t i = 0; i < 4; ++i) {
        decoded.textures[i] = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
    }
    decoded.effect_parameter = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
    decoded.has_material_data = 0;
    decoded.material_data_is_legacy = 0;
    decoded.has_effect = 0;
    decoded.has_effect_param = 0;
    decoded.has_additional_textures = 0;

    size_t payload_dwords = 0;
    nmo_status_t seek_result = nmo_chunk_seek_identifier_with_size(
        chunk, CK_STATESAVE_MATDATA, &payload_dwords);
    if (seek_result == NMO_OK) {
        decoded.has_material_data = 1;
        uint32_t data_version = nmo_chunk_get_data_version(chunk);
        decoded.material_data_is_legacy = data_version < 5u;
        const size_t expected_dwords = data_version < 5u ? 17u : 9u;
        if (payload_dwords < expected_dwords) {
            return NMO_ERR_TRUNCATED_CHUNK;
        }

        if (data_version < 5) {
            nmo_color_t color = {0.7f, 0.7f, 0.7f, 1.0f};

            NMO_RETURN_IF_ERROR(nmo_material_read_legacy_color(chunk, &color, 16u));
            const float diffuse_a = color.a;
            decoded.diffuse = color;

            color = (nmo_color_t){0.3f, 0.3f, 0.3f, 1.0f};
            NMO_RETURN_IF_ERROR(nmo_material_read_legacy_color(chunk, &color, 15u));
            decoded.ambient = color;

            color = (nmo_color_t){0.5f, 0.5f, 0.5f, 1.0f};
            NMO_RETURN_IF_ERROR(nmo_material_read_legacy_color(chunk, &color, 14u));
            decoded.specular = color;

            color = (nmo_color_t){0.0f, 0.0f, 0.0f, 1.0f};
            NMO_RETURN_IF_ERROR(nmo_material_read_legacy_color(chunk, &color, 13u));
            decoded.emissive = color;

            NMO_RETURN_IF_ERROR(nmo_chunk_read_float(
                chunk, &decoded.power));

            NMO_RETURN_IF_ERROR(nmo_ref_read(chunk, &decoded.textures[0]));

            uint32_t low_flags = 0;
            uint32_t tex_blend = 0;
            uint32_t tex_min = 0;
            uint32_t tex_mag = 0;
            uint32_t src_blend = 0;
            uint32_t dst_blend = 0;
            uint32_t shade_mode = 0;
            uint32_t fill_mode = 0;
            uint32_t tex_address = 0;
            uint32_t zfunc = 0;

            NMO_RETURN_IF_ERROR(nmo_chunk_read_dword(chunk, &low_flags));
            NMO_RETURN_IF_ERROR(nmo_chunk_read_dword(chunk, &tex_blend));
            NMO_RETURN_IF_ERROR(nmo_chunk_read_dword(chunk, &tex_min));
            NMO_RETURN_IF_ERROR(nmo_chunk_read_dword(chunk, &tex_mag));
            NMO_RETURN_IF_ERROR(nmo_chunk_read_dword(chunk, &src_blend));
            NMO_RETURN_IF_ERROR(nmo_chunk_read_dword(chunk, &dst_blend));
            NMO_RETURN_IF_ERROR(nmo_chunk_read_dword(chunk, &shade_mode));
            NMO_RETURN_IF_ERROR(nmo_chunk_read_dword(chunk, &fill_mode));
            NMO_RETURN_IF_ERROR(nmo_chunk_read_dword(chunk, &tex_address));
            NMO_RETURN_IF_ERROR(nmo_chunk_read_dword(
                chunk, &decoded.border_color));
            NMO_RETURN_IF_ERROR(nmo_chunk_read_dword(chunk, &zfunc));

            if (zfunc == 0) {
                zfunc = (uint32_t)VXCMP_LESSEQUAL;
            }

            if (data_version < 4) {
                uint32_t low_byte = low_flags & 0xFFu;
                if (low_byte == 1u) {
                    low_flags = (low_flags & ~0xFFu) | 7u;
                } else if (low_byte == 0u) {
                    low_flags = (low_flags & ~0xFFu) | 6u;
                }

                if (diffuse_a < 1.0f &&
                    src_blend == (uint32_t)VXBLEND_ONE &&
                    dst_blend == (uint32_t)VXBLEND_ZERO) {
                    src_blend = (uint32_t)VXBLEND_SRCALPHA;
                    dst_blend = (uint32_t)VXBLEND_INVSRCALPHA;
                }

                if (dst_blend != (uint32_t)VXBLEND_ZERO) {
                    low_flags |= 8u;
                    low_flags &= ~2u;
                }
            }

            if (shade_mode > (uint32_t)VXSHADE_GOURAUD) {
                shade_mode = (uint32_t)VXSHADE_GOURAUD;
            }

            nmo_material_set_packed_modes(&decoded,
                (tex_blend & 0xF) |
                ((tex_min & 0xF) << 4) |
                ((tex_mag & 0xF) << 8) |
                ((src_blend & 0xF) << 12) |
                ((dst_blend & 0xF) << 16) |
                ((shade_mode & 0xF) << 20) |
                ((fill_mode & 0xF) << 24) |
                ((tex_address & 0xF) << 28));

            nmo_material_set_packed_flags(&decoded,
                (low_flags & 0xFF) |
                ((zfunc & 0xF) << 8) |
                (((uint32_t)VXCMP_ALWAYS & 0xF) << 16) |
                ((uint32_t)0 << 24));
        } else {
            uint32_t colors[4] = {0, 0, 0, 0}, modes = 0, flags = 0;
            for (size_t i = 0; i < 4; ++i) {
                NMO_RETURN_IF_ERROR(nmo_chunk_read_dword(chunk, &colors[i]));
            }
            nmo_material_color_from_argb(colors[0], &decoded.diffuse);
            nmo_material_color_from_argb(colors[1], &decoded.ambient);
            nmo_material_color_from_argb(colors[2], &decoded.specular);
            nmo_material_color_from_argb(colors[3], &decoded.emissive);
            NMO_RETURN_IF_ERROR(nmo_chunk_read_float(
                chunk, &decoded.power));
            NMO_RETURN_IF_ERROR(nmo_ref_read(chunk, &decoded.textures[0]));
            NMO_RETURN_IF_ERROR(nmo_chunk_read_dword(
                chunk, &decoded.border_color));
            NMO_RETURN_IF_ERROR(nmo_chunk_read_dword(chunk, &modes));
            NMO_RETURN_IF_ERROR(nmo_chunk_read_dword(chunk, &flags));
            nmo_material_set_packed_modes(&decoded, modes);
            nmo_material_set_packed_flags(&decoded, nmo_material_normalize_packed_flags(flags));
            if (decoded.alpha_func == 0) {
                decoded.alpha_func = VXCMP_ALWAYS;
            }
            if (decoded.shade_mode > VXSHADE_GOURAUD) {
                decoded.shade_mode = VXSHADE_GOURAUD;
            }
        }
    } else if (seek_result != NMO_ERR_NOT_FOUND) return seek_result;

    seek_result = nmo_chunk_seek_identifier_with_size(
        chunk, CK_STATESAVE_MATDATA2, &payload_dwords);
    if (seek_result == NMO_OK) {
        if (payload_dwords < 3u) return NMO_ERR_TRUNCATED_CHUNK;
        NMO_RETURN_IF_ERROR(nmo_ref_read(chunk, &decoded.textures[1]));
        NMO_RETURN_IF_ERROR(nmo_ref_read(chunk, &decoded.textures[2]));
        NMO_RETURN_IF_ERROR(nmo_ref_read(chunk, &decoded.textures[3]));
        decoded.has_additional_textures = 1;
    } else if (seek_result != NMO_ERR_NOT_FOUND) return seek_result;

    seek_result = nmo_chunk_seek_identifier_with_size(
        chunk, CK_STATESAVE_MATDATA3, &payload_dwords);
    if (seek_result == NMO_OK) {
        if (payload_dwords < 1u) return NMO_ERR_TRUNCATED_CHUNK;
        NMO_RETURN_IF_ERROR(nmo_chunk_read_dword(chunk, &decoded.effect));
        decoded.has_effect = 1;
        decoded.has_effect_param = 0;
    } else if (seek_result != NMO_ERR_NOT_FOUND) return seek_result;

    seek_result = nmo_chunk_seek_identifier_with_size(
        chunk, CK_STATESAVE_MATDATA5, &payload_dwords);
    if (seek_result == NMO_OK) {
        if (payload_dwords < 2u) return NMO_ERR_TRUNCATED_CHUNK;
        /* Load applies MATDATA3 and then MATDATA5; the last one wins. */
        NMO_RETURN_IF_ERROR(nmo_ref_read(
            chunk, &decoded.effect_parameter));
        NMO_RETURN_IF_ERROR(nmo_chunk_read_dword(chunk, &decoded.effect));
        decoded.has_effect = 1;
        decoded.has_effect_param = 1;
    } else if (seek_result != NMO_ERR_NOT_FOUND) return seek_result;

    const nmo_object_repository_t *repository =
        (const nmo_object_repository_t *)
            nmo_deserialize_context_get_repository(context);
    const nmo_type_registry_t *types =
        nmo_deserialize_context_get_type_registry(context);
    for (size_t i = 0; i < 4; ++i) {
        nmo_ref_check_class(
            &decoded.textures[i], repository, types, NMO_CID_TEXTURE);
    }
    nmo_ref_check_class(
        &decoded.effect_parameter, repository, types, NMO_CID_PARAMETER);
    *out_state = decoded;

    NMO_RETURN_OK();
}

nmo_status_t nmo_material_deserialize(
    void *instance,
    nmo_chunk_t *chunk,
    const nmo_type_descriptor_t *type,
    void *context)
{
    nmo_material_state_t *out_state = (nmo_material_state_t *)instance;
    if (out_state == NULL || chunk == NULL) return NMO_ERR_INVALID_ARGUMENT;

    nmo_material_state_t decoded;
    nmo_status_t result = nmo_material_create(&decoded, type, context);
    if (result != NMO_OK) return result;
    if (out_state->base.scripts.allocator.alloc != NULL) {
        decoded.base.scripts.allocator = out_state->base.scripts.allocator;
    }
    if (out_state->base.attributes.allocator.alloc != NULL) {
        decoded.base.attributes.allocator = out_state->base.attributes.allocator;
    }
    if (out_state->base.legacy_attributes.allocator.alloc != NULL) {
        decoded.base.legacy_attributes.allocator =
            out_state->base.legacy_attributes.allocator;
    }

    result = nmo_material_deserialize_internal(
        &decoded, chunk, type, context);
    if (result != NMO_OK) {
        nmo_material_dispose_base_arrays(&decoded);
        return result;
    }

    nmo_material_dispose_base_arrays(out_state);
    *out_state = decoded;
    return NMO_OK;
}

NMO_DEFINE_OBJECT_PREPARE_DEFAULT(nmo_material)

nmo_status_t nmo_material_remap_dependencies(
    void *instance,
    const nmo_type_descriptor_t *type,
    void *context)
{
    (void)type;

    if (!instance) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Invalid arguments to nmo_material_remap_dependencies");
    }

    nmo_material_state_t *state = instance;
    NMO_RETURN_IF_ERROR(nmo_beobject_remap_dependencies(
        &state->base, NULL, context));
    return nmo_object_default_validate(state, NULL, NULL);
}

static nmo_status_t nmo_material_pre_delete(
    void *instance,
    const nmo_type_descriptor_t *type,
    void *context)
{
    (void)type;
    (void)context;
    if (!instance) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "Invalid arguments to nmo_material_pre_delete");
    }
    nmo_material_state_t *state = (nmo_material_state_t *)instance;
    for (size_t i = 0; i < 4; ++i) {
        state->textures[i] = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
    }
    state->effect_parameter = nmo_ref_from_raw(NMO_OBJECT_ID_NONE);
    NMO_RETURN_OK();
}

/* ============================================================================
 * Vtable + registration
 * ============================================================================ */

static nmo_status_t nmo_material_validate(
    const void *instance,
    const nmo_type_descriptor_t *type,
    void *context)
{
    (void)type;
    if (instance == NULL) return NMO_ERR_INVALID_ARGUMENT;
    const nmo_material_state_t *state = instance;
    NMO_RETURN_IF_ERROR(nmo_beobject_vtable.validate(
        &state->base, NULL, context));
    if ((uint32_t)state->shade_mode > (uint32_t)VXSHADE_GOURAUD ||
        (state->has_effect_param && !state->has_effect)) {
        NMO_RETURN_ERROR(
            NMO_ERR_VALIDATION_FAILED, NMO_SEVERITY_ERROR,
            "Material state cannot be serialized losslessly");
    }
    NMO_RETURN_OK();
}

nmo_type_vtable_t nmo_material_vtable = {
    .prepare_dependencies = nmo_material_prepare_dependencies,
    .remap_dependencies = nmo_material_remap_dependencies,
    .pre_delete = nmo_material_pre_delete,
    .post_delete = nmo_object_post_delete_noop,
    NMO_OBJECT_VTABLE(
        nmo_material_create,
        nmo_material_destroy,
        nmo_material_serialize,
        nmo_material_deserialize,
        nmo_material_copy,
        nmo_material_validate,
        nmo_material_equals,
        nmo_material_hash)
};

NMO_DEFINE_OBJECT_REGISTRATION_RUNTIME_FIELDS(
    nmo_register_material_type,
    CKPGUID_MATERIAL,
    "CKMaterial",
    NMO_CID_MATERIAL,
    CKPGUID_BEOBJECT,
    nmo_material_state_t,
    &nmo_material_vtable,
    nmo_material_fields)

static nmo_status_t nmo_material_serialize_internal(
    const void *instance,
    nmo_chunk_t *chunk,
    const nmo_type_descriptor_t *type,
    void *context)
{
    (void)type;
    const nmo_material_state_t *state = (const nmo_material_state_t *)instance;
    const nmo_serialize_context_t *ser_ctx = nmo_serialize_context_try(context);
    const bool is_file = nmo_object_serialize_is_file(chunk, context);
    const uint32_t save_flags = ser_ctx ? ser_ctx->save_flags : 0;

    if (!state || !chunk) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, "Invalid arguments to nmo_material_serialize");
    }

    const bool write_material = is_file ||
        (save_flags & CK_STATESAVE_MATERIALONLY) != 0;
    const uint32_t data_version = nmo_chunk_get_data_version(chunk);
    const bool write_legacy = is_file && data_version < 5u &&
        (data_version != 0u || state->material_data_is_legacy);
    if (data_version == 0u && !write_legacy) {
        chunk->data_version = NMO_CHUNK_DATA_VERSION_CURRENT;
    }
    if (write_material) {
        NMO_RETURN_IF_ERROR(nmo_material_validate(state, type, context));
        if (write_legacy &&
            (((uint32_t)state->alpha_func & 0xFu) != (uint32_t)VXCMP_ALWAYS ||
             state->alpha_ref != 0u)) {
            NMO_RETURN_ERROR(
                NMO_ERR_VALIDATION_FAILED, NMO_SEVERITY_ERROR,
                "Legacy material layout cannot store alpha settings");
        }
    }

    {
        nmo_status_t result = nmo_beobject_serialize(&state->base, chunk, NULL, context);
            if (result != NMO_OK) return result;
    }

    if (!write_material) NMO_RETURN_OK();

    nmo_material_state_t defaults = {0};
    nmo_material_set_defaults(&defaults);
    const bool has_default_data =
        nmo_material_color_argb(&state->diffuse) == nmo_material_color_argb(&defaults.diffuse) &&
        nmo_material_color_argb(&state->ambient) == nmo_material_color_argb(&defaults.ambient) &&
        nmo_material_color_argb(&state->specular) == nmo_material_color_argb(&defaults.specular) &&
        nmo_material_color_argb(&state->emissive) == nmo_material_color_argb(&defaults.emissive) &&
        state->power == defaults.power &&
        nmo_ref_serialized_id(&state->textures[0]) == NMO_OBJECT_ID_NONE &&
        state->border_color == defaults.border_color &&
        nmo_material_packed_modes(state) == nmo_material_packed_modes(&defaults) &&
        nmo_material_packed_flags(state) == nmo_material_packed_flags(&defaults);
    const bool write_data = !is_file || state->has_material_data ||
        !has_default_data;

    nmo_status_t result;
    if (write_data) {
        NMO_RETURN_IF_ERROR(nmo_chunk_write_identifier(
            chunk, CK_STATESAVE_MATDATA));
        if (write_legacy) {
            const nmo_color_t *colors[] = {&state->diffuse, &state->ambient, &state->specular, &state->emissive};
            for (size_t i = 0; i < 4; ++i) {
                NMO_RETURN_IF_ERROR(nmo_material_write_legacy_color(chunk, colors[i]));
            }
            NMO_RETURN_IF_ERROR(nmo_chunk_write_float(
                chunk, state->power));
            NMO_RETURN_IF_ERROR(nmo_ref_write(chunk, &state->textures[0]));
            const uint32_t packed_modes = nmo_material_packed_modes(state);
            const uint32_t packed_flags = nmo_material_packed_flags(state);
            NMO_RETURN_IF_ERROR(nmo_chunk_write_dword(
                chunk, packed_flags & 0xFFu));
            NMO_RETURN_IF_ERROR(nmo_chunk_write_dword(
                chunk, packed_modes & 0xFu));
            NMO_RETURN_IF_ERROR(nmo_chunk_write_dword(
                chunk, (packed_modes >> 4) & 0xFu));
            NMO_RETURN_IF_ERROR(nmo_chunk_write_dword(
                chunk, (packed_modes >> 8) & 0xFu));
            NMO_RETURN_IF_ERROR(nmo_chunk_write_dword(
                chunk, (packed_modes >> 12) & 0xFu));
            NMO_RETURN_IF_ERROR(nmo_chunk_write_dword(
                chunk, (packed_modes >> 16) & 0xFu));
            NMO_RETURN_IF_ERROR(nmo_chunk_write_dword(
                chunk, (packed_modes >> 20) & 0xFu));
            NMO_RETURN_IF_ERROR(nmo_chunk_write_dword(
                chunk, (packed_modes >> 24) & 0xFu));
            NMO_RETURN_IF_ERROR(nmo_chunk_write_dword(
                chunk, (packed_modes >> 28) & 0xFu));
            NMO_RETURN_IF_ERROR(nmo_chunk_write_dword(
                chunk, state->border_color));
            NMO_RETURN_IF_ERROR(nmo_chunk_write_dword(
                chunk, (packed_flags >> 8) & 0xFu));
        } else {
            const nmo_color_t *colors[] = {&state->diffuse, &state->ambient, &state->specular, &state->emissive};
            for (size_t i = 0; i < 4; ++i) {
                NMO_RETURN_IF_ERROR(nmo_chunk_write_dword(chunk, nmo_material_color_argb(colors[i])));
            }
            NMO_RETURN_IF_ERROR(nmo_chunk_write_float(
                chunk, state->power));
            NMO_RETURN_IF_ERROR(nmo_ref_write(chunk, &state->textures[0]));
            NMO_RETURN_IF_ERROR(nmo_chunk_write_dword(
                chunk, state->border_color));
            NMO_RETURN_IF_ERROR(nmo_chunk_write_dword(
                chunk, nmo_material_packed_modes(state)));
            NMO_RETURN_IF_ERROR(nmo_chunk_write_dword(
                chunk, nmo_material_packed_flags(state)));
        }
    }

    const bool has_effect_parameter =
        nmo_ref_serialized_id(&state->effect_parameter) !=
        NMO_OBJECT_ID_NONE;
    const bool write_effect_param = state->has_effect_param ||
        has_effect_parameter;
    const bool write_effect = state->has_effect || write_effect_param ||
        state->effect != 0u;
    if (write_effect) {
        if (write_effect_param) {
            result = nmo_chunk_write_identifier(chunk, CK_STATESAVE_MATDATA5);
            if (result != NMO_OK) return result;
            NMO_RETURN_IF_ERROR(nmo_ref_write(
                chunk, &state->effect_parameter));
        } else {
            result = nmo_chunk_write_identifier(chunk, CK_STATESAVE_MATDATA3);
            if (result != NMO_OK) return result;
        }
        NMO_RETURN_IF_ERROR(nmo_chunk_write_dword(chunk, state->effect));
    }

    if (state->has_additional_textures ||
        nmo_ref_serialized_id(&state->textures[1]) != NMO_OBJECT_ID_NONE ||
        nmo_ref_serialized_id(&state->textures[2]) != NMO_OBJECT_ID_NONE ||
        nmo_ref_serialized_id(&state->textures[3]) != NMO_OBJECT_ID_NONE) {
        result = nmo_chunk_write_identifier(chunk, CK_STATESAVE_MATDATA2);
        if (result != NMO_OK) return result;
        NMO_RETURN_IF_ERROR(nmo_ref_write(chunk, &state->textures[1]));
        NMO_RETURN_IF_ERROR(nmo_ref_write(chunk, &state->textures[2]));
        NMO_RETURN_IF_ERROR(nmo_ref_write(chunk, &state->textures[3]));
    }

    NMO_RETURN_OK();
}

NMO_DEFINE_OBJECT_STAGED_SERIALIZE(nmo_material)
