/** @file geometry.c Curves and diagnostic geometry. */

#include "effects_internal.h"

bool eng_visuals_push_prim_vertex(nmo_engine_t *engine, const eng_matrix_t *matrix, const prim_vertex_t *src,
                             uint32_t color)
{
    nmo_engine_vertex_t *vertex = NULL;
    if (!((vertex = eng_render_push_vertex(engine)) != NULL)) {
        return false;
    }
    eng_vector_t p, n;
    eng_vector_transform(&p, matrix, &src->p);
    eng_vector_rotate(&n, matrix, &src->n);
    eng_vector_normalize(&n);
    *vertex = (nmo_engine_vertex_t){p.x, p.y, p.z, src->u, src->v, color, n.x, n.y, n.z};
    return true;
}

nmo_engine_draw_t *eng_visuals_push_primitive(nmo_engine_t *engine, nmo_object_id_t object, int32_t first,
                                         eng_vector_t position)
{
    int32_t count = (int32_t)eng_render_vertex_count(engine) - first;
    nmo_engine_draw_t *draw = count > 0 ? eng_render_push(engine) : NULL;
    if (draw == NULL) {
        return NULL;
    }
    draw->kind = NMO_ENGINE_DRAW_PRIMITIVE; /* zeroed but for the render context's stencil */
    draw->object = object;
    draw->first_vertex = first;
    draw->vertex_count = count;
    draw->world[0] = draw->world[5] = draw->world[10] = draw->world[15] = 1.0f;
    draw->world[12] = position.x, draw->world[13] = position.y, draw->world[14] = position.z;
    return draw;
}

static void push_strip(nmo_engine_t *engine, const eng_matrix_t *matrix, const prim_vertex_t *v,
                       const int32_t *indices, int32_t count, uint32_t color)
{
    for (int32_t k = 0; k + 2 < count; k++) {
        int32_t i0 = indices != NULL ? indices[k] : k, i1 = indices != NULL ? indices[k + 1] : k + 1;
        int32_t i2 = indices != NULL ? indices[k + 2] : k + 2;
        if (k & 1) {
            int32_t t = i0;
            i0 = i1;
            i1 = t;
        }
        if (i0 == i1 || i1 == i2 || i0 == i2) {
            continue;
        }
        if (!eng_visuals_push_prim_vertex(engine, matrix, &v[i0], color) ||
            !eng_visuals_push_prim_vertex(engine, matrix, &v[i1], color) ||
            !eng_visuals_push_prim_vertex(engine, matrix, &v[i2], color)) {
            return;
        }
    }
}

/* The inputs of Render Curve as CurveRenderCallback reads them */
typedef struct curve_inputs {
    eng_vector_t up;
    float size[2], texscale[2], offset;
    int32_t tesselation;
    bool lighting;
} curve_inputs_t;

/* RenderPlane: a ribbon Size.x wide each side across Up carried along the curve */
static void curve_plane(nmo_engine_t *engine, const eng_matrix_t *world, const eng_vector_t *points,
                        int32_t tc, eng_vector_t pos, const curve_inputs_t *in, uint32_t color)
{
    prim_vertex_t *v = (prim_vertex_t *)eng_storage_calloc(engine->host_allocator, (size_t)(tc + 1) * 2, sizeof(*v));
    if (v == NULL) {
        return;
    }
    float delta = 1.0f / (float)tc, a = 0.0f;
    eng_vector_t up = in->up;
    for (int32_t i = 0; i <= tc; i++) {
        eng_vector_t old = pos;
        pos = points[i];
        eng_vector_t dir = vec_normalized(vec_sub(pos, old));
        eng_vector_t right = vec_scale(vec_cross_normalized(up, dir), in->size[0]);
        up = vec_cross_normalized(dir, right);
        float u = in->offset + a * in->texscale[0];
        v[2 * i] = (prim_vertex_t){vec_sub(pos, right), {0, 0, 0}, u, 0.0f};
        v[2 * i + 1] = (prim_vertex_t){vec_add(pos, right), {0, 0, 0}, u, in->texscale[1]};
        a += delta;
    }
    push_strip(engine, world, v, NULL, 2 * (tc + 1), color);
    eng_storage_free(engine->host_allocator, v);
}

