/** @file textures.c TT Toolbox textures blocks. */

#include "blocks.h"
#include "engine/sdk/nmo_engine_bitmap.h"
#include "engine/sdk/nmo_engine_material.h"

/*
 * TT_SetMipMapping: the target material's texture uses MipMap Count levels
 * (CKTexture::UseMipmap), and the material takes Filter Min and Filter Mag.
 */
int tt_toolbox_set_mip_mapping(nmo_engine_block_t *b)
{
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
    }
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (nmo_engine_material_texture(engine, target) != 0) {
        int32_t levels = bb_input_int(b, 2, 1);
        int32_t min_filter = bb_input_int(b, 0, 7); /* VXTEXTUREFILTER_ANISOTROPIC */
        int32_t mag_filter = bb_input_int(b, 1, 7);
        nmo_engine_material_set_mip_filters(engine, target, levels, min_filter, mag_filter);
    }
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, target, 0);
    return NMO_ENGINE_BR_OK;
}

/*
 * TT_TextureInfo: the driver's video memory (none), the textures, and those
 * in video memory (TT_PreloadTextures); the engine holds no surfaces, so
 * the memory they use reads 0 MB.
 */
int tt_toolbox_texture_info(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    int32_t textures, in_video;
    tt_toolbox_texture_residency(nmo_engine_block_engine(b), &textures, &in_video);
    const int32_t max_video_memory = 0;
    const float no_memory = 0.0f;
    nmo_engine_block_set_output_value(b, 0, &max_video_memory, sizeof(max_video_memory));
    nmo_engine_block_set_output_value(b, 1, &textures, sizeof(textures));
    nmo_engine_block_set_output_value(b, 2, &no_memory, sizeof(no_memory));
    nmo_engine_block_set_output_value(b, 3, &in_video, sizeof(in_video));
    nmo_engine_block_set_output_value(b, 4, &no_memory, sizeof(no_memory));
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/*
 * TT_PreloadTextures: each texture not in video memory put there; the
 * count of those moved. The engine's driver takes every texture, so a
 * texture counts the first time.
 */
int tt_toolbox_preload_textures(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    int32_t moved = tt_toolbox_preload_textures_rt(nmo_engine_block_engine(b));
    nmo_engine_block_set_output_value(b, 0, &moved, sizeof(moved));
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/*
 * TT_ListAllCurrentUsedTextures: a row at the end of Array for each slot
 * file of each texture (its first column), removed when the cell takes no
 * text; with OnInVideoMemory only the textures in video memory, none on
 * the machine the toolbox reports.
 */
int tt_toolbox_list_all_current_used_textures(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    bb_deactivate_input(b, 0);
    nmo_object_id_t array = nmo_engine_block_get_input_object(b, 0);
    bool video_only = bb_local_int(b, 0, 1) == 1;
    if (!video_only) nmo_engine_list_texture_files(engine, array);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/*
 * TT_SaveAlpha: the target texture's alpha copied into its red, green and
 * blue, its alpha cleared, then its first slot saved to the file Filename
 * names, in the format its extension names, through the host's writer.
 */
int tt_toolbox_save_alpha(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t id = nmo_engine_block_target(b);

    if (!nmo_engine_texture_extract_alpha(engine, id)) return NMO_ENGINE_BR_PARAMETERERROR;
    const char *name = bb_input_c_string(b, 0);
    if (nmo_engine_texture_write_first_slot(engine, id, name)) {
        nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, id, 0);
    }
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/*
 * TT_Set Material Values: the target material takes Get Material's colours,
 * power, first texture, texture modes, blending, sides, Z and alpha test
 * settings (not its effect). Perspective correction is not modelled.
 */
int tt_toolbox_set_material_values(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t target = nmo_engine_block_target(b), source = nmo_engine_block_get_input_object(b, 0);
    if (!nmo_engine_material_copy_values(engine, target, source)) return NMO_ENGINE_BR_PARAMETERERROR;
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, target, 0);
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}
