#include "../block_util.h"
#include "3dtransfo.h"

#include "engine/nmo_engine_render.h"

#include <string.h>

typedef struct billboard_surface {
    bool mesh, face_mode, triangle;
    nmo_object_id_t texture;
    nmo_vector_t normal, up, positions[3];
    nmo_vector2_t uvs[3];
} billboard_surface_t;

static billboard_surface_t surface(nmo_engine_t *engine, nmo_object_id_t id, int32_t face)
{
    billboard_surface_t result = {.normal = {0,0,1}, .up = {0,1,0}};
    nmo_object_id_t mesh_id = nmo_engine_entity_mesh_id(engine, id);
    nmo_engine_mesh_t mesh = {0};
    result.mesh = mesh_id != 0 && nmo_engine_mesh(engine, mesh_id, &mesh);
    result.face_mode = result.mesh && face >= 0;
    if (result.face_mode) {
        if (face >= mesh.face_count || mesh.indices == NULL || mesh.vertices == NULL) return result;
        for (int i = 0; i < 3; i++) {
            uint16_t vertex = mesh.indices[(size_t)face*3+(size_t)i];
            if (vertex >= mesh.vertex_count) return result;
            const nmo_vertex_t *v = &mesh.vertices[vertex]; result.positions[i] = (nmo_vector_t){v->position.x,v->position.y,v->position.z}; result.uvs[i] = v->uv;
        }
        result.triangle = true;
        nmo_vector_t a = {result.positions[1].x-result.positions[0].x,result.positions[1].y-result.positions[0].y,result.positions[1].z-result.positions[0].z};
        nmo_vector_t b = {result.positions[2].x-result.positions[0].x,result.positions[2].y-result.positions[0].y,result.positions[2].z-result.positions[0].z};
        result.normal = nmo_vector_cross(&a,&b); nmo_vector_normalize(&result.normal);
        if (mesh.faces != NULL) result.texture = nmo_engine_material_texture(engine,nmo_engine_mesh_material(engine,mesh_id,(int32_t)mesh.faces[face].material_group_idx));
        if (result.texture != 0) {
            float u10 = result.uvs[1].x-result.uvs[0].x, u20 = result.uvs[2].x-result.uvs[0].x;
            float v10 = result.uvs[1].y-result.uvs[0].y, v20 = result.uvs[2].y-result.uvs[0].y, divisor = v10*u20-v20*u10;
            result.up = (nmo_vector_t){(u20*a.x-u10*b.x)/divisor,(u20*a.y-u10*b.y)/divisor,(u20*a.z-u10*b.z)/divisor}; nmo_vector_normalize(&result.up);
            result.up = (nmo_vector_t){-result.up.x,-result.up.y,-result.up.z};
        } else {
            result.up = (nmo_vector_t){-a.x,-a.y,-a.z}; nmo_vector_normalize(&result.up);
        }
    } else {
        nmo_vector2_t size;
        nmo_object_id_t material;
        if (nmo_engine_sprite3d_get(engine, id, &size, &material)) {
            result.texture = nmo_engine_material_texture(engine, material);
            float x = size.x * 0.5f, y = size.y * 0.5f;
            result.positions[0] = (nmo_vector_t){-x,-y,0}; result.positions[1] = (nmo_vector_t){-x,y,0}; result.positions[2] = (nmo_vector_t){x,y,0};
            result.uvs[0] = (nmo_vector2_t){0,1}; result.uvs[1] = (nmo_vector2_t){0,0}; result.uvs[2] = (nmo_vector2_t){1,0}; result.triangle = !result.mesh;
        }
    }
    return result;
}

static float texture_height(nmo_engine_t *engine, nmo_object_id_t id)
{
    int32_t height = 0;
    nmo_engine_texture_dimensions(engine, id, NULL, &height);
    return (float)height;
}

