/** @file effects.c TT Toolbox effects blocks. */

#include "blocks.h"
#include "core/nmo_allocator.h"
#include "core/nmo_color.h"
#include "engine/sdk/nmo_engine_array.h"
#include "engine/sdk/nmo_engine_font.h"
#include "engine/sdk/nmo_engine_manager_sdk.h"
#include "engine/sdk/nmo_engine_mesh_edit.h"
#include "engine/sdk/nmo_engine_object.h"
#include "engine/sdk/nmo_engine_overlay.h"
#include "engine/sdk/nmo_engine_scene.h"
#include "engine/sdk/nmo_engine_scene_effects.h"

#include <math.h>
#include <string.h>

/* TT_SetFSAA: the render context's antialiasing render state; its input stays active and no output
   fires, as in the DLL */
int tt_toolbox_set_fsaa(nmo_engine_block_t *b)
{
    nmo_engine_set_antialiasing(nmo_engine_block_engine(b), (bb_input_int(b, 0, 0) & 0xFF) != 0);
    nmo_engine_block_emit_event(b, NMO_ENGINE_EVENT_EFFECT, 0, 0);
    return NMO_ENGINE_BR_OK;
}

/*
 * TT_ViewFrustumClipping: each frame, every 3D entity in the scene shown
 * when CK3dEntity::IsInViewFrustrum has it in Camera's view (its mesh's box,
 * its origin without a mesh, never for a mesh without vertices), hidden
 * otherwise; all shown again when its script is deactivated. The DLL also
 * draws the scene through the camera first (into the back buffer the frame
 * clears again); that is not drawn here.
 */
int tt_toolbox_view_frustum_clipping(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
    }
    nmo_object_id_t camera = nmo_engine_block_get_input_object(b, 0);
    nmo_engine_clip_scene_visibility(engine, camera);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

int tt_toolbox_view_frustum_clipping_callback(nmo_engine_block_t *b, uint32_t message)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (message != NMO_ENGINE_MSG_DEACTIVATESCRIPT) {
        return NMO_ENGINE_BR_OK;
    }
    nmo_engine_show_scene_entities(engine);
    return NMO_ENGINE_BR_OK;
}

/*
 * TT_BitmapFont: On makes (in the render context) an "Ent" with a "Mesh" of
 * a quad a character of Text at Z 10, Scale apart from Position, each
 * showing its cell of a 16 x 16 font texture from character 32 (Cursiv: 128
 * cells on), in Material. As in the DLL, Off does nothing (the block tests
 * On twice), each On makes another entity, and the blend and colour inputs
 * are not used.
 */
