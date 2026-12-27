/**
 * @file raycast.c
 * @brief Ray-box and ray-entity mesh intersection queries.
 */

#include "transform_internal.h"

/* VxIntersect::RayBox: the half-line from `origin` along `dir` meets the box. */
bool eng_ray_box(const eng_vector_t *origin, const eng_vector_t *dir, const eng_vector_t *min,
                 const eng_vector_t *max)
{
    const float o[3] = {origin->x, origin->y, origin->z}, d[3] = {dir->x, dir->y, dir->z};
    const float lo[3] = {min->x, min->y, min->z}, hi[3] = {max->x, max->y, max->z};
    double near_t = 0.0, far_t = 1.7976931348623157e308;
    for (int k = 0; k < 3; k++) {
        if (d[k] == 0.0f) {
            if (o[k] < lo[k] || o[k] > hi[k]) {
                return false;
            }
            continue;
        }
        double a = ((double)lo[k] - o[k]) / d[k], b = ((double)hi[k] - o[k]) / d[k];
        double first = a < b ? a : b, last = a < b ? b : a;
        if (first > near_t) {
            near_t = first;
        }
        if (last < far_t) {
            far_t = last;
        }
    }
    return near_t <= far_t;
}

int eng_point_in_face(const float *p, const float *a, const float *b, const float *c,
                      const nmo_vector_t *n, int *i1, int *i2)
{
    float largest = fabsf(n->x);
    *i1 = 1;
    *i2 = 2;
    if (largest < fabsf(n->y)) {
        *i1 = 0;
        *i2 = 2;
        largest = fabsf(n->y);
    }
    if (largest < fabsf(n->z)) {
        *i1 = 0;
        *i2 = 1;
    }
    const int u = *i1, v = *i2;
    const float *vertices[3] = {a, b, c};
    bool positive = false, negative = false;
    for (int edge = 0; edge < 3; edge++) {
        const float *s = vertices[edge], *e = vertices[(edge + 1) % 3];
        double side = ((double)p[u] - s[u]) * ((double)e[v] - s[v]) -
                      ((double)p[v] - s[v]) * ((double)e[u] - s[u]);
        positive = positive || side > 0.0;
        negative = negative || side < 0.0;
        if (positive && negative) {
            return 0;
        }
    }
    if (positive) {
        return 2;
    }
    if (negative) {
        return 1;
    }
    /* collinear: inside the projected extent */
    for (int k = 0; k < 2; k++) {
        int axis = k == 0 ? u : v;
        float lo = fminf(a[axis], fminf(b[axis], c[axis])), hi = fmaxf(a[axis], fmaxf(b[axis], c[axis]));
        if (p[axis] < lo || p[axis] > hi) {
            return 0;
        }
    }
    return 2;
}

/* Whether the material of a material group of `mesh` is two-sided (CKMaterial::IsTwoSided) */
static bool eng_group_two_sided(nmo_engine_t *engine, const nmo_mesh_state_t *mesh, uint32_t group)
{
    if (group >= mesh->material_group_count) {
        return false;
    }
    nmo_world_row_t material_row;
    nmo_world_resolve(engine->world, nmo_ref_runtime_id(&mesh->material_groups[group].material),
                      &material_row);
    if (material_row.class_id != NMO_CID_MATERIAL) {
        return false;
    }
    const nmo_material_state_t *state = nmo_world_row_get(&material_row, NMO_CID_MATERIAL);
    return state != NULL && state->two_sided;
}

