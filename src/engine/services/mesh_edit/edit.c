/** @file mesh_edit.c Runtime entity meshes and individual vertex and face edits. */

#include "mesh_edit.h"

#include "engine/sdk/nmo_engine_mesh_edit.h"
#include "object/builtin/nmo_patchmesh_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"
#include "type/nmo_object_guids.h"

#include <math.h>
#include <string.h>

nmo_mesh_state_t *eng_mesh_edit_state(const nmo_engine_t *engine, nmo_object_id_t mesh)
{
    return engine != NULL ? (nmo_mesh_state_t *)nmo_world_get_mut(engine->world, mesh, NMO_CID_MESH) : NULL;
}

const nmo_vertex_t *eng_mesh_edit_vertices(const nmo_engine_t *engine, nmo_object_id_t mesh, uint32_t *count)
{
    const nmo_mesh_state_t *state = eng_mesh_edit_state(engine, mesh);
    *count = state != NULL ? state->vertex_count : 0;
    return state != NULL ? state->vertices : NULL;
}

uint32_t eng_mesh_edit_vertex_count(const nmo_engine_t *engine, nmo_object_id_t mesh)
{
    const nmo_mesh_state_t *state = eng_mesh_edit_state(engine, mesh);
    return state != NULL ? state->vertex_count : 0;
}

bool nmo_engine_mesh_has_positions(const nmo_engine_t *engine, nmo_object_id_t mesh)
{
    uint32_t count;
    return engine != NULL && eng_mesh_edit_vertices(engine, mesh, &count) != NULL;
}

bool nmo_engine_mesh_is_prelit(const nmo_engine_t *engine, nmo_object_id_t mesh)
{
    return engine != NULL && eng_mesh_edit_state(engine, mesh) != NULL && eng_mesh_prelit(engine, mesh);
}

void nmo_engine_entity_select_mesh(nmo_engine_t *engine, nmo_object_id_t entity, nmo_object_id_t mesh,
                                   bool add)
{
    if (engine == NULL || nmo_engine_entity_mesh_id(engine, entity) == mesh) {
        return;
    }
    if (eng_entity_set_current_mesh(engine, entity, mesh) && mesh != 0 && add) {
        eng_entity_add_mesh(engine, entity, mesh);
    }
}

bool nmo_engine_entity_add_mesh(nmo_engine_t *engine, nmo_object_id_t entity, nmo_object_id_t mesh)
{
    return engine != NULL && eng_entity_add_mesh(engine, entity, mesh);
}

bool nmo_engine_entity_remove_mesh(nmo_engine_t *engine, nmo_object_id_t entity, nmo_object_id_t mesh)
{
    return engine != NULL && eng_entity_remove_mesh(engine, entity, mesh);
}

void nmo_engine_entity_hide(nmo_engine_t *engine, nmo_object_id_t entity)
{
    if (engine != NULL) {
        eng_show(engine, entity, 0);
    }
}

