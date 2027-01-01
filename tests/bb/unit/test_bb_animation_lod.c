#include "bb_fixture.h"
#include "engine/motion/animation/animation.h"
#include "engine/kernel/entity3d/transform.h"
#include "engine/render/context/context.h"
#include "engine/motion/animation/animation_character.h"
#include "object/builtin/nmo_character_schemas.h"

#include <float.h>
#include <math.h>
#include <stdio.h>

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define POSITION 0x637c4301u
#define GUID_LOD NMO_GUID(0x200d6501,0x4cf61e52)
#define GUID_FLOOR NMO_GUID(0x0ad75ccb,0x0cd1369a)

static void controls(engine_fixture_t *f)
{
    f->script_id = fixture_add_script(f,"Character Controls",&f->script_in);
    ASSERT_TRUE(f->script_id != 0);
    fixture_begin_edit(f);
}

static void input_float(engine_fixture_t *f, nmo_object_id_t block, uint32_t pin, float value)
{
    fixture_input_value(f,BLOCK_PIN(f,block,pin),&value,sizeof(value));
}

static nmo_object_id_t animation(engine_fixture_t *f, const char *name,
                                nmo_objanim_controller_t *controllers, uint32_t count)
{
    nmo_object_id_t id = fixture_create(f, NMO_CID_OBJECTANIMATION, name);
    nmo_objectanimation_state_t *state = fixture_state(f, id);
    if (state == NULL) return 0;
    state->format = CKOBJANIM_FORMAT_CONTROLLERS;
    state->has_length = 1;
    state->length = 8;
    state->controllers = controllers;
    state->controller_count = count;
    return id;
}

static nmo_object_id_t entity(engine_fixture_t *f, const char *name, nmo_object_id_t parent)
{
    nmo_object_id_t id = fixture_create(f, NMO_CID_3DENTITY, name);
    nmo_3dentity_state_t *state = fixture_state(f, id);
    if (state != NULL) state->parent = nmo_ref_from_id(parent);
    return id;
}

static nmo_object_id_t curve(engine_fixture_t *f, const char *name, nmo_object_id_t target, float start, float end)
{
    nmo_arena_t *arena = nmo_document_internal_arena(f->document);
    float *keys = nmo_arena_alloc(arena, 8*sizeof(float), _Alignof(float));
    nmo_objanim_controller_t *controller = nmo_arena_alloc(arena, sizeof(*controller), _Alignof(nmo_objanim_controller_t));
    if (keys == NULL || controller == NULL) return 0;
    const float values[] = {0,start,0,0, 8,end,0,0};
    memcpy(keys, values, sizeof(values));
    *controller = (nmo_objanim_controller_t){POSITION,2,sizeof(values),keys};
    nmo_object_id_t id = animation(f, name, controller, 1);
    nmo_objectanimation_state_t *state = fixture_state(f, id);
    if (state != NULL) state->entity = nmo_ref_from_id(target);
    return id;
}

static nmo_object_id_t group(engine_fixture_t *f, nmo_object_id_t character, nmo_object_id_t root,
                             nmo_ref_t *members, uint32_t count)
{
    nmo_object_id_t id = fixture_create(f, NMO_CID_KEYEDANIMATION, "Global");
    nmo_keyedanimation_state_t *state = fixture_state(f, id);
    if (state == NULL) return 0;
    state->animation_ids = members;
    state->animation_count = count;
    state->base.has_character = state->base.has_root_entity = 1;
    state->base.character = nmo_ref_from_id(character);
    state->base.root_entity = nmo_ref_from_id(root);
    state->base.flags = CKANIMATION_SUBANIMSSORTED; /* Load must invalidate this saved hint. */
    return id;
}

static float x(const nmo_engine_t *engine, nmo_object_id_t target)
{
    float matrix[16];
    return nmo_engine_entity_world_matrix(engine, target, matrix) ? matrix[12] : NAN;
}

static const char *resolve_file(void *data, const char *name)
{
    (void)name;
    return data;
}

