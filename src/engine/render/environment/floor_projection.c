/** @file floor_projection.c Deferred floor shadows and projection of their receivers. */

#include "environment_internal.h"
#include "../../kernel/graph/block_util.h"
#include "object/nmo_object_enum_defs.h"

#include <string.h>

static scene_floor_shadow_t *floor_shadow(scene_effects_t *effects, int32_t node)
{
    for (size_t i = 0; effects != NULL && i < effects->floor_shadows.count; i++) {
        if (NMO_ARRAY_DATA(scene_floor_shadow_t, &effects->floor_shadows)[i].node == node) {
            return &NMO_ARRAY_DATA(scene_floor_shadow_t, &effects->floor_shadows)[i];
        }
    }
    return NULL;
}

void nmo_engine_block_clear_rendered_floor_shadow(nmo_engine_block_t *block)
{
    nmo_engine_t *engine = block->engine;
    scene_floor_shadow_t *shadow = floor_shadow(eng_scene_effects(engine), block->node);
    if (shadow != NULL) {
        eng_floor_shadow_remove(engine, &shadow->floor);
        shadow->floor.floor_count = 0;
        shadow->node = -1;
        shadow->frame = 0;
    }
}

bool nmo_engine_block_create_rendered_floor_shadow(nmo_engine_block_t *block, const char *material_name)
{
    nmo_engine_t *engine = block->engine;
    scene_effects_t *effects = eng_scene_effects(engine);
    if (effects == NULL) {
        return false;
    }
    nmo_engine_block_clear_rendered_floor_shadow(block);
    nmo_object_id_t id = eng_floor_shadow_material(engine, material_name);
    scene_floor_shadow_t *shadow = floor_shadow(effects, -1);
    if (id == 0 || (shadow == NULL && !NMO_ARRAY_PUSH(&effects->floor_shadows, engine->world_allocator, shadow))) {
        return false;
    }
    *shadow = (scene_floor_shadow_t){.node = block->node, .floor.material = id};
    return true;
}

void nmo_engine_block_request_floor_shadow(nmo_engine_block_t *block, nmo_object_id_t target,
    nmo_engine_floor_shadow_inputs_t inputs)
{
    nmo_engine_t *engine = block->engine;
    scene_floor_shadow_t *shadow = floor_shadow(eng_scene_effects(engine), block->node);
    if (shadow != NULL) {
        shadow->entity = target;
        shadow->frame = engine->frame + 1;
        shadow->inputs = inputs;
    }
}

static void update_floor_shadow(nmo_engine_t *engine, scene_floor_shadow_t *shadow)
{
    nmo_engine_block_t handle = {engine, shadow->node};
    int32_t entity = eng_entity_index(engine, shadow->entity);
    if (entity < 0 || eng_material(engine, shadow->floor.material) == NULL) {
        return;
    }
    eng_material_set_texture(engine, shadow->floor.material,
        nmo_engine_block_get_input_object(&handle, shadow->inputs.texture));
    eng_floor_shadow_place(engine, &shadow->floor, shadow->entity,
        get_in_float(&handle, shadow->inputs.zoom, 2.0f),
        get_in_float(&handle, shadow->inputs.max_height, 100.0f));
}

void eng_scene_update_floor_shadows(nmo_engine_t *engine, scene_effects_t *effects)
{
    for (size_t i = 0; i < effects->floor_shadows.count; i++) {
        scene_floor_shadow_t *shadow = &NMO_ARRAY_DATA(scene_floor_shadow_t, &effects->floor_shadows)[i];
        if (shadow->node >= 0 && shadow->frame == engine->frame) {
            update_floor_shadow(engine, shadow);
        }
    }
}

#define REAL_SHADOW_FLOORS 16

/* RealShadowFloor: a floor under the object, and the shadow's corners in its space */
typedef struct real_shadow_floor {
    nmo_object_id_t id;
    eng_vector_t min, max;
} real_shadow_floor_t;

/* RealShadowStruct (its Data local), with the frame its temporary callback is for */
struct nmo_engine_floor_projection {
    nmo_object_id_t material;
    nmo_object_id_t texture; /* -1 at first */
    real_shadow_floor_t floor[REAL_SHADOW_FLOORS];
    int32_t floor_count;
    bool made;
    uint64_t pending; /* the engine frame + 1 of its pre render callback; 0 for none */
};

static eng_mesh_handle_t *projected_floor_mesh(nmo_engine_t *engine, nmo_object_id_t floor)
{
    nmo_object_id_t mesh = eng_entity_index(engine, floor) >= 0 ? nmo_engine_entity_mesh_id(engine, floor) : 0;
    return mesh != 0 ? eng_mesh_handle(engine, mesh) : NULL;
}

static void projected_shadow_off_floor(nmo_engine_t *engine, nmo_object_id_t material, nmo_object_id_t floor)
{
    eng_mesh_handle_t *mesh = projected_floor_mesh(engine, floor);
    int32_t channel = mesh != NULL ? eng_mesh_channel(mesh, material) : -1;
    if (channel >= 0) {
        eng_mesh_remove_channel(engine, mesh, channel);
        mesh->version = eng_mesh_next_version(engine);
    }
}