static float projected_size(nmo_engine_t *engine, nmo_object_id_t entity,
                            const billboard_surface_t *s)
{
    float values[16] = {0};
    nmo_engine_entity_world_matrix(engine, entity, values);
    nmo_matrix_t matrix;
    memcpy(matrix.m, values, sizeof(values));
    nmo_vector_t world[3], screens[3];
    for (int i = 0; i < 3; ++i) {
        nmo_vector_transform_point(&world[i], &matrix, &s->positions[i]);
    }
    nmo_engine_render_project(engine, world, screens, 3);
    float min = screens[0].y, max = min, minv = s->uvs[0].y, maxv = minv;
    for (int i = 1; i < 3; i++) {
        if (screens[i].y < min) { min = screens[i].y; minv = s->uvs[i].y; }
        else if (screens[i].y > max) { max = screens[i].y; maxv = s->uvs[i].y; }
    }
    return (max-min)/(maxv-minv);
}

static int bb_billboard(nmo_engine_block_t *block)
{
    bb_deactivate_input(block, 0);
    bb_activate_output(block, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(block);
    nmo_object_id_t target = nmo_engine_block_target(block);
    nmo_engine_entity_handle_t entity;
    if (!nmo_engine_entity_handle(engine, target, &entity)) return NMO_ENGINE_BR_OWNERERROR;

    int32_t face = bb_input_int(block, 0, -1);
    float factor = bb_input_float(block, 3, 1.0f);
    billboard_surface_t s = surface(engine, target, face);
    if (!s.face_mode) {
        float normal[3], up[3];
        bb_input_vector(block, 1, 0, 0, 1, normal);
        bb_input_vector(block, 2, 0, 1, 0, up);
        s.normal = (nmo_vector_t){normal[0], normal[1], normal[2]};
        s.up = (nmo_vector_t){up[0], up[1], up[2]};
    }
    nmo_matrix_t matrix;
    if (!nmo_engine_entity_billboard_matrix(engine, target, &s.normal, &s.up, &matrix)) {
        return NMO_ENGINE_BR_OWNERERROR;
    }
    bool apply = bb_input_int(block, 4, 1) != 0;
    if (apply) {
        float values[16];
        memcpy(values, matrix.m, sizeof(values));
        nmo_engine_block_set_entity_matrix(block, target, values, false, false);
    }
    if (s.texture != 0 && factor > 0 && s.triangle) {
        float old_size = projected_size(engine, target, &s);
        float desired_size = factor * texture_height(engine, s.texture);
        if (bb_input_int(block, 5, 0) == 0) {
            nmo_matrix_t eye, inverse;
            nmo_engine_render_viewpoint(engine, &eye);
            nmo_matrix_identity(&inverse);
            nmo_matrix_inverse_affine(&inverse, &eye);
            float origin[3] = {0};
            nmo_engine_block_entity_position(block, target, 0, origin);
            nmo_vector_t world = {origin[0], origin[1], origin[2]}, position;
            nmo_vector_transform_point(&position, &inverse, &world);
            position.z *= old_size / desired_size;
            nmo_vector_transform_point(&world, &eye, &position);
            if (apply) {
                const float xyz[3] = {world.x, world.y, world.z};
                nmo_engine_block_set_entity_position(block, target, 0, xyz, false);
            }
            memcpy(matrix.m[3], &world, sizeof(world));
        } else if (!s.mesh) {
            nmo_vector2_t size;
            if (nmo_engine_sprite3d_get(engine, target, &size, NULL)) {
                nmo_engine_sprite3d_set_size(engine, target, (nmo_vector2_t){
                    size.x * desired_size / old_size, size.y * desired_size / old_size});
            }
        }
    }
    if (!apply) nmo_engine_block_set_output_value(block, 0, matrix.m, sizeof(matrix.m));
    return NMO_ENGINE_BR_OK;
}

nmo_status_t bb_virtools_register_billboard(nmo_engine_t *engine)
{
    static const nmo_engine_block_desc_t block = {NMO_GUID_INIT(0x641822b0,0x15aa42d7),"Billboard",bb_billboard,NULL,NULL};
    return bb_register_blocks(engine, &block, 1);
}