int tt_toolbox_bitmap_font(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (!bb_input_active(b, 0)) {
        return NMO_ENGINE_BR_OK;
    }
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t material = nmo_engine_block_get_input_object(b, 0);
    float position[2] = {0.0f, 0.0f}, scale[2] = {0.0f, 0.0f};
    nmo_engine_block_get_input_value(b, 1, position, sizeof(position));
    nmo_engine_block_get_input_value(b, 2, scale, sizeof(scale));
    const char *text = bb_input_c_string(b, 3);
    if (text == NULL) {
        return NMO_ENGINE_BR_OK;
    }
    bool cursive = (bb_input_int(b, 4, 0) & 0xFF) != 0;
    int32_t length = (int32_t)strlen(text);
    nmo_allocator_t *scratch = nmo_engine_host_allocator(engine);
    nmo_engine_mesh_vertex_init_t *vertices = length > 0
        ? (nmo_engine_mesh_vertex_init_t *)nmo_alloc(
              scratch, (size_t)(4 * length) * sizeof(*vertices), _Alignof(nmo_engine_mesh_vertex_init_t))
        : NULL;
    nmo_engine_mesh_face_init_t *faces = length > 0
        ? (nmo_engine_mesh_face_init_t *)nmo_alloc(
              scratch, (size_t)(2 * length) * sizeof(*faces), _Alignof(nmo_engine_mesh_face_init_t))
        : NULL;
    if (length > 0 && (vertices == NULL || faces == NULL)) {
        nmo_free(scratch, vertices);
        nmo_free(scratch, faces);
        return NMO_ENGINE_BR_OK;
    }
    for (int32_t i = 0; i < length; i++) {
        int32_t cell = (unsigned char)text[i] - 32 + (cursive ? 128 : 0);
        cell = cell < 0 || cell > 255 ? 0 : cell;
        float u0 = (float)(cell % 16) * 0.0625f, u1 = u0 + 0.0625f;
        float v0 = (float)(cell / 16) * 0.0625f, v1 = v0 + 0.0625f;
        float x0 = (float)i * scale[0] + position[0], x1 = (float)(i + 1) * scale[0] + position[0];
        float y1 = scale[1] + position[1];
        nmo_engine_mesh_vertex_init_t *v = &vertices[4 * i];
        v[0] = (nmo_engine_mesh_vertex_init_t){.position = {x0, position[1], 10.0f},
                                               .normal = {0.0f, 0.0f, -1.0f},
                                               .uv = {u0, v1}};
        v[1] = (nmo_engine_mesh_vertex_init_t){.position = {x0, y1, 10.0f},
                                               .normal = {0.0f, 0.0f, -1.0f},
                                               .uv = {u0, v0}};
        v[2] = (nmo_engine_mesh_vertex_init_t){.position = {x1, y1, 10.0f},
                                               .normal = {0.0f, 0.0f, -1.0f},
                                               .uv = {u1, v0}};
        v[3] = (nmo_engine_mesh_vertex_init_t){.position = {x1, position[1], 10.0f},
                                               .normal = {0.0f, 0.0f, -1.0f},
                                               .uv = {u1, v1}};
        const uint16_t k = (uint16_t)(4 * i);
        faces[2 * i] = (nmo_engine_mesh_face_init_t){.vertices = {k, (uint16_t)(k + 1), (uint16_t)(k + 3)},
                                                     .normal = {0.0f, 0.0f, -1.0f}};
        faces[2 * i + 1] = (nmo_engine_mesh_face_init_t){
            .vertices = {(uint16_t)(k + 1), (uint16_t)(k + 2), (uint16_t)(k + 3)},
            .normal = {0.0f, 0.0f, -1.0f}};
    }
    nmo_object_id_t mesh = nmo_engine_mesh_create(engine, "Mesh", vertices, 4 * length, faces, 2 * length,
                                                  false, false, false);
    nmo_free(scratch, vertices);
    nmo_free(scratch, faces);
    nmo_object_id_t entity = mesh != 0 ? nmo_engine_object_create(engine, NMO_CID_3DENTITY, "Ent", false) : 0;
    if (mesh != 0 && entity != 0) {
        if (material != 0) {
            nmo_engine_mesh_set_material(engine, mesh, 0, material);
        }
        nmo_engine_entity_select_mesh(engine, entity, mesh, false);
        const float identity[16] = {1.0f, 0.0f, 0.0f, 0.0f,
                                    0.0f, 1.0f, 0.0f, 0.0f,
                                    0.0f, 0.0f, 1.0f, 0.0f,
                                    0.0f, 0.0f, 0.0f, 1.0f};
        nmo_engine_set_entity_world_matrix(engine, entity, identity, false);
        nmo_engine_scene_add_created_object(engine, entity);
    }
    return NMO_ENGINE_BR_OK;
}

typedef struct sky_ring_settings {
    float radius, height, y;
    int32_t sides;
    uint32_t filtering, additional;
    bool square, top, bottom;
} sky_ring_settings_t;

static nmo_vector2_t sky_fan_uv(float x, float z)
{
    if (x == 0.0f && z == 0.0f) {
        return (nmo_vector2_t){0.0f, 0.0f};
    }
    double inv = 1.0 / sqrt((double)(z * z + x * x));
    return (nmo_vector2_t){(float)(inv * x) * 0.5f + 0.5f, (float)(inv * z * 0.5 + 0.5)};
}

