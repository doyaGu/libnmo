/**
 * @file meshes.c
 * @brief The meshes a frame draws, the world's: the handles blocks edit them through, their channels,
 *        normals and material groups, the meshes of an entity, and the mesh
 *        views a host reads (a physics provider's shapes).
 */

#include "../../engine_internal.h"
#include "mesh.h"
#include "../material/material.h"
#include "object/builtin/nmo_mesh_schemas.h"

#include "core/nmo_arena.h"
#include "core/nmo_utils.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_material_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/nmo_class_ids.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_query.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* VXCHANNEL_FLAGS */
#define VXCHANNEL_ACTIVE 0x00000001u
#define VXCHANNEL_SAMEUV 0x00800000u
#define VXCHANNEL_NOTLIT 0x01000000u

/*
 * Host-allocator view cache for nmo_engine_mesh() read-only queries (outside runtime_region).
 * Keeps derived normals and resolved channel arrays off nmo_world / runtime_region.
 */
typedef struct eng_mesh_view_entry {
    nmo_object_id_t mesh;
    nmo_vertex_t *vertices;
    uint32_t vertex_capacity;
    nmo_vector_t *normals;
    uint32_t normal_capacity;
    nmo_engine_channel_t *channels;
    uint32_t channel_capacity;
} eng_mesh_view_entry_t;

typedef struct eng_mesh_view_cache {
    eng_mesh_view_entry_t *entries;
    size_t count;
    size_t capacity;
} eng_mesh_view_cache_t;

typedef struct eng_meshes {
    nmo_component_id_t handle_cid;
    uint32_t version; /* the last version a changed mesh took */
    eng_mesh_view_cache_t *views; /* Host-allocator read-only view cache, outside runtime_region */
} eng_meshes_t;

static inline eng_meshes_t *meshes_state(const nmo_engine_t *engine)
{
    return (eng_meshes_t *)eng_manager_slot_state(engine, ENG_MANAGER_SLOT_MESHES);
}

static eng_mesh_view_entry_t *mesh_view_find_or_add(nmo_allocator_t *allocator,
                                                    eng_mesh_view_cache_t *cache,
                                                    nmo_object_id_t mesh)
{
    if (cache == NULL) {
        return NULL;
    }
    for (size_t i = 0; i < cache->count; i++) {
        if (cache->entries[i].mesh == mesh) {
            return &cache->entries[i];
        }
    }
    if (cache->count >= cache->capacity) {
        size_t new_cap = cache->capacity ? cache->capacity * 2u : 8u;
        if (new_cap < cache->capacity || new_cap > SIZE_MAX / sizeof(eng_mesh_view_entry_t)) {
            return NULL;
        }
        eng_mesh_view_entry_t *grown = (eng_mesh_view_entry_t *)nmo_realloc_copy(
            allocator, cache->entries, cache->capacity * sizeof(eng_mesh_view_entry_t),
            new_cap * sizeof(eng_mesh_view_entry_t), _Alignof(eng_mesh_view_entry_t));
        if (grown == NULL) {
            return NULL;
        }
        cache->entries = grown;
        cache->capacity = new_cap;
    }
    eng_mesh_view_entry_t *entry = &cache->entries[cache->count++];
    memset(entry, 0, sizeof(*entry));
    entry->mesh = mesh;
    return entry;
}

static const nmo_vertex_t *mesh_view_derived_vertices(nmo_allocator_t *allocator,
                                                      eng_mesh_view_entry_t *entry,
                                                      const nmo_mesh_state_t *state)
{
    if (entry == NULL || state->vertex_count == 0 || state->vertices == NULL) {
        return state->vertices;
    }
    size_t vertex_bytes;
    if (!nmo_safe_mul_size(state->vertex_count, sizeof(nmo_vertex_t), &vertex_bytes)) {
        return state->vertices;
    }
    if (entry->vertex_capacity < state->vertex_count) {
        nmo_vertex_t *buf = (nmo_vertex_t *)nmo_realloc_copy(
            allocator, entry->vertices, (size_t)entry->vertex_capacity * sizeof(nmo_vertex_t),
            vertex_bytes, _Alignof(nmo_vertex_t));
        if (buf == NULL) {
            return state->vertices;
        }
        entry->vertices = buf;
        entry->vertex_capacity = state->vertex_count;
    }
    size_t normal_bytes;
    if (entry->normal_capacity < state->vertex_count &&
        nmo_safe_mul_size(state->vertex_count, sizeof(nmo_vector_t), &normal_bytes)) {
        nmo_vector_t *nbuf = (nmo_vector_t *)nmo_realloc_copy(
            allocator, entry->normals, (size_t)entry->normal_capacity * sizeof(nmo_vector_t),
            normal_bytes, _Alignof(nmo_vector_t));
        if (nbuf != NULL) {
            entry->normals = nbuf;
            entry->normal_capacity = state->vertex_count;
        }
    }
    /* Always rebuild from live state->vertices so in-place nmo_world_buffer_mut edits
       and checkpoint restores at the same address are immediately visible to queries. */
    memcpy(entry->vertices, state->vertices, vertex_bytes);
    if (entry->normals != NULL && entry->normal_capacity >= state->vertex_count &&
        nmo_mesh_build_vertex_normals(state, entry->normals) == NMO_OK) {
        for (uint32_t v = 0; v < state->vertex_count; v++) {
            entry->vertices[v].normal = entry->normals[v];
        }
    }
    return entry->vertices;
}

static const nmo_engine_channel_t *mesh_view_channels(const nmo_engine_t *engine,
                                                      nmo_object_id_t mesh,
                                                      const nmo_mesh_state_t *state,
                                                      eng_mesh_view_entry_t *entry,
                                                      int32_t *out_count)
{
    uint32_t count = state->material_channel_count;
    if (count == 0 || state->material_channels == NULL || entry == NULL) {
        *out_count = 0;
        return NULL;
    }
    if (entry->channel_capacity < count) {
        size_t channel_bytes;
        if (!nmo_safe_mul_size(count, sizeof(nmo_engine_channel_t), &channel_bytes)) {
            *out_count = 0;
            return NULL;
        }
        nmo_engine_channel_t *buf = (nmo_engine_channel_t *)nmo_realloc_copy(
            engine->host_allocator, entry->channels,
            (size_t)entry->channel_capacity * sizeof(nmo_engine_channel_t),
            channel_bytes, _Alignof(nmo_engine_channel_t));
        if (buf == NULL) {
            *out_count = 0;
            return NULL;
        }
        entry->channels = buf;
        entry->channel_capacity = count;
    }
    for (uint32_t c = 0; c < count; c++) {
        const nmo_material_channel_t *world = &state->material_channels[c];
        entry->channels[c] = (nmo_engine_channel_t){
            .material = nmo_world_ref(engine->world, mesh, &world->material),
            .source_blend = (int32_t)world->source_blend,
            .dest_blend = (int32_t)world->dest_blend,
            .active = (world->flags & VXCHANNEL_ACTIVE) != 0,
            .lit = (world->flags & VXCHANNEL_NOTLIT) == 0,
            .mask = c < 16 ? (uint16_t)(1u << c) : 0,
            .uvs = !(world->flags & VXCHANNEL_SAMEUV) && world->uv_coords != NULL &&
                           world->uv_count >= state->vertex_count && state->vertex_count > 0
                       ? &world->uv_coords[0].x : NULL,
        };
    }
    *out_count = (int32_t)count;
    return entry->channels;
}

void eng_release_mesh_handle(eng_mesh_handle_t *copy)
{
    nmo_array_dispose(&copy->channels);
}

nmo_object_id_t nmo_engine_entity_mesh_id(const nmo_engine_t *engine, nmo_object_id_t entity)
{
    const nmo_3dentity_state_t *state =
        engine != NULL ? nmo_world_get(engine->world, entity, NMO_CID_3DENTITY) : NULL;
    return state != NULL ? nmo_world_ref(engine->world, entity, &state->current_mesh) : 0;
}

/* ============================================================================
 * Meshes
 * ============================================================================ */

const nmo_mesh_state_t *eng_mesh_state(const nmo_engine_t *engine, nmo_object_id_t mesh)
{
    return (const nmo_mesh_state_t *)nmo_world_get(engine->world, mesh, NMO_CID_MESH);
}

static void mesh_handle_remove(void *user, nmo_world_t *world, nmo_object_id_t id, void *data)
{
    (void)user;
    (void)world;
    (void)id;
    eng_release_mesh_handle((eng_mesh_handle_t *)data);
}

eng_mesh_handle_t *eng_mesh_handle_find(const nmo_engine_t *engine, nmo_object_id_t mesh)
{
    const eng_meshes_t *meshes = meshes_state(engine);
    eng_mesh_handle_t *handle = meshes != NULL && meshes->handle_cid != 0 && mesh != 0
        ? (eng_mesh_handle_t *)nmo_world_get(engine->world, mesh, meshes->handle_cid)
        : NULL;
    return handle && handle->mesh ? handle : NULL;
}

/* The index of the mesh layer's field `name`, for nmo_world_buffer_mut() */
static uint16_t mesh_field(const nmo_engine_t *engine, const char *name)
{
    const nmo_type_descriptor_t *type = nmo_type_query_find_by_class_id(engine->types, NMO_CID_MESH);
    for (uint16_t f = 0; type != NULL && f < type->field_count; f++) {
        if (type->fields[f].name != NULL && strcmp(type->fields[f].name, name) == 0) return f;
    }
    return UINT16_MAX;
}

