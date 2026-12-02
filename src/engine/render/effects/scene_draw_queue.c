/** @file scene_draw_queue.c Material replacements, lens flares and stencil volume draws. */

#include "effects_internal.h"

#include <string.h>

/* A material swapped while an entity (Per Object) or a mesh renders this frame */
typedef struct material_draw_swap {
    nmo_object_id_t entity, mesh;
    nmo_object_id_t from, to;
} material_draw_swap_t;

typedef struct queued_lens_flare {
    int32_t node;
    nmo_engine_lens_flare_read_fn read;
} queued_lens_flare_t;

typedef struct queued_stencil_volume {
    int32_t node;
    const nmo_engine_stencil_volume_callbacks_t *callbacks;
} queued_stencil_volume_t;

typedef struct scene_draw_queue {
    nmo_array_t /* material_draw_swap_t */ replaces;
    nmo_array_t /* queued_lens_flare_t */ flares; /* Lens Flare blocks with this frame's post render callback */
    nmo_array_t /* queued_stencil_volume_t */ shadows; /* ShadowStencil blocks with this frame's post render callback */
} scene_draw_queue_t;

static void lens_flare_render(nmo_engine_t *engine, queued_lens_flare_t item);
static void shadow_stencil_render(nmo_engine_t *engine, queued_stencil_volume_t item);

static void scene_draw_queue_destroy(nmo_engine_t *engine, void *state)
{
    eng_storage_free(engine->world_allocator, ((scene_draw_queue_t *)state)->replaces.data);
    eng_storage_free(engine->world_allocator, ((scene_draw_queue_t *)state)->flares.data);
    eng_storage_free(engine->world_allocator, ((scene_draw_queue_t *)state)->shadows.data);
}

/* The temporary render callbacks of this frame: the draws of the entity (its own render) or of
   the mesh (any entity's) take the swap; gone after the frame */
static void scene_draw_queue_render(nmo_engine_t *engine, void *state, eng_render_stage_t stage, const eng_render_args_t *args)
{
    scene_draw_queue_t *queue = (scene_draw_queue_t *)state;
    if (stage != ENG_RENDER_SCENE || args->pass) {
        return;
    }
    for (size_t r = 0; r < queue->replaces.count; r++) {
        const material_draw_swap_t *swap = &NMO_ARRAY_DATA(material_draw_swap_t, &queue->replaces)[r];
        size_t draw_count = 0;
        nmo_engine_draw_t *draws = eng_render_draws(engine, &draw_count);
        for (size_t d = 0; d < draw_count; d++) {
            nmo_engine_draw_t *draw = &draws[d];
            if (draw->kind != NMO_ENGINE_DRAW_MESH || swap->from == 0 ||
                (swap->entity != 0 ? draw->object != swap->entity : draw->mesh != swap->mesh)) {
                continue;
            }
            draw->replaced_material = swap->from;
            draw->replacing_material = swap->to;
        }
    }
    queue->replaces.count = 0;
    for (size_t f = 0; f < queue->flares.count; f++) {
        lens_flare_render(engine, NMO_ARRAY_DATA(queued_lens_flare_t, &queue->flares)[f]);
    }
    queue->flares.count = 0;
    for (size_t i = 0; i < queue->shadows.count; i++) {
        shadow_stencil_render(engine, NMO_ARRAY_DATA(queued_stencil_volume_t, &queue->shadows)[i]);
    }
    queue->shadows.count = 0;
}

static const eng_manager_desc_t scene_draw_queue_manager = {
    .name = "Addons1 Render Callbacks",
    .state_size = sizeof(scene_draw_queue_t),
    .slot = ENG_MANAGER_SLOT_SCENE_DRAW_QUEUE,
    .destroy = scene_draw_queue_destroy,
    .render = scene_draw_queue_render,
};

nmo_status_t nmo_engine_register_scene_draw_queue(nmo_engine_t *engine)
{
    return eng_add_manager(engine, &scene_draw_queue_manager, NULL);
}

bool nmo_engine_queue_material_replacement(nmo_engine_t *engine, nmo_object_id_t entity,
                                           nmo_object_id_t mesh, nmo_object_id_t from_material,
                                           nmo_object_id_t to_material)
{
    scene_draw_queue_t *queue = (scene_draw_queue_t *)eng_manager_slot_state(engine, ENG_MANAGER_SLOT_SCENE_DRAW_QUEUE);
    material_draw_swap_t *swap = NULL;
    if (mesh != 0 && queue != NULL && NMO_ARRAY_PUSH(&queue->replaces, engine->world_allocator, swap)) {
        *swap = (material_draw_swap_t){entity, mesh, from_material, to_material};
    }
    return true;
}

