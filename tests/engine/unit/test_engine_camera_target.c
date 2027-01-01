#include "engine_fixture.h"
#include "engine/engine_internal.h"
#include "engine/nmo_engine_render.h"
#include "engine/sdk/nmo_engine_camera.h"
#include "object/builtin/nmo_targetcamera_schemas.h"
#include "object/builtin/nmo_parameterin_schemas.h"

#include <math.h>
#include <stdio.h>

typedef struct target_fixture {
    engine_fixture_t f;
    nmo_object_id_t camera, second_camera, first, second, child, derived, block, after, camera_value, target_value;
} target_fixture_t;

static void place(target_fixture_t *g, nmo_object_id_t id, eng_vector_t p, nmo_object_id_t parent)
{
    nmo_3dentity_state_t *state = fixture_state(&g->f,id); ASSERT_NOT_NULL(state);
    state->has_entityndata_chunk = 1; state->parent = nmo_ref_from_id(parent);
    state->world_matrix[12] = p.x; state->world_matrix[13] = p.y; state->world_matrix[14] = p.z;
}

static void begin(target_fixture_t *g, bool attached)
{
    memset(g,0,sizeof(*g)); fixture_begin_document(&g->f);
    g->camera = fixture_create(&g->f,NMO_CID_TARGETCAMERA,"Target Camera"); g->second_camera = fixture_create(&g->f,NMO_CID_TARGETCAMERA,"Other Target Camera");
    g->first = fixture_create(&g->f,NMO_CID_3DENTITY,"First Aim"); g->second = fixture_create(&g->f,NMO_CID_3DENTITY,"Second Aim");
    g->child = fixture_create(&g->f,NMO_CID_3DENTITY,"Aim Child"); g->derived = fixture_create(&g->f,NMO_CID_CAMERA,"Derived Entity");
    ASSERT_TRUE(g->camera && g->second_camera && g->first && g->second && g->child && g->derived);
    place(g,g->camera,(eng_vector_t){0,0,0},0); place(g,g->second_camera,(eng_vector_t){0,0,0},0);
    place(g,g->first,(eng_vector_t){10,0,10},0); place(g,g->second,(eng_vector_t){-10,0,10},0); place(g,g->child,(eng_vector_t){11,2,13},g->first);
    place(g,g->derived,(eng_vector_t){20,5,30},0);
    nmo_targetcamera_state_t *camera = fixture_state(&g->f,g->camera);
    camera->has_target = attached; camera->target = nmo_ref_from_id(attached ? g->first : 0);
    ((nmo_3dentity_state_t *)fixture_state(&g->f,g->first))->entity_flags = attached ? CK_3DENTITY_TARGETCAMERA : CK_3DENTITY_FRAME;
    ((nmo_3dentity_state_t *)fixture_state(&g->f,g->second))->entity_flags = CK_3DENTITY_FRAME | CK_3DENTITY_TARGETLIGHT;
    g->f.script_id = fixture_add_script(&g->f,"Camera Target Script",&g->f.script_in); ASSERT_TRUE(g->f.script_id != 0); fixture_begin_edit(&g->f);
}

static void ready(target_fixture_t *g)
{
    nmo_engine_options_t options = nmo_engine_options_default(); options.fail_on = NMO_ENGINE_FAIL_ALL;
    fixture_commit_nop(&g->f,&options); ASSERT_EQ(NMO_OK,nmo_engine_start(g->f.engine,NMO_ENGINE_START_ALL)); eng_render_attach_camera(g->f.engine, g->camera);
}

static uint32_t flags(nmo_engine_t *engine, nmo_object_id_t id)
{
    int32_t index = eng_entity_index(engine,id); return index >= 0 ? eng_entity_at(engine, index)->entity_flags : 0;
}

static void direction(target_fixture_t *g, eng_vector_t expected)
{
    nmo_engine_frame_t view; ASSERT_EQ(NMO_OK,nmo_engine_render_frame(g->f.engine,&view)); ASSERT_EQ(g->camera,view.camera);
    ASSERT_TRUE(isfinite(view.view[8]) && isfinite(view.view[9]) && isfinite(view.view[10]));
    ASSERT_FLOAT_EQ(expected.x,view.view[8],1e-5f); ASSERT_FLOAT_EQ(expected.y,view.view[9],1e-5f); ASSERT_FLOAT_EQ(expected.z,view.view[10],1e-5f);
}