/* The mesh's vertices, the world's, to change (a file's copied into the world the first time);
   NULL for none or out of memory */
static nmo_vertex_t *mesh_vertices_mut(nmo_engine_t *engine, nmo_object_id_t mesh)
{
    const nmo_mesh_state_t *state = eng_mesh_state(engine, mesh);
    return state != NULL && state->vertex_count > 0 && state->vertices != NULL
        ? nmo_world_buffer_mut(engine->world, mesh, NMO_CID_MESH, mesh_field(engine, "vertices")) : NULL;
}

#ifdef NMO_COW_ENABLED
/* Do not evaluate an operation or expose a handle during load. The first
 * actual edit still derives normals, constructs channels and bumps version. */
int nmo_engine_mesh_reserve_target(nmo_engine_block_t *block, uint32_t message)
{
    if (message != NMO_ENGINE_MSG_LOAD || !block->engine->runtime_region) return NMO_ENGINE_BR_OK;
    nmo_engine_t *e = block->engine;
    const eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &e->nodes)[block->node];
    nmo_object_id_t id = node->owner;
    if (node->target >= 0) {
        eng_param_t *pin = &NMO_ARRAY_DATA(eng_param_t, &e->params)[node->target];
        const eng_param_t *source = eng_param_real_source(e, pin);
        if (!source || source->operation >= 0 || source->array_value || source->value.size != sizeof(id))
            return NMO_ENGINE_BR_OK;
        memcpy(&id, eng_param_view(e, source).data, sizeof(id));
    }
    const eng_meshes_t *meshes = meshes_state(e);
    const nmo_mesh_state_t *state = eng_mesh_state(e, id);
    if (!meshes || !meshes->handle_cid || !state || !state->vertex_count ||
        state->vertex_count > 4096 || state->material_channel_count ||
        nmo_world_get(e->world, id, meshes->handle_cid)) return NMO_ENGINE_BR_OK;
    nmo_vertex_t *vertices = mesh_vertices_mut(e, id);
    if (vertices) {
        eng_mesh_handle_t *copy = nmo_world_sparse_ensure(e->world, id, meshes->handle_cid);
        if (copy) {
            copy->storage = e->world_allocator;
            copy->vertices = vertices;
        }
    }
    return NMO_ENGINE_BR_OK;
}
#endif

/* A mesh's handle for the blocks that change it: the world's vertices, made writable, with the
   normals CK builds from the faces when the file saved none (built the first time) */
static eng_mesh_handle_t *eng_make_mesh_handle(nmo_engine_t *engine, nmo_object_id_t mesh,
                                           const nmo_mesh_state_t *state)
{
    eng_meshes_t *meshes = meshes_state(engine);
    nmo_vertex_t *vertices = state->vertex_count > 0 ? mesh_vertices_mut(engine, mesh) : NULL;
    if (meshes == NULL || meshes->handle_cid == 0 || (state->vertex_count > 0 && vertices == NULL)) {
        return NULL;
    }
    eng_mesh_handle_t *copy = nmo_world_sparse_ensure(engine->world, mesh, meshes->handle_cid);
    if (copy == NULL) {
        return NULL;
    }
    state = eng_mesh_state(engine, mesh);
    size_t count = state->vertex_count;
    nmo_vector_t *normals = nmo_mesh_normals_are_derived(state) && count <= SIZE_MAX / sizeof(nmo_vector_t)
                                ? (nmo_vector_t *)eng_storage_alloc(engine->host_allocator,
                                                                    count * sizeof(nmo_vector_t))
                                : NULL;
    if (normals != NULL && nmo_mesh_build_vertex_normals(state, normals) == NMO_OK) {
        for (size_t v = 0; v < count; v++) {
            vertices[v].normal = normals[v];
        }
    }
    eng_storage_free(engine->host_allocator, normals);
    copy->storage = engine->world_allocator;
    copy->mesh = mesh;
    copy->vertices = vertices;
    copy->version = eng_mesh_next_version(engine);
    eng_mesh_channels_changed(engine, copy);
    return copy;
}

/* The handle's view of the world's channels: a channel without UVs of its own (VXCHANNEL_SAMEUV,
   or fewer than the vertices) uses the mesh's, and channel c draws on the faces whose channel
   mask has bit c (every face past the sixteenth) */
void eng_mesh_channels_changed(nmo_engine_t *engine, eng_mesh_handle_t *copy)
{
    const nmo_mesh_state_t *state = eng_mesh_state(engine, copy->mesh);
    uint32_t count = state != NULL ? state->material_channel_count : 0;
    copy->channels.count = 0;
    for (uint32_t c = 0; c < count; c++) {
        const nmo_material_channel_t *world = &state->material_channels[c];
        nmo_engine_channel_t *channel = NULL;
        if (!NMO_ARRAY_PUSH(&copy->channels, copy->storage, channel)) {
            break;
        }
        *channel = (nmo_engine_channel_t){
            .material = nmo_world_ref(engine->world, copy->mesh, &world->material),
            .source_blend = (int32_t)world->source_blend,
            .dest_blend = (int32_t)world->dest_blend,
            .active = (world->flags & VXCHANNEL_ACTIVE) != 0,
            .lit = (world->flags & VXCHANNEL_NOTLIT) == 0,
            .mask = c < 16 ? (uint16_t)(1u << c) : 0,
            .uvs = !(world->flags & VXCHANNEL_SAMEUV) && world->uv_coords != NULL &&
                           world->uv_count >= state->vertex_count && state->vertex_count > 0
                       ? &world->uv_coords[0].x : NULL,
        };
    }
}

int32_t eng_mesh_channel(const eng_mesh_handle_t *copy, nmo_object_id_t material)
{
    for (size_t c = 0; copy != NULL && c < copy->channels.count; c++) {
        if (NMO_ARRAY_DATA(nmo_engine_channel_t, &copy->channels)[c].material == material) {
            return (int32_t)c;
        }
    }
    return -1;
}

/* World channel `channel` of the handle's mesh, to change; NULL for none */
static nmo_material_channel_t *mesh_channel_mut(nmo_engine_t *engine, eng_mesh_handle_t *copy, int32_t channel)
{
    nmo_mesh_state_t *state = eng_mesh_state_mut(engine, copy->mesh, NULL);
    return state != NULL && channel >= 0 && (uint32_t)channel < state->material_channel_count
        ? &state->material_channels[channel] : NULL;
}

int32_t eng_mesh_add_channel(nmo_engine_t *engine, eng_mesh_handle_t *copy, nmo_object_id_t material)
{
    nmo_arena_t *arena = NULL;
    nmo_mesh_state_t *state = eng_mesh_state_mut(engine, copy->mesh, &arena);
    nmo_face_t *faces = state != NULL ? eng_mesh_faces_mut(engine, copy->mesh) : NULL;
    state = eng_mesh_state_mut(engine, copy->mesh, &arena);
    if (state == NULL || state->material_channel_count >= INT32_MAX) {
        return -1;
    }
    size_t count = state->material_channel_count;
    nmo_material_channel_t *grown = nmo_arena_alloc(arena, (count + 1u) * sizeof(*grown),
                                                    _Alignof(nmo_material_channel_t));
    if (grown == NULL) {
        return -1;
    }
    if (count > 0) memcpy(grown, state->material_channels, count * sizeof(*grown));
    nmo_ref_t ref = nmo_ref_from_id(0);
    grown[count] = (nmo_material_channel_t){
        .material = material != 0 && nmo_world_ref_to(engine->world, copy->mesh, material, &ref) ? ref : nmo_ref_from_id(0),
        .flags = VXCHANNEL_ACTIVE | VXCHANNEL_SAMEUV,
        .source_blend = VXBLEND_DESTCOLOR,
        .dest_blend = VXBLEND_ZERO,
    };
    state->material_channels = grown;
    state->material_channel_count = (uint32_t)count + 1u;
    state->has_material_channels = 1;
    /* RCKMesh::AddChannel: every face draws the new channel */
    for (uint32_t f = 0; faces != NULL && count < 16 && f < state->face_count; f++) {
        faces[f].channel_mask |= (uint16_t)(1u << count);
    }
    eng_mesh_channels_changed(engine, copy);
    return (int32_t)count;
}

void eng_mesh_remove_channel(nmo_engine_t *engine, eng_mesh_handle_t *copy, int32_t channel)
{
    nmo_face_t *faces = eng_mesh_faces_mut(engine, copy->mesh);
    nmo_mesh_state_t *state = eng_mesh_state_mut(engine, copy->mesh, NULL);
    if (state == NULL || channel < 0 || (uint32_t)channel >= state->material_channel_count) {
        return;
    }
    memmove(&state->material_channels[channel], &state->material_channels[channel + 1],
            (state->material_channel_count - (uint32_t)channel - 1u) * sizeof(*state->material_channels));
    state->material_channel_count--;
    /* RCKMesh::RemoveChannel: the faces' bits past it move down one */
    uint32_t lower = channel > 0 && channel < 32 ? (1u << channel) - 1u : 0u;
    for (uint32_t f = 0; faces != NULL && f < state->face_count; f++) {
        uint32_t mask = faces[f].channel_mask;
        faces[f].channel_mask = (uint16_t)((mask & lower) | (channel < 31 ? (mask >> (channel + 1)) << channel : 0u));
    }
    eng_mesh_channels_changed(engine, copy);
}