/* A flare of Lens Flare (the DLL's 64 bytes), from a row of its Flare Array */
typedef struct lens_flare {
    float position;          /* along the line from the eye to the light */
    float rotation;          /* how much it turns with its place on screen */
    float size[2];
    int16_t fade_in, fade_out; /* milliseconds */
    float time;              /* into its fade */
    float cos_limit;         /* shown while the light is within this cosine of the view's axis */
    int32_t state;           /* 0 off, 1 fading in, 2 fading out, 4 shown */
    float color[4];
    float rect[4];           /* its part of the texture in pixels; left = right: all of it */
} lens_flare_t;

static const lens_flare_t lens_flare_default = {1.0f, 0.0f, {1.0f, 1.0f}, 100, 100, 0.0f, 0.0f, 0,
                                                    {1.0f, 1.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 0.0f, 0.0f}};

static eng_param_t *flare_param(nmo_engine_t *engine, int32_t node)
{
    const eng_node_t *block = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node];
    return eng_node_param(engine, block->first_local, block->local_count, 0);
}

static lens_flare_t *flares_of(nmo_engine_t *engine, int32_t node, int32_t *count)
{
    eng_param_t *param = flare_param(engine, node);
    *count = param != NULL && eng_param_value(engine, param)->data != NULL ? (int32_t)(eng_param_value(engine, param)->size / sizeof(lens_flare_t)) : 0;
    return *count > 0 ? (lens_flare_t *)eng_param_value(engine, param)->data : NULL;
}

/* The flares from Flare Array: as many as its rows (all back to their defaults when that
   changes), each from the columns that have the types expected */
void nmo_engine_block_load_lens_flare(nmo_engine_block_t *b, nmo_object_id_t array)
{
    nmo_engine_t *engine = b->engine;
    const eng_array_t *runtime = eng_find_array(engine, array);
    int32_t rows = nmo_engine_array_row_count(engine, array), count = 0;
    eng_param_t *param = flare_param(engine, b->node);
    if (runtime == NULL || param == NULL || rows < 0) {
        return;
    }
    flares_of(engine, b->node, &count);
    if (count != rows) {
        if (!eng_param_resize(engine, param, (size_t)rows * sizeof(lens_flare_t))) {
            return;
        }
        for (int32_t i = 0; i < rows; i++) {
            memcpy(eng_param_value(engine, param)->data + (size_t)i * sizeof(lens_flare_t), &lens_flare_default, sizeof(lens_flare_t));
        }
    }
    lens_flare_t *flares = flares_of(engine, b->node, &count);
    for (int32_t i = 0; i < count; i++) {
        lens_flare_t *f = &flares[i];
        nmo_engine_cell_t cell = {0};
        nmo_guid_t types[8] = {{0}};
        for (uint32_t c = 0; c < 8 && c < runtime->column_count; c++) {
            types[c] = runtime->columns[c].type == CKARRAYTYPE_PARAMETER ? runtime->columns[c].param_type : NMO_GUID(0u, 0u);
        }
        if (nmo_guid_equals(types[0], CKPGUID_RECT) && nmo_engine_array_get_cell(engine, array, i, 0, &cell) == NMO_OK &&
            cell.data != NULL && cell.size >= sizeof(f->rect)) {
            memcpy(f->rect, cell.data, sizeof(f->rect));
        }
        if (nmo_engine_array_column_type(engine, array, 1) == CKARRAYTYPE_FLOAT &&
            nmo_engine_array_get_cell(engine, array, i, 1, &cell) == NMO_OK) {
            memcpy(&f->position, &cell.value, sizeof(float));
        }
        if (nmo_guid_equals(types[2], CKPGUID_COLOR) && nmo_engine_array_get_cell(engine, array, i, 2, &cell) == NMO_OK &&
            cell.data != NULL && cell.size >= sizeof(f->color)) {
            memcpy(f->color, cell.data, sizeof(f->color));
        }
        if (nmo_guid_equals(types[3], CKPGUID_2DVECTOR) && nmo_engine_array_get_cell(engine, array, i, 3, &cell) == NMO_OK &&
            cell.data != NULL && cell.size >= sizeof(f->size)) {
            memcpy(f->size, cell.data, sizeof(f->size));
        }
        if (nmo_engine_array_column_type(engine, array, 4) == CKARRAYTYPE_FLOAT &&
            nmo_engine_array_get_cell(engine, array, i, 4, &cell) == NMO_OK) {
            memcpy(&f->rotation, &cell.value, sizeof(float));
        }
        if (nmo_engine_array_column_type(engine, array, 5) == CKARRAYTYPE_INT &&
            nmo_engine_array_get_cell(engine, array, i, 5, &cell) == NMO_OK) {
            f->fade_in = (int16_t)(int32_t)cell.value;
        }
        if (nmo_engine_array_column_type(engine, array, 6) == CKARRAYTYPE_INT &&
            nmo_engine_array_get_cell(engine, array, i, 6, &cell) == NMO_OK) {
            f->fade_out = (int16_t)(int32_t)cell.value;
        }
        if (nmo_guid_equals(types[7], CKPGUID_ANGLE) && nmo_engine_array_get_cell(engine, array, i, 7, &cell) == NMO_OK) {
            float angle = 0.0f;
            if (cell.data != NULL && cell.size >= sizeof(float)) {
                memcpy(&angle, cell.data, sizeof(float));
            }
            if (angle == 0.0f) {
                angle = 1.5700001f;
            }
            f->cos_limit = (float)cos((double)angle);
        }
    }
}

