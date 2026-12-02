/** @file marks.c Surface mark geometry and lifetime. */

#include "effects_internal.h"

#define MARK_SINGLE 0
#define MARK_BAND_START 1
#define MARK_BAND_IN 2
#define MARK_BAND_END 3
#define MARK_STYLE 3
#define MARK_STANDARD_UVS 4
#define MARK_EPSILON 1.1920929e-7f

static visuals_marks_t *mark_system(nmo_engine_t *engine, int32_t node)
{
    visuals_t *visuals = eng_visuals_state(engine);
    for (size_t i = 0; i < visuals->mark_systems.count; i++) {
        if (NMO_ARRAY_DATA(visuals_marks_t, &visuals->mark_systems)[i].node == node) {
            return &NMO_ARRAY_DATA(visuals_marks_t, &visuals->mark_systems)[i];
        }
    }
    visuals_marks_t *marks = NULL;
    if (!NMO_ARRAY_PUSH(&visuals->mark_systems, engine->world_allocator, marks)) {
        return NULL;
    }
    memset(marks, 0, sizeof(*marks));
    marks->node = node;
    marks->free = -1;
    return marks;
}

static void marks_clear(visuals_marks_t *marks)
{
    for (int32_t i = 0; i < marks->size; i++) {
        marks->pool[i].next = i + 1 < marks->size ? i + 1 : -1;
    }
    marks->free = marks->size > 0 ? 0 : -1;
    marks->count = 0;
    marks->lists.count = 0;
}

static void marks_check_size(nmo_engine_t *engine, visuals_marks_t *marks, int32_t size)
{
    size = size > 0 ? size : 0;
    if (size == marks->size) {
        return;
    }
    visuals_mark_t *pool = size > 0 ? eng_storage_calloc(engine->world_allocator, (size_t)size, sizeof(visuals_mark_t)) : NULL;
    eng_storage_free(engine->world_allocator, marks->pool);
    marks->pool = pool;
    marks->size = pool != NULL ? size : 0;
    marks_clear(marks);
}

static int32_t marks_list(nmo_engine_t *engine, visuals_marks_t *marks, nmo_object_id_t material)
{
    for (size_t i = 0; i < marks->lists.count; i++) {
        if (NMO_ARRAY_DATA(visuals_mark_list_t, &marks->lists)[i].material == material) {
            return (int32_t)i;
        }
    }
    visuals_mark_list_t *list = NULL;
    if (!NMO_ARRAY_PUSH(&marks->lists, engine->world_allocator, list)) {
        return -1;
    }
    *list = (visuals_mark_list_t){material, -1, -1};
    return (int32_t)marks->lists.count - 1;
}

static int32_t marks_free_last(visuals_marks_t *marks, visuals_mark_list_t *list)
{
    if (list->first < 0) {
        return -1;
    }
    int32_t m = list->last;
    visuals_mark_t *mark = &marks->pool[m];
    if (list->first == list->last) {
        list->first = list->last = -1;
        return m;
    }
    if ((mark->mode & MARK_STYLE) == MARK_BAND_START && mark->prev >= 0) {
        marks->pool[mark->prev].mode = MARK_BAND_START;
    }
    marks->pool[mark->prev].next = mark->next;
    list->last = mark->prev;
    if (mark->next >= 0) {
        marks->pool[mark->next].prev = mark->prev;
    }
    mark->next = mark->prev = -1;
    return m;
}

static void marks_add_new(visuals_marks_t *marks, visuals_mark_list_t *list, int32_t m)
{
    visuals_mark_t *mark = &marks->pool[m];
    mark->prev = -1;
    mark->next = list->first;
    if (list->first >= 0) {
        marks->pool[list->first].prev = m;
    } else {
        list->last = m;
    }
    list->first = m;
}

static void marks_set_color(visuals_mark_t *mark, const float color[4], float fade_time)
{
    memcpy(mark->color, color, sizeof(mark->color));
    const nmo_color_t c = {color[0], color[1], color[2], color[3]};
    mark->packed = nmo_color_to_argb32_truncated(&c);
    mark->delta_alpha = -color[3] / fade_time;
}

