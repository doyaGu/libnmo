/**
 * @file light.c
 * @brief Live light settings, target attachments and render frame lights.
 */

#include "../../engine_internal.h"
#include "object/nmo_class_ids.h"
#include "engine/nmo_engine_light.h"

#include "object/builtin/nmo_light_schemas.h"
#include "object/builtin/nmo_targetlight_schemas.h"
#include "object/nmo_object_enum_defs.h"
#include "type/nmo_object_guids.h"

#include <string.h>

eng_light_t *eng_light(nmo_engine_t *engine, nmo_object_id_t id)
{
    int32_t at = eng_map_get(&engine->lights.light_map, id);
    if (at >= 0) {
        return &engine->lights.lights.data[at];
    }
    const nmo_light_state_t *state =
        (const nmo_light_state_t *)nmo_world_get(engine->world, id, NMO_CID_LIGHT);
    if (state == NULL) {
        return NULL;
    }
    eng_light_t *light = NULL;
    if (!ENG_RUNTIME_PUSH(engine, engine->lights.lights, light)) {
        return NULL;
    }
    memset(light, 0, sizeof(*light));
    light->id = id;
    light->color[0] = state->light_data.diffuse.r;
    light->color[1] = state->light_data.diffuse.g;
    light->color[2] = state->light_data.diffuse.b;
    light->color[3] = state->light_data.diffuse.a;
    light->active = (state->flags & NMO_LIGHT_FLAG_ACTIVE) != 0;
    light->type = (int32_t)state->light_data.type;
    light->range = state->light_data.range;
    light->attenuation[0] = state->light_data.attenuation0;
    light->attenuation[1] = state->light_data.attenuation1;
    light->attenuation[2] = state->light_data.attenuation2;
    light->hot_spot = state->light_data.inner_spot_cone;
    light->fall_off = state->light_data.outer_spot_cone;
    light->fall_off_shape = state->light_data.falloff;
    light->specular = (state->flags & NMO_LIGHT_FLAG_SPECULAR) != 0;
    const nmo_targetlight_state_t *target =
        (const nmo_targetlight_state_t *)nmo_world_get(engine->world, id, NMO_CID_TARGETLIGHT);
    if (target != NULL && target->has_target) {
        light->target = nmo_world_ref(engine->world, id, &target->target);
    }
    if (!eng_map_put(&engine->lights.light_map, id, (int32_t)engine->lights.lights.count - 1)) {
        engine->lights.lights.count--;
        return NULL;
    }
    return light;
}

bool eng_set_light_target(nmo_engine_t *engine, nmo_object_id_t id, nmo_object_id_t target)
{
    if (nmo_world_get(engine->world, id, NMO_CID_TARGETLIGHT) == NULL) {
        return false;
    }
    eng_light_t *light = eng_light(engine, id);
    if (light == NULL || target == id) {
        return light != NULL;
    }
    int32_t old = light->target != 0 ? eng_entity_index(engine, light->target) : -1;
    if (old >= 0) {
        uint32_t *flags = &engine->entities.data[old].entity_flags;
        *flags = (*flags & ~(uint32_t)CK_3DENTITY_TARGETLIGHT) | CK_3DENTITY_FRAME;
    }
    int32_t index = target != 0 ? eng_entity_index(engine, target) : -1;
    if (index >= 0) {
        uint32_t *flags = &engine->entities.data[index].entity_flags;
        *flags = (*flags | CK_3DENTITY_TARGETLIGHT) & ~(uint32_t)CK_3DENTITY_FRAME;
        light->target = target;
    } else {
        light->target = 0;
    }
    return true;
}

bool nmo_engine_light_get(nmo_engine_t *engine, nmo_object_id_t id, nmo_engine_light_settings_t *out)
{
    const eng_light_t *light = engine != NULL ? eng_light(engine, id) : NULL;
    if (light == NULL) return false;
    if (out != NULL) {
        *out = (nmo_engine_light_settings_t){
            .color = {light->color[0], light->color[1], light->color[2], light->color[3]},
            .attenuation = {light->attenuation[0], light->attenuation[1], light->attenuation[2]},
            .range = light->range,
            .inner_cone = light->hot_spot,
            .outer_cone = light->fall_off,
            .falloff = light->fall_off_shape,
            .type = light->type,
            .specular = light->specular,
            .target = light->target,
        };
    }
    return true;
}