/* A shown flare starts fading out (from where its fade in got to) */
static void flare_fade_out(lens_flare_t *f)
{
    f->time = (f->state & 1) ? (float)((double)f->fade_out * (double)f->time / (double)f->fade_in) : (float)f->fade_out;
    f->state = 2;
}

/* The render context's post render callback: the flares fade in while the light is seen (not
   picked behind something) within their cone, out otherwise, by the frame's time; then draw as
   quads on a plane twice the near plane in front of the eye, alpha blended additively */
static void lens_flare_render(nmo_engine_t *engine, queued_lens_flare_t item)
{
    nmo_engine_block_t handle = {engine, item.node};
    nmo_engine_block_t *b = &handle;
    int32_t count = 0;
    lens_flare_t *flares = flares_of(engine, item.node, &count);
    nmo_object_id_t target = nmo_engine_block_target(b);
    int32_t light = eng_entity_index(engine, target), camera = eng_entity_index(engine, eng_render_camera(engine));
    float near_plane = 0.0f, far_plane = 0.0f;
    if (flares == NULL || light < 0 || camera < 0 || item.read == NULL ||
        !eng_camera_planes(engine, eng_render_camera(engine), &near_plane, &far_plane)) {
        return;
    }
    float front = (float)(near_plane + 0.0099999998);
    eng_vector_t world = eng_entity_position(engine, light, -1), local;
    eng_entity_inverse_transform(engine, camera, &local, &world, -1);
    double length = sqrt((double)(local.x * local.x + local.z * local.z + local.y * local.y));
    float facing = (float)(1.0 / sqrt((double)(front * front)) * front * (local.z / length));
    eng_vector_t screen;
    eng_render_project(engine, &world, &screen);
    nmo_engine_pick_t pick;
    memset(&pick, 0, sizeof(pick));
    bool hit = nmo_engine_pick(engine, (int32_t)(int64_t)screen.x, (int32_t)(int64_t)screen.y, &pick);
    eng_vector_t eye = eng_entity_position(engine, camera, -1);
    double apart = sqrt((double)((eye.x - world.x) * (eye.x - world.x) + (eye.y - world.y) * (eye.y - world.y) +
                                 (eye.z - world.z) * (eye.z - world.z)));
    if (!hit || apart <= (double)pick.distance) {
        for (int32_t i = 0; i < count; i++) {
            lens_flare_t *f = &flares[i];
            if (f->cos_limit >= facing) {
                if (f->state != 0 && !(f->state & 2)) {
                    flare_fade_out(f);
                }
            } else if (f->state == 0 || (f->state & 2)) {
                f->time = (f->state & 2) ? (float)((double)f->fade_in * (double)f->time / (double)f->fade_out) : 0.0f;
                f->state = 1;
            }
        }
    } else {
        bool any = false;
        for (int32_t i = 0; i < count; i++) {
            if (flares[i].state != 0) {
                any = true;
                if (!(flares[i].state & 2)) {
                    flare_fade_out(&flares[i]);
                }
            }
        }
        if (!any) {
            return;
        }
    }
    const nmo_engine_lens_flare_params_t params = item.read(b);
    const float multiplier[2] = {params.multiplier[0], params.multiplier[1]};
    nmo_object_id_t texture = params.texture;
    eng_texture_t *bitmap = texture != 0 ? eng_texture(engine, texture) : NULL;
    int32_t tw = 0, th = 0;
    float su = 1.0f, sv = 1.0f;
    if (bitmap != NULL && eng_bitmap_size(engine, bitmap, &tw, &th) && tw > 0 && th > 0) {
        su = (float)(1.0 / (double)tw);
        sv = (float)(1.0 / (double)th);
    }
    eng_vector_t *corners = (eng_vector_t *)eng_storage_calloc(engine->host_allocator, (size_t)count * 4u, sizeof(*corners));
    float (*uvs)[2] = (float (*)[2])eng_storage_calloc(engine->host_allocator, (size_t)count * 4u, sizeof(*uvs));
    uint32_t *colors = (uint32_t *)eng_storage_calloc(engine->host_allocator, (size_t)count, sizeof(*colors));
    int32_t quads = 0;
    float delta = engine->delta;
    const eng_matrix_t *view = &eng_entity_at(engine, camera)->world;
    for (int32_t i = 0; corners != NULL && uvs != NULL && colors != NULL && i < count; i++) {
        lens_flare_t *f = &flares[i];
        float k = 1.0f;
        if (f->state == 1) {
            f->time += delta;
            if ((double)f->fade_in >= (double)f->time) {
                k = (float)((double)f->time / (double)f->fade_in);
            } else {
                f->state = 4;
            }
        } else if (f->state == 2) {
            f->time -= delta;
            if (f->time < 0.0f) {
                f->state = 0;
                continue;
            }
            k = (float)((double)f->time / (double)f->fade_out);
        } else if (f->state != 4) {
            continue;
        }
        float plane = front + front, scale = plane / local.z;
        float x = f->position * local.x * scale, y = f->position * local.y * scale;
        double angle = (double)((y + x) * f->rotation);
        float c = (float)cos(angle), s = (float)sin(angle);
        float sx = multiplier[0] * f->size[0], sy = multiplier[1] * f->size[1];
        float ax = sx * c, ay = sx * -s, bx = sy * s, by = c * sy;
        const eng_vector_t quad[4] = {{bx + (x - ax), by + (y - ay), plane},
                                      {bx + ax + x, by + ay + y, plane},
                                      {ax + x - bx, ay + y - by, plane},
                                      {x - ax - bx, y - ay - by, plane}};
        for (int q = 0; q < 4; q++) {
            eng_vector_transform(&corners[4 * quads + q], view, &quad[q]);
        }
        float u0 = 0.0f, u1 = 1.0f, v0 = 0.0f, v1 = 1.0f;
        if (f->rect[0] != f->rect[2] && f->rect[3] != f->rect[1]) {
            u0 = su * f->rect[0], u1 = su * f->rect[2], v0 = sv * f->rect[1], v1 = sv * f->rect[3];
        }
        const float quad_uv[4][2] = {{u0, v0}, {u1, v0}, {u1, v1}, {u0, v1}};
        memcpy(uvs[4 * quads], quad_uv, sizeof(quad_uv));
        const nmo_color_t tone = {f->color[0], f->color[1], f->color[2], k * f->color[3]};
        colors[quads++] = nmo_color_to_argb32_truncated(&tone);
    }
    if (quads > 0) {
        eng_render_push_quads(engine, target, corners, (const float (*)[2])uvs, colors, quads, texture,
                              VXBLEND_SRCALPHA, VXBLEND_ONE);
    }
    eng_storage_free(engine->host_allocator, corners);
    eng_storage_free(engine->host_allocator, uvs);
    eng_storage_free(engine->host_allocator, colors);
}

