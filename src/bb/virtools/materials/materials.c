/** @file materials.c Material property and mesh channel blocks. */

#include "../../block_util.h"
#include "materials.h"
#include "../slot_playback.h"

#include "engine/sdk/nmo_engine_bitmap.h"
#include "engine/sdk/nmo_engine_material.h"
#include "engine/sdk/nmo_engine_mesh.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"

/*
 * Change Texture Video Format: the texture's format in video memory. The
 * engine's render driver has every format, so Success for one of the 14.
 */
static int bb_change_texture_video_format(nmo_engine_block_t *b)
{
    if (!bb_input_active(b, 0)) {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    bb_deactivate_input(b, 0);
    int32_t format = bb_input_int(b, 0, 0);
    if (format < 0 || format >= 14) {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    nmo_object_id_t texture = nmo_engine_block_target(b);
    if (texture == 0) {
        return NMO_ENGINE_BR_BEHAVIORERROR;
    }
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, texture, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

static nmo_object_id_t target_material(nmo_engine_block_t *b)
{
    nmo_object_id_t material = nmo_engine_block_target(b);
    return nmo_engine_material_prepare(nmo_engine_block_engine(b), material) ? material : 0;
}

static int finish_effect(nmo_engine_block_t *b, nmo_object_id_t material, bool pulse)
{
    if (pulse) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
    }
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, material, 0);
    return NMO_ENGINE_BR_OK;
}

static nmo_color_t input_color(nmo_engine_block_t *b, int pin, nmo_color_t fallback)
{
    nmo_engine_block_get_input_value(b, pin, &fallback, sizeof(fallback));
    return fallback;
}

static int bb_set_diffuse(nmo_engine_block_t *b)
{
    nmo_object_id_t material = target_material(b);
    if (material == 0) return NMO_ENGINE_BR_OWNERERROR;
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_color_t color = input_color(b, 0, (nmo_color_t){1.0f, 1.0f, 1.0f, 1.0f});
    bool keep_alpha = bb_input_int(b, 1, 0) != 0;
    /* Version 1 adjusts blending with diffuse alpha when replacing it. */
    if (!keep_alpha && nmo_engine_block_version(b) < 0x00020000u) {
        if (color.a < 1.0f) {
            nmo_engine_material_set_property(engine, material, NMO_ENGINE_MATERIAL_ALPHA_BLEND, 1);
            nmo_engine_material_set_property(engine, material, NMO_ENGINE_MATERIAL_SOURCE_BLEND,
                                             VXBLEND_SRCALPHA);
            nmo_engine_material_set_property(engine, material, NMO_ENGINE_MATERIAL_DEST_BLEND,
                                             VXBLEND_INVSRCALPHA);
        }
        if (color.a == 1.0f)
            nmo_engine_material_set_property(engine, material, NMO_ENGINE_MATERIAL_ALPHA_BLEND, 0);
    }
    nmo_engine_material_set_color(engine, material, NMO_ENGINE_MATERIAL_DIFFUSE, &color, keep_alpha);
    return finish_effect(b, material, true);
}

static int bb_set_emissive(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t material = target_material(b);
    if (material == 0) return NMO_ENGINE_BR_OWNERERROR;
    nmo_color_t color = input_color(b, 0, (nmo_color_t){0.0f, 0.0f, 0.0f, 1.0f});
    nmo_engine_material_set_color(nmo_engine_block_engine(b), material, NMO_ENGINE_MATERIAL_EMISSIVE, &color,
                                  false);
    return finish_effect(b, material, false);
}

static int bb_set_texture(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t material = target_material(b);
    if (material == 0) return NMO_ENGINE_BR_OWNERERROR;
    if (nmo_engine_block_input_source(b, 0) != 0) {
        nmo_engine_material_set_texture(nmo_engine_block_engine(b), material,
                                        nmo_engine_block_get_input_object(b, 0));
    }
    int32_t address = VXTEXTURE_ADDRESSWRAP;
    if (nmo_engine_block_get_input_value(b, 2, &address, sizeof(address)) == NMO_OK) {
        nmo_engine_material_set_property(nmo_engine_block_engine(b), material,
                                         NMO_ENGINE_MATERIAL_ADDRESS_MODE, address);
    }
    return finish_effect(b, material, false);
}

static int bb_set_mipmap_level(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t texture = nmo_engine_block_target(b);
    if (texture == 0) return NMO_ENGINE_BR_OK;
    nmo_engine_bitmap_use_mipmaps(nmo_engine_block_engine(b), texture, bb_input_int(b, 0, 1) != 0);
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, texture, 0);
    return NMO_ENGINE_BR_OK;
}