TEST(engine_camera_target, runtime_targets_override_file_references_and_follow_moving_entities_without_document_changes)
{
    target_fixture_t g; begin(&g,true); ready(&g); float h = sqrtf(.5f);
    ASSERT_EQ(g.first,eng_camera_target(g.f.engine,g.camera)); direction(&g,(eng_vector_t){h,0,h});
    ASSERT_TRUE(eng_set_camera_target(g.f.engine,g.camera,g.second)); direction(&g,(eng_vector_t){-h,0,h});
    eng_vector_t moved = {0,10,10}; eng_entity_set_position(g.f.engine,eng_entity_index(g.f.engine,g.second),&moved,-1,false); direction(&g,(eng_vector_t){0,h,h});
    const nmo_targetcamera_state_t *source = fixture_state(&g.f,g.camera); ASSERT_EQ(g.first,nmo_ref_runtime_id(&source->target));
    ASSERT_EQ(CK_3DENTITY_TARGETCAMERA,((nmo_3dentity_state_t *)fixture_state(&g.f,g.first))->entity_flags);
    nmo_engine_t *other = NULL; ASSERT_EQ(NMO_OK,nmo_engine_create(g.f.document,NULL,&other)); ASSERT_EQ(NMO_OK,nmo_engine_start(other,NMO_ENGINE_START_ALL));
    ASSERT_EQ(g.first,eng_camera_target(other,g.camera)); nmo_engine_destroy(other); fixture_end(&g.f);
}

TEST(engine_camera_target, attaching_detaching_and_self_assignments_keep_native_target_flags)
{
    target_fixture_t g; begin(&g,false); ready(&g);
    ASSERT_TRUE(eng_set_camera_target(g.f.engine,g.camera,g.first)); ASSERT_EQ(CK_3DENTITY_TARGETCAMERA,flags(g.f.engine,g.first));
    ASSERT_TRUE(eng_set_camera_target(g.f.engine,g.camera,g.camera)); ASSERT_EQ(g.first,eng_camera_target(g.f.engine,g.camera));
    ASSERT_TRUE(eng_set_camera_target(g.f.engine,g.camera,g.second)); ASSERT_EQ(CK_3DENTITY_FRAME,flags(g.f.engine,g.first));
    ASSERT_EQ(CK_3DENTITY_TARGETCAMERA | CK_3DENTITY_TARGETLIGHT,flags(g.f.engine,g.second));
    ASSERT_TRUE(eng_set_camera_target(g.f.engine,g.camera,0)); ASSERT_EQ(0u,eng_camera_target(g.f.engine,g.camera));
    ASSERT_EQ(CK_3DENTITY_FRAME | CK_3DENTITY_TARGETLIGHT,flags(g.f.engine,g.second));
    ASSERT_FALSE(eng_set_camera_target(g.f.engine,g.derived,g.first)); fixture_end(&g.f);
}

TEST(engine_camera_target, clearing_a_file_target_stays_cleared_and_repeating_the_same_target_does_not_repair_flags)
{
    target_fixture_t g; begin(&g,true); ready(&g);
    ASSERT_TRUE(eng_set_camera_target(g.f.engine,g.camera,0)); ASSERT_EQ(0u,eng_camera_target(g.f.engine,g.camera));
    ASSERT_TRUE(eng_set_camera_target(g.f.engine,g.camera,g.first));
    eng_entity_at(g.f.engine, eng_entity_index(g.f.engine,g.first))->entity_flags = CK_3DENTITY_FRAME;
    ASSERT_TRUE(eng_set_camera_target(g.f.engine,g.camera,g.first)); ASSERT_EQ(CK_3DENTITY_FRAME,flags(g.f.engine,g.first));
    fixture_end(&g.f);
}

TEST(engine_camera_target, deleting_a_target_clears_all_attachments_and_deleting_a_camera_releases_its_target)
{
    target_fixture_t g; begin(&g,true); ready(&g);
    ASSERT_TRUE(eng_set_camera_target(g.f.engine,g.second_camera,g.first)); nmo_engine_destroy_object(g.f.engine,g.first);
    ASSERT_EQ(0u,eng_camera_target(g.f.engine,g.camera)); ASSERT_EQ(0u,eng_camera_target(g.f.engine,g.second_camera));
    ASSERT_TRUE(eng_set_camera_target(g.f.engine,g.camera,g.second)); nmo_engine_destroy_object(g.f.engine,g.camera);
    ASSERT_TRUE(eng_entity_index(g.f.engine,g.second) >= 0); ASSERT_EQ(CK_3DENTITY_FRAME | CK_3DENTITY_TARGETLIGHT,flags(g.f.engine,g.second));
    ASSERT_FALSE(eng_set_camera_target(g.f.engine,g.camera,g.second)); fixture_end(&g.f);
}