typedef struct stencil_edge_key {
    int32_t a, b, face;
} stencil_edge_key_t;

static int stencil_edge_cmp(const void *x, const void *y)
{
    const stencil_edge_key_t *p = (const stencil_edge_key_t *)x, *q = (const stencil_edge_key_t *)y;
    if (p->a != q->a) return p->a < q->a ? -1 : 1;
    if (p->b != q->b) return p->b < q->b ? -1 : 1;
    return p->face < q->face ? -1 : p->face > q->face;
}

typedef struct stencil_vertex_key {
    nmo_vector_t p;
    int32_t index;
} stencil_vertex_key_t;

static int stencil_vertex_cmp(const void *x, const void *y)
{
    const stencil_vertex_key_t *p = (const stencil_vertex_key_t *)x, *q = (const stencil_vertex_key_t *)y;
    if (p->p.x != q->p.x) return p->p.x < q->p.x ? -1 : 1;
    if (p->p.y != q->p.y) return p->p.y < q->p.y ? -1 : 1;
    if (p->p.z != q->p.z) return p->p.z < q->p.z ? -1 : 1;
    return p->index < q->index ? -1 : p->index > q->index;
}

/*
 * NeigFaceStructure::BuildNeigFaceStruct: each face's neighbour across each
 * edge (vertices merged where they have the same position; an edge keeps the
 * first face that has it and the last; 0xFFFF for none).
 */
