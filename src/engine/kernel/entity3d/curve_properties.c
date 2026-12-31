#include "../../engine_internal.h"
#include "engine/sdk/nmo_engine_curve.h"
#include "object/builtin/nmo_curve_schemas.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_query.h"

static const nmo_curve_state_t *curve_state(const nmo_engine_t *engine, nmo_object_id_t curve)
{
    return eng_entity_index(engine,curve) >= 0 ? nmo_world_get(engine->world, curve, NMO_CID_CURVE) : NULL;
}

bool eng_curve_get_properties(const nmo_engine_t *engine, nmo_object_id_t curve, eng_curve_properties_t *out)
{
    const nmo_curve_state_t *state = curve_state(engine,curve);
    if (state == NULL || out == NULL) return false;
    *out = (eng_curve_properties_t){(int32_t)state->opened,(int32_t)state->step_count,state->fitting_coeff};
    return true;
}

bool eng_curve_set_properties(nmo_engine_t *engine, nmo_object_id_t curve, const eng_curve_properties_t *properties)
{
    if (properties == NULL || curve_state(engine,curve) == NULL) return false;
    nmo_curve_state_t *state = eng_world_layer_mut(engine->world, curve, NMO_CID_CURVE);
    if (state == NULL) return false;
    state->opened = (uint32_t)properties->opened;
    state->step_count = (uint32_t)properties->step_count;
    state->fitting_coeff = properties->fitting_coeff;
    /* The sections a save writes them in: CURVEONLY, or in a file's older layout their own */
    state->has_curve_data = 1;
    if (state->has_controlpoints_chunk || state->has_fitting_chunk || state->has_steps_chunk ||
        state->has_open_chunk) {
        state->has_fitting_chunk = state->has_steps_chunk = state->has_open_chunk = 1;
    } else {
        state->has_curveonly_chunk = 1;
    }
    return true;
}

nmo_status_t nmo_engine_curve_get_properties(
    const nmo_engine_t *engine, nmo_object_id_t curve_id,
    nmo_engine_curve_properties_t *out_properties)
{
    if (engine == NULL || out_properties == NULL) return NMO_ERR_INVALID_ARGUMENT;
    eng_curve_properties_t properties;
    if (!eng_curve_get_properties(engine,curve_id,&properties)) return NMO_ERR_NOT_FOUND;
    out_properties->opened = properties.opened;
    out_properties->step_count = properties.step_count;
    out_properties->fitting_coeff = properties.fitting_coeff;
    return NMO_OK;
}

nmo_status_t nmo_engine_curve_set_properties(
    nmo_engine_t *engine, nmo_object_id_t curve_id,
    const nmo_engine_curve_properties_t *properties)
{
    if (engine == NULL || properties == NULL) return NMO_ERR_INVALID_ARGUMENT;
    eng_curve_properties_t current;
    if (!eng_curve_get_properties(engine,curve_id,&current)) return NMO_ERR_NOT_FOUND;
    const eng_curve_properties_t value = {
        properties->opened, properties->step_count, properties->fitting_coeff};
    return eng_curve_set_properties(engine,curve_id,&value) ? NMO_OK : NMO_ERR_NOMEM;
}