void eng_mesh_channel_set_blend(nmo_engine_t *engine, eng_mesh_handle_t *copy, int32_t channel,
                                int32_t source_blend, int32_t dest_blend)
{
    nmo_material_channel_t *world = mesh_channel_mut(engine, copy, channel);
    if (world == NULL) return;
    world->source_blend = (uint32_t)source_blend;
    world->dest_blend = (uint32_t)dest_blend;
    eng_mesh_channels_changed(engine, copy);
}

void eng_mesh_channel_set_material(nmo_engine_t *engine, eng_mesh_handle_t *copy, int32_t channel,
                                   nmo_object_id_t material)
{
    nmo_material_channel_t *world = mesh_channel_mut(engine, copy, channel);
    if (world == NULL) return;
    nmo_ref_t ref = nmo_ref_from_id(0);
    world->material = material != 0 && nmo_world_ref_to(engine->world, copy->mesh, material, &ref) ? ref : nmo_ref_from_id(0);
    eng_mesh_channels_changed(engine, copy);
}

void eng_mesh_channel_set_active(nmo_engine_t *engine, eng_mesh_handle_t *copy, int32_t channel, bool active)
{
    nmo_material_channel_t *world = mesh_channel_mut(engine, copy, channel);
    if (world == NULL) return;
    world->flags = active ? world->flags | VXCHANNEL_ACTIVE : world->flags & ~(uint32_t)VXCHANNEL_ACTIVE;
    eng_mesh_channels_changed(engine, copy);
}

void eng_mesh_channel_set_lit(nmo_engine_t *engine, eng_mesh_handle_t *copy, int32_t channel, bool lit)
{
    nmo_material_channel_t *world = mesh_channel_mut(engine, copy, channel);
    if (world == NULL) return;
    world->flags = lit ? world->flags & ~(uint32_t)VXCHANNEL_NOTLIT : world->flags | VXCHANNEL_NOTLIT;
    eng_mesh_channels_changed(engine, copy);
}

float *eng_mesh_channel_uvs_mut(nmo_engine_t *engine, eng_mesh_handle_t *copy, int32_t channel)
{
    nmo_arena_t *arena = NULL;
    nmo_mesh_state_t *state = eng_mesh_state_mut(engine, copy->mesh, &arena);
    if (state == NULL || channel < 0 || (uint32_t)channel >= state->material_channel_count ||
        state->vertex_count == 0) {
        return NULL;
    }
    nmo_material_channel_t *world = &state->material_channels[channel];
    uint32_t count = state->vertex_count;
    bool own = !(world->flags & VXCHANNEL_SAMEUV) && world->uv_coords != NULL && world->uv_count >= count;
    if (own && nmo_arena_owns(arena, world->uv_coords)) {
        return &world->uv_coords[0].x;
    }
    nmo_vector2_t *uvs = nmo_arena_alloc(arena, count * sizeof(*uvs), _Alignof(nmo_vector2_t));
    if (uvs == NULL) {
        return NULL;
    }
    /* a file's UVs copied into the world, else zero ones (AddChannel's) */
    for (uint32_t v = 0; v < count; v++) {
        uvs[v] = own ? world->uv_coords[v] : (nmo_vector2_t){0.0f, 0.0f};
    }
    world->uv_coords = uvs;
    world->uv_count = count;
    world->flags &= ~(uint32_t)VXCHANNEL_SAMEUV;
    eng_mesh_channels_changed(engine, copy);
    return &uvs[0].x;
}

static eng_mesh_handle_t *mesh_handle_for_state(nmo_engine_t *engine, nmo_object_id_t mesh,
                                                 const nmo_mesh_state_t *state)
{
    eng_mesh_handle_t *copy = eng_mesh_handle_find(engine, mesh);
    if (copy == NULL) return eng_make_mesh_handle(engine, mesh, state);
    /* the world's vertices may have moved (a new vertex count, a file's again) */
    bool refresh_channels = copy->channels.count || state->material_channel_count;
    if (copy->vertices != state->vertices) copy->vertices = mesh_vertices_mut(engine, mesh);
    if (refresh_channels) eng_mesh_channels_changed(engine, copy);
    return copy;
}

eng_mesh_handle_t *eng_mesh_handle(nmo_engine_t *engine, nmo_object_id_t mesh)
{
    const nmo_mesh_state_t *state = eng_mesh_state(engine, mesh);
    return state ? mesh_handle_for_state(engine, mesh, state) : NULL;
}

bool eng_copy_mesh_values(nmo_engine_t *engine, nmo_object_id_t original, nmo_object_id_t copy)
{
    /* everything but the version is the world's copy of the row: a handle for a handle, so the
       frame draws the copy from its data */
    if (eng_mesh_handle_find(engine, original) == NULL) return true;
    eng_mesh_handle_t *dest = eng_mesh_handle(engine, copy);
    if (dest == NULL) return false;
    dest->version = eng_mesh_next_version(engine);
    if (engine->mesh_box_dirty.count != 0u &&
        eng_map_get(&engine->mesh_box_dirty, original) >= 0) {
        eng_mesh_mark_box_dirty(engine, copy);
    }
    return true;
}

bool nmo_engine_mesh(const nmo_engine_t *engine, nmo_object_id_t mesh, nmo_engine_mesh_t *out)
{
    const nmo_mesh_state_t *state = engine != NULL ? eng_mesh_state(engine, mesh) : NULL;
    if (state == NULL || out == NULL) {
        return false;
    }
    eng_mesh_handle_t *copy = eng_mesh_handle_find(engine, mesh);
    bool need_normals = copy == NULL && nmo_mesh_normals_are_derived(state) &&
                        state->vertex_count > 0 && state->vertices != NULL;
    bool need_channels = state->material_channel_count > 0 && state->material_channels != NULL;
    const eng_meshes_t *meshes = meshes_state(engine);
    eng_mesh_view_entry_t *view = (need_normals || need_channels) && meshes != NULL
        ? mesh_view_find_or_add(engine->host_allocator, meshes->views, mesh)
        : NULL;

    memset(out, 0, sizeof(*out));
    out->vertex_count = (int32_t)state->vertex_count;
    out->vertices = need_normals ? mesh_view_derived_vertices(engine->host_allocator, view, state) : state->vertices;
    out->colors = state->vertex_colors;
    out->speculars = state->vertex_specular;
    out->version = copy != NULL ? copy->version : 0;
    if (need_channels) {
        if (view != NULL) {
            out->channels = mesh_view_channels(engine, mesh, state, view, &out->channel_count);
        } else if (copy != NULL) {
            out->channel_count = (int32_t)copy->channels.count;
            out->channels = copy->channels.data;
        }
    }
    out->face_count = (int32_t)state->face_count;
    out->indices = state->face_vertex_indices;
    out->faces = state->faces;
    out->material_count = (int32_t)state->material_group_count;
    out->prelit = (state->flags & VXMESH_PRELITMODE) != 0;
    out->wrap_u = (state->flags & VXMESH_WRAPU) != 0;
    out->wrap_v = (state->flags & VXMESH_WRAPV) != 0;
    return true;
}

nmo_object_id_t nmo_engine_mesh_material(const nmo_engine_t *engine, nmo_object_id_t mesh,
                                         int32_t group)
{
    const nmo_mesh_state_t *state = engine != NULL ? eng_mesh_state(engine, mesh) : NULL;
    if (state == NULL || group < 0 || (uint32_t)group >= state->material_group_count) {
        return 0;
    }
    return nmo_world_ref(engine->world, mesh, &state->material_groups[group].material);
}

nmo_mesh_state_t *eng_mesh_state_mut(nmo_engine_t *engine, nmo_object_id_t mesh, nmo_arena_t **out_arena)
{
    nmo_arena_t *arena = eng_mesh_state(engine, mesh) != NULL ? nmo_world_arena(engine->world, mesh) : NULL;
    if (out_arena != NULL) *out_arena = arena;
    return arena != NULL ? nmo_world_get_mut(engine->world, mesh, NMO_CID_MESH) : NULL;
}

nmo_face_t *eng_mesh_faces_mut(nmo_engine_t *engine, nmo_object_id_t mesh)
{
    const nmo_mesh_state_t *state = eng_mesh_state(engine, mesh);
    return state != NULL && state->face_count > 0 && state->faces != NULL
        ? nmo_world_buffer_mut(engine->world, mesh, NMO_CID_MESH, mesh_field(engine, "faces")) : NULL;
}

bool eng_mesh_prelit(const nmo_engine_t *engine, nmo_object_id_t mesh)
{
    const nmo_mesh_state_t *state = eng_mesh_state(engine, mesh);
    return state != NULL && (state->flags & VXMESH_PRELITMODE) != 0;
}

bool eng_mesh_set_flags(nmo_engine_t *engine, nmo_object_id_t mesh, uint32_t set, uint32_t clear)
{
    nmo_mesh_state_t *state = eng_mesh_state_mut(engine, mesh, NULL);
    if (state == NULL) return false;
    state->flags = (state->flags & ~clear) | set;
    return true;
}

/* The vertex normals from the faces (CKMesh::BuildNormals' vertex part) */
static void eng_mesh_build_vertex_normals(nmo_allocator_t *storage, const nmo_mesh_state_t *state,
                                          eng_mesh_handle_t *copy)
{
    uint32_t count = state->vertex_count;
    nmo_mesh_state_t moved = *state;
    moved.vertices = copy->vertices;
    nmo_vector_t *normals =
        count > 0 ? (nmo_vector_t *)eng_storage_calloc(storage, count, sizeof(nmo_vector_t)) : NULL;
    if (normals != NULL && nmo_mesh_build_vertex_normals(&moved, normals) == NMO_OK) {
        for (uint32_t v = 0; v < count; v++) {
            copy->vertices[v].normal = normals[v];
        }
    }
    eng_storage_free(storage, normals);
}

