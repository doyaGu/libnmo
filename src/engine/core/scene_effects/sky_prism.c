/** @file sky_prism.c Camera-centered prism geometry and draw state. */

#include "scene_effects_internal.h"
#include "../../engine_sky.h"
#include "engine/nmo_engine_sky.h"

#include <math.h>
#include <string.h>

static eng_mesh_t *sky_prism_make(nmo_engine_t *engine, const char *name,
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
    eng_mesh_t *mesh = eng_sky_mesh_create(engine, name, sides * side_vertices,
        sides * side_faces, sides + (top ? 1 : 0) + (bottom ? 1 : 0));
    if (mesh == NULL) {
        return NULL;
    }
    if (mesh->vertices == NULL || mesh->colors == NULL || mesh->indices == NULL ||
        mesh->faces == NULL || mesh->materials == NULL) {
        return mesh;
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
            memcpy(&mesh->indices[f * 3], (uint16_t[3]){(uint16_t)faces[k][0], (uint16_t)faces[k][1],
                                                         (uint16_t)faces[k][2]},
                   3 * sizeof(uint16_t));
            mesh->faces[f].material_group_idx = (uint32_t)side;
        }
        a += 4, bb += 4, c += 4, d += 4;
        for (int cap = 0; cap < 2; cap++) {
            if (cap == 0 ? !top : !bottom) {
                continue;
            }
            mesh->indices[f * 3] = (uint16_t)a;
            mesh->indices[f * 3 + 1] = (uint16_t)bb;
            mesh->indices[f * 3 + 2] = (uint16_t)c;
            mesh->faces[f].material_group_idx = (uint32_t)(sides + (cap == 1 && top ? 1 : 0));
            f++;
            a += 3, bb += 3, c += 3, d += 3;
        }
    }
    return mesh;
}

static scene_prism_t *sky_prism(nmo_engine_block_t *block)
{
    scene_effects_t *effects = eng_scene_effects(block->engine);
    for (size_t i = 0; effects != NULL && i < effects->prisms.count; i++) {
        if (effects->prisms.data[i].node == block->node) {
            return &effects->prisms.data[i];
        }
    }
    return NULL;
}

bool nmo_engine_block_reserve_sky_prism(nmo_engine_block_t *block)
{
    scene_effects_t *effects = eng_scene_effects(block->engine);
    scene_prism_t *prism = sky_prism(block);
    if (prism == NULL && (effects == NULL || !ENG_RUNTIME_PUSH(block->engine, effects->prisms, prism))) {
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
    const eng_mesh_t *mesh = geometry->sides > 0 ? sky_prism_make(block->engine, name, geometry) : NULL;
    scene_prism_t *prism = sky_prism(block);
    if (prism != NULL) {
        prism->mesh = mesh != NULL ? mesh->id : 0;
    }
}

static eng_mesh_t *sky_prism_mesh(nmo_engine_block_t *block)
{
    const scene_prism_t *prism = sky_prism(block);
    return prism != NULL ? eng_render_mesh(block->engine, prism->mesh) : NULL;
}

bool nmo_engine_block_update_sky_prism_materials(nmo_engine_block_t *block, int first_input)
{
    eng_mesh_t *mesh = sky_prism_mesh(block);
    if (mesh == NULL || mesh->materials == NULL || mesh->colors == NULL) {
        return false;
    }
    const int32_t count = mesh->material_count;
    nmo_object_id_t *materials = mesh->materials;
    for (int32_t m = 0; m < count; m++) {
        materials[m] = nmo_engine_block_get_input_object(block, first_input + m);
    }
    return true;
}

void nmo_engine_block_color_sky_prism(nmo_engine_block_t *block, uint32_t color)
{
    eng_mesh_t *mesh = sky_prism_mesh(block);
    if (mesh == NULL || mesh->colors == NULL) {
        return;
    }
    bool changed = false;
    for (int32_t v = 0; v < mesh->vertex_count; v++) {
        changed = changed || mesh->colors[v] != color;
        mesh->colors[v] = color;
    }
    if (changed) {
        mesh->version = ++block->engine->render.mesh_version;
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
    const eng_render_t *render = &engine->render;
    float current_fov = 0.5f;
    eng_camera_fov(engine, render->camera, &current_fov);
    const float pi = 3.14159265358979f;
    for (size_t i = 0; i < effects->prisms.count; i++) {
        scene_prism_t sky = effects->prisms.data[i];
        if (!sky.shown || sky.mesh == 0) {
            continue;
        }
        nmo_engine_draw_t *draw = eng_sky_push(engine, sky.mesh, current_fov + sky.distortion * (pi - current_fov));
        if (draw == NULL) {
            return;
        }
        int32_t orientation = sky.orientation != 0 ? eng_entity_index(engine, sky.orientation) : -1;
        if (orientation >= 0) {
            memcpy(draw->world, engine->entities.data[orientation].world.m, sizeof(draw->world));
        } else {
            draw->world[0] = draw->world[5] = draw->world[10] = draw->world[15] = 1.0f;
        }
        draw->world[12] = view[12];
        draw->world[13] = view[13];
        draw->world[14] = view[14];
    }
}
