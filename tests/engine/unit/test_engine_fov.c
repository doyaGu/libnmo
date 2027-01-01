#include "engine_fixture.h"
#include "engine/engine_internal.h"
#include "engine/nmo_engine_render.h"
#include "object/builtin/nmo_camera_schemas.h"
#include "object/builtin/nmo_parameterin_schemas.h"

#include <float.h>
#include <math.h>
#include <stdio.h>

#define PI_F 3.14159265358979323846f

typedef struct fov_fixture {
    engine_fixture_t f;
    nmo_object_id_t camera, second, block, after, target_value, angle_value;
} fov_fixture_t;

static void init_camera(fov_fixture_t *g, nmo_object_id_t id)
{
    nmo_camera_state_t *state = fixture_state(&g->f,id);
    ASSERT_NOT_NULL(state);
    state->entity.has_entityndata_chunk = state->has_cameraonly_chunk = 1;
    state->projection_type = CK_PERSPECTIVEPROJECTION;
    state->fov = PI_F/2;
    state->aspect_width = state->aspect_height = 1;
    state->near_plane = 1;
    state->far_plane = 100;
}

static void begin(fov_fixture_t *g)
{
    memset(g,0,sizeof(*g));
    fixture_begin_document(&g->f);
    g->camera = fixture_create(&g->f,NMO_CID_CAMERA,"FOV Camera");
    g->second = fixture_create(&g->f,NMO_CID_TARGETCAMERA,"Second FOV Camera");
    ASSERT_TRUE(g->camera != 0 && g->second != 0);
    init_camera(g,g->camera); init_camera(g,g->second);
    g->f.script_id = fixture_add_script(&g->f,"FOV Script",&g->f.script_in);
    ASSERT_TRUE(g->f.script_id != 0);
    fixture_begin_edit(&g->f);
}

static void ready(fov_fixture_t *g)
{
    nmo_engine_options_t options = nmo_engine_options_default();
    options.fail_on = NMO_ENGINE_FAIL_ALL;
    fixture_commit_nop(&g->f,&options);
    ASSERT_EQ(NMO_OK,nmo_engine_start(g->f.engine,NMO_ENGINE_START_ALL));
    eng_render_attach_camera(g->f.engine, g->camera);
}

static void frame(fov_fixture_t *g, nmo_object_id_t camera, float fov, float front, float back)
{
    eng_render_attach_camera(g->f.engine, camera);
    nmo_engine_frame_t view;
    ASSERT_EQ(NMO_OK,nmo_engine_render_frame(g->f.engine,&view));
    ASSERT_EQ(camera,view.camera);
    ASSERT_TRUE((isnan(fov) && isnan(view.fov)) || view.fov == fov);
    ASSERT_FLOAT_EQ(front,view.near_plane,0);
    ASSERT_FLOAT_EQ(back,view.far_plane,0);
}

TEST(engine_fov, runtime_fov_updates_render_projection_and_screen_coordinates_without_changing_the_document)
{
    fov_fixture_t g; begin(&g); ready(&g);
    ASSERT_TRUE(eng_set_camera_fov(g.f.engine,g.camera,PI_F/3));
    frame(&g,g.camera,PI_F/3,1,100);
    eng_matrix_t projection;
    ASSERT_TRUE(eng_camera_view_projection(g.f.engine,g.camera,&projection,NULL));
    nmo_rect_t rect;
    ASSERT_TRUE(eng_project_box(&projection,&(eng_vector_t){-1,-1,10},&(eng_vector_t){1,1,10},&rect));
    ASSERT_FLOAT_EQ(.41339746f,rect.left,2e-6f);
    ASSERT_FLOAT_EQ(.41339746f,rect.top,2e-6f);
    ASSERT_FLOAT_EQ(.58660254f,rect.right,2e-6f);
    ASSERT_FLOAT_EQ(.58660254f,rect.bottom,2e-6f);
    eng_vector_t screen;
    eng_render_project(g.f.engine,&(eng_vector_t){1,0,10},&screen);
    nmo_engine_frame_t view;
    ASSERT_EQ(NMO_OK,nmo_engine_render_frame(g.f.engine,&view));
    ASSERT_FLOAT_EQ((float)view.viewport[0]+.58660254f*(float)view.viewport[2],screen.x,2e-4f);
    ASSERT_FLOAT_EQ((float)view.viewport[1]+.5f*(float)view.viewport[3],screen.y,2e-4f);
    ASSERT_FLOAT_EQ(PI_F/2,((nmo_camera_state_t *)fixture_state(&g.f,g.camera))->fov,0);
    nmo_engine_t *other = NULL;
    ASSERT_EQ(NMO_OK,nmo_engine_create(g.f.document,NULL,&other));
    ASSERT_EQ(NMO_OK,nmo_engine_start(other,NMO_ENGINE_START_ALL));
    eng_render_attach_camera(other, g.camera);
    ASSERT_EQ(NMO_OK,nmo_engine_render_frame(other,&view));
    ASSERT_FLOAT_EQ(PI_F/2,view.fov,0);
    nmo_engine_destroy(other);
    fixture_end(&g.f);
}

