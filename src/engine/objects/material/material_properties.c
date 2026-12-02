/** @file material_properties.c Runtime material property updates (nmo_engine_material.h). */

#include "../../engine_internal.h"
#include "material.h"

#include "engine/sdk/nmo_engine_material.h"


bool nmo_engine_material_prepare(nmo_engine_t *engine, nmo_object_id_t id)
{
    return engine != NULL && eng_material(engine, id) != NULL;
}

void nmo_engine_material_set_property(nmo_engine_t *engine, nmo_object_id_t id,
                                      nmo_engine_material_property_t property, int32_t value)
{
    nmo_material_state_t *desc = engine != NULL ? eng_material_mut(engine, id) : NULL;
    if (desc == NULL) return;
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
    nmo_material_state_t *desc = engine != NULL && color != NULL ? eng_material_mut(engine, id) : NULL;
    if (desc == NULL) return;
    nmo_color_t *dest;
    switch (channel) {
    case NMO_ENGINE_MATERIAL_DIFFUSE:
        dest = &desc->diffuse;
        break;
    case NMO_ENGINE_MATERIAL_AMBIENT:
        dest = &desc->ambient;
        break;
    case NMO_ENGINE_MATERIAL_SPECULAR:
        dest = &desc->specular;
        break;
    case NMO_ENGINE_MATERIAL_EMISSIVE:
        dest = &desc->emissive;
        break;
    default:
        return;
    }
    *dest = (nmo_color_t){color->r, color->g, color->b, keep_alpha ? dest->a : color->a};
}

void nmo_engine_material_set_power(nmo_engine_t *engine, nmo_object_id_t id, float power)
{
    nmo_material_state_t *material = engine != NULL ? eng_material_mut(engine, id) : NULL;
    if (material != NULL) material->power = power;
}

bool nmo_engine_material_effect_port(const nmo_engine_t *engine, int32_t effect,
                                     nmo_engine_material_effect_port_t *out_port)
{
    const eng_effect_port_t *port = engine != NULL ? eng_material_effect_port(engine, effect) : NULL;
    if (port == NULL) return false;
    if (out_port != NULL) {
        out_port->type = port->type;
        out_port->name = port->name;
    }
    return true;
}

bool nmo_engine_material_set_texgen(nmo_engine_t *engine, nmo_object_id_t material,
                                    int32_t generation, nmo_object_id_t referential)
{
    return engine != NULL && eng_material_set_texgen(engine, material, generation, referential);
}
