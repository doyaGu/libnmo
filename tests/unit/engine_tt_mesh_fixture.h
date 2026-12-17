/* Scene and mesh builders shared by TerraTools geometry and rendering tests. */
#ifndef NMO_TEST_ENGINE_TT_MESH_FIXTURE_H
#define NMO_TEST_ENGINE_TT_MESH_FIXTURE_H

#include "engine_tt_fixture.h"

/* An entity of `cid` at the position */
static inline nmo_object_id_t placed(engine_fixture_t *f, int32_t cid, const char *name, float x, float y, float z)
{
    nmo_object_id_t id = fixture_create(f, cid, name);
    nmo_3dentity_state_t *state = id != 0 ? (nmo_3dentity_state_t *)fixture_state(f, id) : NULL;
    if (state == NULL) {
        return 0;
    }
    state->world_matrix[12] = x;
    state->world_matrix[13] = y;
    state->world_matrix[14] = z;
    return id;
}

/* A 3D object, a unit cube (half size 0.5), at the position */
static inline nmo_object_id_t unit_cube(engine_fixture_t *f, const char *name, float x, float y, float z)
{
    nmo_object_id_t object = placed(f, NMO_CID_3DOBJECT, name, x, y, z);
    nmo_object_id_t mesh = fixture_create(f, NMO_CID_MESH, name);
    nmo_mesh_state_t *state = mesh != 0 ? (nmo_mesh_state_t *)fixture_state(f, mesh) : NULL;
    if (object == 0 || state == NULL) {
        return 0;
    }
    state->vertices = (nmo_vertex_t *)nmo_arena_alloc(nmo_document_internal_arena(f->document), 8u * sizeof(nmo_vertex_t),
                                                      _Alignof(nmo_vertex_t));
    if (state->vertices == NULL) {
        return 0;
    }
    memset(state->vertices, 0, 8u * sizeof(nmo_vertex_t));
    for (int i = 0; i < 8; i++) {
        state->vertices[i].position =
            (nmo_vector_t){(i & 1) ? 0.5f : -0.5f, (i & 2) ? 0.5f : -0.5f, (i & 4) ? 0.5f : -0.5f};
    }
    state->vertex_count = 8;
    nmo_mesh_update_bounding_volumes(state);
    ((nmo_3dentity_state_t *)fixture_state(f, object))->current_mesh = nmo_ref_from_id(mesh);
    return object;
}

/* A 3D object at the origin with a mesh of `side` x `side` vertices one apart in XZ (rows along Z),
   UVs from 0 to 1, two faces a square; its mesh in `mesh_out` */
static inline nmo_object_id_t grid_object(engine_fixture_t *f, const char *name, int side, nmo_object_id_t *mesh_out)
{
    nmo_object_id_t object = placed(f, NMO_CID_3DOBJECT, name, 0.0f, 0.0f, 0.0f);
    nmo_object_id_t mesh = fixture_create(f, NMO_CID_MESH, name);
    nmo_mesh_state_t *state = mesh != 0 ? (nmo_mesh_state_t *)fixture_state(f, mesh) : NULL;
    if (object == 0 || state == NULL) {
        return 0;
    }
    nmo_arena_t *arena = nmo_document_internal_arena(f->document);
    uint32_t count = (uint32_t)(side * side), faces = (uint32_t)(2 * (side - 1) * (side - 1));
    state->vertices = (nmo_vertex_t *)nmo_arena_alloc(arena, count * sizeof(nmo_vertex_t), _Alignof(nmo_vertex_t));
    state->faces = (nmo_face_t *)nmo_arena_alloc(arena, faces * sizeof(nmo_face_t), _Alignof(nmo_face_t));
    state->face_vertex_indices = (uint16_t *)nmo_arena_alloc(arena, faces * 3 * sizeof(uint16_t), _Alignof(uint16_t));
    if (state->vertices == NULL || state->faces == NULL || state->face_vertex_indices == NULL) {
        return 0;
    }
    memset(state->vertices, 0, count * sizeof(nmo_vertex_t));
    memset(state->faces, 0, faces * sizeof(nmo_face_t));
    for (int r = 0; r < side; r++) {
        for (int c = 0; c < side; c++) {
            nmo_vertex_t *v = &state->vertices[r * side + c];
            v->position = (nmo_vector_t){(float)c, 0.0f, (float)r};
            v->normal = (nmo_vector_t){0.0f, 1.0f, 0.0f};
            v->uv = (nmo_vector2_t){(float)c / (float)(side - 1), (float)r / (float)(side - 1)};
        }
    }
    uint32_t k = 0;
    for (int r = 0; r + 1 < side; r++) {
        for (int c = 0; c + 1 < side; c++) {
            const uint16_t a = (uint16_t)(r * side + c), b = (uint16_t)(a + 1), d = (uint16_t)(a + side);
            const uint16_t e = (uint16_t)(d + 1);
            const uint16_t quad[6] = {a, d, b, b, d, e};
            memcpy(&state->face_vertex_indices[k * 3], quad, sizeof(quad));
            state->faces[k].normal = state->faces[k + 1].normal = (nmo_vector_t){0.0f, 1.0f, 0.0f};
            k += 2;
        }
    }
    state->vertex_count = count;
    state->face_count = faces;
    nmo_mesh_update_bounding_volumes(state);
    ((nmo_3dentity_state_t *)fixture_state(f, object))->current_mesh = nmo_ref_from_id(mesh);
    *mesh_out = mesh;
    return object;
}

/* The UV of vertex `v` in channel `channel` (-1 the mesh's own) as the engine has it now */
static inline nmo_vector2_t mesh_uv(engine_fixture_t *f, nmo_object_id_t mesh, int channel, int v)
{
    nmo_engine_mesh_t out;
    nmo_vector2_t none = {NAN, NAN};
    if (!nmo_engine_mesh(f->engine, mesh, &out) || v >= out.vertex_count) {
        return none;
    }
    if (channel < 0) {
        return out.vertices[v].uv;
    }
    if (channel >= out.channel_count || out.channels[channel].uvs == NULL) {
        return none;
    }
    return (nmo_vector2_t){out.channels[channel].uvs[2 * v], out.channels[channel].uvs[2 * v + 1]};
}

#endif