TEST(engine_fov, fov_and_clipping_plane_changes_preserve_each_other_for_cameras_and_target_cameras)
{
    fov_fixture_t g; begin(&g); ready(&g);
    ASSERT_TRUE(eng_set_camera_fov(g.f.engine,g.camera,.75f));
    eng_set_camera_planes(g.f.engine,g.camera,2,50);
    ASSERT_TRUE(eng_set_camera_fov(g.f.engine,g.camera,1.25f));
    frame(&g,g.camera,1.25f,2,50);
    eng_set_camera_planes(g.f.engine,g.second,3,60);
    ASSERT_TRUE(eng_set_camera_fov(g.f.engine,g.second,.625f));
    frame(&g,g.second,.625f,3,60);
    frame(&g,g.camera,1.25f,2,50);
    ASSERT_FLOAT_EQ(PI_F/2,((nmo_camera_state_t *)fixture_state(&g.f,g.second))->fov,0);
    fixture_end(&g.f);
}

TEST(engine_fov, camera_copies_preserve_runtime_lenses_and_remain_independent_after_source_deletion)
{
    fov_fixture_t g; begin(&g); ready(&g);
    const nmo_object_id_t cameras[] = {g.camera,g.second};
    for (size_t type = 0; type < 2; type++) {
        nmo_object_id_t original = cameras[type], copies[40];
        ASSERT_TRUE(eng_set_camera_fov(g.f.engine,original,.75f));
        eng_set_camera_planes(g.f.engine,original,2,50);
        for (size_t i = 0; i < sizeof(copies)/sizeof(*copies); i++) {
            ASSERT_EQ(NMO_OK,nmo_engine_copy_objects(g.f.engine,&original,1,false,&copies[i]));
            frame(&g,copies[i],.75f,2,50);
        }
        ASSERT_TRUE(eng_set_camera_fov(g.f.engine,original,1.25f));
        eng_set_camera_planes(g.f.engine,original,3,60);
        ASSERT_TRUE(eng_set_camera_fov(g.f.engine,copies[0],.625f));
        frame(&g,copies[0],.625f,2,50); frame(&g,copies[39],.75f,2,50);
        frame(&g,original,1.25f,3,60);
        nmo_object_id_t grandchild = 0;
        ASSERT_EQ(NMO_OK,nmo_engine_copy_objects(g.f.engine,&copies[0],1,false,&grandchild));
        nmo_engine_destroy_object(g.f.engine,original);
        nmo_engine_destroy_object(g.f.engine,copies[0]);
        frame(&g,grandchild,.625f,2,50); frame(&g,copies[39],.75f,2,50);
        ASSERT_FLOAT_EQ(PI_F/2,((nmo_camera_state_t *)fixture_state(&g.f,original))->fov,0);
    }
    fixture_end(&g.f);
}

TEST(engine_fov, modern_camera_initial_values_restore_serialized_raw_fov_and_planes)
{
    const float angles[] = {.625f,-.75f,INFINITY};
    fov_fixture_t g; begin(&g); ready(&g);
    const nmo_object_id_t cameras[] = {g.camera,g.second};
    for (size_t type = 0; type < 2; type++) for (size_t i = 0; i < sizeof(angles)/sizeof(*angles); i++) {
        nmo_object_id_t id = cameras[type];
        nmo_camera_state_t saved = *(nmo_camera_state_t *)fixture_state(&g.f,id);
        saved.fov = angles[i]; saved.near_plane = 2; saved.far_plane = 50;
        nmo_arena_t *arena = nmo_document_internal_arena(g.f.document);
        nmo_chunk_t *chunk = nmo_chunk_create(arena); ASSERT_NOT_NULL(chunk);
        chunk->class_id = NMO_CID_CAMERA;
        nmo_serialize_context_t context = nmo_serialize_context_create_nonfile(arena,g.f.repo,CK_STATESAVE_CAMERAONLY);
        ASSERT_EQ(NMO_OK,nmo_chunk_start_write(chunk));
        ASSERT_EQ(NMO_OK,nmo_camera_vtable.serialize(&saved,chunk,NULL,&context));
        nmo_chunk_close(chunk);
        ASSERT_EQ(NMO_OK,eng_load_ic(g.f.engine,id,chunk)); eng_add_to_level_scene(g.f.engine,id);
        ASSERT_TRUE(eng_set_camera_fov(g.f.engine,id,1.25f)); eng_set_camera_planes(g.f.engine,id,3,60);
        eng_restore_ic(g.f.engine,id); frame(&g,id,angles[i],2,50);
        ASSERT_FLOAT_EQ(PI_F/2,((nmo_camera_state_t *)fixture_state(&g.f,id))->fov,0);
    }
    fixture_end(&g.f);
}

