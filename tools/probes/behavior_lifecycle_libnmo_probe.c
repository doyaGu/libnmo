// Standalone lifecycle compatibility audit. All six assertions intentionally
// fail on libnmo c9a4079fd1bdefaacb68c973e6670fa730323c4b: each asserts the
// pinned NeMo2 behavior. This is excluded from default CI until the related
// LIFE-D fixes land. Internal hooks select the scene-launch stage; fixtures
// otherwise build real document graphs. See the lifecycle semantics document.
#include "engine_fixture.h"

#include "engine/nmo_engine_render.h"
#include "document/nmo_document_load.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_camera_schemas.h"
#include "object/builtin/nmo_dataarray_schemas.h"
#include "object/builtin/nmo_level_schemas.h"
#include "object/builtin/nmo_light_schemas.h"
#include "object/builtin/nmo_material_schemas.h"
#include "object/builtin/nmo_object_schemas.h"
#include "object/builtin/nmo_scene_schemas.h"

#define GUID_RESTORE_IC NMO_GUID(0x766e4e44, 0x4fac6d52)

static void place(engine_fixture_t *f, nmo_object_id_t id, float x, nmo_object_id_t parent)
{
    nmo_3dentity_state_t *state = fixture_state(f, id);
    ASSERT_NOT_NULL(state);
    memset(state->world_matrix, 0, sizeof(state->world_matrix));
    state->world_matrix[0] = state->world_matrix[5] = state->world_matrix[10] = state->world_matrix[15] = 1;
    state->world_matrix[12] = x;
    state->parent = nmo_ref_from_id(parent);
}

static void install_scene(engine_fixture_t *f, const nmo_object_id_t *ids,
                           nmo_chunk_t *const *ics, size_t count)
{
    nmo_object_id_t level_id = fixture_create(f, NMO_CID_LEVEL, "Level");
    nmo_level_state_t *level = fixture_state(f, level_id);
    ASSERT_NOT_NULL(level);
    nmo_scene_state_t scene;
    memset(&scene, 0, sizeof(scene));
    ASSERT_EQ(NMO_OK, nmo_scene_vtable.create(&scene, NULL, NULL));
    scene.level = nmo_ref_from_id(level_id);
    nmo_scene_object_desc_t *descs = NULL;
    ASSERT_EQ(NMO_OK, nmo_array_extend(&scene.object_descs, count, (void **)&descs));
    for (size_t i = 0; i < count; i++) {
        descs[i].ref = nmo_ref_from_id(ids[i]);
        descs[i].flags = CK_SCENEOBJECT_START_ACTIVATE;
        descs[i].initial_value = ics[i];
        nmo_object_t *object = nmo_object_repository_find_by_id(f->repo, ids[i]);
        if (object != NULL && object->class_id == NMO_CID_CAMERA) scene.starting_camera = descs[i].ref;
    }
    nmo_arena_t *arena = nmo_document_internal_arena(f->document);
    nmo_chunk_t *chunk = nmo_chunk_create(arena);
    ASSERT_NOT_NULL(chunk);
    chunk->class_id = NMO_CID_SCENE;
    chunk->chunk_options |= NMO_CHUNK_OPTION_FILE;
    nmo_serialize_context_t context = nmo_serialize_context_create(arena, NULL, NMO_SERIALIZE_FLAG_FILE_MODE, 0);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_scene_serialize(&scene, chunk, NULL, &context));
    nmo_chunk_close(chunk);
    level->level_scene_chunk = chunk;
    nmo_scene_vtable.destroy(&scene, NULL, NULL);
}


