/** @file entities.c View-relative sprite selection and object transparency. */

#include "../../engine_internal.h"
#include "effects.h"
#include "../context/context.h"
#include "../view/view.h"
#include "../../objects/entity2d/entity2d.h"
#include "../../objects/material/material.h"
#include "../../objects/mesh/mesh.h"
#include "../../objects/sprite3d/sprite3d.h"

#include "engine/sdk/nmo_engine_render_effects.h"

#include "../../motion/animation/animation_character.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"
#include "type/nmo_object_guids.h"

#include <math.h>

int32_t nmo_engine_sprite3d_select_angle(nmo_engine_t *engine, nmo_object_id_t sprite_id, int32_t count, bool mirror)
{
    nmo_sprite3d_state_t *sprite = eng_sprite3d_mut(engine, sprite_id);
    int32_t at = eng_entity_index(engine, sprite_id);
    if (sprite == NULL || at < 0) {
        return 0;
    }
    eng_matrix_t eye;
    eng_render_viewpoint(engine, &eye);
    const float *position = eng_entity_at(engine, at)->world.m[3];
    float angle = (float)(atan2((double)(eye.m[3][2] - position[2]), (double)(eye.m[3][0] - position[0])) +
                          3.1415927);
    sprite->uv_rect = (nmo_rect_t){0.0f, 0.0f, 1.0f, 1.0f};
    int32_t index;
    if (mirror) {
        index = (int32_t)(int64_t)((double)(2 * count - 2) * angle * 0.15915494);
        if (index >= count) {
            sprite->uv_rect = (nmo_rect_t){1.0f, 0.0f, 0.0f, 1.0f};
            index = 2 * count - index - 2;
        }
    } else {
        index = (int32_t)(int64_t)((double)count * angle * 0.15915494);
    }
    return index;
}

/* SetMaterialMode (Make Transparent): the blend factors, blending (and no Z write) unless the
   destination is ZERO or it is plain alpha at 1, and the diffuse alpha */
static void transparent_material(nmo_engine_t *engine, nmo_object_id_t id, int32_t source, int32_t dest,
                                 float alpha)
{
    nmo_material_state_t *material = eng_material_mut(engine, id);
    if (material == NULL) {
        return;
    }
    material->source_blend = source;
    material->dest_blend = dest;
    bool opaque = dest == VXBLEND_ZERO ||
                  (alpha == 1.0f && dest == VXBLEND_INVSRCALPHA && source == VXBLEND_SRCALPHA);
    material->alpha_blend = !opaque;
    material->z_write = opaque;
    material->diffuse.a = alpha;
}

/* The materials of a mesh's groups, each once per group */
static void transparent_mesh(nmo_engine_t *engine, nmo_object_id_t mesh_id, int32_t source, int32_t dest,
                             float alpha)
{
    eng_mesh_handle_t *mesh = eng_mesh_handle(engine, mesh_id);
    nmo_engine_mesh_t desc;
    if (mesh == NULL || !nmo_engine_mesh(engine, mesh_id, &desc)) {
        return;
    }
    eng_mesh_set_flags(engine, mesh_id, VXMESH_FORCETRANSPARENCY, 0); /* CKMesh::SetTransparent */
    if (desc.prelit && desc.vertex_count > 0) {
        uint32_t *colors = eng_mesh_colors_mut(engine, mesh);
        uint32_t a = (uint32_t)(uint8_t)(int64_t)(alpha * 255.0f);
        for (int32_t v = 0; colors != NULL && v < desc.vertex_count; v++) {
            colors[v] = (colors[v] & 0xFFFFFFu) | a << 24;
        }
    }
    mesh->version = eng_mesh_next_version(engine);
    for (int32_t g = 0; g < desc.material_count; g++) {
        transparent_material(engine, nmo_engine_mesh_material(engine, mesh_id, g), source, dest, alpha);
    }
}

/* MakeTransparentFunc: a 2D entity's or 3D sprite's material, a character's body parts, or
   every mesh of a 3D entity */
static void make_transparent(nmo_engine_t *engine, nmo_object_id_t id, int32_t source, int32_t dest,
                             float alpha)
{
    nmo_class_id_t cls = eng_object_class(engine, id);
    if (id == 0) {
        return;
    }
    if (eng_2d(engine, id) != NULL) {
        transparent_material(engine, eng_2d_material(engine, id), source, dest, alpha);
    } else if (cls == NMO_CID_CHARACTER) {
        size_t count = eng_character_bodypart_count(engine, id);
        for (size_t i = 0; i < count; i++) {
            make_transparent(engine, eng_character_bodypart(engine, id, i), source, dest, alpha);
        }
    } else if (eng_sprite3d(engine, id) != NULL) {
        transparent_material(engine, eng_sprite3d_material(engine, id), source, dest, alpha);
    } else {
        const nmo_3dentity_state_t *state = nmo_world_get(engine->world, id, NMO_CID_3DENTITY);
        for (uint32_t m = 0; state != NULL && m < state->mesh_count; m++) {
            transparent_mesh(engine, nmo_world_ref(engine->world, id, &state->mesh_ids[m]), source, dest, alpha);
        }
    }
}

/* MakeTransparentHierarchicalFunc: the children first, 3D or 2D, then the object */
static void make_transparent_hierarchy(nmo_engine_t *engine, nmo_object_id_t id, int32_t source,
                                       int32_t dest, float alpha, int depth)
{
    int32_t at = eng_entity_index(engine, id);
    if (depth < 256 && at >= 0) {
        for (int32_t c = eng_entity_at(engine, at)->first_child; c >= 0;
             c = eng_entity_at(engine, c)->next_sibling) {
            make_transparent_hierarchy(engine, eng_entity_at(engine, c)->id, source, dest, alpha, depth + 1);
        }
    } else if (depth < 256 && eng_2d(engine, id) != NULL) {
        nmo_object_id_t *children = NULL;
        size_t count = eng_2d_children(engine, id, &children);
        for (size_t i = 0; i < count; i++) {
            make_transparent_hierarchy(engine, children[i], source, dest, alpha, depth + 1);
        }
        eng_storage_free(engine->host_allocator, children);
    }
    make_transparent(engine, id, source, dest, alpha);
}

void nmo_engine_object_set_transparency(nmo_engine_t *engine, nmo_object_id_t id, int32_t source,
                                        int32_t dest, float alpha, bool hierarchy)
{
    if (hierarchy) {
        make_transparent_hierarchy(engine, id, source, dest, alpha, 0);
    } else {
        make_transparent(engine, id, source, dest, alpha);
    }
}