/* RenderCross: a ribbon Size.x along the up axis, then one Size.y along the right axis, both
   textured the same */
static void curve_cross(nmo_engine_t *engine, const eng_matrix_t *world, const eng_vector_t *points,
                        int32_t tc, eng_vector_t pos, const curve_inputs_t *in, uint32_t color)
{
    prim_vertex_t *v = (prim_vertex_t *)eng_storage_calloc(engine->host_allocator, (size_t)(tc + 1) * 4, sizeof(*v));
    if (v == NULL) {
        return;
    }
    prim_vertex_t *v2 = v + 2 * (tc + 1);
    float delta = 1.0f / (float)tc, a = 0.0f;
    for (int32_t i = 0; i <= tc; i++) {
        eng_vector_t old = pos;
        pos = points[i];
        eng_vector_t dir = vec_normalized(vec_sub(pos, old));
        eng_vector_t right = vec_cross_normalized(in->up, dir);
        eng_vector_t up = vec_cross_normalized(dir, right);
        float u = in->offset + a * in->texscale[0];
        eng_vector_t ux = vec_scale(up, in->size[0]), ry = vec_scale(right, in->size[1]);
        v[2 * i] = (prim_vertex_t){vec_add(pos, ux), {0, 0, 0}, u, 0.0f};
        v[2 * i + 1] = (prim_vertex_t){vec_sub(pos, ux), {0, 0, 0}, u, in->texscale[1]};
        v2[2 * i] = (prim_vertex_t){vec_add(pos, ry), {0, 0, 0}, u, 0.0f};
        v2[2 * i + 1] = (prim_vertex_t){vec_sub(pos, ry), {0, 0, 0}, u, in->texscale[1]};
        a += delta;
    }
    push_strip(engine, world, v, NULL, 2 * (tc + 1), color);
    push_strip(engine, world, v2, NULL, 2 * (tc + 1), color);
    eng_storage_free(engine->host_allocator, v);
}

/* RenderTube: Tube Tesselation rings of the ellipse Size around the curve, a strip between each
   ring and the next, run forth and back */
static void curve_tube(nmo_engine_t *engine, const eng_matrix_t *world, const eng_vector_t *points,
                       int32_t tc, eng_vector_t start, const curve_inputs_t *in, uint32_t color)
{
    int32_t rtc = in->tesselation, n = tc + 1;
    prim_vertex_t *v = (prim_vertex_t *)eng_storage_calloc(engine->host_allocator, (size_t)rtc * (size_t)n, sizeof(*v));
    int32_t *indices = (int32_t *)eng_storage_calloc(engine->host_allocator, (size_t)rtc * 2u * (size_t)n, sizeof(int32_t));
    if (v == NULL || indices == NULL) {
        eng_storage_free(engine->host_allocator, v);
        eng_storage_free(engine->host_allocator, indices);
        return;
    }
    const float pi = 3.1415927f;
    float delta = 1.0f / (float)tc, pdelta = 2.0f * pi / (float)rtc, inv2pi = 1.0f / (2.0f * pi);
    float p = 0.0f;
    for (int32_t j = 0; j < rtc; j++) {
        float a = 0.0f;
        eng_vector_t pos = start;
        float psin = in->size[1] * sinf(p), pcos = in->size[0] * cosf(p);
        for (int32_t i = 0; i <= tc; i++) {
            eng_vector_t old = pos;
            pos = points[i];
            eng_vector_t dir = vec_normalized(vec_sub(pos, old));
            eng_vector_t right = vec_cross_normalized(in->up, dir);
            eng_vector_t up = vec_cross_normalized(dir, right);
            eng_vector_t offset = vec_add(vec_scale(right, pcos), vec_scale(up, psin));
            v[j * n + i] = (prim_vertex_t){vec_add(pos, offset), vec_normalized(offset),
                                           in->offset + a * in->texscale[0], in->texscale[1] * p * inv2pi};
            a += delta;
        }
        p += pdelta;
    }
    int32_t count = 0;
    for (int32_t j = 0; j < rtc; j++) {
        int32_t next = (j + 1) % rtc;
        for (int32_t i = 0; i <= tc; i++) {
            int32_t k = (j & 1) ? tc - i : i;
            indices[count++] = j * n + k;
            indices[count++] = next * n + k;
        }
    }
    push_strip(engine, world, v, indices, count, color);
    eng_storage_free(engine->host_allocator, v);
    eng_storage_free(engine->host_allocator, indices);
}

