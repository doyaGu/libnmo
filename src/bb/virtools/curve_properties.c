#include "../block_util.h"
#include "engine/sdk/nmo_engine_curve.h"
#include "object/nmo_class_ids.h"

static int bb_get_curve_properties(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t curve = nmo_engine_block_target(b);
    nmo_engine_curve_properties_t properties;
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (nmo_engine_curve_get_properties(engine,curve,&properties) != NMO_OK)
        return NMO_ENGINE_BR_OWNERERROR;
    bb_set_output_int(b, 0, properties.opened);
    bb_set_output_int(b, 1, properties.step_count);
    bb_set_output_float(b, 2, properties.fitting_coeff);
    float length = 0;
    nmo_engine_curve_length(engine,curve,&length);
    bb_set_output_float(b, 3, length);
    return NMO_ENGINE_BR_OK;
}

static int bb_set_curve_properties(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t curve = nmo_engine_block_target(b);
    nmo_engine_curve_properties_t properties;
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (nmo_engine_curve_get_properties(engine,curve,&properties) != NMO_OK)
        return NMO_ENGINE_BR_OWNERERROR;
    if (bb_input_int(b, 0, 1) == 0) properties.opened = 0;
    else if (properties.opened == 0) properties.opened = 1;
    properties.step_count = bb_input_int(b, 1, 100);
    properties.fitting_coeff = bb_input_float(b, 2, 0);
    nmo_engine_curve_set_properties(engine,curve,&properties);
    return NMO_ENGINE_BR_OK;
}

static int bb_get_control_point_properties(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_engine_curve_point_properties_t properties;
    if (nmo_engine_curve_point_get_properties(nmo_engine_block_engine(b),
            nmo_engine_block_target(b),&properties) != NMO_OK)
        return NMO_ENGINE_BR_OWNERERROR;
    bb_set_output_float(b, 0, properties.bias);
    bb_set_output_float(b, 1, properties.tension);
    bb_set_output_float(b, 2, properties.continuity);
    bb_set_output_int(b, 3, properties.linear);
    return NMO_ENGINE_BR_OK;
}

static int bb_set_control_point_properties(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t point = nmo_engine_block_target(b);
    nmo_engine_curve_point_properties_t properties;
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (nmo_engine_curve_point_get_properties(engine,point,&properties) != NMO_OK)
        return NMO_ENGINE_BR_OWNERERROR;
    properties.bias = bb_input_float(b, 0, 0);
    properties.tension = bb_input_float(b, 1, 0);
    properties.continuity = bb_input_float(b, 2, 0);
    properties.linear = bb_input_int(b, 3, 0);
    nmo_engine_curve_point_set_properties(engine,point,&properties);
    return NMO_ENGINE_BR_OK;
}

static int bb_remove_control_point(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t curve = nmo_engine_block_target(b);
    nmo_engine_curve_properties_t properties;
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (nmo_engine_curve_get_properties(engine,curve,&properties) != NMO_OK)
        return NMO_ENGINE_BR_OWNERERROR;
    nmo_object_id_t point = nmo_engine_block_get_input_object(b,0);
    nmo_engine_curve_point_properties_t point_properties;
    if (nmo_engine_curve_point_get_properties(engine,point,&point_properties) != NMO_OK)
        return -1; /* CKERR_INVALIDPARAMETER */
    return nmo_engine_curve_remove_point(engine,curve,point) == NMO_OK
        ? NMO_ENGINE_BR_OK : -6; /* CKERR_OUTOFMEMORY */
}

static int bb_add_control_point(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    nmo_object_id_t curve = nmo_engine_block_target(b);
    nmo_engine_curve_properties_t properties;
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (nmo_engine_curve_get_properties(engine,curve,&properties) != NMO_OK)
        return NMO_ENGINE_BR_OWNERERROR;
    nmo_engine_curve_point_create_t create = {
        .name = "X",
        .reference_id = nmo_engine_block_get_input_object(b,1),
        .index = bb_input_int(b,2,0),
        .dynamic = bb_local_int(b,0,1) != 0,
    };
    bb_input_vector(b,0,0,0,0,create.position);
    nmo_object_id_t point = 0;
    nmo_status_t status = nmo_engine_curve_create_point(engine,curve,&create,&point);
    if (status == NMO_ERR_OUT_OF_BOUNDS) return NMO_ENGINE_BR_PARAMETERERROR;
    if (status != NMO_OK) return -6;
    bb_set_output_int(b,0,(int32_t)point);
    if (bb_local_int(b,1,1) != 0) {
        float length = 0;
        nmo_engine_curve_length(engine,curve,&length);
        /* 3DTransfo.dll 0x250056AE reads the new point's initial length (0)
         * before GetLength updates the curve. Keep that order, including 0/0. */
        bb_set_output_float(b,1,0.0f/length);
    }
    return NMO_ENGINE_BR_OK;
}

nmo_status_t bb_virtools_register_curve_properties(nmo_engine_t *engine)
{
    static const nmo_engine_block_desc_t blocks[] = {
        {NMO_GUID_INIT(0x1251adfa,0xaebec002), "Get Curve Properties", bb_get_curve_properties, NULL, NULL},
        {NMO_GUID_INIT(0x1257effa,0xf7bec112), "Set Curve Properties", bb_set_curve_properties, NULL, NULL},
        {NMO_GUID_INIT(0x1251effa,0xaebec112), "Get Control Point Properties", bb_get_control_point_properties, NULL, NULL},
        {NMO_GUID_INIT(0x1254effa,0xfebec112), "Set Control Point Properties", bb_set_control_point_properties, NULL, NULL},
        {NMO_GUID_INIT(0x1234effa,0xffbec112), "Remove Control Point", bb_remove_control_point, NULL, NULL},
        {NMO_GUID_INIT(0x1234eefa,0xffaec112), "Add Control Point", bb_add_control_point, NULL, NULL},
    };
    return bb_register_blocks(engine,blocks,sizeof(blocks)/sizeof(blocks[0]));
}
