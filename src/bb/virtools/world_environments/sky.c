/**
 * @file sky.c
 * @brief Sky Around, Clouds Around and Sky Around (CubeMap) block behavior.
 */

#include "../../block_util.h"
#include "world_environments.h"

#include "core/nmo_color.h"
#include "engine/sdk/nmo_engine_camera.h"
#include "engine/sdk/nmo_engine_sky.h"
#include "object/nmo_object_enum_defs.h"

#include <stdio.h>

static int sky_callback(nmo_engine_block_t *block, uint32_t message, nmo_engine_sky_kind_t kind)
{
    if (message == NMO_ENGINE_MSG_LOAD) {
        const bool cubemap = kind == NMO_ENGINE_SKY_CUBEMAP;
        const char *mesh = cubemap ? "SkyAroundCubeMap" : "SkyAround Cube";
        nmo_status_t status = nmo_engine_block_create_sky(block, kind, mesh);
        if (status == NMO_ERR_NOMEM) return NMO_ENGINE_BR_GENERICERROR;
        if (status != NMO_OK) return NMO_ENGINE_BR_PARAMETERERROR;
        if (!cubemap) {
            const char *prefix = kind == NMO_ENGINE_SKY_CLOUDS ? "Fog" : "Sky";
            for (int i = 0; i < 6; ++i) {
                char name[24];
                snprintf(name, sizeof(name), "%s-Cube Material %d", prefix, i);
                nmo_engine_block_create_sky_face(block, i, name,
                                                 nmo_engine_block_get_input_object(block, i));
            }
        }
    } else if (message == NMO_ENGINE_MSG_PAUSE || message == NMO_ENGINE_MSG_RESET ||
               message == NMO_ENGINE_MSG_DEACTIVATESCRIPT) {
        nmo_engine_block_show_sky(block, false);
    } else if (message == NMO_ENGINE_MSG_ACTIVATESCRIPT && kind != NMO_ENGINE_SKY_CLOUDS) {
        nmo_engine_block_show_sky(block, true);
    }
    return NMO_ENGINE_BR_OK;
}

static int cb_sky_around(nmo_engine_block_t *block, uint32_t message)
{
    return sky_callback(block, message, NMO_ENGINE_SKY_TEXTURED);
}

static int cb_clouds_around(nmo_engine_block_t *block, uint32_t message)
{
    return sky_callback(block, message, NMO_ENGINE_SKY_CLOUDS);
}

static int cb_sky_around_cubemap(nmo_engine_block_t *block, uint32_t message)
{
    return sky_callback(block, message, NMO_ENGINE_SKY_CUBEMAP);
}

static void update_sky_textures(nmo_engine_block_t *block, const nmo_engine_sky_blend_t *blend)
{
    nmo_object_id_t textures[6] = {0};
    for (int i = 0; i < 6; ++i) {
        if (nmo_engine_block_sky_face_material(block, i) != 0) {
            textures[i] = nmo_engine_block_get_input_object(block, i);
        }
    }
    nmo_engine_block_update_sky_textures(block, textures, blend);
}

static void update_colors(nmo_engine_block_t *block, int input)
{
    nmo_color_t filtering = {1.0f, 1.0f, 1.0f, 0.5f};
    nmo_color_t additional = {0};
    nmo_engine_block_get_input_value(block, input, &filtering, sizeof(filtering));
    nmo_engine_block_get_input_value(block, input + 1, &additional, sizeof(additional));
    nmo_engine_block_set_sky_colors(block, nmo_color_to_argb32_fixed(&filtering),
                                    nmo_color_to_argb32_fixed(&additional));
}

static int sky_block(nmo_engine_block_t *block, nmo_engine_sky_kind_t kind)
{
    const bool cubemap = kind == NMO_ENGINE_SKY_CUBEMAP;
    const bool clouds = kind == NMO_ENGINE_SKY_CLOUDS;
    const float distortion = bb_input_float(block, cubemap ? 2 : 6, clouds ? 0.3f : 0.2f);
    if (!nmo_engine_block_set_sky_distortion(block, distortion)) return NMO_ENGINE_BR_PARAMETERERROR;
    if (clouds) {
        nmo_engine_block_set_sky_orientation(block, nmo_engine_block_get_input_object(block, 11));
    }
    if (bb_input_active(block, 1)) {
        bb_deactivate_input(block, 1);
        bb_activate_output(block, 1);
        nmo_engine_block_set_sky_enabled(block, false);
        return NMO_ENGINE_BR_OK;
    }
    if (bb_input_active(block, 0)) {
        if (cubemap) {
            if (nmo_engine_block_has_sky_cubemap_mesh(block)) {
                nmo_engine_block_set_sky_material(block, nmo_engine_block_get_input_object(block, 0));
            }
        } else if (!clouds) {
            update_sky_textures(block, NULL);
        }
        bb_deactivate_input(block, 0);
        bb_activate_output(block, 0);
        nmo_engine_block_set_sky_enabled(block, true);
    }
    nmo_engine_block_refresh_sky_visibility(block);

    /* Clouds take fresh blend factors and textures every execution. */
    if (clouds) {
        nmo_engine_sky_blend_t blend;
        blend.source = bb_input_int(block, 9, VXBLEND_SRCALPHA);
        blend.destination = bb_input_int(block, 10, VXBLEND_INVSRCALPHA);
        update_sky_textures(block, &blend);
    }
    update_colors(block, cubemap ? 3 : 7);
    if (cubemap) {
        nmo_engine_block_set_sky_scale(block, bb_input_float(block, 1, 1.0f));
        /* The effect check rereads the material, even after assigning it on On. */
        nmo_engine_block_set_sky_mapping(block, nmo_engine_block_get_input_object(block, 0) != 0);
    }
    return nmo_engine_render_has_camera_attachment(nmo_engine_block_engine(block))
        ? NMO_ENGINE_BR_ACTIVATENEXTFRAME : NMO_ENGINE_BR_PARAMETERERROR;
}

static int bb_sky_around(nmo_engine_block_t *block)
{
    return sky_block(block, NMO_ENGINE_SKY_TEXTURED);
}

static int bb_clouds_around(nmo_engine_block_t *block)
{
    return sky_block(block, NMO_ENGINE_SKY_CLOUDS);
}

static int bb_sky_around_cubemap(nmo_engine_block_t *block)
{
    return sky_block(block, NMO_ENGINE_SKY_CUBEMAP);
}

static const nmo_engine_block_desc_t skies_blocks[] = {
    {NMO_GUID_INIT(0xed453298, 0x01ae789f), "Sky Around", bb_sky_around, cb_sky_around, NULL},
    {NMO_GUID_INIT(0x77c04509, 0x00a36a46), "Clouds Around", bb_clouds_around, cb_clouds_around, NULL},
    {NMO_GUID_INIT(0x01157f66, 0x0af04fd2), "Sky Around(CubeMap)", bb_sky_around_cubemap,
     cb_sky_around_cubemap, NULL},
};

nmo_status_t bb_virtools_register_environment_skies(nmo_engine_t *engine)
{
    return bb_register_blocks(engine, skies_blocks, sizeof(skies_blocks) / sizeof(skies_blocks[0]));
}
