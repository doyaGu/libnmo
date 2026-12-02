/** @file render/environment/toolbox_scene.c Scene visibility, bitmap text and sky geometry. */

#include "../../kernel/graph/block_util.h"
#include "../context/context.h"
#include "../view/view.h"
#include "../../objects/material/material.h"
#include "../../objects/mesh/mesh.h"
#include "../../objects/texture/texture.h"
#include "../../io/media/media.h"
#include "engine/sdk/nmo_engine_scene_effects.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"
#include <stdlib.h>

void nmo_engine_set_antialiasing(nmo_engine_t *engine, bool enabled)
{
    if (engine != NULL) eng_render_settings(engine)->antialias = enabled;
}

void nmo_engine_clip_scene_visibility(nmo_engine_t *engine, nmo_object_id_t camera)
{
    if (engine == NULL || camera == 0) return;
    eng_matrix_t view;
    if (!eng_camera_view_projection(engine, camera, &view, NULL)) {
        return;
    }
    int32_t viewport[4];
    eng_render_viewport(engine, viewport);
    for (size_t i = 0; i < engine->entities.count; i++) {
        nmo_object_id_t id = engine->entities.data[i].id;
        if (engine->entities.data[i].destroyed || !eng_in_scene(engine, id)) {
            continue;
        }
        /* IsInViewFrustrum(rc, 255): the render extents updated too */
        eng_show(engine, id, eng_entity_in_view_frustum(engine, (int32_t)i, &view, viewport, true) ? 1 : 0);
    }
}

void nmo_engine_show_scene_entities(nmo_engine_t *engine)
{
    for (size_t i = 0; i < engine->entities.count; i++) {
        const eng_entity_t *entity = &engine->entities.data[i];
        if (!entity->destroyed && eng_in_scene(engine, entity->id)) {
            eng_show(engine, entity->id, 1);
        }
    }
}

void nmo_engine_create_bitmap_text(nmo_engine_t *engine, nmo_object_id_t material,
    const float position[2], const float scale[2], const char *text, bool cursive)
{
    int32_t length = (int32_t)strlen(text);
    nmo_mesh_state_t *state = NULL;
    nmo_object_id_t mesh = eng_create_mesh(engine, "Mesh", 4 * length, 2 * length, &state);
    nmo_object_id_t entity = eng_create_object(engine, NMO_CID_3DENTITY, "Ent");
    if (mesh == 0 || entity == 0) {
        return;
    }
    for (int32_t i = 0; i < length; i++) {
        int32_t cell = (unsigned char)text[i] - 32 + (cursive ? 128 : 0);
        /* the DLL reads outside its 256 cells there; the first cell here */
        cell = cell < 0 || cell > 255 ? 0 : cell;
        float u0 = (float)(cell % 16) * 0.0625f, u1 = u0 + 0.0625f;
        float v0 = (float)(cell / 16) * 0.0625f, v1 = v0 + 0.0625f;
        float x0 = (float)i * scale[0] + position[0], x1 = (float)(i + 1) * scale[0] + position[0];
        float y1 = scale[1] + position[1];
        nmo_vertex_t *v = &state->vertices[4 * i];
        v[0].position = (nmo_vector_t){x0, position[1], 10.0f};
        v[1].position = (nmo_vector_t){x0, y1, 10.0f};
        v[2].position = (nmo_vector_t){x1, y1, 10.0f};
        v[3].position = (nmo_vector_t){x1, position[1], 10.0f};
        v[0].uv = (nmo_vector2_t){u0, v1};
        v[1].uv = (nmo_vector2_t){u0, v0};
        v[2].uv = (nmo_vector2_t){u1, v0};
        v[3].uv = (nmo_vector2_t){u1, v1};
        const uint16_t k = (uint16_t)(4 * i);
        const uint16_t faces[6] = {k, (uint16_t)(k + 1), (uint16_t)(k + 3), (uint16_t)(k + 1), (uint16_t)(k + 2),
                                   (uint16_t)(k + 3)};
        memcpy(&state->face_vertex_indices[6 * i], faces, sizeof(faces));
    }
    /* BuildNormals: the quads face -Z */
    for (int32_t f = 0; f < 2 * length; f++) {
        state->faces[f].normal = (nmo_vector_t){0.0f, 0.0f, -1.0f};
    }
    for (int32_t v = 0; v < 4 * length; v++) {
        state->vertices[v].normal = (nmo_vector_t){0.0f, 0.0f, -1.0f};
    }
    nmo_mesh_update_bounding_volumes(state);
    if (material != 0) {
        eng_mesh_apply_material(engine, mesh, material);
    }
    eng_entity_set_current_mesh(engine, entity, mesh);
    int32_t index = eng_entity_index(engine, entity);
    if (index >= 0) {
        const eng_vector_t origin = {0.0f, 0.0f, 0.0f};
        eng_entity_set_position(engine, index, &origin, -1, false);
    }
    eng_add_to_level_scene(engine, entity);
}

