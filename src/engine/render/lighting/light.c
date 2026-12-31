/**
 * @file light.c
 * @brief Lights as the world keeps them (the CKLight layer blocks change), target attachments
 *        and render frame lights.
 */

#include "../../engine_internal.h"
#include "lighting.h"
#include "object/nmo_class_ids.h"
#include "engine/sdk/nmo_engine_light.h"

#include "object/builtin/nmo_light_schemas.h"
#include "object/builtin/nmo_targetlight_schemas.h"
#include "object/nmo_object_enum_defs.h"
#include "object/nmo_statesave_ids.h"
#include "type/nmo_object_guids.h"

#include <string.h>

_Static_assert(sizeof(VXLIGHT_TYPE) == sizeof(int32_t), "a light's type is written as an int32");

typedef struct eng_lights {
    nmo_array_t /* nmo_engine_light_t */ frame_lights;
} eng_lights_t;

static inline eng_lights_t *lights_state(const nmo_engine_t *engine)
{
    return (eng_lights_t *)eng_manager_slot_state(engine, ENG_MANAGER_SLOT_LIGHTS);
}

const nmo_light_state_t *eng_light(const nmo_engine_t *engine, nmo_object_id_t id)
{
    return nmo_world_get(engine->world, id, NMO_CID_LIGHT);
}

nmo_object_id_t eng_light_target(const nmo_engine_t *engine, nmo_object_id_t id)
{
    const nmo_targetlight_state_t *light = nmo_world_get(engine->world, id, NMO_CID_TARGETLIGHT);
    return light != NULL && light->has_target ? nmo_world_ref(engine->world, id, &light->target) : 0;
}

/* The target the world stores for target light `id` */
static void store_target(nmo_engine_t *engine, nmo_object_id_t id, nmo_object_id_t target)
{
    nmo_targetlight_state_t *light = eng_world_layer_mut(engine->world, id, NMO_CID_TARGETLIGHT);
    if (light == NULL) return;
    nmo_ref_t ref = nmo_ref_from_id(0);
    light->has_target = target != 0 && nmo_world_ref_to(engine->world, id, target, &ref);
    light->target = light->has_target ? ref : nmo_ref_from_id(0);
}

bool eng_set_light_target(nmo_engine_t *engine, nmo_object_id_t id, nmo_object_id_t target)
{
    if (nmo_world_get(engine->world, id, NMO_CID_TARGETLIGHT) == NULL) {
        return false;
    }
    if (target == id) {
        return true;
    }
    nmo_object_id_t current = eng_light_target(engine, id);
    int32_t old = current != 0 ? eng_entity_index(engine, current) : -1;
    if (old >= 0) {
        uint32_t *flags = &eng_entity_at(engine, old)->entity_flags;
        *flags = (*flags & ~(uint32_t)CK_3DENTITY_TARGETLIGHT) | CK_3DENTITY_FRAME;
    }
    int32_t index = target != 0 ? eng_entity_index(engine, target) : -1;
    if (index >= 0) {
        uint32_t *flags = &eng_entity_at(engine, index)->entity_flags;
        *flags = (*flags | CK_3DENTITY_TARGETLIGHT) & ~(uint32_t)CK_3DENTITY_FRAME;
    }
    store_target(engine, id, index >= 0 ? target : 0);
    return true;
}

bool nmo_engine_light_get(nmo_engine_t *engine, nmo_object_id_t id, nmo_engine_light_settings_t *out)
{
    const nmo_light_state_t *light = engine != NULL ? eng_light(engine, id) : NULL;
    if (light == NULL) return false;
    if (out != NULL) {
        const nmo_light_data_t *data = &light->light_data;
        *out = (nmo_engine_light_settings_t){
            .color = {data->diffuse.r, data->diffuse.g, data->diffuse.b, data->diffuse.a},
            .attenuation = {data->attenuation0, data->attenuation1, data->attenuation2},
            .range = data->range,
            .inner_cone = data->inner_spot_cone,
            .outer_cone = data->outer_spot_cone,
            .falloff = data->falloff,
            .type = (int32_t)data->type,
            .specular = eng_light_specular(light),
            .target = eng_light_target(engine, id),
        };
    }
    return true;
}