static void real_shadow_project(const eng_vector_t *light, const eng_vector_t *pos, float ox, float oz, float y,
                                eng_vector_t *out)
{
    float y1 = light->y - y, y2 = light->y - pos->y;
    out->x = (pos->x - light->x + ox) * y1 / y2 + light->x;
    out->z = (pos->z - light->z + oz) * y1 / y2 + light->z;
    out->y = y;
}

static bool real_shadow_inside(const eng_vector_t *v, const eng_vector_t *min, const eng_vector_t *max)
{
    return v->x > min->x && v->x < max->x && v->z > min->z && v->z < max->z;
}

static void collect_projected_floors(nmo_engine_block_t *block, nmo_engine_floor_projection_t *projection,
    int32_t entity, const nmo_engine_floor_projection_view_t *view, nmo_engine_floor_projection_point_fn publish)
{
    nmo_engine_t *engine = block->engine;
    eng_vector_t light = view->light_offset;
    eng_vector_t pos = eng_entity_position(engine, entity, -1);
    light = (eng_vector_t){pos.x + light.x, pos.y + light.y, pos.z + light.z};
    float radius = eng_entity_radius(engine, entity);
    float hx = view->size.x * radius, hz = radius * view->size.y;
    const float offsets[4][2] = {{hx, hz}, {-hx, hz}, {-hx, -hz}, {hx, -hz}};
    int32_t count = 0;
    int32_t type = eng_floor_attribute(engine);
    eng_attr_iter_t it = eng_attr_iter_init(engine);
    for (const eng_attribute_t *attribute; type >= 0 && (attribute = eng_attr_iter_next(&it)) != NULL;) {
        int32_t floor = attribute->type == type ? eng_entity_index(engine, attribute->object) : -1;
        if (floor < 0 || eng_entity_at(engine, floor)->destroyed || !nmo_engine_object_is_visible(engine, attribute->object) ||
            eng_entity_all_outside_frustum(engine, floor)) {
            continue;
        }
        eng_vector_t vmax = {1000.0f, 0.0f, 1000.0f}, vmin = {-1000.0f, 0.0f, -1000.0f};
        eng_vector_t floor_position = eng_entity_position(engine, floor, -1);
        eng_vector_t box_min, box_max;
        eng_entity_world_box(engine, floor, &box_min, &box_max);
        if (!(light.y > 0.0f && pos.y > box_min.y)) {
            continue;
        }
        bool under = false;
        float y = 0.0f;
        eng_vector_t point;
        eng_ray_hit_t hit;
        memset(&hit, 0, sizeof(hit));
        if (eng_entity_ray_intersection(engine, floor, &light, &pos, &hit) > 0) {
            eng_vector_transform(&point, &eng_entity_at(engine, floor)->world, &hit.point);
            y = point.y;
        } else {
            y = floor_position.y;
            real_shadow_project(&light, &pos, 0.0f, 0.0f, y, &point);
        }
        publish(block, 0, &point);
        under = real_shadow_inside(&point, &box_min, &box_max);
        for (int j = 0; j < 4; j++) {
            real_shadow_project(&light, &pos, offsets[j][0], offsets[j][1], y, &point);
            publish(block, j + 1, &point);
            under = under || real_shadow_inside(&point, &box_min, &box_max);
            vmax.x = point.x < vmax.x ? point.x : vmax.x;
            vmin.x = point.x > vmin.x ? point.x : vmin.x;
            vmax.z = point.z < vmax.z ? point.z : vmax.z;
            vmin.z = point.z > vmin.z ? point.z : vmin.z;
        }
        if (under && count < REAL_SHADOW_FLOORS) {
            real_shadow_floor_t *f = &projection->floor[count++];
            eng_entity_inverse_transform(engine, floor, &f->max, &vmax, -1);
            eng_entity_inverse_transform(engine, floor, &f->min, &vmin, -1);
            f->id = attribute->object;
        }
    }
    projection->floor_count = count;
}