static uint16_t *stencil_neighbours(nmo_allocator_t *allocator, const nmo_vertex_t *vertices, int32_t vcount,
                                    const uint16_t *indices, int32_t fcount)
{
    stencil_vertex_key_t *sorted = vcount > 0 ? (stencil_vertex_key_t *)eng_storage_calloc(allocator, (size_t)vcount, sizeof(*sorted)) : NULL;
    int32_t *merged = vcount > 0 ? (int32_t *)eng_storage_calloc(allocator, (size_t)vcount, sizeof(int32_t)) : NULL;
    stencil_edge_key_t *edges = fcount > 0 ? (stencil_edge_key_t *)eng_storage_calloc(allocator, (size_t)fcount * 3u, sizeof(*edges)) : NULL;
    uint16_t *neighbour = fcount > 0 ? (uint16_t *)eng_storage_calloc(allocator, (size_t)fcount * 3u, sizeof(uint16_t)) : NULL;
    if (sorted == NULL || merged == NULL || edges == NULL || neighbour == NULL) {
        eng_storage_free(allocator, sorted);
        eng_storage_free(allocator, merged);
        eng_storage_free(allocator, edges);
        eng_storage_free(allocator, neighbour);
        return NULL;
    }
    for (int32_t v = 0; v < vcount; v++) {
        sorted[v] = (stencil_vertex_key_t){vertices[v].position, v};
    }
    qsort(sorted, (size_t)vcount, sizeof(*sorted), stencil_vertex_cmp);
    for (int32_t v = 0; v < vcount; v++) {
        bool same = v > 0 && sorted[v].p.x == sorted[v - 1].p.x && sorted[v].p.y == sorted[v - 1].p.y &&
                    sorted[v].p.z == sorted[v - 1].p.z;
        merged[sorted[v].index] = same ? merged[sorted[v - 1].index] : sorted[v].index;
    }
    for (int32_t f = 0; f < fcount; f++) {
        for (int k = 0; k < 3; k++) {
            int32_t i = merged[indices[3 * f + k] < vcount ? indices[3 * f + k] : 0];
            int32_t j = merged[indices[3 * f + (k + 1) % 3] < vcount ? indices[3 * f + (k + 1) % 3] : 0];
            edges[3 * f + k] = (stencil_edge_key_t){i < j ? i : j, i < j ? j : i, f};
        }
    }
    stencil_edge_key_t *order = (stencil_edge_key_t *)eng_storage_calloc(allocator, (size_t)fcount * 3u, sizeof(*order));
    if (order == NULL) {
        eng_storage_free(allocator, sorted);
        eng_storage_free(allocator, merged);
        eng_storage_free(allocator, edges);
        eng_storage_free(allocator, neighbour);
        return NULL;
    }
    memcpy(order, edges, (size_t)fcount * 3u * sizeof(*order));
    qsort(order, (size_t)fcount * 3u, sizeof(*order), stencil_edge_cmp);
    for (int32_t f = 0; f < fcount; f++) {
        for (int k = 0; k < 3; k++) {
            stencil_edge_key_t key = edges[3 * f + k];
            /* the faces that have the edge: the first and the last (addEdge) */
            size_t lo = 0, hi = (size_t)fcount * 3u;
            while (lo < hi) {
                size_t mid = (lo + hi) / 2;
                stencil_edge_key_t m = order[mid];
                if (m.a < key.a || (m.a == key.a && m.b < key.b)) lo = mid + 1;
                else hi = mid;
            }
            size_t end = lo;
            while (end < (size_t)fcount * 3u && order[end].a == key.a && order[end].b == key.b) {
                end++;
            }
            int32_t first = order[lo].face, last = end - lo > 1 ? order[end - 1].face : 0xFFFF;
            neighbour[3 * f + k] = (uint16_t)(first == f ? last : first);
        }
    }
    eng_storage_free(allocator, order);
    eng_storage_free(allocator, sorted);
    eng_storage_free(allocator, merged);
    eng_storage_free(allocator, edges);
    return neighbour;
}

static void stencil_vertex(nmo_engine_t *engine, const eng_matrix_t *world, const eng_vector_t *p, uint32_t color)
{
    eng_vector_t at;
    eng_vector_transform(&at, world, p);
    nmo_engine_vertex_t *vertex = NULL;
    if (((vertex = eng_render_push_vertex(engine)) != NULL)) {
        *vertex = (nmo_engine_vertex_t){at.x, at.y, at.z, 0.0f, 0.0f, color, 0.0f, 0.0f, 0.0f};
    }
}

