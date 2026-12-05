/** @file mesh_morph.c Interpolating and accumulating live mesh positions. */

#include "mesh_edit.h"
#include "engine/sdk/nmo_engine_mesh_edit.h"

bool nmo_engine_mesh_interpolate(nmo_engine_t *engine, nmo_object_id_t mesh, nmo_object_id_t start,
                                 nmo_object_id_t end, float effect, bool vertex_normals)
{
    eng_mesh_handle_t *copy = engine != NULL ? eng_mesh_handle(engine, mesh) : NULL;
    if (copy == NULL) {
        return false;
    }
    uint32_t count, end_count;
    const nmo_vertex_t *from = eng_mesh_edit_vertices(engine, start, &count);
    const nmo_vertex_t *to = eng_mesh_edit_vertices(engine, end, &end_count);
    if (from == NULL || to == NULL || count != end_count ||
        count != eng_mesh_edit_vertex_count(engine, mesh)) {
        return false;
    }
    for (uint32_t i = 0; i < count; i++) {
        const nmo_vector_t *s = &from[i].position, *e = &to[i].position;
        copy->vertices[i].position = (nmo_vector_t){
            s->x + (e->x - s->x) * effect, s->y + (e->y - s->y) * effect, s->z + (e->z - s->z) * effect};
        if (vertex_normals) {
            const nmo_vector_t *sn = &from[i].normal, *en = &to[i].normal;
            eng_vector_t n = {sn->x + (en->x - sn->x) * effect, sn->y + (en->y - sn->y) * effect,
                              sn->z + (en->z - sn->z) * effect};
            eng_vector_normalize(&n);
            copy->vertices[i].normal = n;
        }
    }
    eng_mesh_vertices_moved(engine, copy, false);
    return true;
}

bool nmo_engine_mesh_read_positions(const nmo_engine_t *engine, nmo_object_id_t mesh, nmo_vector_t *positions,
                                    size_t count)
{
    uint32_t vertices;
    const nmo_vertex_t *source = eng_mesh_edit_vertices(engine, mesh, &vertices);
    if (source == NULL || positions == NULL || count != vertices) {
        return false;
    }
    for (size_t i = 0; i < count; ++i) {
        positions[i] = source[i].position;
    }
    return true;
}

void nmo_engine_mesh_scale_positions(nmo_engine_t *engine, nmo_object_id_t mesh, const nmo_vector_t *base,
                                     size_t count, float weight)
{
    eng_mesh_handle_t *copy = engine != NULL ? eng_mesh_handle(engine, mesh) : NULL;
    if (copy == NULL || count != eng_mesh_edit_vertex_count(engine, mesh) || base == NULL) {
        return;
    }
    for (size_t i = 0; i < count; ++i) {
        copy->vertices[i].position =
            (nmo_vector_t){weight * base[i].x, weight * base[i].y, weight * base[i].z};
    }
    eng_mesh_mark_box_dirty(engine, mesh);
}

void nmo_engine_mesh_accumulate_positions(nmo_engine_t *engine, nmo_object_id_t mesh, nmo_object_id_t source,
                                          const nmo_vector_t *neutral, size_t count, float weight)
{
    if (engine == NULL) {
        return;
    }
    eng_mesh_handle_t *copy = eng_mesh_handle(engine, mesh);
    uint32_t source_count;
    const nmo_vertex_t *other = eng_mesh_edit_vertices(engine, source, &source_count);
    if (copy == NULL || other == NULL || count != source_count ||
        count != eng_mesh_edit_vertex_count(engine, mesh)) {
        return;
    }
    for (size_t i = 0; i < count; ++i) {
        nmo_vector_t value = other[i].position;
        if (neutral != NULL) {
            value.x -= neutral[i].x;
            value.y -= neutral[i].y;
            value.z -= neutral[i].z;
        }
        copy->vertices[i].position.x += weight * value.x;
        copy->vertices[i].position.y += weight * value.y;
        copy->vertices[i].position.z += weight * value.z;
    }
    eng_mesh_mark_box_dirty(engine, mesh);
}
