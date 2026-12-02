/**
 * @file lightmap_generate.c
 * @brief Polyhedron grouping and lightmap texture baking.
 */

#include "lightmap_internal.h"

/* ============================================================================
 * PolyhedronConstructor (the edge method)
 * ============================================================================ */

static void builder_free(lm_builder_t *b)
{
    nmo_allocator_t *allocator = b->allocator;
    lm_poly_t **all = NMO_ARRAY_DATA(lm_poly_t *, &b->all);
    for (size_t i = 0; i < b->all.count; i++) {
        lm_poly_t *p = all[i];
        nmo_array_dispose(&p->faces);
        nmo_array_dispose(&p->vertices);
        nmo_array_dispose(&p->edges);
        eng_storage_free(allocator, p);
    }
    nmo_array_dispose(&b->all);
    nmo_array_dispose(&b->polys);
    eng_storage_free(allocator, b->edges);
    eng_storage_free(allocator, b->slots);
    eng_storage_free(allocator, b);
}

static bool push_int(nmo_allocator_t *allocator, nmo_array_t *v, int32_t value)
{
    int32_t *slot = NULL;
    if (!NMO_ARRAY_PUSH(v, allocator, slot)) {
        return false;
    }
    *slot = value;
    return true;
}

static bool contains_int(const int32_t *data, size_t count, int32_t value)
{
    for (size_t i = 0; i < count; i++) {
        if (data[i] == value) {
            return true;
        }
    }
    return false;
}

static bool push_edge(nmo_allocator_t *allocator, lm_poly_t *p, lm_edge_t *e)
{
    lm_edge_t **slot = NULL;
    if (!NMO_ARRAY_PUSH(&p->edges, allocator, slot)) {
        return false;
    }
    *slot = e;
    return true;
}

/* m_Edges[a * vcount + b], made the first time */
static lm_edge_t *builder_edge(lm_builder_t *b, int32_t a, int32_t c)
{
    uint64_t key = ((uint64_t)(uint32_t)a << 32) | (uint32_t)c;
    uint32_t h = (uint32_t)((key * 0x9E3779B97F4A7C15ull) >> 32) & b->slot_mask;
    while (b->slots[h] >= 0) {
        lm_edge_t *e = &b->edges[b->slots[h]];
        if (e->a == a && e->b == c) {
            return e;
        }
        h = (h + 1u) & b->slot_mask;
    }
    b->slots[h] = b->edge_count;
    lm_edge_t *e = &b->edges[b->edge_count++];
    e->a = a;
    e->b = c;
    return e;
}

static void edge_take(lm_edge_t *e, lm_poly_t *p)
{
    if (e->p[0] != NULL) {
        e->p[1] = p;
    } else {
        e->p[0] = p;
    }
}

/* The constructor: a polyhedron a face, and the edges between them */
static lm_builder_t *builder_create(nmo_allocator_t *allocator, const nmo_engine_mesh_t *mesh,
                                    const eng_vector_t *face_normals)
{
    lm_builder_t *b = (lm_builder_t *)eng_storage_calloc(allocator, 1, sizeof(lm_builder_t));
    int32_t fcount = mesh->face_count;
    uint32_t slots = 16u;
    while (slots < (uint32_t)fcount * 6u) {
        slots *= 2u;
    }
    if (b != NULL) {
        b->allocator = allocator;
        b->mesh = mesh;
        b->face_normals = face_normals;
        b->edges = (lm_edge_t *)eng_storage_calloc(allocator, (size_t)fcount * 3u + 1u, sizeof(lm_edge_t));
        b->slots = (int32_t *)eng_storage_calloc(allocator, slots, sizeof(int32_t));
        b->slot_mask = slots - 1u;
    }
    if (b == NULL || b->edges == NULL || b->slots == NULL) {
        if (b != NULL) {
            builder_free(b);
        }
        return NULL;
    }
    memset(b->slots, 0xFF, slots * sizeof(int32_t));
    for (int32_t i = 0; i < fcount; i++) {
        lm_poly_t *p = (lm_poly_t *)eng_storage_calloc(allocator, 1, sizeof(lm_poly_t));
        lm_poly_t **slot = NULL, **all = NULL;
        if (p == NULL || !NMO_ARRAY_PUSH(&b->all, allocator, all)) {
            eng_storage_free(allocator, p);
            builder_free(b);
            return NULL;
        }
        *all = p;
        if (!NMO_ARRAY_PUSH(&b->polys, allocator, slot)) {
            builder_free(b);
            return NULL;
        }
        *slot = p;
        p->max = (eng_vector_t){-1.0e6f, -1.0e6f, -1.0e6f};
        p->min = (eng_vector_t){1.0e6f, 1.0e6f, 1.0e6f};
        p->normal = face_normals[i];
        const uint16_t *k = &mesh->indices[3 * i];
        for (int c = 0; c < 3; c++) {
            eng_vector_t v = v_of(&mesh->vertices[k[c]].position);
            for (int a = 0; a < 3; a++) {
                if (v_get(v, a) > v_get(p->max, a)) {
                    *v_at(&p->max, a) = v_get(v, a);
                }
                if (v_get(v, a) < v_get(p->min, a)) {
                    *v_at(&p->min, a) = v_get(v, a);
                }
            }
        }
        push_int(allocator, &p->faces, i);
        int32_t x = k[0], y = k[1], z = k[2], lo, mid, hi;
        lo = x < y ? (x < z ? x : z) : (y < z ? y : z);
        hi = x > y ? (x > z ? x : z) : (y > z ? y : z);
        mid = x + y + z - lo - hi;
        for (int c = 0; c < 3; c++) {
            eng_vector_t n = v_of(&mesh->vertices[k[c]].normal);
            if (v_dot(n, p->normal) < 0.99f) { /* the vertex normal is not the face's */
                p->smooth = true;
                break;
            }
        }
        push_int(allocator, &p->vertices, lo);
        push_int(allocator, &p->vertices, mid);
        push_int(allocator, &p->vertices, hi);
        const int32_t pairs[3][2] = {{lo, mid}, {lo, hi}, {mid, hi}};
        for (int e = 0; e < 3; e++) {
            lm_edge_t *edge = builder_edge(b, pairs[e][0], pairs[e][1]);
            edge_take(edge, p);
            push_edge(allocator, p, edge);
        }
    }
    return b;
}

static float poly_dot(const lm_poly_t *a, const lm_poly_t *b) { return fabsf(v_dot(a->normal, b->normal)); }

static void poly_remove(lm_builder_t *b, lm_poly_t *p)
{
    for (size_t i = 0; i < b->polys.count; i++) {
        if (NMO_ARRAY_DATA(lm_poly_t *, &b->polys)[i] == p) {
            memmove(&NMO_ARRAY_DATA(lm_poly_t *, &b->polys)[i], &NMO_ARRAY_DATA(lm_poly_t *, &b->polys)[i + 1], (b->polys.count - i - 1) * sizeof(lm_poly_t *));
            b->polys.count--;
            return;
        }
    }
}

/* PolyhedronConstructor::RSimplify: `p` (reached through `from`) merged into `ref`, and on through
   its edges to the polyhedrons of about the same normal */