#include "../../src/engine/engine_internal.h"
#define NOP NMO_GUID(0x302561c4, 0x0d282980)
static void setup_scene(engine_fixture_t *f, nmo_object_id_t *a)
{
 fixture_begin_document(f);
 place(f,f->owner_id,1,0);
 f->script_id=fixture_add_script(f,"Script",&f->script_in);
 nmo_object_id_t ids[]={f->owner_id,f->script_id};
 nmo_chunk_t *ics[]={NULL,NULL};
 install_scene(f,ids,ics,2);
 fixture_begin_edit(f);
 *a=fixture_block(f,NOP,"A");
 fixture_link(f,f->script_in,BLOCK_IN(f,*a,0),0);
 fixture_commit(f,NULL);
 ASSERT_EQ(NMO_OK,nmo_engine_start(f->engine,NMO_ENGINE_START_SCENE_DEFAULT));
}
TEST(lifecycle_probe,relaunch_clears_old_remove_request)
{
 engine_fixture_t f; nmo_object_id_t a=0; setup_scene(&f,&a);
 ASSERT_EQ(NMO_OK,nmo_engine_activate_object(f.engine,f.owner_id,false));
 eng_launch_level_scene(f.engine,1,1);
 ASSERT_EQ(NMO_OK,nmo_engine_step(f.engine,16));
 printf("OBS stale-remove runs=%llu (expected 1)\n",(unsigned long long)runs(&f,a));
 ASSERT_EQ(1u,runs(&f,a));
 fixture_end(&f);
}
TEST(lifecycle_probe,relaunch_includes_new_members)
{
 engine_fixture_t f; nmo_object_id_t a=0; setup_scene(&f,&a);
 nmo_object_id_t added=eng_create_object(f.engine,NMO_CID_3DENTITY,"Added");
 ASSERT_TRUE(added!=0);
 ASSERT_EQ(NMO_OK,nmo_engine_activate_object(f.engine,added,true));
 eng_launch_level_scene(f.engine,2,2);
 ASSERT_EQ(NMO_OK,nmo_engine_step(f.engine,16));
 printf("OBS added-object active=%d (expected 0)\n",nmo_engine_object_is_active(f.engine,added));
 ASSERT_FALSE(nmo_engine_object_is_active(f.engine,added));
 fixture_end(&f);
}
TEST(lifecycle_probe,relaunch_uses_newly_set_ic)
{
 engine_fixture_t f; nmo_object_id_t a=0; setup_scene(&f,&a);
 float world[16];
 ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine,f.owner_id,world));
 world[12]=2;
 ASSERT_EQ(NMO_OK,nmo_engine_set_entity_world_matrix(f.engine,f.owner_id,world,true));
 eng_save_ic(f.engine,f.owner_id);
 world[12]=9;
 ASSERT_EQ(NMO_OK,nmo_engine_set_entity_world_matrix(f.engine,f.owner_id,world,true));
 eng_launch_level_scene(f.engine,1,1);
 ASSERT_EQ(NMO_OK,nmo_engine_step(f.engine,16));
 ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine,f.owner_id,world));
 printf("OBS new-IC x=%g (expected 2)\n",world[12]);
 ASSERT_FLOAT_EQ(2,world[12],0.0001f);
 fixture_end(&f);
}

static nmo_object_id_t observed_id;
static int observed_active;
static void observe_pre(nmo_engine_t *engine,void *state)
{ (void)state; observed_active=nmo_engine_object_is_active(engine,observed_id); }
static const eng_manager_desc_t observer={.name="LifecycleObserver",.pre_process=observe_pre};
TEST(lifecycle_probe,preprocess_precedes_scene_launch)
{
 engine_fixture_t f; nmo_object_id_t a=0; setup_scene(&f,&a);
 observed_id=f.owner_id; observed_active=-1;
 ASSERT_EQ(NMO_OK,eng_add_manager(f.engine,&observer,NULL));
 eng_launch_level_scene(f.engine,2,2);
 ASSERT_EQ(NMO_OK,nmo_engine_step(f.engine,16));
 printf("OBS manager-pre owner-active=%d (expected 1)\n",observed_active);
 ASSERT_EQ(1,observed_active);
 fixture_end(&f);
}
TEST(lifecycle_probe,relaunch_clears_script_pending_flags)
{
 engine_fixture_t f; nmo_object_id_t a=0; setup_scene(&f,&a);
 ASSERT_EQ(NMO_OK,nmo_engine_activate_script(f.engine,f.script_id,false,false));
 eng_launch_level_scene(f.engine,1,2);
 ASSERT_EQ(NMO_OK,nmo_engine_step(f.engine,16));
 printf("OBS stale-script-flags runs=%llu (expected 1)\n",(unsigned long long)runs(&f,a));
 ASSERT_EQ(1u,runs(&f,a));
 fixture_end(&f);
}


static double time_seen;
static int capture_story_clock(nmo_engine_block_t *block)
{
 time_seen=nmo_engine_time(nmo_engine_block_engine(block));
 nmo_engine_block_activate_input(block,0,false);
 return NMO_ENGINE_BR_OK;
}
TEST(lifecycle_probe,story_clock_advances_before_behavior)
{
 engine_fixture_t f;
 fixture_begin(&f);
 nmo_object_id_t a=fixture_block(&f,NOP,"ReadStoryClock");
 fixture_link(&f,f.script_in,BLOCK_IN(&f,a,0),0);
 fixture_commit_bare(&f,NULL);
 nmo_engine_block_desc_t d={.guid=NOP,.name="Clock",.function=capture_story_clock};
 ASSERT_EQ(NMO_OK,nmo_engine_register_block(f.engine,&d));
 ASSERT_EQ(NMO_OK,nmo_engine_start(f.engine,NMO_ENGINE_START_ALL));
 ASSERT_EQ(NMO_OK,nmo_engine_step(f.engine,16));
 printf("OBS in-behavior story-time=%g (NeMo2 GetAbsoluteTime expected 16)\n",time_seen);
 ASSERT_FLOAT_EQ(16,time_seen,0.0001f);
 fixture_end(&f);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(lifecycle_probe,relaunch_clears_old_remove_request);
REGISTER_TEST(lifecycle_probe,relaunch_includes_new_members);
REGISTER_TEST(lifecycle_probe,relaunch_uses_newly_set_ic);
REGISTER_TEST(lifecycle_probe,preprocess_precedes_scene_launch);
REGISTER_TEST(lifecycle_probe,relaunch_clears_script_pending_flags);
REGISTER_TEST(lifecycle_probe,story_clock_advances_before_behavior);
TEST_MAIN_END()
