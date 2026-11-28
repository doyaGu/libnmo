/* Curve Follow advances only through its In and Loop In triggers. */
#include "../block_util.h"
#include "object/nmo_class_ids.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_type_guids.h"

#include <limits.h>
#include <string.h>

static int32_t curve_integer(float value)
{
    return value >= -2147483648.0f && value < 2147483648.0f ? (int32_t)value : INT32_MIN;
}

/* Preserve the original 32-bit cursor arithmetic without signed overflow. */
static int32_t curve_add(int32_t a, int32_t c)
{
    uint32_t word = (uint32_t)a+(uint32_t)c;
    int32_t result; memcpy(&result,&word,sizeof(result)); return result;
}

static bool curve_exists(nmo_engine_block_t *b, nmo_object_id_t path)
{
    float matrix[16];
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    return nmo_engine_entity_world_matrix(engine, path, matrix) &&
           nmo_engine_object_is_derived_from(engine, path, NMO_CID_CURVE);
}

static bool curve_position(nmo_engine_block_t *b, nmo_object_id_t entity,
                           nmo_object_id_t path, float value)
{
    float position[3];
    return nmo_engine_curve_position(nmo_engine_block_engine(b), path, value, position) &&
           nmo_engine_block_set_entity_position(b, entity, 0, position, bb_keep_children(b, 3)) ==
               NMO_OK;
}

static int curve_time(nmo_engine_block_t *b, nmo_object_id_t entity, bool legacy)
{
    nmo_object_id_t path = nmo_engine_block_get_input_object(b,0);
    if (!curve_exists(b,path)) return NMO_ENGINE_BR_PARAMETERERROR;
    int32_t integer_duration = legacy ? bb_input_int(b,1,1000) : 0;
    float duration = legacy ? (float)integer_duration : bb_input_float(b,1,1000);
    size_t size = 0; const void *curve = nmo_engine_block_input_data(b,2,&size);
    if (curve == NULL) return NMO_ENGINE_BR_PARAMETERERROR;
    if (bb_input_active(b,0)) { bb_deactivate_input(b,0); bb_set_local_int(b,0,0); }
    else bb_deactivate_input(b,1);
    int32_t integer_elapsed = 0;
    float elapsed;
    if (legacy) {
        integer_elapsed = curve_add(bb_local_int(b,0,0),curve_integer(nmo_engine_block_delta_time(b)));
        elapsed = (float)integer_elapsed;
    } else elapsed = bb_local_float(b,0,0)+nmo_engine_block_delta_time(b);
    float progression = elapsed/duration;
    if (progression > 1) progression = 1;
    float value = nmo_engine_curve_y(curve,size,progression);
    bb_set_output_float(b,0,progression); bb_set_output_float(b,1,value);
    if (!curve_position(b,entity,path,value)) return NMO_ENGINE_BR_PARAMETERERROR;
    if (legacy ? integer_elapsed > integer_duration : elapsed > duration) {
        bb_activate_output(b,0);
        return NMO_ENGINE_BR_OK; /* Outputs advance on completion; the elapsed cursor does not. */
    }
    bb_activate_output(b,1);
    if (legacy) bb_set_local_int(b,0,integer_elapsed);
    else nmo_engine_block_set_local_value(b,0,&elapsed,sizeof(elapsed));
    return NMO_ENGINE_BR_OK;
}

