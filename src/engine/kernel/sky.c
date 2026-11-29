/**
 * @file sky.c
 * @brief Camera-centered sky geometry, materials and render state.
 */

#include "../engine_internal.h"
#include "../engine_sky.h"
#include "engine/nmo_engine_sky.h"

#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"

#include <limits.h>
#include <math.h>
#include <string.h>

typedef struct sky_cube {
    int32_t node;
    nmo_engine_sky_kind_t kind;
    nmo_object_id_t mesh;
    nmo_object_id_t materials[6];
    nmo_object_id_t orientation;
    float distortion, scale;
    bool sky_map;
    bool enabled, shown;
} sky_cube_t;

typedef struct sky_render {
    ENG_VEC(sky_cube_t) cubes;
} sky_render_t;

eng_mesh_t *eng_sky_mesh_create(nmo_engine_t *engine, const char *name, int32_t vertices,
                               int32_t faces, int32_t materials)
{
    nmo_object_id_t id = eng_create_object(engine, NMO_CID_MESH, name);
    eng_mesh_t *mesh = NULL;
    if (id == 0 || !ENG_RUNTIME_PUSH(engine, engine->render.meshes, mesh)) {
        return NULL;
    }
    mesh->id = id;
    mesh->vertex_count = vertices;
    mesh->face_count = faces;
    mesh->material_count = materials;
    mesh->vertices = eng_storage_calloc(engine->region_storage, (size_t)vertices, sizeof(nmo_vertex_t));
    mesh->colors = eng_storage_calloc(engine->region_storage, (size_t)vertices, sizeof(uint32_t));
    mesh->indices = eng_storage_calloc(engine->region_storage, (size_t)faces * 3u, sizeof(uint16_t));
    mesh->faces = eng_storage_calloc(engine->region_storage, (size_t)faces, sizeof(nmo_face_t));
    mesh->materials = eng_storage_calloc(engine->region_storage, (size_t)materials, sizeof(nmo_object_id_t));
    mesh->prelit = true;
    return mesh;
}

nmo_engine_draw_t *eng_sky_push(nmo_engine_t *engine, nmo_object_id_t mesh, float fov)
{
    nmo_engine_draw_t *draw = eng_render_push(engine);
    if (draw != NULL) {
        draw->kind = NMO_ENGINE_DRAW_MESH;
        draw->mesh = mesh;
        draw->no_z_test = draw->no_z_write = true;
        draw->fov = fov;
        draw->near_plane = 1.0f;
        draw->far_plane = 200.0f;
    }
    return draw;
}

/* Draw the sky at the camera with a separate projection and no depth test. */
static void sky_render(nmo_engine_t *engine, void *state, eng_render_stage_t stage,
                       const eng_render_args_t *args)
{
    if (stage != ENG_RENDER_BACKGROUND && stage != ENG_RENDER_SCENE) {
        return;
    }
    sky_render_t *skies = (sky_render_t *)state;
    float fov = 0.5f;
    eng_camera_fov(engine, engine->render.camera, &fov);
    const float pi = 3.141592654f;
    for (size_t i = 0; i < skies->cubes.count; i++) {
        sky_cube_t cube = skies->cubes.data[i];
        bool last = cube.kind == NMO_ENGINE_SKY_CLOUDS;
        if (!cube.shown || cube.mesh == 0 || last != (stage == ENG_RENDER_SCENE)) {
            continue;
        }
        nmo_engine_draw_t *draw = eng_sky_push(engine, cube.mesh, fov + (pi - fov) * cube.distortion);
        if (draw == NULL) {
            return;
        }
        int32_t orientation = cube.orientation != 0 ? eng_entity_index(engine, cube.orientation) : -1;
        if (orientation >= 0) {
            /* Use the orientation entity's axes without its scale. */
            const eng_matrix_t *m = &engine->entities.data[orientation].world;
            for (int r = 0; r < 3; r++) {
                float length = sqrtf(m->m[r][0] * m->m[r][0] + m->m[r][1] * m->m[r][1] + m->m[r][2] * m->m[r][2]);
                for (int c = 0; c < 3; c++) {
                    draw->world[r * 4 + c] = length > 0.0f ? m->m[r][c] / length : 0.0f;
                }
            }
            draw->world[15] = 1.0f;
        } else {
            draw->world[0] = draw->world[5] = draw->world[10] = cube.scale;
            draw->world[15] = 1.0f;
        }
        draw->world[12] = args->view[12];
        draw->world[13] = args->view[13];
        draw->world[14] = args->view[14];
        draw->transparent = last;
        /* Apply sky mapping to this draw without changing the material. */
        draw->texgen = cube.sky_map ? 32 : 0;
    }
}

static void sky_destroy(nmo_engine_t *engine, void *state)
{
    sky_render_t *skies = state;
    eng_storage_free(engine->region_storage, skies->cubes.data);
}

static const eng_manager_desc_t sky_manager = {
    .name = "Sky Around",
    .state_size = sizeof(sky_render_t),
    .destroy = sky_destroy,
    .render = sky_render,
};

