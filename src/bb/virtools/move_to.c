/* Move To keeps its native time, legacy integer-time and frame cursors. */
#include "../block_util.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_type_guids.h"

#include <limits.h>
#include <string.h>

static int move_offset(nmo_engine_block_t *b)
{
    return nmo_guid_equals(nmo_engine_block_input_parameter_type(b,1),CKPGUID_3DENTITY) ? 1 : 0;
}

static int32_t move_add(int32_t a, int32_t c)
{
    uint32_t word = (uint32_t)a+(uint32_t)c;
    int32_t result; memcpy(&result,&word,sizeof(result)); return result;
}

static int move_time(nmo_engine_block_t *b, nmo_object_id_t entity, int offset,
                     const void *curve, size_t size, bool legacy)
{
    nmo_object_id_t reference = offset ? nmo_engine_block_get_input_object(b,1) : 0;
    float destination[3];
    bb_input_vector(b,0,0,0,0,destination);
    if (reference != 0) {
        float world[3];
        nmo_engine_block_entity_point_to_world(b,reference,destination,world);
        memcpy(destination,world,sizeof(destination));
    }
    int32_t integer_duration = legacy ? bb_input_int(b,1+offset,1000) : 0;
    float duration = legacy ? (float)integer_duration : bb_input_float(b,1+offset,1000);
    bool initial = bb_input_active(b,0);
    if (initial) {
        bb_deactivate_input(b,0); bb_set_local_int(b,0,0);
        float origin[3];
        nmo_engine_block_entity_position(b,entity,0,origin);
        nmo_engine_block_set_local_value(b,3,&origin,sizeof(origin));
    } else bb_deactivate_input(b,1);
    float elapsed;
    int32_t integer_elapsed = 0;
    if (legacy) {
        float delta = nmo_engine_block_delta_time(b);
        int32_t step = delta >= -2147483648.0f && delta < 2147483648.0f ? (int32_t)delta : INT32_MIN;
        integer_elapsed = move_add(bb_local_int(b,0,0),step);
        elapsed = (float)integer_elapsed;
    } else elapsed = bb_local_float(b,0,0)+nmo_engine_block_delta_time(b);
    float progression = elapsed/duration;
    if (progression > 1) progression = 1;
    float value = nmo_engine_curve_y(curve,size,progression);
    float origin[3] = {0}; nmo_engine_block_get_local_value(b,3,&origin,sizeof(origin));
    for (int axis = 0; axis < 3; axis++) {
        destination[axis] = origin[axis]+(destination[axis]-origin[axis])*value;
    }
    nmo_engine_block_set_entity_position(b,entity,0,destination,bb_keep_children(b,3+offset));
    if (legacy ? integer_elapsed > integer_duration : elapsed > duration) {
        bb_activate_output(b,0);
        return NMO_ENGINE_BR_OK; /* Final movement does not overwrite the cursor or outputs. */
    }
    bb_activate_output(b,1);
    if (legacy) bb_set_local_int(b,0,integer_elapsed);
    else nmo_engine_block_set_local_value(b,0,&elapsed,sizeof(elapsed));
    bb_set_output_float(b,0,progression); bb_set_output_float(b,1,value);
    return NMO_ENGINE_BR_OK;
}