bool nmo_engine_entity_change_referential(nmo_engine_t *engine, nmo_object_id_t id, nmo_object_id_t reference)
{
    if (engine == NULL) {
        return false;
    }
    int32_t index = eng_entity_index(engine, id);
    if (index < 0) {
        return false;
    }
    int32_t ref = eng_entity_index(engine, reference);
    eng_entity_t *entity = eng_entity_at(engine, index);
    eng_matrix_t change, inverse = {{{0.0f}}};
    if (ref >= 0) {
        nmo_matrix_inverse_affine(&inverse, &eng_entity_at(engine, ref)->world);
    }
    if (entity->moveable_flags & VX_MOVEABLE_WORLDALIGNED) {
        if (ref < 0) {
            return true;
        }
        change = inverse;
    } else if (ref >= 0) {
        eng_matrix_multiply(&change, &inverse, &entity->world);
    } else {
        change = entity->world;
    }
    int32_t meshes = eng_entity_mesh_count(engine, id);
    for (int32_t i = 0; i < meshes; i++) {
        nmo_object_id_t mesh = eng_entity_mesh_at(engine, id, i);
        eng_mesh_handle_t *copy =
            eng_mesh_edit_state(engine, mesh) != NULL ? eng_mesh_handle(engine, mesh) : NULL;
        uint32_t count = copy != NULL ? eng_mesh_edit_vertex_count(engine, copy->mesh) : 0;
        for (uint32_t v = 0; v < count; v++) {
            eng_vector_t p = copy->vertices[v].position, moved;
            eng_vector_transform(&moved, &change, &p);
            copy->vertices[v].position = moved;
        }
        if (copy != NULL && !eng_mesh_prelit(engine, copy->mesh)) {
            for (uint32_t v = 0; v < count; v++) {
                const nmo_vector_t *n = &copy->vertices[v].normal;
                eng_vector_t normal = {n->x, n->y, n->z}, turned;
                eng_vector_rotate(&turned, &change, &normal);
                eng_vector_normalize(&turned);
                copy->vertices[v].normal = (nmo_vector_t){turned.x, turned.y, turned.z};
            }
            eng_mesh_build_face_normals(engine, copy);
        }
        if (copy != NULL) {
            eng_mesh_vertices_moved(engine, copy, false);
        }
    }
    eng_matrix_t world;
    if (ref >= 0) {
        world = eng_entity_at(engine, ref)->world;
    } else {
        eng_matrix_identity(&world);
    }
    eng_entity_set_world_matrix(engine, index, &world, true);
    entity = eng_entity_at(engine, index);
    if (ref >= 0) {
        entity->moveable_flags &= ~(uint32_t)VX_MOVEABLE_WORLDALIGNED;
    } else {
        entity->moveable_flags |= VX_MOVEABLE_WORLDALIGNED;
    }
    return true;
}

void nmo_engine_mesh_invert_winding(nmo_engine_t *engine, nmo_object_id_t mesh)
{
    nmo_mesh_state_t *state = eng_mesh_edit_state(engine, mesh);
    eng_mesh_handle_t *copy = state != NULL ? eng_mesh_handle(engine, mesh) : NULL;
    if (copy == NULL) {
        return;
    }
    for (uint32_t f = 0; state->face_vertex_indices != NULL && f < state->face_count; f++) {
        uint16_t *k = &state->face_vertex_indices[3u * f];
        uint16_t second = k[1];
        k[1] = k[2];
        k[2] = second;
    }
    eng_mesh_vertices_moved(engine, copy, true);
}

void nmo_engine_mesh_set_face_material(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t face,
                                       nmo_object_id_t material)
{
    if (engine != NULL) {
        eng_mesh_set_face_material(engine, mesh, face, material);
    }
}

void nmo_engine_mesh_set_face_vertices(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t face,
                                       const nmo_vector_t *v)
{
    nmo_mesh_state_t *state = eng_mesh_edit_state(engine, mesh);
    eng_mesh_handle_t *copy = state != NULL ? eng_mesh_handle(engine, mesh) : NULL;
    if (copy == NULL || v == NULL) {
        return;
    }
    if (face >= 0 && (uint32_t)face < state->face_count && state->face_vertex_indices != NULL) {
        uint16_t *k = &state->face_vertex_indices[3u * (uint32_t)face];
        k[0] = (uint16_t)(int32_t)v->x;
        k[1] = (uint16_t)(int32_t)v->y;
        k[2] = (uint16_t)(int32_t)v->z;
    }
    eng_mesh_vertices_moved(engine, copy, false);
}

static nmo_vertex_t *vertex_at(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t vertex)
{
    if (vertex < 0 || (uint32_t)vertex >= eng_mesh_edit_vertex_count(engine, mesh)) {
        return NULL;
    }
    eng_mesh_handle_t *copy = eng_mesh_handle(engine, mesh);
    return copy != NULL && copy->vertices != NULL ? &copy->vertices[vertex] : NULL;
}

void nmo_engine_mesh_set_vertex_position(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t vertex,
                                         const nmo_vector_t *position)
{
    nmo_vertex_t *value = vertex_at(engine, mesh, vertex);
    if (value != NULL && position != NULL) {
        value->position = *position;
        eng_mesh_mark_box_dirty(engine, mesh);
    }
}

void nmo_engine_mesh_set_vertex_normal(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t vertex,
                                       const nmo_vector_t *normal)
{
    nmo_vertex_t *value = vertex_at(engine, mesh, vertex);
    if (value != NULL && normal != NULL) {
        value->normal = *normal;
    }
}