static void marks_add_single(nmo_engine_t *engine, visuals_marks_t *marks, eng_vector_t point, eng_vector_t normal,
                             nmo_object_id_t ref, const float color[4], float size, float life,
                             nmo_object_id_t material, float fade_time, const float uvs[4], float offset)
{
    if (marks->free < 0) {
        return;
    }
    int32_t l = marks_list(engine, marks, material);
    if (l < 0) {
        return;
    }
    int32_t m = marks->free;
    marks->free = marks->pool[m].next;
    marks->count++;
    marks_add_new(marks, &NMO_ARRAY_DATA(visuals_mark_list_t, &marks->lists)[l], m);
    visuals_mark_t *mark = &marks->pool[m];
    mark->entity = ref;
    int32_t index = ref != 0 ? eng_entity_index(engine, ref) : -1;
    eng_vector_t scale = {1.0f, 1.0f, 1.0f};
    if (index >= 0) {
        scale = eng_entity_scale(engine, index, false);
        offset /= nmo_vector_magnitude(&scale);
        scale = vec_xyz(1.0f / scale.x, 1.0f / scale.y, 1.0f / scale.z);
    }
    point = vec_add(point, vec_scale(normal, offset));
    float half = size * 0.5f;
    eng_vector_t y = {0.0f, 1.0f, 0.0f};
    eng_vector_t v = fabsf(normal.x) < MARK_EPSILON && fabsf(normal.z) < MARK_EPSILON
                         ? vec_xyz(0.0f, 0.0f, 1.0f)
                         : vec_cross_normalized(y, normal);
    eng_vector_t w = vec_cross_normalized(normal, v);
    v = vec_scale(v, half);
    w = vec_scale(w, half);
    if (index >= 0) {
        v = vec_xyz(v.x * scale.x, v.y * scale.y, v.z * scale.z);
        w = vec_xyz(w.x * scale.x, w.y * scale.y, w.z * scale.z);
    }
    mark->positions[0] = vec_add(vec_add(point, v), w);
    mark->positions[1] = vec_add(vec_sub(point, v), w);
    mark->positions[2] = vec_sub(vec_add(point, v), w);
    mark->positions[3] = vec_sub(vec_sub(point, v), w);
    mark->lifespan = life;
    mark->fade_time = fade_time;
    marks_set_color(mark, color, fade_time);
    mark->mode = MARK_SINGLE;
    if (uvs[0] == uvs[2] || uvs[3] == uvs[1]) { /* VxRect::IsEmpty */
        mark->mode |= MARK_STANDARD_UVS;
    } else {
        memcpy(mark->uvs, uvs, sizeof(mark->uvs));
    }
}

