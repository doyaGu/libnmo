/** @file projected_decal.c Clip, weld and project decal meshes from a camera. */

#include "effects_internal.h"

#include "object/builtin/nmo_camera_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"

#include <string.h>

typedef struct vx_plane {
    eng_vector_t n;
    float d;
} vx_plane_t;

static float plane_classify(const vx_plane_t *p, const eng_vector_t *v)
{
    return p->n.x * v->x + p->n.y * v->y + p->n.z * v->z + p->d;
}

static vx_plane_t plane_from_point(eng_vector_t n, eng_vector_t p)
{
    return (vx_plane_t){n, (float)(-((double)n.x * p.x + (double)n.y * p.y + (double)n.z * p.z))};
}

/* VxPlane::Create(a, b, c): its normal (the a-b-c winding), through a */
static vx_plane_t plane_from_triangle(eng_vector_t a, eng_vector_t b, eng_vector_t c)
{
    double bx = (double)b.x - a.x, by = (double)b.y - a.y, bz = (double)b.z - a.z;
    double cx = (double)c.x - a.x, cy = (double)c.y - a.y, cz = (double)c.z - a.z;
    double nx = by * cz - bz * cy, ny = bz * cx - bx * cz, nz = bx * cy - by * cx;
    double l = nx * nx + ny * ny + nz * nz;
    eng_vector_t n = {0.0f, 0.0f, 1.0f};
    if (l != 0.0) {
        double inv = 1.0 / sqrt(l);
        n = (eng_vector_t){(float)(nx * inv), (float)(ny * inv), (float)(nz * inv)};
    }
    return plane_from_point(n, a);
}

/* VxFrustum: its frame, bounds and planes (near, far, left, right, bottom, up) */
typedef struct vx_frustum {
    eng_vector_t origin, right, up, dir;
    float rbound, ubound, dmin, dmax, dratio;
    vx_plane_t near, far, left, right_plane, bottom, top;
} vx_frustum_t;

static void frustum_update(vx_frustum_t *f)
{
    f->dratio = f->dmax / f->dmin;
    eng_vector_t near_dir = vec_scale(f->dir, f->dmin), up = vec_scale(f->up, f->ubound);
    eng_vector_t right = vec_scale(f->right, f->rbound);
    eng_vector_t nbl = vec_sub(vec_sub(near_dir, right), up), ntl = vec_add(vec_sub(near_dir, right), up);
    eng_vector_t nbr = vec_sub(vec_add(near_dir, right), up), ntr = vec_add(vec_add(near_dir, right), up);
    const eng_vector_t zero = {0.0f, 0.0f, 0.0f};
    f->near = plane_from_point(vec_scale(f->dir, -1.0f), vec_add(f->origin, nbl));
    f->far = plane_from_point(f->dir, vec_add(f->origin, vec_scale(ntr, f->dratio)));
    f->left = plane_from_point(plane_from_triangle(zero, nbl, ntl).n, f->origin);
    f->right_plane = plane_from_point(plane_from_triangle(zero, ntr, nbr).n, f->origin);
    f->bottom = plane_from_point(plane_from_triangle(zero, nbr, nbl).n, f->origin);
    f->top = plane_from_point(plane_from_triangle(zero, ntl, ntr).n, f->origin);
}

/* VxFrustum::Transform by an inverse world matrix */
static void frustum_transform(vx_frustum_t *f, const eng_matrix_t *inverse)
{
    eng_vector_t axes[3] = {vec_scale(f->right, f->rbound), vec_scale(f->up, f->ubound), vec_scale(f->dir, f->dmin)};
    eng_vector_t origin;
    eng_vector_transform(&origin, inverse, &f->origin);
    f->origin = origin;
    double lengths[3];
    for (int i = 0; i < 3; i++) {
        eng_vector_t r;
        eng_vector_rotate(&r, inverse, &axes[i]);
        lengths[i] = sqrt((double)r.x * r.x + (double)r.y * r.y + (double)r.z * r.z);
        axes[i] = lengths[i] > 0.0 ? (eng_vector_t){(float)(r.x / lengths[i]), (float)(r.y / lengths[i]), (float)(r.z / lengths[i])}
                                   : (eng_vector_t){0.0f, 0.0f, 0.0f};
    }
    f->rbound = (float)lengths[0];
    f->ubound = (float)lengths[1];
    f->dmax = (float)lengths[2] * f->dratio;
    f->dmin = (float)lengths[2];
    f->right = axes[0], f->up = axes[1], f->dir = axes[2];
    frustum_update(f);
}