static void position(target_fixture_t *g, nmo_object_id_t id, eng_vector_t expected)
{
    float world[16]; ASSERT_TRUE(nmo_engine_entity_world_matrix(g->f.engine,id,world)); ASSERT_TRUE(isfinite(world[12]) && isfinite(world[13]) && isfinite(world[14]));
    ASSERT_FLOAT_EQ(expected.x,world[12],1e-5f); ASSERT_FLOAT_EQ(expected.y,world[13],1e-5f); ASSERT_FLOAT_EQ(expected.z,world[14],1e-5f);
}

TEST(engine_camera_target, default_copies_bring_the_runtime_target_and_remap_it_instead_of_the_file_target)
{
    target_fixture_t g; begin(&g,true); ready(&g); ASSERT_TRUE(eng_set_camera_target(g.f.engine,g.camera,g.second));
    nmo_object_id_t copy = 0; ASSERT_EQ(NMO_OK,nmo_engine_copy_objects(g.f.engine,&g.camera,1,false,&copy)); nmo_object_id_t target = eng_camera_target(g.f.engine,copy);
    ASSERT_TRUE(target != 0 && target != g.first && target != g.second); ASSERT_EQ(NMO_CID_3DENTITY,nmo_engine_object_class(g.f.engine,target));
    position(&g,target,(eng_vector_t){-10,0,10}); ASSERT_EQ(CK_3DENTITY_TARGETCAMERA | CK_3DENTITY_TARGETLIGHT,flags(g.f.engine,target));
    /* Native remapping detaches the intermediate reference to the original target. */
    ASSERT_EQ(CK_3DENTITY_FRAME | CK_3DENTITY_TARGETLIGHT,flags(g.f.engine,g.second));
    nmo_engine_destroy_object(g.f.engine,g.second); ASSERT_EQ(0u,eng_camera_target(g.f.engine,g.camera)); ASSERT_EQ(target,eng_camera_target(g.f.engine,copy));
    nmo_engine_destroy_object(g.f.engine,copy); ASSERT_EQ(CK_3DENTITY_FRAME | CK_3DENTITY_TARGETLIGHT,flags(g.f.engine,target)); fixture_end(&g.f);
}

TEST(engine_camera_target, copies_without_target_dependencies_share_the_live_target_and_keep_native_unreferenced_flags)
{
    target_fixture_t g; begin(&g,true); ready(&g); ASSERT_TRUE(eng_set_camera_target(g.f.engine,g.camera,g.second));
    eng_dependencies_t deps = {.flags = 1}; nmo_object_id_t copy = 0; ASSERT_EQ(NMO_OK,eng_copy_objects(g.f.engine,&g.camera,1,&deps,false,false,&copy));
    ASSERT_EQ(g.second,eng_camera_target(g.f.engine,copy)); ASSERT_TRUE(eng_set_camera_target(g.f.engine,copy,0));
    ASSERT_EQ(g.second,eng_camera_target(g.f.engine,g.camera)); ASSERT_EQ(CK_3DENTITY_FRAME | CK_3DENTITY_TARGETLIGHT,flags(g.f.engine,g.second));
    ASSERT_TRUE(eng_set_camera_target(g.f.engine,g.camera,g.second)); ASSERT_EQ(CK_3DENTITY_FRAME | CK_3DENTITY_TARGETLIGHT,flags(g.f.engine,g.second)); fixture_end(&g.f);
}

TEST(engine_camera_target, cleared_runtime_targets_are_not_resurrected_by_copying_or_used_as_dependencies)
{
    target_fixture_t g; begin(&g,true); ready(&g); ASSERT_TRUE(eng_set_camera_target(g.f.engine,g.camera,0));
    size_t before = eng_entity_count(g.f.engine); nmo_object_id_t copy = 0; ASSERT_EQ(NMO_OK,nmo_engine_copy_objects(g.f.engine,&g.camera,1,false,&copy));
    ASSERT_EQ(before+1,eng_entity_count(g.f.engine)); ASSERT_EQ(0u,eng_camera_target(g.f.engine,copy)); fixture_end(&g.f);
}

