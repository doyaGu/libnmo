/**
 * @file meshes.c
 * @brief The meshes a frame draws: the copies blocks edit, their channels,
 *        normals and material groups, the meshes of an entity, and the mesh
 *        views a host reads (a physics provider's shapes).
 */

#include "../../engine_internal.h"
#include "../../kernel/graph/block_util.h"
#include "object/builtin/nmo_mesh_schemas.h"

#include "core/nmo_arena.h"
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

void eng_release_mesh_copy(eng_mesh_copy_t *copy)
{
    eng_storage_free(copy->storage, copy->vertices);
    eng_storage_free(copy->storage, copy->colors);
    eng_storage_free(copy->storage, copy->speculars);
    for (size_t c = 0; c < copy->channels.count; c++) eng_storage_free(copy->storage, (void *)copy->channels.data[c].uvs);
    eng_storage_free(copy->storage, copy->channels.data);
    eng_storage_free(copy->storage, copy->faces);
    eng_storage_free(copy->storage, copy->groups);
}

nmo_object_id_t nmo_engine_entity_mesh_id(const nmo_engine_t *engine, nmo_object_id_t entity)
{
    const nmo_3dentity_state_t *state =
        engine != NULL ? eng_object_typed_state(engine, entity, CKPGUID_3DENTITY) : NULL;
    return state != NULL ? eng_object_ref(engine, entity, &state->current_mesh) : 0;
}

/* ============================================================================
 * Meshes
 * ============================================================================ */

const nmo_mesh_state_t *eng_mesh_state(const nmo_engine_t *engine, nmo_object_id_t mesh)
{
    return (const nmo_mesh_state_t *)eng_object_typed_state(engine, mesh, CKPGUID_MESH);
}

eng_mesh_copy_t *eng_mesh_copy_find(const nmo_engine_t *engine, nmo_object_id_t mesh)
{
    for (size_t i = 0; i < engine->meshes.mesh_copies.count; i++) {
        if (engine->meshes.mesh_copies.data[i].mesh == mesh) {
            return &engine->meshes.mesh_copies.data[i];
        }
    }
    return NULL;
}

/* The copy of the mesh's vertices: with the normals CK builds from the faces when the file saved none */
static eng_mesh_copy_t *eng_make_mesh_copy(nmo_engine_t *engine, nmo_object_id_t mesh,
                                           const nmo_mesh_state_t *state)
{
    size_t count = state->vertex_count;
    nmo_vertex_t *vertices = eng_storage_calloc(engine->region_storage, count > 0 ? count : 1, sizeof(nmo_vertex_t));
    eng_mesh_copy_t *copy = NULL;
    if (vertices == NULL || !ENG_RUNTIME_PUSH(engine, engine->meshes.mesh_copies, copy)) {
        eng_storage_free(engine->region_storage, vertices);
        return NULL;
    }
    if (count > 0) {
        memcpy(vertices, state->vertices, count * sizeof(nmo_vertex_t));
    }
    nmo_vector_t *normals = nmo_mesh_normals_are_derived(state)
                                ? (nmo_vector_t *)malloc(count * sizeof(nmo_vector_t))
                                : NULL;
    if (normals != NULL && nmo_mesh_build_vertex_normals(state, normals) == NMO_OK) {
        for (size_t v = 0; v < count; v++) {
            vertices[v].normal = normals[v];
        }
    }
    free(normals);
    copy->storage = engine->region_storage;
    copy->mesh = mesh;
    copy->vertices = vertices;
    copy->prelit = (state->flags & VXMESH_PRELITMODE) != 0;
    copy->flags = state->flags;
    copy->version = eng_mesh_next_version(engine);
    /* The file's channels: a channel without UVs of its own uses the mesh's (VXCHANNEL_SAMEUV) */
    for (uint32_t c = 0; c < state->material_channel_count; c++) {
        const nmo_material_channel_t *file = &state->material_channels[c];
        nmo_engine_channel_t *channel = NULL;
        if (!ENG_STORAGE_PUSH(copy->storage, copy->channels, channel)) {
            break;
        }
        channel->material = eng_object_ref(engine, mesh, &file->material);
        channel->source_blend = (int32_t)file->source_blend;
        channel->dest_blend = (int32_t)file->dest_blend;
        channel->active = (file->flags & VXCHANNEL_ACTIVE) != 0;
        channel->lit = (file->flags & VXCHANNEL_NOTLIT) == 0;
        channel->mask = c < 16 ? (uint16_t)(1u << c) : 0;
        if (!(file->flags & VXCHANNEL_SAMEUV) && file->uv_coords != NULL && file->uv_count >= count) {
            float *uvs = eng_mesh_alloc_uvs(copy, count);
            for (size_t v = 0; uvs != NULL && v < count; v++) {
                uvs[v * 2] = file->uv_coords[v].x;
                uvs[v * 2 + 1] = file->uv_coords[v].y;
            }
            channel->uvs = uvs;
        }
    }
    return copy;
}

int32_t eng_mesh_channel(const eng_mesh_copy_t *copy, nmo_object_id_t material)
{
    for (size_t c = 0; copy != NULL && c < copy->channels.count; c++) {
        if (copy->channels.data[c].material == material) {
            return (int32_t)c;
        }
    }
    return -1;
}

int32_t eng_mesh_add_channel(eng_mesh_copy_t *copy, nmo_object_id_t material)
{
    nmo_engine_channel_t *channel = NULL;
    if (!ENG_STORAGE_PUSH(copy->storage, copy->channels, channel)) {
        return -1;
    }
    channel->material = material;
    channel->source_blend = VXBLEND_DESTCOLOR;
    channel->dest_blend = VXBLEND_ZERO;
    channel->active = true;
    channel->lit = true;
    return (int32_t)copy->channels.count - 1;
}

float *eng_mesh_alloc_uvs(const eng_mesh_copy_t *copy, size_t vertices)
{
    return eng_storage_calloc(copy->storage, vertices, 2u * sizeof(float));
}

void eng_mesh_remove_channel(eng_mesh_copy_t *copy, int32_t channel)
{
    if (channel < 0 || (size_t)channel >= copy->channels.count) {
        return;
    }
    eng_storage_free(copy->storage, (void *)copy->channels.data[channel].uvs);
    memmove(&copy->channels.data[channel], &copy->channels.data[channel + 1],
            (copy->channels.count - (size_t)channel - 1) * sizeof(nmo_engine_channel_t));
    copy->channels.count--;
}