TEST(engine_fov, legacy_partial_camera_initial_values_restore_only_present_members)
{
    fov_fixture_t g; begin(&g); ready(&g); eng_add_to_level_scene(g.f.engine,g.camera);
    for (int kind = 0; kind < 3; kind++) {
        nmo_chunk_t *chunk = nmo_chunk_create(nmo_document_internal_arena(g.f.document)); ASSERT_NOT_NULL(chunk);
        chunk->class_id = NMO_CID_CAMERA;
        ASSERT_EQ(NMO_OK,nmo_chunk_start_write(chunk)); nmo_chunk_set_data_version(chunk,4);
        ASSERT_EQ(NMO_OK,nmo_chunk_write_identifier(chunk,kind == 0 ? CK_STATESAVE_CAMERAFOV : kind == 1 ? CK_STATESAVE_CAMERAPLANES : CK_STATESAVE_OBJECTHIDDEN));
        if (kind < 2) ASSERT_EQ(NMO_OK,nmo_chunk_write_float(chunk,kind == 0 ? -.75f : 2));
        if (kind == 1) ASSERT_EQ(NMO_OK,nmo_chunk_write_float(chunk,50));
        nmo_chunk_close(chunk); ASSERT_EQ(NMO_OK,eng_load_ic(g.f.engine,g.camera,chunk));
        ASSERT_TRUE(eng_set_camera_fov(g.f.engine,g.camera,1.25f)); eng_set_camera_planes(g.f.engine,g.camera,3,60);
        eng_restore_ic(g.f.engine,g.camera);
        frame(&g,g.camera,kind == 0 ? -.75f : 1.25f,kind == 1 ? 2.0f : 3.0f,kind == 1 ? 50.0f : 60.0f);
    }
    fixture_end(&g.f);
}

static void orthographic_cameras(fov_fixture_t *g)
{
    ((nmo_camera_state_t *)fixture_state(&g->f,g->camera))->projection_type = CK_ORTHOGRAPHICPROJECTION;
    ((nmo_camera_state_t *)fixture_state(&g->f,g->second))->projection_type = CK_ORTHOGRAPHICPROJECTION;
}

static void orthographic_frame(fov_fixture_t *g, nmo_object_id_t id, float zoom)
{
    eng_render_attach_camera(g->f.engine, id);
    nmo_engine_frame_t view; ASSERT_EQ(NMO_OK,nmo_engine_render_frame(g->f.engine,&view));
    ASSERT_EQ(id,view.camera); ASSERT_TRUE(view.orthographic);
    ASSERT_TRUE((isnan(zoom) && isnan(view.zoom)) || view.zoom == zoom);
}

TEST(engine_fov, runtime_orthographic_zoom_updates_render_projection_and_screen_coordinates)
{
    fov_fixture_t g; begin(&g); orthographic_cameras(&g); ready(&g);
    ASSERT_TRUE(eng_set_camera_orthographic_zoom(g.f.engine,g.camera,2));
    orthographic_frame(&g,g.camera,2);
    eng_matrix_t projection; ASSERT_TRUE(eng_camera_view_projection(g.f.engine,g.camera,&projection,NULL));
    nmo_rect_t rect;
    ASSERT_TRUE(eng_project_box(&projection,&(eng_vector_t){-.25f,-.25f,10},&(eng_vector_t){.25f,.25f,10},&rect));
    ASSERT_FLOAT_EQ(.25f,rect.left,1e-6f); ASSERT_FLOAT_EQ(.25f,rect.top,1e-6f);
    ASSERT_FLOAT_EQ(.75f,rect.right,1e-6f); ASSERT_FLOAT_EQ(.75f,rect.bottom,1e-6f);
    eng_vector_t screen; eng_render_project(g.f.engine,&(eng_vector_t){.25f,0,10},&screen);
    nmo_engine_frame_t view; ASSERT_EQ(NMO_OK,nmo_engine_render_frame(g.f.engine,&view));
    ASSERT_FLOAT_EQ((float)view.viewport[0]+.75f*(float)view.viewport[2],screen.x,2e-4f); ASSERT_FLOAT_EQ((float)view.viewport[1]+.5f*(float)view.viewport[3],screen.y,2e-4f);
    ASSERT_FLOAT_EQ(1,((nmo_camera_state_t *)fixture_state(&g.f,g.camera))->orthographic_zoom,0);
    nmo_engine_t *other = NULL; ASSERT_EQ(NMO_OK,nmo_engine_create(g.f.document,NULL,&other));
    ASSERT_EQ(NMO_OK,nmo_engine_start(other,NMO_ENGINE_START_ALL)); eng_render_attach_camera(other, g.camera);
    ASSERT_EQ(NMO_OK,nmo_engine_render_frame(other,&view)); ASSERT_FLOAT_EQ(1,view.zoom,0);
    nmo_engine_destroy(other); fixture_end(&g.f);
}

