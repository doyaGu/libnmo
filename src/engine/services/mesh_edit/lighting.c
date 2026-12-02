/** @file mesh_lighting.c Baking scene lights into runtime mesh colors. */

#include "mesh_edit.h"
#include "../../objects/material/material.h"
#include "../../render/lighting/lighting.h"
#include "engine/sdk/nmo_engine_mesh_edit.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"

#include <math.h>
#include <string.h>

/* VxPreparedLight: a light as the vertices of the entity see it */
typedef struct mm_light {
    int32_t type;
    eng_vector_t position;  /* in the entity's space (a parallel light's normalized) */
    eng_vector_t direction; /* toward the light, in the entity's space */
    eng_vector_t halfway;
    float range, inv_range;
    float r, g, b;
    float att[3];
    float falloff, cosphi, costheta, inv_theta_minus_phi;
    bool specular;
} mm_light_t;

static float mm_dot(const eng_vector_t *a, const eng_vector_t *b)
{
    return a->x * b->x + a->y * b->y + a->z * b->z;
}

/* LightingEngine::LitVertex: the lights' diffuse and specular on a vertex */
static void lit_vertex(const mm_light_t *lights, size_t count, float power, const eng_vector_t *pos,
                       const eng_vector_t *normal, float diffuse[3], float specular[3])
{
    diffuse[0] = diffuse[1] = diffuse[2] = specular[0] = specular[1] = specular[2] = 0.0f;
    for (size_t l = 0; l < count; l++) {
        const mm_light_t *light = &lights[l];
        float attspot = 1.0f, factor = 0.0f;
        eng_vector_t direction = {light->position.x - pos->x, light->position.y - pos->y,
                                  light->position.z - pos->z};
        float att = nmo_vector_magnitude(&direction);
        switch (light->type) {
        case VX_LIGHTPOINT:
            if (att < light->range) {
                direction.x /= att, direction.y /= att, direction.z /= att;
                att = (light->range - att) * light->inv_range;
                att = light->att[0] + light->att[1] * att + light->att[2] * att * att;
                factor = att * mm_dot(normal, &direction);
            }
            break;
        case VX_LIGHTSPOT:
            if (att < light->range) {
                direction.x /= att, direction.y /= att, direction.z /= att;
                float rho = mm_dot(&direction, &light->direction);
                if (rho <= light->cosphi) {
                    attspot = 0.0f;
                } else {
                    float spot = 1.0f;
                    if (rho <= light->costheta) {
                        spot = (rho - light->cosphi) * light->inv_theta_minus_phi;
                        if (light->falloff != 1.0f) {
                            spot = (float)pow((double)spot, (double)light->falloff);
                        }
                    }
                    att = (light->range - att) * light->inv_range;
                    attspot = (light->att[0] + light->att[1] * att + light->att[2] * att * att) * spot;
                    factor = attspot * mm_dot(normal, &direction);
                }
            }
            break;
        case VX_LIGHTDIREC:
            factor = mm_dot(normal, &light->direction);
            break;
        case VX_LIGHTPARA:
            factor = mm_dot(normal, &light->position);
            break;
        default:
            break;
        }
        if (factor > 0.0f) {
            diffuse[0] += light->r * factor, diffuse[1] += light->g * factor, diffuse[2] += light->b * factor;
        }
        if (light->specular && power != 0.0f) {
            float s = mm_dot(normal, &light->halfway);
            if (s > 0.0f && attspot > 0.0f) {
                if (power != 1.0f) {
                    s = (float)pow((double)s, (double)power);
                }
                s *= attspot;
                specular[0] += light->r * s, specular[1] += light->g * s, specular[2] += light->b * s;
            }
        }
    }
}

static float clamp01(float v)
{
    return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
}