eng_mesh_copy_t *eng_mesh_copy(nmo_engine_t *engine, nmo_object_id_t mesh)
{
    eng_mesh_copy_t *copy = eng_mesh_copy_find(engine, mesh);
    const nmo_mesh_state_t *state = copy == NULL ? eng_mesh_state(engine, mesh) : NULL;
    return copy != NULL ? copy : state != NULL ? eng_make_mesh_copy(engine, mesh, state) : NULL;
}

static void *copy_mesh_buffer(nmo_allocator_t *storage, const void *source, size_t count, size_t stride)
{
    if (source == NULL || count == 0 || count > SIZE_MAX / stride) return NULL;
    void *data = eng_storage_calloc(storage, count, stride);
    if (data != NULL) memcpy(data, source, count * stride);
    return data;
}

bool eng_copy_mesh_values(nmo_engine_t *engine, nmo_object_id_t original, nmo_object_id_t copy)
{
    const eng_mesh_copy_t *source = eng_mesh_copy_find(engine, original);
    if (source == NULL) return true;
    const nmo_mesh_state_t *state = eng_mesh_state(engine, original);
    if (state == NULL) return false;
    size_t vertices = state->vertex_count, faces = state->face_count;
    eng_mesh_copy_t staged = {
        .storage = engine->region_storage, .mesh = copy, .prelit = source->prelit, .geometry_changed = source->geometry_changed,
        .bary_center = source->bary_center, .radius = source->radius, .flags = source->flags,
        .group_count = source->group_count,
    };
    staged.vertices = copy_mesh_buffer(engine->region_storage, source->vertices, vertices, sizeof(*staged.vertices));
    staged.colors = copy_mesh_buffer(engine->region_storage, source->colors, vertices, sizeof(*staged.colors));
    staged.speculars = copy_mesh_buffer(engine->region_storage, source->speculars, vertices, sizeof(*staged.speculars));
    staged.faces = copy_mesh_buffer(engine->region_storage, source->faces, faces, sizeof(*staged.faces));
    if (source->group_count > 0) {
        staged.groups = copy_mesh_buffer(engine->region_storage, source->groups, (size_t)source->group_count, sizeof(*staged.groups));
    }
    if ((vertices > 0 && (staged.vertices == NULL || (source->colors != NULL && staged.colors == NULL) ||
                          (source->speculars != NULL && staged.speculars == NULL))) ||
        (faces > 0 && source->faces != NULL && staged.faces == NULL) ||
        (source->group_count > 0 && source->groups != NULL && staged.groups == NULL)) goto fail;
    for (size_t c = 0; c < source->channels.count; c++) {
        nmo_engine_channel_t *slot = NULL;
        if (!ENG_RUNTIME_PUSH(engine, staged.channels, slot)) goto fail;
        *slot = source->channels.data[c];
        const float *uvs = slot->uvs;
        slot->uvs = copy_mesh_buffer(engine->region_storage, uvs, vertices, 2u * sizeof(float));
        if (uvs != NULL && vertices != 0 && slot->uvs == NULL) goto fail;
    }
    eng_mesh_copy_t *dest = eng_mesh_copy_find(engine, copy);
    if (dest == NULL) {
        if (!ENG_RUNTIME_PUSH(engine, engine->meshes.mesh_copies, dest)) goto fail;
    } else {
        eng_release_mesh_copy(dest);
    }
    staged.version = eng_mesh_next_version(engine);
    *dest = staged;
    return true;
fail:
    eng_release_mesh_copy(&staged);
    return false;
}

bool nmo_engine_mesh(const nmo_engine_t *engine, nmo_object_id_t mesh, nmo_engine_mesh_t *out)
{
    const eng_mesh_t *made = engine != NULL ? eng_render_mesh((nmo_engine_t *)engine, mesh) : NULL;
    if (made != NULL && out != NULL) {
        memset(out, 0, sizeof(*out));
        out->vertex_count = made->vertex_count;
        out->vertices = made->vertices;
        out->colors = made->colors;
        out->speculars = made->speculars;
        out->version = made->version;
        out->face_count = made->face_count;
        out->indices = made->indices;
        out->faces = made->faces;
        out->material_count = made->material_count;
        out->prelit = made->prelit;
        return true;
    }
    const nmo_mesh_state_t *state = engine != NULL ? eng_mesh_state(engine, mesh) : NULL;
    if (state == NULL || out == NULL) {
        return false;
    }
    eng_mesh_copy_t *copy = eng_mesh_copy_find(engine, mesh);
    if (copy == NULL && (nmo_mesh_normals_are_derived(state) || state->material_channel_count > 0)) {
        copy = eng_make_mesh_copy((nmo_engine_t *)engine, mesh, state);
    }
    memset(out, 0, sizeof(*out));
    out->vertex_count = (int32_t)state->vertex_count;
    out->vertices = copy != NULL ? copy->vertices : state->vertices;
    out->colors = copy != NULL && copy->colors != NULL ? copy->colors : state->vertex_colors;
    out->speculars = copy != NULL && copy->speculars != NULL ? copy->speculars : state->vertex_specular;
    out->version = copy != NULL ? copy->version : 0;
    out->channel_count = copy != NULL ? (int32_t)copy->channels.count : 0;
    out->channels = copy != NULL ? copy->channels.data : NULL;
    out->face_count = (int32_t)state->face_count;
    out->indices = state->face_vertex_indices;
    out->faces = copy != NULL && copy->faces != NULL ? copy->faces : state->faces;
    out->material_count =
        copy != NULL && copy->groups != NULL ? copy->group_count : (int32_t)state->material_group_count;
    out->prelit = copy != NULL ? copy->prelit : (state->flags & VXMESH_PRELITMODE) != 0;
    uint32_t flags = copy != NULL ? copy->flags : state->flags;
    out->wrap_u = (flags & VXMESH_WRAPU) != 0;
    out->wrap_v = (flags & VXMESH_WRAPV) != 0;
    return true;
}

nmo_object_id_t nmo_engine_mesh_material(const nmo_engine_t *engine, nmo_object_id_t mesh,
                                         int32_t group)
{
    const eng_mesh_t *made = engine != NULL ? eng_render_mesh((nmo_engine_t *)engine, mesh) : NULL;
    if (made != NULL) {
        return group >= 0 && group < made->material_count ? made->materials[group] : 0;
    }
    const eng_mesh_copy_t *copy = engine != NULL ? eng_mesh_copy_find(engine, mesh) : NULL;
    if (copy != NULL && copy->groups != NULL) {
        return group >= 0 && group < copy->group_count ? copy->groups[group] : 0;
    }
    const nmo_mesh_state_t *state = engine != NULL ? eng_mesh_state(engine, mesh) : NULL;
    if (state == NULL || group < 0 || (uint32_t)group >= state->material_group_count) {
        return 0;
    }
    return eng_object_ref(engine, mesh, &state->material_groups[group].material);
}

