/**
 * @file light.c
 * @brief Live light settings, target attachments and render frame lights.
 */

#include "../engine_internal.h"
#include "engine/nmo_engine_light.h"

#include "object/builtin/nmo_light_schemas.h"
#include "object/builtin/nmo_targetlight_schemas.h"
#include "object/nmo_object_enum_defs.h"
#include "type/nmo_object_guids.h"

#include <string.h>

eng_light_t *eng_light(nmo_engine_t *engine, nmo_object_id_t id)
{
    int32_t at = eng_map_get(&engine->render.light_map, id);
    if (at >= 0) {
        return &engine->render.lights.data[at];
    }
    const nmo_light_state_t *state =
        (const nmo_light_state_t *)eng_object_typed_state(engine, id, CKPGUID_LIGHT);
    if (state == NULL) {
        return NULL;
    }
    eng_light_t *light = NULL;
    if (!ENG_RUNTIME_PUSH(engine, engine->render.lights, light)) {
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
        (const nmo_targetlight_state_t *)eng_object_typed_state(engine, id, CKPGUID_TARGETLIGHT);
    if (target != NULL && target->has_target) {
        light->target = eng_object_ref(engine, id, &target->target);
    }
    if (!eng_map_put(&engine->render.light_map, id, (int32_t)engine->render.lights.count - 1)) {
        engine->render.lights.count--;
        return NULL;
    }
    return light;
}

bool eng_set_light_target(nmo_engine_t *engine, nmo_object_id_t id, nmo_object_id_t target)
{
    if (eng_object_typed_state(engine, id, CKPGUID_TARGETLIGHT) == NULL) {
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
    engine->render.frame_lights.count = 0;
    for (size_t i = 0; i < engine->entities.count; i++) {
        const eng_entity_t *entity = &engine->entities.data[i];
        if (entity->destroyed || !eng_in_scene(engine, entity->id)) {
            continue;
        }
        const nmo_light_state_t *state =
            (const nmo_light_state_t *)eng_object_typed_state(engine, entity->id, CKPGUID_LIGHT);
        eng_light_t *light = state != NULL ? eng_light(engine, entity->id) : NULL;
        nmo_engine_light_t *out = NULL;
        if (light == NULL || !light->active || !ENG_RUNTIME_PUSH(engine, engine->render.frame_lights, out)) {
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