void eng_mesh_build_face_normals(nmo_engine_t *engine, eng_mesh_handle_t *copy)
{
    const nmo_mesh_state_t *state = eng_mesh_state(engine, copy->mesh);
    uint32_t count = state != NULL ? state->vertex_count : 0;
    nmo_face_t *faces = count > 0 && state->face_vertex_indices != NULL ? eng_mesh_faces_mut(engine, copy->mesh) : NULL;
    if (faces == NULL) {
        return;
    }
    nmo_mesh_state_t moved = *state;
    moved.vertices = copy->vertices;
    moved.faces = faces;
    nmo_mesh_update_face_normals(&moved);
}

/* The mesh's colors or specular colors (`field`), the world's, to change; a file without them gets
   `fill` for every vertex. NULL for no vertices or out of memory */
static uint32_t *mesh_colors_mut(nmo_engine_t *engine, nmo_object_id_t mesh, const char *field, uint32_t fill)
{
    nmo_arena_t *arena = NULL;
    nmo_mesh_state_t *state = eng_mesh_state_mut(engine, mesh, &arena);
    if (state == NULL || state->vertex_count == 0) return NULL;
    uint32_t **colors = strcmp(field, "vertex_colors") == 0 ? &state->vertex_colors : &state->vertex_specular;
    if (*colors != NULL) return nmo_world_buffer_mut(engine->world, mesh, NMO_CID_MESH, mesh_field(engine, field));
    uint32_t *made = nmo_arena_alloc(arena, state->vertex_count * sizeof(*made), _Alignof(uint32_t));
    for (uint32_t v = 0; made != NULL && v < state->vertex_count; v++) made[v] = fill;
    if (made != NULL) *colors = made;
    return made;
}

void eng_mesh_reset_vertices(nmo_engine_t *engine, eng_mesh_handle_t *copy)
{
    /* the file's: the mesh's document's object (a mesh made at run time has none) */
    const nmo_object_t *object = eng_find_object(engine, copy->mesh);
    const nmo_mesh_state_t *file = object != NULL && nmo_object_get_class_id(object) == NMO_CID_MESH
        ? nmo_object_read_state(object) : NULL;
    const nmo_mesh_state_t *state = eng_mesh_state(engine, copy->mesh);
    if (file == NULL || state == NULL || file->vertices == NULL || copy->vertices == NULL) {
        return;
    }
    uint32_t count = file->vertex_count < state->vertex_count ? file->vertex_count : state->vertex_count;
    if (count == 0 || copy->vertices == file->vertices) {
        return;
    }
    memcpy(copy->vertices, file->vertices, count * sizeof(nmo_vertex_t));
    eng_mesh_mark_box_dirty(engine, copy->mesh);
    if (nmo_mesh_normals_are_derived(file)) {
        eng_mesh_build_vertex_normals(engine->host_allocator, state, copy);
    }
    /* colors the world took from the file or made go back to the file's */
    if (state->vertex_colors != NULL && state->vertex_colors != file->vertex_colors) {
        uint32_t *colors = mesh_colors_mut(engine, copy->mesh, "vertex_colors", 0xFFFFFFFFu);
        for (uint32_t v = 0; colors != NULL && v < count; v++) {
            colors[v] = file->vertex_colors != NULL ? file->vertex_colors[v] : 0xFFFFFFFFu;
        }
    }
    state = eng_mesh_state(engine, copy->mesh);
    if (state->vertex_specular != NULL && state->vertex_specular != file->vertex_specular) {
        uint32_t *speculars = mesh_colors_mut(engine, copy->mesh, "vertex_specular", 0u);
        for (uint32_t v = 0; speculars != NULL && v < count; v++) {
            speculars[v] = file->vertex_specular != NULL ? file->vertex_specular[v] : 0u;
        }
    }
}

uint32_t *eng_mesh_speculars_mut(nmo_engine_t *engine, eng_mesh_handle_t *copy)
{
    return mesh_colors_mut(engine, copy->mesh, "vertex_specular", 0u);
}

uint32_t *eng_mesh_colors_mut(nmo_engine_t *engine, eng_mesh_handle_t *copy)
{
    return mesh_colors_mut(engine, copy->mesh, "vertex_colors", 0xFFFFFFFFu);
}

/* A mesh's state to change, its handle and the arena for its arrays; false for no mesh.
   The arena first: it makes the state writable, which may move it */
static bool eng_mesh_parts(nmo_engine_t *engine, nmo_object_id_t mesh, nmo_mesh_state_t **state,
                           eng_mesh_handle_t **copy, nmo_arena_t **arena)
{
    *copy = eng_mesh_handle(engine, mesh);
    *state = *copy != NULL ? eng_mesh_state_mut(engine, mesh, arena) : NULL;
    return *state != NULL && *copy != NULL;
}

bool eng_mesh_remap_vertices(nmo_engine_t *engine, nmo_object_id_t mesh, const int32_t *sources, int32_t count)
{
    nmo_mesh_state_t *state = NULL;
    eng_mesh_handle_t *copy = NULL;
    nmo_arena_t *arena = NULL;
    if (count < 0 || !eng_mesh_parts(engine, mesh, &state, &copy, &arena)) {
        return false;
    }
    uint32_t old = state->vertex_count;
    size_t n = (size_t)count, room = n > 0 ? n : 1;
    nmo_vertex_t *vertices = (nmo_vertex_t *)nmo_arena_alloc(arena, room * sizeof(nmo_vertex_t), _Alignof(nmo_vertex_t));
    uint32_t *colors = (uint32_t *)nmo_arena_alloc(arena, room * sizeof(uint32_t), _Alignof(uint32_t));
    uint32_t *speculars = (uint32_t *)nmo_arena_alloc(arena, room * sizeof(uint32_t), _Alignof(uint32_t));
    bool weights = state->vertex_weights != NULL && state->vertex_weight_count == old;
    float *new_weights = weights ? (float *)nmo_arena_alloc(arena, room * sizeof(float), _Alignof(float)) : NULL;
    if (vertices == NULL || colors == NULL || speculars == NULL || (weights && new_weights == NULL)) {
        return false;
    }
    /* the channels' UVs, made first so nothing changes on failure */
    bool ok = true;
    nmo_vector2_t **file_uvs = state->material_channel_count > 0
        ? (nmo_vector2_t **)eng_storage_calloc(engine->host_allocator,
                                               state->material_channel_count, sizeof(nmo_vector2_t *))
        : NULL;
    ok = ok && (state->material_channel_count == 0 || file_uvs != NULL);
    for (uint32_t c = 0; ok && c < state->material_channel_count; c++) {
        if (state->material_channels[c].uv_coords != NULL) {
            file_uvs[c] = (nmo_vector2_t *)nmo_arena_alloc(arena, room * sizeof(nmo_vector2_t), _Alignof(nmo_vector2_t));
            ok = file_uvs[c] != NULL;
        }
    }
    if (!ok) {
        eng_storage_free(engine->host_allocator, file_uvs);
        return false;
    }
    for (size_t i = 0; i < n; i++) {
        int32_t from = sources != NULL ? sources[i] : (int32_t)i;
        bool kept = from >= 0 && (uint32_t)from < old;
        nmo_vertex_t none = {0};
        vertices[i] = kept && state->vertices != NULL ? state->vertices[from] : none;
        colors[i] = kept && state->vertex_colors != NULL ? state->vertex_colors[from] : 0xFFFFFFFFu;
        speculars[i] = kept && state->vertex_specular != NULL ? state->vertex_specular[from] : 0u;
        if (weights) {
            new_weights[i] = kept ? state->vertex_weights[from] : 0.0f;
        }
        for (uint32_t c = 0; file_uvs != NULL && c < state->material_channel_count; c++) {
            const nmo_material_channel_t *channel = &state->material_channels[c];
            if (file_uvs[c] != NULL) {
                nmo_vector2_t zero = {0.0f, 0.0f};
                file_uvs[c][i] = kept && (uint32_t)from < channel->uv_count ? channel->uv_coords[from] : zero;
            }
        }
    }
    for (uint32_t c = 0; file_uvs != NULL && c < state->material_channel_count; c++) {
        if (file_uvs[c] != NULL) {
            state->material_channels[c].uv_coords = file_uvs[c];
            state->material_channels[c].uv_count = (uint32_t)n;
        }
    }
    eng_storage_free(engine->host_allocator, file_uvs);
    state->vertices = vertices;
    state->vertex_colors = colors;
    state->vertex_specular = speculars;
    if (weights) {
        state->vertex_weights = new_weights;
        state->vertex_weight_count = (uint32_t)n;
    }
    state->vertex_count = (uint32_t)n;
    copy->vertices = vertices;
    eng_mesh_channels_changed(engine, copy);
    eng_mesh_vertices_moved(engine, copy, false);
    return true;
}

