/**
 * @file ckmesh_geometry.c
 * @brief Derived CKMesh bounds and normals.
 */

#include "object/builtin/nmo_mesh_schemas.h"

#include <math.h>
#include <string.h>

void nmo_mesh_update_bounding_volumes(nmo_mesh_state_t *state) {
    if (!state || !state->vertices || state->vertex_count == 0) {
        return;
    }

    float minx = state->vertices[0].position.x;
    float miny = state->vertices[0].position.y;
    float minz = state->vertices[0].position.z;
    float maxx = minx;
    float maxy = miny;
    float maxz = minz;

    for (uint32_t i = 1; i < state->vertex_count; ++i) {
        const nmo_vector_t *pos = &state->vertices[i].position;
        if (pos->x < minx) minx = pos->x;
        if (pos->y < miny) miny = pos->y;
        if (pos->z < minz) minz = pos->z;
        if (pos->x > maxx) maxx = pos->x;
        if (pos->y > maxy) maxy = pos->y;
        if (pos->z > maxz) maxz = pos->z;
    }

    state->local_box_min.x = minx;
    state->local_box_min.y = miny;
    state->local_box_min.z = minz;
    state->local_box_max.x = maxx;
    state->local_box_max.y = maxy;
    state->local_box_max.z = maxz;
    /* RCKMesh::UpdateBoundingVolumes: the center is the mean of the vertex
       positions, not the center of the box. */
    double sum_x = 0.0;
    double sum_y = 0.0;
    double sum_z = 0.0;
    for (uint32_t i = 0; i < state->vertex_count; ++i) {
        sum_x += (double)state->vertices[i].position.x;
        sum_y += (double)state->vertices[i].position.y;
        sum_z += (double)state->vertices[i].position.z;
    }
    state->bary_center.x = (float)(sum_x / (double)state->vertex_count);
    state->bary_center.y = (float)(sum_y / (double)state->vertex_count);
    state->bary_center.z = (float)(sum_z / (double)state->vertex_count);

    double max_dist_sq = 0.0;
    for (uint32_t i = 0; i < state->vertex_count; ++i) {
        const nmo_vector_t *pos = &state->vertices[i].position;
        double dx = (double)pos->x - state->bary_center.x;
        double dy = (double)pos->y - state->bary_center.y;
        double dz = (double)pos->z - state->bary_center.z;
        double dist_sq = dx * dx + dy * dy + dz * dz;
        if (dist_sq > max_dist_sq) {
            max_dist_sq = dist_sq;
        }
    }
    state->radius = (float)sqrt(max_dist_sq);
}

static nmo_vector_t nmo_mesh_face_unit_normal(
    const nmo_vector_t *p0,
    const nmo_vector_t *p1,
    const nmo_vector_t *p2)
{
    const double e1x = (double)p1->x - p0->x;
    const double e1y = (double)p1->y - p0->y;
    const double e1z = (double)p1->z - p0->z;
    const double e2x = (double)p2->x - p0->x;
    const double e2y = (double)p2->y - p0->y;
    const double e2z = (double)p2->z - p0->z;
    const double nx = e1y * e2z - e1z * e2y;
    const double ny = e1z * e2x - e1x * e2z;
    const double nz = e1x * e2y - e1y * e2x;
    const double length = sqrt(nx * nx + ny * ny + nz * nz);
    if (!(length > 0.0) || !isfinite(length)) {
        return (nmo_vector_t){0.0f, 0.0f, 0.0f};
    }
    return (nmo_vector_t){
        (float)(nx / length), (float)(ny / length), (float)(nz / length)};
}

void nmo_mesh_update_face_normals(nmo_mesh_state_t *state) {
    if (!state || !state->faces || state->face_count == 0u) {
        return;
    }
    if (!state->vertices || !state->face_vertex_indices) {
        for (uint32_t face = 0; face < state->face_count; ++face) {
            state->faces[face].normal = (nmo_vector_t){0.0f, 0.0f, 0.0f};
        }
        return;
    }
    for (uint32_t face = 0; face < state->face_count; ++face) {
        const uint16_t *ids = &state->face_vertex_indices[3u * face];
        if (ids[0] >= state->vertex_count || ids[1] >= state->vertex_count ||
            ids[2] >= state->vertex_count) {
            state->faces[face].normal = (nmo_vector_t){0.0f, 0.0f, 0.0f};
            continue;
        }
        state->faces[face].normal = nmo_mesh_face_unit_normal(
            &state->vertices[ids[0]].position,
            &state->vertices[ids[1]].position,
            &state->vertices[ids[2]].position);
    }
}

nmo_status_t nmo_mesh_build_vertex_normals(
    const nmo_mesh_state_t *state,
    nmo_vector_t *out_normals)
{
    if (!state || !out_normals) {
        NMO_RETURN_ERROR(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR,
                         "NULL mesh state or normals output");
    }
    memset(out_normals, 0, sizeof(*out_normals) * state->vertex_count);
    if (!state->vertices || !state->face_vertex_indices) {
        NMO_RETURN_OK();
    }

    for (uint32_t face = 0; face < state->face_count; ++face) {
        const uint16_t *ids = &state->face_vertex_indices[3u * face];
        if (ids[0] >= state->vertex_count || ids[1] >= state->vertex_count ||
            ids[2] >= state->vertex_count) {
            continue;
        }
        const nmo_vector_t face_normal = nmo_mesh_face_unit_normal(
            &state->vertices[ids[0]].position,
            &state->vertices[ids[1]].position,
            &state->vertices[ids[2]].position);
        if (face_normal.x == 0.0f && face_normal.y == 0.0f && face_normal.z == 0.0f) {
            continue;
        }
        for (int corner = 0; corner < 3; ++corner) {
            out_normals[ids[corner]].x += face_normal.x;
            out_normals[ids[corner]].y += face_normal.y;
            out_normals[ids[corner]].z += face_normal.z;
        }
    }

    for (uint32_t i = 0; i < state->vertex_count; ++i) {
        nmo_vector_t *normal = &out_normals[i];
        const double x = normal->x, y = normal->y, z = normal->z;
        const double length = sqrt(x * x + y * y + z * z);
        if (length > 0.0 && isfinite(length)) {
            normal->x = (float)(x / length);
            normal->y = (float)(y / length);
            normal->z = (float)(z / length);
        } else {
            *normal = (nmo_vector_t){0.0f, 0.0f, 0.0f};
        }
    }
    NMO_RETURN_OK();
}