static void marks_add_band(nmo_engine_t *engine, visuals_marks_t *marks, eng_vector_t point, eng_vector_t normal,
                           nmo_object_id_t ref, const float color[4], float size, float life, float fade_time,
                           bool last, nmo_object_id_t material, float offset)
{
    int32_t index = ref != 0 ? eng_entity_index(engine, ref) : -1;
    if (index >= 0) {
        eng_vector_t p = point, n = normal;
        eng_vector_transform(&point, &eng_entity_at(engine, index)->world, &p);
        eng_vector_rotate(&normal, &eng_entity_at(engine, index)->world, &n);
    }
    if (normal.x == 0.0f && normal.y == 0.0f && normal.z == 0.0f) {
        normal = vec_xyz(0.0f, 1.0f, 0.0f);
    }
    normal = vec_normalized(normal);
    point = vec_add(point, vec_scale(normal, offset));
    int32_t l = marks_list(engine, marks, material);
    if (l < 0) {
        return;
    }
    int32_t old = NMO_ARRAY_DATA(visuals_mark_list_t, &marks->lists)[l].first;
    bool first = true, second = false;
    eng_vector_t last_position = {0.0f, 0.0f, 0.0f};
    if (old >= 0 && (marks->pool[old].mode & MARK_STYLE) != MARK_BAND_END) {
        second = (marks->pool[old].mode & MARK_STYLE) == MARK_BAND_START;
        first = false;
        last_position = marks->pool[old].positions[2];
        eng_vector_t d = vec_sub(last_position, point);
        if (d.x * d.x + d.y * d.y + d.z * d.z <= 0.01f) {
            return; /* not moved enough */
        }
    }
    if (first && last) {
        return;
    }
    int32_t m = marks->free;
    if (m >= 0) {
        marks->free = marks->pool[m].next;
        marks->count++;
    } else {
        m = marks_free_last(marks, &NMO_ARRAY_DATA(visuals_mark_list_t, &marks->lists)[l]);
        if (m < 0) {
            return;
        }
    }
    marks_add_new(marks, &NMO_ARRAY_DATA(visuals_mark_list_t, &marks->lists)[l], m);
    visuals_mark_t *mark = &marks->pool[m];
    float half = size * 0.5f;
    eng_vector_t dir = first ? vec_xyz(0.0f, 1.0f, 0.0f) : vec_normalized(vec_sub(point, last_position));
    eng_vector_t v = vec_scale(vec_cross_normalized(dir, normal), half);
    mark->positions[0] = vec_add(point, v);
    mark->positions[1] = vec_sub(point, v);
    mark->positions[2] = point;
    mark->lifespan = life;
    mark->fade_time = fade_time;
    if (second && old != m) {
        marks->pool[old].positions[0] = vec_add(marks->pool[old].positions[2], v);
        marks->pool[old].positions[1] = vec_sub(marks->pool[old].positions[2], v);
    }
    if (!first && mark->next >= 0) {
        const visuals_mark_t *before = &marks->pool[mark->next];
        float start = (before->uvs[0] + before->uvs[2]) * 0.5f;
        eng_vector_t from = before->positions[2];
        eng_vector_t d = vec_normalized(vec_sub(mark->positions[2], from));
        eng_vector_t p1 = vec_sub(mark->positions[1], from), p0 = vec_sub(mark->positions[0], from);
        mark->uvs[0] = start + p1.x * d.x + p1.y * d.y + p1.z * d.z;
        mark->uvs[2] = start + p0.x * d.x + p0.y * d.y + p0.z * d.z;
    } else {
        mark->uvs[0] = mark->uvs[2] = 0.0f;
    }
    marks_set_color(mark, color, fade_time);
    mark->mode = first ? MARK_BAND_START : last ? MARK_BAND_END : MARK_BAND_IN;
}

static void marks_update(visuals_marks_t *marks, float delta)
{
    for (size_t l = 0; l < marks->lists.count;) {
        visuals_mark_list_t *list = &NMO_ARRAY_DATA(visuals_mark_list_t, &marks->lists)[l];
        int32_t m = list->first;
        while (m >= 0) {
            visuals_mark_t *mark = &marks->pool[m];
            if (mark->lifespan < 0.0f) {
                if ((mark->mode & MARK_STYLE) == MARK_BAND_START && mark->prev >= 0) {
                    marks->pool[mark->prev].mode = MARK_BAND_START;
                }
                int32_t next = mark->next;
                if (mark->prev >= 0) {
                    marks->pool[mark->prev].next = mark->next;
                } else {
                    list->first = mark->next;
                }
                if (mark->next >= 0) {
                    marks->pool[mark->next].prev = mark->prev;
                } else {
                    list->last = mark->prev;
                }
                mark->next = marks->free;
                marks->free = m;
                marks->count--;
                m = next;
                continue;
            }
            if (fabsf(mark->lifespan) > MARK_EPSILON) { /* not a mark forever */
                mark->lifespan -= delta;
                if (fabsf(mark->lifespan) < MARK_EPSILON) {
                    mark->lifespan -= 1.0f;
                }
                if (mark->lifespan < mark->fade_time) {
                    mark->color[3] += mark->delta_alpha * delta;
                    const nmo_color_t c = {mark->color[0], mark->color[1], mark->color[2], mark->color[3]};
                    mark->packed = nmo_color_to_argb32_truncated(&c);
                }
            }
            m = mark->next;
        }
        if (list->first < 0) {
            memmove(list, list + 1, (marks->lists.count - l - 1) * sizeof(*list));
            marks->lists.count--;
        } else {
            l++;
        }
    }
}