/* Each active read can observe updates made for earlier input slots. */
static void set_input_properties(nmo_engine_block_t *b, nmo_object_id_t material,
                                 const nmo_engine_material_property_t *properties, int count)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    int32_t value = 0;
    for (int i = 0; i < count; ++i) {
        if (nmo_engine_block_get_input_value(b, i, &value, sizeof(value)) == NMO_OK) {
            nmo_engine_material_set_property(engine, material, properties[i], value);
        }
    }
}

static int bb_set_alpha_test(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t material = target_material(b);
    if (material == 0) return NMO_ENGINE_BR_OWNERERROR;
    const nmo_engine_material_property_t properties[] = {
        NMO_ENGINE_MATERIAL_ALPHA_TEST,
        NMO_ENGINE_MATERIAL_ALPHA_FUNC,
        NMO_ENGINE_MATERIAL_ALPHA_REF,
    };
    set_input_properties(b, material, properties, 3);
    return finish_effect(b, material, false);
}

static int bb_set_blend_modes(nmo_engine_block_t *b)
{
    nmo_object_id_t material = target_material(b);
    if (material == 0) return NMO_ENGINE_BR_OWNERERROR;
    const nmo_engine_material_property_t properties[] = {
        NMO_ENGINE_MATERIAL_ALPHA_BLEND,
        NMO_ENGINE_MATERIAL_SOURCE_BLEND,
        NMO_ENGINE_MATERIAL_DEST_BLEND,
        NMO_ENGINE_MATERIAL_TEXTURE_BLEND,
    };
    set_input_properties(b, material, properties, 4);
    return finish_effect(b, material, true);
}

static int bb_set_material_z_buffer(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t material = target_material(b);
    if (material == 0) return NMO_ENGINE_BR_OWNERERROR;
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_engine_material_set_property(engine, material, NMO_ENGINE_MATERIAL_Z_WRITE, bb_input_int(b, 0, 1));
    nmo_engine_material_set_property(engine, material, NMO_ENGINE_MATERIAL_Z_FUNC,
                                     bb_input_int(b, 1, VXCMP_LESSEQUAL));
    return finish_effect(b, material, false);
}

static int bb_set_current_slot(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t texture = nmo_engine_block_target(b);
    if (!nmo_engine_bitmap_exists(engine, texture)) return NMO_ENGINE_BR_OWNERERROR;
    nmo_engine_bitmap_set_slot(engine, texture, bb_input_int(b, 0, 0));
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, texture, 0);
    return NMO_ENGINE_BR_OK;
}

static int bb_set_prelit_color(nmo_engine_block_t *b)
{
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target == 0) return NMO_ENGINE_BR_OWNERERROR;
    nmo_color_t color = input_color(b, 0, (nmo_color_t){1.0f, 1.0f, 1.0f, 0.5f});
    nmo_color_t additional = input_color(b, 1, (nmo_color_t){0});
    if (!nmo_engine_entity_set_prelit_colors(nmo_engine_block_engine(b), target,
                                             nmo_color_to_argb32_fixed(&color),
                                             nmo_color_to_argb32_fixed(&additional))) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    return finish_effect(b, target, true);
}

static int bb_texture_scroller(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t mesh_id = nmo_engine_block_target(b);
    nmo_engine_mesh_t mesh;
    if (!nmo_engine_mesh_prepare(engine, mesh_id) || !nmo_engine_mesh(engine, mesh_id, &mesh))
        return NMO_ENGINE_BR_OWNERERROR;
    nmo_vector2_t scroll = {0.1f, 0.1f};
    nmo_engine_block_get_input_value(b, 0, &scroll, sizeof(scroll));
    if (bb_input_int(b, 1, -1) == -1 && mesh.vertex_count != 0 &&
        nmo_engine_mesh_scroll_uv(engine, mesh_id, &scroll)) {
        nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, mesh_id, 0);
    }
    return NMO_ENGINE_BR_OK;
}