void nmo_engine_mesh_set_vertex_color(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t vertex,
                                      uint32_t argb, bool specular)
{
    if (vertex < 0 || (uint32_t)vertex >= eng_mesh_edit_vertex_count(engine, mesh)) {
        return;
    }
    eng_mesh_handle_t *copy = eng_mesh_handle(engine, mesh);
    if (copy == NULL) {
        return;
    }
    uint32_t *colors = specular ? eng_mesh_speculars_mut(engine, copy) : eng_mesh_colors_mut(engine, copy);
    if (colors != NULL) {
        colors[vertex] = argb;
    }
}

void nmo_engine_mesh_set_vertex_uv(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t vertex,
                                   int32_t channel, const nmo_vector2_t *uv)
{
    eng_mesh_handle_t *copy = engine != NULL ? eng_mesh_handle(engine, mesh) : NULL;
    if (copy == NULL || uv == NULL || vertex < 0) {
        return;
    }
    size_t stride;
    int32_t count;
    float *uvs = eng_mesh_uvs(engine, copy, channel, &stride, &count);
    if (uvs != NULL && vertex < count) {
        float *at = (float *)((uint8_t *)uvs + (size_t)vertex * stride);
        at[0] = uv->x;
        at[1] = uv->y;
    }
}

void nmo_engine_mesh_vertex_attributes_changed(nmo_engine_t *engine, nmo_object_id_t mesh)
{
    eng_mesh_handle_t *copy = engine != NULL ? eng_mesh_handle(engine, mesh) : NULL;
    if (copy != NULL) {
        copy->version = eng_mesh_next_version(engine);
    }
}

void nmo_engine_mesh_positions_changed(nmo_engine_t *engine, nmo_object_id_t mesh, bool normals)
{
    eng_mesh_handle_t *copy = engine != NULL ? eng_mesh_handle(engine, mesh) : NULL;
    if (copy != NULL) {
        eng_mesh_vertices_moved(engine, copy, normals);
    }
}

void nmo_engine_mesh_reset_positions(nmo_engine_t *engine, nmo_object_id_t mesh)
{
    if (engine == NULL || !eng_in_scene(engine, mesh)) {
        return;
    }
    eng_mesh_handle_t *copy = eng_mesh_handle(engine, mesh);
    if (copy != NULL) {
        eng_mesh_reset_vertices(engine, copy);
    }
}

void nmo_engine_mesh_restore_positions(nmo_engine_t *engine, nmo_object_id_t mesh, const void *data,
                                       size_t size)
{
    if (engine == NULL || data == NULL) {
        return;
    }
    eng_mesh_handle_t *copy = eng_mesh_handle(engine, mesh);
    if (copy == NULL) {
        return;
    }
    uint32_t count = eng_mesh_edit_vertex_count(engine, mesh);
    if (count != 0 && size >= sizeof(nmo_vector_t)) {
        eng_mesh_mark_box_dirty(engine, mesh);
    }
    for (uint32_t i = 0; i < count && i < size / sizeof(nmo_vector_t); ++i) {
        memcpy(&copy->vertices[i].position, (const uint8_t *)data + (size_t)i * sizeof(nmo_vector_t),
               sizeof(nmo_vector_t));
    }
}

bool nmo_engine_mesh_position_box(nmo_engine_t *engine, nmo_object_id_t mesh, nmo_box_t *out)
{
    eng_mesh_handle_t *copy = engine != NULL ? eng_mesh_handle(engine, mesh) : NULL;
    if (copy == NULL || out == NULL) {
        return false;
    }
    uint32_t count = eng_mesh_edit_vertex_count(engine, copy->mesh);
    nmo_box_t box = {0};
    for (uint32_t v = 0; v < count; v++) {
        const nmo_vector_t *p = &copy->vertices[v].position;
        if (v == 0) {
            box.max = box.min = (eng_vector_t){p->x, p->y, p->z};
            continue;
        }
        box.min.x = fminf(box.min.x, p->x), box.min.y = fminf(box.min.y, p->y),
        box.min.z = fminf(box.min.z, p->z);
        box.max.x = fmaxf(box.max.x, p->x), box.max.y = fmaxf(box.max.y, p->y),
        box.max.z = fmaxf(box.max.z, p->z);
    }
    *out = box;
    return true;
}