TEST(engine_fov, orthographic_zoom_fov_and_clipping_planes_preserve_each_other_in_both_write_orders)
{
    fov_fixture_t g; begin(&g); orthographic_cameras(&g); ready(&g);
    ASSERT_TRUE(eng_set_camera_orthographic_zoom(g.f.engine,g.camera,2));
    ASSERT_TRUE(eng_set_camera_fov(g.f.engine,g.camera,.75f)); eng_set_camera_planes(g.f.engine,g.camera,2,50);
    orthographic_frame(&g,g.camera,2); frame(&g,g.camera,.75f,2,50);
    ASSERT_TRUE(eng_set_camera_orthographic_zoom(g.f.engine,g.camera,3)); frame(&g,g.camera,.75f,2,50);
    eng_set_camera_planes(g.f.engine,g.second,3,60); ASSERT_TRUE(eng_set_camera_fov(g.f.engine,g.second,.625f));
    ASSERT_TRUE(eng_set_camera_orthographic_zoom(g.f.engine,g.second,4));
    frame(&g,g.second,.625f,3,60); orthographic_frame(&g,g.second,4); orthographic_frame(&g,g.camera,3);
    nmo_engine_destroy_object(g.f.engine,g.second); float ignored;
    ASSERT_FALSE(eng_camera_orthographic_zoom(g.f.engine,g.second,&ignored));
    ASSERT_FALSE(eng_set_camera_orthographic_zoom(g.f.engine,g.second,5));
    fixture_end(&g.f);
}

TEST(engine_fov, camera_copies_keep_runtime_orthographic_zoom_independent_across_cache_growth_and_deletion)
{
    fov_fixture_t g; begin(&g); orthographic_cameras(&g); ready(&g);
    const nmo_object_id_t cameras[] = {g.camera,g.second};
    for (size_t type = 0; type < 2; type++) {
        ASSERT_TRUE(eng_set_camera_orthographic_zoom(g.f.engine,cameras[type],2));
        nmo_object_id_t copies[40];
        for (size_t i = 0; i < sizeof(copies)/sizeof(*copies); i++) {
            ASSERT_EQ(NMO_OK,nmo_engine_copy_objects(g.f.engine,&cameras[type],1,false,&copies[i]));
            orthographic_frame(&g,copies[i],2);
        }
        ASSERT_TRUE(eng_set_camera_orthographic_zoom(g.f.engine,cameras[type],3));
        ASSERT_TRUE(eng_set_camera_orthographic_zoom(g.f.engine,copies[0],4));
        orthographic_frame(&g,cameras[type],3); orthographic_frame(&g,copies[39],2);
        nmo_object_id_t next = 0; ASSERT_EQ(NMO_OK,nmo_engine_copy_objects(g.f.engine,&copies[0],1,false,&next));
        nmo_engine_destroy_object(g.f.engine,cameras[type]); nmo_engine_destroy_object(g.f.engine,copies[0]);
        orthographic_frame(&g,next,4); orthographic_frame(&g,copies[39],2);
    }
    fixture_end(&g.f);
}

TEST(engine_fov, modern_camera_initial_values_restore_raw_orthographic_zoom_for_both_camera_classes)
{
    const float zooms[] = {2.5f,-2,INFINITY,NAN};
    fov_fixture_t g; begin(&g); orthographic_cameras(&g); ready(&g);
    const nmo_object_id_t cameras[] = {g.camera,g.second};
    for (size_t type = 0; type < 2; type++) for (size_t i = 0; i < sizeof(zooms)/sizeof(*zooms); i++) {
        nmo_object_id_t id = cameras[type];
        nmo_camera_state_t saved = *(nmo_camera_state_t *)fixture_state(&g.f,id);
        saved.orthographic_zoom = zooms[i]; saved.fov = .625f; saved.near_plane = 2; saved.far_plane = 50;
        nmo_arena_t *arena = nmo_document_internal_arena(g.f.document);
        nmo_chunk_t *chunk = nmo_chunk_create(arena); ASSERT_NOT_NULL(chunk); chunk->class_id = NMO_CID_CAMERA;
        nmo_serialize_context_t context = nmo_serialize_context_create_nonfile(arena,g.f.repo,CK_STATESAVE_CAMERAONLY);
        ASSERT_EQ(NMO_OK,nmo_chunk_start_write(chunk)); ASSERT_EQ(NMO_OK,nmo_camera_vtable.serialize(&saved,chunk,NULL,&context)); nmo_chunk_close(chunk);
        ASSERT_EQ(NMO_OK,eng_load_ic(g.f.engine,id,chunk)); eng_add_to_level_scene(g.f.engine,id);
        ASSERT_TRUE(eng_set_camera_orthographic_zoom(g.f.engine,id,4)); ASSERT_TRUE(eng_set_camera_fov(g.f.engine,id,.75f)); eng_set_camera_planes(g.f.engine,id,3,60);
        eng_restore_ic(g.f.engine,id); orthographic_frame(&g,id,zooms[i]); frame(&g,id,.625f,2,50);
        ASSERT_FLOAT_EQ(1,((nmo_camera_state_t *)fixture_state(&g.f,id))->orthographic_zoom,0);
    }
    fixture_end(&g.f);
}