nmo_object_id_t nmo_engine_block_create_font_table(nmo_engine_block_t *b, const char *name, int font_input)
{
    nmo_engine_t *engine = b->engine;
    static const char *const columns[6] = {"ustart", "vstart", "uwidth",
                                           "uprewidth", "upostwidth", "vwidth"};
    nmo_object_id_t array = eng_create_object(engine, NMO_CID_DATAARRAY, name != NULL ? name : "");
    if (array != 0) {
        for (int32_t c = 0; c < 6; c++) {
            nmo_engine_array_insert_column(engine, array, -1, CKARRAYTYPE_FLOAT, NMO_GUID(0u, 0u));
            nmo_engine_array_set_column_name(engine, array, c, columns[c]);
        }
        eng_add_to_level_scene(engine, array);
        float (*glyphs)[6] = (float (*)[6])nmo_alloc(engine->host_allocator, 256u * sizeof(*glyphs), _Alignof(float));
        if (glyphs != NULL && eng_font_coordinates(engine, get_in_int(b, font_input, 0), glyphs)) {
            for (int32_t row = 0; row < 255; row++) {
                nmo_engine_array_insert_row(engine, array, -1, NULL);
                for (int32_t c = 0; c < 6; c++) {
                    nmo_engine_cell_t cell = {.type = CKARRAYTYPE_FLOAT};
                    memcpy(&cell.value, &glyphs[row][c], sizeof(float));
                    nmo_engine_array_set_cell(engine, array, row, c, &cell);
                }
            }
        }
        nmo_free(engine->host_allocator, glyphs);
    }
    return array;
}

/* The UV the sky's top and bottom fans give a ring point: its direction in XZ halved round 0.5 */
static nmo_vector2_t sky_fan_uv(float x, float z)
{
    if (x == 0.0f && z == 0.0f) {
        return (nmo_vector2_t){0.0f, 0.0f};
    }
    double inv = 1.0 / sqrt((double)(z * z + x * x));
    return (nmo_vector2_t){(float)(inv * x) * 0.5f + 0.5f, (float)(inv * z * 0.5 + 0.5)};
}


