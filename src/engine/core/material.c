/** @file material.c Runtime material property updates. */

#include "../engine_internal.h"

#include "engine/nmo_engine_material.h"

#include <string.h>

bool nmo_engine_material_prepare(nmo_engine_t *engine, nmo_object_id_t id)
{
    return engine != NULL && eng_material(engine, id) != NULL;
}

void nmo_engine_material_set_property(nmo_engine_t *engine, nmo_object_id_t id,
                                      nmo_engine_material_property_t property, int32_t value)
{
    eng_material_t *material = engine != NULL ? eng_material(engine, id) : NULL;
    if (material == NULL) return;
    nmo_engine_material_t *desc = &material->desc;
    switch (property) {
    case NMO_ENGINE_MATERIAL_ALPHA_TEST:
        desc->alpha_test = value != 0;
        break;
    case NMO_ENGINE_MATERIAL_ALPHA_FUNC:
        desc->alpha_func = value;
        break;
    case NMO_ENGINE_MATERIAL_ALPHA_REF:
        desc->alpha_ref = (uint8_t)value;
        break;
    case NMO_ENGINE_MATERIAL_ALPHA_BLEND:
        desc->alpha_blend = value != 0;
        break;
    case NMO_ENGINE_MATERIAL_SOURCE_BLEND:
        desc->source_blend = value;
        break;
    case NMO_ENGINE_MATERIAL_DEST_BLEND:
        desc->dest_blend = value;
        break;
    case NMO_ENGINE_MATERIAL_TEXTURE_BLEND:
        desc->texture_blend = value;
        break;
    case NMO_ENGINE_MATERIAL_ADDRESS_MODE:
        desc->address_mode = value;
        break;
    case NMO_ENGINE_MATERIAL_Z_WRITE:
        desc->z_write = value != 0;
        break;
    case NMO_ENGINE_MATERIAL_Z_FUNC:
        desc->z_func = value;
        break;
    case NMO_ENGINE_MATERIAL_TWO_SIDED:
        desc->two_sided = value != 0;
        break;
    case NMO_ENGINE_MATERIAL_FILL_MODE:
        desc->fill_mode = value;
        break;
    case NMO_ENGINE_MATERIAL_SHADE_MODE:
        desc->shade_mode = value;
        break;
    case NMO_ENGINE_MATERIAL_MAG_FILTER:
        desc->mag_filter = value;
        break;
    case NMO_ENGINE_MATERIAL_MIN_FILTER:
        desc->min_filter = value;
        break;
    }
}

void nmo_engine_material_set_color(nmo_engine_t *engine, nmo_object_id_t id,
                                   nmo_engine_material_color_t channel, const nmo_color_t *color,
                                   bool keep_alpha)
{
    eng_material_t *material = engine != NULL ? eng_material(engine, id) : NULL;
    if (material == NULL || color == NULL) return;
    nmo_engine_material_t *desc = &material->desc;
    float *dest;
    switch (channel) {
    case NMO_ENGINE_MATERIAL_DIFFUSE:
        dest = desc->diffuse;
        break;
    case NMO_ENGINE_MATERIAL_AMBIENT:
        dest = desc->ambient;
        break;
    case NMO_ENGINE_MATERIAL_SPECULAR:
        dest = desc->specular;
        break;
    case NMO_ENGINE_MATERIAL_EMISSIVE:
        dest = desc->emissive;
        break;
    default:
        return;
    }
    const float rgba[] = {color->r, color->g, color->b, keep_alpha ? dest[3] : color->a};
    memcpy(dest, rgba, sizeof(rgba));
}

void nmo_engine_material_set_power(nmo_engine_t *engine, nmo_object_id_t id, float power)
{
    eng_material_t *material = engine != NULL ? eng_material(engine, id) : NULL;
    if (material != NULL) material->desc.power = power;
}
