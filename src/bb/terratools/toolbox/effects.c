/** @file effects.c TT Toolbox effects blocks. */

#include "blocks.h"
#include "core/nmo_color.h"
#include "engine/sdk/nmo_engine_overlay.h"
#include "engine/sdk/nmo_engine_scene_effects.h"

/* TT_SetFSAA: the render context's antialiasing render state; its input stays active and no output
   fires, as in the DLL */
int tt_toolbox_set_fsaa(nmo_engine_block_t *b)
{
    nmo_engine_set_antialiasing(nmo_engine_block_engine(b), (bb_input_int(b, 0, 0) & 0xFF) != 0);
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, 0, 0);
    return NMO_ENGINE_BR_OK;
}

/*
 * TT_ViewFrustumClipping: each frame, every 3D entity in the scene shown
 * when CK3dEntity::IsInViewFrustrum has it in Camera's view (its mesh's box,
 * its origin without a mesh, never for a mesh without vertices), hidden
 * otherwise; all shown again when its script is deactivated. The DLL also
 * draws the scene through the camera first (into the back buffer the frame
 * clears again); that is not drawn here.
 */
int tt_toolbox_view_frustum_clipping(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
    }
    nmo_object_id_t camera = nmo_engine_block_get_input_object(b, 0);
    nmo_engine_clip_scene_visibility(engine, camera);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

int tt_toolbox_view_frustum_clipping_callback(nmo_engine_block_t *b, uint32_t message)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (message != NMO_ENGINE_MSG_DEACTIVATESCRIPT) {
        return NMO_ENGINE_BR_OK;
    }
    nmo_engine_show_scene_entities(engine);
    return NMO_ENGINE_BR_OK;
}

/*
 * TT_BitmapFont: On makes (in the render context) an "Ent" with a "Mesh" of
 * a quad a character of Text at Z 10, Scale apart from Position, each
 * showing its cell of a 16 x 16 font texture from character 32 (Cursiv: 128
 * cells on), in Material. As in the DLL, Off does nothing (the block tests
 * On twice), each On makes another entity, and the blend and colour inputs
 * are not used.
 */
int tt_toolbox_bitmap_font(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (!bb_input_active(b, 0)) {
        return NMO_ENGINE_BR_OK;
    }
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t material = nmo_engine_block_get_input_object(b, 0);
    float position[2] = {0.0f, 0.0f}, scale[2] = {0.0f, 0.0f};
    nmo_engine_block_get_input_value(b, 1, position, sizeof(position));
    nmo_engine_block_get_input_value(b, 2, scale, sizeof(scale));
    const char *text = bb_input_c_string(b, 3);
    if (text == NULL) {
        return NMO_ENGINE_BR_OK;
    }
    bool cursive = (bb_input_int(b, 4, 0) & 0xFF) != 0;
    nmo_engine_create_bitmap_text(engine, material, position, scale, text, cursive);
    return NMO_ENGINE_BR_OK;
}

enum { SKY_STATE, SKY_SIDES, SKY_TOP, SKY_BOTTOM };
enum { SKY_ENTITY_SLOT = 17, SKY_ORIENTATION_SLOT = 18, SKY_STATE_WORDS = 19 };

/*
 * TT SkyAround: On makes a "TT_SkyAround_Entity" (hidden, in the level)
 * with a prelit "TT_SkyAround_Mesh": a ring of SideMaterials quads of Radius
 * round Y Position (square, or Sideface Height high), with top and bottom
 * fans when the settings say, its vertex colours the filtering colour and
 * its specular the additional one, each part in its material input; each
 * frame it is shown at the viewpoint, turned as Orientation Object (none:
 * the world's axes). Off hides it. Distortion and the blend inputs are not
 * used, as in the DLL.
 */