nmo_face_t *eng_mesh_copy_faces(nmo_engine_t *engine, eng_mesh_copy_t *copy)
{
    const nmo_mesh_state_t *state = eng_mesh_state(engine, copy->mesh);
    if (copy->faces == NULL && state != NULL && state->face_count > 0) {
        copy->faces = eng_storage_calloc(copy->storage, state->face_count, sizeof(nmo_face_t));
        if (copy->faces != NULL) {
            memcpy(copy->faces, state->faces, state->face_count * sizeof(nmo_face_t));
        }
    }
    return copy->faces;
}

/* The vertex normals from the faces (CKMesh::BuildNormals' vertex part) */
static void eng_mesh_build_vertex_normals(const nmo_mesh_state_t *state, eng_mesh_copy_t *copy)
{
    uint32_t count = state->vertex_count;
    nmo_mesh_state_t moved = *state;
    moved.vertices = copy->vertices;
    nmo_vector_t *normals = count > 0 ? (nmo_vector_t *)malloc(count * sizeof(nmo_vector_t)) : NULL;
    if (normals != NULL && nmo_mesh_build_vertex_normals(&moved, normals) == NMO_OK) {
        for (uint32_t v = 0; v < count; v++) {
            copy->vertices[v].normal = normals[v];
        }
    }
    free(normals);
}

void eng_mesh_build_face_normals(nmo_engine_t *engine, eng_mesh_copy_t *copy)
{
    const nmo_mesh_state_t *state = eng_mesh_state(engine, copy->mesh);
    uint32_t count = state != NULL ? state->vertex_count : 0;
    nmo_face_t *faces = count > 0 && state->face_vertex_indices != NULL ? eng_mesh_copy_faces(engine, copy) : NULL;
    for (uint32_t f = 0; faces != NULL && f < state->face_count; f++) {
        const uint16_t *k = &state->face_vertex_indices[3u * f];
        if (k[0] >= count || k[1] >= count || k[2] >= count) {
            continue;
        }
        const nmo_vector_t *p0 = &copy->vertices[k[0]].position, *p1 = &copy->vertices[k[1]].position;
        const nmo_vector_t *p2 = &copy->vertices[k[2]].position;
        double ax = (double)p1->x - p0->x, ay = (double)p1->y - p0->y, az = (double)p1->z - p0->z;
        double bx = (double)p2->x - p0->x, by = (double)p2->y - p0->y, bz = (double)p2->z - p0->z;
        double nx = ay * bz - az * by, ny = az * bx - ax * bz, nz = ax * by - ay * bx;
        double length = sqrt(nx * nx + ny * ny + nz * nz);
        if (length > 0.0) {
            faces[f].normal = (nmo_vector_t){(float)(nx / length), (float)(ny / length), (float)(nz / length)};
        }
    }
}

void eng_mesh_reset_vertices(nmo_engine_t *engine, eng_mesh_copy_t *copy)
{
    const nmo_mesh_state_t *state = eng_mesh_state(engine, copy->mesh);
    if (state == NULL || state->vertices == NULL || state->vertex_count == 0) {
        return;
    }
    memcpy(copy->vertices, state->vertices, state->vertex_count * sizeof(nmo_vertex_t));
    if (nmo_mesh_normals_are_derived(state)) {
        eng_mesh_build_vertex_normals(state, copy);
    }
    eng_storage_free(copy->storage, copy->colors);
    copy->colors = NULL;
    eng_storage_free(copy->storage, copy->speculars);
    copy->speculars = NULL;
}

uint32_t *eng_mesh_copy_speculars(nmo_engine_t *engine, eng_mesh_copy_t *copy)
{
    const nmo_mesh_state_t *state = eng_mesh_state(engine, copy->mesh);
    uint32_t count = state != NULL ? state->vertex_count : 0;
    if (copy->speculars == NULL && count > 0) {
        copy->speculars = eng_storage_calloc(copy->storage, count, sizeof(uint32_t));
        for (uint32_t v = 0; copy->speculars != NULL && v < count; v++) {
            copy->speculars[v] = state->vertex_specular != NULL ? state->vertex_specular[v] : 0u;
        }
    }
    return copy->speculars;
}

uint32_t *eng_mesh_copy_colors(nmo_engine_t *engine, eng_mesh_copy_t *copy)
{
    const nmo_mesh_state_t *state = eng_mesh_state(engine, copy->mesh);
    uint32_t count = state != NULL ? state->vertex_count : 0;
    if (copy->colors == NULL && count > 0) {
        copy->colors = eng_storage_calloc(copy->storage, count, sizeof(uint32_t));
        for (uint32_t v = 0; copy->colors != NULL && v < count; v++) {
            copy->colors[v] = state->vertex_colors != NULL ? state->vertex_colors[v] : 0xFFFFFFFFu;
        }
    }
    return copy->colors;
}

/* The arena of a module's own document (a range over an owned document borrows its owner's);
   the engine's own for a borrowed document */
static nmo_arena_t *eng_module_arena(nmo_engine_t *engine, const eng_module_t *module)
{
    int32_t owner = eng_module_owner_index(engine, module);
    nmo_document_live_t *live = engine->modules.data[owner].live;
    if (live != NULL) {
        return nmo_document_live_arena(live);
    }
    if (engine->arena == NULL) {
        engine->arena = nmo_arena_create(engine->region_storage, 64u * 1024u);
    }
    return engine->arena;
}

/* Mesh topology and entity mesh lists live in serialized object state. Obtain
 * the private document before resolving pointers into a checkpointable world. */
static bool prepare_mesh_edit(nmo_engine_t *engine, nmo_object_id_t id)
{
    const eng_module_t *module = eng_module_of(engine, id, NULL);
    return module && eng_own_module(engine, eng_module_owner_index(engine, module)) == NMO_OK;
}