static int bb_set_ambient(nmo_engine_block_t *b)
{
    nmo_object_id_t material = target_material(b);
    if (material == 0) return NMO_ENGINE_BR_OWNERERROR;
    nmo_color_t color = input_color(b, 0, (nmo_color_t){0.0f, 0.0f, 0.0f, 1.0f});
    nmo_engine_material_set_color(nmo_engine_block_engine(b), material, NMO_ENGINE_MATERIAL_AMBIENT, &color,
                                  false);
    return finish_effect(b, material, true);
}

static int bb_set_specular(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t material = target_material(b);
    if (material == 0) return NMO_ENGINE_BR_OWNERERROR;
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_color_t color = input_color(b, 0, (nmo_color_t){0.0f, 0.0f, 0.0f, 1.0f});
    nmo_engine_material_set_color(engine, material, NMO_ENGINE_MATERIAL_SPECULAR, &color, false);
    float power = 1.0f;
    if (nmo_engine_block_get_input_value(b, 1, &power, sizeof(power)) == NMO_OK)
        nmo_engine_material_set_power(engine, material, power);
    return finish_effect(b, material, false);
}

static int bb_set_specular_power(nmo_engine_block_t *b)
{
    nmo_object_id_t material = target_material(b);
    if (material == 0) return NMO_ENGINE_BR_OWNERERROR;
    nmo_engine_material_set_power(nmo_engine_block_engine(b), material, bb_input_float(b, 0, 0.0f));
    return finish_effect(b, material, true);
}

static int bb_set_both_sided(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t material = target_material(b);
    if (material == 0) return NMO_ENGINE_BR_OWNERERROR;
    nmo_engine_material_set_property(nmo_engine_block_engine(b), material, NMO_ENGINE_MATERIAL_TWO_SIDED,
                                     bb_input_int(b, 0, 1));
    return finish_effect(b, material, false);
}

static int set_material_member(nmo_engine_block_t *b, nmo_engine_material_property_t property,
                               int32_t fallback)
{
    nmo_object_id_t material = target_material(b);
    if (material == 0) return NMO_ENGINE_BR_OWNERERROR;
    nmo_engine_material_set_property(nmo_engine_block_engine(b), material, property,
                                     bb_input_int(b, 0, fallback));
    return finish_effect(b, material, true);
}

/* Set Fill Mode: CKMaterial::SetFillMode (WireFrame without an input) */
static int bb_set_fill_mode(nmo_engine_block_t *b)
{
    return set_material_member(b, NMO_ENGINE_MATERIAL_FILL_MODE, VXFILL_WIREFRAME);
}

/* Set Shade Mode: CKMaterial::SetShadeMode (Flat without an input) */
static int bb_set_shade_mode(nmo_engine_block_t *b)
{
    return set_material_member(b, NMO_ENGINE_MATERIAL_SHADE_MODE, VXSHADE_FLAT);
}

/* Set Src Blend and Set Dest Blend (obsolete): CKMaterial::SetSourceBlend and SetDestBlend */
static int bb_set_src_blend(nmo_engine_block_t *b)
{
    return set_material_member(b, NMO_ENGINE_MATERIAL_SOURCE_BLEND, VXBLEND_ONE);
}

static int bb_set_dest_blend(nmo_engine_block_t *b)
{
    return set_material_member(b, NMO_ENGINE_MATERIAL_DEST_BLEND, VXBLEND_ZERO);
}

/* Set Texture Mag and Set Texture Min: the texture filters (Linear without an input) */
static int bb_set_texture_mag(nmo_engine_block_t *b)
{
    return set_material_member(b, NMO_ENGINE_MATERIAL_MAG_FILTER, VXTEXTUREFILTER_LINEAR);
}

static int bb_set_texture_min(nmo_engine_block_t *b)
{
    return set_material_member(b, NMO_ENGINE_MATERIAL_MIN_FILTER, VXTEXTUREFILTER_LINEAR);
}

