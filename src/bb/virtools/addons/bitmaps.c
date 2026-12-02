/** @file bitmaps.c Texture, bitmap and movie adapters for BuildingBlocksAddons1. */

#include "../../block_util.h"
#include "addons.h"
#include "engine/sdk/nmo_engine_bitmap.h"
#include "engine/sdk/nmo_engine_object.h"
#include "object/nmo_object_enum_defs.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_type_guids.h"

int bb_addons_movie_load(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (!nmo_engine_bitmap_exists(engine, target)) {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    bb_deactivate_input(b, 0);
    if (!nmo_engine_bitmap_open_movie(engine, target, bb_input_c_string(b, 0))) {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    if (nmo_engine_block_output_parameter_count(b) > 0) {
        nmo_engine_block_set_output_value(b, 0, &target, sizeof(target));
    }
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/*
 * Filter Texture: the target's image convolved with the 3x3 matrix (its rows
 * the three inputs, as integers) over Scale (their sum without one), the
 * edges repeated: each weight is (w x 256 / scale) as a 16-bit integer, the
 * sums shifted right 8 and kept in 0-255 (the DLL's MMX path).
 */
int bb_addons_filter_texture(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    int32_t matrix[9];
    for (int r = 0; r < 3; r++) {
        static const float defaults[3][3] = {{1, 2, 1}, {2, 8, 2}, {1, 2, 1}};
        float row[3];
        bb_input_vector(b, r, defaults[r][0], defaults[r][1], defaults[r][2], row);
        for (int c = 0; c < 3; ++c) matrix[3 * r + c] = (int32_t)row[c];
    }
    int32_t scale = bb_input_int(b, 3, 0);
    nmo_object_id_t target = nmo_engine_block_target(b);
    nmo_engine_bitmap_filter(nmo_engine_block_engine(b), target, matrix, scale);
    return NMO_ENGINE_BR_OK;
}

/*
 * Blend Textures: the target's image becomes Texture 1's and Texture 2's
 * weighted by 1 - Blend Factor and Blend Factor, each as a 16-bit fraction
 * of 256 (the MMX path); nothing unless the three have as many pixels.
 */
int bb_addons_blend_textures(nmo_engine_block_t *b)
{
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (!nmo_engine_bitmap_exists(nmo_engine_block_engine(b), target)) {
        return NMO_ENGINE_BR_OK;
    }
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t first = nmo_engine_block_get_input_object(b, 0), second = nmo_engine_block_get_input_object(b, 1);
    float factor = bb_input_float(b, 2, 0.5f);
    nmo_engine_bitmap_blend(nmo_engine_block_engine(b), target, first, second, factor);
    return NMO_ENGINE_BR_OK;
}

/* Combine color before reading and applying the alpha texture. */
int bb_addons_combine_texture(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (!nmo_engine_bitmap_exists(engine, target)) return NMO_ENGINE_BR_OWNERERROR;

    float filter[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    nmo_engine_block_get_input_value(b, 1, filter, sizeof(filter));
    nmo_object_id_t color = nmo_engine_block_get_input_object(b, 0);
    nmo_engine_bitmap_combine_color(engine, target, color, filter);

    nmo_object_id_t alpha = nmo_engine_block_get_input_object(b, 2);
    nmo_engine_bitmap_apply_alpha(engine, target, alpha);
    return NMO_ENGINE_BR_OK;
}

/*
 * Water Texture: the target's two slots hold the last two frames of a water
 * surface: the older one becomes twice the current one's neighbour average
 * less itself, less its 2^-Damping part, and is the current slot from then
 * on. As the DLL's SSE2 path computes it: the first and last rows average
 * their four neighbours (the Border Color off the image) to a quarter,
 * the other rows average the rounded means of the vertical and of the
 * horizontal pairs.
 */
int bb_addons_water_texture(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (!nmo_engine_bitmap_exists(engine, target)) {
        return NMO_ENGINE_BR_OK;
    }
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    int32_t damping = bb_input_int(b, 0, 8);
    float border_color[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    nmo_engine_block_get_input_value(b, 1, border_color, sizeof(border_color));
    nmo_engine_bitmap_ripple(engine, target, damping, border_color);
    return NMO_ENGINE_BR_OK;
}

/*
 * Copy Buffer to Texture: CKTexture::CopyContext of the render context's
 * Source rectangle into the target's Destination one (face 0) when they have
 * the same size. The host renders, so the copy goes with the next frame (see
 * nmo_engine_buffer_copy_t).
 */
int bb_addons_copy_buffer_to_texture(nmo_engine_block_t *b)
{
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target == 0) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    float src[4] = {0.0f, 0.0f, 0.0f, 0.0f}, dest[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    nmo_engine_block_get_input_value(b, 0, src, sizeof(src));
    nmo_engine_block_get_input_value(b, 1, dest, sizeof(dest));
    if (nmo_engine_queue_bitmap_buffer_copy(nmo_engine_block_engine(b), target, src, dest)) {
        nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, 0, 0);
    }
    return NMO_ENGINE_BR_OK;
}

/*
 * Pixel Value: the color of the target's slot at (U, V) (or the U and V
 * inputs; in pixels without Homogeneous), wrapped, mirrored or clamped as
 * Address Mode says (read from the third input either way, as the DLL does);
 * Out Range too for a point off the image.
 */
int bb_addons_pixel_value_callback(nmo_engine_block_t *b, uint32_t message)
{
    (void)message;
    bool use_vector = bb_local_int(b, 0, 1) != 0;
    nmo_guid_t type = nmo_engine_block_input_parameter_type(b, 1);
    if (use_vector && nmo_guid_equals(type, CKPGUID_FLOAT)) {
        if (!nmo_engine_block_retype_parameter(b, NMO_ENGINE_PARAMETER_INPUT, 2, CKPGUID_ADDRESSMODE, "Address Mode") ||
            !nmo_engine_block_retype_parameter(b, NMO_ENGINE_PARAMETER_INPUT, 1, CKPGUID_2DVECTOR, "(U,V)")) return NMO_ENGINE_BR_GENERICERROR;
        nmo_engine_block_remove_parameter(b, NMO_ENGINE_PARAMETER_INPUT, 3);
    } else if (!use_vector && nmo_guid_equals(type, CKPGUID_2DVECTOR)) {
        uint32_t count = (uint32_t)nmo_engine_block_input_parameter_count(b);
        if (!nmo_engine_block_insert_parameter(b, NMO_ENGINE_PARAMETER_INPUT, count, CKPGUID_FLOAT, "V", false)) {
            return NMO_ENGINE_BR_GENERICERROR;
        }
        if (!nmo_engine_block_insert_parameter(b, NMO_ENGINE_PARAMETER_INPUT, count + 1, CKPGUID_ADDRESSMODE, "Adress Mode", false) ||
            !nmo_engine_block_retype_parameter(b, NMO_ENGINE_PARAMETER_INPUT, 1, CKPGUID_FLOAT, "U")) {
            nmo_engine_block_remove_parameter(b, NMO_ENGINE_PARAMETER_INPUT, count + 1);
            nmo_engine_block_remove_parameter(b, NMO_ENGINE_PARAMETER_INPUT, count);
            return NMO_ENGINE_BR_GENERICERROR;
        }
        nmo_engine_block_remove_parameter(b, NMO_ENGINE_PARAMETER_INPUT, 2);
    }
    return NMO_ENGINE_BR_OK;
}

int bb_addons_pixel_value(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (!nmo_engine_bitmap_exists(engine, target)) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    bool use_2d = bb_local_int(b, 0, 1) != 0, homogeneous = bb_local_int(b, 1, 0) != 0;
    int32_t mode = bb_input_int(b, 2, VXTEXTURE_ADDRESSWRAP), slot = bb_input_int(b, 0, 0);
    float uv[2] = {0.0f, 0.0f};
    if (use_2d) {
        nmo_engine_block_get_input_value(b, 1, uv, sizeof(uv));
    } else {
        uv[0] = bb_input_float(b, 1, 0.0f);
        uv[1] = bb_input_float(b, 2, 0.0f);
    }
    float color[4];
    if (nmo_engine_bitmap_sample(engine, target, slot, uv, homogeneous, mode, color)) {
        bb_activate_output(b, 1);
    }
    nmo_engine_block_set_output_value(b, 0, color, sizeof(color));
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/*
 * Get Texture Info: the target's movie file, or its first slot's, as a name
 * and extension, and its priority; Exist, or Empty for a texture with no
 * image.
 */
int bb_addons_get_texture_info(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (!nmo_engine_bitmap_exists(engine, target)) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    nmo_engine_block_set_output_text(b, 0, nmo_engine_bitmap_file_name(engine, target));
    bb_set_output_int(b, 1, nmo_engine_object_priority(engine, target));
    int32_t width = 0, height = 0;
    bb_activate_output(b, nmo_engine_bitmap_dimensions(engine, target, &width, &height) ? 0 : 1);
    return NMO_ENGINE_BR_OK;
}