/* A mesh's state to change, its run time copy and its session's arena; false for no mesh */
static bool eng_mesh_parts(nmo_engine_t *engine, nmo_object_id_t mesh, nmo_mesh_state_t **state,
                           eng_mesh_copy_t **copy, nmo_arena_t **arena)
{
    if (!prepare_mesh_edit(engine, mesh)) return false;
    const eng_module_t *module = mesh != 0 ? eng_module_of(engine, mesh, NULL) : NULL;
    *state = (nmo_mesh_state_t *)eng_mesh_state(engine, mesh);
    *copy = *state != NULL ? eng_mesh_copy(engine, mesh) : NULL;
    *arena = module != NULL ? eng_module_arena(engine, module) : NULL;
    return *state != NULL && *copy != NULL && *arena != NULL;
}

bool eng_mesh_remap_vertices(nmo_engine_t *engine, nmo_object_id_t mesh, const int32_t *sources, int32_t count)
{
    nmo_mesh_state_t *state = NULL;
    eng_mesh_copy_t *copy = NULL;
    nmo_arena_t *arena = NULL;
    if (count < 0 || !eng_mesh_parts(engine, mesh, &state, &copy, &arena)) {
        return false;
    }
    uint32_t old = state->vertex_count;
    size_t n = (size_t)count, room = n > 0 ? n : 1;
    nmo_vertex_t *file = (nmo_vertex_t *)nmo_arena_alloc(arena, room * sizeof(nmo_vertex_t), _Alignof(nmo_vertex_t));
    uint32_t *file_colors = (uint32_t *)nmo_arena_alloc(arena, room * sizeof(uint32_t), _Alignof(uint32_t));
    uint32_t *file_specular = (uint32_t *)nmo_arena_alloc(arena, room * sizeof(uint32_t), _Alignof(uint32_t));
    nmo_vertex_t *vertices = eng_storage_calloc(copy->storage, room, sizeof(nmo_vertex_t));
    uint32_t *colors = copy->colors != NULL ? eng_storage_calloc(copy->storage, room, sizeof(uint32_t)) : NULL;
    uint32_t *speculars = copy->speculars != NULL ? eng_storage_calloc(copy->storage, room, sizeof(uint32_t)) : NULL;
    bool weights = state->vertex_weights != NULL && state->vertex_weight_count == old;
    float *file_weights = weights ? (float *)nmo_arena_alloc(arena, room * sizeof(float), _Alignof(float)) : NULL;
    if (file == NULL || file_colors == NULL || file_specular == NULL || vertices == NULL ||
        (copy->colors != NULL && colors == NULL) || (copy->speculars != NULL && speculars == NULL) ||
        (weights && file_weights == NULL)) {
        eng_storage_free(copy->storage, vertices);
        eng_storage_free(copy->storage, colors);
        eng_storage_free(copy->storage, speculars);
        return false;
    }
    /* the channels' UVs: the file's and the copy's own, made first so nothing changes on failure */
    float **uvs = copy->channels.count > 0 ? (float **)calloc(copy->channels.count, sizeof(float *)) : NULL;
    bool ok = copy->channels.count == 0 || uvs != NULL;
    for (size_t c = 0; ok && c < copy->channels.count; c++) {
        if (copy->channels.data[c].uvs != NULL) {
            uvs[c] = eng_mesh_alloc_uvs(copy, room);
            ok = uvs[c] != NULL;
        }
    }
    nmo_vector2_t **file_uvs = state->material_channel_count > 0
        ? (nmo_vector2_t **)calloc(state->material_channel_count, sizeof(nmo_vector2_t *)) : NULL;
    ok = ok && (state->material_channel_count == 0 || file_uvs != NULL);
    for (uint32_t c = 0; ok && c < state->material_channel_count; c++) {
        if (state->material_channels[c].uv_coords != NULL) {
            file_uvs[c] = (nmo_vector2_t *)nmo_arena_alloc(arena, room * sizeof(nmo_vector2_t), _Alignof(nmo_vector2_t));
            ok = file_uvs[c] != NULL;
        }
    }
    if (!ok) {
        for (size_t c = 0; uvs != NULL && c < copy->channels.count; c++) {
            eng_storage_free(copy->storage, uvs[c]);
        }
        free(uvs);
        free(file_uvs);
        eng_storage_free(copy->storage, vertices);
        eng_storage_free(copy->storage, colors);
        eng_storage_free(copy->storage, speculars);
        return false;
    }
    for (size_t i = 0; i < n; i++) {
        int32_t from = sources != NULL ? sources[i] : (int32_t)i;
        bool kept = from >= 0 && (uint32_t)from < old;
        nmo_vertex_t none = {0};
        file[i] = kept && state->vertices != NULL ? state->vertices[from] : none;
        vertices[i] = kept ? copy->vertices[from] : none;
        file_colors[i] = kept && state->vertex_colors != NULL ? state->vertex_colors[from] : 0xFFFFFFFFu;
        file_specular[i] = kept && state->vertex_specular != NULL ? state->vertex_specular[from] : 0u;
        if (colors != NULL) {
            colors[i] = kept ? copy->colors[from] : 0xFFFFFFFFu;
        }
        if (speculars != NULL) {
            speculars[i] = kept ? copy->speculars[from] : 0u;
        }
        if (weights) {
            file_weights[i] = kept ? state->vertex_weights[from] : 0.0f;
        }
        for (size_t c = 0; uvs != NULL && c < copy->channels.count; c++) {
            if (uvs[c] != NULL) {
                const float *at = copy->channels.data[c].uvs;
                uvs[c][2 * i] = kept ? at[2 * from] : 0.0f;
                uvs[c][2 * i + 1] = kept ? at[2 * from + 1] : 0.0f;
            }
        }
        for (uint32_t c = 0; file_uvs != NULL && c < state->material_channel_count; c++) {
            const nmo_material_channel_t *channel = &state->material_channels[c];
            if (file_uvs[c] != NULL) {
                nmo_vector2_t zero = {0.0f, 0.0f};
                file_uvs[c][i] = kept && (uint32_t)from < channel->uv_count ? channel->uv_coords[from] : zero;
            }
        }
    }
    for (size_t c = 0; uvs != NULL && c < copy->channels.count; c++) {
        if (uvs[c] != NULL) {
            eng_storage_free(copy->storage, (void *)copy->channels.data[c].uvs);
            copy->channels.data[c].uvs = uvs[c];
        }
    }
    for (uint32_t c = 0; file_uvs != NULL && c < state->material_channel_count; c++) {
        if (file_uvs[c] != NULL) {
            state->material_channels[c].uv_coords = file_uvs[c];
            state->material_channels[c].uv_count = (uint32_t)n;
        }
    }
    free(uvs);
    free(file_uvs);
    eng_storage_free(copy->storage, copy->vertices);
    copy->vertices = vertices;
    eng_storage_free(copy->storage, copy->colors);
    copy->colors = colors;
    eng_storage_free(copy->storage, copy->speculars);
    copy->speculars = speculars;
    state->vertices = file;
    state->vertex_colors = file_colors;
    state->vertex_specular = file_specular;
    if (weights) {
        state->vertex_weights = file_weights;
        state->vertex_weight_count = (uint32_t)n;
    }
    state->vertex_count = (uint32_t)n;
    eng_mesh_vertices_moved(engine, copy, false);
    return true;
}