enum { CLIP_LEFT = 0x10, CLIP_RIGHT = 0x20, CLIP_TOP = 0x40, CLIP_BOTTOM = 0x80, CLIP_FRONT = 0x100, CLIP_BACK = 0x200 };

static uint32_t frustum_classify(const vx_frustum_t *f, const eng_vector_t *v)
{
    uint32_t flags = 0;
    if (plane_classify(&f->near, v) > 0.0f) flags |= CLIP_FRONT;
    else if (plane_classify(&f->far, v) > 0.0f) flags |= CLIP_BACK;
    if (plane_classify(&f->left, v) > 0.0f) flags |= CLIP_LEFT;
    else if (plane_classify(&f->right_plane, v) > 0.0f) flags |= CLIP_RIGHT;
    if (plane_classify(&f->bottom, v) > 0.0f) flags |= CLIP_BOTTOM;
    else if (plane_classify(&f->top, v) > 0.0f) flags |= CLIP_TOP;
    return flags;
}

/* A polygon being clipped (VxPolygon) */
typedef struct decal_polygon {
    eng_vector_t *v;
    int32_t count;
} decal_polygon_t;

#define DECAL_EPSILON 1.192092896e-07f

static eng_vector_t lerp_point(eng_vector_t a, eng_vector_t b, float d)
{
    return (eng_vector_t){a.x + (b.x - a.x) * d, a.y + (b.y - a.y) * d, a.z + (b.z - a.z) * d};
}

/* VxPolygon::Clip: 0 all out, 1 all in, 2 clipped (`scratch` holds 2 x count + 2 points) */
static int polygon_clip(decal_polygon_t *p, const vx_plane_t *plane, eng_vector_t *scratch)
{
    int32_t n = 0, count = p->count;
    float dist0 = plane_classify(plane, &p->v[0]), dist1 = dist0;
    bool inside = dist0 <= 0.0f, clipped = false;
    int32_t i = 1;
    for (; i <= count; i++) {
        const eng_vector_t *cur = i < count ? &p->v[i] : &p->v[0];
        float dist2 = i < count ? plane_classify(plane, cur) : dist0;
        if (inside && dist2 <= 0.0f) {
            scratch[n++] = *cur;
        } else if (!inside && dist2 <= -DECAL_EPSILON) {
            clipped = inside = true;
            scratch[n++] = lerp_point(p->v[i - 1], *cur, dist1 / (dist1 - dist2));
            scratch[n++] = *cur;
        } else if (inside && dist2 >= DECAL_EPSILON) {
            clipped = true;
            inside = false;
            scratch[n++] = lerp_point(p->v[i - 1], *cur, dist1 / (dist1 - dist2));
        } else {
            clipped = true;
        }
        dist1 = dist2;
    }
    if (!clipped) {
        return 1;
    }
    if (n < 3) {
        return 0;
    }
    memcpy(p->v, scratch, (size_t)n * sizeof(eng_vector_t));
    p->count = n;
    return 2;
}

/*
 * Create Decal: a new 3D object ("<target>_Decal", dynamic unless Dynamic is
 * off) at the world origin with a mesh ("<target>_DecalMesh") of the target's
 * faces inside the Frustum camera's frustum (in the world): the whole faces
 * that are inside (any face it meets with Whole Faces), the others clipped to
 * it, back faces left out with Backface Cull; welded, prelit with Prelit,
 * with UVs from the camera's projection with Generate UVs, pushed Offset
 * along their normals, in Decal Material.
 */