TEST(engine_fov, legacy_camera_initial_values_restore_orthographic_zoom_only_when_present)
{
    fov_fixture_t g; begin(&g); orthographic_cameras(&g); ready(&g); eng_add_to_level_scene(g.f.engine,g.camera);
    const uint32_t identifiers[] = {CK_STATESAVE_CAMERAOTHOZOOM,CK_STATESAVE_CAMERAFOV,CK_STATESAVE_CAMERAPLANES,CK_STATESAVE_OBJECTHIDDEN};
    for (size_t i = 0; i < sizeof(identifiers)/sizeof(*identifiers); i++) {
        nmo_chunk_t *chunk = nmo_chunk_create(nmo_document_internal_arena(g.f.document)); ASSERT_NOT_NULL(chunk); chunk->class_id = NMO_CID_CAMERA;
        ASSERT_EQ(NMO_OK,nmo_chunk_start_write(chunk)); nmo_chunk_set_data_version(chunk,4);
        ASSERT_EQ(NMO_OK,nmo_chunk_write_identifier(chunk,identifiers[i]));
        if (i < 3) ASSERT_EQ(NMO_OK,nmo_chunk_write_float(chunk,i == 0 ? 2.5f : i == 1 ? .625f : 2));
        if (i == 2) ASSERT_EQ(NMO_OK,nmo_chunk_write_float(chunk,50));
        nmo_chunk_close(chunk); ASSERT_EQ(NMO_OK,eng_load_ic(g.f.engine,g.camera,chunk));
        ASSERT_TRUE(eng_set_camera_orthographic_zoom(g.f.engine,g.camera,4)); ASSERT_TRUE(eng_set_camera_fov(g.f.engine,g.camera,.75f)); eng_set_camera_planes(g.f.engine,g.camera,3,60);
        eng_restore_ic(g.f.engine,g.camera); orthographic_frame(&g,g.camera,i == 0 ? 2.5f : 4);
        frame(&g,g.camera,i == 1 ? .625f : .75f,i == 2 ? 2.0f : 3.0f,i == 2 ? 50.0f : 60.0f);
    }
    fixture_end(&g.f);
}

TEST(engine_fov, malformed_orthographic_zoom_initial_values_keep_the_previous_saved_state)
{
    fov_fixture_t g; begin(&g); orthographic_cameras(&g); ready(&g); eng_add_to_level_scene(g.f.engine,g.camera);
    ASSERT_TRUE(eng_set_camera_orthographic_zoom(g.f.engine,g.camera,2)); eng_save_ic(g.f.engine,g.camera);
    nmo_chunk_t *chunk = nmo_chunk_create(nmo_document_internal_arena(g.f.document)); ASSERT_NOT_NULL(chunk); chunk->class_id = NMO_CID_CAMERA;
    ASSERT_EQ(NMO_OK,nmo_chunk_start_write(chunk)); nmo_chunk_set_data_version(chunk,4);
    ASSERT_EQ(NMO_OK,nmo_chunk_write_identifier(chunk,CK_STATESAVE_CAMERAOTHOZOOM)); nmo_chunk_close(chunk);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK,eng_load_ic(g.f.engine,g.camera,chunk));
    ASSERT_TRUE(eng_set_camera_orthographic_zoom(g.f.engine,g.camera,3)); eng_restore_ic(g.f.engine,g.camera); orthographic_frame(&g,g.camera,2);
    fixture_end(&g.f);
}

static void projection_frame(fov_fixture_t *g, nmo_object_id_t id, uint32_t expected)
{
    uint32_t actual = 0; ASSERT_TRUE(eng_camera_projection_type(g->f.engine,id,&actual)); ASSERT_EQ(expected,actual);
    eng_render_attach_camera(g->f.engine, id);
    nmo_engine_frame_t view; ASSERT_EQ(NMO_OK,nmo_engine_render_frame(g->f.engine,&view));
    ASSERT_EQ(id,view.camera); ASSERT_EQ((expected & 1u) == 0,view.orthographic);
}