bool nmo_engine_light_write(nmo_engine_t *engine, nmo_object_id_t id,
    nmo_engine_light_property_t property, const void *value, size_t size)
{
    if (engine == NULL || (size != 0 && value == NULL)) return false;
    eng_light_t *light = eng_light(engine, id);
    if (light == NULL) return false;

    void *destination;
    size_t capacity = sizeof(float);
    switch (property) {
    case NMO_ENGINE_LIGHT_COLOR:
        destination = light->color;
        capacity = sizeof(light->color);
        break;
    case NMO_ENGINE_LIGHT_CONSTANT_ATTENUATION: destination = &light->attenuation[0]; break;
    case NMO_ENGINE_LIGHT_LINEAR_ATTENUATION: destination = &light->attenuation[1]; break;
    case NMO_ENGINE_LIGHT_QUADRATIC_ATTENUATION: destination = &light->attenuation[2]; break;
    case NMO_ENGINE_LIGHT_RANGE: destination = &light->range; break;
    case NMO_ENGINE_LIGHT_INNER_CONE: destination = &light->hot_spot; break;
    case NMO_ENGINE_LIGHT_OUTER_CONE: destination = &light->fall_off; break;
    case NMO_ENGINE_LIGHT_FALLOFF: destination = &light->fall_off_shape; break;
    case NMO_ENGINE_LIGHT_TYPE:
        destination = &light->type;
        capacity = sizeof(light->type);
        break;
    case NMO_ENGINE_LIGHT_SPECULAR: {
        int32_t flag = light->specular ? 1 : 0;
        if (size != 0) memcpy(&flag, value, size < sizeof(flag) ? size : sizeof(flag));
        light->specular = flag != 0;
        return true;
    }
    default: return false;
    }
    if (size != 0) memcpy(destination, value, size < capacity ? size : capacity);
    return true;
}

bool nmo_engine_light_set_target(nmo_engine_t *engine, nmo_object_id_t id, nmo_object_id_t target)
{
    return engine != NULL && eng_set_light_target(engine, id, target);
}

void eng_frame_lights(nmo_engine_t *engine)
{
    engine->lights.frame_lights.count = 0;
    for (size_t i = 0; i < engine->entities.count; i++) {
        const eng_entity_t *entity = &engine->entities.data[i];
        if (entity->destroyed || !eng_in_scene(engine, entity->id) ||
            eng_hidden_by_parent(engine, entity) ||
            (eng_object_flags(engine, entity->id) & OBJECT_VISIBLE) == 0) {
            continue;
        }
        const nmo_light_state_t *state =
            (const nmo_light_state_t *)nmo_world_get(engine->world, entity->id, NMO_CID_LIGHT);
        eng_light_t *light = state != NULL ? eng_light(engine, entity->id) : NULL;
        nmo_engine_light_t *out = NULL;
        if (light == NULL || !light->active || !ENG_RUNTIME_PUSH(engine, engine->lights.frame_lights, out)) {
            continue;
        }
        entity = &engine->entities.data[i];
        out->id = entity->id;
        out->type = light->type;
        float power = state->has_light_power_chunk ? state->light_power : 1.0f;
        for (int c = 0; c < 3; c++) {
            out->color[c] = light->color[c] * power;
        }
        out->color[3] = light->color[3];
        for (int c = 0; c < 3; c++) {
            out->position[c] = entity->world.m[3][c];
            out->direction[c] = entity->world.m[2][c];
        }
        out->range = light->range;
        memcpy(out->attenuation, light->attenuation, sizeof(out->attenuation));
        out->inner_cone = light->hot_spot;
        out->outer_cone = light->fall_off;
        out->falloff = light->fall_off_shape;
        out->specular = light->specular;
    }
}

