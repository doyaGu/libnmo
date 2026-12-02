/** @file sky_prism.c Camera-centered prism geometry and draw state. */

#include "environment_internal.h"
#include "engine/sdk/nmo_engine_sky.h"

#include <math.h>
#include <string.h>

static nmo_object_id_t sky_prism_make(nmo_engine_t *engine, const char *name,
                                 const nmo_engine_sky_prism_geometry_t *geometry)
{
    int32_t sides = geometry->sides;
    bool top = geometry->top, bottom = geometry->bottom;
    float radius = geometry->radius, side_height = geometry->side_height, sky_y = geometry->y;
    const float pi = 3.14159265358979f;
    if (geometry->square_sides) {
        float step = 2.0f * pi / (float)sides;
        float cr = cosf(step) * radius, sr = sinf(step) * radius;
        side_height = sqrtf(sr * sr + (radius - cr) * (radius - cr));
    }
    int32_t side_vertices = 4 + (top ? 3 : 0) + (bottom ? 3 : 0);
    int32_t side_faces = 2 + (top ? 1 : 0) + (bottom ? 1 : 0);
    nmo_mesh_state_t *mesh = NULL;
    nmo_object_id_t id = eng_sky_mesh_create(engine, name, sides * side_vertices,
        sides * side_faces, sides + (top ? 1 : 0) + (bottom ? 1 : 0), &mesh);
    if (id == 0) {
        return 0;
    }
    const float r = sinf(pi / 4.0f);
    nmo_vertex_t *vx = mesh->vertices;
    for (int32_t side = 0; side < sides; side++) {
        float step = 2.0f * pi / (float)sides;
        float bpi = step * (float)side + 1.25f * pi;
        float api = step * (float)(side + 1) + 1.25f * pi;
        float cb = cosf(bpi) * radius, ca = cosf(api) * radius;
        float sb = sinf(bpi) * radius, sa = sinf(api) * radius;
        float yt = sky_y + side_height * 0.5f, yb = sky_y - side_height * 0.5f;
        const float quad[4][5] = {{cb, yb, sb, 1.0f, 1.0f}, {ca, yb, sa, 0.0f, 1.0f},
                                  {ca, yt, sa, 0.0f, 0.0f}, {cb, yt, sb, 1.0f, 0.0f}};
        for (int k = 0; k < 4; k++, vx++) {
            vx->position.x = quad[k][0];
            vx->position.y = quad[k][1];
            vx->position.z = quad[k][2];
            vx->uv.x = quad[k][3];
            vx->uv.y = quad[k][4];
        }
        float ib = 1.0f / sqrtf(sb * sb + cb * cb), ia = 1.0f / sqrtf(sa * sa + ca * ca);
        const float cap[2][3][5] = {
            {{cb, yt, sb, cb * ib * r + 0.5f, -sb * ib * r + 0.5f},
             {ca, yt, sa, ca * ia * r + 0.5f, -sa * ia * r + 0.5f},
             {0.0f, yt, 0.0f, 0.5f, 0.5f}},
            {{cb, yb, sb, cb * ib * r + 0.5f, -sb * ib * r + 0.5f},
             {0.0f, yb, 0.0f, 0.5f, 0.5f},
             {ca, yb, sa, ca * ia * r + 0.5f, -sa * ia * r + 0.5f}}};
        for (int c = 0; c < 2; c++) {
            if (c == 0 ? !top : !bottom) {
                continue;
            }
            for (int k = 0; k < 3; k++, vx++) {
                vx->position.x = cap[c][k][0];
                vx->position.y = cap[c][k][1];
                vx->position.z = cap[c][k][2];
                vx->uv.x = cap[c][k][3];
                vx->uv.y = cap[c][k][4];
            }
        }
    }
    /* SetFaceVertexIndex (c, a, b) and (c, d, a) a side, then (a, b, c) a cap */
    int32_t a = 0, bb = 1, c = 2, d = 3, f = 0;
    for (int32_t side = 0; side < sides; side++) {
        const int32_t faces[2][3] = {{c, a, bb}, {c, d, a}};
        for (int k = 0; k < 2; k++, f++) {
            memcpy(&mesh->face_vertex_indices[f * 3], (uint16_t[3]){(uint16_t)faces[k][0], (uint16_t)faces[k][1],
                                                         (uint16_t)faces[k][2]},
                   3 * sizeof(uint16_t));
            mesh->faces[f].material_group_idx = (uint32_t)side;
        }
        a += 4, bb += 4, c += 4, d += 4;
        for (int cap = 0; cap < 2; cap++) {
            if (cap == 0 ? !top : !bottom) {
                continue;
            }
            mesh->face_vertex_indices[f * 3] = (uint16_t)a;
            mesh->face_vertex_indices[f * 3 + 1] = (uint16_t)bb;
            mesh->face_vertex_indices[f * 3 + 2] = (uint16_t)c;
            mesh->faces[f].material_group_idx = (uint32_t)(sides + (cap == 1 && top ? 1 : 0));
            f++;
            a += 3, bb += 3, c += 3, d += 3;
        }
    }
    nmo_mesh_update_bounding_volumes(mesh);
    return id;
}

static scene_prism_t *sky_prism(const nmo_engine_block_t *block)
{
    scene_effects_t *effects = block != NULL ? eng_scene_effects(block->engine) : NULL;
    for (size_t i = 0; effects != NULL && i < effects->prisms.count; i++) {
        if (NMO_ARRAY_DATA(scene_prism_t, &effects->prisms)[i].node == block->node) {
            return &NMO_ARRAY_DATA(scene_prism_t, &effects->prisms)[i];
        }
    }
    return NULL;
}