/* RenderTwoDim: in view space, a ribbon across the curve's projection Size.x wide at the
   render context's scale whatever its depth (the first segment leans to the 13th vertex, the
   one the DLL reads there) */
static void curve_two_dim(nmo_engine_t *engine, const eng_matrix_t *world, const eng_matrix_t *eye,
                          const eng_vector_t *points, int32_t tc, const curve_inputs_t *in,
                          uint32_t color, float width, float height)
{
    prim_vertex_t *v = (prim_vertex_t *)eng_storage_calloc(engine->host_allocator, (size_t)(tc + 1) * 2, sizeof(*v));
    eng_vector_t *view_points = (eng_vector_t *)eng_storage_calloc(engine->host_allocator, (size_t)(tc + 1), sizeof(eng_vector_t));
    if (v == NULL || view_points == NULL) {
        eng_storage_free(engine->host_allocator, v);
        eng_storage_free(engine->host_allocator, view_points);
        return;
    }
    eng_matrix_t to_view;
    eng_matrix_inverse(&to_view, eye);
    for (int32_t i = 0; i <= tc; i++) {
        eng_vector_t w;
        eng_vector_transform(&w, world, &points[i]);
        eng_vector_transform(&view_points[i], &to_view, &w);
    }
    float dx = 1.0f / width, dy = 1.0f / height;
    float delta = 1.0f / (float)tc, a = 0.0f;
    eng_vector_t pos = view_points[0];
    pos = vec_sub(pos, vec_normalized(vec_sub(view_points[tc < 12 ? tc : 12], pos)));
    const eng_vector_t up = {0.0f, 0.0f, 1.0f};
    for (int32_t i = 0; i <= tc; i++) {
        eng_vector_t old = pos;
        pos = view_points[i];
        eng_vector_t dir = vec_normalized(vec_sub(pos, old));
        dir.z = 0.0f;
        eng_vector_t right = vec_scale(vec_cross_normalized(up, dir), in->size[0]);
        right.z = 0.0f;
        right.x *= pos.z * dx;
        right.y *= pos.z * dy;
        float u = in->offset + a * in->texscale[0];
        v[2 * i] = (prim_vertex_t){vec_sub(pos, right), {0, 0, 0}, u, in->texscale[1]};
        v[2 * i + 1] = (prim_vertex_t){vec_add(pos, right), {0, 0, 0}, u, 0.0f};
        a += delta;
    }
    push_strip(engine, eye, v, NULL, 2 * (tc + 1), color);
    eng_storage_free(engine->host_allocator, v);
    eng_storage_free(engine->host_allocator, view_points);
}

/* RenderLine: the curve's line mesh in the material's color, unlit and untextured */
static void curve_line(nmo_engine_t *engine, const eng_matrix_t *world, const eng_vector_t *points,
                       int32_t tc, uint32_t color)
{
    for (int32_t i = 0; i < tc; i++) {
        prim_vertex_t a = {points[i], {0, 0, 0}, 0.0f, 0.0f};
        prim_vertex_t b = {points[i + 1], {0, 0, 0}, 0.0f, 0.0f};
        if (!eng_visuals_push_prim_vertex(engine, world, &a, color) || !eng_visuals_push_prim_vertex(engine, world, &b, color)) {
            return;
        }
    }
}

enum { CURVE_PLANE, CURVE_CROSS, CURVE_TUBE, CURVE_TWODIM, CURVE_LINE };

/*
 * CurveRenderCallback: the curve's line mesh drawn as Render Mode says, with
 * Material set as current and its diffuse color on the vertices (white
 * without one). It runs as the curve renders: after the opaque entities, or
 * with the transparent ones when the curve renders last.
 */