static void global_playback(engine_fixture_t *f, nmo_object_id_t keyed)
{
    f->script_id = fixture_add_script(f, "LOD Script", &f->script_in);
    fixture_begin_edit(f);
    nmo_object_id_t play = fixture_block(f, NMO_GUID(0x1c9236e1,0x42f40996), "Play");
    ASSERT_TRUE(play != 0);
    fixture_link(f, f->script_in, BLOCK_IN(f, play, 0), 0);
    char id[32];
    snprintf(id, sizeof(id), "%u", keyed);
    const uint32_t pins[] = {0,1,3};
    const char *values[] = {id,"8","FALSE"};
    for (size_t i = 0; i < COUNT(pins); i++) {
        nmo_object_id_t source = 0;
        ASSERT_EQ(NMO_OK, nmo_script_edit_ensure_input_parameter_source(f->tx, BLOCK_PIN(f, play, pins[i]), &source));
        ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_value(f->tx, source, values[i]));
    }
    fixture_commit(f, NULL);
    nmo_beobject_state_t *driver = fixture_state(f, f->owner_id);
    driver->has_single_activity = 1;
    driver->single_activity_flags = CK_SCENEOBJECT_START_ACTIVATE;
    nmo_behavior_state_t *script = fixture_state(f, f->script_id);
    script->has_single_activity = true;
    script->single_activity_flags = CK_SCENEOBJECT_START_ACTIVATE | CK_SCENEOBJECT_START_RESET;
}