bool nmo_engine_light_write(nmo_engine_t *engine, nmo_object_id_t id,
    nmo_engine_light_property_t property, const void *value, size_t size)
{
    if (engine == NULL || (size != 0 && value == NULL)) return false;
    nmo_light_state_t *light = eng_world_layer_mut(engine->world, id, NMO_CID_LIGHT);
    if (light == NULL) return false;
    nmo_light_data_t *data = &light->light_data;

    void *destination;
    size_t capacity = sizeof(float);
    switch (property) {
    case NMO_ENGINE_LIGHT_COLOR:
        destination = &data->diffuse;
        capacity = sizeof(data->diffuse);
        break;
    case NMO_ENGINE_LIGHT_CONSTANT_ATTENUATION: destination = &data->attenuation0; break;
    case NMO_ENGINE_LIGHT_LINEAR_ATTENUATION: destination = &data->attenuation1; break;
    case NMO_ENGINE_LIGHT_QUADRATIC_ATTENUATION: destination = &data->attenuation2; break;
    case NMO_ENGINE_LIGHT_RANGE: destination = &data->range; break;
    case NMO_ENGINE_LIGHT_INNER_CONE: destination = &data->inner_spot_cone; break;
    case NMO_ENGINE_LIGHT_OUTER_CONE: destination = &data->outer_spot_cone; break;
    case NMO_ENGINE_LIGHT_FALLOFF: destination = &data->falloff; break;
    case NMO_ENGINE_LIGHT_TYPE:
        destination = &data->type;
        capacity = sizeof(data->type);
        break;
    case NMO_ENGINE_LIGHT_SPECULAR: {
        int32_t flag = eng_light_specular(light) ? 1 : 0;
        if (size != 0) memcpy(&flag, value, size < sizeof(flag) ? size : sizeof(flag));
        light->flags = flag != 0 ? light->flags | NMO_LIGHT_FLAG_SPECULAR
                                 : light->flags & ~NMO_LIGHT_FLAG_SPECULAR;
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
    eng_lights_t *lights = lights_state(engine);
    if (lights == NULL) return;
    lights->frame_lights.count = 0;
    for (size_t i = 0; i < eng_entity_count(engine); i++) {
        const eng_entity_t *entity = eng_entity_at(engine, i);
        if (entity->destroyed || !eng_in_scene(engine, entity->id) ||
            eng_hidden_by_parent(engine, entity) ||
            (eng_object_flags(engine, entity->id) & OBJECT_VISIBLE) == 0) {
            continue;
        }
        const nmo_light_state_t *light = eng_light(engine, entity->id);
        nmo_engine_light_t *out = NULL;
        if (light == NULL || !eng_light_active(light) ||
            !NMO_ARRAY_PUSH(&lights->frame_lights, engine->world_allocator, out)) {
            continue;
        }
        entity = eng_entity_at(engine, i);
        const nmo_light_data_t *data = &light->light_data;
        out->id = entity->id;
        out->type = (int32_t)data->type;
        float power = light->has_light_power_chunk ? light->light_power : 1.0f;
        out->color[0] = data->diffuse.r * power;
        out->color[1] = data->diffuse.g * power;
        out->color[2] = data->diffuse.b * power;
        out->color[3] = data->diffuse.a;
        for (int c = 0; c < 3; c++) {
            out->position[c] = entity->world.m[3][c];
            out->direction[c] = entity->world.m[2][c];
        }
        out->range = data->range;
        out->attenuation[0] = data->attenuation0;
        out->attenuation[1] = data->attenuation1;
        out->attenuation[2] = data->attenuation2;
        out->inner_cone = data->inner_spot_cone;
        out->outer_cone = data->outer_spot_cone;
        out->falloff = data->falloff;
        out->specular = eng_light_specular(light);
    }
}

/* A light's state in a saved object state (an initial condition), with a target light's target */
typedef struct light_saved {
    float color[4];
    bool active;
    int32_t type;          /* VXLIGHT_TYPE */
    float range;
    float attenuation[3];  /* constant, linear, quadratic */
    float hot_spot;        /* the inner cone (InnerSpotCone) */
    float fall_off;        /* the outer cone (OuterSpotCone) */
    float fall_off_shape;  /* Falloff */
    bool specular;
    nmo_object_id_t target; /* CKTargetLight's; 0 for none */
} light_saved_t;

static void save_light(const nmo_light_state_t *light, light_saved_t *saved)
{
    const nmo_light_data_t *data = &light->light_data;
    saved->color[0] = data->diffuse.r;
    saved->color[1] = data->diffuse.g;
    saved->color[2] = data->diffuse.b;
    saved->color[3] = data->diffuse.a;
    saved->active = eng_light_active(light);
    saved->type = (int32_t)data->type;
    saved->range = data->range;
    saved->attenuation[0] = data->attenuation0;
    saved->attenuation[1] = data->attenuation1;
    saved->attenuation[2] = data->attenuation2;
    saved->hot_spot = data->inner_spot_cone;
    saved->fall_off = data->outer_spot_cone;
    saved->fall_off_shape = data->falloff;
    saved->specular = eng_light_specular(light);
}

static nmo_status_t light_capture(nmo_engine_t *engine, nmo_object_id_t id, void *data)
{
    const nmo_light_state_t *light = eng_light(engine, id);
    if (light == NULL) return NMO_ERR_NOT_FOUND;
    light_saved_t *saved = data;
    memset(saved, 0, sizeof(*saved));
    save_light(light, saved);
    saved->target = eng_light_target(engine, id);
    return NMO_OK;
}

static nmo_status_t light_read(nmo_engine_t *engine, const eng_state_source_t *source, void *data)
{
    const nmo_light_state_t *light = eng_state_source_ancestor(engine, source, CKPGUID_LIGHT);
    if (light == NULL || !light->has_light_data_chunk) return NMO_ERR_NOT_FOUND;
    light_saved_t *saved = data;
    save_light(light, saved);
    const nmo_targetlight_state_t *target_light =
        eng_state_source_ancestor(engine, source, CKPGUID_TARGETLIGHT);
    if (target_light != NULL && target_light->has_target) {
        saved->target = eng_state_source_ref(source, &target_light->target);
    }
    return NMO_OK;
}

static void light_apply(nmo_engine_t *engine, nmo_object_id_t id, const void *data)
{
    const light_saved_t *saved = data;
    nmo_light_state_t *light = eng_world_layer_mut(engine->world, id, NMO_CID_LIGHT);
    if (light == NULL) return;
    nmo_light_data_t *out = &light->light_data;
    out->diffuse = (nmo_color_t){saved->color[0], saved->color[1], saved->color[2], saved->color[3]};
    out->type = (VXLIGHT_TYPE)saved->type;
    out->range = saved->range;
    out->attenuation0 = saved->attenuation[0];
    out->attenuation1 = saved->attenuation[1];
    out->attenuation2 = saved->attenuation[2];
    out->inner_spot_cone = saved->hot_spot;
    out->outer_spot_cone = saved->fall_off;
    out->falloff = saved->fall_off_shape;
    uint32_t flags = light->flags & ~(NMO_LIGHT_FLAG_ACTIVE | NMO_LIGHT_FLAG_SPECULAR);
    light->flags = flags | (saved->active ? NMO_LIGHT_FLAG_ACTIVE : 0u) |
                   (saved->specular ? NMO_LIGHT_FLAG_SPECULAR : 0u);
    store_target(engine, id, 0);
    eng_set_light_target(engine, id, saved->target); /* the saved target, with its flags */
}

/* The copy's state is the original's (the world copied it); its target is the original's
   target's copy when the copy options take it, else the original's */
static void light_remap_dependencies(nmo_engine_t *engine, nmo_object_id_t original,
                                     nmo_object_id_t copy, const eng_copy_t *set)
{
    if (eng_light(engine, original) == NULL || eng_light(engine, copy) == NULL) return;
    nmo_object_id_t target = eng_copy_remap(set, eng_light_target(engine, original),
                                            (eng_copy_class_dependencies(set, NMO_CID_TARGETLIGHT) & 1u) != 0);
    eng_set_light_target(engine, copy, target);
}

static nmo_status_t light_export_ic(
    const nmo_engine_t *engine,
    nmo_object_id_t id,
    nmo_class_id_t class_id,
    const void *data,
    void *dst_state,
    uint32_t *io_save_flags,
    const eng_export_context_t *ctx)
{
    const light_saved_t *saved = (const light_saved_t *)data;
    nmo_light_state_t *light = (nmo_light_state_t *)dst_state;
    const nmo_light_state_t *live = eng_light(engine, id);
    if (live != NULL) {
        light->light_power = live->light_power;
        light->has_light_power_chunk = live->has_light_power_chunk;
    }
    nmo_light_data_t *out = &light->light_data;
    out->diffuse = (nmo_color_t){
        saved->color[0], saved->color[1], saved->color[2], saved->color[3],
    };
    out->type = (VXLIGHT_TYPE)saved->type;
    out->range = saved->range;
    out->attenuation0 = saved->attenuation[0];
    out->attenuation1 = saved->attenuation[1];
    out->attenuation2 = saved->attenuation[2];
    out->inner_spot_cone = saved->hot_spot;
    out->outer_spot_cone = saved->fall_off;
    out->falloff = saved->fall_off_shape;
    light->flags = (saved->active ? NMO_LIGHT_FLAG_ACTIVE : 0u) |
                   (saved->specular ? NMO_LIGHT_FLAG_SPECULAR : 0u);
    light->has_light_data_chunk = 1u;
    *io_save_flags |= CK_STATESAVE_LIGHTONLY;

    if (eng_is_child_class(engine, class_id, NMO_CID_TARGETLIGHT)) {
        nmo_targetlight_state_t *tlight = (nmo_targetlight_state_t *)dst_state;
        nmo_object_id_t mapped = saved->target != 0u
            ? ctx->map_id(ctx->user, saved->target)
            : NMO_OBJECT_ID_NONE;
        tlight->target = nmo_ref_from_id(mapped);
        tlight->has_target = 1u;
        *io_save_flags |= CK_STATESAVE_TLIGHTONLY;
    }
    return NMO_OK;
}

static void light_export_dependencies(
    const nmo_engine_t *engine,
    nmo_object_id_t id,
    nmo_class_id_t class_id,
    const eng_export_dep_collector_t *deps)
{
    if (!eng_is_child_class(engine, class_id, NMO_CID_TARGETLIGHT) ||
        (deps->class_mask(deps->user, NMO_CID_TARGETLIGHT) & 1u) == 0u) {
        return;
    }
    deps->add_id(deps->user, eng_light_target(engine, id));
}

const eng_object_kind_t eng_light_kind = {
    .name = "light",
    .class_id = NMO_CID_LIGHT,
    .saved_size = sizeof(light_saved_t),
    .capture = light_capture,
    .read = light_read,
    .apply = light_apply,
    .remap_dependencies = light_remap_dependencies,
    .export_ic = light_export_ic,
    .export_dependencies = light_export_dependencies,
};

static void free_lights(nmo_engine_t *engine, void *manager_state)
{
    (void)engine;
    eng_lights_t *lights = (eng_lights_t *)manager_state;
    if (lights != NULL) {
        nmo_array_dispose(&lights->frame_lights);
    }
}

#ifdef NMO_COW_ENABLED
/* Visit the CKLight layer, including derived target lights. Its entity
 * prefix and target relationships are separate, world-local state. */
static void visit_lights(const nmo_engine_t *engine, const void *state, eng_transfer_visitor_t *v)
{
    (void)state;
    nmo_world_iter_t it;
    nmo_world_query_begin(engine->world,
        &(nmo_world_query_desc_t){.class_id = NMO_CID_LIGHT, .derived = true}, &it);
    while (nmo_world_query_next(&it)) {
        for (uint32_t i = 0; i < it.count; ++i) {
            const nmo_light_state_t *light = eng_light(engine, it.ids[i]);
            if (!light) continue;
            ENG_TRANSFER(v, light->light_data);
            ENG_TRANSFER(v, light->flags);
            ENG_TRANSFER(v, light->light_power);
        }
    }
}
#endif

const eng_manager_desc_t eng_lights_desc = {
#ifdef NMO_COW_ENABLED
    .visit_transfer = visit_lights,
#endif
    .name = "lights",
    .state_size = sizeof(eng_lights_t),
    .slot = ENG_MANAGER_SLOT_LIGHTS,
    .destroy = free_lights,
};

const nmo_engine_light_t *eng_frame_lights_list(const nmo_engine_t *engine, size_t *count)
{
    const eng_lights_t *lights = lights_state(engine);
    if (lights == NULL) {
        *count = 0;
        return NULL;
    }
    *count = lights->frame_lights.count;
    return lights->frame_lights.data;
}
