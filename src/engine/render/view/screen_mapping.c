/** @file screen_mapping.c Draw meshes with screen-space texture coordinates. */

#include "../../engine_internal.h"
#include "view.h"
#include "../context/context.h"
#include "../../objects/mesh/mesh.h"
#include "../../objects/material/material.h"

#include "engine/sdk/nmo_engine_mesh.h"

#include <math.h>
#include <stdlib.h>

/* CKMesh::GetMaterialCount, up to 2: the materials its faces use once CreateRenderGroups regrouped
   them (group 0, the faces without one, left out); `first` GetMaterial(0) */
static int32_t mesh_materials(nmo_engine_t *engine, nmo_object_id_t mesh_id, const nmo_engine_mesh_t *mesh,
                              nmo_object_id_t *first)
{
    int32_t count = 0;
    nmo_object_id_t one = 0;
    for (int32_t f = 0; f < mesh->face_count && count < 2; f++) {
        int32_t group = mesh->faces != NULL ? (int32_t)mesh->faces[f].material_group_idx : 0;
        nmo_object_id_t material = nmo_engine_mesh_material(engine, mesh_id, group);
        if (material != 0 && one == 0) {
            one = material;
            count = 1;
        } else if (material != 0 && material != one) {
            count = 2;
        }
    }
    if (first != NULL) {
        *first = one;
    }
    return count;
}

bool nmo_engine_mesh_has_single_material(nmo_engine_t *engine, nmo_object_id_t mesh_id)
{
    nmo_engine_mesh_t mesh;
    return nmo_engine_mesh(engine, mesh_id, &mesh) && mesh_materials(engine, mesh_id, &mesh, NULL) == 1;
}

void nmo_engine_draw_screen_mapped_mesh(nmo_engine_t *engine, nmo_object_id_t entity, const nmo_rect_t *rect,
                                        float rotation)
{
    if (engine == NULL || rect == NULL) return;
    int32_t index = eng_entity_index(engine, entity);
    nmo_object_id_t mesh_id = nmo_engine_entity_mesh_id(engine, entity);
    nmo_engine_mesh_t mesh;
    if (index < 0 || mesh_id == 0 || !nmo_engine_mesh(engine, mesh_id, &mesh) || mesh.vertices == NULL ||
        mesh.indices == NULL)
        return;
    int32_t viewport[4];
    eng_render_viewport(engine, viewport);
    /* VxRect::TransformFromHomogeneous: Screen UVs over the view rect */
    float left = (float)viewport[0] + rect->left * (float)viewport[2];
    float top = (float)viewport[1] + rect->top * (float)viewport[3];
    float right = (float)viewport[0] + rect->right * (float)viewport[2];
    float bottom = (float)viewport[1] + rect->bottom * (float)viewport[3];
    float inv_w = 1.0f / (right - left), inv_h = 1.0f / (bottom - top);
    bool turned = !(fabsf(rotation) <= 1.1920929e-07f);
    float c = cosf(rotation), sn = sinf(rotation);
    const eng_matrix_t *world = &eng_entity_at(engine, index)->world;
    eng_vector_t *screen = (eng_vector_t *)nmo_alloc(
        engine->host_allocator, (size_t)mesh.vertex_count * sizeof(*screen), _Alignof(eng_vector_t));
    if (screen == NULL) {
        return;
    }
    for (int32_t v = 0; v < mesh.vertex_count; v++) {
        const nmo_vector_t *p = &mesh.vertices[v].position;
        eng_vector_t local = {p->x, p->y, p->z}, at;
        eng_vector_transform(&at, world, &local);
        eng_render_project(engine, &at, &screen[v]);
    }
    int32_t first = (int32_t)eng_render_vertex_count(engine);
    for (int32_t i = 0; i < mesh.face_count * 3; i++) {
        uint16_t at = mesh.indices[i];
        nmo_engine_vertex_t *vertex = NULL;
        if (at >= mesh.vertex_count || !((vertex = eng_render_push_vertex(engine)) != NULL)) {
            continue;
        }
        const eng_vector_t *p = &screen[at];
        float u, w;
        if (turned) {
            float u0 = (p->x - left) * inv_w - 0.5f, w0 = (p->y - bottom) * inv_h - 0.5f;
            u = sn * w0 + u0 * c + 0.5f;
            w = w0 * c - u0 * sn + 0.5f;
        } else {
            u = (p->x - left) * inv_w;
            w = (p->y - top) * inv_h;
        }
        *vertex = (nmo_engine_vertex_t){p->x, p->y, p->z, u, w, 0xFFFFFFFFu, 0.0f, 0.0f, 0.0f};
    }
    nmo_free(engine->host_allocator, screen);
    int32_t count = (int32_t)eng_render_vertex_count(engine) - first;
    nmo_engine_draw_t *draw = count > 0 ? eng_render_push(engine) : NULL;
    if (draw == NULL) {
        return;
    }
    draw->kind = NMO_ENGINE_DRAW_PRIMITIVE;
    draw->object = entity;
    draw->first_vertex = first;
    draw->vertex_count = count;
    draw->world[0] = draw->world[5] = draw->world[10] = draw->world[15] = 1.0f;
    mesh_materials(engine, mesh_id, &mesh, &draw->material); /* GetMaterial(0) */
    draw->screen = true;
}