TEST(engine_fov, runtime_projection_switches_update_render_box_projection_and_screen_coordinates)
{
    fov_fixture_t g; begin(&g); ready(&g); ASSERT_TRUE(eng_set_camera_orthographic_zoom(g.f.engine,g.camera,2));
    const uint32_t modes[] = {CK_ORTHOGRAPHICPROJECTION,CK_PERSPECTIVEPROJECTION,0};
    for (size_t i = 0; i < sizeof(modes)/sizeof(*modes); i++) {
        ASSERT_TRUE(eng_set_camera_projection_type(g.f.engine,g.camera,modes[i])); projection_frame(&g,g.camera,modes[i]);
        eng_matrix_t projection; ASSERT_TRUE(eng_camera_view_projection(g.f.engine,g.camera,&projection,NULL));
        nmo_rect_t rect; ASSERT_TRUE(eng_project_box(&projection,&(eng_vector_t){-.25f,-.25f,10},&(eng_vector_t){.25f,.25f,10},&rect));
        float left = i == 1 ? .4875f : .25f, right = i == 1 ? .5125f : .75f;
        ASSERT_FLOAT_EQ(left,rect.left,1e-6f); ASSERT_FLOAT_EQ(left,rect.top,1e-6f);
        ASSERT_FLOAT_EQ(right,rect.right,1e-6f); ASSERT_FLOAT_EQ(right,rect.bottom,1e-6f);
        eng_vector_t screen; eng_render_project(g.f.engine,&(eng_vector_t){.25f,0,10},&screen);
        nmo_engine_frame_t view; ASSERT_EQ(NMO_OK,nmo_engine_render_frame(g.f.engine,&view)); ASSERT_FLOAT_EQ((float)view.viewport[0]+right*(float)view.viewport[2],screen.x,2e-4f);
    }
    ASSERT_EQ(CK_PERSPECTIVEPROJECTION,((nmo_camera_state_t *)fixture_state(&g.f,g.camera))->projection_type);
    nmo_engine_t *other = NULL; ASSERT_EQ(NMO_OK,nmo_engine_create(g.f.document,NULL,&other)); ASSERT_EQ(NMO_OK,nmo_engine_start(other,NMO_ENGINE_START_ALL));
    uint32_t mode = 0; ASSERT_TRUE(eng_camera_projection_type(other,g.camera,&mode)); ASSERT_EQ(CK_PERSPECTIVEPROJECTION,mode);
    nmo_engine_destroy(other); fixture_end(&g.f);
}

TEST(engine_fov, projection_fov_zoom_and_planes_preserve_each_other_for_both_camera_classes)
{
    fov_fixture_t g; begin(&g); ready(&g);
    ASSERT_TRUE(eng_set_camera_projection_type(g.f.engine,g.camera,0xfffffffeu));
    ASSERT_TRUE(eng_set_camera_fov(g.f.engine,g.camera,.625f)); ASSERT_TRUE(eng_set_camera_orthographic_zoom(g.f.engine,g.camera,2)); eng_set_camera_planes(g.f.engine,g.camera,2,50);
    projection_frame(&g,g.camera,0xfffffffeu); orthographic_frame(&g,g.camera,2); frame(&g,g.camera,.625f,2,50);
    ASSERT_TRUE(eng_set_camera_fov(g.f.engine,g.second,.75f)); ASSERT_TRUE(eng_set_camera_orthographic_zoom(g.f.engine,g.second,3)); eng_set_camera_planes(g.f.engine,g.second,3,60);
    ASSERT_TRUE(eng_set_camera_projection_type(g.f.engine,g.second,0x80000000u));
    projection_frame(&g,g.second,0x80000000u); orthographic_frame(&g,g.second,3); frame(&g,g.second,.75f,3,60);
    ASSERT_TRUE(eng_set_camera_projection_type(g.f.engine,g.second,0x80000001u)); frame(&g,g.second,.75f,3,60);
    nmo_engine_destroy_object(g.f.engine,g.second); uint32_t ignored;
    ASSERT_FALSE(eng_camera_projection_type(g.f.engine,g.second,&ignored)); ASSERT_FALSE(eng_set_camera_projection_type(g.f.engine,g.second,1));
    fixture_end(&g.f);
}