TEST(engine_animation_lod, loaded_global_playback_uses_character_lod_and_render_feedback_in_all_formats)
{
    const nmo_objectanimation_format_t formats[] = {CKOBJANIM_FORMAT_CONTROLLERS,
        CKOBJANIM_FORMAT_NEWDATA,CKOBJANIM_FORMAT_LEGACY,CKOBJANIM_FORMAT_SHARED};
    for (size_t c = 0; c < COUNT(formats); c++) {
        engine_fixture_t f;
        fixture_begin_document(&f);
        nmo_object_id_t character = fixture_create(&f, NMO_CID_CHARACTER, "LOD Character");
        nmo_character_state_t *actor = fixture_state(&f, character);
        nmo_object_id_t root = entity(&f, "LOD Root", character), floor = entity(&f, "LOD Floor", character);
        nmo_object_id_t low = entity(&f, "LOD Low", character), high = entity(&f, "LOD High", character);
        actor->floor_ref = nmo_ref_from_id(floor);
        nmo_object_id_t a = curve(&f, "Low Curve", low, 0,2), b = curve(&f, "High Curve", high, 0,20);
        nmo_object_id_t r = curve(&f, "Root Curve", root, 0,1), floor_curve = curve(&f, "Floor Curve", floor, 0,2);
        nmo_objectanimation_state_t *state = fixture_state(&f, b);
        state->format = formats[c];
        if (formats[c] == CKOBJANIM_FORMAT_SHARED) {
            nmo_object_id_t owner = curve(&f, "Shared High Keys", 0, 0,20);
            nmo_objectanimation_state_t *keys = fixture_state(&f, owner);
            keys->flags = CK_OBJECTANIMATION_IGNOREPOS;
            state->has_shared_anim = 1;
            state->shared_anim = nmo_ref_from_id(owner);
            state->controller_count = 0;
            state->controllers = NULL;
        }
        if (formats[c] == CKOBJANIM_FORMAT_LEGACY) {
            nmo_object_t *object = nmo_object_repository_find_by_id(f.repo, b);
            object->chunk = nmo_chunk_create(nmo_document_internal_arena(f.document));
            ASSERT_NOT_NULL(object->chunk);
            object->chunk->class_id = NMO_CID_OBJECTANIMATION;
            object->chunk->data_version = 0;
        }
        nmo_ref_t members[] = {nmo_ref_from_id(a),nmo_ref_from_id(b),nmo_ref_from_id(floor_curve),nmo_ref_from_id(r)};
        nmo_ref_t saved[COUNT(members)];
        memcpy(saved, members, sizeof(saved));
        nmo_object_id_t keyed = group(&f, character, root, members, COUNT(members));
        nmo_keyedanimation_state_t *keyed_state = fixture_state(&f, keyed);
        keyed_state->base.has_data = keyed_state->base.has_length = 1;
        keyed_state->base.frame_rate = 30;
        keyed_state->base.length = 8;
        global_playback(&f, keyed);
        const char *path = NMO_TEST_SCRATCH_FILE("engine_animation_lod.cmo");
        ASSERT_EQ(NMO_OK, nmo_document_internal_save_file(f.document, path, NULL, NULL));
        engine_fixture_t host;
        fixture_begin_document(&host);
        fixture_begin_edit(&host);
        fixture_commit(&host, NULL);
        ASSERT_EQ(NMO_OK, nmo_engine_start(host.engine, NMO_ENGINE_START_ALL));
        nmo_engine_set_file_resolver(host.engine, resolve_file, (void *)path);
        int32_t file = -1;
        ASSERT_EQ(NMO_OK, nmo_engine_load(host.engine, "lod.cmo", true, &file));
        ASSERT_TRUE(file > 0);
        nmo_object_id_t loaded_character = nmo_engine_object_named(host.engine, "LOD Character", NMO_CID_CHARACTER);
        nmo_object_id_t loaded_root = nmo_engine_object_named(host.engine, "LOD Root", NMO_CID_3DENTITY);
        nmo_object_id_t loaded_floor = nmo_engine_object_named(host.engine, "LOD Floor", NMO_CID_3DENTITY);
        nmo_object_id_t loaded_low = nmo_engine_object_named(host.engine, "LOD Low", NMO_CID_3DENTITY);
        nmo_object_id_t loaded_high = nmo_engine_object_named(host.engine, "LOD High", NMO_CID_3DENTITY);
        ASSERT_TRUE(loaded_character != 0 && loaded_character != character);
        ASSERT_TRUE(loaded_root != 0 && loaded_floor != 0 && loaded_low != 0 && loaded_high != 0);
        ASSERT_EQ(NMO_OK, nmo_engine_step(host.engine, 2));
        ASSERT_EQ(NMO_OK, nmo_engine_step(host.engine, 2));
        ASSERT_FLOAT_EQ(0.25f, x(host.engine, loaded_root), 0.00001f);
        ASSERT_FLOAT_EQ(0.5f, x(host.engine, loaded_floor), 0.00001f);
        ASSERT_FLOAT_EQ(0, x(host.engine, loaded_low), 0);
        ASSERT_FLOAT_EQ(0, x(host.engine, loaded_high), 0);
        nmo_engine_frame_t frame;
        ASSERT_EQ(NMO_OK, nmo_engine_render_frame(host.engine, &frame));
        ASSERT_EQ(NMO_OK, nmo_engine_step(host.engine, 2));
        ASSERT_FLOAT_EQ(10, x(host.engine, loaded_high), 0.00001f);
        ASSERT_FLOAT_EQ(1, x(host.engine, loaded_low), 0.00001f);
        ASSERT_EQ(NMO_OK, nmo_engine_step(host.engine, 2));
        ASSERT_FLOAT_EQ(0.75f, x(host.engine, loaded_root), 0.00001f);
        ASSERT_FLOAT_EQ(1.5f, x(host.engine, loaded_floor), 0.00001f);
        ASSERT_FLOAT_EQ(10, x(host.engine, loaded_high), 0.00001f);
        ASSERT_FLOAT_EQ(1, x(host.engine, loaded_low), 0.00001f);
        ASSERT_TRUE(eng_character_set_animation_lod(host.engine, loaded_character, 0.5f));
        ASSERT_EQ(NMO_OK, nmo_engine_render_frame(host.engine, &frame));
        ASSERT_EQ(NMO_OK, nmo_engine_step(host.engine, 2));
        ASSERT_FLOAT_EQ(1, x(host.engine, loaded_root), 0.00001f);
        ASSERT_FLOAT_EQ(2, x(host.engine, loaded_floor), 0.00001f);
        ASSERT_FLOAT_EQ(20, x(host.engine, loaded_high), 0.00001f);
        ASSERT_FLOAT_EQ(1, x(host.engine, loaded_low), 0.00001f);
        ASSERT_FLOAT_EQ(0, x(host.engine, host.owner_id), 0);
        ASSERT_EQ(0, memcmp(saved, members, sizeof(saved)));
        ASSERT_EQ(0u, actor->base.moveable_flags & VX_MOVEABLE_CHARACTERRENDERED);
        nmo_object_id_t loaded_curve = nmo_engine_object_named(host.engine, "High Curve", NMO_CID_OBJECTANIMATION);
        eng_animation_source_t source;
        ASSERT_TRUE(eng_animation_source(host.engine, loaded_curve, &source));
        ASSERT_EQ(formats[c], source.state->format);
        ASSERT_FLOAT_EQ(20, eng_animation_contribution(host.engine, loaded_curve), 0);
        fixture_end(&host);
        fixture_end(&f);
        remove(path);
    }
}

