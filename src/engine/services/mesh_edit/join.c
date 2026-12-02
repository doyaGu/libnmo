/** @file mesh_join.c World-space matching and following of mesh vertices. */

#include "mesh_edit.h"
#include "engine/sdk/nmo_engine_mesh_edit.h"

#include <string.h>

/* A vertex of the owner's mesh takes vertex `iv` of joined object `ie` (-1: none) */
typedef struct mm_correspondence {
    int32_t ie, iv;
} mm_correspondence_t;

void nmo_engine_mesh_follow_vertices(nmo_engine_t *engine, nmo_object_id_t entity, const void *joined,
                                     size_t joined_size, const void *table, size_t table_size)
{
    if (engine == NULL || table == NULL) {
        return;
    }
    int32_t index = eng_entity_index(engine, entity);
    nmo_object_id_t mesh = nmo_engine_entity_mesh_id(engine, entity);
    eng_mesh_handle_t *copy = eng_mesh_edit_state(engine, mesh) != NULL ? eng_mesh_handle(engine, mesh) : NULL;
    if (index < 0 || copy == NULL) {
        return;
    }
    size_t objects = joined != NULL ? joined_size / sizeof(nmo_object_id_t) : 0;
    eng_matrix_t inverse;
    eng_matrix_inverse(&inverse, &eng_entity_at(engine, index)->world);
    eng_matrix_t *into =
        objects > 0 && objects <= SIZE_MAX / sizeof(eng_matrix_t)
            ? (eng_matrix_t *)eng_storage_alloc(engine->host_allocator,
                                                objects * sizeof(eng_matrix_t))
            : NULL;
    nmo_object_id_t *meshes =
        objects > 0
            ? (nmo_object_id_t *)eng_storage_calloc(engine->host_allocator, objects,
                                                    sizeof(nmo_object_id_t))
            : NULL;
    for (size_t c = 0; into != NULL && meshes != NULL && c < objects; c++) {
        nmo_object_id_t object = 0;
        memcpy(&object, (const uint8_t *)joined + c * sizeof(object), sizeof(object));
        int32_t at = eng_entity_index(engine, object);
        eng_matrix_identity(&into[c]);
        if (at >= 0) {
            eng_matrix_multiply(&into[c], &inverse, &eng_entity_at(engine, at)->world);
            meshes[c] = nmo_engine_entity_mesh_id(engine, object);
        }
    }
    uint32_t count = eng_mesh_edit_vertex_count(engine, mesh);
    size_t held = table_size / sizeof(mm_correspondence_t);
    for (uint32_t i = 0; into != NULL && meshes != NULL && i < count && i < held; i++) {
        mm_correspondence_t link;
        memcpy(&link, (const uint8_t *)table + i * sizeof(link), sizeof(link));
        if (link.ie < 0 || (size_t)link.ie >= objects || meshes[link.ie] == 0) {
            continue;
        }
        uint32_t other_count = 0;
        const nmo_vertex_t *other = eng_mesh_edit_vertices(engine, meshes[link.ie], &other_count);
        if (other == NULL || link.iv < 0 || (uint32_t)link.iv >= other_count) {
            continue;
        }
        eng_vector_t p = other[link.iv].position,
                     n = {other[link.iv].normal.x + p.x, other[link.iv].normal.y + p.y,
                          other[link.iv].normal.z + p.z};
        eng_vector_t at, tip;
        eng_vector_transform(&at, &into[link.ie], &p);
        eng_vector_transform(&tip, &into[link.ie], &n);
        tip.x -= at.x, tip.y -= at.y, tip.z -= at.z;
        eng_vector_normalize(&tip);
        copy->vertices[i].position = at;
        copy->vertices[i].normal = (nmo_vector_t){tip.x, tip.y, tip.z};
    }
    eng_storage_free(engine->host_allocator, into);
    eng_storage_free(engine->host_allocator, meshes);
    eng_mesh_build_face_normals(engine, copy);
    eng_mesh_vertices_moved(engine, copy, false);
    eng_entity_set_user_box(engine, index, NULL, NULL, false); /* the box the block may have set */
}