TEST(engine_fov, camera_copies_preserve_raw_projection_modes_across_cache_growth_and_source_deletion)
{
    fov_fixture_t g; begin(&g); ready(&g);
    const nmo_object_id_t cameras[] = {g.camera,g.second};
    for (size_t type = 0; type < 2; type++) {
        ASSERT_TRUE(eng_set_camera_projection_type(g.f.engine,cameras[type],0xfffffffeu)); nmo_object_id_t copies[40];
        for (size_t i = 0; i < sizeof(copies)/sizeof(*copies); i++) {
            ASSERT_EQ(NMO_OK,nmo_engine_copy_objects(g.f.engine,&cameras[type],1,false,&copies[i])); projection_frame(&g,copies[i],0xfffffffeu);
        }
        ASSERT_TRUE(eng_set_camera_projection_type(g.f.engine,cameras[type],1)); ASSERT_TRUE(eng_set_camera_projection_type(g.f.engine,copies[0],0xffffffffu));
        projection_frame(&g,cameras[type],1); projection_frame(&g,copies[39],0xfffffffeu);
        nmo_object_id_t next = 0; ASSERT_EQ(NMO_OK,nmo_engine_copy_objects(g.f.engine,&copies[0],1,false,&next));
        nmo_engine_destroy_object(g.f.engine,cameras[type]); nmo_engine_destroy_object(g.f.engine,copies[0]);
        projection_frame(&g,next,0xffffffffu); projection_frame(&g,copies[39],0xfffffffeu);
    }
    fixture_end(&g.f);
}

TEST(engine_fov, modern_camera_initial_values_restore_full_projection_bits_and_other_camera_members)
{
    const uint32_t modes[] = {0,2,0x80000000u,0xffffffffu};
    fov_fixture_t g; begin(&g); ready(&g); const nmo_object_id_t cameras[] = {g.camera,g.second};
    for (size_t type = 0; type < 2; type++) for (size_t i = 0; i < sizeof(modes)/sizeof(*modes); i++) {
        nmo_object_id_t id = cameras[type]; nmo_camera_state_t saved = *(nmo_camera_state_t *)fixture_state(&g.f,id);
        saved.projection_type = modes[i]; saved.orthographic_zoom = 2.5f; saved.fov = .625f; saved.near_plane = 2; saved.far_plane = 50;
        nmo_arena_t *arena = nmo_document_internal_arena(g.f.document); nmo_chunk_t *chunk = nmo_chunk_create(arena); ASSERT_NOT_NULL(chunk); chunk->class_id = NMO_CID_CAMERA;
        nmo_serialize_context_t context = nmo_serialize_context_create_nonfile(arena,g.f.repo,CK_STATESAVE_CAMERAONLY);
        ASSERT_EQ(NMO_OK,nmo_chunk_start_write(chunk)); ASSERT_EQ(NMO_OK,nmo_camera_vtable.serialize(&saved,chunk,NULL,&context)); nmo_chunk_close(chunk);
        ASSERT_EQ(NMO_OK,eng_load_ic(g.f.engine,id,chunk)); eng_add_to_level_scene(g.f.engine,id);
        ASSERT_TRUE(eng_set_camera_projection_type(g.f.engine,id,1)); ASSERT_TRUE(eng_set_camera_orthographic_zoom(g.f.engine,id,3));
        ASSERT_TRUE(eng_set_camera_fov(g.f.engine,id,.75f)); eng_set_camera_planes(g.f.engine,id,3,60);
        eng_restore_ic(g.f.engine,id); projection_frame(&g,id,modes[i]); frame(&g,id,.625f,2,50);
        float zoom = 0; ASSERT_TRUE(eng_camera_orthographic_zoom(g.f.engine,id,&zoom)); ASSERT_FLOAT_EQ(2.5f,zoom,0);
        ASSERT_EQ(CK_PERSPECTIVEPROJECTION,((nmo_camera_state_t *)fixture_state(&g.f,id))->projection_type);
    }
    fixture_end(&g.f);
}

