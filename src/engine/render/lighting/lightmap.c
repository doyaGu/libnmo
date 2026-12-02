/**
 * @file lightmap.c
 * @brief Bake, restore and render lightmaps for the runtime scene.
 *
 * The LightmapGenerator of BuildingBlocksAddons1.dll: the faces of each
 * receiving object grouped into polygons of about the same normal (its
 * PolyhedronConstructor, the edge method), a texture a polygon lit by the
 * lights with the occluders' shadows, the textures of an object packed into
 * one. Lightmap draws them over the objects (a post render callback);
 * Static Lightmap makes objects of them. The reference is the Ballanced
 * source of the generator, or the DLL where they differ.
 */


#include "lightmap_internal.h"

void eng_lm_free_map(nmo_engine_t *engine, lm_map_t *map)
{
    nmo_array_dispose(&map->vertices);
    nmo_array_dispose(&map->indices);
    nmo_array_dispose(&map->original);
    eng_storage_free(engine->world_allocator, map);
}

void eng_lm_destroy_object(nmo_engine_t *engine, nmo_object_id_t id)
{
    if (id != 0 && nmo_world_has(engine->world, id)) {
        eng_destroy_objects(engine, &id, 1, NULL);
    }
}

/* LightmapGenerator::Clean: the lightmaps gone (their textures destroyed when `textures`) */
void eng_lm_clean(nmo_engine_t *engine, lightmap_t *lm, bool textures)
{
    for (size_t o = 0; o < lm->objects.count; o++) {
        lm_object_t *object = NMO_ARRAY_DATA(lm_object_t *, &lm->objects)[o];
        for (size_t t = 0; t < object->maps.count; t++) {
            if (textures) {
                eng_lm_destroy_object(engine, NMO_ARRAY_DATA(lm_map_t *, &object->maps)[t]->texture);
            }
            eng_lm_free_map(engine, NMO_ARRAY_DATA(lm_map_t *, &object->maps)[t]);
        }
        nmo_array_dispose(&object->maps);
        eng_storage_free(engine->world_allocator, object);
    }
    lm->objects.count = 0;
}

static void lightmap_destroy(nmo_engine_t *engine, void *state)
{
    lightmap_state_t *s = (lightmap_state_t *)state;
    for (size_t i = 0; i < s->maps.count; i++) {
        lightmap_t *lm = NMO_ARRAY_DATA(lightmap_t *, &s->maps)[i];
        for (size_t o = 0; o < lm->objects.count; o++) {
            lm_object_t *object = NMO_ARRAY_DATA(lm_object_t *, &lm->objects)[o];
            for (size_t t = 0; t < object->maps.count; t++) {
                eng_lm_free_map(engine, NMO_ARRAY_DATA(lm_map_t *, &object->maps)[t]);
            }
            nmo_array_dispose(&object->maps);
            eng_storage_free(engine->world_allocator, object);
        }
        nmo_array_dispose(&lm->objects);
        nmo_array_dispose(&lm->receivers);
        nmo_array_dispose(&lm->occluders);
        nmo_array_dispose(&lm->lights);
        nmo_array_dispose(&lm->filtered_lights);
        for (int l = 0; l < LM_MAX_LIGHT; l++) {
            nmo_array_dispose(&lm->filtered_occluders[l]);
        }
        eng_storage_free(engine->world_allocator, lm);
    }
    nmo_array_dispose(&s->maps);
}

static const eng_manager_desc_t lightmap_manager = {
    .name = "Lightmap Generators",
    .state_size = sizeof(lightmap_state_t),
    .slot = ENG_MANAGER_SLOT_LIGHTMAP,
    .destroy = lightmap_destroy,
};

/* The block's generator (`create`: made when it has none) */
static lightmap_t *lm_of(nmo_engine_t *engine, int32_t node, bool create)
{
    lightmap_state_t *s = (lightmap_state_t *)eng_manager_slot_state(engine, ENG_MANAGER_SLOT_LIGHTMAP);
    if (s == NULL) {
        return NULL;
    }
    for (size_t i = 0; i < s->maps.count; i++) {
        if (NMO_ARRAY_DATA(lightmap_t *, &s->maps)[i]->node == node) {
            return NMO_ARRAY_DATA(lightmap_t *, &s->maps)[i];
        }
    }
    lightmap_t **slot = NULL;
    lightmap_t *lm = create ? eng_storage_calloc(engine->world_allocator, 1, sizeof(lightmap_t)) : NULL;
    if (lm == NULL || !NMO_ARRAY_PUSH(&s->maps, engine->world_allocator, slot)) {
        eng_storage_free(engine->world_allocator, lm);
        return NULL;
    }
    lm->node = node;
    *slot = lm;
    return lm;
}