void eng_visuals_draw_marks(nmo_engine_t *engine, const visuals_callback_t *callback, bool transparent)
{
    nmo_engine_block_t handle = {engine, callback->node};
    visuals_marks_t *marks = mark_system(engine, callback->node);
    if (marks == NULL) {
        return;
    }
    marks_update(marks, engine->delta);
    static const float single_uvs[8] = {0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f};
    float factor = eng_visuals_state(engine)->callbacks->marks_depth_bias(&handle);
    size_t capacity = (size_t)(marks->count > 0 ? marks->count : 1) * 4u;
    prim_vertex_t *vertices = (prim_vertex_t *)eng_storage_calloc(engine->host_allocator, capacity, sizeof(prim_vertex_t));
    uint32_t *colors = (uint32_t *)eng_storage_calloc(engine->host_allocator, capacity, sizeof(uint32_t));
    int32_t *indices = (int32_t *)eng_storage_calloc(engine->host_allocator, capacity / 4u * 6u, sizeof(int32_t));
    eng_matrix_t identity;
    eng_matrix_identity(&identity);
    for (size_t l = 0; vertices != NULL && colors != NULL && indices != NULL && l < marks->lists.count; l++) {
        const visuals_mark_list_t *list = &NMO_ARRAY_DATA(visuals_mark_list_t, &marks->lists)[l];
        int32_t vertex_count = 0, index_count = 0;
        for (int32_t m = list->first; m >= 0; m = marks->pool[m].next) {
            visuals_mark_t *mark = &marks->pool[m];
            if ((mark->mode & MARK_STYLE) == MARK_SINGLE) {
                eng_vector_t corners[4];
                memcpy(corners, mark->positions, sizeof(corners));
                if (mark->entity != 0) {
                    int32_t index = eng_entity_index(engine, mark->entity);
                    if (index < 0 || eng_entity_at(engine, index)->destroyed) {
                        mark->lifespan = -1.0f; /* its referential was destroyed */
                        continue;
                    }
                    if (eng_entity_all_outside_frustum(engine, index)) {
                        continue; /* its entity was not rendered */
                    }
                    for (int k = 0; k < 4; k++) {
                        eng_vector_transform(&corners[k], &eng_entity_at(engine, index)->world,
                                             &mark->positions[k]);
                    }
                }
                for (int k = 0; k < 4 && (size_t)vertex_count + 4u <= capacity; k++) {
                    prim_vertex_t *v = &vertices[vertex_count + k];
                    v->p = corners[k];
                    v->n = vec_xyz(0.0f, 0.0f, 0.0f);
                    if (mark->mode & MARK_STANDARD_UVS) {
                        v->u = single_uvs[k * 2];
                        v->v = single_uvs[k * 2 + 1];
                    } else {
                        v->u = (k & 1) ? mark->uvs[2] : mark->uvs[0];
                        v->v = (k & 2) ? mark->uvs[3] : mark->uvs[1];
                    }
                    colors[vertex_count + k] = mark->packed;
                }
                const int32_t quad[6] = {0, 1, 2, 1, 3, 2};
                for (int k = 0; k < 6; k++) {
                    indices[index_count++] = vertex_count + quad[k];
                }
                vertex_count += 4;
            } else {
                const nmo_color_t c = {mark->color[0], mark->color[1], mark->color[2], mark->color[3]};
                uint32_t color = nmo_color_to_argb32_truncated(&c);
                for (int k = 0; k < 2; k++) {
                    prim_vertex_t *v = &vertices[vertex_count + k];
                    v->p = mark->positions[k];
                    v->n = vec_xyz(0.0f, 0.0f, 0.0f);
                    v->u = (float)k;
                    v->v = factor * mark->uvs[k * 2];
                    colors[vertex_count + k] = color;
                }
                if ((mark->mode & MARK_STYLE) != MARK_BAND_START) { /* joined to the mark before it */
                    const int32_t band[6] = {0, 2, 1, 2, 3, 1};
                    for (int k = 0; k < 6; k++) {
                        indices[index_count++] = vertex_count + band[k];
                    }
                }
                vertex_count += 2;
            }
        }
        if (vertex_count <= 2) {
            continue;
        }
        int32_t first = (int32_t)eng_render_vertex_count(engine);
        for (int32_t t = 0; t + 2 < index_count; t += 3) {
            if (indices[t] >= vertex_count || indices[t + 1] >= vertex_count || indices[t + 2] >= vertex_count) {
                continue; /* a band joined to nothing drawn */
            }
            for (int k = 0; k < 3; k++) {
                eng_visuals_push_prim_vertex(engine, &identity, &vertices[indices[t + k]], colors[indices[t + k]]);
            }
        }
        nmo_engine_draw_t *draw = eng_visuals_push_primitive(engine, callback->target, first, vertices[0].p);
        if (draw != NULL) {
            draw->material = nmo_world_has(engine->world, list->material) ? list->material : 0;
            draw->two_sided = true;
            draw->projection_z_scale = 1.001f;
            draw->transparent = transparent;
        }
    }
    eng_storage_free(engine->host_allocator, vertices);
    eng_storage_free(engine->host_allocator, colors);
    eng_storage_free(engine->host_allocator, indices);
}