/* The faces (and their copy's) at `count`, new ones of vertex 0 in group 0 on every channel */
static bool eng_mesh_resize_faces(nmo_engine_t *engine, nmo_mesh_state_t *state, eng_mesh_copy_t *copy,
                                  nmo_arena_t *arena, uint32_t count)
{
    uint32_t old = state->face_count, kept = old < count ? old : count;
    size_t room = count > 0 ? count : 1;
    nmo_face_t *faces = (nmo_face_t *)nmo_arena_alloc(arena, room * sizeof(nmo_face_t), _Alignof(nmo_face_t));
    uint16_t *indices = (uint16_t *)nmo_arena_alloc(arena, room * 3u * sizeof(uint16_t), _Alignof(uint16_t));
    nmo_face_t *copied = copy->faces != NULL ? eng_storage_calloc(copy->storage, room, sizeof(nmo_face_t)) : NULL;
    if (faces == NULL || indices == NULL || (copy->faces != NULL && copied == NULL)) {
        eng_storage_free(copy->storage, copied);
        return false;
    }
    const nmo_face_t fresh = {{0.0f, 0.0f, 0.0f}, 0u, 0xFFFFu};
    for (uint32_t f = 0; f < count; f++) {
        bool was = f < kept;
        faces[f] = was && state->faces != NULL ? state->faces[f] : fresh;
        if (copied != NULL) {
            copied[f] = was ? copy->faces[f] : fresh;
        }
        for (int k = 0; k < 3; k++) {
            indices[3u * f + (uint32_t)k] = was && state->face_vertex_indices != NULL
                                                ? state->face_vertex_indices[3u * f + (uint32_t)k] : 0u;
        }
    }
    if (copied != NULL) {
        eng_storage_free(copy->storage, copy->faces);
        copy->faces = copied;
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
    eng_mesh_copy_t *copy = NULL;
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
    /* the faces and lines left with a vertex gone go */
    nmo_mesh_state_t *changed = (nmo_mesh_state_t *)eng_mesh_state(engine, mesh);
    eng_mesh_copy_t *copy = eng_mesh_copy(engine, mesh);
    uint32_t write = 0;
    for (uint32_t f = 0; changed->face_vertex_indices != NULL && f < changed->face_count; f++) {
        const uint16_t *k = &changed->face_vertex_indices[3u * f];
        if (k[0] >= (uint32_t)count || k[1] >= (uint32_t)count || k[2] >= (uint32_t)count) {
            continue;
        }
        if (write != f) {
            memmove(&changed->face_vertex_indices[3u * write], k, 3u * sizeof(uint16_t));
            if (changed->faces != NULL) {
                changed->faces[write] = changed->faces[f];
            }
            if (copy != NULL && copy->faces != NULL) {
                copy->faces[write] = copy->faces[f];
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
    int32_t *sources = (int32_t *)malloc(most * sizeof(int32_t));
    int32_t *first = old > 0 ? (int32_t *)malloc(old * sizeof(int32_t)) : NULL;
    if (sources == NULL || (old > 0 && first == NULL)) {
        free(sources);
        free(first);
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
            free(sources);
            free(first);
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
    free(sources);
    free(first);
    return ok;
}

nmo_object_id_t eng_mesh_duplicate(nmo_engine_t *engine, nmo_object_id_t model, nmo_object_id_t source,
                                   const char *name)
{
    const nmo_mesh_state_t *from = eng_mesh_state(engine, source);
    nmo_object_id_t id = from != NULL ? eng_create_related_object_with_options(engine, model, NMO_CID_MESH,
                                                                                 name, false) : 0;
    const eng_module_t *module = id != 0 ? eng_module_of(engine, id, NULL) : NULL;
    nmo_object_t *object = id != 0 ? eng_find_object(engine, id) : NULL;
    nmo_mesh_state_t *state = object != NULL ? (nmo_mesh_state_t *)nmo_object_get_state(object) : NULL;
    nmo_arena_t *arena = module != NULL ? eng_module_arena(engine, module) : NULL;
    if (arena == NULL || state == NULL) {
        return 0;
    }
    const eng_mesh_copy_t *moved = eng_mesh_copy_find(engine, source);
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
    /* what the source is now: its run time copy's vertices, colors and faces when it has one */
    if (vertices > 0) {
        memcpy(state->vertices, moved != NULL ? moved->vertices : from->vertices, vertices * sizeof(nmo_vertex_t));
        const uint32_t *colors = moved != NULL && moved->colors != NULL ? moved->colors : from->vertex_colors;
        const uint32_t *speculars =
            moved != NULL && moved->speculars != NULL ? moved->speculars : from->vertex_specular;
        for (size_t v = 0; v < vertices; v++) {
            state->vertex_colors[v] = colors != NULL ? colors[v] : 0xFFFFFFFFu;
            state->vertex_specular[v] = speculars != NULL ? speculars[v] : 0u;
        }
    }
    if (faces > 0) {
        memcpy(state->faces, moved != NULL && moved->faces != NULL ? moved->faces : from->faces,
               faces * sizeof(nmo_face_t));
        memcpy(state->face_vertex_indices, from->face_vertex_indices, faces * 3u * sizeof(uint16_t));
    }
    /* the groups' materials, when the copy's document can refer to them */
    for (size_t g = 0; g < groups; g++) {
        nmo_object_id_t material = moved != NULL && moved->groups != NULL && g < (size_t)moved->group_count
                                       ? moved->groups[g] : eng_object_ref(engine, source, &from->material_groups[g].material);
        nmo_object_id_t local = 0;
        state->material_groups[g] = (nmo_material_group_t){0};
        if (material != 0 && eng_module_of(engine, material, &local) == module) {
            state->material_groups[g].material = nmo_ref_from_id(local);
        }
    }
    state->vertex_count = (uint32_t)vertices;
    state->face_count = (uint32_t)faces;
    state->material_group_count = (uint32_t)groups;
    state->has_material_groups = from->has_material_groups;
    state->flags = moved != NULL ? moved->flags : from->flags;
    if (moved != NULL) {
        state->flags = moved->prelit ? (state->flags | VXMESH_PRELITMODE) : (state->flags & ~(uint32_t)VXMESH_PRELITMODE);
    }
    nmo_mesh_update_bounding_volumes(state);
    return id;
}

void eng_mesh_vertices_moved(nmo_engine_t *engine, eng_mesh_copy_t *copy, bool rebuild_normals)
{
    const nmo_mesh_state_t *state = eng_mesh_state(engine, copy->mesh);
    uint32_t count = state != NULL ? state->vertex_count : 0;
    if (count == 0) {
        return;
    }
    if (rebuild_normals) {
        eng_mesh_build_vertex_normals(state, copy);
        eng_mesh_build_face_normals(engine, copy);
    }
    double sum[3] = {0.0, 0.0, 0.0};
    for (uint32_t v = 0; v < count; v++) {
        const nmo_vector_t *p = &copy->vertices[v].position;
        sum[0] += p->x, sum[1] += p->y, sum[2] += p->z;
    }
    copy->bary_center = (nmo_vector_t){(float)(sum[0] / count), (float)(sum[1] / count), (float)(sum[2] / count)};
    double squared = 0.0;
    for (uint32_t v = 0; v < count; v++) {
        const nmo_vector_t *p = &copy->vertices[v].position;
        double x = (double)p->x - copy->bary_center.x, y = (double)p->y - copy->bary_center.y;
        double z = (double)p->z - copy->bary_center.z;
        squared = fmax(squared, x * x + y * y + z * z);
    }
    copy->radius = (float)sqrt(squared);
    copy->geometry_changed = true;
    copy->version = eng_mesh_next_version(engine);
}

float *eng_mesh_uvs(nmo_engine_t *engine, eng_mesh_copy_t *copy, int32_t channel, size_t *stride,
                    int32_t *count)
{
    const nmo_mesh_state_t *state = eng_mesh_state(engine, copy->mesh);
    *count = state != NULL ? (int32_t)state->vertex_count : 0;
    *stride = sizeof(nmo_vertex_t);
    const nmo_engine_channel_t *own =
        channel >= 0 && (size_t)channel < copy->channels.count ? &copy->channels.data[channel] : NULL;
    if ((channel != -1 && own == NULL) || *count == 0) {
        return NULL;
    }
    if (own != NULL && own->uvs != NULL) {
        *stride = 2u * sizeof(float);
        return (float *)own->uvs;
    }
    return &copy->vertices[0].uv.x; /* the mesh's, which a channel without its own shares */
}

/*
 * A mesh's faces and group materials as blocks change them: a made mesh's
 * own, or a file mesh copy's, copied from the file the first time.
 */
typedef struct eng_mesh_groups {
    nmo_face_t *faces;
    int32_t face_count;
    nmo_object_id_t **materials;
    int32_t *count;
    uint32_t *version; /* NULL for a made mesh */
    nmo_allocator_t *storage;
} eng_mesh_groups_t;

static bool eng_mesh_groups(nmo_engine_t *engine, nmo_object_id_t mesh, eng_mesh_groups_t *out)
{
    eng_mesh_t *made = eng_render_mesh(engine, mesh);
    if (made != NULL) {
        *out = (eng_mesh_groups_t){made->faces, made->face_count, &made->materials, &made->material_count,
                                   NULL, engine->region_storage};
        return true;
    }
    const nmo_mesh_state_t *state = eng_mesh_state(engine, mesh);
    eng_mesh_copy_t *copy = state != NULL ? eng_mesh_copy(engine, mesh) : NULL;
    if (copy == NULL) {
        return false;
    }
    if (state->face_count > 0 && eng_mesh_copy_faces(engine, copy) == NULL) {
        return false;
    }
    if (copy->groups == NULL) {
        uint32_t count = state->material_group_count;
        copy->groups = eng_storage_calloc(copy->storage, count > 0 ? count : 1, sizeof(nmo_object_id_t));
        if (copy->groups == NULL) {
            return false;
        }
        for (uint32_t g = 0; g < count; g++) {
            copy->groups[g] = eng_object_ref(engine, mesh, &state->material_groups[g].material);
        }
        copy->group_count = (int32_t)count;
    }
    *out = (eng_mesh_groups_t){copy->faces, (int32_t)state->face_count, &copy->groups, &copy->group_count,
                               &copy->version, copy->storage};
    return true;
}

/* CKMesh::GetMaterialGroupIndex: the first group of `material`, made when `create`; -1 for none */
static int32_t eng_mesh_group_of(eng_mesh_groups_t *groups, nmo_object_id_t material, bool create)
{
    for (int32_t g = 0; g < *groups->count; g++) {
        if ((*groups->materials)[g] == material) {
            return g;
        }
    }
    if (!create) {
        return -1;
    }
    if (*groups->count == INT32_MAX) return -1;
    size_t bytes = (size_t)*groups->count * sizeof(nmo_object_id_t);
    nmo_object_id_t *grown = groups->storage
        ? nmo_realloc_copy(groups->storage, *groups->materials, bytes, bytes + sizeof(*grown), 0)
        : realloc(*groups->materials, bytes + sizeof(*grown));
    if (grown == NULL) {
        return -1;
    }
    grown[*groups->count] = material;
    *groups->materials = grown;
    return (*groups->count)++;
}

static void eng_mesh_groups_changed(nmo_engine_t *engine, const eng_mesh_groups_t *groups)
{
    if (groups->version != NULL) {
        *groups->version = eng_mesh_next_version(engine);
    }
}

bool eng_mesh_apply_material(nmo_engine_t *engine, nmo_object_id_t mesh, nmo_object_id_t material)
{
    eng_mesh_groups_t groups;
    if (!eng_mesh_groups(engine, mesh, &groups)) {
        return false;
    }
    int32_t group = eng_mesh_group_of(&groups, material, true);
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
    int32_t group = eng_mesh_group_of(&groups, material, true);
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
    int32_t old_group = old_material != new_material ? eng_mesh_group_of(&groups, old_material, false) : -1;
    if (old_group == 0) {
        int32_t group = eng_mesh_group_of(&groups, new_material, true);
        for (int32_t f = 0; group >= 0 && f < groups.face_count; f++) {
            if (groups.faces[f].material_group_idx == 0) {
                groups.faces[f].material_group_idx = (uint32_t)group;
            }
        }
    } else if (old_group > 0 && new_material != 0) {
        (*groups.materials)[old_group] = new_material;
    } else if (old_group > 0) {
        for (int32_t f = 0; f < groups.face_count; f++) {
            uint32_t *index = &groups.faces[f].material_group_idx;
            if (*index == (uint32_t)old_group) {
                *index = 0;
            } else if (*index > (uint32_t)old_group) {
                (*index)--;
            }
        }
        memmove(&(*groups.materials)[old_group], &(*groups.materials)[old_group + 1],
                (size_t)(*groups.count - old_group - 1) * sizeof(nmo_object_id_t));
        (*groups.count)--;
    }
    if (old_group >= 0) {
        eng_mesh_groups_changed(engine, &groups);
    }
    return true;
}

bool eng_mesh_set_lit_mode(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t mode)
{
    eng_mesh_t *made = eng_render_mesh(engine, mesh);
    if (made != NULL) {
        made->prelit = mode == 0;
        return true;
    }
    eng_mesh_copy_t *copy = eng_mesh_copy(engine, mesh);
    if (copy == NULL) {
        return false;
    }
    copy->prelit = mode == 0;
    copy->version = eng_mesh_next_version(engine);
    return true;
}

/* CKMesh::IsTransparent: forced, or a material group's material blends */
bool eng_mesh_transparent(nmo_engine_t *engine, nmo_object_id_t mesh,
                          const nmo_mesh_state_t *state)
{
    const eng_mesh_copy_t *copy = eng_mesh_copy_find(engine, mesh);
    if ((copy != NULL ? copy->flags : state->flags) & VXMESH_FORCETRANSPARENCY) {
        return true;
    }
    int32_t count = copy != NULL && copy->groups != NULL ? copy->group_count : (int32_t)state->material_group_count;
    for (int32_t g = 0; g < count; g++) {
        eng_material_t *material = eng_material(engine, nmo_engine_mesh_material(engine, mesh, g));
        if (material != NULL && material->desc.alpha_blend) {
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
    const eng_module_t *module = id != 0 ? eng_module_of(engine, id, NULL) : NULL;
    nmo_object_t *object = id != 0 ? eng_find_object(engine, id) : NULL;
    nmo_mesh_state_t *state = object != NULL ? (nmo_mesh_state_t *)nmo_object_get_state(object) : NULL;
    if (module == NULL || module->live == NULL || state == NULL) {
        return 0;
    }
    nmo_arena_t *arena = nmo_document_live_arena(module->live);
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

/* The 3D entity state of an entity and its module; NULL for none */
static nmo_3dentity_state_t *eng_entity_state_of(nmo_engine_t *engine, nmo_object_id_t entity,
                                                 const eng_module_t **module)
{
    nmo_object_t *object = entity != 0 ? eng_find_object(engine, entity) : NULL;
    *module = object != NULL ? eng_module_of(engine, entity, NULL) : NULL;
    return object != NULL && *module != NULL
        ? (nmo_3dentity_state_t *)nmo_type_query_object_get_ancestor_state_by_guid(engine->types, object,
                                                                                    CKPGUID_3DENTITY)
        : NULL;
}

int32_t eng_entity_mesh_count(nmo_engine_t *engine, nmo_object_id_t entity)
{
    const eng_module_t *module = NULL;
    const nmo_3dentity_state_t *state = eng_entity_state_of(engine, entity, &module);
    return state != NULL ? (int32_t)state->mesh_count : 0;
}

nmo_object_id_t eng_entity_mesh_at(nmo_engine_t *engine, nmo_object_id_t entity, int32_t index)
{
    const eng_module_t *module = NULL;
    const nmo_3dentity_state_t *state = eng_entity_state_of(engine, entity, &module);
    return state != NULL && index >= 0 && (uint32_t)index < state->mesh_count
               ? eng_object_ref(engine, entity, &state->mesh_ids[index]) : 0;
}

bool eng_entity_add_mesh(nmo_engine_t *engine, nmo_object_id_t entity, nmo_object_id_t mesh)
{
    if (!prepare_mesh_edit(engine, entity)) return false;
    const eng_module_t *module = NULL;
    nmo_3dentity_state_t *state = eng_entity_state_of(engine, entity, &module);
    nmo_object_id_t local = 0;
    const eng_module_t *mesh_module = mesh != 0 ? eng_module_of(engine, mesh, &local) : NULL;
    if (state == NULL || mesh_module == NULL || mesh_module->owner != module->owner) {
        return false;
    }
    for (uint32_t i = 0; i < state->mesh_count; i++) {
        if (eng_object_ref(engine, entity, &state->mesh_ids[i]) == mesh) {
            return true;
        }
    }
    nmo_arena_t *arena = eng_module_arena(engine, module);
    nmo_ref_t *ids = arena != NULL ? (nmo_ref_t *)nmo_arena_alloc(arena, (state->mesh_count + 1u) * sizeof(nmo_ref_t),
                                                                  _Alignof(nmo_ref_t)) : NULL;
    if (ids == NULL) {
        return false;
    }
    if (state->mesh_count > 0) {
        memcpy(ids, state->mesh_ids, state->mesh_count * sizeof(nmo_ref_t));
    }
    ids[state->mesh_count] = nmo_ref_from_id(local);
    state->mesh_ids = ids;
    state->mesh_count++;
    return true;
}

bool eng_entity_remove_mesh(nmo_engine_t *engine, nmo_object_id_t entity, nmo_object_id_t mesh)
{
    if (!prepare_mesh_edit(engine, entity)) return false;
    const eng_module_t *module = NULL;
    nmo_3dentity_state_t *state = eng_entity_state_of(engine, entity, &module);
    for (uint32_t i = 0; state != NULL && mesh != 0 && i < state->mesh_count; i++) {
        if (eng_object_ref(engine, entity, &state->mesh_ids[i]) != mesh) {
            continue;
        }
        memmove(&state->mesh_ids[i], &state->mesh_ids[i + 1], (state->mesh_count - i - 1u) * sizeof(nmo_ref_t));
        state->mesh_count--;
        if (eng_object_ref(engine, entity, &state->current_mesh) == mesh) {
            eng_entity_set_current_mesh(engine, entity, state->mesh_count > 0
                                                            ? eng_object_ref(engine, entity, &state->mesh_ids[0]) : 0);
        }
        return true;
    }
    return false;
}

bool eng_mesh_sphere(nmo_engine_t *engine, nmo_object_id_t mesh_id, eng_vector_t *center, float *radius)
{
    const nmo_mesh_state_t *mesh = mesh_id != 0 ? eng_mesh_state(engine, mesh_id) : NULL;
    if (mesh == NULL) {
        return false;
    }
    nmo_vector_t c = mesh->bary_center;
    *radius = mesh->radius;
    const eng_mesh_copy_t *copy = eng_mesh_copy_find(engine, mesh_id);
    if (copy != NULL && copy->geometry_changed) {
        c = copy->bary_center;
        *radius = copy->radius;
    }
    *center = (eng_vector_t){c.x, c.y, c.z};
    return true;
}

/* ============================================================================
 * Meshes, for a host (a physics provider's shapes)
 * ============================================================================ */

static const nmo_mesh_state_t *public_mesh(const nmo_engine_t *engine, nmo_object_id_t id)
{
    nmo_object_t *object = engine != NULL && id != 0 ? eng_find_object(engine, id) : NULL;
    return object != NULL ? (const nmo_mesh_state_t *)nmo_type_query_object_get_ancestor_state_by_guid(
                                engine->types, object, CKPGUID_MESH)
                          : NULL;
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
    const eng_mesh_copy_t *copy = eng_mesh_copy_find(engine, mesh);
    const nmo_vertex_t *vertices = copy != NULL ? copy->vertices : state->vertices;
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
    return (nmo_engine_object_class(engine, original) != NMO_CID_MESH || eng_copy_mesh_values(engine, original, copy)) ? NMO_OK : NMO_ERR_NOMEM;
}

eng_mesh_t *eng_render_mesh(nmo_engine_t *engine, nmo_object_id_t id)
{
    for (size_t i = 0; id != 0 && i < engine->meshes.meshes.count; i++) {
        if (engine->meshes.meshes.data[i].id == id) {
            return &engine->meshes.meshes.data[i];
        }
    }
    return NULL;
}

static void free_meshes(nmo_engine_t *engine, void *manager_state)
{
    (void)manager_state;
    eng_meshes_t *meshes = &engine->meshes;
    for (size_t i = 0; i < meshes->meshes.count; i++) {
        eng_mesh_t *mesh = &meshes->meshes.data[i];
        eng_storage_free(engine->region_storage, mesh->vertices);
        eng_storage_free(engine->region_storage, mesh->colors);
        eng_storage_free(engine->region_storage, mesh->speculars);
        eng_storage_free(engine->region_storage, mesh->indices);
        eng_storage_free(engine->region_storage, mesh->faces);
        eng_storage_free(engine->region_storage, mesh->materials);
    }
    eng_storage_free(engine->region_storage, meshes->meshes.data);
    for (size_t i = 0; i < meshes->mesh_copies.count; i++) eng_release_mesh_copy(&meshes->mesh_copies.data[i]);
    eng_storage_free(engine->region_storage, meshes->mesh_copies.data);
}

uint32_t eng_mesh_next_version(nmo_engine_t *engine)
{
    return ++engine->meshes.version;
}

eng_mesh_t *eng_engine_mesh_add(nmo_engine_t *engine, nmo_object_id_t id)
{
    eng_mesh_t *mesh = NULL;
    if (id == 0 || !ENG_RUNTIME_PUSH(engine, engine->meshes.meshes, mesh)) return NULL;
    mesh->id = id;
    return mesh;
}

const eng_manager_desc_t eng_meshes_desc = {
    .name = "meshes",
    .destroy = free_meshes,
};

/* RCKMesh::PrepareDependencies: its materials */
static void mesh_prepare_dependencies(nmo_engine_t *engine, eng_copy_prepare_t *prepare,
                                      nmo_object_id_t id, nmo_object_t *object)
{
    const nmo_mesh_state_t *state =
        nmo_type_query_object_get_ancestor_state_by_guid(engine->types, object, CKPGUID_MESH);
    if (state == NULL || (eng_copy_prepare_dependencies(prepare, NMO_CID_MESH) & 1u) == 0) return;
    const eng_mesh_copy_t *live = eng_mesh_copy_find(engine, id);
    if (live != NULL && live->groups != NULL) {
        for (int32_t i = 0; i < live->group_count; i++) eng_copy_prepare_object(prepare, live->groups[i]);
    } else {
        for (uint32_t i = 0; i < state->material_group_count; i++) {
            eng_copy_prepare_ref(prepare, &state->material_groups[i].material);
        }
    }
    if (live != NULL) {
        for (size_t i = 0; i < live->channels.count; i++) eng_copy_prepare_object(prepare, live->channels.data[i].material);
    } else {
        for (uint32_t i = 0; i < state->material_channel_count; i++) {
            eng_copy_prepare_ref(prepare, &state->material_channels[i].material);
        }
    }
}

static void mesh_remap_dependencies(nmo_engine_t *engine, nmo_object_id_t original,
                                    nmo_object_id_t copy, const eng_copy_t *set)
{
    (void)original;
    eng_mesh_copy_t *mesh = eng_mesh_copy_find(engine, copy);
    if (mesh == NULL || (eng_copy_class_dependencies(set, NMO_CID_MESH) & 1u) == 0) return;
    for (int32_t i = 0; mesh->groups != NULL && i < mesh->group_count; i++) {
        mesh->groups[i] = eng_copy_remap(set, mesh->groups[i], true);
    }
    for (size_t i = 0; i < mesh->channels.count; i++) {
        nmo_engine_channel_t *channel = &mesh->channels.data[i];
        channel->material = eng_copy_remap(set, channel->material, true);
    }
}

/* The vertices, center and radius blocks gave a mesh */
static void mesh_live_state(nmo_engine_t *engine, nmo_object_id_t id, void *state)
{
    nmo_mesh_state_t *runtime = state;
    const eng_mesh_copy_t *copy = eng_mesh_copy_find(engine, id);
    if (copy == NULL) return;
    runtime->vertices = copy->vertices;
    if (copy->geometry_changed) {
        runtime->bary_center = copy->bary_center;
        runtime->radius = copy->radius;
    }
}

const eng_object_kind_t eng_mesh_kind = {
    .name = "mesh",
    .class_id = NMO_CID_MESH,
    .prepare_dependencies = mesh_prepare_dependencies,
    .remap_dependencies = mesh_remap_dependencies,
    .live_state = mesh_live_state,
    .copy = meshes_copy_values,
};