/* The faces at `count`, new ones of vertex 0 in group 0 on every channel */
static bool eng_mesh_resize_faces(nmo_engine_t *engine, nmo_mesh_state_t *state, eng_mesh_handle_t *copy,
                                  nmo_arena_t *arena, uint32_t count)
{
    uint32_t old = state->face_count, kept = old < count ? old : count;
    size_t room = count > 0 ? count : 1;
    nmo_face_t *faces = (nmo_face_t *)nmo_arena_alloc(arena, room * sizeof(nmo_face_t), _Alignof(nmo_face_t));
    uint16_t *indices = (uint16_t *)nmo_arena_alloc(arena, room * 3u * sizeof(uint16_t), _Alignof(uint16_t));
    if (faces == NULL || indices == NULL) {
        return false;
    }
    const nmo_face_t fresh = {{0.0f, 0.0f, 0.0f}, 0u, 0xFFFFu};
    for (uint32_t f = 0; f < count; f++) {
        bool was = f < kept;
        faces[f] = was && state->faces != NULL ? state->faces[f] : fresh;
        for (int k = 0; k < 3; k++) {
            indices[3u * f + (uint32_t)k] = was && state->face_vertex_indices != NULL
                                                ? state->face_vertex_indices[3u * f + (uint32_t)k] : 0u;
        }
    }
    state->faces = faces;
    state->face_vertex_indices = indices;
    state->face_count = count;
    copy->version = eng_mesh_next_version(engine);
    return true;
}

bool eng_mesh_set_face_count(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t count)
{
    nmo_mesh_state_t *state = NULL;
    eng_mesh_handle_t *copy = NULL;
    nmo_arena_t *arena = NULL;
    return eng_mesh_parts(engine, mesh, &state, &copy, &arena) &&
           eng_mesh_resize_faces(engine, state, copy, arena, count > 0 ? (uint32_t)count : 0u);
}

bool eng_mesh_set_vertex_count(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t count)
{
    const nmo_mesh_state_t *state = eng_mesh_state(engine, mesh);
    if (count < 0) {
        count = 0;
    }
    if (state == NULL || (uint32_t)count == state->vertex_count) {
        return state != NULL;
    }
    uint32_t old = state->vertex_count;
    if (!eng_mesh_remap_vertices(engine, mesh, NULL, count)) {
        return false;
    }
    if ((uint32_t)count >= old) {
        return true;
    }
    /* the faces and lines left with a vertex gone go (the indices and lines are the world's own:
       eng_mesh_remap_vertices keeps them; the faces made writable first) */
    nmo_face_t *faces = eng_mesh_faces_mut(engine, mesh);
    nmo_mesh_state_t *changed = eng_mesh_state_mut(engine, mesh, NULL);
    eng_mesh_handle_t *copy = eng_mesh_handle(engine, mesh);
    uint32_t write = 0;
    for (uint32_t f = 0; changed->face_vertex_indices != NULL && f < changed->face_count; f++) {
        const uint16_t *k = &changed->face_vertex_indices[3u * f];
        if (k[0] >= (uint32_t)count || k[1] >= (uint32_t)count || k[2] >= (uint32_t)count) {
            continue;
        }
        if (write != f) {
            memmove(&changed->face_vertex_indices[3u * write], k, 3u * sizeof(uint16_t));
            if (faces != NULL) {
                faces[write] = faces[f];
            }
        }
        write++;
    }
    changed->face_count = changed->face_vertex_indices != NULL ? write : changed->face_count;
    uint32_t lines = 0;
    for (uint32_t l = 0; changed->line_indices != NULL && l < changed->line_count; l++) {
        const uint16_t *k = &changed->line_indices[2u * l];
        if (k[0] < (uint32_t)count && k[1] < (uint32_t)count) {
            memmove(&changed->line_indices[2u * lines++], k, 2u * sizeof(uint16_t));
        }
    }
    changed->line_count = changed->line_indices != NULL ? lines : changed->line_count;
    if (copy != NULL) {
        copy->version = eng_mesh_next_version(engine);
    }
    return true;
}

bool eng_mesh_dissociate_faces(nmo_engine_t *engine, nmo_object_id_t mesh)
{
    const nmo_mesh_state_t *state = eng_mesh_state(engine, mesh);
    size_t corners = state != NULL && state->face_vertex_indices != NULL ? 3u * (size_t)state->face_count : 0;
    if (corners == 0 || corners > 0x10000u) {
        return state != NULL;
    }
    uint32_t old = state->vertex_count;
    size_t most = corners + 2u * (size_t)state->line_count;
    int32_t *sources = most <= SIZE_MAX / sizeof(int32_t)
        ? (int32_t *)eng_storage_alloc(engine->host_allocator, most * sizeof(int32_t))
        : NULL;
    int32_t *first =
        old > 0 ? (int32_t *)eng_storage_calloc(engine->host_allocator, old, sizeof(int32_t)) : NULL;
    if (sources == NULL || (old > 0 && first == NULL)) {
        eng_storage_free(engine->host_allocator, sources);
        eng_storage_free(engine->host_allocator, first);
        return false;
    }
    for (uint32_t v = 0; v < old; v++) {
        first[v] = -1;
    }
    size_t count = 0;
    for (size_t c = 0; c < corners; c++) {
        uint16_t from = state->face_vertex_indices[c];
        sources[count] = from < old ? (int32_t)from : -1;
        if (from < old && first[from] < 0) {
            first[from] = (int32_t)count;
        }
        count++;
    }
    /* lines keep their ends, a vertex no face uses included */
    for (uint32_t i = 0; state->line_indices != NULL && i < 2u * state->line_count; i++) {
        uint16_t from = state->line_indices[i];
        if (from >= old || first[from] >= 0) {
            continue;
        }
        if (count == 0x10000u) {
            eng_storage_free(engine->host_allocator, sources);
            eng_storage_free(engine->host_allocator, first);
            return true;
        }
        first[from] = (int32_t)count;
        sources[count++] = from;
    }
    bool ok = eng_mesh_remap_vertices(engine, mesh, sources, (int32_t)count);
    if (ok) {
        nmo_mesh_state_t *changed = (nmo_mesh_state_t *)eng_mesh_state(engine, mesh);
        for (size_t c = 0; c < corners; c++) {
            changed->face_vertex_indices[c] = (uint16_t)c;
        }
        for (uint32_t i = 0; changed->line_indices != NULL && i < 2u * changed->line_count; i++) {
            uint16_t from = changed->line_indices[i];
            changed->line_indices[i] = from < old && first[from] >= 0 ? (uint16_t)first[from] : 0u;
        }
        changed->has_progressive_mesh = false; /* DestroyPM */
    }
    eng_storage_free(engine->host_allocator, sources);
    eng_storage_free(engine->host_allocator, first);
    return ok;
}

nmo_object_id_t eng_mesh_duplicate(nmo_engine_t *engine, nmo_object_id_t model, nmo_object_id_t source,
                                   const char *name)
{
    const nmo_mesh_state_t *from = eng_mesh_state(engine, source);
    nmo_object_id_t id = from != NULL ? eng_create_related_object_with_options(engine, model, NMO_CID_MESH,
                                                                                 name, false) : 0;
    nmo_arena_t *arena = id != 0 ? nmo_world_arena(engine->world, id) : NULL;
    nmo_mesh_state_t *state = arena != NULL ? nmo_world_get_mut(engine->world, id, NMO_CID_MESH) : NULL;
    if (state == NULL) {
        return 0;
    }
    size_t vertices = from->vertex_count, faces = from->face_count, groups = from->material_group_count;
    state->vertices = vertices > 0 ? (nmo_vertex_t *)nmo_arena_alloc(arena, vertices * sizeof(nmo_vertex_t),
                                                                      _Alignof(nmo_vertex_t)) : NULL;
    state->vertex_colors = vertices > 0 ? (uint32_t *)nmo_arena_alloc(arena, vertices * sizeof(uint32_t),
                                                                       _Alignof(uint32_t)) : NULL;
    state->vertex_specular = vertices > 0 ? (uint32_t *)nmo_arena_alloc(arena, vertices * sizeof(uint32_t),
                                                                         _Alignof(uint32_t)) : NULL;
    state->faces = faces > 0 ? (nmo_face_t *)nmo_arena_alloc(arena, faces * sizeof(nmo_face_t),
                                                             _Alignof(nmo_face_t)) : NULL;
    state->face_vertex_indices = faces > 0 ? (uint16_t *)nmo_arena_alloc(arena, faces * 3u * sizeof(uint16_t),
                                                                         _Alignof(uint16_t)) : NULL;
    state->material_groups = groups > 0 ? (nmo_material_group_t *)nmo_arena_alloc(
                                              arena, groups * sizeof(nmo_material_group_t),
                                              _Alignof(nmo_material_group_t)) : NULL;
    if ((vertices > 0 && (state->vertices == NULL || state->vertex_colors == NULL ||
                          state->vertex_specular == NULL)) ||
        (faces > 0 && (state->faces == NULL || state->face_vertex_indices == NULL)) ||
        (groups > 0 && state->material_groups == NULL)) {
        return 0;
    }
    /* what the source is now: its vertices, colors and faces, the world's */
    if (vertices > 0) {
        memcpy(state->vertices, from->vertices, vertices * sizeof(nmo_vertex_t));
        const uint32_t *colors = from->vertex_colors;
        const uint32_t *speculars = from->vertex_specular;
        for (size_t v = 0; v < vertices; v++) {
            state->vertex_colors[v] = colors != NULL ? colors[v] : 0xFFFFFFFFu;
            state->vertex_specular[v] = speculars != NULL ? speculars[v] : 0u;
        }
    }
    if (faces > 0) {
        memcpy(state->faces, from->faces, faces * sizeof(nmo_face_t));
        memcpy(state->face_vertex_indices, from->face_vertex_indices, faces * 3u * sizeof(uint16_t));
    }
    /* the groups' materials, when the copy's document can refer to them */
    for (size_t g = 0; g < groups; g++) {
        nmo_object_id_t material = nmo_world_ref(engine->world, source, &from->material_groups[g].material);
        nmo_ref_t ref;
        state->material_groups[g] = (nmo_material_group_t){0};
        if (material != 0 && nmo_world_ref_to(engine->world, id, material, &ref)) {
            state->material_groups[g].material = ref;
        }
    }
    state->vertex_count = (uint32_t)vertices;
    state->face_count = (uint32_t)faces;
    state->material_group_count = (uint32_t)groups;
    state->has_material_groups = from->has_material_groups;
    state->flags = from->flags;
    nmo_mesh_update_bounding_volumes(state);
    return id;
}