bool eng_entity_floor_height(nmo_engine_t *engine, int32_t index, const eng_vector_t *position,
    bool box, bool first, float *height)
{
    nmo_mesh_state_t runtime;
    const nmo_mesh_state_t *mesh = eng_entity_mesh(engine,index,NULL,&runtime);
    if (mesh == NULL || mesh->vertex_count == 0 || mesh->vertices == NULL || mesh->face_count == 0) return false;
    eng_vector_t min, max;
    if (!eng_entity_world_box(engine, index, &min, &max)) return false;
    if (position->x < min.x || position->x > max.x || position->z < min.z || position->z > max.z) return false;
    eng_vector_t origin, direction, up = {0,1,0};
    eng_entity_inverse_transform(engine,index,&origin,position,-1);
    eng_entity_transform_vector(engine,index,&direction,&up,-1,true);
    double best = 1e100;
    bool found = false;
    if (box) {
        eng_entity_local_box(engine,index,&min,&max);
        const float o[] = {origin.x,origin.y,origin.z}, d[] = {direction.x,direction.y,direction.z};
        const float low[] = {min.x,min.y,min.z}, high[] = {max.x,max.y,max.z};
        double near = -1e100, far = 1e100;
        for (int k = 0; k < 3; k++) {
            if (fabsf(d[k]) < ENG_EPSILON) {
                if (o[k] < low[k] || o[k] > high[k]) return false;
            } else {
                double a = ((double)low[k]-o[k])/d[k], b = ((double)high[k]-o[k])/d[k];
                near = fmax(near,fmin(a,b)); far = fmin(far,fmax(a,b));
            }
        }
        if (near > far) return false;
        best = near < 0 && (far <= 0 || fabs(far) < fabs(near)) ? far : near;
        found = true;
    } else {
        if (mesh->face_vertex_indices == NULL) return false;
        float magnitude = nmo_vector_magnitude(&direction);
        if (!(magnitude > 0)) return false;
        direction = (eng_vector_t){direction.x/magnitude,direction.y/magnitude,direction.z/magnitude};
        for (uint32_t f = 0; f < mesh->face_count; f++) {
            const uint16_t *v = mesh->face_vertex_indices+(size_t)f*3;
            if (v[0] >= mesh->vertex_count || v[1] >= mesh->vertex_count || v[2] >= mesh->vertex_count) continue;
            const nmo_vector_t *a = &mesh->vertices[v[0]].position, *b = &mesh->vertices[v[1]].position, *c = &mesh->vertices[v[2]].position;
            eng_vector_t ab = {b->x-a->x,b->y-a->y,b->z-a->z}, ac = {c->x-a->x,c->y-a->y,c->z-a->z};
            eng_vector_t normal = eng_vector_cross(&ab,&ac);
            float length = nmo_vector_magnitude(&normal);
            if (!(length > 0)) continue;
            normal = (eng_vector_t){normal.x/length,normal.y/length,normal.z/length};
            double denominator = (double)normal.x*direction.x+(double)normal.y*direction.y+(double)normal.z*direction.z;
            if (denominator < 0.17364818f) continue; /* cos(80 degrees), FloorManager's default. */
            double t = ((double)normal.x*(a->x-origin.x)+(double)normal.y*(a->y-origin.y)+(double)normal.z*(a->z-origin.z))/denominator;
            const float point[] = {(float)(origin.x+t*direction.x),(float)(origin.y+t*direction.y),(float)(origin.z+t*direction.z)};
            const float va[] = {a->x,a->y,a->z}, vb[] = {b->x,b->y,b->z}, vc[] = {c->x,c->y,c->z};
            const nmo_vector_t n = {normal.x,normal.y,normal.z};
            int i1, i2;
            if (!eng_point_in_face(point,va,vb,vc,&n,&i1,&i2)) continue;
            if (fabs(t) < fabs(best)) { best = t; found = true; }
            if (first) break;
        }
    }
    if (!found) return false;
    eng_vector_t local = {(float)(origin.x+best*direction.x),(float)(origin.y+best*direction.y),(float)(origin.z+best*direction.z)}, world;
    eng_entity_transform(engine,index,&world,&local,-1);
    *height = world.y;
    return isfinite(*height);
}

/*
 * CK3dEntity::RayIntersection (the default options: a ray, the nearest
 * face): the ray from `pos1` through `pos2` (world space) on the current
 * mesh in the entity's space, faces culled from behind unless their
 * material is two-sided (the face normals built from the vertices, as CK
 * builds them after a load). The hit is in the entity's space, with the vertex
 * normals interpolated there. The number of faces the ray meets; 0 without
 * a mesh. Texture transparency (PreciseTexturePick) is not tested.
 */