nmo_object_id_t nmo_engine_mesh_create(nmo_engine_t *engine, const char *name,
                                       const nmo_engine_mesh_vertex_init_t *vertices,
                                       int32_t vertex_count,
                                       const nmo_engine_mesh_face_init_t *faces,
                                       int32_t face_count, bool has_colors, bool has_specular,
                                       bool prelit)
{
    if (engine == NULL || vertex_count < 0 || face_count < 0) {
        return 0;
    }
    nmo_mesh_state_t *state = NULL;
    nmo_object_id_t mesh = eng_create_mesh(engine, name, vertex_count, face_count, &state);
    if (mesh == 0) {
        return 0;
    }
    if (vertices != NULL && state->vertices != NULL) {
        for (int32_t i = 0; i < vertex_count; i++) {
            state->vertices[i].position = vertices[i].position;
            state->vertices[i].normal = vertices[i].normal;
            state->vertices[i].uv = vertices[i].uv;
            if (has_colors && state->vertex_colors != NULL) {
                state->vertex_colors[i] = vertices[i].color;
            }
            if (has_specular && state->vertex_specular != NULL) {
                state->vertex_specular[i] = vertices[i].specular;
            }
        }
    }
    if (faces != NULL && state->faces != NULL && state->face_vertex_indices != NULL) {
        for (int32_t f = 0; f < face_count; f++) {
            state->faces[f].normal = faces[f].normal;
            state->face_vertex_indices[3 * f] = faces[f].vertices[0];
            state->face_vertex_indices[3 * f + 1] = faces[f].vertices[1];
            state->face_vertex_indices[3 * f + 2] = faces[f].vertices[2];
        }
    }
    if (prelit) {
        state->flags |= VXMESH_PRELITMODE;
    }
    nmo_mesh_update_bounding_volumes(state);
    return mesh;
}

bool nmo_engine_mesh_set_vertex_count(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t count)
{
    return engine != NULL && eng_mesh_set_vertex_count(engine, mesh, count);
}

bool nmo_engine_mesh_set_face_count(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t count)
{
    return engine != NULL && eng_mesh_set_face_count(engine, mesh, count);
}

nmo_object_id_t nmo_engine_mesh_duplicate(nmo_engine_t *engine, nmo_object_id_t owner, nmo_object_id_t mesh,
                                          const char *name)
{
    return engine != NULL ? eng_mesh_duplicate(engine, owner, mesh, name) : 0;
}

bool nmo_engine_mesh_dissociate_faces(nmo_engine_t *engine, nmo_object_id_t mesh)
{
    return engine != NULL && eng_mesh_dissociate_faces(engine, mesh);
}

bool nmo_engine_mesh_sphere(nmo_engine_t *engine, nmo_object_id_t mesh, nmo_vector_t *center, float *radius)
{
    return engine != NULL && center != NULL && radius != NULL &&
           eng_mesh_sphere(engine, mesh, center, radius);
}

static nmo_patchmesh_state_t *patch_state(const nmo_engine_t *engine, nmo_object_id_t mesh)
{
    nmo_world_row_t row;
    return engine != NULL && mesh != 0 && nmo_world_resolve(engine->world, mesh, &row) &&
                   row.class_id == NMO_CID_PATCHMESH
               ? nmo_world_get_mut(engine->world, mesh, NMO_CID_PATCHMESH)
               : NULL;
}

bool nmo_engine_patch_mesh_has_steps(const nmo_engine_t *engine, nmo_object_id_t mesh)
{
    return patch_state(engine, mesh) != NULL;
}

void nmo_engine_patch_mesh_set_steps(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t steps)
{
    nmo_patchmesh_state_t *patch = patch_state(engine, mesh);
    if (patch != NULL) {
        patch->iteration_count = steps;
    }
}

void nmo_engine_mesh_set_progressive_option(nmo_engine_t *engine, nmo_object_id_t mesh,
                                            nmo_engine_progressive_mesh_option_t option, int32_t value)
{
    nmo_mesh_state_t *state = eng_mesh_edit_state(engine, mesh);
    if (state == NULL) {
        return;
    }
    switch (option) {
    case NMO_ENGINE_PROGRESSIVE_MESH_ENABLED:
        state->has_progressive_mesh = value != 0;
        break;
    case NMO_ENGINE_PROGRESSIVE_MESH_MORPH:
        state->pm_morph_enabled = value != 0;
        break;
    case NMO_ENGINE_PROGRESSIVE_MESH_STEP:
        state->pm_morph_step = value;
        break;
    }
}