int tt_toolbox_sky_around(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
        float filter[4] = {1.0f, 1.0f, 1.0f, 0.5f};
        nmo_engine_block_get_input_value(b, 1, filter, sizeof(filter));
        uint32_t filtering = nmo_color_to_argb32_fixed(&(nmo_color_t){filter[0], filter[1], filter[2], filter[3]});
        nmo_engine_block_get_input_value(b, 2, filter, sizeof(filter));
        uint32_t additional = nmo_color_to_argb32_fixed(&(nmo_color_t){filter[0], filter[1], filter[2], filter[3]});
        nmo_object_id_t orientation = nmo_engine_block_get_input_object(b, 5);
        float radius = bb_input_float(b, 6, 70.0f);
        bool square = bb_input_int(b, 7, 1) != 0;
        float height = square ? 0.0f : bb_input_float(b, 8, 0.0f);
        float y = bb_input_float(b, 9, 0.0f);
        int32_t sides = bb_local_int(b, SKY_SIDES, 0);
        bool top = bb_local_int(b, SKY_TOP, 0) != 0, bottom = bb_local_int(b, SKY_BOTTOM, 0) != 0;
        const nmo_engine_sky_ring_settings_t settings = {
            .radius = radius, .height = height, .y = y, .sides = sides, .filtering = filtering,
            .additional = additional, .square = square, .top = top, .bottom = bottom,
        };
        nmo_object_id_t entity = nmo_engine_block_create_sky_ring(b, &settings, 10);
        if (entity == 0) return NMO_ENGINE_BR_GENERICERROR;
        uint32_t words[SKY_STATE_WORDS];
        memset(words, 0, sizeof(words));
        words[SKY_ENTITY_SLOT] = (uint32_t)entity;
        words[SKY_ORIENTATION_SLOT] = (uint32_t)orientation;
        nmo_engine_block_set_local_value(b, SKY_STATE, words, sizeof(words));
    }
    uint32_t words[SKY_STATE_WORDS];
    memset(words, 0, sizeof(words));
    nmo_engine_block_get_local_value(b, SKY_STATE, words, sizeof(words));
    nmo_object_id_t entity = (nmo_object_id_t)words[SKY_ENTITY_SLOT];
    if (toolbox_entity(b, entity) == 0) {
        return NMO_ENGINE_BR_GENERICERROR;
    }
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        nmo_engine_object_set_visible(engine, entity, false);
        return NMO_ENGINE_BR_OK;
    }
    nmo_engine_position_sky_ring(engine, entity, (nmo_object_id_t)words[SKY_ORIENTATION_SLOT]);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/* TT SkyAround's callback: its entity destroyed on reset (and delete, detach), the state cleared on
   load (and attach) */
int tt_toolbox_sky_around_callback(nmo_engine_block_t *b, uint32_t message)
{
    uint32_t words[SKY_STATE_WORDS];
    memset(words, 0, sizeof(words));
    if (message == NMO_ENGINE_MSG_LOAD) {
        nmo_engine_block_set_local_value(b, SKY_STATE, words, sizeof(words));
    } else if (message == NMO_ENGINE_MSG_RESET) {
        nmo_engine_block_get_local_value(b, SKY_STATE, words, sizeof(words));
        nmo_object_id_t entity = (nmo_object_id_t)words[SKY_ENTITY_SLOT];
        if (entity != 0) {
            nmo_engine_destroy_object(nmo_engine_block_engine(b), entity);
        }
        words[SKY_ENTITY_SLOT] = 0;
        nmo_engine_block_set_local_value(b, SKY_STATE, words, sizeof(words));
    }
    return NMO_ENGINE_BR_OK;
}

/*
 * TT_FontCoordinatesToDataArray: a new array named ArrayName, in the scene,
 * with a float column of each of ustart, vstart, uwidth, uprewidth,
 * upostwidth and vwidth and a row for each character of Font but the last
 * (0 to 254), in FontCoordinates. A font not made gives no rows (the DLL
 * reads through a null font).
 */
int tt_toolbox_font_coordinates_to_data_array(nmo_engine_block_t *b)
{
    const char *name = bb_input_c_string(b, 0);
    nmo_object_id_t array = nmo_engine_create_font_table(nmo_engine_block_engine(b), name, bb_input_int(b, 1, 0));
    nmo_engine_block_set_output_value(b, 0, &array, sizeof(array));
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}