static int curve_frames(nmo_engine_block_t *b, nmo_object_id_t entity)
{
    if (!bb_input_active(b,0) && !bb_input_active(b,1)) return NMO_ENGINE_BR_OK;
    bool initial = bb_input_active(b,0);
    bb_deactivate_input(b,initial ? 0 : 1);
    float frames = initial ? bb_input_float(b,1,10) : 0;
    nmo_object_id_t path = nmo_engine_block_get_input_object(b,0);
    if (!curve_exists(b,path)) return NMO_ENGINE_BR_PARAMETERERROR;
    if (initial) {
        if (!(frames > 0)) return NMO_ENGINE_BR_PARAMETERERROR;
        int32_t remaining = curve_add(curve_integer(frames),-1);
        if (remaining <= 0) {
            size_t size = 0; const void *curve = nmo_engine_block_input_data(b,2,&size);
            float value = curve != NULL ? nmo_engine_curve_y(curve,size,1) : 1;
            if (!curve_position(b,entity,path,value)) return NMO_ENGINE_BR_PARAMETERERROR;
            bb_set_output_float(b,0,1); bb_set_output_float(b,1,value); bb_activate_output(b,0);
            return NMO_ENGINE_BR_OK;
        }
        float zero = 0, delta = 1.0f/(float)remaining;
        bb_set_local_int(b,0,remaining);
        nmo_engine_block_set_local_value(b,1,&zero,sizeof(zero));
        nmo_engine_block_set_local_value(b,2,&delta,sizeof(delta));
        /* The first frame uses the path's start directly and leaves outputs untouched. */
        if (!curve_position(b,entity,path,0)) return NMO_ENGINE_BR_PARAMETERERROR;
        bb_activate_output(b,1);
        return NMO_ENGINE_BR_OK;
    }
    size_t size = 0; const void *curve = nmo_engine_block_input_data(b,2,&size);
    if (curve == NULL) return NMO_ENGINE_BR_PARAMETERERROR;
    int32_t remaining = curve_add(bb_local_int(b,0,0),-1);
    float progression = bb_local_float(b,1,0)+bb_local_float(b,2,0);
    float value = nmo_engine_curve_y(curve,size,progression);
    bb_set_output_float(b,0,progression); bb_set_output_float(b,1,value);
    if (!curve_position(b,entity,path,value)) return NMO_ENGINE_BR_PARAMETERERROR;
    bb_set_local_int(b,0,remaining);
    nmo_engine_block_set_local_value(b,1,&progression,sizeof(progression));
    bb_activate_output(b,remaining > 0 ? 1 : 0);
    return NMO_ENGINE_BR_OK;
}

static int bb_curve_follow(nmo_engine_block_t *b)
{
    nmo_object_id_t entity = nmo_engine_block_target(b);
    float matrix[16];
    if (!nmo_engine_entity_world_matrix(nmo_engine_block_engine(b), entity, matrix))
        return NMO_ENGINE_BR_OWNERERROR;
    if (!bb_local_int(b,3,0)) return curve_frames(b,entity);
    bool legacy = nmo_engine_block_version(b) < 0x10005 &&
        !nmo_guid_equals(nmo_engine_block_input_parameter_type(b,1),CKPGUID_TIME);
    return curve_time(b,entity,legacy);
}

static int curve_callback(nmo_engine_block_t *b, uint32_t message)
{
    if (message != NMO_ENGINE_MSG_LOAD) return NMO_ENGINE_BR_OK;
    uint32_t version = nmo_engine_block_version(b);
    nmo_guid_t duration = nmo_engine_block_input_parameter_type(b, 1);
    if (nmo_guid_is_null(duration)) return NMO_ENGINE_BR_PARAMETERERROR;
    bool time = bb_local_int(b,3,0) != 0;
    bool old_integer = version < 0x10005 && !nmo_guid_equals(duration,CKPGUID_TIME);
    nmo_guid_t type = time ? (old_integer ? CKPGUID_INT : CKPGUID_TIME) : CKPGUID_FLOAT;
    if (nmo_engine_block_set_input_parameter_type(b, 1, type) != NMO_OK)
        return NMO_ENGINE_BR_PARAMETERERROR;
    if (time && !old_integer && version < 0x10005) nmo_engine_block_set_version(b, 0x10005);
    return NMO_ENGINE_BR_OK;
}

nmo_status_t bb_virtools_register_curve_follow(nmo_engine_t *engine)
{
    const nmo_engine_block_desc_t block = {NMO_GUID_INIT(0x00ed010b,0x00fd010b),"Curve Follow",bb_curve_follow,curve_callback,NULL};
    return bb_register_blocks(engine, &block, 1u);
}