/* ============================================================================
 * Textures as CKDWORD images
 * ============================================================================ */

/* CKTexture::Create(width, height): a new 32 bit image */
bool eng_lm_texture_create(nmo_engine_t *engine, nmo_object_id_t id, int32_t w, int32_t h)
{
    eng_texture_t *texture = id != 0 ? eng_texture(engine, id) : NULL;
    return texture != NULL && eng_texture_create(engine, texture, w, h, 0);
}

/* LockSurfacePtr: the image as ARGB dwords (a copy, written back by eng_lm_unlock) */
uint32_t *eng_lm_lock(nmo_engine_t *engine, nmo_object_id_t id, int32_t *w, int32_t *h)
{
    eng_texture_t *texture = id != 0 ? eng_texture(engine, id) : NULL;
    eng_surface_t *surface = texture != NULL ? eng_texture_surface(engine, texture, -1) : NULL;
    if (surface == NULL || surface->rgba == NULL || surface->width <= 0 || surface->height <= 0) {
        return NULL;
    }
    size_t n = (size_t)surface->width * (size_t)surface->height;
    uint32_t *pixels = (uint32_t *)eng_storage_calloc(engine->host_allocator, n, sizeof(uint32_t));
    for (size_t i = 0; pixels != NULL && i < n; i++) {
        const uint8_t *p = &surface->rgba[4 * i];
        pixels[i] = rgbai(p[0], p[1], p[2], p[3]);
    }
    *w = surface->width;
    *h = surface->height;
    return pixels;
}

/* ReleaseSurfacePtr */
void eng_lm_unlock(nmo_engine_t *engine, nmo_object_id_t id, uint32_t *pixels)
{
    eng_texture_t *texture = id != 0 && pixels != NULL ? eng_texture(engine, id) : NULL;
    eng_surface_t *surface = texture != NULL ? eng_texture_surface(engine, texture, -1) : NULL;
    if (surface != NULL && surface->rgba != NULL) {
        size_t n = (size_t)surface->width * (size_t)surface->height;
        for (size_t i = 0; i < n; i++) {
            uint8_t *p = &surface->rgba[4 * i];
            p[0] = (uint8_t)(pixels[i] >> 16);
            p[1] = (uint8_t)(pixels[i] >> 8);
            p[2] = (uint8_t)pixels[i];
            p[3] = (uint8_t)(pixels[i] >> 24);
        }
        eng_texture_changed(engine, id);
    }
    eng_storage_free(engine->host_allocator, pixels);
}

