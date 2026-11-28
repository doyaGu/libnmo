/* Mimic samples each source component after applying the preceding ones. */
#include "../block_util.h"

static float mimic_speed(nmo_engine_block_t *b, int input, float previous, bool time_based)
{
    nmo_engine_block_get_input_value(b,input,&previous,sizeof(previous));
    if (time_based) {
        previous *= nmo_engine_block_delta_time(b)*.07f;
        if (previous > 1) previous = 1;
    }
    return previous;
}

static void mimic_vector(const float a[3], const float c[3], float amount, float out[3])
{
    for (int axis = 0; axis < 3; axis++) out[axis] = a[axis]+(c[axis]-a[axis])*amount;
}

static int bb_mimic(nmo_engine_block_t *b)
{
    bb_deactivate_input(b,0); bb_activate_output(b,0);
    nmo_object_id_t target = nmo_engine_block_target(b);
    float target_position[3];
    if (nmo_engine_block_entity_position(b,target,0,target_position) != NMO_OK)
        return NMO_ENGINE_BR_OWNERERROR;
    nmo_object_id_t source = nmo_engine_block_get_input_object(b,0);
    float source_position[3];
    if (nmo_engine_block_entity_position(b,source,0,source_position) != NMO_OK)
        return NMO_ENGINE_BR_OK;
    bool keep = bb_keep_children(b,7), time = bb_local_int(b,0,0) != 0;
    float speed = 0;
    if (bb_input_int(b,1,1)) {
        speed = mimic_speed(b,2,speed,time);
        nmo_engine_block_entity_position(b,target,0,target_position);
        nmo_engine_block_entity_position(b,source,0,source_position);
        float position[3]; mimic_vector(target_position,source_position,speed,position);
        nmo_engine_block_set_entity_position(b,target,0,position,keep);
    }
    if (bb_input_int(b,3,1)) {
        speed = mimic_speed(b,4,speed,time);
        nmo_quaternion_t a, c;
        if (nmo_engine_block_entity_quaternion(b,target,0,&a) != NMO_OK ||
            nmo_engine_block_entity_quaternion(b,source,0,&c) != NMO_OK)
            return NMO_ENGINE_BR_GENERICERROR;
        nmo_quaternion_t orientation = nmo_quaternion_slerp(speed,a,c);
        if (nmo_engine_block_set_entity_quaternion(b,target,0,&orientation,keep,true) != NMO_OK)
            return NMO_ENGINE_BR_GENERICERROR;
    }
    if (bb_input_int(b,5,1)) {
        speed = mimic_speed(b,6,speed,time);
        float a[3], c[3], scale[3];
        nmo_engine_block_entity_scale(b,target,true,a);
        nmo_engine_block_entity_scale(b,source,true,c);
        mimic_vector(a,c,speed,scale);
        nmo_engine_block_set_entity_scale(b,target,scale,keep,true);
    }
    return NMO_ENGINE_BR_OK;
}

nmo_status_t bb_virtools_register_mimic(nmo_engine_t *engine)
{
    const nmo_engine_block_desc_t block = {NMO_GUID_INIT(0x12db7b06,0x74c514c3),"Mimic",bb_mimic,NULL,NULL};
    return bb_register_blocks(engine,&block,1u);
}