bool nmo_engine_block_reserve_sky_prism(nmo_engine_block_t *block)
{
    scene_effects_t *effects = eng_scene_effects(block->engine);
    scene_prism_t *prism = sky_prism(block);
    if (prism == NULL && (effects == NULL || !NMO_ARRAY_PUSH(&effects->prisms, block->engine->world_allocator, prism))) {
        return false;
    }
    prism->node = block->node;
    return true;
}

void nmo_engine_block_set_sky_prism_distortion(nmo_engine_block_t *block, float distortion)
{
    scene_prism_t *prism = sky_prism(block);
    if (prism != NULL) {
        prism->distortion = distortion > 1.0f ? 1.0f : distortion;
    }
}

void nmo_engine_block_set_sky_prism_orientation(nmo_engine_block_t *block, nmo_object_id_t orientation)
{
    scene_prism_t *prism = sky_prism(block);
    if (prism != NULL) {
        prism->orientation = orientation;
        prism->shown = false;
    }
}

void nmo_engine_block_build_sky_prism(nmo_engine_block_t *block, const char *name,
    const nmo_engine_sky_prism_geometry_t *geometry)
{
    nmo_object_id_t mesh = geometry->sides > 0 ? sky_prism_make(block->engine, name, geometry) : 0;
    scene_prism_t *prism = sky_prism(block);
    if (prism != NULL) {
        prism->mesh = mesh;
    }
}

/* The prism's mesh, 0 for none */
static nmo_object_id_t sky_prism_mesh(const nmo_engine_block_t *block)
{
    const scene_prism_t *prism = sky_prism(block);
    return prism != NULL && eng_mesh_state(block->engine, prism->mesh) != NULL ? prism->mesh : 0;
}

bool nmo_engine_block_has_sky_prism_mesh(const nmo_engine_block_t *block)
{
    return sky_prism_mesh(block) != 0;
}

int32_t nmo_engine_block_sky_prism_material_count(const nmo_engine_block_t *block)
{
    nmo_object_id_t mesh = sky_prism_mesh(block);
    const nmo_mesh_state_t *state = mesh != 0 ? eng_mesh_state(block->engine, mesh) : NULL;
    return state != NULL ? (int32_t)state->material_group_count : 0;
}

bool nmo_engine_block_set_sky_prism_material(nmo_engine_block_t *block, int32_t index,
    nmo_object_id_t material)
{
    nmo_object_id_t mesh = sky_prism_mesh(block);
    const nmo_mesh_state_t *state = mesh != 0 ? eng_mesh_state(block->engine, mesh) : NULL;
    if (state == NULL || index < 0 || (uint32_t)index >= state->material_group_count) {
        return false;
    }
    eng_mesh_set_group_material(block->engine, mesh, index, material);
    return true;
}

bool nmo_engine_block_update_sky_prism_materials(nmo_engine_block_t *block,
    const nmo_object_id_t *materials, int32_t count)
{
    nmo_object_id_t mesh = sky_prism_mesh(block);
    if (mesh == 0) {
        return false;
    }
    const int32_t group_count = (int32_t)eng_mesh_state(block->engine, mesh)->material_group_count;
    int32_t limit = count < group_count ? count : group_count;
    if (materials == NULL && limit > 0) {
        return false;
    }
    for (int32_t m = 0; m < limit; m++) {
        eng_mesh_set_group_material(block->engine, mesh, m, materials[m]);
    }
    return true;
}

void nmo_engine_block_color_sky_prism(nmo_engine_block_t *block, uint32_t color)
{
    nmo_object_id_t mesh = sky_prism_mesh(block);
    if (mesh != 0) {
        eng_mesh_fill_colors(block->engine, mesh, color, NULL);
    }
}

void nmo_engine_block_show_sky_prism(nmo_engine_block_t *block, bool shown)
{
    scene_prism_t *prism = sky_prism(block);
    if (prism != NULL) {
        prism->shown = shown;
    }
}

void nmo_engine_block_forget_sky_prism(nmo_engine_block_t *block)
{
    scene_prism_t *prism = sky_prism(block);
    if (prism != NULL) {
        prism->shown = false;
        prism->node = -1;
    }
}

void eng_scene_draw_prisms(nmo_engine_t *engine, const scene_effects_t *effects, const float view[16])
{
    float current_fov = 0.5f;
    eng_camera_fov(engine, eng_render_camera(engine), &current_fov);
    const float pi = 3.14159265358979f;
    for (size_t i = 0; i < effects->prisms.count; i++) {
        scene_prism_t sky = NMO_ARRAY_DATA(scene_prism_t, &effects->prisms)[i];
        if (!sky.shown || sky.mesh == 0) {
            continue;
        }
        nmo_engine_draw_t *draw = eng_sky_push(engine, sky.mesh, current_fov + sky.distortion * (pi - current_fov));
        if (draw == NULL) {
            return;
        }
        int32_t orientation = sky.orientation != 0 ? eng_entity_index(engine, sky.orientation) : -1;
        if (orientation >= 0) {
            memcpy(draw->world, eng_entity_at(engine, orientation)->world.m, sizeof(draw->world));
        } else {
            draw->world[0] = draw->world[5] = draw->world[10] = draw->world[15] = 1.0f;
        }
        draw->world[12] = view[12];
        draw->world[13] = view[13];
        draw->world[14] = view[14];
    }
}