void *nmo_engine_mesh_match_vertices(nmo_engine_t *engine, nmo_object_id_t owner,
                                     const nmo_object_id_t *objects, size_t count, size_t total,
                                     nmo_engine_vertex_match_threshold_fn read_threshold, void *user,
                                     size_t *bytes)
{
    if (bytes != NULL) {
        *bytes = 0;
    }
    if (engine == NULL || read_threshold == NULL || (objects == NULL && count != 0)) {
        return NULL;
    }
    eng_vector_t *positions =
        total > 0 && total <= SIZE_MAX / sizeof(*positions)
            ? (eng_vector_t *)eng_storage_alloc(engine->host_allocator, total * sizeof(*positions))
            : NULL;
    mm_correspondence_t *of =
        total > 0 && total <= SIZE_MAX / sizeof(*of)
            ? (mm_correspondence_t *)eng_storage_alloc(engine->host_allocator, total * sizeof(*of))
            : NULL;
    size_t at = 0;
    for (size_t o = 0; positions != NULL && of != NULL && o < count; o++) {
        uint32_t vertices = 0;
        const nmo_vertex_t *v =
            eng_mesh_edit_vertices(engine, nmo_engine_entity_mesh_id(engine, objects[o]), &vertices);
        int32_t index = eng_entity_index(engine, objects[o]);
        for (uint32_t i = 0; v != NULL && index >= 0 && i < vertices && at < total; i++, at++) {
            eng_vector_t p = v[i].position;
            eng_vector_transform(&positions[at], &eng_entity_at(engine, index)->world, &p);
            of[at] = (mm_correspondence_t){(int32_t)o, (int32_t)i};
        }
    }
    nmo_engine_entity_handle_t handle;
    bool has_owner = nmo_engine_entity_handle(engine, owner, &handle);
    nmo_object_id_t mesh = nmo_engine_entity_mesh_id(engine, owner);
    uint32_t mine = 0;
    const nmo_vertex_t *own = eng_mesh_edit_vertices(engine, mesh, &mine);
    mm_correspondence_t *table =
        own != NULL && mine > 0 && has_owner
            ? (mm_correspondence_t *)eng_storage_alloc(engine->host_allocator,
                                                       mine * sizeof(mm_correspondence_t))
            : NULL;
    float threshold = read_threshold(user);
    int32_t owner_index =
        has_owner && nmo_engine_entity_resolve(engine, handle) != 0 ? eng_entity_index(engine, owner) : -1;
    uint32_t current_count;
    own = eng_mesh_edit_vertices(engine, mesh, &current_count);
    if (owner_index < 0 || own == NULL || current_count != mine) {
        eng_storage_free(engine->host_allocator, table);
        table = NULL;
    }
    threshold *= threshold;
    for (uint32_t i = 0; table != NULL && i < mine; i++) {
        eng_vector_t p = own[i].position, world;
        eng_vector_transform(&world, &eng_entity_at(engine, owner_index)->world, &p);
        float best = 66666666.0f;
        table[i] = (mm_correspondence_t){-1, -1};
        for (size_t j = 0; positions != NULL && j < at; j++) {
            float dx = world.x - positions[j].x, dy = world.y - positions[j].y, dz = world.z - positions[j].z;
            float d = dx * dx + dy * dy + dz * dz;
            if (d < threshold && d < best) {
                best = d;
                table[i] = (mm_correspondence_t){of[j].ie, of[j].iv};
            }
        }
    }
    eng_storage_free(engine->host_allocator, positions);
    eng_storage_free(engine->host_allocator, of);
    if (table != NULL && bytes != NULL) {
        *bytes = (size_t)mine * sizeof(*table);
    }
    return table;
}

void nmo_engine_entity_follow_visible_bounds(nmo_engine_t *engine, nmo_object_id_t entity, const void *joined,
                                             size_t size)
{
    if (engine == NULL || joined == NULL) {
        return;
    }
    int32_t owner = eng_entity_index(engine, entity);
    if (owner < 0 || !eng_entity_all_outside_frustum(engine, owner)) {
        return;
    }
    for (size_t c = 0; c < size / sizeof(nmo_object_id_t); ++c) {
        nmo_object_id_t object;
        memcpy(&object, (const uint8_t *)joined + c * sizeof(object), sizeof(object));
        int32_t at = eng_entity_index(engine, object);
        if (at >= 0 && !eng_entity_all_outside_frustum(engine, at)) {
            eng_vector_t low, high;
            if (!eng_entity_world_box(engine, at, &low, &high)) {
                low = high = eng_entity_position(engine, at, -1);
            }
            eng_entity_set_user_box(engine, owner, &low, &high, false);
            break;
        }
    }
}