static nmo_object_id_t create_sky_ring(nmo_engine_block_t *b, const sky_ring_settings_t *settings,
                                       int first_material)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    const int32_t sides = settings->sides;
    if (sides <= 0) {
        return 0;
    }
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
    nmo_allocator_t *scratch = nmo_engine_host_allocator(engine);
    nmo_engine_mesh_vertex_init_t *vertices = (nmo_engine_mesh_vertex_init_t *)nmo_alloc(
        scratch, (size_t)(sides * per_vertices) * sizeof(*vertices), _Alignof(nmo_engine_mesh_vertex_init_t));
    nmo_engine_mesh_face_init_t *faces = (nmo_engine_mesh_face_init_t *)nmo_alloc(
        scratch, (size_t)(sides * per_faces) * sizeof(*faces), _Alignof(nmo_engine_mesh_face_init_t));
    if (vertices == NULL || faces == NULL) {
        nmo_free(scratch, vertices);
        nmo_free(scratch, faces);
        return 0;
    }
    memset(vertices, 0, (size_t)(sides * per_vertices) * sizeof(*vertices));
    memset(faces, 0, (size_t)(sides * per_faces) * sizeof(*faces));
    float low = (float)(y - height * 0.5), high = (float)(height * 0.5 + y);
    for (int32_t s = 0; s < sides; s++) {
        double step = 6.2831855 / (double)sides;
        double a0 = (double)s * step, a1 = step * (double)(s + 1);
        float x0 = (float)(cos(a0) * radius), z0 = (float)(sin(a0) * radius);
        float x1 = (float)(cos(a1) * radius), z1 = (float)(sin(a1) * radius);
        nmo_engine_mesh_vertex_init_t *v = &vertices[s * per_vertices];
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
        vertices[i].color = filtering;
        vertices[i].specular = additional;
    }
    for (int32_t s = 0; s < sides; s++) {
        uint16_t base = (uint16_t)(s * per_vertices);
        nmo_engine_mesh_face_init_t *fc = &faces[s * per_faces];
        fc[0].vertices[0] = (uint16_t)(base + 2);
        fc[0].vertices[1] = base;
        fc[0].vertices[2] = (uint16_t)(base + 1);
        fc[1].vertices[0] = (uint16_t)(base + 2);
        fc[1].vertices[1] = (uint16_t)(base + 3);
        fc[1].vertices[2] = base;
        int32_t f = 2, at = 4;
        if (top) {
            fc[f].vertices[0] = (uint16_t)(base + at);
            fc[f].vertices[1] = (uint16_t)(base + at + 1);
            fc[f].vertices[2] = (uint16_t)(base + at + 2);
            f++;
            at += 3;
        }
        if (bottom) {
            fc[f].vertices[0] = (uint16_t)(base + at);
            fc[f].vertices[1] = (uint16_t)(base + at + 1);
            fc[f].vertices[2] = (uint16_t)(base + at + 2);
        }
    }
    nmo_object_id_t mesh = nmo_engine_mesh_create(engine, "TT_SkyAround_Mesh", vertices,
                                                  sides * per_vertices, faces, sides * per_faces,
                                                  true, true, true);
    nmo_free(scratch, vertices);
    nmo_free(scratch, faces);
    nmo_object_id_t entity =
        mesh != 0 ? nmo_engine_object_create(engine, NMO_CID_3DENTITY, "TT_SkyAround_Entity", false) : 0;
    if (entity == 0) {
        return 0;
    }
    for (int32_t s = 0; s < sides; s++) {
        int32_t f = s * per_faces;
        nmo_object_id_t side = nmo_engine_block_get_input_object(b, first_material + s);
        nmo_engine_mesh_set_face_material(engine, mesh, f, side);
        nmo_engine_mesh_set_face_material(engine, mesh, f + 1, side);
        f += 2;
        if (top) {
            nmo_engine_mesh_set_face_material(engine, mesh, f++,
                                              nmo_engine_block_get_input_object(b, sides + first_material));
        }
        if (bottom) {
            nmo_engine_mesh_set_face_material(
                engine, mesh, f, nmo_engine_block_get_input_object(b, sides + first_material + (top ? 1 : 0)));
        }
    }
    nmo_engine_scene_add_created_object(engine, entity);
    nmo_engine_object_set_visible(engine, entity, false);
    nmo_engine_entity_select_mesh(engine, entity, mesh, false);
    return entity;
}

