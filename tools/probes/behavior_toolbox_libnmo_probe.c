/* NeMo2 Toolbox CPU acceptances.
 * Compile with absolute NMO_TEST_DATA_DIR, out of tree. */
#include "engine_fixture.h"
#include "../../src/engine/engine_internal.h"
#include <math.h>
#define WRITE_BACK NMO_GUID(0x78b31127,0x0a875030)
#define REPLACE_PATH NMO_GUID(0x524a6bcb,0x66f67774)
#define FULL_ANGLE NMO_GUID(0x7a18014d,0x009d2e73)
#define OBJECT_ACTIVE NMO_GUID(0x409f03d9,0x7616062c)
#define OS NMO_GUID(0x4c94621d,0x24fe2cf3)
#define TIMER NMO_GUID(0x6ac67901,0x7d2a6059)
static nmo_engine_block_t block_handle(engine_fixture_t*f,nmo_object_id_t id){return(nmo_engine_block_t){f->engine,eng_map_get(&f->engine->node_map,id)};}
static int execute(nmo_engine_block_t*b){b->engine->delta=16;nmo_engine_block_activate_input(b,0,true);return b->engine->nodes.data[b->node].fn(b);}
TEST(toolbox,write_back_vector){engine_fixture_t f;fixture_begin(&f);nmo_object_id_t id=fixture_block(&f,WRITE_BACK,"WriteBack");ASSERT_TRUE(id);float d[3]={1,2,3},v[3]={5,6,7};for(int i=0;i<2;i++){nmo_object_id_t pin=BLOCK_PIN(&f,id,i);ASSERT_EQ(NMO_OK,nmo_script_edit_set_parameter_type(f.tx,pin,CKPGUID_VECTOR));fixture_input_value(&f,pin,i?v:d,sizeof(v));ASSERT_EQ(NMO_OK,nmo_script_edit_set_parameter_type(f.tx,f.values[f.value_count-1].param,CKPGUID_VECTOR));}nmo_object_id_t dest=f.values[0].param;fixture_commit(&f,NULL);ASSERT_EQ(NMO_OK,nmo_engine_start(f.engine,NMO_ENGINE_START_ALL));nmo_engine_block_t b=block_handle(&f,id);execute(&b);const void*data=NULL;size_t data_size=0;ASSERT_EQ(NMO_OK,nmo_engine_param_value(f.engine,dest,&data,&data_size,NULL));memset(d,0,sizeof(d));memcpy(d,data,data_size<sizeof(d)?data_size:sizeof(d));bool out=nmo_engine_block_is_output_active(&b,0);printf("writeback=(%g,%g,%g) bytes=%zu out=%d expected=(5,6,7),12,1\n",d[0],d[1],d[2],data_size,out);fixture_end(&f);ASSERT_TRUE(data_size==sizeof(d)&&d[0]==5&&d[1]==6&&d[2]==7&&out);}
TEST(toolbox,replace_matching_path){engine_fixture_t f;fixture_begin(&f);nmo_object_id_t id=fixture_block(&f,REPLACE_PATH,"ReplacePath");ASSERT_TRUE(id);fixture_input_value(&f,BLOCK_PIN(&f,id,0),"old",4);fixture_input_value(&f,BLOCK_PIN(&f,id,1),"new",4);fixture_input_value(&f,BLOCK_PIN(&f,id,2),"",1);fixture_input_int(&f,BLOCK_PIN(&f,id,3),0);fixture_commit(&f,NULL);ASSERT_EQ(NMO_OK,nmo_engine_start(f.engine,NMO_ENGINE_START_ALL));ASSERT_EQ(NMO_OK,nmo_engine_add_path(f.engine,0,"old"));nmo_engine_block_t b=block_handle(&f,id);execute(&b);bool renamed=strcmp(nmo_engine_path(f.engine,0,0),"new")==0;printf("matching path renamed=%d expected=1\n",renamed);fixture_end(&f);ASSERT_TRUE(renamed);}
TEST(toolbox,full_angle_large_finite){engine_fixture_t f;fixture_begin(&f);nmo_object_id_t id=fixture_block(&f,FULL_ANGLE,"Angle");ASSERT_TRUE(id);float vector[2]={1e20f,0};fixture_input_value(&f,BLOCK_PIN(&f,id,0),vector,sizeof(vector));fixture_input_value(&f,BLOCK_PIN(&f,id,1),vector,sizeof(vector));fixture_commit(&f,NULL);ASSERT_EQ(NMO_OK,nmo_engine_start(f.engine,NMO_ENGINE_START_ALL));nmo_engine_block_t b=block_handle(&f,id);execute(&b);float rad=0;nmo_engine_block_get_output_value(&b,0,&rad,sizeof(rad));printf("full angle=%g expected=0\n",rad);fixture_end(&f);ASSERT_FLOAT_EQ(0,rad,0);}
TEST(toolbox,is_object_active_null){engine_fixture_t f;fixture_begin(&f);nmo_object_id_t id=fixture_block(&f,OBJECT_ACTIVE,"Active");ASSERT_TRUE(id);fixture_input_int(&f,BLOCK_PIN(&f,id,0),0);fixture_commit(&f,NULL);ASSERT_EQ(NMO_OK,nmo_engine_start(f.engine,NMO_ENGINE_START_ALL));nmo_engine_block_t b=block_handle(&f,id);int result=execute(&b);bool active=nmo_engine_block_is_input_active(&b,0);printf("null active result=%d in=%d expected=PARAMETERERROR,1\n",result,active);fixture_end(&f);ASSERT_TRUE(result==NMO_ENGINE_BR_PARAMETERERROR&&active);}
TEST(toolbox,operation_system){engine_fixture_t f;fixture_begin(&f);nmo_object_id_t id=fixture_block(&f,OS,"OS");ASSERT_TRUE(id);fixture_commit(&f,NULL);ASSERT_EQ(NMO_OK,nmo_engine_start(f.engine,NMO_ENGINE_START_ALL));nmo_engine_block_t b=block_handle(&f,id);execute(&b);int actual=-1;nmo_engine_block_get_output_value(&b,0,&actual,sizeof(actual));
/* This acceptance is for the recorded macOS/Linux host domain; Windows is outside this case. */
int expected=0;
printf("OS id=%d expected=%d\n",actual,expected);fixture_end(&f);ASSERT_EQ(expected,actual);}
TEST(toolbox, timer_manager_absent)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t timer = fixture_block(&f, TIMER, "Timer");
    ASSERT_TRUE(timer != 0);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    const eng_manager_desc_t *manager = NULL;
    for (size_t i = 0; i < f.engine->managers.count; i++) {
        const eng_manager_desc_t *desc = f.engine->managers.data[i].desc;
        if (nmo_guid_equals(desc->guid, NMO_GUID(0x60632e28, 0x7d3b3c7d))) manager = desc;
    }
    ASSERT_NOT_NULL(manager);
    ASSERT_EQ(NMO_OK, eng_set_manager_active(f.engine, manager, false));
    nmo_engine_block_t block = block_handle(&f, timer);
    float value = 73.0f;
    nmo_object_id_t elapsed = BLOCK_POUT(&f, timer, 0);
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, elapsed, &value, sizeof(value)));
    ASSERT_EQ(NMO_ENGINE_BR_OWNERERROR, execute(&block));
    ASSERT_TRUE(nmo_engine_block_is_input_active(&block, 0));
    for (int i = 0; i < 4; i++) ASSERT_FALSE(nmo_engine_block_is_output_active(&block, i));
    read_value(&f, elapsed, &value, sizeof(value));
    ASSERT_FLOAT_EQ(73.0f, value, 0.0f);
    fixture_end(&f);
}
TEST_MAIN_BEGIN()
REGISTER_TEST(toolbox,write_back_vector);REGISTER_TEST(toolbox,replace_matching_path);REGISTER_TEST(toolbox,full_angle_large_finite);REGISTER_TEST(toolbox,is_object_active_null);REGISTER_TEST(toolbox,operation_system);REGISTER_TEST(toolbox,timer_manager_absent);
TEST_MAIN_END()