void eng_visuals_draw_curve(nmo_engine_t *engine, const visuals_callback_t *callback,
                       const eng_render_args_t *args)
{
    nmo_engine_block_t handle = {engine, callback->node};
    blk_t *b = &handle;
    const nmo_engine_curve_ports_t *ports = &eng_visuals_state(engine)->ports.curve;
    int32_t index = eng_entity_index(engine, callback->target);
    if (index < 0 || nmo_world_class(engine->world, callback->target) != NMO_CID_CURVE ||
        !eng_render_entity_drawn(engine, callback->target)) {
        return;
    }
    nmo_object_id_t material = nmo_engine_block_get_input_object(b, ports->material);
    nmo_engine_material_t m;
    float diffuse[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    if (material != 0 && nmo_engine_material(engine, material, &m)) {
        memcpy(diffuse, m.diffuse, sizeof(diffuse));
    } else {
        material = 0;
    }
    uint32_t color = rgbaf_to_color(diffuse);
    curve_inputs_t in = {.size = {1.0f, 1.0f}, .texscale = {1.0f, 1.0f}};
    nmo_engine_block_get_input_value(b, ports->size, in.size, sizeof(in.size));
    nmo_engine_block_get_input_value(b, ports->texture_scale, in.texscale, sizeof(in.texscale));
    in.offset = get_in_float(b, ports->offset, 0.0f);
    in.up = get_in_vector(b, ports->up, 0.0f, 1.0f, 0.0f);
    in.lighting = get_in_int(b, ports->lighting, 0) != 0;
    in.tesselation = get_in_int(b, ports->tessellation, 3);
    in.tesselation = in.tesselation < 3 ? 3 : in.tesselation;
    int32_t mode = get_local_int(b, ports->mode, CURVE_CROSS);

    eng_vector_t *points = NULL;
    int32_t count = 0;
    if (!eng_curve_mesh_points(engine, callback->target, &points, &count)) {
        return;
    }
    int32_t tc = count - 1;
    eng_vector_t ahead, start;
    eng_curve_local_position(engine, callback->target, 0.01f, &ahead);
    eng_curve_local_position(engine, callback->target, 0.0f, &start);
    eng_vector_t before = vec_sub(start, vec_normalized(vec_sub(ahead, start)));

    const eng_entity_t *entity = eng_entity_at(engine, index);
    eng_matrix_t world = entity->world;
    eng_matrix_t eye;
    memcpy(eye.m, args->view, sizeof(eye.m));
    int32_t first = (int32_t)eng_render_vertex_count(engine);
    switch (mode) {
    case CURVE_PLANE: curve_plane(engine, &world, points, tc, before, &in, color); break;
    case CURVE_CROSS: curve_cross(engine, &world, points, tc, before, &in, color); break;
    case CURVE_TUBE: curve_tube(engine, &world, points, tc, before, &in, color); break;
    case CURVE_TWODIM:
        curve_two_dim(engine, &world, &eye, points, tc, &in, color, args->width, args->height);
        break;
    case CURVE_LINE: curve_line(engine, &world, points, tc, color); break;
    default: break;
    }
    eng_storage_free(engine->host_allocator, points);
    eng_vector_t position = {world.m[3][0], world.m[3][1], world.m[3][2]};
    nmo_engine_draw_t *draw = eng_visuals_push_primitive(engine, callback->target, first, position);
    if (draw == NULL) {
        return;
    }
    entity = eng_entity_at(engine, index);
    draw->material = material;
    draw->lines = mode == CURVE_LINE;
    draw->lit = mode == CURVE_TUBE && in.lighting;
    draw->two_sided = mode == CURVE_TUBE || mode == CURVE_TWODIM; /* VXCULL_NONE */
    draw->transparent = (entity->moveable_flags & VX_MOVEABLE_RENDERLAST) != 0 &&
                        (entity->moveable_flags & VX_MOVEABLE_RENDERFIRST) == 0;
}

static void box_transform(eng_vector_t *min, eng_vector_t *max, const eng_matrix_t *m)
{
    const float low[3] = {min->x, min->y, min->z}, high[3] = {max->x, max->y, max->z};
    eng_vector_t center = {(low[0] + high[0]) * 0.5f, (low[1] + high[1]) * 0.5f, (low[2] + high[2]) * 0.5f};
    eng_vector_t c;
    eng_vector_transform(&c, m, &center);
    float half[3];
    for (int k = 0; k < 3; k++) {
        half[k] = (fabsf((high[0] - low[0]) * m->m[0][k]) + fabsf((high[1] - low[1]) * m->m[1][k]) +
                   fabsf((high[2] - low[2]) * m->m[2][k])) * 0.5f;
    }
    *min = (eng_vector_t){c.x - half[0], c.y - half[1], c.z - half[2]};
    *max = (eng_vector_t){c.x + half[0], c.y + half[1], c.z + half[2]};
}

static uint32_t input_color(blk_t *b, int pos)
{
    float color[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    nmo_engine_block_get_input_value(b, pos, color, sizeof(color));
    return rgbaf_to_color(color);
}

static void info_box(nmo_engine_t *engine, blk_t *b, int32_t index, eng_vector_t position)
{
    const nmo_engine_object_info_ports_t *ports = &eng_visuals_state(engine)->ports.object_info;
    bool local = get_in_int(b, ports->local_box, 0) != 0, hierarchical = get_in_int(b, ports->hierarchical_box, 0) != 0;
    const eng_matrix_t *world = &eng_entity_at(engine, index)->world;
    eng_vector_t min, max;
    bool valid;
    if (hierarchical) {
        valid = eng_entity_hierarchical_box(engine, index, &min, &max);
        if (valid && local) {
            eng_matrix_t inverse;
            eng_matrix_inverse(&inverse, world);
            box_transform(&min, &max, &inverse);
        }
    } else {
        valid = local ? eng_entity_local_box(engine, index, &min, &max)
                      : eng_entity_world_box(engine, index, &min, &max);
    }
    if (!valid) {
        return;
    }
    eng_matrix_t identity = {{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}}};
    const eng_matrix_t *matrix = local ? &eng_entity_at(engine, index)->world : &identity;
    uint32_t color = input_color(b, ports->box_color);
    const eng_vector_t corners[8] = {
        {min.x, min.y, min.z}, {max.x, min.y, min.z}, {max.x, max.y, min.z}, {min.x, max.y, min.z},
        {min.x, min.y, max.z}, {max.x, min.y, max.z}, {max.x, max.y, max.z}, {min.x, max.y, max.z}};
    static const int edges[24] = {0, 1, 0, 3, 2, 1, 2, 3, 2, 6, 6, 7, 6, 5, 5, 1, 5, 4, 4, 7, 4, 0, 7, 3};
    int32_t first = (int32_t)eng_render_vertex_count(engine);
    for (int i = 0; i < 24; i++) {
        prim_vertex_t v = {corners[edges[i]], {0, 0, 0}, 0.0f, 0.0f};
        if (!eng_visuals_push_prim_vertex(engine, matrix, &v, color)) {
            return;
        }
    }
    nmo_engine_draw_t *draw = eng_visuals_push_primitive(engine, eng_entity_at(engine, index)->id, first, position);
    if (draw != NULL) {
        draw->lines = true;
        draw->post = true;
    }
}

static void info_normals(nmo_engine_t *engine, blk_t *b, int32_t index, const nmo_engine_mesh_t *mesh,
                         bool faces, eng_vector_t position)
{
    const nmo_engine_object_info_ports_t *ports = &eng_visuals_state(engine)->ports.object_info;
    uint32_t color = input_color(b, faces ? ports->face_color : ports->vertex_color);
    float size = get_in_float(b, faces ? ports->face_size : ports->vertex_size, 1.0f);
    nmo_object_id_t material = local_object(b, faces ? ports->face_material : ports->vertex_material);
    nmo_engine_material_t m;
    if (material != 0 && !nmo_engine_material(engine, material, &m)) {
        material = 0;
    }
    const eng_matrix_t *world = &eng_entity_at(engine, index)->world;
    int32_t count = faces ? mesh->face_count : mesh->vertex_count;
    int32_t first = (int32_t)eng_render_vertex_count(engine);
    for (int32_t i = 0; i < count; i++) {
        eng_vector_t from, normal, lit_normal;
        if (faces) {
            const nmo_vector_t *n = &mesh->faces[i].normal;
            const uint16_t *f = &mesh->indices[3 * i];
            eng_vector_t sum = {0, 0, 0};
            for (int k = 0; k < 3; k++) {
                const nmo_vector_t *p = &mesh->vertices[f[k]].position;
                sum = vec_add(sum, (eng_vector_t){p->x, p->y, p->z});
            }
            from = vec_scale(sum, 0.33333f);
            normal = (eng_vector_t){n->x, n->y, n->z};
            lit_normal = from;
        } else {
            const nmo_vertex_t *v = &mesh->vertices[i];
            from = (eng_vector_t){v->position.x, v->position.y, v->position.z};
            normal = (eng_vector_t){v->normal.x, v->normal.y, v->normal.z};
            lit_normal = vec_normalized(normal);
        }
        prim_vertex_t a = {from, lit_normal, 0.0f, 0.0f};
        prim_vertex_t c = {vec_add(from, vec_scale(normal, size)), lit_normal, 0.0f, 0.0f};
        if (!eng_visuals_push_prim_vertex(engine, world, &a, color) || !eng_visuals_push_prim_vertex(engine, world, &c, color)) {
            return;
        }
    }
    nmo_engine_draw_t *draw = eng_visuals_push_primitive(engine, eng_entity_at(engine, index)->id, first, position);
    if (draw != NULL) {
        draw->lines = true;
        draw->post = true;
        draw->material = material;
        draw->lit = material != 0;
    }
}

static void info_sphere(nmo_engine_t *engine, blk_t *b, int32_t index, nmo_object_id_t mesh,
                        eng_vector_t position)
{
    eng_vector_t center;
    float radius = 0.0f;
    if (!eng_mesh_sphere(engine, mesh, &center, &radius)) {
        return;
    }
    const nmo_engine_object_info_ports_t *ports = &eng_visuals_state(engine)->ports.object_info;
    uint32_t color = input_color(b, ports->sphere_color);
    const eng_matrix_t *world = &eng_entity_at(engine, index)->world;
    const int count = 32;
    float delta = 3.1415927f * 2.0f / (float)(count - 1);
    int32_t first = (int32_t)eng_render_vertex_count(engine);
    for (int axis0 = 0, axis1 = 1, circle = 0; circle < 3; circle++) {
        prim_vertex_t points[32];
        float t = 0.0f;
        for (int j = 0; j < count; j++, t += delta) {
            float p[3] = {center.x, center.y, center.z};
            p[axis0] += radius * cosf(t);
            p[axis1] += radius * sinf(t);
            points[j] = (prim_vertex_t){{p[0], p[1], p[2]}, {0, 0, 0}, 0.0f, 0.0f};
        }
        for (int j = 0; j + 1 < count; j++) {
            if (!eng_visuals_push_prim_vertex(engine, world, &points[j], color) ||
                !eng_visuals_push_prim_vertex(engine, world, &points[j + 1], color)) {
                return;
            }
        }
        axis0++;
        axis1 = axis1 == 2 ? 0 : axis1 + 1;
    }
    nmo_engine_draw_t *draw = eng_visuals_push_primitive(engine, eng_entity_at(engine, index)->id, first, position);
    if (draw != NULL) {
        draw->lines = true;
        draw->post = true;
    }
}

void eng_visuals_draw_info(nmo_engine_t *engine, int32_t node)
{
    nmo_engine_block_t handle = {engine, node};
    blk_t *b = &handle;
    const nmo_engine_object_info_ports_t *ports = &eng_visuals_state(engine)->ports.object_info;
    nmo_object_id_t target = nmo_engine_block_target(b);
    int32_t index = eng_entity_index(engine, target);
    if (index < 0) {
        return;
    }
    const eng_matrix_t *world = &eng_entity_at(engine, index)->world;
    eng_vector_t position = {world->m[3][0], world->m[3][1], world->m[3][2]};
    if (get_in_int(b, ports->box, 1) != 0) {
        info_box(engine, b, index, position);
    }
    nmo_object_id_t mesh_id = nmo_engine_entity_mesh_id(engine, target);
    nmo_engine_mesh_t mesh = {0};
    bool has_mesh = mesh_id != 0 && nmo_engine_mesh(engine, mesh_id, &mesh);
    if (has_mesh && get_in_int(b, ports->vertex_normals, 0) != 0) {
        info_normals(engine, b, index, &mesh, false, position);
    }
    if (has_mesh && get_in_int(b, ports->face_normals, 0) != 0) {
        info_normals(engine, b, index, &mesh, true, position);
    }
    if (has_mesh && get_in_int(b, ports->sphere, 0) != 0) {
        info_sphere(engine, b, index, mesh_id, position);
    }
}