static void position_sky_ring(nmo_engine_t *engine, nmo_object_id_t entity, nmo_object_id_t orientation_id)
{
    if (!nmo_engine_entity_exists(engine, entity)) return;
    nmo_engine_object_set_visible(engine, entity, true);
    nmo_matrix_t eye;
    nmo_engine_render_viewpoint(engine, &eye);
    nmo_matrix_t world;
    if (orientation_id == 0 || !nmo_engine_entity_world_matrix(engine, orientation_id, &world.m[0][0])) {
        memset(&world, 0, sizeof(world));
        world.m[0][0] = world.m[1][1] = world.m[2][2] = world.m[3][3] = 1.0f;
    }
    world.m[3][0] = eye.m[3][0];
    world.m[3][1] = eye.m[3][1];
    world.m[3][2] = eye.m[3][2];
    nmo_engine_set_entity_world_matrix(engine, entity, &world.m[0][0], false);
}

enum { SKY_STATE, SKY_SIDES, SKY_TOP, SKY_BOTTOM };
enum { SKY_ENTITY_SLOT = 17, SKY_ORIENTATION_SLOT = 18, SKY_STATE_WORDS = 19 };

/*
 * TT SkyAround: On makes a "TT_SkyAround_Entity" (hidden, in the level)
 * with a prelit "TT_SkyAround_Mesh": a ring of SideMaterials quads of Radius
 * round Y Position (square, or Sideface Height high), with top and bottom
 * fans when the settings say, its vertex colours the filtering colour and
 * its specular the additional one, each part in its material input; each
 * frame it is shown at the viewpoint, turned as Orientation Object (none:
 * the world's axes). Off hides it. Distortion and the blend inputs are not
 * used, as in the DLL.
 */
int tt_toolbox_sky_around(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
        float filter[4] = {1.0f, 1.0f, 1.0f, 0.5f};
        nmo_engine_block_get_input_value(b, 1, filter, sizeof(filter));
        uint32_t filtering = nmo_color_to_argb32_fixed(&(nmo_color_t){filter[0], filter[1], filter[2], filter[3]});
        nmo_engine_block_get_input_value(b, 2, filter, sizeof(filter));
        uint32_t additional = nmo_color_to_argb32_fixed(&(nmo_color_t){filter[0], filter[1], filter[2], filter[3]});
        nmo_object_id_t orientation = nmo_engine_block_get_input_object(b, 5);
        float radius = bb_input_float(b, 6, 70.0f);
        bool square = bb_input_int(b, 7, 1) != 0;
        float height = square ? 0.0f : bb_input_float(b, 8, 0.0f);
        float y = bb_input_float(b, 9, 0.0f);
        int32_t sides = bb_local_int(b, SKY_SIDES, 0);
        bool top = bb_local_int(b, SKY_TOP, 0) != 0, bottom = bb_local_int(b, SKY_BOTTOM, 0) != 0;
        const sky_ring_settings_t settings = {
            .radius = radius, .height = height, .y = y, .sides = sides, .filtering = filtering,
            .additional = additional, .square = square, .top = top, .bottom = bottom,
        };
        nmo_object_id_t entity = create_sky_ring(b, &settings, 10);
        if (entity == 0) return NMO_ENGINE_BR_GENERICERROR;
        uint32_t words[SKY_STATE_WORDS];
        memset(words, 0, sizeof(words));
        words[SKY_ENTITY_SLOT] = (uint32_t)entity;
        words[SKY_ORIENTATION_SLOT] = (uint32_t)orientation;
        nmo_engine_block_set_local_value(b, SKY_STATE, words, sizeof(words));
    }
    uint32_t words[SKY_STATE_WORDS];
    memset(words, 0, sizeof(words));
    nmo_engine_block_get_local_value(b, SKY_STATE, words, sizeof(words));
    nmo_object_id_t entity = (nmo_object_id_t)words[SKY_ENTITY_SLOT];
    if (toolbox_entity(b, entity) == 0) {
        return NMO_ENGINE_BR_GENERICERROR;
    }
    if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        nmo_engine_object_set_visible(engine, entity, false);
        return NMO_ENGINE_BR_OK;
    }
    position_sky_ring(engine, entity, (nmo_object_id_t)words[SKY_ORIENTATION_SLOT]);
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/* TT SkyAround's callback: its entity destroyed on reset (and delete, detach), the state cleared on
   load (and attach) */