static int32_t clamp255(int32_t v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

/* 2 a - b of each color channel, opaque */
static uint32_t extend_pixel(uint32_t a, uint32_t b)
{
    int32_t r = clamp255(2 * (int32_t)((a >> 16) & 0xFFu) - (int32_t)((b >> 16) & 0xFFu));
    int32_t g = clamp255(2 * (int32_t)((a >> 8) & 0xFFu) - (int32_t)((b >> 8) & 0xFFu));
    int32_t bl = clamp255(2 * (int32_t)(a & 0xFFu) - (int32_t)(b & 0xFFu));
    return rgbai(r, g, bl, 255);
}

/* LightmapGenerator::ExtendBorderTexture: the border texels extrapolated from the two inside */
void eng_lm_extend_border(nmo_engine_t *engine, nmo_object_id_t id)
{
    int32_t w = 0, h = 0;
    uint32_t *img = eng_lm_lock(engine, id, &w, &h);
    if (img == NULL) {
        return;
    }
    if (w > 2) {
        for (int32_t i = 1; i < h - 1; i++) {
            img[i * w] = extend_pixel(img[i * w + 1], img[i * w + 2]);
            img[i * w + w - 1] = extend_pixel(img[i * w + w - 2], img[i * w + w - 3]);
        }
    }
    if (h > 2) {
        for (int32_t i = 0; i < w; i++) {
            img[i] = extend_pixel(img[w + i], img[2 * w + i]);
            img[(h - 1) * w + i] = extend_pixel(img[(h - 2) * w + i], img[(h - 3) * w + i]);
        }
    }
    eng_lm_unlock(engine, id, img);
}

/* ApplyMatrixToTextureInsides with CMGaussianBlur2: the texels off the border averaged */
void eng_lm_gaussian_blur(nmo_engine_t *engine, nmo_object_id_t id)
{
    static const int32_t matrix[3][3] = {{2, 4, 2}, {4, 0, 4}, {2, 4, 2}};
    const int32_t sum = 24;
    int32_t w = 0, h = 0;
    uint32_t *img = eng_lm_lock(engine, id, &w, &h);
    uint32_t *out = img != NULL ? (uint32_t *)eng_storage_calloc(engine->host_allocator, (size_t)w * (size_t)h, sizeof(uint32_t)) : NULL;
    if (out == NULL) {
        eng_storage_free(engine->host_allocator, img);
        return;
    }
    for (int32_t i = 0; i < h; i++) {
        for (int32_t j = 0; j < w; j++) {
            if (i == 0 || i == h - 1 || j == 0 || j == w - 1) {
                out[i * w + j] = img[i * w + j];
                continue;
            }
            int32_t acc[4] = {0, 0, 0, 0};
            for (int32_t a = 0; a < 3; a++) {
                for (int32_t b = 0; b < 3; b++) {
                    /* matrix[a][b] takes column j - 1 + a, row i - 1 + b */
                    uint32_t c = img[(j - 1 + a) + (i - 1 + b) * w];
                    acc[0] += (int32_t)((c >> 16) & 0xFFu) * matrix[a][b];
                    acc[1] += (int32_t)((c >> 8) & 0xFFu) * matrix[a][b];
                    acc[2] += (int32_t)(c & 0xFFu) * matrix[a][b];
                    acc[3] += (int32_t)(c >> 24) * matrix[a][b];
                }
            }
            out[i * w + j] = rgbai(acc[0] / sum, acc[1] / sum, acc[2] / sum, acc[3] / sum);
        }
    }
    memcpy(img, out, (size_t)w * (size_t)h * sizeof(uint32_t));
    eng_storage_free(engine->host_allocator, out);
    eng_lm_unlock(engine, id, img);
}


/* ============================================================================
 * Save chunk
 * ============================================================================ */

/* LightmapGenerator::Load: the lightmaps the block saved in its state chunk local */
static void lm_load(nmo_engine_t *engine, lightmap_t *lm, nmo_object_id_t chunk_param)
{
    eng_lm_clean(engine, lm, false); /* a new generator: the old one's textures left alone */
    /* a block's state chunk is a local: the module's IDs are the chunk's either way */
    const eng_module_t *module = eng_module_of(engine, chunk_param, NULL);
    nmo_object_id_t holder = 0;
    const nmo_parameter_state_t *value =
        chunk_param != 0 ? eng_parameter_saved_state(engine, chunk_param, &module, &holder) : NULL;
    if (value == NULL || value->mode != CKPARAM_MODE_SUBCHUNK || value->subchunk == NULL) {
        return;
    }
    nmo_arena_t *arena = nmo_arena_create(engine->host_allocator, 4096u);
    nmo_chunk_t *chunk = arena != NULL ? nmo_chunk_clone(value->subchunk, arena) : NULL;
    int32_t count = 0;
    if (chunk == NULL || module == NULL || nmo_chunk_start_read(chunk) != NMO_OK ||
        nmo_chunk_seek_identifier(chunk, LIGHTMAPSV1_IDENTIFIER) != NMO_OK || nmo_chunk_read_int(chunk, &count) != NMO_OK) {
        nmo_arena_destroy(arena);
        return;
    }
    for (int32_t o = 0; o < count; o++) {
        lm_object_t *object = eng_storage_calloc(engine->world_allocator, 1, sizeof(lm_object_t));
        lm_object_t **slot = NULL;
        if (object == NULL || !NMO_ARRAY_PUSH(&lm->objects, engine->world_allocator, slot)) {
            eng_storage_free(engine->world_allocator, object);
            break;
        }
        *slot = object;
        nmo_object_id_t local = 0;
        int32_t maps = 0;
        nmo_chunk_read_object_id(chunk, &local);
        object->object = local != 0 ? eng_module_id(module, local) : 0;
        nmo_chunk_read_int(chunk, &maps);
        for (int32_t t = 0; t < maps; t++) {
            lm_map_t *map = eng_lm_object_add_map(engine, object);
            int32_t n = 0;
            if (map == NULL) {
                break;
            }
            nmo_chunk_read_object_id(chunk, &local);
            map->texture = local != 0 ? eng_module_id(module, local) : 0;
            nmo_chunk_read_int(chunk, &n);
            if (n > 0 && NMO_ARRAY_RESERVE(uint16_t, &map->indices, (size_t)n, engine->world_allocator)) {
                map->indices.count = (size_t)n;
                nmo_chunk_read_and_fill_buffer_nosize_checked(chunk, map->indices.data, (size_t)n * sizeof(uint16_t));
            }
            n = 0;
            nmo_chunk_read_int(chunk, &n);
            if (n > 0 && NMO_ARRAY_RESERVE(lm_vertex_t, &map->vertices, (size_t)n, engine->world_allocator)) {
                map->vertices.count = (size_t)n;
                nmo_chunk_read_and_fill_buffer_nosize_checked(chunk, map->vertices.data, (size_t)n * sizeof(lm_vertex_t));
            }
        }
    }
    nmo_arena_destroy(arena);
}

/* ============================================================================
 * The render callback
 * ============================================================================ */

static void lm_push_vertex(nmo_engine_t *engine, const eng_matrix_t *world, const lm_vertex_t *v, uint32_t color)
{
    eng_vector_t local = {v->x, v->y, v->z}, at;
    eng_vector_transform(&at, world, &local);
    nmo_engine_vertex_t *out = NULL;
    if (((out = eng_render_push_vertex(engine)) != NULL)) {
        *out = (nmo_engine_vertex_t){at.x, at.y, at.z, v->u, v->v, color, 0.0f, 0.0f, 0.0f};
    }
}

/* The map's triangles as a primitive of the entity's frame */
static nmo_engine_draw_t *lm_primitive(nmo_engine_t *engine, nmo_object_id_t entity, const eng_matrix_t *world,
                                       const lm_map_t *map, bool transparent)
{
    int32_t first = (int32_t)eng_render_vertex_count(engine);
    for (size_t i = 0; i < map->indices.count; i++) {
        uint16_t k = NMO_ARRAY_DATA(uint16_t, &map->indices)[i];
        if (k < map->vertices.count) {
            lm_push_vertex(engine, world, &NMO_ARRAY_DATA(lm_vertex_t, &map->vertices)[k], NMO_ARRAY_DATA(lm_vertex_t, &map->vertices)[k].diffuse);
        }
    }
    int32_t count = (int32_t)eng_render_vertex_count(engine) - first;
    count -= count % 3;
    nmo_engine_draw_t *draw = count > 0 ? eng_render_push(engine) : NULL;
    if (draw != NULL) {
        draw->kind = NMO_ENGINE_DRAW_PRIMITIVE;
        draw->object = entity;
        draw->first_vertex = first;
        draw->vertex_count = count;
        draw->world[0] = draw->world[5] = draw->world[10] = draw->world[15] = 1.0f;
        draw->no_z_write = true;
        if (transparent) {
            draw->transparent = true;
        }
    }
    return draw;
}

/*
 * LightmapGenerator::LightMapsRender, the entity's post render callback: its
 * lightmaps multiplied over it (ZERO, SRCCOLOR; the texture modulated by the
 * Opacity color, clamped and linear; no z write; the depth translation x
 * 1.0001 against z fighting). With Show Polygons each lightmap's faces in a
 * color of their own instead (srand(1) each time), opaque. The first object
 * entry of the entity only; an entry whose object is gone is dropped.
 */
static void lm_render(nmo_engine_t *engine, nmo_object_id_t entity, int32_t node, bool transparent)
{
    lightmap_t *lm = lm_of(engine, node, false);
    const eng_matrix_t *world = eng_lm_world(engine, entity);
    if (lm == NULL || world == NULL) {
        return;
    }
    uint32_t seed = 1u;
    for (size_t o = 0; o < lm->objects.count;) {
        lm_object_t *object = NMO_ARRAY_DATA(lm_object_t *, &lm->objects)[o];
        if (object->object == 0 || !nmo_world_has(engine->world, object->object)) {
            for (size_t t = 0; t < object->maps.count; t++) {
                eng_lm_destroy_object(engine, NMO_ARRAY_DATA(lm_map_t *, &object->maps)[t]->texture);
                eng_lm_free_map(engine, NMO_ARRAY_DATA(lm_map_t *, &object->maps)[t]);
            }
            nmo_array_dispose(&object->maps);
            eng_storage_free(engine->world_allocator, object);
            memmove(&NMO_ARRAY_DATA(lm_object_t *, &lm->objects)[o], &NMO_ARRAY_DATA(lm_object_t *, &lm->objects)[o + 1], (lm->objects.count - o - 1) * sizeof(lm_object_t *));
            lm->objects.count--;
            continue;
        }
        if (object->object != entity) {
            o++;
            continue;
        }
        for (size_t t = 0; t < object->maps.count; t++) {
            lm_map_t *map = NMO_ARRAY_DATA(lm_map_t *, &object->maps)[t];
            if (map->vertices.count == 0) {
                continue;
            }
            if (lm->show_polygons) {
                /* the arguments are evaluated right to left: blue first */
                float b = (float)lm_rand(&seed) * 0.000030518509f;
                float g = (float)lm_rand(&seed) * 0.000030518509f;
                float r = (float)lm_rand(&seed) * 0.000030518509f;
                const float c[4] = {r, g, b, 1.0f};
                uint32_t unique = rgbaf_to_color(c);
                for (size_t i = 0; i < map->vertices.count; i++) {
                    NMO_ARRAY_DATA(lm_vertex_t, &map->vertices)[i].diffuse = unique;
                }
                lm_primitive(engine, entity, world, map, transparent); /* ONE, ZERO */
                for (size_t i = 0; i < map->vertices.count; i++) {
                    NMO_ARRAY_DATA(lm_vertex_t, &map->vertices)[i].diffuse = 0xFFFFFFFFu;
                }
                continue;
            }
            if (NMO_ARRAY_DATA(lm_vertex_t, &map->vertices)[0].diffuse != lm->opacity) {
                for (size_t i = 0; i < map->vertices.count; i++) {
                    NMO_ARRAY_DATA(lm_vertex_t, &map->vertices)[i].diffuse = lm->opacity;
                }
            }
            nmo_engine_draw_t *draw = lm_primitive(engine, entity, world, map, transparent);
            if (draw != NULL) {
                draw->texture = map->texture;
                draw->blend = true;
                draw->source_blend = VXBLEND_ZERO;
                draw->dest_blend = VXBLEND_SRCCOLOR;
                draw->projection_z_scale = 1.0001f;
            }
        }
        break; /* one entity */
    }
}

/* AttachRenderCallbacks: each lightmapped object's temporary post render callback */
static void lm_attach(nmo_engine_t *engine, lightmap_t *lm)
{
    for (size_t o = 0; o < lm->objects.count; o++) {
        nmo_object_id_t id = NMO_ARRAY_DATA(lm_object_t *, &lm->objects)[o]->object;
        if (id != 0 && eng_entity_index(engine, id) >= 0) {
            eng_entity_callback_t callback = {id, ENG_ENTITY_POST_RENDER, lm_render, lm->node, true, NULL};
            eng_add_entity_callback(engine, &callback);
        }
    }
}

/* LightmapGenerator::GenerateObjects: a prelit-or-not copy of each lightmapped object ("LM name"),
   its faces in their materials with the lightmap a channel (ZERO, SRCCOLOR, unlit) */
static void lm_generate_objects(nmo_engine_t *engine, lightmap_t *lm)
{
    for (size_t o = 0; o < lm->objects.count; o++) {
        lm_object_t *object = NMO_ARRAY_DATA(lm_object_t *, &lm->objects)[o];
        nmo_object_id_t id = object->object;
        int32_t index = eng_entity_index(engine, id);
        nmo_object_id_t mesh = index >= 0 ? eng_lm_entity_mesh(engine, id) : 0;
        nmo_engine_mesh_t shape;
        if (mesh == 0 || object->maps.count == 0 || !nmo_engine_mesh(engine, mesh, &shape)) {
            continue;
        }
        const char *name = nmo_engine_object_name(engine, id);
        char *entity_name = eng_lm_name(engine->host_allocator, "LM %s", name, 0);
        char *mesh_name = eng_lm_name(engine->host_allocator, "LM %s Mesh", name, 0);
        char *material_name = eng_lm_name(engine->host_allocator, "LM %s Material", name, 0);
        nmo_object_id_t nent = entity_name != NULL ? eng_create_object(engine, NMO_CID_3DOBJECT, entity_name) : 0;
        int32_t vcount = 0, icount = 0;
        for (size_t t = 0; t < object->maps.count; t++) {
            vcount += (int32_t)NMO_ARRAY_DATA(lm_map_t *, &object->maps)[t]->vertices.count;
            icount += (int32_t)NMO_ARRAY_DATA(lm_map_t *, &object->maps)[t]->indices.count;
        }
        nmo_mesh_state_t *made = NULL;
        nmo_object_id_t nmesh = mesh_name != NULL ? eng_create_mesh(engine, mesh_name, vcount, icount / 3, &made) : 0;
        nmo_object_id_t nmat = material_name != NULL ? eng_create_object(engine, NMO_CID_MATERIAL, material_name) : 0;
        eng_storage_free(engine->host_allocator, entity_name);
        eng_storage_free(engine->host_allocator, mesh_name);
        eng_storage_free(engine->host_allocator, material_name);
        int32_t nindex = nent != 0 ? eng_entity_index(engine, nent) : -1;
        if (nindex < 0 || nmesh == 0 || made == NULL || nmat == 0) {
            continue;
        }
        eng_entity_set_current_mesh(engine, nent, nmesh);
        eng_entity_add_mesh(engine, nent, nmesh);
        eng_matrix_t world = eng_entity_at(engine, index)->world;
        eng_entity_set_world_matrix(engine, nindex, &world, false);
        int32_t parent = eng_entity_at(engine, index)->parent;
        if (parent >= 0) {
            eng_entity_set_parent(engine, nindex, parent, true);
        }
        eng_material_set_texture(engine, nmat, NMO_ARRAY_DATA(lm_map_t *, &object->maps)[0]->texture);
        bool prelit = shape.prelit;
        const nmo_mesh_state_t *state = nmo_world_get(engine->world, mesh, NMO_CID_MESH);
        int32_t v = 0, f = 0, offset = 0;
        for (size_t t = 0; t < object->maps.count; t++) {
            const lm_map_t *map = NMO_ARRAY_DATA(lm_map_t *, &object->maps)[t];
            for (size_t i = 0; i < map->vertices.count; i++, v++) {
                uint32_t k = NMO_ARRAY_DATA(lm_vertex_t, &map->vertices)[i].index;
                if (k >= (uint32_t)shape.vertex_count) {
                    continue;
                }
                made->vertices[v].position = shape.vertices[k].position;
                if (prelit) {
                    if (made->vertex_colors != NULL) {
                        made->vertex_colors[v] = shape.colors != NULL ? shape.colors[k] : 0xFFFFFFFFu;
                    }
                    if (made->vertex_specular != NULL) {
                        made->vertex_specular[v] = state != NULL && state->vertex_specular != NULL ? state->vertex_specular[k] : 0u;
                    }
                } else {
                    made->vertices[v].normal = shape.vertices[k].normal;
                }
                made->vertices[v].uv = shape.vertices[k].uv;
            }
            for (size_t i = 0; i + 2 < map->indices.count; i += 3, f++) {
                for (int c = 0; c < 3; c++) {
                    made->face_vertex_indices[3 * f + c] = (uint16_t)(offset + NMO_ARRAY_DATA(uint16_t, &map->indices)[i + c]);
                }
            }
            offset += (int32_t)map->vertices.count;
        }
        nmo_mesh_update_bounding_volumes(made);
        /* the geometry written, then what makes the mesh's run time copy */
        if (prelit) {
            eng_mesh_set_lit_mode(engine, nmesh, 0);
        }
        f = 0;
        for (size_t t = 0; t < object->maps.count; t++) {
            const lm_map_t *map = NMO_ARRAY_DATA(lm_map_t *, &object->maps)[t];
            for (size_t face = 0; face < map->indices.count / 3; face++, f++) {
                nmo_object_id_t face_material =
                    face < map->original.count && shape.faces != NULL && NMO_ARRAY_DATA(uint16_t, &map->original)[face] < shape.face_count
                        ? nmo_engine_mesh_material(engine, mesh, (int32_t)shape.faces[NMO_ARRAY_DATA(uint16_t, &map->original)[face]].material_group_idx)
                        : 0;
                eng_mesh_set_face_material(engine, nmesh, f, face_material);
            }
        }
        eng_mesh_handle_t *copy = eng_mesh_handle(engine, nmesh);
        int32_t channel = copy != NULL ? eng_mesh_add_channel(engine, copy, nmat) : -1;
        if (channel >= 0) {
            float *uvs = vcount > 0 ? eng_mesh_channel_uvs_mut(engine, copy, channel) : NULL;
            int32_t u = 0;
            for (size_t t = 0; uvs != NULL && t < object->maps.count; t++) {
                const lm_map_t *map = NMO_ARRAY_DATA(lm_map_t *, &object->maps)[t];
                for (size_t i = 0; i < map->vertices.count; i++, u++) {
                    uvs[2 * u] = NMO_ARRAY_DATA(lm_vertex_t, &map->vertices)[i].u;
                    uvs[2 * u + 1] = NMO_ARRAY_DATA(lm_vertex_t, &map->vertices)[i].v;
                }
            }
            eng_mesh_channel_set_active(engine, copy, channel, true);
            eng_mesh_channel_set_blend(engine, copy, channel, VXBLEND_ZERO, VXBLEND_SRCCOLOR);
            eng_mesh_channel_set_lit(engine, copy, channel, false);
        }
        if (copy != NULL) {
            eng_mesh_build_face_normals(engine, copy);
        }
    }
}

/* Static Lightmap: the lightmaps of the receiving objects made objects of their own (the
   generator then forgets them, keeping the textures) */
nmo_status_t nmo_engine_register_lightmap_manager(nmo_engine_t *engine)
{
    return eng_add_manager(engine, &lightmap_manager, NULL);
}

bool nmo_engine_block_prepare_lightmap(nmo_engine_block_t *block)
{
    return lm_of(block->engine, block->node, true) != NULL;
}

void nmo_engine_block_bake_lightmap(nmo_engine_block_t *block,
    float density, float threshold, int32_t samples, int32_t blur)
{
    nmo_engine_t *engine = block->engine;
    lightmap_t *lm = lm_of(engine, block->node, false);
    if (lm == NULL) return;

    eng_lm_set_objects(engine, &lm->receivers, nmo_engine_block_get_input_object(block, 0));
    eng_lm_set_objects(engine, &lm->occluders, nmo_engine_block_get_input_object(block, 1));
    eng_lm_set_lights(engine, lm, nmo_engine_block_get_input_object(block, 2));
    eng_lm_generate(engine, lm, density, threshold, samples < 1 ? 1 : samples, blur);
}

void nmo_engine_block_load_lightmap(nmo_engine_block_t *block, int chunk_local)
{
    lightmap_t *lm = lm_of(block->engine, block->node, true);
    nmo_object_id_t chunk = nmo_engine_block_local_parameter_id(block, chunk_local);
    if (lm != NULL && chunk != 0) lm_load(block->engine, lm, chunk);
}

void nmo_engine_block_draw_lightmap(nmo_engine_block_t *block, bool show_polygons, int opacity_input)
{
    lightmap_t *lm = lm_of(block->engine, block->node, false);
    if (lm == NULL) return;
    lm->show_polygons = show_polygons;
    float opacity[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    nmo_engine_block_get_input_value(block, opacity_input, opacity, sizeof(opacity));
    lm->opacity = vxcolor_to_color(opacity);
    lm_attach(block->engine, lm);
}

void nmo_engine_block_materialize_lightmap(nmo_engine_block_t *block)
{
    lightmap_t *lm = lm_of(block->engine, block->node, false);
    if (lm == NULL) return;
    lm_generate_objects(block->engine, lm);
    eng_lm_clean(block->engine, lm, false);
}