void eng_mesh_vertices_moved(nmo_engine_t *engine, eng_mesh_handle_t *copy, bool rebuild_normals)
{
    const nmo_mesh_state_t *state = eng_mesh_state(engine, copy->mesh);
    uint32_t count = state != NULL ? state->vertex_count : 0;
    if (count == 0) {
        if (engine->mesh_box_dirty.count != 0u) {
            eng_map_remove(&engine->mesh_box_dirty, copy->mesh);
        }
        return;
    }
    if (rebuild_normals) {
        eng_mesh_build_vertex_normals(engine->host_allocator, state, copy);
        eng_mesh_build_face_normals(engine, copy);
    }
    double sum[3] = {0.0, 0.0, 0.0};
    float low[3], high[3];
    for (uint32_t v = 0; v < count; v++) {
        const nmo_vector_t *p = &copy->vertices[v].position;
        sum[0] += p->x, sum[1] += p->y, sum[2] += p->z;
        if (v == 0u) {
            low[0] = high[0] = p->x;
            low[1] = high[1] = p->y;
            low[2] = high[2] = p->z;
        } else {
            if (p->x < low[0]) low[0] = p->x;
            if (p->y < low[1]) low[1] = p->y;
            if (p->z < low[2]) low[2] = p->z;
            if (p->x > high[0]) high[0] = p->x;
            if (p->y > high[1]) high[1] = p->y;
            if (p->z > high[2]) high[2] = p->z;
        }
    }
    const nmo_vector_t center = {(float)(sum[0] / count), (float)(sum[1] / count), (float)(sum[2] / count)};
    double squared = 0.0;
    for (uint32_t v = 0; v < count; v++) {
        const nmo_vector_t *p = &copy->vertices[v].position;
        double x = (double)p->x - center.x, y = (double)p->y - center.y;
        double z = (double)p->z - center.z;
        squared = fmax(squared, x * x + y * y + z * z);
    }
    eng_mesh_set_bounds(engine, copy->mesh, center, (float)sqrt(squared),
                        (nmo_vector_t){low[0], low[1], low[2]},
                        (nmo_vector_t){high[0], high[1], high[2]});
    copy->version = eng_mesh_next_version(engine);
}

float *eng_mesh_uvs(nmo_engine_t *engine, eng_mesh_handle_t *copy, int32_t channel, size_t *stride,
                    int32_t *count)
{
    const nmo_mesh_state_t *state = eng_mesh_state(engine, copy->mesh);
    *count = state != NULL ? (int32_t)state->vertex_count : 0;
    *stride = sizeof(nmo_vertex_t);
    const nmo_engine_channel_t *own =
        channel >= 0 && (size_t)channel < copy->channels.count ? &NMO_ARRAY_DATA(nmo_engine_channel_t, &copy->channels)[channel] : NULL;
    if ((channel != -1 && own == NULL) || *count == 0) {
        return NULL;
    }
    if (own != NULL && own->uvs != NULL) {
        *stride = 2u * sizeof(float);
        return eng_mesh_channel_uvs_mut(engine, copy, channel);
    }
    return &copy->vertices[0].uv.x; /* the mesh's, which a channel without its own shares */
}

/*
 * A mesh's faces and material groups as blocks change them: the world's groups (an array of
 * references, so the world's own) and its faces, made writable
 */
typedef struct eng_mesh_groups {
    nmo_mesh_state_t *state;
    nmo_arena_t *arena;
    nmo_face_t *faces; /* NULL for no faces */
    int32_t face_count;
    nmo_object_id_t mesh;
} eng_mesh_groups_t;

static bool eng_mesh_groups(nmo_engine_t *engine, nmo_object_id_t mesh, eng_mesh_groups_t *out)
{
    nmo_face_t *faces = eng_mesh_faces_mut(engine, mesh);
    nmo_arena_t *arena = NULL;
    nmo_mesh_state_t *state = eng_mesh_state_mut(engine, mesh, &arena);
    if (state == NULL || (state->face_count > 0 && state->faces != NULL && faces == NULL)) {
        return false;
    }
    *out = (eng_mesh_groups_t){state, arena, faces, faces != NULL ? (int32_t)state->face_count : 0, mesh};
    return true;
}

/* CKMesh::GetMaterialGroupIndex: the first group of `material`, made when `create`; -1 for none */
static int32_t eng_mesh_group_of(nmo_engine_t *engine, eng_mesh_groups_t *groups, nmo_object_id_t material,
                                 bool create)
{
    nmo_mesh_state_t *state = groups->state;
    for (uint32_t g = 0; g < state->material_group_count; g++) {
        if (nmo_world_ref(engine->world, groups->mesh, &state->material_groups[g].material) == material) {
            return (int32_t)g;
        }
    }
    if (!create || state->material_group_count >= INT32_MAX) {
        return -1;
    }
    size_t count = state->material_group_count;
    nmo_material_group_t *grown = nmo_arena_alloc(groups->arena, (count + 1u) * sizeof(*grown),
                                                  _Alignof(nmo_material_group_t));
    if (grown == NULL) {
        return -1;
    }
    if (count > 0) memcpy(grown, state->material_groups, count * sizeof(*grown));
    grown[count] = (nmo_material_group_t){0};
    nmo_ref_t ref = nmo_ref_from_id(0);
    grown[count].material = material != 0 && nmo_world_ref_to(engine->world, groups->mesh, material, &ref)
        ? ref : nmo_ref_from_id(0);
    state->material_groups = grown;
    state->material_group_count = (uint32_t)count + 1u;
    state->has_material_groups = 1;
    return (int32_t)count;
}

/* A new version for the mesh, so the frame redraws it */
static void eng_mesh_groups_changed(nmo_engine_t *engine, const eng_mesh_groups_t *groups)
{
    eng_mesh_handle_t *copy = eng_mesh_handle(engine, groups->mesh);
    if (copy != NULL) {
        copy->version = eng_mesh_next_version(engine);
    }
}

bool eng_mesh_apply_material(nmo_engine_t *engine, nmo_object_id_t mesh, nmo_object_id_t material)
{
    eng_mesh_groups_t groups;
    if (!eng_mesh_groups(engine, mesh, &groups)) {
        return false;
    }
    int32_t group = eng_mesh_group_of(engine, &groups, material, true);
    for (int32_t f = 0; group >= 0 && f < groups.face_count; f++) {
        groups.faces[f].material_group_idx = (uint32_t)group;
    }
    eng_mesh_groups_changed(engine, &groups);
    return true;
}

bool eng_mesh_set_face_material(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t face,
                                nmo_object_id_t material)
{
    eng_mesh_groups_t groups;
    if (!eng_mesh_groups(engine, mesh, &groups) || face < 0 || face >= groups.face_count) {
        return false;
    }
    int32_t group = eng_mesh_group_of(engine, &groups, material, true);
    if (group >= 0) {
        groups.faces[face].material_group_idx = (uint32_t)group;
    }
    eng_mesh_groups_changed(engine, &groups);
    return true;
}

bool eng_mesh_replace_material(nmo_engine_t *engine, nmo_object_id_t mesh, nmo_object_id_t old_material,
                               nmo_object_id_t new_material)
{
    eng_mesh_groups_t groups;
    if (!eng_mesh_groups(engine, mesh, &groups)) {
        return false;
    }
    int32_t old_group = old_material != new_material ? eng_mesh_group_of(engine, &groups, old_material, false) : -1;
    nmo_mesh_state_t *state = groups.state;
    if (old_group == 0) {
        int32_t group = eng_mesh_group_of(engine, &groups, new_material, true);
        for (int32_t f = 0; group >= 0 && f < groups.face_count; f++) {
            if (groups.faces[f].material_group_idx == 0) {
                groups.faces[f].material_group_idx = (uint32_t)group;
            }
        }
    } else if (old_group > 0 && new_material != 0) {
        nmo_ref_t ref = nmo_ref_from_id(0);
        state->material_groups[old_group].material =
            nmo_world_ref_to(engine->world, mesh, new_material, &ref) ? ref : nmo_ref_from_id(0);
    } else if (old_group > 0) {
        for (int32_t f = 0; f < groups.face_count; f++) {
            uint32_t *index = &groups.faces[f].material_group_idx;
            if (*index == (uint32_t)old_group) {
                *index = 0;
            } else if (*index > (uint32_t)old_group) {
                (*index)--;
            }
        }
        memmove(&state->material_groups[old_group], &state->material_groups[old_group + 1],
                (state->material_group_count - (uint32_t)old_group - 1u) * sizeof(*state->material_groups));
        state->material_group_count--;
    }
    if (old_group >= 0) {
        eng_mesh_groups_changed(engine, &groups);
    }
    return true;
}

