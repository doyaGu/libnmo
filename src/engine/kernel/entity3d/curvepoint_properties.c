#include "../../engine_internal.h"
#include "engine/sdk/nmo_engine_curve.h"
#include "object/builtin/nmo_curve_schemas.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_query.h"

static const nmo_curvepoint_state_t *point_state(const nmo_engine_t *engine, nmo_object_id_t point)
{
    return eng_entity_index(engine,point) >= 0 ? nmo_world_get(engine->world, point, NMO_CID_CURVEPOINT) : NULL;
}

bool eng_curvepoint_get_properties(const nmo_engine_t *engine, nmo_object_id_t point, eng_curvepoint_properties_t *out)
{
    const nmo_curvepoint_state_t *state = point_state(engine,point);
    if (state == NULL || out == NULL) return false;
    *out = (eng_curvepoint_properties_t){state->bias,state->tension,state->continuity,state->linear};
    return true;
}

bool eng_curvepoint_set_properties(nmo_engine_t *engine, nmo_object_id_t point, const eng_curvepoint_properties_t *properties)
{
    if (properties == NULL || point_state(engine,point) == NULL) return false;
    nmo_curvepoint_state_t *state = nmo_world_get_mut(engine->world, point, NMO_CID_CURVEPOINT);
    if (state == NULL) return false;
    state->bias = properties->bias;
    state->tension = properties->tension;
    state->continuity = properties->continuity;
    state->linear = properties->linear;
    /* The sections a save writes them in: DEFAULTDATA, and TCB in a file's older layout */
    state->has_default_data = 1;
    if (!state->defaultdata_is_modern) state->has_tcb_chunk = 1;
    return true;
}

nmo_status_t nmo_engine_curve_point_get_properties(
    const nmo_engine_t *engine, nmo_object_id_t point_id,
    nmo_engine_curve_point_properties_t *out_properties)
{
    if (engine == NULL || out_properties == NULL) return NMO_ERR_INVALID_ARGUMENT;
    eng_curvepoint_properties_t properties;
    if (!eng_curvepoint_get_properties(engine,point_id,&properties)) return NMO_ERR_NOT_FOUND;
    out_properties->bias = properties.bias;
    out_properties->tension = properties.tension;
    out_properties->continuity = properties.continuity;
    out_properties->linear = properties.linear;
    return NMO_OK;
}

nmo_status_t nmo_engine_curve_point_set_properties(
    nmo_engine_t *engine, nmo_object_id_t point_id,
    const nmo_engine_curve_point_properties_t *properties)
{
    if (engine == NULL || properties == NULL) return NMO_ERR_INVALID_ARGUMENT;
    eng_curvepoint_properties_t current;
    if (!eng_curvepoint_get_properties(engine,point_id,&current)) return NMO_ERR_NOT_FOUND;
    const eng_curvepoint_properties_t value = {
        properties->bias, properties->tension, properties->continuity, properties->linear};
    return eng_curvepoint_set_properties(engine,point_id,&value) ? NMO_OK : NMO_ERR_NOMEM;
}