/* A post primitive of the vertices pushed since `first` */
static nmo_engine_draw_t *stencil_primitive(nmo_engine_t *engine, nmo_object_id_t object, int32_t first)
{
    int32_t count = (int32_t)eng_render_vertex_count(engine) - first;
    nmo_engine_draw_t *draw = count > 0 ? eng_render_push(engine) : NULL;
    if (draw != NULL) {
        draw->kind = NMO_ENGINE_DRAW_PRIMITIVE;
        draw->object = object;
        draw->first_vertex = first;
        draw->vertex_count = count;
        draw->post = true;
        draw->world[0] = draw->world[5] = draw->world[10] = draw->world[15] = 1.0f;
    }
    return draw;
}

/*
 * ShadowStencil's post render callback: the objects with the "Shadow Stencil
 * Caster" attribute that are shown cast shadow volumes from the target light
 * (each silhouette edge of the faces toward the light pushed away by Shadow
 * Range Factor), drawn into the stencil (front faces adding, back faces
 * taking off) with the depth a little nearer (x 0.999); then the Shadow
 * Material's diffuse covers the view where the stencil is not 0. With Show
 * Shadow Volumes the volumes are drawn in the material instead. With Camera
 * Can Penetrate Shadow the stencil starts at the count of casters between the
 * light and the eye (Light Occluders Count).
 */