static sky_cube_t *sky_cube(const nmo_engine_block_t *block)
{
    if (block == NULL) return NULL;
    sky_render_t *state = eng_manager_state(block->engine, &sky_manager);
    for (size_t i = 0; state != NULL && i < state->cubes.count; ++i) {
        if (state->cubes.data[i].node == block->node) return &state->cubes.data[i];
    }
    return NULL;
}

/* Use separate UV vertices per face for 2D textures, or shared corners for a cube map. */
static eng_mesh_t *sky_make_mesh(nmo_engine_t *engine, bool cubemap, const char *name)
{
    static const float faces24[24][3] = {
        {-1, -1, -1}, {-1, 1, -1}, {1, 1, -1},  {1, -1, -1}, {1, -1, -1}, {1, 1, -1},
        {1, 1, 1},    {1, -1, 1},  {1, -1, 1},  {1, 1, 1},   {-1, 1, 1},  {-1, -1, 1},
        {-1, -1, 1},  {-1, 1, 1},  {-1, 1, -1}, {-1, -1, -1}, {1, 1, 1},  {1, 1, -1},
        {-1, 1, -1},  {-1, 1, 1},  {1, -1, -1}, {1, -1, 1},  {-1, -1, 1}, {-1, -1, -1}};
    static const float corners8[8][3] = {{-1, -1, -1}, {-1, 1, -1}, {1, 1, -1}, {1, -1, -1},
                                         {-1, 1, 1},   {-1, -1, 1}, {1, 1, 1},  {1, -1, 1}};
    static const uint16_t quads24[12][3] = {{2, 1, 0},    {2, 0, 3},    {6, 5, 4},    {6, 4, 7},
                                            {10, 9, 8},   {10, 8, 11},  {14, 13, 12}, {14, 12, 15},
                                            {18, 17, 16}, {18, 16, 19}, {22, 21, 20}, {22, 20, 23}};
    static const uint16_t faces8[12][3] = {{2, 1, 0}, {2, 0, 3}, {6, 2, 3}, {6, 3, 7}, {4, 6, 7}, {4, 7, 5},
                                           {1, 4, 5}, {1, 5, 0}, {1, 2, 6}, {1, 6, 4}, {5, 7, 3}, {5, 3, 0}};
    static const float uvs[4][2] = {{1, 1}, {1, 0}, {0, 0}, {0, 1}};
    eng_mesh_t *mesh = eng_sky_mesh_create(engine, name, cubemap ? 8 : 24, 12, cubemap ? 1 : 6);
    if (mesh == NULL) {
        return NULL;
    }
    if (mesh->vertices == NULL || mesh->colors == NULL || mesh->indices == NULL || mesh->faces == NULL ||
        mesh->materials == NULL) {
        return mesh;
    }
    for (int32_t v = 0; v < mesh->vertex_count; v++) {
        const float *p = cubemap ? corners8[v] : faces24[v];
        mesh->vertices[v].position = (nmo_vector_t){p[0] * 10.0f, p[1] * 10.0f, p[2] * 10.0f};
        if (!cubemap) {
            mesh->vertices[v].uv = (nmo_vector2_t){uvs[v % 4][0], uvs[v % 4][1]};
        }
        mesh->colors[v] = 0xFFFFFFFFu;
    }
    for (int32_t f = 0; f < 12; f++) {
        memcpy(&mesh->indices[f * 3], cubemap ? faces8[f] : quads24[f], 3u * sizeof(uint16_t));
        mesh->faces[f].material_group_idx = cubemap ? 0u : (uint32_t)(f / 2);
    }
    return mesh;
}

nmo_status_t nmo_engine_sky_register(nmo_engine_t *engine)
{
    return eng_add_manager(engine, &sky_manager, NULL);
}

nmo_status_t nmo_engine_block_create_sky(nmo_engine_block_t *block, nmo_engine_sky_kind_t kind,
    const char *mesh_name)
{
    if (block == NULL) return NMO_ERR_INVALID_ARGUMENT;
    nmo_engine_t *engine = block->engine;
    sky_cube_t *cube = sky_cube(block);
    if (cube == NULL) {
        sky_render_t *state = eng_manager_state(engine, &sky_manager);
        if (state == NULL || !ENG_RUNTIME_PUSH(engine, state->cubes, cube)) return NMO_ERR_NOMEM;
    }
    *cube = (sky_cube_t){.node = block->node, .kind = kind, .scale = 1.0f};
    const eng_mesh_t *mesh = sky_make_mesh(engine, kind == NMO_ENGINE_SKY_CUBEMAP, mesh_name);
    cube = sky_cube(block);
    if (mesh == NULL || cube == NULL) return NMO_ERR_INVALID_STATE;
    cube->mesh = mesh->id;
    return NMO_OK;
}