TEST(engine_fov, legacy_camera_initial_values_restore_projection_only_when_present)
{
    fov_fixture_t g; begin(&g); ready(&g); eng_add_to_level_scene(g.f.engine,g.camera);
    const uint32_t identifiers[] = {CK_STATESAVE_CAMERAPROJTYPE,CK_STATESAVE_CAMERAOTHOZOOM,CK_STATESAVE_CAMERAFOV,CK_STATESAVE_CAMERAPLANES,CK_STATESAVE_OBJECTHIDDEN};
    for (size_t i = 0; i < sizeof(identifiers)/sizeof(*identifiers); i++) {
        nmo_chunk_t *chunk = nmo_chunk_create(nmo_document_internal_arena(g.f.document)); ASSERT_NOT_NULL(chunk); chunk->class_id = NMO_CID_CAMERA;
        ASSERT_EQ(NMO_OK,nmo_chunk_start_write(chunk)); nmo_chunk_set_data_version(chunk,4); ASSERT_EQ(NMO_OK,nmo_chunk_write_identifier(chunk,identifiers[i]));
        if (i == 0) ASSERT_EQ(NMO_OK,nmo_chunk_write_dword(chunk,0xfffffffeu));
        else if (i < 4) ASSERT_EQ(NMO_OK,nmo_chunk_write_float(chunk,i == 1 ? 2.5f : i == 2 ? .625f : 2));
        if (i == 3) ASSERT_EQ(NMO_OK,nmo_chunk_write_float(chunk,50));
        nmo_chunk_close(chunk); ASSERT_EQ(NMO_OK,eng_load_ic(g.f.engine,g.camera,chunk));
        ASSERT_TRUE(eng_set_camera_projection_type(g.f.engine,g.camera,0x80000001u)); ASSERT_TRUE(eng_set_camera_orthographic_zoom(g.f.engine,g.camera,3));
        ASSERT_TRUE(eng_set_camera_fov(g.f.engine,g.camera,.75f)); eng_set_camera_planes(g.f.engine,g.camera,3,60);
        eng_restore_ic(g.f.engine,g.camera); projection_frame(&g,g.camera,i == 0 ? 0xfffffffeu : 0x80000001u);
        frame(&g,g.camera,i == 2 ? .625f : .75f,i == 3 ? 2.0f : 3.0f,i == 3 ? 50.0f : 60.0f);
        float zoom = 0; ASSERT_TRUE(eng_camera_orthographic_zoom(g.f.engine,g.camera,&zoom)); ASSERT_FLOAT_EQ(i == 1 ? 2.5f : 3,zoom,0);
    }
    fixture_end(&g.f);
}

TEST(engine_fov, malformed_projection_initial_values_keep_the_previous_saved_state)
{
    fov_fixture_t g; begin(&g); ready(&g); eng_add_to_level_scene(g.f.engine,g.camera);
    ASSERT_TRUE(eng_set_camera_projection_type(g.f.engine,g.camera,0xfffffffeu)); eng_save_ic(g.f.engine,g.camera);
    nmo_chunk_t *chunk = nmo_chunk_create(nmo_document_internal_arena(g.f.document)); ASSERT_NOT_NULL(chunk); chunk->class_id = NMO_CID_CAMERA;
    ASSERT_EQ(NMO_OK,nmo_chunk_start_write(chunk)); nmo_chunk_set_data_version(chunk,4);
    ASSERT_EQ(NMO_OK,nmo_chunk_write_identifier(chunk,CK_STATESAVE_CAMERAPROJTYPE)); nmo_chunk_close(chunk);
    ASSERT_EQ(NMO_ERR_TRUNCATED_CHUNK,eng_load_ic(g.f.engine,g.camera,chunk));
    ASSERT_TRUE(eng_set_camera_projection_type(g.f.engine,g.camera,1)); eng_restore_ic(g.f.engine,g.camera); projection_frame(&g,g.camera,0xfffffffeu);
    fixture_end(&g.f);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(engine_fov, runtime_fov_updates_render_projection_and_screen_coordinates_without_changing_the_document);
REGISTER_TEST(engine_fov, fov_and_clipping_plane_changes_preserve_each_other_for_cameras_and_target_cameras);
REGISTER_TEST(engine_fov, camera_copies_preserve_runtime_lenses_and_remain_independent_after_source_deletion);
REGISTER_TEST(engine_fov, modern_camera_initial_values_restore_serialized_raw_fov_and_planes);
REGISTER_TEST(engine_fov, legacy_partial_camera_initial_values_restore_only_present_members);
REGISTER_TEST(engine_fov, runtime_orthographic_zoom_updates_render_projection_and_screen_coordinates);
REGISTER_TEST(engine_fov, orthographic_zoom_fov_and_clipping_planes_preserve_each_other_in_both_write_orders);
REGISTER_TEST(engine_fov, camera_copies_keep_runtime_orthographic_zoom_independent_across_cache_growth_and_deletion);
REGISTER_TEST(engine_fov, modern_camera_initial_values_restore_raw_orthographic_zoom_for_both_camera_classes);
REGISTER_TEST(engine_fov, legacy_camera_initial_values_restore_orthographic_zoom_only_when_present);
REGISTER_TEST(engine_fov, malformed_orthographic_zoom_initial_values_keep_the_previous_saved_state);
REGISTER_TEST(engine_fov, runtime_projection_switches_update_render_box_projection_and_screen_coordinates);
REGISTER_TEST(engine_fov, projection_fov_zoom_and_planes_preserve_each_other_for_both_camera_classes);
REGISTER_TEST(engine_fov, camera_copies_preserve_raw_projection_modes_across_cache_growth_and_source_deletion);
REGISTER_TEST(engine_fov, modern_camera_initial_values_restore_full_projection_bits_and_other_camera_members);
REGISTER_TEST(engine_fov, legacy_camera_initial_values_restore_projection_only_when_present);
REGISTER_TEST(engine_fov, malformed_projection_initial_values_keep_the_previous_saved_state);
TEST_MAIN_END()