static void shadow_stencil_render(nmo_engine_t *engine, queued_stencil_volume_t item)
{
    if (item.callbacks == NULL) {
        return;
    }
    nmo_engine_block_t handle = {engine, item.node};
    nmo_engine_block_t *b = &handle;
    int32_t type = -1;
    for (size_t t = 0; t < engine->attributes.types.count; t++) {
        const eng_attribute_type_t *desc = &NMO_ARRAY_DATA(eng_attribute_type_t, &engine->attributes.types)[t];
        if (desc->present && desc->name != NULL && strcmp(desc->name, "Shadow Stencil Caster") == 0) {
            type = (int32_t)t;
        }
    }
    int32_t light = eng_entity_index(engine, nmo_engine_block_target(b));
    nmo_object_id_t material = item.callbacks->read_material(b);
    if (type < 0 || light < 0 || material == 0) {
        return;
    }
    nmo_array_t /* nmo_object_id_t */ casters = {0};
    eng_attr_iter_t it = eng_attr_iter_init(engine);
    for (const eng_attribute_t *attribute; (attribute = eng_attr_iter_next(&it)) != NULL;) {
        nmo_object_id_t *slot = NULL;
        if (attribute->type == type && eng_entity_index(engine, attribute->object) >= 0 &&
            (eng_object_visibility(engine, attribute->object) & CK_OBJECT_VISIBLE) &&
            NMO_ARRAY_PUSH(&casters, engine->host_allocator, slot)) {
            *slot = attribute->object;
        }
    }
    if (casters.count == 0) {
        nmo_array_dispose(&casters);
        return;
    }
    const nmo_object_id_t *caster_ids = NMO_ARRAY_DATA(nmo_object_id_t, &casters);
    eng_vector_t light_world = eng_entity_position(engine, light, -1);
    int32_t camera = eng_entity_index(engine, eng_render_camera(engine));
    eng_vector_t eye = camera >= 0 ? eng_entity_position(engine, camera, -1) : (eng_vector_t){0.0f, 0.0f, 0.0f};
    float near_plane = 0.0f, far_plane = 0.0f;
    bool has_planes = camera >= 0 && eng_camera_planes(engine, eng_render_camera(engine), &near_plane, &far_plane);
    if (has_planes) {
        const eng_matrix_t *m = &eng_entity_at(engine, camera)->world;
        eng_vector_t axis = {m->m[2][0], m->m[2][1], m->m[2][2]};
        eng_vector_normalize(&axis);
        eye.x += axis.x * near_plane, eye.y += axis.y * near_plane, eye.z += axis.z * near_plane;
    }
    const nmo_engine_stencil_volume_params_t params = item.callbacks->read_params(b);
    float range = params.range;
    bool show = params.show_volumes, penetrate = params.penetrate;
    int32_t occluders = 0;
    for (size_t c = 0; penetrate && c < casters.count; c++) {
        int32_t index = eng_entity_index(engine, caster_ids[c]);
        eng_ray_hit_t hit;
        if (eng_entity_ray_intersection(engine, index, &light_world, &eye, &hit) > 0) {
            eng_vector_t at;
            eng_entity_transform(engine, index, &at, &hit.point, -1);
            float seg = (eye.x - light_world.x) * (eye.x - light_world.x) + (eye.y - light_world.y) * (eye.y - light_world.y) +
                        (eye.z - light_world.z) * (eye.z - light_world.z);
            float to = (at.x - light_world.x) * (eye.x - light_world.x) + (at.y - light_world.y) * (eye.y - light_world.y) +
                       (at.z - light_world.z) * (eye.z - light_world.z);
            occluders += to >= 0.0f && to <= seg; /* CKRAYINTERSECTION_SEGMENT */
        }
    }
    item.callbacks->write_occluders(b, occluders);
    nmo_engine_stencil_t volume = {true, VXCMP_ALWAYS, VXSTENCILOP_KEEP, VXSTENCILOP_KEEP, VXSTENCILOP_INCR, 0u, 0xFFu, 0xFFu};
    if (!show) {
        int32_t first = (int32_t)eng_render_vertex_count(engine);
        nmo_engine_draw_t *clear = eng_render_push(engine);
        if (clear != NULL) {
            clear->kind = NMO_ENGINE_DRAW_PRIMITIVE;
            clear->first_vertex = first;
            clear->post = true;
            clear->clears_stencil = true;
            clear->stencil_clear = (uint32_t)occluders;
        }
    }
    const nmo_material_state_t *shadow = eng_material(engine, material);
    nmo_color_t diffuse = {1.0f, 1.0f, 1.0f, 1.0f};
    if (shadow != NULL) {
        diffuse = shadow->diffuse;
    }
    uint32_t color = nmo_color_to_argb32_fixed(&diffuse);
    for (size_t c = 0; c < casters.count; c++) {
        nmo_object_id_t id = caster_ids[c];
        int32_t index = eng_entity_index(engine, id);
        const nmo_3dentity_state_t *state = nmo_world_get(engine->world, id, NMO_CID_3DENTITY);
        nmo_object_id_t mesh = state != NULL ? nmo_world_ref(engine->world, id, &state->current_mesh) : 0;
        nmo_engine_mesh_t shape;
        if (mesh == 0 || !nmo_engine_mesh(engine, mesh, &shape) || shape.face_count <= 0 || shape.indices == NULL) {
            continue;
        }
        uint16_t *neighbour = stencil_neighbours(engine->host_allocator, shape.vertices, shape.vertex_count, shape.indices, shape.face_count);
        uint8_t *front = (uint8_t *)eng_storage_calloc(engine->host_allocator, (size_t)shape.face_count, 1u);
        eng_vector_t *pairs = (eng_vector_t *)eng_storage_calloc(engine->host_allocator, (size_t)shape.vertex_count * 2u, sizeof(eng_vector_t));
        int32_t *placed = (int32_t *)eng_storage_calloc(engine->host_allocator, (size_t)shape.vertex_count, sizeof(int32_t));
        if (neighbour == NULL || front == NULL || pairs == NULL || placed == NULL) {
            eng_storage_free(engine->host_allocator, neighbour);
            eng_storage_free(engine->host_allocator, front);
            eng_storage_free(engine->host_allocator, pairs);
            eng_storage_free(engine->host_allocator, placed);
            continue;
        }
        eng_vector_t light_local;
        eng_entity_inverse_transform(engine, index, &light_local, &light_world, -1);
        for (int32_t f = 0; f < shape.face_count; f++) {
            uint16_t v0 = shape.indices[3 * f];
            const nmo_vector_t *p = &shape.vertices[v0 < shape.vertex_count ? v0 : 0].position;
            const nmo_vector_t *n = shape.faces != NULL ? &shape.faces[f].normal : &(nmo_vector_t){0.0f, 0.0f, 0.0f};
            float d = (p->x - light_local.x) * n->x + (p->y - light_local.y) * n->y + (p->z - light_local.z) * n->z;
            front[f] = d < 0.0f ? 1 : 2;
        }
        for (int32_t v = 0; v < shape.vertex_count; v++) {
            placed[v] = -1;
        }
        int32_t pair_count = 0;
        const eng_matrix_t *world = &eng_entity_at(engine, index)->world;
        int32_t first[2];
        for (int pass = 0; pass < 2; pass++) {
            first[pass] = (int32_t)eng_render_vertex_count(engine);
            for (int32_t f = 0; f < shape.face_count; f++) {
                if (front[f] != 1) {
                    continue;
                }
                for (int k = 0; k < 3; k++) {
                    uint16_t other = neighbour[3 * f + k];
                    if (other != 0xFFFF && (other >= shape.face_count || front[other] != 2)) {
                        continue;
                    }
                    int32_t ends[2];
                    for (int e = 0; e < 2; e++) {
                        uint16_t v = shape.indices[3 * f + (k + e) % 3];
                        v = v < shape.vertex_count ? v : 0;
                        if (placed[v] < 0) {
                            const nmo_vector_t *p = &shape.vertices[v].position;
                            eng_vector_t near = {p->x, p->y, p->z};
                            eng_vector_t far = {p->x + (p->x - light_local.x) * range, p->y + (p->y - light_local.y) * range,
                                                p->z + (p->z - light_local.z) * range};
                            placed[v] = pair_count;
                            pairs[2 * pair_count] = near;
                            pairs[2 * pair_count + 1] = far;
                            pair_count++;
                        }
                        ends[e] = placed[v];
                    }
                    /* (i0, i0 + 1, i1) and (i1, i0 + 1, i1 + 1) */
                    const eng_vector_t *tri[6] = {&pairs[2 * ends[0]], &pairs[2 * ends[0] + 1], &pairs[2 * ends[1]],
                                                  &pairs[2 * ends[1]], &pairs[2 * ends[0] + 1], &pairs[2 * ends[1] + 1]};
                    for (int t = 0; t < 6; t++) {
                        stencil_vertex(engine, world, tri[t], color);
                    }
                }
            }
            nmo_engine_draw_t *draw = stencil_primitive(engine, id, first[pass]);
            if (draw != NULL) {
                draw->projection_z_scale = 0.999f;
                draw->mirrored = pass == 1; /* VXCULL_CCW, then VXCULL_CW */
                if (show) {
                    draw->material = material;
                } else {
                    draw->blend = true;
                    draw->source_blend = VXBLEND_ZERO;
                    draw->dest_blend = VXBLEND_ONE;
                    draw->no_z_write = true;
                    draw->stencil = volume;
                    draw->stencil.pass = pass == 0 ? VXSTENCILOP_INCR : VXSTENCILOP_DECR;
                }
            }
        }
        eng_storage_free(engine->host_allocator, neighbour);
        eng_storage_free(engine->host_allocator, front);
        eng_storage_free(engine->host_allocator, pairs);
        eng_storage_free(engine->host_allocator, placed);
    }
    nmo_array_dispose(&casters);
    if (show || camera < 0) {
        return;
    }
    /* DrawViewRect: the material's diffuse over the view where the stencil is not 0 */
    float fov = 0.0f;
    eng_camera_fov(engine, eng_render_camera(engine), &fov);
    int32_t viewport[4];
    eng_render_viewport(engine, viewport);
    float aspect = viewport[3] != 0 ? (float)viewport[2] / (float)viewport[3] : 1.3333334f;
    float depth = (has_planes ? near_plane : 1.0f) * 1.01f;
    float half_h = depth * tanf(fov * 0.5f) * 1.1f, half_w = half_h * aspect;
    const eng_vector_t corner[4] = {{-half_w, half_h, depth}, {half_w, half_h, depth}, {half_w, -half_h, depth}, {-half_w, -half_h, depth}};
    int32_t start = (int32_t)eng_render_vertex_count(engine);
    const int order[6] = {0, 1, 2, 0, 2, 3};
    for (int i = 0; i < 6; i++) {
        stencil_vertex(engine, &eng_entity_at(engine, camera)->world, &corner[order[i]], color);
    }
    nmo_engine_draw_t *cover = stencil_primitive(engine, eng_render_camera(engine), start);
    if (cover != NULL) {
        cover->material = material;
        cover->two_sided = true;
        cover->no_z_write = true;
        cover->stencil = (nmo_engine_stencil_t){true, VXCMP_NOTEQUAL, VXSTENCILOP_KEEP, VXSTENCILOP_KEEP,
                                                VXSTENCILOP_KEEP, 0u, 0xFFu, 0xFFu};
    }
}