static void rsimplify(lm_builder_t *b, lm_poly_t *ref, lm_edge_t *from, lm_poly_t *p)
{
    for (size_t i = 0; i < p->faces.count; i++) {
        push_int(b->allocator, &ref->faces, NMO_ARRAY_DATA(int32_t, &p->faces)[i]);
    }
    for (int a = 0; a < 3; a++) {
        if (v_get(p->max, a) > v_get(ref->max, a)) {
            *v_at(&ref->max, a) = v_get(p->max, a);
        }
        if (v_get(p->min, a) < v_get(ref->min, a)) {
            *v_at(&ref->min, a) = v_get(p->min, a);
        }
    }
    for (size_t i = 0; i < p->edges.count; i++) {
        lm_edge_t *e = NMO_ARRAY_DATA(lm_edge_t *, &p->edges)[i];
        int side = p != e->p[0] ? 1 : 0;
        if (e->p[side] != NULL) {
            e->p[side] = ref;
        }
    }
    for (size_t i = 0; i < p->edges.count; i++) {
        lm_edge_t *e = NMO_ARRAY_DATA(lm_edge_t *, &p->edges)[i];
        if (e == from) {
            continue; /* where we came from */
        }
        if (!contains_int(ref->vertices.data, ref->vertices.count, e->a)) {
            push_int(b->allocator, &ref->vertices, e->a);
        }
        if (!contains_int(ref->vertices.data, ref->vertices.count, e->b)) {
            push_int(b->allocator, &ref->vertices, e->b);
        }
        int side = ref == e->p[0] ? 1 : 0;
        lm_poly_t *next = e->p[side];
        if (next == NULL) {
            push_edge(b->allocator, ref, e); /* a frontier */
            continue;
        }
        if (next != ref && poly_dot(next, ref) >= b->threshold) {
            ref->smooth |= next->smooth;
            e->p[1 - side] = NULL;
            e->p[side] = NULL;
            rsimplify(b, ref, e, next);
        }
    }
    poly_remove(b, p);
    p->magic = 1;
}

/* PolyhedronConstructor::Simplify: each polyhedron left grows over its neighbours of about the same
   normal (|dot| at least `threshold`) */
static bool builder_simplify(lm_builder_t *b, float threshold)
{
    b->threshold = threshold;
    nmo_array_t /* lm_poly_t * */ kept = {0};
    nmo_array_t /* lm_edge_t * */ temp = {0};
    if (!NMO_ARRAY_RESERVE(lm_edge_t *, &temp, 0u, b->allocator)) {
        return false;
    }
    while (b->polys.count > 0) {
        lm_poly_t *ref = NMO_ARRAY_DATA(lm_poly_t *, &b->polys)[--b->polys.count];
        lm_poly_t **slot = NULL;
        if (!NMO_ARRAY_PUSH(&kept, b->allocator, slot)) {
            nmo_array_dispose(&kept);
            nmo_array_dispose(&temp);
            return false;
        }
        *slot = ref;
        /* tempedges.Swap(reference->m_Edges) */
        if (!NMO_ARRAY_RESERVE(lm_edge_t *, &ref->edges, 0u, b->allocator)) {
            nmo_array_dispose(&kept);
            nmo_array_dispose(&temp);
            return false;
        }
        (void)nmo_array_swap(&temp, &ref->edges);
        ref->edges.count = 0;
        lm_edge_t **edges = NMO_ARRAY_DATA(lm_edge_t *, &temp);
        for (size_t i = 0; i < temp.count; i++) {
            lm_edge_t *e = edges[i];
            int side = ref == e->p[0] ? 1 : 0;
            lm_poly_t *next = e->p[side];
            if (next == NULL) {
                push_edge(b->allocator, ref, e); /* a frontier */
                continue;
            }
            if (next != ref && poly_dot(next, ref) >= threshold) {
                ref->smooth |= next->smooth;
                rsimplify(b, ref, e, next);
            }
        }
        temp.count = 0;
    }
    nmo_array_dispose(&b->polys);
    b->polys = kept;
    nmo_array_dispose(&temp);
    return true;
}

/* ============================================================================
 * Generate
 * ============================================================================ */

nmo_object_id_t eng_lm_entity_mesh(nmo_engine_t *engine, nmo_object_id_t id)
{
    const nmo_3dentity_state_t *state = eng_entity_index(engine, id) >= 0 ? nmo_world_get(engine->world, id, NMO_CID_3DENTITY) : NULL;
    return state != NULL ? nmo_world_ref(engine->world, id, &state->current_mesh) : 0;
}

static void push_id(nmo_engine_t *engine, void *vec, nmo_object_id_t id)
{
    nmo_array_t *v = vec;
    nmo_object_id_t *slot = NULL;
    if (NMO_ARRAY_PUSH(v, engine->world_allocator, slot)) {
        *slot = id;
    }
}

/* SetReceivers and SetOccluders: the group's objects, every 3D object without one */
void eng_lm_set_objects(nmo_engine_t *engine, void *vec, nmo_object_id_t group)
{
    nmo_array_t *v = vec;
    v->count = 0;
    if (group != 0) {
        int32_t count = nmo_engine_group_count(engine, group);
        for (int32_t i = 0; i < count; i++) {
            push_id(engine, v, nmo_engine_group_object(engine, group, i));
        }
        return;
    }
    nmo_object_id_t *ids = NULL;
    nmo_world_query_desc_t of_class = {.class_id = NMO_CID_3DOBJECT};
    size_t count = nmo_world_collect(engine->world, &of_class, &ids);
    for (size_t i = 0; i < count; i++) {
        push_id(engine, v, ids[i]);
    }
    nmo_free(engine->host_allocator, ids);
}

/* SetLights: the group's lights, without one every light then every target light */
void eng_lm_set_lights(nmo_engine_t *engine, lightmap_t *lm, nmo_object_id_t group)
{
    lm->lights.count = 0;
    if (group != 0) {
        int32_t count = nmo_engine_group_count(engine, group);
        for (int32_t i = 0; i < count; i++) {
            nmo_object_id_t id = nmo_engine_group_object(engine, group, i);
            if (id != 0 && eng_light(engine, id) != NULL) {
                push_id(engine, &lm->lights, id);
            }
        }
        return;
    }
    const uint32_t classes[2] = {NMO_CID_LIGHT, NMO_CID_TARGETLIGHT};
    for (int c = 0; c < 2; c++) {
        nmo_object_id_t *ids = NULL;
        nmo_world_query_desc_t of_class = {.class_id = classes[c]};
        size_t count = nmo_world_collect(engine->world, &of_class, &ids);
        for (size_t i = 0; i < count; i++) {
            push_id(engine, &lm->lights, ids[i]);
        }
        nmo_free(engine->host_allocator, ids);
    }
}

const eng_matrix_t *eng_lm_world(nmo_engine_t *engine, nmo_object_id_t id)
{
    int32_t index = eng_entity_index(engine, id);
    return index >= 0 ? &eng_entity_at(engine, index)->world : NULL;
}