TEST(engine_camera_target, custom_delete_dependencies_use_the_runtime_target_and_leave_the_file_target_alive)
{
    target_fixture_t g; begin(&g,true); ready(&g); ASSERT_TRUE(eng_set_camera_target(g.f.engine,g.camera,g.second));
    eng_dependencies_t deps = {0}; deps.classes[NMO_CID_TARGETCAMERA] = 1;
    eng_destroy_objects(g.f.engine,&g.camera,1,&deps); ASSERT_EQ(-1,eng_entity_index(g.f.engine,g.camera)); ASSERT_EQ(-1,eng_entity_index(g.f.engine,g.second));
    ASSERT_TRUE(eng_entity_index(g.f.engine,g.first) >= 0); fixture_end(&g.f);
}

TEST(engine_camera_target, initial_conditions_restore_runtime_attachments_without_replaying_target_flag_setters)
{
    target_fixture_t g; begin(&g,true); ready(&g); eng_add_to_level_scene(g.f.engine,g.camera); eng_save_ic(g.f.engine,g.camera);
    ASSERT_TRUE(eng_set_camera_target(g.f.engine,g.camera,g.second));
    uint32_t first_flags = flags(g.f.engine,g.first), second_flags = flags(g.f.engine,g.second);
    eng_restore_ic(g.f.engine,g.camera); ASSERT_EQ(g.first,eng_camera_target(g.f.engine,g.camera));
    ASSERT_EQ(first_flags,flags(g.f.engine,g.first)); ASSERT_EQ(second_flags,flags(g.f.engine,g.second));
    ASSERT_TRUE(eng_set_camera_target(g.f.engine,g.camera,0)); eng_save_ic(g.f.engine,g.camera);
    ASSERT_TRUE(eng_set_camera_target(g.f.engine,g.camera,g.second)); eng_restore_ic(g.f.engine,g.camera); ASSERT_EQ(0u,eng_camera_target(g.f.engine,g.camera));
    fixture_end(&g.f);
}

TEST(engine_camera_target, serialized_target_initial_values_restore_both_nonnull_and_explicit_null_references)
{
    target_fixture_t g; begin(&g,true); ready(&g); eng_add_to_level_scene(g.f.engine,g.camera);
    for (int clear = 0; clear < 2; clear++) {
        nmo_targetcamera_state_t saved = *(nmo_targetcamera_state_t *)fixture_state(&g.f,g.camera);
        saved.has_target = !clear; saved.target = nmo_ref_from_id(clear ? 0 : g.second);
        nmo_arena_t *arena = nmo_document_internal_arena(g.f.document); nmo_chunk_t *chunk = nmo_chunk_create(arena); ASSERT_NOT_NULL(chunk); chunk->class_id = NMO_CID_TARGETCAMERA;
        nmo_serialize_context_t context = nmo_serialize_context_create_nonfile(arena,g.f.repo,CK_STATESAVE_TCAMERAONLY);
        ASSERT_EQ(NMO_OK,nmo_chunk_start_write(chunk)); ASSERT_EQ(NMO_OK,nmo_targetcamera_vtable.serialize(&saved,chunk,NULL,&context)); nmo_chunk_close(chunk);
        ASSERT_EQ(NMO_OK,eng_load_ic(g.f.engine,g.camera,chunk)); ASSERT_TRUE(eng_set_camera_target(g.f.engine,g.camera,g.first));
        eng_restore_ic(g.f.engine,g.camera); ASSERT_EQ(clear ? 0u : g.second,eng_camera_target(g.f.engine,g.camera));
    }
    const nmo_targetcamera_state_t *document = fixture_state(&g.f,g.camera); ASSERT_EQ(g.first,nmo_ref_runtime_id(&document->target)); fixture_end(&g.f);
}