int eng_entity_ray_intersection(nmo_engine_t *engine, int32_t index, const eng_vector_t *pos1,
                                const eng_vector_t *pos2, eng_ray_hit_t *hit)
{
    nmo_object_id_t mesh_id = 0;
    nmo_mesh_state_t runtime;
    const nmo_mesh_state_t *mesh = eng_entity_mesh(engine, index, &mesh_id, &runtime);
    if (mesh == NULL || mesh->face_count == 0 || mesh->vertex_count == 0) {
        return 0;
    }
    eng_vector_t origin, end;
    eng_entity_inverse_transform(engine, index, &origin, pos1, -1);
    eng_entity_inverse_transform(engine, index, &end, pos2, -1);
    const float o[3] = {origin.x, origin.y, origin.z};
    const float d[3] = {end.x - origin.x, end.y - origin.y, end.z - origin.z};
    int hits = 0, best_i1 = 0, best_i2 = 0;
    uint32_t best_face = 0;
    float best = 1.0e35f;
    bool found = false;
    for (uint32_t f = 0; f < mesh->face_count; f++) {
        const uint16_t *v = &mesh->face_vertex_indices[3u * f];
        if (v[0] >= mesh->vertex_count || v[1] >= mesh->vertex_count || v[2] >= mesh->vertex_count) {
            continue;
        }
        const nmo_vector_t *p0 = &mesh->vertices[v[0]].position, *p1 = &mesh->vertices[v[1]].position,
                           *p2 = &mesh->vertices[v[2]].position;
        /* RCKMesh::BuildFaceNormals, as after a load: the files save none */
        eng_vector_t e1 = {p1->x - p0->x, p1->y - p0->y, p1->z - p0->z};
        eng_vector_t e2 = {p2->x - p0->x, p2->y - p0->y, p2->z - p0->z};
        eng_vector_t cross = eng_vector_cross(&e1, &e2);
        float length = nmo_vector_magnitude(&cross);
        if (length > 0.0f) {
            float inverse = 1.0f / length;
            cross = (eng_vector_t){cross.x * inverse, cross.y * inverse, cross.z * inverse};
        }
        const nmo_vector_t normal = {cross.x, cross.y, cross.z};
        const nmo_vector_t *n = &normal;
        bool culled = !eng_group_two_sided(engine, mesh, mesh->faces[f].material_group_idx);
        double denominator = (double)n->x * d[0] + (double)n->y * d[1] + (double)n->z * d[2];
        if (culled ? denominator > -ENG_EPSILON : fabs(denominator) < ENG_EPSILON) {
            continue;
        }
        double numerator = (double)n->x * ((double)p0->x - o[0]) +
                           (double)n->y * ((double)p0->y - o[1]) + (double)n->z * ((double)p0->z - o[2]);
        double t = numerator / denominator;
        if (t < -ENG_EPSILON) {
            continue;
        }
        const float point[3] = {(float)(o[0] + d[0] * t), (float)(o[1] + d[1] * t),
                                (float)(o[2] + d[2] * t)};
        const float a[3] = {p0->x, p0->y, p0->z}, b[3] = {p1->x, p1->y, p1->z},
                    c[3] = {p2->x, p2->y, p2->z};
        int i1 = 0, i2 = 0;
        if (eng_point_in_face(point, a, b, c, n, &i1, &i2) == 0) {
            continue;
        }
        hits++;
        if ((float)t < best) {
            found = true;
            best = (float)t;
            best_face = f;
            best_i1 = i1;
            best_i2 = i2;
        }
    }
    if (found && hit != NULL) {
        const uint16_t *v = &mesh->face_vertex_indices[3u * best_face];
        const nmo_vertex_t *a = &mesh->vertices[v[0]], *b = &mesh->vertices[v[1]],
                           *c = &mesh->vertices[v[2]];
        const float p[3] = {d[0] * best + o[0], d[1] * best + o[1], d[2] * best + o[2]};
        const float pa[3] = {a->position.x, a->position.y, a->position.z};
        const float pb[3] = {b->position.x, b->position.y, b->position.z};
        const float pc[3] = {c->position.x, c->position.y, c->position.z};
        /* VxIntersect::GetPointCoefficients: each weight its opposite signed area */
        const double ax = pa[best_i1], ay = pa[best_i2], bx = pb[best_i1], by = pb[best_i2];
        const double cx = pc[best_i1], cy = pc[best_i2], px = p[best_i1], py = p[best_i2];
        const double det = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
        const float w0 = (float)(((bx - px) * (cy - py) - (by - py) * (cx - px)) / det);
        const float w1 = (float)(((px - ax) * (cy - ay) - (py - ay) * (cx - ax)) / det);
        const float w2 = (float)(((bx - ax) * (py - ay) - (by - ay) * (px - ax)) / det);
        hit->point = (eng_vector_t){p[0], p[1], p[2]};
        hit->normal = (eng_vector_t){w0 * a->normal.x + w1 * b->normal.x + w2 * c->normal.x,
                                     w0 * a->normal.y + w1 * b->normal.y + w2 * c->normal.y,
                                     w0 * a->normal.z + w1 * b->normal.z + w2 * c->normal.z};
        hit->face = (int32_t)best_face;
        hit->distance = best;
        hit->u = w0 * a->uv.x + w1 * b->uv.x + w2 * c->uv.x;
        hit->v = w0 * a->uv.y + w1 * b->uv.y + w2 * c->uv.y;
        hit->vertices[0] = v[0];
        hit->vertices[1] = v[1];
        hit->vertices[2] = v[2];
        for (int k = 0; k < 3; k++) {
            const nmo_vector_t *q = &mesh->vertices[v[k]].position;
            hit->corners[k] = (eng_vector_t){q->x, q->y, q->z};
        }
    }
    return found ? hits : 0;
}