static int move_frames(nmo_engine_block_t *b, nmo_object_id_t entity, int offset,
                       const void *curve, size_t size)
{
    nmo_object_id_t reference = offset ? nmo_engine_block_get_input_object(b,1) : 0;
    int32_t remaining = bb_local_int(b,0,0);
    if (bb_input_active(b,0)) {
        float destination[3], here[3], travel[3];
        bb_input_vector(b,0,0,0,0,destination);
        nmo_engine_block_entity_position(b,entity,reference,here);
        for (int axis = 0; axis < 3; axis++) travel[axis] = destination[axis]-here[axis];
        remaining = bb_input_int(b,1+offset,0);
        if (remaining <= 0) {
            nmo_engine_block_translate_entity(b,entity,reference,travel,bb_keep_children(b,3+offset));
            bb_set_output_float(b,0,1); bb_set_output_float(b,1,nmo_engine_curve_y(curve,size,1));
            bb_deactivate_input(b,0); bb_activate_output(b,0);
            return NMO_ENGINE_BR_OK;
        }
        float zero = 0, increment = 1.0f/(float)remaining;
        bb_set_output_float(b,0,0); bb_set_output_float(b,1,nmo_engine_curve_y(curve,size,0));
        bb_set_local_int(b,0,remaining);
        nmo_engine_block_set_local_value(b,1,&zero,sizeof(zero));
        nmo_engine_block_set_local_value(b,2,&increment,sizeof(increment));
        nmo_engine_block_set_local_value(b,3,&travel,sizeof(travel));
        bb_deactivate_input(b,0); bb_activate_output(b,1);
        return NMO_ENGINE_BR_OK;
    }
    float previous = bb_local_float(b,1,0), progression = previous+bb_local_float(b,2,0);
    float value = nmo_engine_curve_y(curve,size,progression), delta = value-nmo_engine_curve_y(curve,size,previous);
    bb_set_output_float(b,0,progression); bb_set_output_float(b,1,value);
    float travel[3] = {0}; nmo_engine_block_get_local_value(b,3,&travel,sizeof(travel));
    for (int axis = 0; axis < 3; axis++) travel[axis] *= delta;
    nmo_engine_block_translate_entity(b,entity,reference,travel,bb_keep_children(b,3+offset));
    remaining = move_add(remaining,-1); bb_set_local_int(b,0,remaining);
    nmo_engine_block_set_local_value(b,1,&progression,sizeof(progression));
    bb_deactivate_input(b,1); bb_activate_output(b,remaining != 0 ? 1 : 0);
    return NMO_ENGINE_BR_OK;
}

static int bb_move_to(nmo_engine_block_t *b)
{
    nmo_object_id_t entity = nmo_engine_block_target(b);
    float position[3];
    if (nmo_engine_block_entity_position(b,entity,0,position) != NMO_OK)
        return NMO_ENGINE_BR_OWNERERROR;
    int offset = move_offset(b);
    size_t size = 0;
    const void *curve = nmo_engine_block_input_data(b,2+offset,&size);
    if (curve == NULL) return NMO_ENGINE_BR_PARAMETERERROR;
    if (!bb_local_int(b,4,0)) return move_frames(b,entity,offset,curve,size);
    bool legacy = nmo_engine_block_version(b) < 0x10005 &&
        !nmo_guid_equals(nmo_engine_block_input_parameter_type(b,1+offset),CKPGUID_TIME);
    return move_time(b,entity,offset,curve,size,legacy);
}

static int move_callback(nmo_engine_block_t *b, uint32_t message)
{
    if (message != NMO_ENGINE_MSG_LOAD) return NMO_ENGINE_BR_OK;
    uint32_t version = nmo_engine_block_version(b);
    int duration_pos = 1+move_offset(b);
    nmo_guid_t duration = nmo_engine_block_input_parameter_type(b,duration_pos);
    if (nmo_guid_is_null(duration)) return NMO_ENGINE_BR_PARAMETERERROR;
    bool time = bb_local_int(b,4,0) != 0;
    bool old_integer = version < 0x10005 && !nmo_guid_equals(duration,CKPGUID_TIME);
    nmo_guid_t type = time && !old_integer ? CKPGUID_TIME : CKPGUID_INT;
    if (nmo_engine_block_set_input_parameter_type(b,duration_pos,type) != NMO_OK)
        return NMO_ENGINE_BR_PARAMETERERROR;
    if (time && !old_integer && version < 0x10005) nmo_engine_block_set_version(b,0x10005);
    return NMO_ENGINE_BR_OK;
}

nmo_status_t bb_virtools_register_move_to(nmo_engine_t *engine)
{
    const nmo_engine_block_desc_t block = {NMO_GUID_INIT(0x010d010b,0x011d010b),"Move To",bb_move_to,move_callback,NULL};
    return bb_register_blocks(engine,&block,1u);
}
