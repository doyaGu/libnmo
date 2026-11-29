/** @file material_properties.c Runtime material property updates (nmo_engine_material.h). */

#include "../../engine_internal.h"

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

int nmo_engine_block_edit_material_effect(nmo_engine_block_t *b, int32_t effect, uint32_t position)
{
    const eng_effect_port_t *port = eng_material_effect_port(b->engine, effect);
    if (port == NULL) return NMO_ENGINE_BR_PARAMETERERROR;
    if (nmo_guid_is_null(port->type)) {
        eng_block_remove_parameter(b, ENG_PARAM_INPUT, position);
        return NMO_ENGINE_BR_OK;
    }
    bool ok = nmo_engine_block_input_parameter_count(b) > (int)position
        ? eng_block_retype_input_chain(b, position, port->type, port->name)
        : eng_block_append_parameter(b, ENG_PARAM_INPUT, port->type, port->name);
    return ok ? NMO_ENGINE_BR_OK : NMO_ENGINE_BR_GENERICERROR;
}

void nmo_engine_block_apply_material_effect(nmo_engine_block_t *b, nmo_object_id_t target, int effect_input, int effect_parameter)
{
    eng_material_t *material = eng_material(b->engine, target);
    if (material == NULL) {
        return;
    }
    int32_t effect = 0;
    nmo_engine_block_get_input_value(b, effect_input, &effect, sizeof(effect));
    material->desc.texgen = 0;
    material->desc.texgen_referential = 0;
    if (effect == 1 /* VXEFFECT_TEXGEN */ && nmo_engine_block_input_parameter_count(b) > effect_parameter) {
        int32_t generation = 0;
        nmo_engine_block_get_input_value(b, effect_parameter, &generation, sizeof(generation));
        material->desc.texgen = generation;
    }
}