static int bb_set_color_key(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t texture = nmo_engine_block_target(b);
    if (!nmo_engine_bitmap_exists(engine, texture)) return NMO_ENGINE_BR_OWNERERROR;
    nmo_color_t color = input_color(b, 0, (nmo_color_t){0.0f, 0.0f, 0.0f, 1.0f});
    nmo_engine_bitmap_set_key_color(engine, texture, nmo_color_to_argb32_fixed(&color));
    nmo_engine_bitmap_set_keying(engine, texture, bb_input_int(b, 1, 1) != 0);
    return finish_effect(b, texture, true);
}

static int bb_set_material(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target == 0) return NMO_ENGINE_BR_OWNERERROR;
    nmo_object_id_t material = nmo_engine_block_get_input_object(b, 0);
    if (nmo_engine_object_class(engine, target) == NMO_CID_SPRITE3D) {
        nmo_engine_sprite3d_set_material(engine, target, material);
    } else {
        nmo_object_id_t mesh = nmo_engine_entity_mesh_id(engine, target);
        if (mesh == 0) return NMO_ENGINE_BR_OK;
        nmo_object_id_t replaced = nmo_engine_block_get_input_object(b, 1);
        nmo_engine_mesh_set_material(engine, mesh, replaced, material);
    }
    return finish_effect(b, target, false);
}

static int bb_set_material_3dsprite(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target == 0 || !nmo_engine_sprite3d_get(engine, target, NULL, NULL)) return NMO_ENGINE_BR_OWNERERROR;
    nmo_engine_sprite3d_set_material(engine, target, nmo_engine_block_get_input_object(b, 0));
    return finish_effect(b, target, true);
}

static int bb_set_lighting_mode(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target == 0) return NMO_ENGINE_BR_OWNERERROR;
    nmo_object_id_t mesh = nmo_engine_entity_mesh_id(engine, target);
    if (mesh == 0 || !nmo_engine_mesh_set_lighting_mode(engine, mesh, bb_input_int(b, 0, 0)))
        return NMO_ENGINE_BR_PARAMETERERROR;
    return finish_effect(b, mesh, true);
}

static int bb_set_wrap_mode(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t target = nmo_engine_block_target(b);
    if (target == 0) return NMO_ENGINE_BR_OWNERERROR;
    nmo_object_id_t mesh = nmo_engine_entity_mesh_id(engine, target);
    if (!nmo_engine_mesh_prepare(engine, mesh)) return NMO_ENGINE_BR_PARAMETERERROR;
    int32_t mode = bb_input_int(b, 0, VXTEXTUREWRAP_NONE);
    nmo_engine_mesh_set_flag(engine, mesh, VXMESH_WRAPU, (mode & VXTEXTUREWRAP_U) != 0);
    nmo_engine_mesh_set_flag(engine, mesh, VXMESH_WRAPV, (mode & VXTEXTUREWRAP_V) != 0);
    return finish_effect(b, mesh, true);
}

static int bb_set_transparent(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t mesh = nmo_engine_block_target(b);
    if (!nmo_engine_mesh_prepare(engine, mesh)) return NMO_ENGINE_BR_OWNERERROR;
    bool set = bb_input_active(b, 0);
    nmo_engine_mesh_set_flag(engine, mesh, VXMESH_FORCETRANSPARENCY, set);
    bb_deactivate_input(b, set ? 0 : 1);
    bb_activate_output(b, 0);
    return finish_effect(b, mesh, false);
}

/* Channel blocks pulse Out before resolving a mesh or its owner's current mesh. */
static nmo_object_id_t channel_mesh(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t target = nmo_engine_block_target(b);
    nmo_class_id_t type = nmo_engine_object_class(engine, target);
    nmo_object_id_t mesh = type == NMO_CID_MESH || type == NMO_CID_PATCHMESH
                               ? target
                               : nmo_engine_entity_mesh_id(engine, target);
    return nmo_engine_mesh_prepare(engine, mesh) ? mesh : 0;
}

static int channel_done(nmo_engine_block_t *b, nmo_object_id_t mesh)
{
    nmo_engine_mesh_channels_changed(nmo_engine_block_engine(b), mesh);
    return finish_effect(b, mesh, false);
}