/* The face's material, as the occluder's current mesh has it */
static nmo_object_id_t lm_face_material(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t face)
{
    nmo_engine_mesh_t shape;
    if (!nmo_engine_mesh(engine, mesh, &shape) || shape.faces == NULL || face < 0 || face >= shape.face_count) {
        return 0;
    }
    return nmo_engine_mesh_material(engine, mesh, (int32_t)shape.faces[face].material_group_idx);
}

/* LightmapGenerator::ComputeTransparency: the occluder's face lets the light through when its
   material is alpha transparent, mixing its color (times its texture's there) in */
static bool compute_transparency(nmo_engine_t *engine, nmo_object_id_t occluder, const eng_ray_hit_t *hit,
                                 float trans[4])
{
    nmo_object_id_t id = lm_face_material(engine, eng_lm_entity_mesh(engine, occluder), hit->face);
    nmo_engine_material_t mat;
    if (id == 0 || !nmo_engine_material(engine, id, &mat)) {
        return false;
    }
    if (!mat.alpha_blend || mat.dest_blend == VXBLEND_ZERO) { /* IsAlphaTransparent */
        return false;
    }
    float diffuse[4] = {mat.diffuse[0], mat.diffuse[1], mat.diffuse[2], mat.diffuse[3]};
    nmo_engine_image_t image;
    if (mat.texture != 0 && nmo_engine_texture_image(engine, mat.texture, &image) && image.rgba != NULL &&
        image.width > 0 && image.height > 0) {
        float u = hit->u, v = hit->v;
        switch (mat.address_mode) {
        case VXTEXTURE_ADDRESSWRAP:
            u -= (float)(int32_t)u;
            u = u < 0.0f ? u + 1.0f : u;
            v -= (float)(int32_t)v;
            v = v < 0.0f ? v + 1.0f : v;
            break;
        case VXTEXTURE_ADDRESSCLAMP:
        case VXTEXTURE_ADDRESSBORDER:
            u = u < 0.0f ? 0.0f : u > 1.0f ? 1.0f : u;
            v = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
            break;
        case VXTEXTURE_ADDRESSMIRROR: {
            int32_t tu = (int32_t)u, tv = (int32_t)v;
            u -= (float)tu;
            u = u < 0.0f ? u + 1.0f : u;
            u = (tu & 1) ? 1.0f - u : u;
            v -= (float)tv;
            v = v < 0.0f ? v + 1.0f : v;
            v = (tv & 1) ? 1.0f - v : v;
            break;
        }
        case VXTEXTURE_ADDRESSMIRRORONCE:
            u = fminf(1.0f, fabsf(u));
            v = fminf(1.0f, fabsf(v));
            break;
        default:
            break;
        }
        int32_t x = (int32_t)(u * (float)(image.width - 1)), y = (int32_t)(v * (float)(image.height - 1));
        if (x >= 0 && y >= 0 && x < image.width && y < image.height) {
            const uint8_t *p = &image.rgba[4 * ((size_t)y * (size_t)image.width + (size_t)x)];
            const float col[4] = {p[0] * 0.003921568627f, p[1] * 0.003921568627f, p[2] * 0.003921568627f,
                                  p[3] * 0.003921568627f};
            for (int k = 0; k < 4; k++) {
                diffuse[k] *= col[k];
            }
        }
    }
    /* VxColor(diffuse.a) * diffuse + trans * (1 - diffuse.a): VxColor(a) is (a, a, a, 1) */
    const float a = diffuse[3];
    trans[0] = a * diffuse[0] + trans[0] * (1.0f - a);
    trans[1] = a * diffuse[1] + trans[1] * (1.0f - a);
    trans[2] = a * diffuse[2] + trans[2] * (1.0f - a);
    trans[3] = diffuse[3] + trans[3] * (1.0f - a);
    return true;
}

/* LightmapGenerator::ComputeVisibility: nothing of the current light's occluders between `start`
   and `dest` (the first one met: transparent lets the light through tinted) */
static bool compute_visibility(nmo_engine_t *engine, lightmap_t *lm, eng_vector_t start, eng_vector_t dest,
                               float trans[4])
{
    trans[0] = trans[1] = trans[2] = 1.0f;
    trans[3] = 0.0f;
    const nmo_array_t *occluders = &lm->filtered_occluders[lm->current_light];
    if (occluders->count == 0) {
        return true;
    }
    const nmo_object_id_t *occluder_ids = NMO_ARRAY_DATA(nmo_object_id_t, occluders);
    eng_vector_t dir = v_sub(dest, start);
    float distance = v_mag(dir);
    for (size_t i = 0; i < occluders->count; i++) {
        nmo_object_id_t id = occluder_ids[i];
        int32_t index = eng_entity_index(engine, id);
        eng_vector_t min, max;
        if (index < 0 || !eng_entity_world_box(engine, index, &min, &max) || !segment_box(start, dir, min, max)) {
            continue;
        }
        eng_ray_hit_t hit;
        memset(&hit, 0, sizeof(hit));
        if (eng_entity_ray_intersection(engine, index, &start, &dest, &hit) == 0) {
            continue;
        }
        if (hit.distance > distance) {
            continue;
        }
        if (id == lm->entity && lm->builder != NULL) {
            const lm_poly_t *p = NMO_ARRAY_DATA(lm_poly_t *, &lm->builder->polys)[lm->poly];
            if (contains_int(NMO_ARRAY_DATA(int32_t, &p->faces), p->faces.count, hit.face)) {
                continue;
            }
        }
        return compute_transparency(engine, id, &hit, trans);
    }
    return true;
}

/* LightmapGenerator::ComputePointColor: the filtered lights' light at the point */
static void compute_point_color(nmo_engine_t *engine, lightmap_t *lm, float lum[4], eng_vector_t position,
                                eng_vector_t normal)
{
    float trans[4];
    lm->current_light = 0;
    for (size_t i = 0; i < lm->filtered_lights.count; i++, lm->current_light++) {
        nmo_object_id_t id = NMO_ARRAY_DATA(nmo_object_id_t, &lm->filtered_lights)[i];
        const nmo_light_state_t *light = eng_light(engine, id);
        const eng_matrix_t *world = eng_lm_world(engine, id);
        if (light == NULL || world == NULL) {
            continue;
        }
        eng_vector_t light_position = {world->m[3][0], world->m[3][1], world->m[3][2]};
        eng_vector_t axis = v_normalized((eng_vector_t){world->m[2][0], world->m[2][1], world->m[2][2]});
        float factor = 0.0f;
        bool lit = false;
        switch (light->light_data.type) {
        case VX_LIGHTDIREC:
            factor = -v_dot(normal, axis);
            lit = factor > 0.0f && compute_visibility(engine, lm, v_add(position, v_scale(axis, -100000.0f)), position, trans);
            break;
        case VX_LIGHTPOINT: {
            eng_vector_t direction = v_sub(light_position, position);
            float att = v_mag(direction), range = light->light_data.range;
            if (att < range) {
                direction = v_scale(direction, 1.0f / att);
                att = (range - att) / range;
                att = light->light_data.attenuation0 + light->light_data.attenuation1 * att +
                      light->light_data.attenuation2 * att * att;
                factor = att * v_dot(normal, direction);
                lit = factor > 0.0f && compute_visibility(engine, lm, light_position, position, trans);
            }
            break;
        }
        case VX_LIGHTSPOT: {
            eng_vector_t direction = v_sub(light_position, position);
            float att = v_mag(direction), range = light->light_data.range;
            float costheta = cosf(light->light_data.inner_spot_cone * 0.5f);
            float cosphi = cosf(light->light_data.outer_spot_cone * 0.5f);
            float inv = 1.0f / (costheta - cosphi);
            if (att < range) {
                direction = v_scale(direction, 1.0f / att);
                float rho = v_dot(v_scale(axis, -1.0f), direction);
                if (rho > cosphi) {
                    float spot = 1.0f;
                    if (rho <= costheta) {
                        spot = (rho - cosphi) * inv;
                        if (light->light_data.falloff != 1.0f) {
                            spot = powf(spot, light->light_data.falloff);
                        }
                    }
                    att = (range - att) / range;
                    float attspot = light->light_data.attenuation0 + light->light_data.attenuation1 * att +
                                    light->light_data.attenuation2 * att * att;
                    attspot *= spot;
                    factor = attspot * v_dot(normal, direction);
                    lit = factor > 0.0f && compute_visibility(engine, lm, light_position, position, trans);
                }
            }
            break;
        }
        default: /* VX_LIGHTPARA: no contribution */
            break;
        }
        if (lit) {
            const nmo_color_t *diffuse = &light->light_data.diffuse;
            const float color[4] = {diffuse->r, diffuse->g, diffuse->b, diffuse->a};
            for (int k = 0; k < 4; k++) {
                lum[k] += color[k] * trans[k] * factor;
            }
        }
    }
}