bool nmo_engine_mesh_bake_lighting(nmo_engine_t *engine, nmo_object_id_t entity, nmo_object_id_t mesh,
                                   bool with_specular)
{
    if (engine == NULL) {
        return false;
    }
    int32_t index = eng_entity_index(engine, entity);
    eng_mesh_handle_t *copy =
        index >= 0 && eng_mesh_edit_state(engine, mesh) != NULL ? eng_mesh_handle(engine, mesh) : NULL;
    if (copy == NULL) {
        return false;
    }
    int32_t camera = eng_entity_index(engine, eng_render_camera(engine));
    eng_vector_t camera_position =
        camera >= 0 ? eng_entity_position(engine, camera, -1) : (eng_vector_t){0.0f, 0.0f, 0.0f};
    eng_vector_t center;
    float radius = 0.0f;
    eng_mesh_sphere(engine, mesh, &center, &radius);
    nmo_object_id_t *ids = NULL;
    size_t total = nmo_world_collect(engine->world, &(nmo_world_query_desc_t){.class_id = NMO_CID_TARGETLIGHT}, &ids);
    mm_light_t *lights =
        total > 0 ? (mm_light_t *)eng_storage_calloc(engine->host_allocator, total, sizeof(mm_light_t)) : NULL;
    size_t count = 0;
    eng_vector_t entity_position = eng_entity_position(engine, index, -1);
    for (size_t i = 0; lights != NULL && i < total; i++) {
        const nmo_light_state_t *light = eng_light(engine, ids[i]);
        int32_t at = eng_entity_index(engine, ids[i]);
        if (light == NULL || at < 0 || !eng_in_scene(engine, ids[i]) ||
            !(eng_object_visibility(engine, ids[i]) & CK_OBJECT_VISIBLE)) {
            continue;
        }
        eng_vector_t world = eng_entity_position(engine, at, -1);
        if (light->light_data.type == VX_LIGHTSPOT || light->light_data.type == VX_LIGHTPOINT) {
            eng_vector_t apart = {entity_position.x - world.x, entity_position.y - world.y,
                                  entity_position.z - world.z};
            if (light->light_data.range < nmo_vector_magnitude(&apart) - radius) {
                continue;
            }
        }
        mm_light_t *prepared = &lights[count++];
        prepared->type = light->light_data.type;
        prepared->position = eng_entity_position(engine, at, index);
        if (light->light_data.type == VX_LIGHTPARA) {
            eng_vector_normalize(&prepared->position);
        }
        if (light->light_data.type == VX_LIGHTPOINT) {
            prepared->direction = prepared->position;
        } else {
            const eng_matrix_t *m = &eng_entity_at(engine, at)->world;
            eng_vector_t z = {m->m[2][0], m->m[2][1], m->m[2][2]};
            eng_entity_transform_vector(engine, index, &prepared->direction, &z, -1, true);
            eng_vector_normalize(&prepared->direction);
            prepared->direction =
                (eng_vector_t){-prepared->direction.x, -prepared->direction.y, -prepared->direction.z};
        }
        prepared->att[0] = light->light_data.attenuation0;
        prepared->att[1] = light->light_data.attenuation1;
        prepared->att[2] = light->light_data.attenuation2;
        prepared->range = light->light_data.range;
        prepared->inv_range = 1.0f / light->light_data.range;
        prepared->r = light->light_data.diffuse.r, prepared->g = light->light_data.diffuse.g,
        prepared->b = light->light_data.diffuse.b;
        if (light->light_data.type == VX_LIGHTSPOT) {
            prepared->falloff = light->light_data.falloff;
            prepared->cosphi = cosf(light->light_data.outer_spot_cone * 0.5f);
            prepared->costheta = cosf(light->light_data.inner_spot_cone * 0.5f);
            prepared->inv_theta_minus_phi = 1.0f / (prepared->costheta - prepared->cosphi);
        }
        prepared->specular = with_specular && eng_light_specular(light);
        if (prepared->specular) {
            eng_vector_t eye = camera_position;
            eng_vector_normalize(&eye);
            prepared->halfway = (eng_vector_t){eye.x + prepared->direction.x, eye.y + prepared->direction.y,
                                               eye.z + prepared->direction.z};
            eng_vector_normalize(&prepared->halfway);
        }
    }
    nmo_free(engine->host_allocator, ids);
    nmo_engine_mesh_t shape;
    uint32_t *colors = eng_mesh_colors_mut(engine, copy);
    uint32_t vertices = eng_mesh_edit_vertex_count(engine, mesh);
    bool *done =
        vertices > 0 ? (bool *)eng_storage_alloc(engine->host_allocator, vertices * sizeof(bool)) : NULL;
    if (colors != NULL && done != NULL && nmo_engine_mesh(engine, mesh, &shape)) {
        float ambient[4] = {(float)((eng_render_ambient_light(engine) >> 16) & 0xFFu) / 255.0f,
                            (float)((eng_render_ambient_light(engine) >> 8) & 0xFFu) / 255.0f,
                            (float)(eng_render_ambient_light(engine) & 0xFFu) / 255.0f, 1.0f};
        for (int32_t g = 0; g < shape.material_count; g++) {
            nmo_object_id_t material_id = nmo_engine_mesh_material(engine, mesh, g);
            nmo_engine_material_t desc;
            if (material_id == 0 || !nmo_engine_material(engine, material_id, &desc)) {
                continue;
            }
            const nmo_engine_material_t *m = &desc;
            float base[3];
            for (int c = 0; c < 3; c++) {
                base[c] = m->ambient[c] * ambient[c] + m->emissive[c];
            }
            memset(done, 0, vertices * sizeof(bool));
            for (int32_t f = 0; f < shape.face_count; f++) {
                uint32_t group = shape.faces != NULL ? shape.faces[f].material_group_idx : 0;
                if (nmo_engine_mesh_material(engine, mesh, (int32_t)group) != material_id) {
                    continue;
                }
                for (int k = 0; k < 3; k++) {
                    uint16_t v = shape.indices[3 * f + k];
                    if (v >= vertices || done[v]) {
                        continue;
                    }
                    eng_vector_t p = copy->vertices[v].position;
                    eng_vector_t n = {copy->vertices[v].normal.x, copy->vertices[v].normal.y,
                                      copy->vertices[v].normal.z};
                    float diffuse[3], specular[3];
                    lit_vertex(lights, count, m->power, &p, &n, diffuse, specular);
                    float color[4];
                    for (int c = 0; c < 3; c++) {
                        color[c] =
                            clamp01(base[c] + m->diffuse[c] * diffuse[c] + m->specular[c] * specular[c]);
                    }
                    color[3] = clamp01(m->diffuse[3]);
                    const nmo_color_t rgba = {color[0], color[1], color[2], color[3]};
                    colors[v] = nmo_color_to_argb32_truncated(&rgba);
                    done[v] = true;
                }
            }
        }
    }
    eng_storage_free(engine->host_allocator, done);
    eng_storage_free(engine->host_allocator, lights);
    if (!eng_mesh_prelit(engine, mesh)) {
        eng_mesh_set_lit_mode(engine, mesh, 0);
    }
    copy->version = eng_mesh_next_version(engine);
    return true;
}