void nmo_engine_block_create_projected_decal(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = b->engine;
    nmo_object_id_t target = nmo_engine_block_target(b);
    int32_t index = eng_entity_index(engine, target);
    const nmo_3dentity_state_t *state = index >= 0 ? nmo_world_get(engine->world, target, NMO_CID_3DENTITY) : NULL;
    nmo_object_id_t mesh = state != NULL ? nmo_world_ref(engine->world, target, &state->current_mesh) : 0;
    nmo_engine_mesh_t shape;
    if (mesh == 0 || !nmo_engine_mesh(engine, mesh, &shape)) {
        return;
    }
    nmo_object_id_t camera_id = nmo_engine_block_get_input_object(b, 0);
    int32_t camera = eng_entity_index(engine, camera_id);
    float fov = 0.0f, near_plane = 1.0f, far_plane = 4000.0f;
    if (camera < 0 || !eng_camera_fov(engine, camera_id, &fov)) {
        return;
    }
    eng_camera_planes(engine, camera_id, &near_plane, &far_plane);
    nmo_object_id_t material = nmo_engine_block_get_input_object(b, 1);
    bool cull = get_in_int(b, 3, 0) != 0, prelit = get_in_int(b, 4, 1) != 0;
    bool whole = get_in_int(b, 5, 0) != 0, make_uvs = get_in_int(b, 6, 0) != 0;
    const nmo_camera_state_t *lens = nmo_world_get(engine->world, camera_id, NMO_CID_CAMERA);
    int32_t aw = lens != NULL && lens->aspect_width > 0 ? lens->aspect_width : 4;
    int32_t ah = lens != NULL && lens->aspect_height > 0 ? lens->aspect_height : 3;
    const eng_matrix_t *cm = &eng_entity_at(engine, camera)->world;
    eng_vector_t axes[3];
    for (int k = 0; k < 3; k++) {
        axes[k] = (eng_vector_t){cm->m[k][0], cm->m[k][1], cm->m[k][2]};
        eng_vector_normalize(&axes[k]);
    }
    vx_frustum_t frustum = {.origin = {cm->m[3][0], cm->m[3][1], cm->m[3][2]}, .right = axes[0], .up = axes[1],
                            .dir = axes[2], .rbound = tanf(fov * 0.5f) * near_plane,
                            .ubound = tanf(fov * 0.5f) * near_plane * ((float)ah / (float)aw),
                            .dmin = near_plane, .dmax = far_plane};
    frustum_update(&frustum);
    eng_matrix_t inverse;
    eng_matrix_inverse(&inverse, &eng_entity_at(engine, index)->world);
    frustum_transform(&frustum, &inverse);
    int32_t vcount = shape.vertex_count, fcount = shape.face_count;
    uint32_t *flags = vcount > 0 ? (uint32_t *)eng_storage_calloc(engine->host_allocator, (size_t)vcount, sizeof(uint32_t)) : NULL;
    int32_t *map = vcount > 0 ? (int32_t *)eng_storage_calloc(engine->host_allocator, (size_t)vcount, sizeof(int32_t)) : NULL;
    eng_vector_t *inside = vcount > 0 ? (eng_vector_t *)eng_storage_calloc(engine->host_allocator, (size_t)vcount, sizeof(eng_vector_t)) : NULL;
    uint16_t *inside_faces = fcount > 0 ? (uint16_t *)eng_storage_calloc(engine->host_allocator, (size_t)fcount * 3u, sizeof(uint16_t)) : NULL;
    eng_vector_t *clipped = fcount > 0 ? (eng_vector_t *)eng_storage_calloc(engine->host_allocator, (size_t)fcount * 9u, sizeof(eng_vector_t)) : NULL;
    int32_t *sizes = fcount > 0 ? (int32_t *)eng_storage_calloc(engine->host_allocator, (size_t)fcount, sizeof(int32_t)) : NULL;
    if (vcount <= 0 || fcount <= 0 || flags == NULL || map == NULL || inside == NULL || inside_faces == NULL ||
        clipped == NULL || sizes == NULL) {
        eng_storage_free(engine->host_allocator, flags);
        eng_storage_free(engine->host_allocator, map);
        eng_storage_free(engine->host_allocator, inside);
        eng_storage_free(engine->host_allocator, inside_faces);
        eng_storage_free(engine->host_allocator, clipped);
        eng_storage_free(engine->host_allocator, sizes);
        return;
    }
    for (int32_t v = 0; v < vcount; v++) {
        eng_vector_t p = {shape.vertices[v].position.x, shape.vertices[v].position.y, shape.vertices[v].position.z};
        flags[v] = frustum_classify(&frustum, &p);
        map[v] = -1;
    }
    int32_t inside_count = 0, inside_index = 0, polygons = 0, clipped_vertices = 0, clipped_faces = 0;
    for (int32_t f = 0; f < fcount; f++) {
        const uint16_t *k = &shape.indices[3 * f];
        if (k[0] >= vcount || k[1] >= vcount || k[2] >= vcount) {
            continue;
        }
        uint32_t af = flags[k[0]], bf = flags[k[1]], cf = flags[k[2]];
        if (cull && shape.faces != NULL) {
            const nmo_vector_t *n = &shape.faces[f].normal;
            if (frustum.dir.x * n->x + frustum.dir.y * n->y + frustum.dir.z * n->z > 0.0f) {
                continue;
            }
        }
        if (af & bf & cf) {
            continue;
        }
        if (whole || (!af && !bf && !cf)) {
            for (int c = 0; c < 3; c++) {
                if (map[k[c]] < 0) {
                    map[k[c]] = inside_count;
                    const nmo_vector_t *p = &shape.vertices[k[c]].position;
                    inside[inside_count++] = (eng_vector_t){p->x, p->y, p->z};
                }
                inside_faces[inside_index++] = (uint16_t)map[k[c]];
            }
            continue;
        }
        eng_vector_t points[9], scratch[20];
        decal_polygon_t polygon = {points, 3};
        for (int c = 0; c < 3; c++) {
            const nmo_vector_t *p = &shape.vertices[k[c]].position;
            points[c] = (eng_vector_t){p->x, p->y, p->z};
        }
        uint32_t ff = (af ^ bf) | (af ^ cf);
        const struct { uint32_t bit; const vx_plane_t *plane; } order[6] = {
            {CLIP_LEFT, &frustum.left}, {CLIP_RIGHT, &frustum.right_plane}, {CLIP_FRONT, &frustum.near},
            {CLIP_BACK, &frustum.far}, {CLIP_BOTTOM, &frustum.bottom}, {CLIP_TOP, &frustum.top}};
        bool kept = true;
        for (int o = 0; o < 6 && kept; o++) {
            if ((ff & order[o].bit) && polygon_clip(&polygon, order[o].plane, scratch) == 0) {
                kept = false;
            }
        }
        if (kept && polygon.count <= 9) {
            memcpy(&clipped[clipped_vertices], polygon.v, (size_t)polygon.count * sizeof(eng_vector_t));
            sizes[polygons++] = polygon.count;
            clipped_vertices += polygon.count;
            clipped_faces += polygon.count - 2;
        }
    }
    /* the vertices in the world, then welded (the same position is one vertex) */
    int32_t total = inside_count + clipped_vertices, faces = inside_index / 3 + clipped_faces;
    eng_vector_t *world = total > 0 ? (eng_vector_t *)eng_storage_calloc(engine->host_allocator, (size_t)total, sizeof(eng_vector_t)) : NULL;
    uint16_t *indices = faces > 0 ? (uint16_t *)eng_storage_calloc(engine->host_allocator, (size_t)faces * 3u, sizeof(uint16_t)) : NULL;
    int32_t *weld = total > 0 ? (int32_t *)eng_storage_calloc(engine->host_allocator, (size_t)total, sizeof(int32_t)) : NULL;
    const eng_matrix_t *placed = &eng_entity_at(engine, index)->world;
    for (int32_t v = 0; world != NULL && v < total; v++) {
        const eng_vector_t *p = v < inside_count ? &inside[v] : &clipped[v - inside_count];
        eng_vector_transform(&world[v], placed, p);
    }
    int32_t f3 = 0;
    for (int32_t i = 0; indices != NULL && i < inside_index; i++) {
        indices[f3++] = inside_faces[i];
    }
    int32_t base = inside_count;
    for (int32_t p = 0; indices != NULL && p < polygons; p++) {
        for (int32_t i = 0; i < sizes[p] - 2; i++) {
            indices[f3++] = (uint16_t)base;
            indices[f3++] = (uint16_t)(base + i + 1);
            indices[f3++] = (uint16_t)(base + i + 2);
        }
        base += sizes[p];
    }
    int32_t welded = 0;
    for (int32_t v = 0; world != NULL && weld != NULL && v < total; v++) {
        weld[v] = -1;
        for (int32_t u = 0; u < welded; u++) {
            if (world[u].x == world[v].x && world[u].y == world[v].y && world[u].z == world[v].z) {
                weld[v] = u;
                break;
            }
        }
        if (weld[v] < 0) {
            weld[v] = welded;
            world[welded++] = world[v];
        }
    }
    for (int32_t i = 0; indices != NULL && weld != NULL && i < faces * 3; i++) {
        indices[i] = (uint16_t)weld[indices[i]];
    }
    eng_storage_free(engine->host_allocator, flags);
    eng_storage_free(engine->host_allocator, map);
    eng_storage_free(engine->host_allocator, inside);
    eng_storage_free(engine->host_allocator, inside_faces);
    eng_storage_free(engine->host_allocator, clipped);
    eng_storage_free(engine->host_allocator, sizes);
    eng_storage_free(engine->host_allocator, weld);
    if ((total > 0 && world == NULL) || (faces > 0 && indices == NULL)) {
        eng_storage_free(engine->host_allocator, world);
        eng_storage_free(engine->host_allocator, indices);
        return;
    }
    const char *name = nmo_engine_object_name(engine, target);
    size_t length = name != NULL ? strlen(name) : 0;
    char *decal_name = length <= SIZE_MAX - sizeof("_DecalMesh")
        ? (char *)eng_storage_alloc(engine->host_allocator, length + sizeof("_DecalMesh"))
        : NULL;
    nmo_object_id_t decal = 0, decal_mesh = 0;
    nmo_mesh_state_t *made = NULL;
    if (decal_name != NULL) {
        memcpy(decal_name, name != NULL ? name : "", length);
        memcpy(decal_name + length, "_Decal", sizeof("_Decal"));
        decal = eng_create_object(engine, NMO_CID_3DOBJECT, decal_name);
        memcpy(decal_name + length, "_DecalMesh", sizeof("_DecalMesh"));
        decal_mesh = decal != 0 ? eng_create_mesh(engine, decal_name, welded, faces, &made) : 0;
    }
    eng_storage_free(engine->host_allocator, decal_name);
    if (decal == 0 || decal_mesh == 0 || made == NULL) {
        eng_storage_free(engine->host_allocator, world);
        eng_storage_free(engine->host_allocator, indices);
        return;
    }
    if (get_local_int(b, 0, 1) != 0) {
        eng_mark_dynamic(engine, decal);
        eng_mark_dynamic(engine, decal_mesh);
    }
    nmo_object_id_t out = decal;
    set_out(b, 0, &out, sizeof(out));
    float identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    nmo_engine_set_entity_world_matrix(engine, decal, identity, false);
    eng_entity_set_current_mesh(engine, decal, decal_mesh);
    eng_entity_add_mesh(engine, decal, decal_mesh);
    if (prelit) {
        made->flags |= VXMESH_PRELITMODE;
    }
    for (int32_t v = 0; v < welded; v++) {
        made->vertices[v].position = (nmo_vector_t){world[v].x, world[v].y, world[v].z};
    }
    if (faces > 0) {
        memcpy(made->face_vertex_indices, indices, (size_t)faces * 3u * sizeof(uint16_t));
    }
    eng_storage_free(engine->host_allocator, world);
    eng_storage_free(engine->host_allocator, indices);
    if (make_uvs && welded > 0) {
        eng_matrix_t total_matrix;
        if (eng_camera_view_projection(engine, camera_id, &total_matrix, NULL)) {
            for (int32_t v = 0; v < welded; v++) {
                const nmo_vector_t *p = &made->vertices[v].position;
                const float (*m)[4] = (const float (*)[4])total_matrix.m;
                float x = p->x * m[0][0] + p->y * m[1][0] + p->z * m[2][0] + m[3][0];
                float y = p->x * m[0][1] + p->y * m[1][1] + p->z * m[2][1] + m[3][1];
                float w = p->x * m[0][3] + p->y * m[1][3] + p->z * m[2][3] + m[3][3];
                float inv = 1.0f / w;
                made->vertices[v].uv = (nmo_vector2_t){(1.0f + x * inv) * 0.5f, (1.0f - y * inv) * 0.5f};
            }
        }
    }
    /* BuildNormals, then each vertex pushed Offset along its normal */
    nmo_vector_t *normals = welded > 0 ? (nmo_vector_t *)eng_storage_calloc(engine->host_allocator, (size_t)welded, sizeof(nmo_vector_t)) : NULL;
    if (normals != NULL && nmo_mesh_build_vertex_normals(made, normals) == NMO_OK) {
        for (int32_t v = 0; v < welded; v++) {
            made->vertices[v].normal = normals[v];
        }
    }
    eng_storage_free(engine->host_allocator, normals);
    for (int32_t f = 0; f < faces; f++) {
        const uint16_t *k = &made->face_vertex_indices[3 * f];
        eng_vector_t a = {made->vertices[k[0]].position.x, made->vertices[k[0]].position.y, made->vertices[k[0]].position.z};
        eng_vector_t e1 = {made->vertices[k[1]].position.x - a.x, made->vertices[k[1]].position.y - a.y,
                           made->vertices[k[1]].position.z - a.z};
        eng_vector_t e2 = {made->vertices[k[2]].position.x - a.x, made->vertices[k[2]].position.y - a.y,
                           made->vertices[k[2]].position.z - a.z};
        eng_vector_t n = eng_vector_cross(&e1, &e2);
        eng_vector_normalize(&n);
        made->faces[f].normal = (nmo_vector_t){n.x, n.y, n.z};
    }
    float offset = get_in_float(b, 2, 0.01f);
    if (offset != 0.0f) {
        for (int32_t v = 0; v < welded; v++) {
            nmo_vertex_t *vertex = &made->vertices[v];
            vertex->position.x += vertex->normal.x * offset;
            vertex->position.y += vertex->normal.y * offset;
            vertex->position.z += vertex->normal.z * offset;
        }
    }
    nmo_mesh_update_bounding_volumes(made);
    eng_mesh_apply_material(engine, decal_mesh, material);
}