/* A light's run time state in a saved object state, with a target light's target */
static nmo_status_t light_capture(nmo_engine_t *engine, nmo_object_id_t id, void *saved)
{
    const eng_light_t *light = eng_light(engine, id);
    if (light == NULL) return NMO_ERR_NOT_FOUND;
    *(eng_light_t *)saved = *light;
    return NMO_OK;
}

static nmo_status_t light_read(nmo_engine_t *engine, const eng_state_source_t *source, void *saved)
{
    const nmo_light_state_t *light = eng_state_source_ancestor(engine, source, CKPGUID_LIGHT);
    if (light == NULL || !light->has_light_data_chunk) return NMO_ERR_NOT_FOUND;
    eng_light_t *l = saved;
    l->id = source->id;
    l->color[0] = light->light_data.diffuse.r;
    l->color[1] = light->light_data.diffuse.g;
    l->color[2] = light->light_data.diffuse.b;
    l->color[3] = light->light_data.diffuse.a;
    l->active = (light->flags & NMO_LIGHT_FLAG_ACTIVE) != 0;
    l->type = (int32_t)light->light_data.type;
    l->range = light->light_data.range;
    l->attenuation[0] = light->light_data.attenuation0;
    l->attenuation[1] = light->light_data.attenuation1;
    l->attenuation[2] = light->light_data.attenuation2;
    l->hot_spot = light->light_data.inner_spot_cone;
    l->fall_off = light->light_data.outer_spot_cone;
    l->fall_off_shape = light->light_data.falloff;
    l->specular = (light->flags & NMO_LIGHT_FLAG_SPECULAR) != 0;
    const nmo_targetlight_state_t *target_light =
        eng_state_source_ancestor(engine, source, CKPGUID_TARGETLIGHT);
    if (target_light != NULL && target_light->has_target) {
        l->target = eng_state_source_ref(source, &target_light->target);
    }
    return NMO_OK;
}

static void light_apply(nmo_engine_t *engine, nmo_object_id_t id, const void *data)
{
    const eng_light_t *saved = data;
    eng_light_t *light = eng_light(engine, id);
    if (light == NULL) return;
    *light = *saved;
    light->target = 0;
    eng_set_light_target(engine, id, saved->target); /* the saved target, with its flags */
}

static void light_remap_dependencies(nmo_engine_t *engine, nmo_object_id_t original,
                                     nmo_object_id_t copy, const eng_copy_t *set)
{
    const eng_light_t *light = eng_light(engine, original);
    if (light == NULL) return;
    eng_light_t state = *light;
    eng_light_t *dest = eng_light(engine, copy);
    if (dest == NULL) return;
    state.id = copy;
    nmo_object_id_t target = eng_copy_remap(set, state.target,
                                            (eng_copy_class_dependencies(set, NMO_CID_TARGETLIGHT) & 1u) != 0);
    state.target = dest->target;
    *dest = state;
    eng_set_light_target(engine, copy, target);
}

const eng_object_kind_t eng_light_kind = {
    .name = "light",
    .class_id = NMO_CID_LIGHT,
    .saved_size = sizeof(eng_light_t),
    .capture = light_capture,
    .read = light_read,
    .apply = light_apply,
    .remap_dependencies = light_remap_dependencies,
};

static void lights_init(nmo_engine_t *engine, void *manager_state)
{
    (void)manager_state;
    engine->lights.light_map.allocator = engine->region_storage;
}

static void free_lights(nmo_engine_t *engine, void *manager_state)
{
    (void)manager_state;
    eng_storage_free(engine->region_storage, engine->lights.lights.data);
    eng_map_release(&engine->lights.light_map);
    eng_storage_free(engine->region_storage, engine->lights.frame_lights.data);
}

const eng_manager_desc_t eng_lights_desc = {
    .name = "lights",
    .init = lights_init,
    .destroy = free_lights,
};

const nmo_engine_light_t *eng_frame_lights_list(const nmo_engine_t *engine, size_t *count)
{
    *count = engine->lights.frame_lights.count;
    return engine->lights.frame_lights.data;
}