TEST(engine_camera_target, partial_initial_values_without_target_sections_keep_the_current_attachment)
{
    target_fixture_t g; begin(&g,true); ready(&g); eng_add_to_level_scene(g.f.engine,g.camera);
    nmo_chunk_t *chunk = nmo_chunk_create(nmo_document_internal_arena(g.f.document)); ASSERT_NOT_NULL(chunk); chunk->class_id = NMO_CID_TARGETCAMERA;
    ASSERT_EQ(NMO_OK,nmo_chunk_start_write(chunk)); ASSERT_EQ(NMO_OK,nmo_chunk_write_identifier(chunk,CK_STATESAVE_OBJECTHIDDEN)); nmo_chunk_close(chunk);
    ASSERT_EQ(NMO_OK,eng_load_ic(g.f.engine,g.camera,chunk)); ASSERT_TRUE(eng_set_camera_target(g.f.engine,g.camera,g.second)); eng_restore_ic(g.f.engine,g.camera);
    ASSERT_EQ(g.second,eng_camera_target(g.f.engine,g.camera)); fixture_end(&g.f);
}

TEST(engine_camera_target, malformed_target_initial_values_preserve_the_previous_saved_attachment)
{
    target_fixture_t g; begin(&g,true); ready(&g); eng_add_to_level_scene(g.f.engine,g.camera); eng_save_ic(g.f.engine,g.camera);
    nmo_chunk_t *chunk = nmo_chunk_create(nmo_document_internal_arena(g.f.document)); ASSERT_NOT_NULL(chunk); chunk->class_id = NMO_CID_TARGETCAMERA;
    ASSERT_EQ(NMO_OK,nmo_chunk_start_write(chunk)); ASSERT_EQ(NMO_OK,nmo_chunk_write_identifier(chunk,CK_STATESAVE_TCAMERATARGET)); nmo_chunk_close(chunk);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK,eng_load_ic(g.f.engine,g.camera,chunk)); ASSERT_TRUE(eng_set_camera_target(g.f.engine,g.camera,g.second));
    eng_restore_ic(g.f.engine,g.camera); ASSERT_EQ(g.first,eng_camera_target(g.f.engine,g.camera)); fixture_end(&g.f);
}

TEST(engine_camera_target, restoring_a_deleted_initial_target_detaches_the_live_reference_without_replaying_flags)
{
    target_fixture_t g; begin(&g,true); ready(&g); eng_add_to_level_scene(g.f.engine,g.camera); eng_save_ic(g.f.engine,g.camera);
    nmo_engine_destroy_object(g.f.engine,g.first); ASSERT_TRUE(eng_set_camera_target(g.f.engine,g.camera,g.second));
    eng_restore_ic(g.f.engine,g.camera); ASSERT_EQ(0u,eng_camera_target(g.f.engine,g.camera));
    ASSERT_EQ(CK_3DENTITY_TARGETCAMERA | CK_3DENTITY_TARGETLIGHT,flags(g.f.engine,g.second)); fixture_end(&g.f);
}

TEST(engine_camera_target, deferred_deletion_clears_targets_when_the_frame_releases_the_object)
{
    target_fixture_t g; begin(&g,true); ready(&g); g.f.engine->dynamic.defer = true;
    nmo_engine_destroy_object(g.f.engine,g.first); ASSERT_EQ(g.first,eng_camera_target(g.f.engine,g.camera));
    ASSERT_EQ(NMO_OK,nmo_engine_step(g.f.engine,0)); ASSERT_EQ(-1,eng_entity_index(g.f.engine,g.first)); ASSERT_EQ(0u,eng_camera_target(g.f.engine,g.camera)); fixture_end(&g.f);
}