static void lumel_finish(const lightmap_t *lm, float lum[4], uint32_t *pixel)
{
    float s = lm->inverse_sampling * lm->inverse_sampling;
    for (int k = 0; k < 4; k++) {
        lum[k] = lum[k] * s + lm->ambient[k];
    }
    lum[3] = 1.0f;
    const nmo_color_t color = {lum[0], lum[1], lum[2], lum[3]};
    *pixel = nmo_color_to_argb32_truncated(&color);
}

/* LightmapGenerator::ComputeLightmapFlat: the polygon's world quad sampled, off the border */
static void compute_flat(nmo_engine_t *engine, lightmap_t *lm, uint32_t *map, int32_t w, int32_t h)
{
    eng_vector_t vx = v_scale(v_sub(lm->polygon_world[3], lm->polygon_world[0]), 1.0f / (float)(w - 2));
    eng_vector_t vy = v_scale(v_sub(lm->polygon_world[1], lm->polygon_world[0]), 1.0f / (float)(h - 2));
    eng_vector_t svx = v_scale(vx, lm->inverse_sampling), svy = v_scale(vy, lm->inverse_sampling);
    eng_vector_t start = v_add(v_add(v_add(lm->polygon_world[0], v_scale(lm->plane.n, 0.01f)), v_scale(svx, 0.5f)),
                               v_scale(svy, 0.5f));
    uint32_t *row = map + w; /* the first line skipped */
    for (int32_t i = 1; i < h - 1; i++, row += w, start = v_add(start, vy)) {
        uint32_t *pixel = row + 1;
        eng_vector_t v = start;
        for (int32_t j = 1; j < w - 1; j++, pixel++, v = v_add(v, vx)) {
            float lum[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            eng_vector_t s = v;
            for (int32_t si = 0; si < lm->super_sampling; si++, s = v_add(s, svy)) {
                eng_vector_t sv = s;
                for (int32_t sj = 0; sj < lm->super_sampling; sj++, sv = v_add(sv, svx)) {
                    compute_point_color(engine, lm, lum, sv, lm->plane.n);
                }
            }
            lumel_finish(lm, lum, pixel);
        }
    }
}

/* LightmapGenerator::ComputeLightmapSmooth: the polygon's box sampled on its two major axes, each
   sample on the face under it with the vertex normals interpolated */
static void compute_smooth(nmo_engine_t *engine, lightmap_t *lm, uint32_t *map, int32_t w, int32_t h)
{
    const lm_poly_t *p = NMO_ARRAY_DATA(lm_poly_t *, &lm->builder->polys)[lm->poly];
    const nmo_engine_mesh_t *shape = &lm->shape;
    const eng_matrix_t *world = &eng_entity_at(engine, lm->entity_index)->world;
    const int mx = lm->major_x, my = lm->major_y;
    eng_vector_t size = v_sub(p->max, p->min);
    float pvx = v_get(size, mx) / (float)(w - 2), pvy = v_get(size, my) / (float)(h - 2);
    float svx = pvx * lm->inverse_sampling, svy = pvy * lm->inverse_sampling;
    eng_vector_t init = p->min, start = init;
    uint32_t *row = map + 1 + w;
    for (int32_t i = 1; i < h - 1; i++, row += w) {
        *v_at(&start, mx) = v_get(init, mx);
        uint32_t *pixel = row;
        for (int32_t j = 1; j < w - 1; j++, pixel++) {
            eng_vector_t v = start;
            float lum[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            eng_vector_t world_normal = lm->plane.n; /* no face found: the global normal */
            int32_t a = 0, b = 0, c = 0;
            float c0, c1, c2;
            for (size_t f = 0; f < p->faces.count; f++) {
                const uint16_t *k = &shape->indices[3 * NMO_ARRAY_DATA(int32_t, &p->faces)[f]];
                a = k[0], b = k[1], c = k[2];
                point_coefficients(v, v_of(&shape->vertices[a].position), v_of(&shape->vertices[b].position),
                                   v_of(&shape->vertices[c].position), mx, my, &c0, &c1, &c2);
                if (c0 >= -LM_EPSILON && c1 >= -LM_EPSILON && c2 >= -LM_EPSILON) {
                    break; /* on a real face */
                }
            }
            const eng_vector_t p0 = v_of(&shape->vertices[a].position), p1 = v_of(&shape->vertices[b].position),
                               p2 = v_of(&shape->vertices[c].position);
            for (int32_t sy = 0; sy < lm->super_sampling; sy++) {
                for (int32_t sx = 0; sx < lm->super_sampling; sx++) {
                    float last[4] = {0.0f, 0.0f, 0.0f, 0.0f};
                    point_coefficients(v, p0, p1, p2, mx, my, &c0, &c1, &c2);
                    if (c0 >= -LM_EPSILON && c1 >= -LM_EPSILON && c2 >= -LM_EPSILON) {
                        eng_vector_t lv = v_add(v_add(v_scale(p0, c0), v_scale(p1, c1)), v_scale(p2, c2));
                        eng_vector_t position;
                        eng_vector_transform(&position, world, &lv);
                        eng_vector_t n = v_add(v_add(v_scale(v_of(&shape->vertices[a].normal), c0),
                                                     v_scale(v_of(&shape->vertices[b].normal), c1)),
                                               v_scale(v_of(&shape->vertices[c].normal), c2));
                        eng_vector_rotate(&world_normal, world, &n);
                        world_normal = v_normalized(world_normal);
                        position = v_add(position, v_scale(world_normal, 0.01f));
                        compute_point_color(engine, lm, last, position, world_normal);
                        *v_at(&v, mx) += svx;
                    } else {
                        compute_point_color(engine, lm, last, v, world_normal);
                    }
                    for (int k = 0; k < 4; k++) {
                        lum[k] += last[k];
                    }
                }
                *v_at(&v, mx) = v_get(start, mx);
                *v_at(&v, my) += svy;
            }
            lumel_finish(lm, lum, pixel);
            *v_at(&start, mx) += pvx;
        }
        *v_at(&start, my) += pvy;
    }
}

/* MSVC's qsort (msvcrt), for XArray::Sort's order of equal textures */
typedef int (*lm_cmp_fn)(const lm_map_t *, const lm_map_t *, nmo_engine_t *);

static void lm_swap(lm_map_t **a, lm_map_t **b)
{
    lm_map_t *t = *a;
    *a = *b;
    *b = t;
}

static void lm_shortsort(lm_map_t **lo, lm_map_t **hi, lm_cmp_fn cmp, nmo_engine_t *e)
{
    while (hi > lo) {
        lm_map_t **max = lo;
        for (lm_map_t **p = lo + 1; p <= hi; p++) {
            if (cmp(*p, *max, e) > 0) {
                max = p;
            }
        }
        lm_swap(max, hi);
        hi--;
    }
}

static void lm_qsort(lm_map_t **base, size_t num, lm_cmp_fn cmp, nmo_engine_t *e)
{
    lm_map_t **lostk[64], **histk[64];
    int stkptr = 0;
    if (num < 2) {
        return;
    }
    lm_map_t **lo = base, **hi = base + (num - 1);
recurse:;
    size_t size = (size_t)(hi - lo) + 1;
    if (size <= 8) {
        lm_shortsort(lo, hi, cmp, e);
    } else {
        lm_map_t **mid = lo + size / 2;
        if (cmp(*lo, *mid, e) > 0) lm_swap(lo, mid);
        if (cmp(*lo, *hi, e) > 0) lm_swap(lo, hi);
        if (cmp(*mid, *hi, e) > 0) lm_swap(mid, hi);
        lm_map_t **loguy = lo, **higuy = hi;
        for (;;) {
            if (mid > loguy) {
                do {
                    loguy++;
                } while (loguy < mid && cmp(*loguy, *mid, e) <= 0);
            }
            if (mid <= loguy) {
                do {
                    loguy++;
                } while (loguy <= hi && cmp(*loguy, *mid, e) <= 0);
            }
            do {
                higuy--;
            } while (higuy > mid && cmp(*higuy, *mid, e) > 0);
            if (higuy < loguy) {
                break;
            }
            lm_swap(loguy, higuy);
            if (mid == higuy) {
                mid = loguy;
            }
        }
        higuy++;
        if (mid < higuy) {
            do {
                higuy--;
            } while (higuy > mid && cmp(*higuy, *mid, e) == 0);
        }
        if (mid >= higuy) {
            do {
                higuy--;
            } while (higuy > lo && cmp(*higuy, *mid, e) == 0);
        }
        if (higuy - lo >= hi - loguy) {
            if (lo < higuy) {
                lostk[stkptr] = lo, histk[stkptr] = higuy, stkptr++;
            }
            if (loguy < hi) {
                lo = loguy;
                goto recurse;
            }
        } else {
            if (loguy < hi) {
                lostk[stkptr] = loguy, histk[stkptr] = hi, stkptr++;
            }
            if (lo < higuy) {
                hi = higuy;
                goto recurse;
            }
        }
    }
    if (--stkptr >= 0) {
        lo = lostk[stkptr], hi = histk[stkptr];
        goto recurse;
    }
}

static void texture_size(nmo_engine_t *engine, nmo_object_id_t id, int32_t *w, int32_t *h)
{
    eng_texture_t *texture = id != 0 ? eng_texture(engine, id) : NULL;
    *w = *h = 0;
    if (texture != NULL) {
        eng_bitmap_size(engine, texture, w, h);
    }
}

/* LightmapGenerator::TextureSort: the larger ones first */
static int texture_sort(const lm_map_t *a, const lm_map_t *b, nmo_engine_t *e)
{
    int32_t w1, h1, w2, h2;
    texture_size(e, a->texture, &w1, &h1);
    texture_size(e, b->texture, &w2, &h2);
    return ((w2 << 8) + h2) - ((w1 << 8) + h1);
}

char *eng_lm_name(nmo_allocator_t *allocator, const char *format, const char *name, int32_t number)
{
    return nmo_alloc_printf(allocator, format, name != NULL ? name : "(null)", number);
}

/* LightmapGenerator::PackTextures: the object's textures copied into one, from the larger ones,
   each where the last left room (to its right, under it); the faces' UVs moved there */
static void pack_textures(nmo_engine_t *engine, lm_object_t *object)
{
    if (object->maps.count <= 1) {
        return; /* the one texture is in the level already */
    }
    int32_t total = 0, max_width = 0;
    for (size_t i = 0; i < object->maps.count; i++) {
        int32_t w, h;
        texture_size(engine, NMO_ARRAY_DATA(lm_map_t *, &object->maps)[i]->texture, &w, &h);
        total += w * h;
        max_width = w > max_width ? w : max_width;
    }
    int32_t approximate = lm_power2((int32_t)(int64_t)sqrt((double)total));
    if (approximate * approximate < total) {
        approximate *= 2;
    }
    int32_t fw = approximate > max_width ? approximate : max_width;
    char *name = eng_lm_name(engine->host_allocator, "LightMap %s", nmo_engine_object_name(engine, object->object), 0);
    nmo_object_id_t final_texture = name != NULL ? eng_create_object(engine, NMO_CID_TEXTURE, name) : 0;
    eng_storage_free(engine->host_allocator, name);
    lm_map_t *final_map = eng_storage_calloc(engine->world_allocator, 1, sizeof(lm_map_t));
    uint32_t *dest = (uint32_t *)eng_storage_calloc(engine->host_allocator, (size_t)fw * (size_t)fw, sizeof(uint32_t));
    if (final_texture == 0 || final_map == NULL || dest == NULL || !eng_lm_texture_create(engine, final_texture, fw, fw)) {
        eng_storage_free(engine->world_allocator, final_map);
        eng_storage_free(engine->host_allocator, dest);
        return;
    }
    final_map->texture = final_texture;
    lm_qsort(object->maps.data, object->maps.count, texture_sort, engine);
    nmo_array_t /* float */ free_positions = {0}; /* x, y pairs */
    float *fp_slot = NULL;
    if (NMO_ARRAY_PUSH(&free_positions, engine->host_allocator, fp_slot)) {
        *fp_slot = 0.0f;
    }
    if (NMO_ARRAY_PUSH(&free_positions, engine->host_allocator, fp_slot)) {
        *fp_slot = 0.0f;
    }
    int32_t last_x = 0, last_y = 0;
    size_t it = 0;
    lm_map_t **object_maps = NMO_ARRAY_DATA(lm_map_t *, &object->maps);
    while (it < object->maps.count) {
        lm_map_t *map = object_maps[it];
        int32_t w = 0, h = 0;
        uint32_t *src = eng_lm_lock(engine, map->texture, &w, &h);
        if (free_positions.count < 2) {
            eng_storage_free(engine->host_allocator, src);
            break;
        }
        float *fps = NMO_ARRAY_DATA(float, &free_positions);
        float fx = fps[free_positions.count - 2], fy = fps[free_positions.count - 1];
        free_positions.count -= 2;
        if (fx + (float)w > (float)fw || fy + (float)h > (float)fw) {
            eng_storage_free(engine->host_allocator, src);
            continue; /* the next free position for the same texture */
        }
        last_x = (int32_t)fx + w > last_x ? (int32_t)fx + w : last_x;
        last_y = (int32_t)fy + h > last_y ? (int32_t)fy + h : last_y;
        for (int32_t i = 0; src != NULL && i < h; i++) {
            memcpy(dest + (size_t)fw * (size_t)((int32_t)fy + i) + (int32_t)fx, src + (size_t)w * (size_t)i,
                   (size_t)w * sizeof(uint32_t));
        }
        eng_storage_free(engine->host_allocator, src);
        size_t offset = final_map->vertices.count;
        uint16_t *map_indices = NMO_ARRAY_DATA(uint16_t, &map->indices);
        for (size_t i = 0; i < map->indices.count; i++) {
            map_indices[i] = (uint16_t)(map_indices[i] + offset);
            uint16_t *slot = NULL;
            if (NMO_ARRAY_PUSH(&final_map->indices, engine->world_allocator, slot)) {
                *slot = map_indices[i];
            }
        }
        const uint16_t *map_original = NMO_ARRAY_DATA(uint16_t, &map->original);
        for (size_t i = 0; i < map->original.count; i++) {
            uint16_t *slot = NULL;
            if (NMO_ARRAY_PUSH(&final_map->original, engine->world_allocator, slot)) {
                *slot = map_original[i];
            }
        }
        float su = fx / (float)fw, sv = fy / (float)fw, zu = (float)w / (float)fw, zv = (float)h / (float)fw;
        lm_vertex_t *map_verts = NMO_ARRAY_DATA(lm_vertex_t, &map->vertices);
        for (size_t i = 0; i < map->vertices.count; i++) {
            lm_vertex_t *v = &map_verts[i];
            v->u = su + v->u * zu;
            v->v = sv + v->v * zv;
            lm_vertex_t *slot = NULL;
            if (NMO_ARRAY_PUSH(&final_map->vertices, engine->world_allocator, slot)) {
                *slot = *v;
            }
        }
        float nx = (float)((int32_t)fx + w), ny = fy;
        int32_t max_x = fw;
        fps = NMO_ARRAY_DATA(float, &free_positions);
        for (size_t i = 0; i + 1 < free_positions.count; i += 2) {
            max_x = (int32_t)fps[i] < max_x ? (int32_t)fps[i] : max_x;
        }
        if (nx < (float)fw && nx < (float)max_x) {
            if (NMO_ARRAY_PUSH(&free_positions, engine->host_allocator, fp_slot)) *fp_slot = nx;
            if (NMO_ARRAY_PUSH(&free_positions, engine->host_allocator, fp_slot)) *fp_slot = ny;
        }
        nx = (float)(int32_t)fx;
        ny = (float)((int32_t)fy + h);
        if (ny < (float)fw) {
            if (NMO_ARRAY_PUSH(&free_positions, engine->host_allocator, fp_slot)) *fp_slot = nx;
            if (NMO_ARRAY_PUSH(&free_positions, engine->host_allocator, fp_slot)) *fp_slot = ny;
        }
        it++;
    }
    nmo_array_dispose(&free_positions);
    int32_t new_width = lm_power2(last_x), width = fw;
    if (new_width < fw) {
        uint32_t *data = (uint32_t *)eng_storage_calloc(engine->host_allocator, (size_t)new_width * (size_t)fw, sizeof(uint32_t));
        for (int32_t i = 0; data != NULL && i < fw; i++) {
            memcpy(data + (size_t)new_width * i, dest + (size_t)fw * i, (size_t)new_width * sizeof(uint32_t));
        }
        if (data != NULL) {
            eng_storage_free(engine->host_allocator, dest);
            dest = data;
            width = new_width;
            float factor = (float)fw / (float)new_width;
            for (size_t i = 0; i < final_map->vertices.count; i++) {
                NMO_ARRAY_DATA(lm_vertex_t, &final_map->vertices)[i].u *= factor;
            }
        }
    }
    int32_t new_height = lm_power2(last_y), height = fw;
    if (new_height < fw) {
        height = new_height;
        float factor = (float)fw / (float)new_height;
        for (size_t i = 0; i < final_map->vertices.count; i++) {
            NMO_ARRAY_DATA(lm_vertex_t, &final_map->vertices)[i].v *= factor;
        }
    }
    if (eng_lm_texture_create(engine, final_texture, width, height)) {
        int32_t w = 0, h = 0;
        uint32_t *img = eng_lm_lock(engine, final_texture, &w, &h);
        if (img != NULL && w == width && h == height) {
            memcpy(img, dest, (size_t)width * (size_t)height * sizeof(uint32_t));
        }
        eng_lm_unlock(engine, final_texture, img);
    }
    eng_storage_free(engine->host_allocator, dest);
    /* the packed ones destroyed; the ones left over kept apart */
    nmo_array_t /* lm_map_t * */ maps = {0};
    if (!NMO_ARRAY_RESERVE(lm_map_t *, &maps, 0u, engine->world_allocator)) {
        eng_lm_free_map(engine, final_map);
        return;
    }
    lm_map_t **slot = NULL;
    if (NMO_ARRAY_PUSH(&maps, engine->world_allocator, slot)) {
        *slot = final_map;
    } else {
        eng_lm_free_map(engine, final_map);
    }
    lm_map_t **existing_maps = NMO_ARRAY_DATA(lm_map_t *, &object->maps);
    for (size_t i = 0; i < object->maps.count; i++) {
        lm_map_t *map = existing_maps[i];
        if (i < it) {
            eng_lm_destroy_object(engine, map->texture);
            eng_lm_free_map(engine, map);
        } else if (NMO_ARRAY_PUSH(&maps, engine->world_allocator, slot)) {
            *slot = map;
        } else {
            eng_lm_free_map(engine, map);
        }
    }
    nmo_array_dispose(&object->maps);
    object->maps = maps;
}

/* The face normals CKMesh builds (BuildFaceNormals) */
static eng_vector_t *face_normals_of(nmo_allocator_t *allocator, const nmo_engine_mesh_t *shape)
{
    eng_vector_t *normals = (eng_vector_t *)eng_storage_calloc(allocator, (size_t)shape->face_count + 1u, sizeof(eng_vector_t));
    for (int32_t f = 0; normals != NULL && f < shape->face_count; f++) {
        const uint16_t *k = &shape->indices[3 * f];
        eng_vector_t a = v_of(&shape->vertices[k[0]].position);
        normals[f] = v_normalized(v_cross(v_sub(v_of(&shape->vertices[k[1]].position), a),
                                          v_sub(v_of(&shape->vertices[k[2]].position), a)));
    }
    return normals;
}

static bool mesh_valid(const nmo_engine_mesh_t *shape)
{
    for (int32_t i = 0; i < shape->face_count * 3; i++) {
        if (shape->indices[i] >= shape->vertex_count) {
            return false;
        }
    }
    return shape->vertices != NULL && shape->indices != NULL;
}

/* The lights of the polygon (all of them for a smooth one), and each light's occluders: in front
   of the polygon, inside the pyramid from the light through the polygon's quad */
static void filter_world(nmo_engine_t *engine, lightmap_t *lm, bool smooth, eng_vector_t boxdir)
{
    lm->filtered_lights.count = 0;
    for (size_t l = 0; l < lm->lights.count; l++) {
        nmo_object_id_t id = NMO_ARRAY_DATA(nmo_object_id_t, &lm->lights)[l];
        const nmo_light_state_t *light = eng_light(engine, id);
        const eng_matrix_t *world = eng_lm_world(engine, id);
        if (light == NULL || world == NULL) {
            continue;
        }
        if (!smooth) { /* only when somewhat planar */
            eng_vector_t pos = {world->m[3][0], world->m[3][1], world->m[3][2]};
            float dp = plane_classify(&lm->plane, pos);
            if (dp < 0.0f) {
                continue;
            }
            if (light->light_data.type != VX_LIGHTDIREC) {
                float range = light->light_data.range;
                if (range < dp) {
                    continue;
                }
                range *= range;
                bool in_range = false;
                for (int e = 0; e < 4 && !in_range; e++) {
                    in_range = edge_square_distance(lm->polygon_world[e], lm->polygon_world[(e + 1) & 3], pos) < range;
                }
                if (!in_range) {
                    continue;
                }
            }
        }
        if (lm->filtered_lights.count < LM_MAX_LIGHT) {
            push_id(engine, &lm->filtered_lights, id);
        }
    }
    bool swing = v_dot(lm->plane.n, boxdir) > 0.0f; /* the planes the wrong way */
    for (size_t l = 0; l < lm->filtered_lights.count; l++) {
        const eng_matrix_t *world = eng_lm_world(engine, NMO_ARRAY_DATA(nmo_object_id_t, &lm->filtered_lights)[l]);
        eng_vector_t pos = {world->m[3][0], world->m[3][1], world->m[3][2]};
        vx_plane_t sides[4];
        for (int e = 0; e < 4; e++) {
            sides[e] = plane_from_triangle(lm->polygon_world[e], lm->polygon_world[(e + 1) & 3], pos);
            if (swing) {
                sides[e].n = v_scale(sides[e].n, -1.0f);
                sides[e].d = -sides[e].d;
            }
        }
        lm->filtered_occluders[l].count = 0;
        for (size_t o = 0; o < lm->occluders.count; o++) {
            nmo_object_id_t id = NMO_ARRAY_DATA(nmo_object_id_t, &lm->occluders)[o];
            int32_t index = eng_entity_index(engine, id);
            eng_vector_t min, max;
            if (id == 0 || index < 0 || eng_lm_entity_mesh(engine, id) == 0 || !eng_entity_local_box(engine, index, &min, &max)) {
                continue;
            }
            const eng_matrix_t *m = &eng_entity_at(engine, index)->world;
            if (plane_classify_box(&lm->plane, min, max, m) < 0.0f) {
                continue;
            }
            bool outside = false;
            for (int e = 0; e < 4 && !outside; e++) {
                outside = plane_classify_box(&sides[e], min, max, m) > 0.0f;
            }
            if (!outside) {
                push_id(engine, &lm->filtered_occluders[l], id);
            }
        }
    }
}

lm_map_t *eng_lm_object_add_map(nmo_engine_t *engine, lm_object_t *object)
{
    lm_map_t *map = eng_storage_calloc(engine->world_allocator, 1, sizeof(lm_map_t));
    lm_map_t **slot = NULL;
    if (map == NULL || !NMO_ARRAY_PUSH(&object->maps, engine->world_allocator, slot)) {
        eng_storage_free(engine->world_allocator, map);
        return NULL;
    }
    *slot = map;
    return map;
}

/* The lightmap of polygon `pi` of the current entity */
static void generate_polygon(nmo_engine_t *engine, lightmap_t *lm, lm_object_t *object, int32_t pi, float density,
                             int32_t blur, eng_vector_t scale)
{
    lm_poly_t *p = NMO_ARRAY_DATA(lm_poly_t *, &lm->builder->polys)[pi];
    lm->poly = pi;
    const nmo_engine_mesh_t *shape = &lm->shape;
    eng_vector_t box_size = v_sub(p->max, p->min);
    eng_vector_t size = {2.0f * scale.x * box_size.x, 2.0f * scale.y * box_size.y, 2.0f * scale.z * box_size.z};
    float min = size.x;
    int x = 1, y = 2;
    if (min > size.y) {
        min = size.y;
        x = 0, y = 2;
    }
    if (min > size.z) {
        x = 0, y = 1;
    }
    if (v_get(size, y) > v_get(size, x)) {
        int t = x;
        x = y, y = t;
    }
    lm->major_x = x, lm->major_y = y;
    int32_t tw = lm_power2((int32_t)(int64_t)(v_get(size, x) * density));
    tw = tw < 4 ? 4 : tw;
    int32_t th = lm_power2((int32_t)(int64_t)(v_get(size, y) * density));
    th = th < 4 ? 4 : th;
    float inv_w = 1.0f / (float)tw, inv_h = 1.0f / (float)th;
    char *name = eng_lm_name(engine->host_allocator, "%s - face %d", nmo_engine_object_name(engine, lm->entity), pi);
    nmo_object_id_t texture = name != NULL ? eng_create_object(engine, NMO_CID_TEXTURE, name) : 0;
    eng_storage_free(engine->host_allocator, name);
    lm_map_t *map = eng_lm_object_add_map(engine, object);
    if (map == NULL) {
        return;
    }
    map->texture = texture;
    for (size_t j = 0; j < p->vertices.count; j++) {
        lm_vertex_t *v = NULL;
        if (!NMO_ARRAY_PUSH(&map->vertices, engine->world_allocator, v)) {
            return;
        }
        int32_t index = NMO_ARRAY_DATA(int32_t, &p->vertices)[j];
        const nmo_vector_t *pos = &shape->vertices[index].position;
        *v = (lm_vertex_t){pos->x, pos->y, pos->z, 0xFFFFFFFFu, 0u, 0.0f, 0.0f, (uint32_t)index};
        eng_vector_t at = v_of(pos);
        v->u = (v_get(at, x) - v_get(p->min, x)) / v_get(box_size, x);
        v->v = (v_get(at, y) - v_get(p->min, y)) / v_get(box_size, y);
        v->u = inv_w + (1.0f - 2.0f * inv_w) * v->u;
        v->v = inv_h + (1.0f - 2.0f * inv_h) * v->v;
    }
    for (size_t j = 0; j < p->faces.count; j++) {
        const uint16_t *k = &shape->indices[3 * NMO_ARRAY_DATA(int32_t, &p->faces)[j]];
        uint16_t *slot = NULL;
        if (NMO_ARRAY_PUSH(&map->original, engine->world_allocator, slot)) {
            *slot = (uint16_t)NMO_ARRAY_DATA(int32_t, &p->faces)[j];
        }
        for (int c = 0; c < 3; c++) {
            uint16_t position = 0xFFFFu; /* XArray::GetPosition: -1 when missing */
            for (size_t v = 0; v < p->vertices.count; v++) {
                if (NMO_ARRAY_DATA(int32_t, &p->vertices)[v] == k[c]) {
                    position = (uint16_t)v;
                    break;
                }
            }
            if (NMO_ARRAY_PUSH(&map->indices, engine->world_allocator, slot)) {
                *slot = position;
            }
        }
    }
    const eng_matrix_t *world = &eng_entity_at(engine, lm->entity_index)->world;
    eng_vector_t pts[3] = {{0}};
    for (int c = 0; c < 3 && (size_t)c < map->indices.count; c++) {
        uint16_t k = NMO_ARRAY_DATA(uint16_t, &map->indices)[c];
        if (k < map->vertices.count) {
            eng_vector_t local = {NMO_ARRAY_DATA(lm_vertex_t, &map->vertices)[k].x, NMO_ARRAY_DATA(lm_vertex_t, &map->vertices)[k].y, NMO_ARRAY_DATA(lm_vertex_t, &map->vertices)[k].z};
            eng_vector_transform(&pts[c], world, &local);
        }
    }
    lm->plane = plane_from_triangle(pts[0], pts[1], pts[2]);
    for (int c = 0; c < 4; c++) {
        lm->box_world[c] = p->max;
    }
    *v_at(&lm->box_world[0], x) = v_get(p->min, x);
    *v_at(&lm->box_world[0], y) = v_get(p->min, y);
    *v_at(&lm->box_world[1], x) = v_get(p->min, x);
    *v_at(&lm->box_world[3], y) = v_get(p->min, y);
    for (int c = 0; c < 4; c++) {
        eng_vector_t local = lm->box_world[c];
        eng_vector_transform(&lm->box_world[c], world, &local);
    }
    eng_vector_t boxdir = v_normalized(v_cross(v_sub(lm->box_world[3], lm->box_world[0]),
                                               v_sub(lm->box_world[1], lm->box_world[0])));
    for (int c = 0; c < 4; c++) {
        line_plane(lm->box_world[c], boxdir, &lm->plane, &lm->polygon_world[c]);
    }
    filter_world(engine, lm, p->smooth, boxdir);
    if (lm->filtered_lights.count > 0) { /* the lightmap is computed */
        if (!eng_lm_texture_create(engine, texture, tw, th)) {
            return;
        }
        int32_t w = 0, h = 0;
        uint32_t *img = eng_lm_lock(engine, texture, &w, &h);
        if (img == NULL) {
            return;
        }
        const nmo_color_t purple = {1.0f, 0.0f, 1.0f, 0.5f};
        uint32_t fill = nmo_color_to_argb32_fixed(&purple);
        for (int32_t i = 0; i < w * h; i++) {
            img[i] = fill;
        }
        if (p->smooth) {
            compute_smooth(engine, lm, img, w, h);
        } else {
            compute_flat(engine, lm, img, w, h);
        }
        eng_lm_unlock(engine, texture, img);
        if (blur == 0) {
            eng_lm_extend_border(engine, texture);
        }
        for (int32_t i = 0; i < blur; i++) {
            eng_lm_extend_border(engine, texture);
            eng_lm_gaussian_blur(engine, texture);
        }
    } else { /* fully the ambient color */
        if (!eng_lm_texture_create(engine, texture, 2, 2)) {
            return;
        }
        for (size_t j = 0; j < map->vertices.count; j++) {
            NMO_ARRAY_DATA(lm_vertex_t, &map->vertices)[j].u = NMO_ARRAY_DATA(lm_vertex_t, &map->vertices)[j].v = 0.5f;
        }
        int32_t w = 0, h = 0;
        uint32_t *img = eng_lm_lock(engine, texture, &w, &h);
        const nmo_color_t ambient = {lm->ambient[0], lm->ambient[1], lm->ambient[2], lm->ambient[3]};
        uint32_t color = nmo_color_to_argb32_truncated(&ambient);
        for (int32_t i = 0; img != NULL && i < w * h && i < 4; i++) {
            img[i] = color;
        }
        eng_lm_unlock(engine, texture, img);
    }
}

/* LightmapGenerator::Generate: the receivers' lightmaps, `density` texels a unit, sampled
   `super_sampling` squared times a texel, blurred `blur` times; faces within `threshold`
   (a cosine) one polygon */
void eng_lm_generate(nmo_engine_t *engine, lightmap_t *lm, float density, float threshold, int32_t super_sampling,
                        int32_t blur)
{
    eng_lm_clean(engine, lm, true);
    lm->super_sampling = super_sampling;
    lm->inverse_sampling = 1.0f / (float)super_sampling;
    color_of(eng_render_ambient_light(engine), lm->ambient);
    lm->ambient[3] = 1.0f;
    for (size_t r = 0; r < lm->receivers.count; r++) {
        nmo_object_id_t id = NMO_ARRAY_DATA(nmo_object_id_t, &lm->receivers)[r];
        int32_t index = id != 0 ? eng_entity_index(engine, id) : -1;
        nmo_object_id_t mesh = index >= 0 ? eng_lm_entity_mesh(engine, id) : 0;
        if (mesh == 0 || !nmo_engine_mesh(engine, mesh, &lm->shape) || lm->shape.face_count == 0 ||
            !mesh_valid(&lm->shape)) {
            continue;
        }
        lm->entity = id, lm->entity_index = index, lm->mesh = mesh;
        eng_vector_t scale = eng_entity_scale(engine, index, false);
        lm_object_t *object = eng_storage_calloc(engine->world_allocator, 1, sizeof(lm_object_t));
        lm_object_t **slot = NULL;
        if (object == NULL || !NMO_ARRAY_PUSH(&lm->objects, engine->world_allocator, slot)) {
            eng_storage_free(engine->world_allocator, object);
            continue;
        }
        *slot = object;
        object->object = id;
        eng_vector_t *normals = face_normals_of(engine->host_allocator, &lm->shape);
        lm->builder = normals != NULL ? builder_create(engine->host_allocator, &lm->shape, normals) : NULL;
        if (lm->builder == NULL || !builder_simplify(lm->builder, threshold)) {
            char *line = eng_lm_name(engine->host_allocator, "Lightmap does not support object : %s", nmo_engine_object_name(engine, id), 0);
            if (line != NULL) {
                eng_console(engine, line, false);
            }
            eng_storage_free(engine->host_allocator, line);
            if (lm->builder != NULL) {
                builder_free(lm->builder);
            }
            lm->builder = NULL;
            eng_storage_free(engine->host_allocator, normals);
            continue;
        }
        for (int32_t p = 0; p < (int32_t)lm->builder->polys.count; p++) {
            if (NMO_ARRAY_DATA(lm_poly_t *, &lm->builder->polys)[p]->magic == 0) { /* not merged into another since */
                generate_polygon(engine, lm, object, p, density, blur, scale);
            }
        }
        pack_textures(engine, object);
        builder_free(lm->builder);
        lm->builder = NULL;
        eng_storage_free(engine->host_allocator, normals);
    }
}
