// NeMo2 logical audio and Behavior IO acceptance probes.
#include "engine_fixture.h"
#include "../../src/engine/engine_internal.h"
#include "../../src/engine/io/audio/audio_internal.h"
#include "object/builtin/nmo_sound_schemas.h"
#include <math.h>
#define FADE_IN NMO_GUID(0x742215ea,0x08a06c46)
#define FADE_OUT NMO_GUID(0x1b82338f,0x5a656975)
#define SETUP NMO_GUID(0x04c05c6a,0x6454792b)
#define NOP NMO_GUID(0x302561c4,0x0d282980)
static void fade_case(nmo_guid_t guid,int duration,bool no_manager)
{
 engine_fixture_t f;fixture_begin(&f);
 nmo_object_id_t fade=fixture_block(&f,guid,"Fade"),done=fixture_block(&f,NOP,"Done");
 fixture_input_int(&f,BLOCK_PIN(&f,fade,0),duration);
 fixture_link(&f,f.script_in,BLOCK_IN(&f,fade,0),0);fixture_link(&f,BLOCK_OUT(&f,fade,0),BLOCK_IN(&f,done,0),0);
 fixture_commit(&f,NULL);ASSERT_EQ(NMO_OK,nmo_engine_start(f.engine,NMO_ENGINE_START_ALL));
 const float sentinel = 73.0f;
 nmo_object_id_t elapsed = BLOCK_POUT(&f, fade, 0);
 if (no_manager) {
     const eng_manager_desc_t *manager = NULL;
     for (size_t i = 0; i < f.engine->managers.count; i++) {
         const eng_manager_desc_t *desc = f.engine->managers.data[i].desc;
         if (nmo_guid_equals(desc->guid, NMO_GUID(0xdce135f6, 0))) manager = desc;
     }
     ASSERT_NOT_NULL(manager);
     ASSERT_EQ(NMO_OK, eng_set_manager_active(f.engine, manager, false));
     ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, elapsed, &sentinel, sizeof(sentinel)));
 }
 ASSERT_EQ(NMO_OK,nmo_engine_step(f.engine,16));
 if (no_manager) {
     ASSERT_TRUE(nmo_engine_io_is_active(f.engine, BLOCK_IN(&f, fade, 0)));
     ASSERT_EQ(0u, runs(&f, done));
     float value = 0.0f;
     read_value(&f, elapsed, &value, sizeof(value));
     ASSERT_FLOAT_EQ(sentinel, value, 0.0f);
 }
 else ASSERT_EQ(1u,runs(&f,done));
 fixture_end(&f);
}
TEST(audio_audit,fade_zero_completes_immediately){fade_case(FADE_IN,0,false);}
TEST(audio_audit,fade_negative_completes_immediately){fade_case(FADE_OUT,-1,false);}
TEST(audio_audit,missing_manager_preserves_input){fade_case(FADE_IN,10,true);}
TEST(audio_audit,setup_updates_rolloff)
{
 engine_fixture_t f;fixture_begin(&f);nmo_object_id_t setup=fixture_block(&f,SETUP,"Setup");float rolloff=2;
 fixture_input_value(&f,BLOCK_PIN(&f,setup,1),&rolloff,sizeof(rolloff));fixture_link(&f,f.script_in,BLOCK_IN(&f,setup,0),0);fixture_commit(&f,NULL);
 ASSERT_EQ(NMO_OK,nmo_engine_start(f.engine,NMO_ENGINE_START_ALL));ASSERT_EQ(NMO_OK,nmo_engine_step(f.engine,16));ASSERT_FLOAT_EQ(2,eng_sound_listener_settings(f.engine)->rolloff_factor,0);
 fixture_end(&f);
}
TEST(audio_audit,source_velocity_divides_by_seconds)
{
 engine_fixture_t f;fixture_begin_document(&f);nmo_object_id_t sound=fixture_create(&f,NMO_CID_WAVESOUND,"Sound");f.script_id=fixture_add_script(&f,"Script",&f.script_in);fixture_begin_edit(&f);fixture_commit(&f,NULL);
 eng_sound_t*s=eng_sound(f.engine,sound);ASSERT_NOT_NULL(s);s->playing=true;s->type=CK_WAVESOUND_POINT;s->place[0]=1;s->heading[2]=2;f.engine->delta=100;eng_sounds_end_frame(f.engine);ASSERT_FLOAT_EQ(10,s->velocity[0],0.000001f);
 fixture_end(&f);
}
TEST_MAIN_BEGIN()
REGISTER_TEST(audio_audit,fade_zero_completes_immediately);
REGISTER_TEST(audio_audit,fade_negative_completes_immediately);
REGISTER_TEST(audio_audit,setup_updates_rolloff);
REGISTER_TEST(audio_audit,source_velocity_divides_by_seconds);
REGISTER_TEST(audio_audit,missing_manager_preserves_input);
TEST_MAIN_END()