TEST(engine_animation_lod, lod_block_uses_camera_space_and_preserves_native_clamping)
{
    const float cases[][5] = { /* World x, min distance, max distance, min LOD, expected. */
        {300,0,200,0,.5f}, {50,0,200,0,.875f}, {700,0,200,.25f,.25f},
        {300,150,200,0,1}, {300,100,100,0,.6f}, {500,100,100,0,0},
        {100,100,100,0,1}, {300,0,200,1.25f,1.25f},
    };
    for (size_t i = 0; i < COUNT(cases); i++) {
        engine_fixture_t f;
        fixture_begin_document(&f);
        nmo_object_id_t actor = fixture_create(&f,NMO_CID_CHARACTER,"Character");
        ((nmo_3dentity_state_t *)fixture_state(&f,actor))->world_matrix[12] = cases[i][0];
        nmo_object_id_t camera = fixture_create(&f,NMO_CID_CAMERA,"Camera");
        nmo_3dentity_state_t *view = fixture_state(&f,camera);
        view->world_matrix[12] = 100; view->world_matrix[0] = 2;
        controls(&f);
        nmo_object_id_t attach = fixture_block(&f,NMO_GUID(0x368f0ab1,0x2d8957e4),"Camera");
        nmo_object_id_t lod = fixture_block(&f,GUID_LOD,"LOD");
        fixture_input_int(&f,fixture_target(&f,attach),(int32_t)camera);
        fixture_input_int(&f,fixture_target(&f,lod),(int32_t)actor);
        for (uint32_t pin = 0; pin < 3; pin++) input_float(&f,lod,pin,cases[i][pin+1]);
        fixture_link(&f,f.script_in,BLOCK_IN(&f,attach,0),0);
        fixture_link(&f,BLOCK_OUT(&f,attach,0),BLOCK_IN(&f,lod,0),0);
        nmo_engine_options_t options = nmo_engine_options_default(); options.fail_on = NMO_ENGINE_FAIL_ALL;
        fixture_commit(&f,&options);
        ASSERT_TRUE(eng_character_set_animation_lod(f.engine,actor,.6f));
        ASSERT_EQ(NMO_OK,nmo_engine_start(f.engine,NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_OK,nmo_engine_step(f.engine,0));
        ASSERT_EQ(1u,runs(&f,lod));
        ASSERT_FLOAT_EQ(cases[i][4],eng_character_animation_lod(f.engine,actor),1e-6f);
        fixture_end(&f);
    }
}

TEST(engine_animation_lod, floor_block_reorders_live_channels_and_null_input_keeps_the_reference)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t actor = fixture_create(&f,NMO_CID_CHARACTER,"Character");
    nmo_character_state_t *state = fixture_state(&f,actor);
    state->base.moveable_flags |= VX_MOVEABLE_CHARACTERRENDERED;
    nmo_object_id_t root = entity(&f,"Root",actor), low = entity(&f,"Low",actor), floor = entity(&f,"Floor",actor);
    nmo_ref_t members[] = {nmo_ref_from_id(curve(&f,"Low Curve",low,0,2)),
        nmo_ref_from_id(curve(&f,"Floor Curve",floor,0,4)),nmo_ref_from_id(curve(&f,"Root Curve",root,0,1))};
    nmo_object_id_t keyed = group(&f,actor,root,members,COUNT(members));
    controls(&f);
    nmo_object_id_t set = fixture_block(&f,GUID_FLOOR,"Floor");
    nmo_object_id_t empty = fixture_block(&f,GUID_FLOOR,"Null Floor");
    nmo_object_id_t lod = fixture_block(&f,GUID_LOD,"LOD");
    nmo_object_id_t pose = fixture_block(&f,NMO_GUID(0x120127aa,0x960added),"Pose");
    const nmo_object_id_t blocks[] = {set,empty,lod,pose};
    for (size_t i = 0; i < COUNT(blocks); i++) {
        fixture_input_int(&f,fixture_target(&f,blocks[i]),(int32_t)actor);
        fixture_link(&f,i == 0 ? f.script_in : BLOCK_OUT(&f,blocks[i-1],0),BLOCK_IN(&f,blocks[i],0),0);
    }
    fixture_input_int(&f,BLOCK_PIN(&f,set,0),(int32_t)floor);
    fixture_input_int(&f,BLOCK_PIN(&f,empty,0),0);
    input_float(&f,lod,0,-100); input_float(&f,lod,1,-50); input_float(&f,lod,2,0);
    input_float(&f,pose,0,.5f); fixture_input_int(&f,BLOCK_PIN(&f,pose,1),(int32_t)keyed);
    fixture_commit(&f,NULL);
    ASSERT_EQ(NMO_OK,nmo_engine_start(f.engine,NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK,nmo_engine_step(f.engine,0));
    ASSERT_EQ(floor,eng_character_floor_reference(f.engine,actor));
    ASSERT_EQ(1u,runs(&f,empty)); ASSERT_EQ(1u,runs(&f,pose));
    ASSERT_FLOAT_EQ(0,eng_character_animation_lod(f.engine,actor),0);
    ASSERT_FLOAT_EQ(.5f,x(f.engine,root),0); ASSERT_FLOAT_EQ(2,x(f.engine,floor),0); ASSERT_FLOAT_EQ(0,x(f.engine,low),0);
    ASSERT_TRUE(eng_character_set_floor_reference(f.engine,actor,low));
    ASSERT_TRUE(eng_animation_set_step(f.engine,keyed,1));
    ASSERT_FLOAT_EQ(1,x(f.engine,root),0); ASSERT_FLOAT_EQ(2,x(f.engine,low),0); ASSERT_FLOAT_EQ(2,x(f.engine,floor),0);
    ASSERT_EQ(0u,nmo_ref_runtime_id(&state->floor_ref));
    nmo_engine_destroy_object(f.engine,low);
    ASSERT_EQ(0u,eng_character_floor_reference(f.engine,actor));
    ASSERT_TRUE(eng_animation_set_step(f.engine,keyed,.75f));
    ASSERT_FLOAT_EQ(.75f,x(f.engine,root),0); ASSERT_FLOAT_EQ(2,x(f.engine,floor),0);
    ASSERT_TRUE(eng_character_set_floor_reference(f.engine,actor,0));
    ASSERT_FALSE(eng_character_set_floor_reference(f.engine,actor,keyed));
    fixture_end(&f);
}

TEST(engine_animation_lod, character_lod_and_floor_blocks_reject_non_character_targets)
{
    const nmo_guid_t guids[] = {GUID_LOD,GUID_FLOOR};
    for (size_t i = 0; i < COUNT(guids); i++) {
        engine_fixture_t f;
        fixture_begin_document(&f); controls(&f);
        nmo_object_id_t bad = fixture_block(&f,guids[i],"Invalid Target");
        fixture_input_int(&f,fixture_target(&f,bad),(int32_t)f.owner_id);
        fixture_link(&f,f.script_in,BLOCK_IN(&f,bad,0),0);
        nmo_engine_options_t options = nmo_engine_options_default(); options.fail_on = NMO_ENGINE_FAIL_ALL;
        fixture_commit(&f,&options);
        ASSERT_EQ(NMO_OK,nmo_engine_start(f.engine,NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_ERR_VALIDATION_FAILED,nmo_engine_step(f.engine,0));
        nmo_engine_event_t event;
        ASSERT_TRUE(nmo_engine_failure(f.engine,&event));
        ASSERT_EQ(bad,event.behavior_id); ASSERT_EQ(NMO_ENGINE_BR_OWNERERROR,event.result);
        fixture_end(&f);
    }
}

TEST_MAIN_BEGIN()
REGISTER_TEST(engine_animation_lod, loaded_global_playback_uses_character_lod_and_render_feedback_in_all_formats);
REGISTER_TEST(engine_animation_lod, lod_block_uses_camera_space_and_preserves_native_clamping);
REGISTER_TEST(engine_animation_lod, floor_block_reorders_live_channels_and_null_input_keeps_the_reference);
REGISTER_TEST(engine_animation_lod, character_lod_and_floor_blocks_reject_non_character_targets);
TEST_MAIN_END()