void nmo_engine_block_create_sky_face(nmo_engine_block_t *block, int face,
    const char *name, int texture_input)
{
    const sky_cube_t *cube = sky_cube(block);
    if (cube == NULL || cube->kind == NMO_ENGINE_SKY_CUBEMAP || face < 0 || face >= 6) return;

    nmo_engine_t *engine = block->engine;
    nmo_object_id_t id = nmo_engine_material_create(engine, name);
    if (id == 0 || !nmo_engine_block_set_material_texture(block, id, texture_input)) return;
    eng_material_t *material = eng_material(engine, id);
    sky_cube_t *destination = sky_cube(block);
    if (material == NULL || destination == NULL) return;
    material->desc.address_mode = VXTEXTURE_ADDRESSCLAMP;
    material->desc.alpha_blend = destination->kind == NMO_ENGINE_SKY_CLOUDS;
    destination->materials[face] = id;
    eng_mesh_t *mesh = eng_render_mesh(engine, destination->mesh);
    if (mesh != NULL && mesh->materials != NULL && face < mesh->material_count) {
        mesh->materials[face] = id;
    }
}

void nmo_engine_block_update_sky_textures(nmo_engine_block_t *block, int first_input,
    const nmo_engine_sky_blend_t *blend)
{
    if (first_input < 0 || first_input > INT_MAX - 5) return;
    for (int i = 0; i < 6; ++i) {
        const sky_cube_t *cube = sky_cube(block);
        if (cube == NULL || cube->kind == NMO_ENGINE_SKY_CUBEMAP) return;
        nmo_object_id_t id = cube->materials[i];
        if (nmo_engine_block_set_material_texture(block, id, first_input + i) && blend != NULL) {
            eng_material_t *material = eng_material(block->engine, id);
            if (material != NULL) {
                material->desc.source_blend = blend->source;
                material->desc.dest_blend = blend->destination;
            }
        }
    }
}

void nmo_engine_block_set_sky_material(nmo_engine_block_t *block, int input)
{
    const sky_cube_t *cube = sky_cube(block);
    if (cube == NULL || cube->kind != NMO_ENGINE_SKY_CUBEMAP) return;
    nmo_engine_t *engine = block->engine;
    nmo_object_id_t id = cube->mesh;
    eng_mesh_t *mesh = eng_render_mesh(engine, id);
    if (mesh == NULL || mesh->materials == NULL) return;

    nmo_object_id_t material = nmo_engine_block_get_input_object(block, input);
    mesh = eng_render_mesh(engine, id);
    if (mesh != NULL && mesh->materials != NULL) mesh->materials[0] = material;
}

bool nmo_engine_block_set_sky_distortion(nmo_engine_block_t *block, float distortion)
{
    sky_cube_t *cube = sky_cube(block);
    if (cube == NULL) return false;
    cube->distortion = distortion < 1.0f ? distortion : 1.0f;
    return true;
}

void nmo_engine_block_set_sky_orientation(nmo_engine_block_t *block, nmo_object_id_t entity)
{
    sky_cube_t *cube = sky_cube(block);
    if (cube != NULL) cube->orientation = entity;
}

void nmo_engine_block_set_sky_scale(nmo_engine_block_t *block, float scale)
{
    sky_cube_t *cube = sky_cube(block);
    if (cube != NULL) cube->scale = scale;
}

void nmo_engine_block_set_sky_mapping(nmo_engine_block_t *block, bool enabled)
{
    sky_cube_t *cube = sky_cube(block);
    if (cube != NULL) cube->sky_map = enabled;
}

void nmo_engine_block_set_sky_colors(nmo_engine_block_t *block, uint32_t argb, uint32_t specular)
{
    const sky_cube_t *cube = sky_cube(block);
    if (cube == NULL) return;
    nmo_engine_t *engine = block->engine;
    eng_mesh_t *mesh = eng_render_mesh(engine, cube->mesh);
    if (mesh != NULL && mesh->speculars == NULL && mesh->vertex_count > 0) {
        mesh->speculars = eng_storage_calloc(engine->region_storage, (size_t)mesh->vertex_count, sizeof(uint32_t));
    }
    bool changed = false;
    for (int32_t v = 0; mesh != NULL && mesh->colors != NULL && v < mesh->vertex_count; v++) {
        changed = changed || mesh->colors[v] != argb ||
                  (mesh->speculars != NULL && mesh->speculars[v] != specular);
        mesh->colors[v] = argb;
        if (mesh->speculars != NULL) {
            mesh->speculars[v] = specular;
        }
    }
    if (changed) {
        mesh->version = ++engine->render.mesh_version;
    }
}

void nmo_engine_block_set_sky_enabled(nmo_engine_block_t *block, bool enabled)
{
    sky_cube_t *cube = sky_cube(block);
    if (cube == NULL) return;
    cube->enabled = enabled;
    cube->shown = enabled;
}

void nmo_engine_block_show_sky(nmo_engine_block_t *block, bool shown)
{
    sky_cube_t *cube = sky_cube(block);
    if (cube != NULL) cube->shown = shown;
}

void nmo_engine_block_refresh_sky_visibility(nmo_engine_block_t *block)
{
    sky_cube_t *cube = sky_cube(block);
    if (cube != NULL && cube->enabled) cube->shown = true;
}
