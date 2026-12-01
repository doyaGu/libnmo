/** @file mesh_material.c Runtime mesh colors and material channels. */

#include "../../engine_internal.h"

#include "engine/nmo_engine_mesh.h"
#include "object/nmo_class_ids.h"

bool nmo_engine_mesh_prepare(nmo_engine_t *engine, nmo_object_id_t mesh)
{
    return engine != NULL && mesh != 0 && eng_mesh_copy(engine, mesh) != NULL;
}

bool nmo_engine_entity_set_prelit_colors(nmo_engine_t *engine, nmo_object_id_t entity, uint32_t diffuse,
                                         uint32_t specular)
{
    if (engine == NULL || entity == 0) return false;
    if (nmo_world_class(engine->world, entity) == NMO_CID_SPRITE3D && eng_sprite3d(engine, entity) != NULL) {
        nmo_color_t color, highlight;
        nmo_color_from_argb32_vx(diffuse, &color);
        nmo_color_from_argb32_vx(specular, &highlight);
        nmo_engine_material_set_colors(engine, eng_sprite3d_material(engine, entity), &color, &highlight);
    } else {
        eng_mesh_copy_t *mesh = eng_mesh_copy(engine, nmo_engine_entity_mesh_id(engine, entity));
        if (mesh == NULL) return false;
        uint32_t *colors = eng_mesh_copy_colors(engine, mesh);
        uint32_t *speculars = eng_mesh_copy_speculars(engine, mesh);
        nmo_engine_mesh_t desc;
        int32_t count = nmo_engine_mesh(engine, mesh->mesh, &desc) ? desc.vertex_count : 0;
        for (int32_t v = 0; colors != NULL && speculars != NULL && v < count; ++v) {
            colors[v] = diffuse;
            speculars[v] = specular;
        }
        eng_mesh_set_flags(engine, mesh->mesh, VXMESH_PRELITMODE, 0);
        mesh->version = eng_mesh_next_version(engine);
    }
    return true;
}

void nmo_engine_mesh_set_material(nmo_engine_t *engine, nmo_object_id_t mesh, nmo_object_id_t replaced,
                                  nmo_object_id_t material)
{
    if (engine == NULL) return;
    if (replaced != 0)
        eng_mesh_replace_material(engine, mesh, replaced, material);
    else
        eng_mesh_apply_material(engine, mesh, material);
}

bool nmo_engine_mesh_set_lighting_mode(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t mode)
{
    return engine != NULL && eng_mesh_set_lit_mode(engine, mesh, mode);
}

void nmo_engine_mesh_set_flag(nmo_engine_t *engine, nmo_object_id_t mesh, uint32_t flag, bool enabled)
{
    eng_mesh_copy_t *copy = engine != NULL ? eng_mesh_copy(engine, mesh) : NULL;
    if (copy == NULL) return;
    eng_mesh_set_flags(engine, mesh, enabled ? flag : 0u, enabled ? 0u : flag);
    copy->version = eng_mesh_next_version(engine);
}

static nmo_engine_channel_t *channel_at(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t channel)
{
    eng_mesh_copy_t *copy = engine != NULL && channel >= 0 ? eng_mesh_copy(engine, mesh) : NULL;
    return copy != NULL && (size_t)channel < copy->channels.count ? &copy->channels.data[channel] : NULL;
}

bool nmo_engine_mesh_has_channel(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t channel)
{
    return channel_at(engine, mesh, channel) != NULL;
}

int32_t nmo_engine_mesh_add_material_channel(nmo_engine_t *engine, nmo_object_id_t mesh,
                                             nmo_object_id_t material)
{
    eng_mesh_copy_t *copy = engine != NULL && material != 0 ? eng_mesh_copy(engine, mesh) : NULL;
    if (copy == NULL) return -1;
    int32_t channel = eng_mesh_channel(copy, material);
    if (channel >= 0 || copy->channels.count >= 16) return channel;
    nmo_engine_mesh_t desc;
    if (!nmo_engine_mesh(engine, mesh, &desc) || (channel = eng_mesh_add_channel(copy, material)) < 0)
        return -1;
    float *uvs = desc.vertex_count > 0 ? eng_mesh_alloc_uvs(copy, (size_t)desc.vertex_count) : NULL;
    for (int32_t v = 0; uvs != NULL && v < desc.vertex_count; ++v) {
        uvs[v * 2] = copy->vertices[v].uv.x;
        uvs[v * 2 + 1] = copy->vertices[v].uv.y;
    }
    copy->channels.data[channel].uvs = uvs;
    return channel;
}

void nmo_engine_mesh_remove_material_channel(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t channel,
                                             nmo_object_id_t material)
{
    eng_mesh_copy_t *copy = engine != NULL ? eng_mesh_copy(engine, mesh) : NULL;
    if (copy == NULL) return;
    if (channel >= 0) {
        eng_mesh_remove_channel(copy, channel);
        return;
    }
    for (size_t i = 0; material != 0 && i < copy->channels.count;) {
        if (copy->channels.data[i].material == material)
            eng_mesh_remove_channel(copy, (int32_t)i);
        else
            ++i;
    }
}

void nmo_engine_mesh_set_channel_active(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t channel,
                                        bool active)
{
    nmo_engine_channel_t *entry = channel_at(engine, mesh, channel);
    if (entry != NULL) entry->active = active;
}

void nmo_engine_mesh_set_channel_blend(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t channel,
                                       bool source, int32_t blend)
{
    nmo_engine_channel_t *entry = channel_at(engine, mesh, channel);
    if (entry != NULL) *(source ? &entry->source_blend : &entry->dest_blend) = blend;
}

void nmo_engine_mesh_set_channel_material(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t channel,
                                          nmo_object_id_t material)
{
    nmo_engine_channel_t *entry = channel_at(engine, mesh, channel);
    if (entry != NULL) entry->material = material;
}

void nmo_engine_mesh_channels_changed(nmo_engine_t *engine, nmo_object_id_t mesh)
{
    eng_mesh_copy_t *copy = engine != NULL ? eng_mesh_copy(engine, mesh) : NULL;
    if (copy != NULL) copy->version = eng_mesh_next_version(engine);
}