void nmo_engine_block_queue_lens_flare(nmo_engine_block_t *block, nmo_engine_lens_flare_read_fn read)
{
    nmo_engine_t *engine = block->engine;
    scene_draw_queue_t *queue = eng_manager_slot_state(engine, ENG_MANAGER_SLOT_SCENE_DRAW_QUEUE);
    queued_lens_flare_t *slot = NULL;
    if (queue != NULL && read != NULL && NMO_ARRAY_PUSH(&queue->flares, engine->world_allocator, slot)) {
        *slot = (queued_lens_flare_t){block->node, read};
    }
}

void nmo_engine_block_queue_stencil_volume(nmo_engine_block_t *block,
    const nmo_engine_stencil_volume_callbacks_t *callbacks)
{
    nmo_engine_t *engine = block->engine;
    scene_draw_queue_t *queue = eng_manager_slot_state(engine, ENG_MANAGER_SLOT_SCENE_DRAW_QUEUE);
    queued_stencil_volume_t *slot = NULL;
    if (queue != NULL && callbacks != NULL &&
        callbacks->read_material != NULL && callbacks->read_params != NULL && callbacks->write_occluders != NULL &&
        NMO_ARRAY_PUSH(&queue->shadows, engine->world_allocator, slot)) {
        *slot = (queued_stencil_volume_t){block->node, callbacks};
    }
}