nmo_object_id_t nmo_engine_block_create_sky_ring(nmo_engine_block_t *b,
    const nmo_engine_sky_ring_settings_t *settings, int first_material)
{
    nmo_engine_t *engine = b->engine;
    const int32_t sides = settings->sides;
    const bool top = settings->top, bottom = settings->bottom, square = settings->square;
    const float radius = settings->radius, y = settings->y;
    float height = settings->height;
    const uint32_t filtering = settings->filtering, additional = settings->additional;
    int32_t per_vertices = 4 + (top ? 3 : 0) + (bottom ? 3 : 0);
    int32_t per_faces = 2 + (top ? 1 : 0) + (bottom ? 1 : 0);
    if (square) {
        double step = 6.2831855 / (double)sides;
        float cx = (float)(cos(step) * radius), sz = (float)(sin(step) * radius);
        height = (float)sqrt((double)(-sz * -sz + (radius - cx) * (radius - cx)));
    }
    nmo_mesh_state_t *state = NULL;
    nmo_object_id_t mesh = sides > 0 ? eng_create_mesh(engine, "TT_SkyAround_Mesh", sides * per_vertices,
                                                       sides * per_faces, &state)
                                     : 0;
    nmo_object_id_t entity = mesh != 0 ? eng_create_object(engine, NMO_CID_3DENTITY, "TT_SkyAround_Entity") : 0;
    if (entity == 0) {
        return 0;
    }
    float low = (float)(y - height * 0.5), high = (float)(height * 0.5 + y);
    for (int32_t s = 0; s < sides; s++) {
        double step = 6.2831855 / (double)sides;
        double a0 = (double)s * step, a1 = step * (double)(s + 1);
        float x0 = (float)(cos(a0) * radius), z0 = (float)(sin(a0) * radius);
        float x1 = (float)(cos(a1) * radius), z1 = (float)(sin(a1) * radius);
        nmo_vertex_t *v = &state->vertices[s * per_vertices];
        v[0].position = (nmo_vector_t){x0, low, z0};
        v[0].uv = (nmo_vector2_t){1.0f, 1.0f};
        v[1].position = (nmo_vector_t){x1, low, z1};
        v[1].uv = (nmo_vector2_t){0.0f, 1.0f};
        v[2].position = (nmo_vector_t){x1, high, z1};
        v[2].uv = (nmo_vector2_t){0.0f, 0.0f};
        v[3].position = (nmo_vector_t){x0, high, z0};
        v[3].uv = (nmo_vector2_t){1.0f, 0.0f};
        int32_t k = 4;
        if (top) {
            v[k].position = (nmo_vector_t){x0, high, z0};
            v[k].uv = sky_fan_uv(x0, z0);
            v[k + 1].position = (nmo_vector_t){x1, high, z1};
            v[k + 1].uv = sky_fan_uv(x1, z1);
            v[k + 2].position = (nmo_vector_t){0.0f, high, 0.0f};
            v[k + 2].uv = (nmo_vector2_t){0.5f, 0.5f};
            k += 3;
        }
        if (bottom) {
            v[k].position = (nmo_vector_t){x0, low, z0};
            v[k].uv = sky_fan_uv(x0, z0);
            v[k + 1].position = (nmo_vector_t){0.0f, low, 0.0f};
            v[k + 1].uv = (nmo_vector2_t){0.5f, 0.5f};
            v[k + 2].position = (nmo_vector_t){x1, low, z1};
            v[k + 2].uv = sky_fan_uv(x1, z1);
        }
    }
    for (int32_t i = 0; i < sides * per_vertices; i++) {
        state->vertex_colors[i] = filtering;
        state->vertex_specular[i] = additional;
    }
    state->flags |= VXMESH_PRELITMODE;
    for (int32_t s = 0; s < sides; s++) {
        uint16_t base = (uint16_t)(s * per_vertices);
        uint16_t *k = &state->face_vertex_indices[3 * s * per_faces];
        const uint16_t quad[6] = {(uint16_t)(base + 2), base, (uint16_t)(base + 1), (uint16_t)(base + 2),
                                  (uint16_t)(base + 3), base};
        memcpy(k, quad, sizeof(quad));
        int32_t f = 2, at = 4;
        if (top) {
            k[3 * f] = (uint16_t)(base + at);
            k[3 * f + 1] = (uint16_t)(base + at + 1);
            k[3 * f + 2] = (uint16_t)(base + at + 2);
            f++;
            at += 3;
        }
        if (bottom) {
            k[3 * f] = (uint16_t)(base + at);
            k[3 * f + 1] = (uint16_t)(base + at + 1);
            k[3 * f + 2] = (uint16_t)(base + at + 2);
        }
    }
    nmo_mesh_update_bounding_volumes(state);
    for (int32_t s = 0; s < sides; s++) {
        int32_t f = s * per_faces;
        nmo_object_id_t side = nmo_engine_block_get_input_object(b, first_material + s);
        eng_mesh_set_face_material(engine, mesh, f, side);
        eng_mesh_set_face_material(engine, mesh, f + 1, side);
        f += 2;
        if (top) {
            eng_mesh_set_face_material(engine, mesh, f++, nmo_engine_block_get_input_object(b, sides + first_material));
        }
        if (bottom) {
            eng_mesh_set_face_material(engine, mesh, f,
                                       nmo_engine_block_get_input_object(b, sides + first_material + (top ? 1 : 0)));
        }
    }
    eng_add_to_level_scene(engine, entity);
    eng_show(engine, entity, 0);
    eng_entity_set_current_mesh(engine, entity, mesh);
    return entity;
}

void nmo_engine_position_sky_ring(nmo_engine_t *engine, nmo_object_id_t entity, nmo_object_id_t orientation_id)
{
    int32_t index = eng_entity_index(engine, entity);
    if (index < 0) return;
    eng_show(engine, entity, 1);
    eng_matrix_t eye;
    eng_render_viewpoint(engine, &eye);
    int32_t orientation = eng_entity_index(engine, orientation_id);
    eng_matrix_t world;
    if (orientation >= 0) {
        world = engine->entities.data[orientation].world;
    } else {
        memset(&world, 0, sizeof(world));
        world.m[0][0] = world.m[1][1] = world.m[2][2] = world.m[3][3] = 1.0f;
    }
    eng_entity_set_world_matrix(engine, index, &world, false);
    eng_vector_t at = {eye.m[3][0], eye.m[3][1], eye.m[3][2]};
    eng_entity_set_position(engine, index, &at, -1, false);
}