static int bb_activate_channel(nmo_engine_block_t *b)
{
    nmo_object_id_t mesh = channel_mesh(b);
    if (mesh == 0) return NMO_ENGINE_BR_OK;
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    int32_t channel = bb_input_int(b, 0, 0);
    if (nmo_engine_mesh_has_channel(engine, mesh, channel)) {
        nmo_engine_mesh_set_channel_active(engine, mesh, channel, bb_input_int(b, 1, 0) != 0);
    }
    return channel_done(b, mesh);
}

static int bb_add_channel(nmo_engine_block_t *b)
{
    nmo_object_id_t mesh = channel_mesh(b);
    if (mesh == 0) return NMO_ENGINE_BR_OK;
    nmo_object_id_t material = nmo_engine_block_get_input_object(b, 0);
    int32_t channel = nmo_engine_mesh_add_material_channel(nmo_engine_block_engine(b), mesh, material);
    bb_set_output_int(b, 0, channel);
    return channel_done(b, mesh);
}

static int bb_remove_channel(nmo_engine_block_t *b)
{
    nmo_object_id_t mesh = channel_mesh(b);
    if (mesh == 0) return NMO_ENGINE_BR_OK;
    int32_t channel = bb_input_int(b, 0, -1);
    nmo_object_id_t material = channel < 0 ? nmo_engine_block_get_input_object(b, 1) : 0;
    nmo_engine_mesh_remove_material_channel(nmo_engine_block_engine(b), mesh, channel, material);
    return channel_done(b, mesh);
}

static int set_channel_blend(nmo_engine_block_t *b, bool source)
{
    nmo_object_id_t mesh = channel_mesh(b);
    if (mesh == 0) return NMO_ENGINE_BR_OK;
    int32_t channel = bb_input_int(b, 0, 0);
    int32_t blend = bb_input_int(b, 1, source ? VXBLEND_SRCALPHA : VXBLEND_INVSRCALPHA);
    nmo_engine_mesh_set_channel_blend(nmo_engine_block_engine(b), mesh, channel, source, blend);
    return channel_done(b, mesh);
}

static int bb_set_channel_src_blend(nmo_engine_block_t *b)
{
    return set_channel_blend(b, true);
}

static int bb_set_channel_dest_blend(nmo_engine_block_t *b)
{
    return set_channel_blend(b, false);
}

static int bb_set_channel_material(nmo_engine_block_t *b)
{
    nmo_object_id_t mesh = channel_mesh(b);
    if (mesh == 0) return NMO_ENGINE_BR_OK;
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    int32_t channel = bb_input_int(b, 0, 0);
    if (nmo_engine_mesh_has_channel(engine, mesh, channel)) {
        nmo_engine_mesh_set_channel_material(engine, mesh, channel, nmo_engine_block_get_input_object(b, 1));
    }
    return channel_done(b, mesh);
}