TEST(engine_camera_target, a_camera_is_the_worlds_alone)
{
    target_fixture_t g; begin(&g,true);
    /* The other camera's file keeps its members in the older sections, one a member */
    nmo_camera_state_t *file = fixture_state(&g.f,g.second_camera); file->has_cameraonly_chunk = 0; file->has_fov_chunk = 1;
    ready(&g); nmo_engine_t *engine = g.f.engine; nmo_world_t *world = nmo_engine_world(engine);
    ASSERT_TRUE(nmo_engine_camera_set_fov(engine,g.camera,.75f));
    ASSERT_TRUE(nmo_engine_camera_set_orthographic_zoom(engine,g.camera,2));
    ASSERT_TRUE(nmo_engine_camera_set_projection(engine,g.camera,CK_ORTHOGRAPHICPROJECTION));
    nmo_engine_camera_set_clipping(engine,g.camera,.5f,900);
    ASSERT_TRUE(nmo_engine_camera_set_target(engine,g.camera,g.second));

    /* What the engine writes is the world's CKCamera and CKTargetCamera layers, marked for a save */
    const nmo_camera_state_t *state = nmo_world_get(world,g.camera,NMO_CID_CAMERA); ASSERT_NOT_NULL(state);
    ASSERT_FLOAT_EQ(.75f,state->fov,0); ASSERT_FLOAT_EQ(2,state->orthographic_zoom,0);
    ASSERT_EQ((uint32_t)CK_ORTHOGRAPHICPROJECTION,state->projection_type);
    ASSERT_FLOAT_EQ(.5f,state->near_plane,0); ASSERT_FLOAT_EQ(900,state->far_plane,0);
    ASSERT_TRUE(state->has_cameraonly_chunk);
    const nmo_targetcamera_state_t *target = nmo_world_get(world,g.camera,NMO_CID_TARGETCAMERA); ASSERT_NOT_NULL(target);
    ASSERT_TRUE(target->has_target); ASSERT_EQ(g.second,nmo_world_ref(world,g.camera,&target->target));
    ASSERT_EQ(g.second,nmo_engine_camera_target(engine,g.camera));
    nmo_engine_camera_set_clipping(engine,g.second_camera,2,300);
    const nmo_camera_state_t *older = nmo_world_get(world,g.second_camera,NMO_CID_CAMERA); ASSERT_NOT_NULL(older);
    ASSERT_TRUE(older->has_planes_chunk); ASSERT_FALSE(older->has_cameraonly_chunk);
    ASSERT_FLOAT_EQ(300,older->far_plane,0);

    /* A copy is the camera as it is now */
    nmo_object_id_t copy = 0;
    ASSERT_EQ(NMO_OK,nmo_engine_copy_objects(engine,&g.camera,1,false,&copy)); ASSERT_TRUE(copy != 0);
    float fov = 0, zoom = 0, near_plane = 0, far_plane = 0;
    ASSERT_TRUE(nmo_engine_camera_fov(engine,copy,&fov)); ASSERT_FLOAT_EQ(.75f,fov,0);
    ASSERT_TRUE(eng_camera_orthographic_zoom(engine,copy,&zoom)); ASSERT_FLOAT_EQ(2,zoom,0);
    ASSERT_TRUE(eng_camera_planes(engine,copy,&near_plane,&far_plane)); ASSERT_FLOAT_EQ(900,far_plane,0);
    ASSERT_TRUE(nmo_engine_camera_target(engine,copy) != 0);

    /* A destroyed camera has no members */
    nmo_engine_destroy_object(engine,copy);
    ASSERT_FALSE(nmo_engine_camera_fov(engine,copy,&fov)); ASSERT_EQ(0u,nmo_engine_camera_target(engine,copy));
    fixture_end(&g.f);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(engine_camera_target, a_camera_is_the_worlds_alone);
REGISTER_TEST(engine_camera_target, runtime_targets_override_file_references_and_follow_moving_entities_without_document_changes);
REGISTER_TEST(engine_camera_target, attaching_detaching_and_self_assignments_keep_native_target_flags);
REGISTER_TEST(engine_camera_target, clearing_a_file_target_stays_cleared_and_repeating_the_same_target_does_not_repair_flags);
REGISTER_TEST(engine_camera_target, deleting_a_target_clears_all_attachments_and_deleting_a_camera_releases_its_target);
REGISTER_TEST(engine_camera_target, default_copies_bring_the_runtime_target_and_remap_it_instead_of_the_file_target);
REGISTER_TEST(engine_camera_target, copies_without_target_dependencies_share_the_live_target_and_keep_native_unreferenced_flags);
REGISTER_TEST(engine_camera_target, cleared_runtime_targets_are_not_resurrected_by_copying_or_used_as_dependencies);
REGISTER_TEST(engine_camera_target, custom_delete_dependencies_use_the_runtime_target_and_leave_the_file_target_alive);
REGISTER_TEST(engine_camera_target, initial_conditions_restore_runtime_attachments_without_replaying_target_flag_setters);
REGISTER_TEST(engine_camera_target, serialized_target_initial_values_restore_both_nonnull_and_explicit_null_references);
REGISTER_TEST(engine_camera_target, partial_initial_values_without_target_sections_keep_the_current_attachment);
REGISTER_TEST(engine_camera_target, malformed_target_initial_values_preserve_the_previous_saved_attachment);
REGISTER_TEST(engine_camera_target, restoring_a_deleted_initial_target_detaches_the_live_reference_without_replaying_flags);
REGISTER_TEST(engine_camera_target, deferred_deletion_clears_targets_when_the_frame_releases_the_object);
TEST_MAIN_END()