bool eng_mesh_set_lit_mode(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t mode)
{
    eng_mesh_handle_t *copy = eng_mesh_handle(engine, mesh);
    if (copy == NULL || !eng_mesh_set_flags(engine, mesh, mode == 0 ? VXMESH_PRELITMODE : 0u,
                                            mode == 0 ? 0u : VXMESH_PRELITMODE)) {
        return false;
    }
    copy->version = eng_mesh_next_version(engine);
    return true;
}

/* CKMesh::IsTransparent: forced, or a material group's material blends */
bool eng_mesh_transparent(nmo_engine_t *engine, nmo_object_id_t mesh,
                          const nmo_mesh_state_t *state)
{
    if (state->flags & VXMESH_FORCETRANSPARENCY) {
        return true;
    }
    int32_t count = (int32_t)state->material_group_count;
    for (int32_t g = 0; g < count; g++) {
        const nmo_material_state_t *material = eng_material(engine, nmo_engine_mesh_material(engine, mesh, g));
        if (material != NULL && material->alpha_blend) {
            return true;
        }
    }
    return false;
}

/* CKMesh::GetBaryCenter and GetRadius, in the mesh's space; false for no mesh */
nmo_object_id_t eng_create_mesh(nmo_engine_t *engine, const char *name, int32_t vertex_count,
                                int32_t face_count, nmo_mesh_state_t **out_state)
{
    nmo_object_id_t id = vertex_count >= 0 && face_count >= 0 ? eng_create_object(engine, NMO_CID_MESH, name) : 0;
    nmo_arena_t *arena = id != 0 ? nmo_world_arena(engine->world, id) : NULL;
    nmo_mesh_state_t *state = arena != NULL ? nmo_world_get_mut(engine->world, id, NMO_CID_MESH) : NULL;
    if (state == NULL) {
        return 0;
    }
    size_t vertices = (size_t)(vertex_count > 0 ? vertex_count : 1);
    size_t faces = (size_t)(face_count > 0 ? face_count : 1);
    state->vertices = (nmo_vertex_t *)nmo_arena_alloc(arena, vertices * sizeof(nmo_vertex_t), _Alignof(nmo_vertex_t));
    state->vertex_colors = (uint32_t *)nmo_arena_alloc(arena, vertices * sizeof(uint32_t), _Alignof(uint32_t));
    state->vertex_specular = (uint32_t *)nmo_arena_alloc(arena, vertices * sizeof(uint32_t), _Alignof(uint32_t));
    state->faces = (nmo_face_t *)nmo_arena_alloc(arena, faces * sizeof(nmo_face_t), _Alignof(nmo_face_t));
    state->face_vertex_indices =
        (uint16_t *)nmo_arena_alloc(arena, faces * 3u * sizeof(uint16_t), _Alignof(uint16_t));
    if (state->vertices == NULL || state->vertex_colors == NULL || state->vertex_specular == NULL ||
        state->faces == NULL || state->face_vertex_indices == NULL) {
        return 0;
    }
    memset(state->vertices, 0, vertices * sizeof(nmo_vertex_t));
    for (size_t v = 0; v < vertices; v++) {
        state->vertex_colors[v] = 0xFFFFFFFFu;
    }
    memset(state->vertex_specular, 0, vertices * sizeof(uint32_t));
    memset(state->faces, 0, faces * sizeof(nmo_face_t));
    memset(state->face_vertex_indices, 0, faces * 3u * sizeof(uint16_t));
    state->vertex_count = (uint32_t)vertex_count;
    state->face_count = (uint32_t)face_count;
    *out_state = state;
    return id;
}

int32_t eng_entity_mesh_count(nmo_engine_t *engine, nmo_object_id_t entity)
{
    const nmo_3dentity_state_t *state = nmo_world_get(engine->world, entity, NMO_CID_3DENTITY);
    return state != NULL ? (int32_t)state->mesh_count : 0;
}

nmo_object_id_t eng_entity_mesh_at(nmo_engine_t *engine, nmo_object_id_t entity, int32_t index)
{
    const nmo_3dentity_state_t *state = nmo_world_get(engine->world, entity, NMO_CID_3DENTITY);
    return state != NULL && index >= 0 && (uint32_t)index < state->mesh_count
               ? nmo_world_ref(engine->world, entity, &state->mesh_ids[index]) : 0;
}

bool eng_entity_add_mesh(nmo_engine_t *engine, nmo_object_id_t entity, nmo_object_id_t mesh)
{
    nmo_arena_t *arena = nmo_world_arena(engine->world, entity);
    nmo_3dentity_state_t *state = arena != NULL ? eng_world_layer_mut(engine->world, entity, NMO_CID_3DENTITY) : NULL;
    nmo_ref_t ref;
    if (state == NULL || mesh == 0 || !nmo_world_ref_to(engine->world, entity, mesh, &ref)) {
        return false;
    }
    for (uint32_t i = 0; i < state->mesh_count; i++) {
        if (nmo_world_ref(engine->world, entity, &state->mesh_ids[i]) == mesh) {
            return true;
        }
    }
    nmo_ref_t *ids = (nmo_ref_t *)nmo_arena_alloc(arena, (state->mesh_count + 1u) * sizeof(nmo_ref_t),
                                                  _Alignof(nmo_ref_t));
    if (ids == NULL) {
        return false;
    }
    if (state->mesh_count > 0) {
        memcpy(ids, state->mesh_ids, state->mesh_count * sizeof(nmo_ref_t));
    }
    ids[state->mesh_count] = ref;
    state->mesh_ids = ids;
    state->mesh_count++;
    return true;
}

bool eng_entity_remove_mesh(nmo_engine_t *engine, nmo_object_id_t entity, nmo_object_id_t mesh)
{
    nmo_3dentity_state_t *state = eng_world_layer_mut(engine->world, entity, NMO_CID_3DENTITY);
    for (uint32_t i = 0; state != NULL && mesh != 0 && i < state->mesh_count; i++) {
        if (nmo_world_ref(engine->world, entity, &state->mesh_ids[i]) != mesh) {
            continue;
        }
        memmove(&state->mesh_ids[i], &state->mesh_ids[i + 1], (state->mesh_count - i - 1u) * sizeof(nmo_ref_t));
        state->mesh_count--;
        if (nmo_world_ref(engine->world, entity, &state->current_mesh) == mesh) {
            eng_entity_set_current_mesh(engine, entity, state->mesh_count > 0
                                                            ? nmo_world_ref(engine->world, entity, &state->mesh_ids[0]) : 0);
        }
        return true;
    }
    return false;
}

void eng_mesh_set_sphere(nmo_engine_t *engine, nmo_object_id_t mesh, nmo_vector_t center, float radius)
{
    nmo_mesh_state_t *state = eng_mesh_state_mut(engine, mesh, NULL);
    if (state != NULL) {
        state->bary_center = center;
        state->radius = radius;
    }
}

void eng_mesh_set_bounds(nmo_engine_t *engine, nmo_object_id_t mesh, nmo_vector_t center, float radius,
                         nmo_vector_t box_min, nmo_vector_t box_max)
{
    nmo_mesh_state_t *state = eng_mesh_state_mut(engine, mesh, NULL);
    if (state != NULL) {
        state->bary_center = center;
        state->radius = radius;
        state->local_box_min = box_min;
        state->local_box_max = box_max;
    }
    if (engine != NULL && engine->mesh_box_dirty.count != 0u) {
        eng_map_remove(&engine->mesh_box_dirty, mesh);
    }
}

void eng_mesh_mark_box_dirty(nmo_engine_t *engine, nmo_object_id_t mesh)
{
    if (engine != NULL && mesh != 0u) {
        (void)eng_map_put(&engine->mesh_box_dirty, mesh, 1);
    }
}

bool eng_mesh_sphere(nmo_engine_t *engine, nmo_object_id_t mesh_id, eng_vector_t *center, float *radius)
{
    const nmo_mesh_state_t *mesh = mesh_id != 0 ? eng_mesh_state(engine, mesh_id) : NULL;
    if (mesh == NULL) {
        return false;
    }
    nmo_vector_t c = mesh->bary_center;
    *radius = mesh->radius;
    *center = (eng_vector_t){c.x, c.y, c.z};
    return true;
}

/* ============================================================================
 * Meshes, for a host (a physics provider's shapes)
 * ============================================================================ */

static const nmo_mesh_state_t *public_mesh(const nmo_engine_t *engine, nmo_object_id_t id)
{
    return engine != NULL && id != 0 ? nmo_world_get(engine->world, id, NMO_CID_MESH) : NULL;
}

int32_t nmo_engine_mesh_vertex_count(const nmo_engine_t *engine, nmo_object_id_t mesh)
{
    const nmo_mesh_state_t *state = public_mesh(engine, mesh);
    return state != NULL ? (int32_t)state->vertex_count : -1;
}

bool nmo_engine_mesh_vertex(const nmo_engine_t *engine, nmo_object_id_t mesh, int32_t index,
                            float out_position[3])
{
    const nmo_mesh_state_t *state = public_mesh(engine, mesh);
    if (state == NULL || index < 0 || (uint32_t)index >= state->vertex_count) {
        return false;
    }
    const nmo_vertex_t *vertices = state->vertices;
    out_position[0] = vertices[index].position.x;
    out_position[1] = vertices[index].position.y;
    out_position[2] = vertices[index].position.z;
    return true;
}