void nmo_engine_block_project_floor_shadow(nmo_engine_block_t *block,
    nmo_engine_floor_projection_t *projection, nmo_object_id_t target,
    nmo_engine_floor_projection_previous_t previous, const nmo_engine_floor_projection_view_t *view,
    nmo_engine_floor_projection_point_fn publish)
{
    nmo_engine_t *engine = block->engine;
    int32_t entity = eng_entity_index(engine, target);
    if (entity < 0) {
        return;
    }
    collect_projected_floors(block, projection, entity, view, publish);
    if (previous.first_floor != 0) {
        bool kept = false;
        for (int32_t f = 0; f < projection->floor_count && !kept; f++) {
            kept = previous.first_floor == projection->floor[f].id;
        }
        if (!kept) {
            nmo_engine_floor_projection_clear_first(engine, previous);
        }
    }
    nmo_object_id_t mat = previous.material;
    for (int32_t a = 0; mat != 0 && a < projection->floor_count; a++) {
        const real_shadow_floor_t *f = &projection->floor[a];
        eng_mesh_handle_t *mesh = projected_floor_mesh(engine, f->id);
        nmo_engine_mesh_t desc;
        if (mesh == NULL || !nmo_engine_mesh(engine, mesh->mesh, &desc)) {
            continue;
        }
        int32_t channel = eng_mesh_channel(mesh, mat);
        if (channel < 0) {
            channel = eng_mesh_add_channel(engine, mesh, mat);
            if (channel < 0) {
                continue;
            }
            eng_mesh_channel_set_blend(engine, mesh, channel, view->source_blend, view->dest_blend);
        }
        float *uvs = desc.vertex_count > 0 ? eng_mesh_channel_uvs_mut(engine, mesh, channel) : NULL;
        for (int32_t v = 0; uvs != NULL && v < desc.vertex_count; v++) {
            const nmo_vector_t *p = &mesh->vertices[v].position;
            uvs[2 * v] = (p->x - f->max.x) / (f->min.x - f->max.x);
            uvs[2 * v + 1] = (p->z - f->max.z) / (f->min.z - f->max.z);
        }
        mesh->version = eng_mesh_next_version(engine);
    }
}

nmo_engine_floor_projection_t *nmo_engine_block_floor_projection(nmo_engine_block_t *block)
{
    return nmo_engine_block_state(block, sizeof(nmo_engine_floor_projection_t));
}

nmo_engine_floor_projection_t *nmo_engine_block_prepare_floor_projection(nmo_engine_block_t *block,
    const char *material_name, nmo_engine_floor_projection_draw_fn draw, bool reset)
{
    if (draw == NULL) {
        return NULL;
    }
    nmo_engine_floor_projection_t *projection = nmo_engine_block_floor_projection(block);
    if (projection == NULL || (!reset && projection->made)) {
        return projection;
    }
    nmo_engine_t *engine = block->engine;
    memset(projection, 0, sizeof(*projection));
    projection->material = eng_floor_shadow_material(engine, material_name);
    projection->texture = (nmo_object_id_t)-1;
    projection->made = true;
    scene_effects_t *effects = eng_scene_effects(engine);
    if (effects == NULL) {
        return projection;
    }
    for (size_t i = 0; i < effects->floor_projections.count; i++) {
        if (NMO_ARRAY_DATA(scene_floor_projection_callback_t, &effects->floor_projections)[i].node == block->node) {
            return projection;
        }
    }
    scene_floor_projection_callback_t *slot = NULL;
    if (NMO_ARRAY_PUSH(&effects->floor_projections, engine->world_allocator, slot)) {
        *slot = (scene_floor_projection_callback_t){block->node, draw};
    }
    return projection;
}

void nmo_engine_block_request_floor_projection(nmo_engine_block_t *block,
    nmo_engine_floor_projection_t *projection, bool enabled)
{
    projection->pending = enabled ? block->engine->frame + 1 : 0;
}

void eng_scene_update_floor_projections(nmo_engine_t *engine, scene_effects_t *effects)
{
    for (size_t i = 0; i < effects->floor_projections.count; i++) {
        const scene_floor_projection_callback_t callback = NMO_ARRAY_DATA(scene_floor_projection_callback_t, &effects->floor_projections)[i];
        nmo_engine_block_t handle = {engine, callback.node};
        nmo_engine_floor_projection_t *projection = nmo_engine_block_floor_projection(&handle);
        if (projection != NULL && projection->pending == engine->frame) {
            projection->pending = 0;
            callback.draw(&handle);
        }
    }
}

void nmo_engine_floor_projection_clear(nmo_engine_t *engine, nmo_engine_floor_projection_t *projection)
{
    if (eng_material(engine, projection->material) == NULL) {
        return;
    }
    for (int32_t i = 0; i < projection->floor_count; i++) {
        projected_shadow_off_floor(engine, projection->material, projection->floor[i].id);
    }
}

nmo_engine_floor_projection_previous_t nmo_engine_floor_projection_previous(nmo_engine_t *engine,
    const nmo_engine_floor_projection_t *projection)
{
    return (nmo_engine_floor_projection_previous_t){
        .material = eng_material(engine, projection->material) != NULL ? projection->material : 0,
        .first_floor = projection->floor_count > 0 ? projection->floor[0].id : 0,
    };
}

void nmo_engine_floor_projection_clear_first(nmo_engine_t *engine,
    nmo_engine_floor_projection_previous_t previous)
{
    if (previous.material != 0 && previous.first_floor != 0) {
        projected_shadow_off_floor(engine, previous.material, previous.first_floor);
    }
}

void nmo_engine_floor_projection_set_texture(nmo_engine_t *engine,
    nmo_engine_floor_projection_t *projection, nmo_object_id_t texture)
{
    if (texture != projection->texture) {
        projection->texture = texture;
        nmo_engine_material_assign_texture(engine, projection->material, texture);
    }
}