static void draw_marks_after(nmo_engine_t *engine, nmo_object_id_t entity, int32_t node, bool transparent)
{
    const visuals_callback_t callback = {node, entity};
    eng_visuals_draw_marks(engine, &callback, transparent);
}

bool nmo_engine_block_prepare_marks(nmo_engine_block_t *block)
{
    return mark_system(block->engine, block->node) != NULL;
}

void nmo_engine_block_clear_marks(nmo_engine_block_t *block)
{
    visuals_marks_t *marks = mark_system(block->engine, block->node);
    if (marks != NULL) {
        marks_clear(marks);
    }
}

void nmo_engine_block_resize_marks(nmo_engine_block_t *block, int32_t capacity)
{
    visuals_marks_t *marks = mark_system(block->engine, block->node);
    if (marks != NULL) {
        marks_check_size(block->engine, marks, capacity);
    }
}

void nmo_engine_block_draw_marks_after_entity(nmo_engine_block_t *block, nmo_object_id_t entity)
{
    nmo_engine_t *engine = block->engine;
    if (nmo_world_class(engine->world, entity) == NMO_CID_3DENTITY) {
        const eng_vector_t low = {-10000.0f, -10000.0f, -10000.0f};
        const eng_vector_t high = {10000.0f, 10000.0f, 10000.0f};
        eng_entity_set_user_box(engine, eng_entity_index(engine, entity), &low, &high, true);
    }
    eng_entity_callback_t callback = {entity, ENG_ENTITY_POST_RENDER, draw_marks_after, block->node, true, NULL};
    eng_add_entity_callback(engine, &callback);
}

void nmo_engine_block_add_mark(nmo_engine_block_t *block, const nmo_engine_surface_mark_t *mark)
{
    nmo_engine_t *engine = block->engine;
    visuals_marks_t *marks = mark_system(engine, block->node);
    if (marks == NULL) {
        return;
    }
    if (mark->band) {
        marks_add_band(engine, marks, mark->point, mark->normal, mark->reference, mark->color,
                       mark->size, mark->lifespan, mark->fade_time, mark->end_band, mark->material, mark->offset);
    } else {
        marks_add_single(engine, marks, mark->point, mark->normal, mark->reference, mark->color,
                         mark->size, mark->lifespan, mark->material, mark->fade_time, mark->uv, mark->offset);
    }
}