int32_t nmo_engine_mesh_face_count(const nmo_engine_t *engine, nmo_object_id_t mesh)
{
    const nmo_mesh_state_t *state = public_mesh(engine, mesh);
    return state != NULL ? (int32_t)state->face_count : -1;
}

bool nmo_engine_mesh_face(const nmo_engine_t *engine, nmo_object_id_t mesh, int32_t index,
                          int32_t out_vertices[3])
{
    const nmo_mesh_state_t *state = public_mesh(engine, mesh);
    if (state == NULL || index < 0 || (uint32_t)index >= state->face_count) {
        return false;
    }
    for (int k = 0; k < 3; k++) {
        out_vertices[k] = state->face_vertex_indices[3u * (uint32_t)index + (uint32_t)k];
    }
    return true;
}

/* The copy values of a mesh (its kind's copy) */
static nmo_status_t meshes_copy_values(nmo_engine_t *engine, nmo_object_id_t original, nmo_object_id_t copy,
                                      const eng_copy_t *set)
{
    (void)set;
    return (nmo_world_class(engine->world, original) != NMO_CID_MESH || eng_copy_mesh_values(engine, original, copy)) ? NMO_OK : NMO_ERR_NOMEM;
}

static void meshes_init(nmo_engine_t *engine, void *manager_state)
{
    eng_meshes_t *meshes = (eng_meshes_t *)manager_state;
    const nmo_component_desc_t desc = {
        .kind = NMO_COMPONENT_SPARSE,
        .size = sizeof(eng_mesh_handle_t),
        .align = _Alignof(eng_mesh_handle_t),
        .hooks = {.remove = mesh_handle_remove},
    };
    (void)nmo_world_register_component(engine->world, &desc, &meshes->handle_cid);
    meshes->views = (eng_mesh_view_cache_t *)eng_storage_calloc(engine->host_allocator, 1,
                                                                 sizeof(eng_mesh_view_cache_t));
}

static void free_meshes(nmo_engine_t *engine, void *manager_state)
{
    eng_meshes_t *meshes = (eng_meshes_t *)manager_state;
    if (meshes == NULL) return;
    if (meshes->views != NULL) {
        for (size_t i = 0; i < meshes->views->count; i++) {
            eng_storage_free(engine->host_allocator, meshes->views->entries[i].vertices);
            eng_storage_free(engine->host_allocator, meshes->views->entries[i].normals);
            eng_storage_free(engine->host_allocator, meshes->views->entries[i].channels);
        }
        eng_storage_free(engine->host_allocator, meshes->views->entries);
        eng_storage_free(engine->host_allocator, meshes->views);
        meshes->views = NULL;
    }
}

uint32_t eng_mesh_next_version(nmo_engine_t *engine)
{
    eng_meshes_t *meshes = meshes_state(engine);
    return meshes != NULL ? ++meshes->version : 0u;
}

static void assign_material(nmo_engine_t *engine, nmo_object_id_t mesh, nmo_material_group_t *group,
                            nmo_object_id_t material)
{
    nmo_ref_t ref = nmo_ref_from_id(0);
    group->material = material != 0 && nmo_world_ref_to(engine->world, mesh, material, &ref)
        ? ref : nmo_ref_from_id(0);
}

bool eng_mesh_set_group_material(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t group,
                                 nmo_object_id_t material)
{
    nmo_mesh_state_t *state = eng_mesh_state(engine, mesh) != NULL
        ? nmo_world_get_mut(engine->world, mesh, NMO_CID_MESH) : NULL;
    if (state == NULL || group < 0 || (uint32_t)group >= state->material_group_count) return false;
    assign_material(engine, mesh, &state->material_groups[group], material);
    return true;
}

bool eng_mesh_set_group_materials(nmo_engine_t *engine, nmo_object_id_t mesh,
                                  const nmo_object_id_t *materials, int32_t count)
{
    const nmo_mesh_state_t *current = eng_mesh_state(engine, mesh);
    if (!current) return false;
    if (count <= 0 || !current->material_group_count) return true;
    if (!materials) return false;
    uint32_t limit = current->material_group_count;
    if ((uint32_t)count < limit) limit = (uint32_t)count;
    nmo_mesh_state_t *state = nmo_world_get_mut(engine->world, mesh, NMO_CID_MESH);
    if (!state) return false;
    for (uint32_t i = 0; i < limit; ++i)
        assign_material(engine, mesh, &state->material_groups[i], materials[i]);
    return true;
}

bool eng_mesh_fill_colors(nmo_engine_t *engine, nmo_object_id_t mesh, uint32_t argb, const uint32_t *specular)
{
    const nmo_mesh_state_t *state = eng_mesh_state(engine, mesh);
    eng_mesh_handle_t *copy = state && state->vertex_count ? mesh_handle_for_state(engine, mesh, state) : NULL;
    if (copy) state = eng_mesh_state(engine, mesh);
    /* Revalidate the live destination as well as the color input. A
       different modifier (or a restored checkpoint) can change one vertex
       even if the block's input is unchanged. Preserve the initial detach
       for borrowed buffers and the ordinary two-channel write order. */
    if (copy && !specular && state->vertex_colors) {
        uint32_t changed_bits = 0;
        for (uint32_t v = 0; v < state->vertex_count; ++v)
            changed_bits |= state->vertex_colors[v] ^ argb;
        if (!changed_bits && nmo_arena_owns(nmo_world_arena(engine->world, mesh), state->vertex_colors))
            return true;
    }
    uint32_t *colors = copy != NULL ? eng_mesh_colors_mut(engine, copy) : NULL;
    uint32_t *speculars = colors != NULL && specular != NULL ? eng_mesh_speculars_mut(engine, copy) : NULL;
    if (colors == NULL || (specular != NULL && speculars == NULL)) return state != NULL && state->vertex_count == 0;
    bool changed = false;
    for (uint32_t v = 0; v < state->vertex_count; v++) {
        changed = changed || colors[v] != argb || (speculars != NULL && speculars[v] != *specular);
        colors[v] = argb;
        if (speculars != NULL) speculars[v] = *specular;
    }
    if (changed) copy->version = eng_mesh_next_version(engine);
    return true;
}

#ifdef NMO_COW_ENABLED
static void visit_mesh_values(const nmo_engine_t *engine, const void *state, eng_transfer_visitor_t *v)
{
    const eng_meshes_t *meshes = state;
    ENG_TRANSFER(v, meshes->version);
    nmo_world_iter_t it;
    nmo_world_query_begin(engine->world,
                          &(nmo_world_query_desc_t){.class_id = NMO_CID_MESH, .derived = true}, &it);
    while (nmo_world_query_next(&it)) {
        for (uint32_t i = 0; i < it.count; ++i) {
            const eng_mesh_handle_t *mesh = nmo_world_get(engine->world, it.ids[i], meshes->handle_cid);
            if (!mesh) continue;
            ENG_TRANSFER(v, mesh->mesh);
            ENG_TRANSFER(v, mesh->version);
            const nmo_mesh_state_t *data = nmo_world_get(engine->world, it.ids[i], NMO_CID_MESH);
            if (data && mesh->vertices && mesh->vertices == data->vertices)
                v->visit(v, mesh->vertices, data->vertex_count * sizeof(nmo_vertex_t));
        }
    }
}
#endif

const eng_manager_desc_t eng_meshes_desc = {
#ifdef NMO_COW_ENABLED
    .visit_transfer = visit_mesh_values,
#endif
    .name = "meshes",
    .state_size = sizeof(eng_meshes_t),
    .slot = ENG_MANAGER_SLOT_MESHES,
    .init = meshes_init,
    .destroy = free_meshes,
};

/* RCKMesh::PrepareDependencies: its materials */
static void mesh_prepare_dependencies(nmo_engine_t *engine, eng_copy_prepare_t *prepare,
                                      nmo_object_id_t id, nmo_class_id_t class_id)
{
    (void)class_id;
    const nmo_mesh_state_t *state = nmo_world_get(engine->world, id, NMO_CID_MESH);
    if (state == NULL || (eng_copy_prepare_dependencies(prepare, NMO_CID_MESH) & 1u) == 0) return;
    for (uint32_t i = 0; i < state->material_group_count; i++) {
        eng_copy_prepare_ref(prepare, &state->material_groups[i].material);
    }
    for (uint32_t i = 0; i < state->material_channel_count; i++) {
        eng_copy_prepare_ref(prepare, &state->material_channels[i].material);
    }
}

static void mesh_export_dependencies(
    const nmo_engine_t *engine,
    nmo_object_id_t id,
    nmo_class_id_t class_id,
    const eng_export_dep_collector_t *deps)
{
    (void)class_id;
    if ((deps->class_mask(deps->user, NMO_CID_MESH) & 1u) == 0u) {
        return;
    }
    const nmo_mesh_state_t *state =
        (const nmo_mesh_state_t *)nmo_world_get(engine->world, id, NMO_CID_MESH);
    if (state == NULL) {
        return;
    }
    for (uint32_t i = 0u; i < state->material_group_count; ++i) {
        deps->add_ref(deps->user, &state->material_groups[i].material);
    }
    for (uint32_t i = 0u; i < state->material_channel_count; ++i) {
        deps->add_ref(deps->user, &state->material_channels[i].material);
    }
}

const eng_object_kind_t eng_mesh_kind = {
    .name = "mesh",
    .class_id = NMO_CID_MESH,
    .prepare_dependencies = mesh_prepare_dependencies,
    .copy = meshes_copy_values,
    .export_dependencies = mesh_export_dependencies,
};