int tt_toolbox_sky_around_callback(nmo_engine_block_t *b, uint32_t message)
{
    uint32_t words[SKY_STATE_WORDS];
    memset(words, 0, sizeof(words));
    if (message == NMO_ENGINE_MSG_LOAD) {
        nmo_engine_block_set_local_value(b, SKY_STATE, words, sizeof(words));
    } else if (message == NMO_ENGINE_MSG_RESET) {
        nmo_engine_block_get_local_value(b, SKY_STATE, words, sizeof(words));
        nmo_object_id_t entity = (nmo_object_id_t)words[SKY_ENTITY_SLOT];
        if (entity != 0) {
            nmo_engine_destroy_object(nmo_engine_block_engine(b), entity);
        }
        words[SKY_ENTITY_SLOT] = 0;
        nmo_engine_block_set_local_value(b, SKY_STATE, words, sizeof(words));
    }
    return NMO_ENGINE_BR_OK;
}

/*
 * TT_FontCoordinatesToDataArray: a new array named ArrayName, in the scene,
 * with a float column of each of ustart, vstart, uwidth, uprewidth,
 * upostwidth and vwidth and a row for each character of Font but the last
 * (0 to 254), in FontCoordinates. A font not made gives no rows (the DLL
 * reads through a null font).
 */
int tt_toolbox_font_coordinates_to_data_array(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    const char *name = bb_input_c_string(b, 0);
    int32_t font_index = bb_input_int(b, 1, 0);
    static const char *const columns[6] = {"ustart", "vstart", "uwidth",
                                           "uprewidth", "upostwidth", "vwidth"};
    nmo_object_id_t array =
        nmo_engine_object_create(engine, NMO_CID_DATAARRAY, name != NULL ? name : "", false);
    if (array != 0) {
        for (int32_t c = 0; c < 6; c++) {
            nmo_engine_array_insert_column(engine, array, -1, CKARRAYTYPE_FLOAT, NMO_GUID(0u, 0u));
            nmo_engine_array_set_column_name(engine, array, c, columns[c]);
        }
        nmo_engine_scene_add_created_object(engine, array);
        nmo_allocator_t *scratch = nmo_engine_host_allocator(engine);
        float (*glyphs)[6] = (float (*)[6])nmo_alloc(scratch, 256u * sizeof(*glyphs), _Alignof(float));
        if (glyphs != NULL && nmo_engine_font_glyph_coordinates(engine, font_index, glyphs)) {
            for (int32_t row = 0; row < 255; row++) {
                nmo_engine_array_insert_row(engine, array, -1, NULL);
                for (int32_t c = 0; c < 6; c++) {
                    nmo_engine_cell_t cell = {.type = CKARRAYTYPE_FLOAT};
                    memcpy(&cell.value, &glyphs[row][c], sizeof(float));
                    nmo_engine_array_set_cell(engine, array, row, c, &cell);
                }
            }
        }
        nmo_free(scratch, glyphs);
    }
    nmo_engine_block_set_output_value(b, 0, &array, sizeof(array));
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}