static const nmo_engine_block_desc_t materials_blocks[] = {
    {NMO_GUID_INIT(0xf56d92ef, 0x41eb20c1), "Change Texture Video Format", bb_change_texture_video_format,
     NULL, NULL},
    {NMO_GUID_INIT(0x778d16d4, 0x1dd60060), "Movie Player", virtools_movie_player, NULL, NULL},
    {NMO_GUID_INIT(0xe1e1e1e1, 0x1e1e1e1e), "Set Diffuse", bb_set_diffuse, NULL, NULL},
    {NMO_GUID_INIT(0xd1d1d1d1, 0x30303030), "Set Emissive", bb_set_emissive, NULL, NULL},
    {NMO_GUID_INIT(0xeb123eb5, 0x5be321be), "Set Texture", bb_set_texture, NULL, NULL},
    {NMO_GUID_INIT(0x3ebe40f2, 0x3fa41377), "Set MipMap Level", bb_set_mipmap_level, NULL, NULL},
    {NMO_GUID_INIT(0x1cb5661e, 0x5b5d3fda), "Set Alpha Test", bb_set_alpha_test, NULL, NULL},
    {NMO_GUID_INIT(0x2f572a66, 0x6a9a0088), "Set Blend Modes", bb_set_blend_modes, NULL, NULL},
    {NMO_GUID_INIT(0x1144022f, 0x68fd055c), "Set Material Z Buffer", bb_set_material_z_buffer, NULL, NULL},
    {NMO_GUID_INIT(0xaaaa213a, 0xeaa8d52a), "Set Current Slot", bb_set_current_slot, NULL, NULL},
    {NMO_GUID_INIT(0x60415d44, 0x0d0174ea), "Set Prelit Color", bb_set_prelit_color, NULL, NULL},
    {NMO_GUID_INIT(0xf11d010a, 0xfb1d010a), "Texture Scroller", bb_texture_scroller, NMO_ENGINE_MESH_RESERVE_TARGET, NULL},
    {NMO_GUID_INIT(0xaaaaaaaa, 0xaeae1287), "Set Ambient", bb_set_ambient, NULL, NULL},
    {NMO_GUID_INIT(0x20202020, 0x30303030), "Set Specular", bb_set_specular, NULL, NULL},
    {NMO_GUID_INIT(0x45454545, 0x15151515), "Set Specular Power", bb_set_specular_power, NULL, NULL},
    {NMO_GUID_INIT(0x76319845, 0x48593399), "Set Both Sided", bb_set_both_sided, NULL, NULL},
    {NMO_GUID_INIT(0xc5c4c3c2, 0x8c8c8c8c), "Set Fill Mode", bb_set_fill_mode, NULL, NULL},
    {NMO_GUID_INIT(0x95195195, 0x98795198), "Set Shade Mode", bb_set_shade_mode, NULL, NULL},
    {NMO_GUID_INIT(0x40234ddc, 0x012da700), "Set Src Blend", bb_set_src_blend, NULL, NULL},
    {NMO_GUID_INIT(0x036d1a87, 0xdf0a670c), "Set Dest Blend", bb_set_dest_blend, NULL, NULL},
    {NMO_GUID_INIT(0xda495631, 0xde155488), "Set Texture Mag", bb_set_texture_mag, NULL, NULL},
    {NMO_GUID_INIT(0x12589321, 0x32587123), "Set Texture Min", bb_set_texture_min, NULL, NULL},
    {NMO_GUID_INIT(0x41bb5af1, 0x01eb26e9), "Set Color Key", bb_set_color_key, NULL, NULL},
    {NMO_GUID_INIT(0x37865d50, 0x2e285fab), "Set Material", bb_set_material, NULL, NULL},
    {NMO_GUID_INIT(0x3ddd6d33, 0xa54d5c48), "Set Material 3DSprite", bb_set_material_3dsprite, NULL, NULL},
    {NMO_GUID_INIT(0x45899665, 0x45211254), "Set Lighting Mode", bb_set_lighting_mode, NULL, NULL},
    {NMO_GUID_INIT(0x12a5498d, 0x65657512), "Set Wrap Mode", bb_set_wrap_mode, NULL, NULL},
    {NMO_GUID_INIT(0x2fc37564, 0x299a2c9d), "Set Transparent", bb_set_transparent, NULL, NULL},
    {NMO_GUID_INIT(0x55566666, 0x66666444), "Activate Channel", bb_activate_channel, NULL, NULL},
    {NMO_GUID_INIT(0x89658965, 0x36654789), "Add Channel", bb_add_channel, NULL, NULL},
    {NMO_GUID_INIT(0x4a462e58, 0x022e369b), "Remove Channel", bb_remove_channel, NULL, NULL},
    {NMO_GUID_INIT(0x3b9b0e7f, 0xb1316800), "Set Channel Src Blend", bb_set_channel_src_blend, NULL, NULL},
    {NMO_GUID_INIT(0x2f5a0eb9, 0x27067e93), "Set Channel Dest Blend", bb_set_channel_dest_blend, NULL, NULL},
    {NMO_GUID_INIT(0x2e0a6b92, 0x366a3f9b), "Set Channel Material", bb_set_channel_material, NULL, NULL},
};

nmo_status_t bb_virtools_register_materials(nmo_engine_t *engine)
{
    nmo_status_t status =
        bb_register_blocks(engine, materials_blocks, sizeof(materials_blocks) / sizeof(materials_blocks[0]));
    if (status == NMO_OK) status = bb_virtools_register_material_mapping(engine);
    if (status == NMO_OK) status = bb_virtools_register_material_bitmaps(engine);
    if (status == NMO_OK) status = bb_virtools_register_material_projection(engine);
    return status;
}
