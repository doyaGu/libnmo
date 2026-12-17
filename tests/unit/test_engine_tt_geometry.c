#include "engine_tt_mesh_fixture.h"

#define GUID_GET_CURVE_POINT NMO_GUID(0x50eb3a17, 0x015c5bf9)
#define GUID_GET_NEAREST_CURVE_POSITION NMO_GUID(0x04db6e14, 0x2c151f73)
#define GUID_BOUNDING_SPHERE NMO_GUID(0x32a6308d, 0x1d3d0931)
#define GUID_CHECK_CURVE_COLLISION NMO_GUID(0x7e9a4415, 0x199e4eb3)
#define GUID_HOMING_MISSILE NMO_GUID(0x44d43591, 0x28f91084)
#define GUID_FOLLOW_CAMERA NMO_GUID(0x595b4723, 0x576c6749)
#define GUID_GENERATE_PLANE NMO_GUID(0x5ae72f89, 0x57eb5413)
#define GUID_HIGH_MAP_MESHFORM NMO_GUID(0x2e3c2d7e, 0x7be7234e)
#define GUID_MAGNET_MESH_FORM NMO_GUID(0x08e53929, 0x4c9c5205)
#define GUID_SINUS_MESHDEFORM NMO_GUID(0x4f907f12, 0x16af15d6)
#define GUID_PMS_MESHDEFORM NMO_GUID(0x38b87d43, 0x149b755b)
#define GUID_RIPPLE_WAVE NMO_GUID(0x2f6a47b3, 0x35f4755c)
#define GUID_SET_MAPPING NMO_GUID(0x2e36319f, 0x6ec6031f)
#define GUID_REFRACTION_MAPPING NMO_GUID(0x53024810, 0x22ed280f)
#define GUID_BUMP_MAP NMO_GUID(0x630d05f7, 0x1dda541f)
#define GUID_CEL_SHADING NMO_GUID(0x2d2d2a64, 0x5a0501c7)
#define GUID_ANISO_MAPPING NMO_GUID(0x73b30b5e, 0x4fed4c65)
#define GUID_SAVE_ALPHA NMO_GUID(0x5ca62d31, 0x5d2031b8)
#define GUID_SET_MATERIAL_VALUES NMO_GUID(0x62963fa9, 0x7258745c)
#define GUID_SET_FSAA NMO_GUID(0x30bd6156, 0x14772834)
#define GUID_VIEW_FRUSTUM_CLIPPING NMO_GUID(0x412e4cd0, 0x6f860de3)
#define GUID_BITMAP_FONT NMO_GUID(0x173e60ff, 0x4db14bcc)
#define GUID_SKY_AROUND NMO_GUID(0x2c7d5826, 0x688778f4)

/* A closed linear curve round the 10 by 10 square in XZ: A (0,0,0), B (10,0,0), C (10,0,10), D (0,0,10) */
static nmo_object_id_t square_curve(engine_fixture_t *f, nmo_object_id_t points[4])
{
    nmo_object_id_t curve = fixture_create(f, NMO_CID_CURVE, "Square");
    nmo_curve_state_t *state = curve != 0 ? (nmo_curve_state_t *)fixture_state(f, curve) : NULL;
    if (state == NULL) {
        return 0;
    }
    state->base.has_entityndata_chunk = 1;
    state->control_point_count = 4;
    state->opened = 0;
    state->control_point_ids = (nmo_ref_t *)nmo_arena_alloc(nmo_document_internal_arena(f->document), 4 * sizeof(nmo_ref_t),
                                                            _Alignof(nmo_ref_t));
    if (state->control_point_ids == NULL) {
        return 0;
    }
    const float corners[4][2] = {{0, 0}, {10, 0}, {10, 10}, {0, 10}};
    const char *names[4] = {"A", "B", "C", "D"};
    for (int i = 0; i < 4; i++) {
        points[i] = placed(f, NMO_CID_CURVEPOINT, names[i], corners[i][0], 0.0f, corners[i][1]);
        nmo_curvepoint_state_t *point = points[i] != 0 ? (nmo_curvepoint_state_t *)fixture_state(f, points[i]) : NULL;
        if (point == NULL) {
            return 0;
        }
        point->base.has_entityndata_chunk = 1;
        point->base.parent = nmo_ref_from_id(curve);
        point->curve = nmo_ref_from_id(curve);
        point->linear = 1;
        state->control_point_ids[i] = nmo_ref_from_id(points[i]);
    }
    return curve;
}

static nmo_object_id_t group_of(engine_fixture_t *f, const char *name, const nmo_object_id_t *ids, size_t count)
{
    nmo_object_id_t group = fixture_create(f, NMO_CID_GROUP, name);
    nmo_group_state_t *state = group != 0 ? (nmo_group_state_t *)fixture_state(f, group) : NULL;
    nmo_ref_t *members = NULL;
    if (state == NULL || nmo_array_extend(&state->object_ids, count, (void **)&members) != NMO_OK) {
        return 0;
    }
    for (size_t i = 0; i < count; i++) {
        members[i] = nmo_ref_from_id(ids[i]);
    }
    return group;
}

TEST(engine_tt, curve_blocks_pick_points_project_and_collide)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t points[4];
    nmo_object_id_t curve = square_curve(&f, points);
    ASSERT_TRUE(curve != 0);
    nmo_object_id_t on_edge = unit_cube(&f, "On Edge", 5.0f, 0.0f, 0.0f);
    nmo_object_id_t inside = unit_cube(&f, "Inside", 5.0f, 0.0f, 5.0f);
    nmo_object_id_t curves = group_of(&f, "Curves", &curve, 1);
    ASSERT_TRUE(on_edge && inside && curves);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t pick = started_block(&f, GUID_GET_CURVE_POINT, "Pick");
    nmo_object_id_t nearest = started_block(&f, GUID_GET_NEAREST_CURVE_POSITION, "Nearest");
    nmo_object_id_t check[2] = {started_block(&f, GUID_CHECK_CURVE_COLLISION, "Check Edge"),
                                started_block(&f, GUID_CHECK_CURVE_COLLISION, "Check Inside")};
    ASSERT_TRUE(pick && nearest && check[0] && check[1]);
    fixture_input_int(&f, fixture_target(&f, pick), (int32_t)curve);
    fixture_input_int(&f, BLOCK_PIN(&f, pick, 0), 2);
    fixture_input_int(&f, BLOCK_PIN(&f, nearest, 0), (int32_t)curve);
    const float query[3] = {8.0f, 1.0f, 6.0f};
    fixture_input_value(&f, BLOCK_PIN(&f, nearest, 1), query, sizeof(query));
    nmo_object_id_t outs[2][2];
    const nmo_object_id_t targets[2] = {on_edge, inside};
    for (int i = 0; i < 2; i++) {
        fixture_input_int(&f, fixture_target(&f, check[i]), (int32_t)targets[i]);
        fixture_input_int(&f, BLOCK_PIN(&f, check[i], 0), (int32_t)curves);
        watch_outputs(&f, check[i], outs[i]);
    }
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));

    nmo_object_id_t picked = 0;
    read_value(&f, BLOCK_POUT(&f, pick, 0), &picked, sizeof(picked));
    ASSERT_EQ(points[2], picked);
    ASSERT_STR_EQ("Curvepoints", nmo_engine_object_name(f.engine, picked)); /* renamed, as the DLL does */
    float position[3] = {0, 0, 0}, step = 0.0f;
    read_value(&f, BLOCK_POUT(&f, nearest, 0), position, sizeof(position));
    read_value(&f, BLOCK_POUT(&f, nearest, 1), &step, sizeof(step));
    ASSERT_FLOAT_EQ(10.0f, position[0], 1e-4f); /* on B-C, the nearest edge in XZ */
    ASSERT_FLOAT_EQ(0.0f, position[1], 1e-4f);
    ASSERT_FLOAT_EQ(6.0f, position[2], 1e-4f);
    ASSERT_FLOAT_EQ(0.4f, step, 1e-5f); /* (10 to B + 6) of 40 */
    ASSERT_EQ(1u, runs(&f, outs[0][0])); /* A-B runs through the cube */
    ASSERT_EQ(1u, runs(&f, outs[1][1]));
    float distance[2] = {-1.0f, -1.0f};
    read_value(&f, BLOCK_POUT(&f, check[0], 0), &distance[0], sizeof(float));
    read_value(&f, BLOCK_POUT(&f, check[1], 0), &distance[1], sizeof(float));
    ASSERT_FLOAT_EQ(0.0f, distance[0], 1e-4f);
    ASSERT_FLOAT_EQ(2.0f * sqrtf(50.0f) - 10.0f, distance[1], 1e-4f);
    fixture_end(&f);
}

TEST(engine_tt, bounding_spheres_meet_and_the_missile_homes_in)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t a = unit_cube(&f, "A", 0.0f, 0.0f, 0.0f);
    nmo_object_id_t nearer = unit_cube(&f, "Near", 1.5f, 0.0f, 0.0f);
    nmo_object_id_t farther = unit_cube(&f, "Far", 3.0f, 0.0f, 0.0f);
    nmo_object_id_t missile = placed(&f, NMO_CID_3DENTITY, "Missile", 0.0f, 0.0f, 20.0f);
    nmo_object_id_t goal = unit_cube(&f, "Goal", 10.0f, 0.0f, 20.0f);
    ASSERT_TRUE(a && nearer && farther && missile && goal);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t spheres[2] = {started_block(&f, GUID_BOUNDING_SPHERE, "Near Test"),
                                  started_block(&f, GUID_BOUNDING_SPHERE, "Far Test")};
    nmo_object_id_t homing = started_block(&f, GUID_HOMING_MISSILE, "Homing");
    ASSERT_TRUE(spheres[0] && spheres[1] && homing);
    nmo_object_id_t outs[2][2], reach[2];
    const nmo_object_id_t others[2] = {nearer, farther};
    for (int i = 0; i < 2; i++) {
        fixture_input_int(&f, BLOCK_PIN(&f, spheres[i], 0), (int32_t)a);
        fixture_input_int(&f, BLOCK_PIN(&f, spheres[i], 1), (int32_t)others[i]);
        watch_outputs(&f, spheres[i], outs[i]);
    }
    fixture_input_int(&f, fixture_target(&f, homing), (int32_t)missile);
    fixture_input_int(&f, BLOCK_PIN(&f, homing, 0), (int32_t)goal);
    const float speed = 100.0f; /* 2 a 20 ms frame */
    fixture_input_value(&f, BLOCK_PIN(&f, homing, 1), &speed, sizeof(speed));
    watch_outputs(&f, homing, reach);
    fixture_link(&f, BLOCK_OUT(&f, homing, 1), BLOCK_IN(&f, homing, 1), 1);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, outs[0][0])); /* 1.5 apart: 2.25 <= 1.5 + 1.5 */
    ASSERT_EQ(1u, runs(&f, outs[1][1])); /* 3 apart: 9 > 3 */
    for (int frame = 1; frame < 5; frame++) {
        ASSERT_EQ(0u, runs(&f, reach[0]));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    }
    ASSERT_EQ(1u, runs(&f, reach[0])); /* at the goal on the fifth frame */
    ASSERT_EQ(4u, runs(&f, reach[1]));
    int32_t index = eng_entity_index(f.engine, missile);
    ASSERT_TRUE(index >= 0);
    const eng_matrix_t *world = &eng_entity_at(f.engine, index)->world;
    ASSERT_FLOAT_EQ(10.0f, world->m[3][0], 1e-4f);
    ASSERT_FLOAT_EQ(20.0f, world->m[3][2], 1e-4f);
    ASSERT_FLOAT_EQ(1.0f, world->m[2][0], 1e-5f);  /* facing +X */
    ASSERT_FLOAT_EQ(-1.0f, world->m[0][2], 1e-5f); /* right = up x dir */
    float velocity[3] = {0, 0, 0};
    read_value(&f, BLOCK_POUT(&f, homing, 0), velocity, sizeof(velocity));
    ASSERT_FLOAT_EQ(2.0f, velocity[0], 1e-4f);
    fixture_end(&f);
}

TEST(engine_tt, follow_camera_eases_the_camera_and_its_target)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t camera = placed(&f, NMO_CID_TARGETCAMERA, "Camera", 0.0f, 5.0f, -20.0f);
    nmo_object_id_t aim = placed(&f, NMO_CID_3DENTITY, "Aim", 0.0f, 0.0f, 0.0f);
    nmo_object_id_t ball = placed(&f, NMO_CID_3DENTITY, "Ball", 0.0f, 0.0f, 10.0f);
    ASSERT_TRUE(camera && aim && ball);
    nmo_targetcamera_state_t *state = (nmo_targetcamera_state_t *)fixture_state(&f, camera);
    state->has_target = 1;
    state->target = nmo_ref_from_id(aim);
    ((nmo_3dentity_state_t *)fixture_state(&f, aim))->entity_flags = CK_3DENTITY_TARGETCAMERA;
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t follow = started_block(&f, GUID_FOLLOW_CAMERA, "Follow");
    ASSERT_TRUE(follow != 0);
    fixture_input_int(&f, fixture_target(&f, follow), (int32_t)camera);
    fixture_input_int(&f, BLOCK_PIN(&f, follow, 0), (int32_t)ball);
    const float half = 0.5f, fov = 1.0f, offset[3] = {0.0f, 5.0f, -10.0f};
    fixture_input_value(&f, BLOCK_PIN(&f, follow, 2), &half, sizeof(half));
    fixture_input_value(&f, BLOCK_PIN(&f, follow, 3), offset, sizeof(offset));
    fixture_input_value(&f, BLOCK_PIN(&f, follow, 4), &half, sizeof(half));
    fixture_input_value(&f, BLOCK_PIN(&f, follow, 5), &fov, sizeof(fov));
    nmo_object_id_t time_based = local_of(&f, follow, 0);
    ASSERT_TRUE(time_based != 0);
    fixture_commit(&f, NULL);
    const int32_t off = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, time_based, &off, sizeof(off)));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));

    /* From where they stand (Init): halfway each frame to the ball and to 10 behind it */
    int32_t cam = eng_entity_index(f.engine, camera), target = eng_entity_index(f.engine, aim);
    ASSERT_TRUE(cam >= 0 && target >= 0);
    ASSERT_FLOAT_EQ(-5.0f, eng_entity_at(f.engine, cam)->world.m[3][2], 1e-4f);
    ASSERT_FLOAT_EQ(5.0f, eng_entity_at(f.engine, cam)->world.m[3][1], 1e-4f);
    ASSERT_FLOAT_EQ(7.5f, eng_entity_at(f.engine, target)->world.m[3][2], 1e-4f);
    float now = 0.0f;
    ASSERT_TRUE(eng_camera_fov(f.engine, camera, &now));
    ASSERT_FLOAT_EQ(1.0f, now, 0.0f);
    fixture_end(&f);
}

/* The mesh's vertex `v` as the engine has it now */
static nmo_vector_t mesh_vertex(engine_fixture_t *f, nmo_object_id_t mesh, int v)
{
    nmo_engine_mesh_t out;
    nmo_vector_t none = {NAN, NAN, NAN};
    return nmo_engine_mesh(f->engine, mesh, &out) && v < out.vertex_count ? out.vertices[v].position : none;
}

TEST(engine_tt, generate_plane_makes_its_entity_and_mesh)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t plane = started_block(&f, GUID_GENERATE_PLANE, "Plane");
    ASSERT_TRUE(plane != 0);
    const float position[3] = {1.0f, 2.0f, 3.0f};
    fixture_input_value(&f, BLOCK_PIN(&f, plane, 0), position, sizeof(position));
    fixture_input_int(&f, BLOCK_PIN(&f, plane, 2), 2);
    fixture_input_int(&f, BLOCK_PIN(&f, plane, 3), 1);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    nmo_object_id_t entity = nmo_engine_object_named(f.engine, "generated Entity", NMO_CID_3DENTITY);
    nmo_object_id_t mesh = nmo_engine_object_named(f.engine, "generated Mesh", NMO_CID_MESH);
    ASSERT_TRUE(entity != 0 && mesh != 0);
    int32_t index = eng_entity_index(f.engine, entity);
    ASSERT_TRUE(index >= 0);
    ASSERT_FLOAT_EQ(3.0f, eng_entity_at(f.engine, index)->world.m[3][2], 0.0f);
    ASSERT_TRUE(eng_in_scene(f.engine, entity));
    nmo_engine_mesh_t out;
    ASSERT_TRUE(nmo_engine_mesh(f.engine, mesh, &out));
    ASSERT_EQ(8, out.vertex_count); /* four a square */
    ASSERT_EQ(4, out.face_count);
    ASSERT_FLOAT_EQ(2.0f, out.vertices[6].position.x, 0.0f); /* the second square's far right corner */
    ASSERT_FLOAT_EQ(-1.0f, out.vertices[6].position.z, 0.0f);
    fixture_end(&f);
}

TEST(engine_tt, sinus_and_magnet_deform_their_meshes)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t waved_mesh = 0, pulled_mesh = 0;
    nmo_object_id_t waved = grid_object(&f, "Waved", 3, &waved_mesh);
    nmo_object_id_t pulled = grid_object(&f, "Pulled", 3, &pulled_mesh);
    nmo_object_id_t magnet = placed(&f, NMO_CID_3DENTITY, "Magnet", 1.0f, 1.0f, 1.0f);
    ASSERT_TRUE(waved && pulled && magnet);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t sinus = started_block(&f, GUID_SINUS_MESHDEFORM, "Sinus");
    nmo_object_id_t pull = started_block(&f, GUID_MAGNET_MESH_FORM, "Magnet");
    ASSERT_TRUE(sinus && pull);
    fixture_input_int(&f, fixture_target(&f, sinus), (int32_t)waved);
    const float still = 0.0f, one = 1.0f, wavelength = 0.2f;
    fixture_input_value(&f, BLOCK_PIN(&f, sinus, 0), &still, sizeof(still)); /* no time: phase 0 */
    fixture_input_value(&f, BLOCK_PIN(&f, sinus, 1), &one, sizeof(one));
    fixture_input_value(&f, BLOCK_PIN(&f, sinus, 2), &wavelength, sizeof(wavelength));
    nmo_object_id_t sinus_count = local_of(&f, sinus, 0);
    fixture_input_int(&f, fixture_target(&f, pull), (int32_t)pulled);
    fixture_input_int(&f, BLOCK_PIN(&f, pull, 0), (int32_t)magnet);
    const float max = 5.0f, min = 0.5f;
    fixture_input_value(&f, BLOCK_PIN(&f, pull, 1), &max, sizeof(max));
    fixture_input_value(&f, BLOCK_PIN(&f, pull, 2), &min, sizeof(min));
    fixture_input_value(&f, BLOCK_PIN(&f, pull, 3), &one, sizeof(one));
    ASSERT_TRUE(sinus_count != 0);
    fixture_commit(&f, NULL);
    const int32_t waves = 1;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, sinus_count, &waves, sizeof(waves)));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));

    /* Circles round SinPos (the origin): the sine table at |distance x k| degrees, k the box
       diagonal (2 x sqrt 2) times 6.28 over the wavelength */
    const float k = (float)(sqrt(8.0) * 6.2800002) / 0.2f;
    const int corners[3] = {1, 3, 8}; /* 1 away, 1 away, 2 sqrt 2 away */
    const double distances[3] = {1.0, 1.0, sqrt(8.0)};
    for (int i = 0; i < 3; i++) {
        int degree = (int)fabs(distances[i] * k) % 360;
        nmo_vector_t p = mesh_vertex(&f, waved_mesh, corners[i]);
        ASSERT_FLOAT_EQ((float)sin(degree * 3.14159265358979 / 180.0), p.y, 1e-4f);
    }
    nmo_vector_t farther = mesh_vertex(&f, waved_mesh, 8);
    ASSERT_FLOAT_EQ(2.0f, farther.x, 0.0f); /* X and Z stay */
    ASSERT_FLOAT_EQ(2.0f, farther.z, 0.0f);

    /* The middle vertex, 1 under the magnet: (1 - 5) / (0.5 - 5) of the way up */
    nmo_vector_t middle = mesh_vertex(&f, pulled_mesh, 4);
    ASSERT_FLOAT_EQ(4.0f / 4.5f, middle.y, 1e-5f);
    ASSERT_FLOAT_EQ(1.0f, middle.x, 1e-6f);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    middle = mesh_vertex(&f, pulled_mesh, 4);
    ASSERT_FLOAT_EQ(4.0f / 4.5f, middle.y, 1e-5f); /* from the rest shape again, not further */
    fixture_end(&f);
}

TEST(engine_tt, ripple_and_pms_waves_move_only_heights)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t pond_mesh = 0, sea_mesh = 0;
    nmo_object_id_t pond = grid_object(&f, "Pond", 5, &pond_mesh);
    nmo_object_id_t sea = grid_object(&f, "Sea", 4, &sea_mesh);
    ASSERT_TRUE(pond && sea);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t ripple = started_block(&f, GUID_RIPPLE_WAVE, "Ripple");
    nmo_object_id_t pms = started_block(&f, GUID_PMS_MESHDEFORM, "PMS");
    ASSERT_TRUE(ripple && pms);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, ripple, 1), 0); /* a drop as it starts */
    fixture_input_int(&f, fixture_target(&f, ripple), (int32_t)pond);
    const float strength = 1.0f, viscosity = 0.98f;
    fixture_input_value(&f, BLOCK_PIN(&f, ripple, 0), &strength, sizeof(strength));
    fixture_input_value(&f, BLOCK_PIN(&f, ripple, 1), &viscosity, sizeof(viscosity));
    fixture_input_int(&f, fixture_target(&f, pms), (int32_t)sea);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));

    /* Only the inner cells (rows and columns 2 and 3) move: the two outer rings are held at 0;
       the drop's 3 x 3 dent, anywhere from (1,1) to (4,4), reaches one of them at least */
    bool dented = false;
    for (int v = 0; v < 25; v++) {
        nmo_vector_t p = mesh_vertex(&f, pond_mesh, v);
        int r = v / 5, c = v % 5;
        ASSERT_FLOAT_EQ((float)c, p.x, 0.0f);
        ASSERT_FLOAT_EQ((float)r, p.z, 0.0f);
        if (r < 2 || r > 3 || c < 2 || c > 3) {
            ASSERT_FLOAT_EQ(0.0f, p.y, 0.0f);
        } else {
            ASSERT_TRUE(p.y <= 0.0f);
            dented = dented || p.y < 0.0f;
        }
    }
    ASSERT_TRUE(dented);
    float highest = 0.0f;
    bool moved = false;
    for (int v = 0; v < 16; v++) {
        nmo_vector_t p = mesh_vertex(&f, sea_mesh, v);
        ASSERT_FLOAT_EQ((float)(v % 4), p.x, 0.0f);
        ASSERT_FLOAT_EQ((float)(v / 4), p.z, 0.0f);
        ASSERT_TRUE(isfinite(p.y));
        highest = fmaxf(highest, fabsf(p.y));
        moved = moved || p.y != 0.0f;
    }
    ASSERT_TRUE(moved);
    ASSERT_TRUE(highest < 2.0f * 0.6f * 1.8f); /* within two waves' bound */
    fixture_end(&f);
}

TEST(engine_tt, high_map_meshform_raises_vertices_by_texel_alpha)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t mesh = 0;
    nmo_object_id_t ground = grid_object(&f, "Ground", 2, &mesh);
    nmo_object_id_t texture = fixture_create(&f, NMO_CID_TEXTURE, "Height Map");
    nmo_object_id_t material = fixture_create(&f, NMO_CID_MATERIAL, "Ground Material");
    ASSERT_TRUE(ground && texture && material);
    ((nmo_material_state_t *)fixture_state(&f, material))->textures[0] = nmo_ref_from_id(texture);
    nmo_mesh_state_t *state = (nmo_mesh_state_t *)fixture_state(&f, mesh);
    state->material_groups = (nmo_material_group_t *)nmo_arena_alloc(nmo_document_internal_arena(f.document),
                                                                     sizeof(nmo_material_group_t),
                                                                     _Alignof(nmo_material_group_t));
    ASSERT_TRUE(state->material_groups != NULL);
    memset(state->material_groups, 0, sizeof(nmo_material_group_t));
    state->material_groups[0].material = nmo_ref_from_id(material);
    state->material_group_count = 1;
    state->has_material_groups = 1;
    /* Texels (0,1), (1,1), (0,0), and a V of 0 that points under the image */
    const float uvs[4][2] = {{0.25f, 0.75f}, {0.75f, 0.75f}, {0.25f, 1.0f}, {0.75f, 0.0f}};
    for (int v = 0; v < 4; v++) {
        state->vertices[v].uv = (nmo_vector2_t){uvs[v][0], uvs[v][1]};
    }
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t form = started_block(&f, GUID_HIGH_MAP_MESHFORM, "High Map");
    ASSERT_TRUE(form != 0);
    fixture_input_int(&f, fixture_target(&f, form), (int32_t)ground);
    fixture_input_int(&f, BLOCK_PIN(&f, form, 0), -1); /* the first material */
    const float height = 10.0f;
    fixture_input_value(&f, BLOCK_PIN(&f, form, 1), &height, sizeof(height));
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    eng_texture_t *bitmap = eng_texture(f.engine, texture);
    ASSERT_TRUE(bitmap != NULL && eng_texture_create(f.engine, bitmap, 2, 2, 0));
    eng_surface_t *surface = eng_texture_surface(f.engine, bitmap, -1);
    ASSERT_TRUE(surface != NULL && surface->rgba != NULL);
    const uint8_t alphas[4] = {50, 0, 255, 100}; /* (0,0), (1,0), (0,1), (1,1) */
    for (int i = 0; i < 4; i++) {
        surface->rgba[4 * i + 3] = alphas[i];
    }
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_FLOAT_EQ(25.5f, mesh_vertex(&f, mesh, 0).y, 1e-4f); /* 255 x 10 / 100 */
    ASSERT_FLOAT_EQ(10.0f, mesh_vertex(&f, mesh, 1).y, 1e-4f);
    ASSERT_FLOAT_EQ(5.0f, mesh_vertex(&f, mesh, 2).y, 1e-4f);
    ASSERT_FLOAT_EQ(0.0f, mesh_vertex(&f, mesh, 3).y, 0.0f);
    fixture_end(&f);
}

TEST(engine_tt, set_mapping_tiles_offsets_and_copies_materials)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t mesh = 0;
    nmo_object_id_t ground = grid_object(&f, "Ground", 3, &mesh);
    nmo_object_id_t from = fixture_create(&f, NMO_CID_MATERIAL, "From");
    nmo_object_id_t to = fixture_create(&f, NMO_CID_MATERIAL, "To");
    ASSERT_TRUE(ground && from && to);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t mapping = started_block(&f, GUID_SET_MAPPING, "Mapping");
    nmo_object_id_t values = started_block(&f, GUID_SET_MATERIAL_VALUES, "Values");
    ASSERT_TRUE(mapping && values);
    fixture_input_int(&f, fixture_target(&f, mapping), (int32_t)ground);
    fixture_input_int(&f, BLOCK_PIN(&f, mapping, 0), -1);
    const float offset[2] = {0.5f, 0.0f}, tile[2] = {2.0f, 2.0f};
    fixture_input_value(&f, BLOCK_PIN(&f, mapping, 3), offset, sizeof(offset));
    fixture_input_value(&f, BLOCK_PIN(&f, mapping, 4), tile, sizeof(tile));
    fixture_input_int(&f, fixture_target(&f, values), (int32_t)to);
    fixture_input_int(&f, BLOCK_PIN(&f, values, 0), (int32_t)from);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    nmo_material_state_t *source = eng_material_mut(f.engine, from);
    ASSERT_TRUE(source != NULL);
    source->diffuse.g = 0.25f;
    source->power = 7.0f;
    source->two_sided = true;
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));

    /* U and V in [0, 1] round their middle: tiled by 2 (V the other way round) then offset */
    nmo_vector2_t middle = mesh_uv(&f, mesh, -1, 4), corner = mesh_uv(&f, mesh, -1, 8);
    ASSERT_FLOAT_EQ(1.0f, middle.x, 1e-6f);
    ASSERT_FLOAT_EQ(0.5f, middle.y, 1e-6f);
    ASSERT_FLOAT_EQ(2.0f, corner.x, 1e-6f);
    ASSERT_FLOAT_EQ(1.5f, corner.y, 1e-6f);
    nmo_engine_material_t copied;
    ASSERT_TRUE(nmo_engine_material(f.engine, to, &copied));
    ASSERT_FLOAT_EQ(0.25f, copied.diffuse[1], 0.0f);
    ASSERT_FLOAT_EQ(7.0f, copied.power, 0.0f);
    ASSERT_TRUE(copied.two_sided);
    fixture_end(&f);
}

TEST(engine_tt, cel_shading_and_aniso_add_their_channels)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t cel_mesh = 0, aniso_mesh = 0;
    nmo_object_id_t toon = grid_object(&f, "Toon", 2, &cel_mesh);
    nmo_object_id_t shiny = grid_object(&f, "Shiny", 2, &aniso_mesh);
    nmo_object_id_t sun = placed(&f, NMO_CID_LIGHT, "Sun", 0.5f, 10.0f, 0.5f);
    nmo_object_id_t eye = placed(&f, NMO_CID_3DENTITY, "Eye", 1.0f, 10.0f, 0.0f);
    ASSERT_TRUE(toon && shiny && sun && eye);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t cel = started_block(&f, GUID_CEL_SHADING, "Cel");
    nmo_object_id_t aniso = started_block(&f, GUID_ANISO_MAPPING, "Aniso");
    ASSERT_TRUE(cel && aniso);
    fixture_input_int(&f, fixture_target(&f, cel), (int32_t)toon);
    fixture_input_int(&f, BLOCK_PIN(&f, cel, 0), (int32_t)sun);
    const float red[4] = {1.0f, 0.0f, 0.0f, 1.0f};
    fixture_input_value(&f, BLOCK_PIN(&f, cel, 1), red, sizeof(red));
    fixture_input_int(&f, BLOCK_PIN(&f, cel, 2), 1); /* Outline */
    fixture_input_int(&f, fixture_target(&f, aniso), (int32_t)shiny);
    fixture_input_int(&f, BLOCK_PIN(&f, aniso, 0), (int32_t)eye); /* light and camera together */
    fixture_input_int(&f, BLOCK_PIN(&f, aniso, 1), (int32_t)eye);
    fixture_input_int(&f, BLOCK_PIN(&f, aniso, 2), 4);
    fixture_input_int(&f, BLOCK_PIN(&f, aniso, 5), 1);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));

    /* Cel: a channel facing the light all over (U 1) on a tone texture of red */
    nmo_engine_mesh_t out;
    ASSERT_TRUE(nmo_engine_mesh(f.engine, cel_mesh, &out));
    ASSERT_EQ(1, out.channel_count);
    ASSERT_EQ(VXBLEND_ONE, out.channels[0].source_blend);
    ASSERT_EQ(VXBLEND_ZERO, out.channels[0].dest_blend);
    ASSERT_FLOAT_EQ(1.0f, mesh_uv(&f, cel_mesh, 0, 3).x, 0.0f);
    nmo_engine_material_t look;
    ASSERT_TRUE(nmo_engine_material(f.engine, out.channels[0].material, &look));
    nmo_engine_image_t image;
    ASSERT_TRUE(nmo_engine_texture_image(f.engine, look.texture, &image));
    ASSERT_EQ(16, image.width);
    ASSERT_EQ(127, image.rgba[0]);      /* texel 0: half the colour */
    ASSERT_EQ(255, image.rgba[4 * 10]); /* texel 10: half of the colour plus white */
    ASSERT_EQ(127, image.rgba[4 * 10 + 1]);

    /* Outline: the toon drawn again after itself, in wireframe over everything */
    eng_show(f.engine, toon, 1);
    eng_show(f.engine, cel_mesh, 1);
    nmo_engine_frame_t frame;
    ASSERT_EQ(NMO_OK, nmo_engine_render_frame(f.engine, &frame));
    int toon_draws = 0;
    const nmo_engine_draw_t *outline = NULL;
    for (int32_t d = 0; d < frame.draw_count; d++) {
        if (frame.draws[d].kind == NMO_ENGINE_DRAW_MESH && frame.draws[d].object == toon) {
            if (toon_draws++ == 1) {
                outline = &frame.draws[d];
            }
        }
    }
    ASSERT_EQ(2, toon_draws);
    ASSERT_TRUE(outline != NULL && outline->wireframe && outline->no_z_test);

    /* Aniso: added on (ONE, ONE); vertex (1,0,0): base (cos 1, sin 1) through a light and camera
       straight up */
    ASSERT_TRUE(nmo_engine_mesh(f.engine, aniso_mesh, &out));
    ASSERT_EQ(1, out.channel_count);
    ASSERT_EQ(VXBLEND_ONE, out.channels[0].dest_blend);
    nmo_vector2_t uv = mesh_uv(&f, aniso_mesh, 0, 1);
    ASSERT_FLOAT_EQ(0.0f, uv.x, 1e-6f);
    ASSERT_FLOAT_EQ((float)(cos(1.0) + sin(1.0)), uv.y, 1e-5f);
    ASSERT_TRUE(nmo_engine_object_named(f.engine, "Tex AnisoMap", NMO_CID_TEXTURE) != 0);
    fixture_end(&f);
}

TEST(engine_tt, bump_and_refraction_move_uvs_toward_light_and_eye)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t bump_mesh = 0, glass_mesh = 0;
    nmo_object_id_t bumped = grid_object(&f, "Bumped", 2, &bump_mesh);
    nmo_object_id_t glass = grid_object(&f, "Glass", 2, &glass_mesh);
    nmo_object_id_t lamp = placed(&f, NMO_CID_3DENTITY, "Lamp", 1.0f, 0.0f, -100.0f);
    nmo_object_id_t eye = placed(&f, NMO_CID_3DENTITY, "Eye", 0.0f, 10.0f, 0.0f);
    ASSERT_TRUE(bumped && glass && lamp && eye);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t bump = started_block(&f, GUID_BUMP_MAP, "Bump");
    nmo_object_id_t refraction = started_block(&f, GUID_REFRACTION_MAPPING, "Refraction");
    ASSERT_TRUE(bump && refraction);
    fixture_input_int(&f, fixture_target(&f, bump), (int32_t)bumped);
    fixture_input_int(&f, BLOCK_PIN(&f, bump, 0), -1);
    fixture_input_int(&f, BLOCK_PIN(&f, bump, 1), (int32_t)lamp);
    const float emboss = 0.5f, depth = 10.0f, factor = 0.95f;
    fixture_input_value(&f, BLOCK_PIN(&f, bump, 2), &emboss, sizeof(emboss));
    fixture_input_int(&f, fixture_target(&f, refraction), (int32_t)glass);
    fixture_input_int(&f, BLOCK_PIN(&f, refraction, 0), -1);
    fixture_input_int(&f, BLOCK_PIN(&f, refraction, 1), (int32_t)eye);
    fixture_input_value(&f, BLOCK_PIN(&f, refraction, 2), &depth, sizeof(depth));
    fixture_input_value(&f, BLOCK_PIN(&f, refraction, 3), &factor, sizeof(factor));
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));

    /* Bump: vertex 3 (1,0,1) is only the second face's third: its edge to vertex 1 points at the
       lamp (U + emboss), its edge to vertex 2 across it (V kept) */
    nmo_vector2_t uv = mesh_uv(&f, bump_mesh, -1, 3);
    ASSERT_FLOAT_EQ(1.5f, uv.x, 1e-4f);
    ASSERT_FLOAT_EQ(1.0f, uv.y, 1e-4f);

    /* Refraction: under the eye straight down to Depth; vertex (1,0,0) bent outward */
    uv = mesh_uv(&f, glass_mesh, -1, 0);
    ASSERT_FLOAT_EQ(0.0f, uv.x, 1e-6f);
    ASSERT_FLOAT_EQ(0.0f, uv.y, 1e-6f);
    double tx = -1.0 / sqrt(101.0), ty = 10.0 / sqrt(101.0);
    double rx = -tx, ry = -(ty + 0.95);
    double rl = sqrt(rx * rx + ry * ry);
    double t = -10.0 / (ry / rl);
    uv = mesh_uv(&f, glass_mesh, -1, 1);
    ASSERT_FLOAT_EQ((float)(rx / rl * t + 1.0), uv.x, 1e-4f);
    ASSERT_FLOAT_EQ(0.0f, uv.y, 1e-6f);
    fixture_end(&f);
}

TEST(engine_tt, save_alpha_moves_alpha_into_the_colour_and_saves)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t texture = fixture_create(&f, NMO_CID_TEXTURE, "Mask");
    ASSERT_TRUE(texture != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t save = started_block(&f, GUID_SAVE_ALPHA, "Save");
    ASSERT_TRUE(save != 0);
    fixture_input_int(&f, fixture_target(&f, save), (int32_t)texture);
    input_text(&f, BLOCK_PIN(&f, save, 0), "mask.tga");
    fixture_commit(&f, NULL);
    written_t written;
    memset(&written, 0, sizeof(written));
    nmo_engine_set_file_writer(f.engine, keep_written, &written);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    eng_texture_t *bitmap = eng_texture(f.engine, texture);
    ASSERT_TRUE(bitmap != NULL && eng_texture_create(f.engine, bitmap, 2, 2, 0));
    eng_surface_t *surface = eng_texture_surface(f.engine, bitmap, -1);
    ASSERT_TRUE(surface != NULL);
    surface->rgba[3] = 200;
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1, written.count);
    ASSERT_STR_EQ("mask.tga", written.name);
    ASSERT_TRUE(written.size > 16);
    ASSERT_EQ(200, surface->rgba[0]);
    ASSERT_EQ(200, surface->rgba[2]);
    ASSERT_EQ(0, surface->rgba[3]);
    fixture_end(&f);
}

TEST(engine_tt, fsaa_bitmap_font_and_frustum_clipping)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t font = fixture_create(&f, NMO_CID_MATERIAL, "Font");
    nmo_object_id_t camera = placed(&f, NMO_CID_CAMERA, "Camera", 0.0f, 0.0f, 0.0f);
    nmo_object_id_t front = unit_cube(&f, "Front", 0.0f, 0.0f, 10.0f);
    nmo_object_id_t behind = unit_cube(&f, "Behind", 0.0f, 0.0f, -10.0f);
    ASSERT_TRUE(font && camera && front && behind);
    nmo_camera_state_t *lens = (nmo_camera_state_t *)fixture_state(&f, camera);
    lens->fov = 1.0f;
    lens->near_plane = 1.0f;
    lens->far_plane = 1000.0f;
    lens->aspect_width = 4;
    lens->aspect_height = 3;
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t fsaa = started_block(&f, GUID_SET_FSAA, "FSAA");
    nmo_object_id_t text = started_block(&f, GUID_BITMAP_FONT, "Text");
    nmo_object_id_t clip = started_block(&f, GUID_VIEW_FRUSTUM_CLIPPING, "Clip");
    ASSERT_TRUE(fsaa && text && clip);
    fixture_input_int(&f, BLOCK_PIN(&f, clip, 0), (int32_t)camera);
    fixture_input_int(&f, BLOCK_PIN(&f, fsaa, 0), 1);
    fixture_input_int(&f, BLOCK_PIN(&f, text, 0), (int32_t)font);
    const float position[2] = {3.0f, 4.0f}, scale[2] = {1.0f, 2.0f};
    fixture_input_value(&f, BLOCK_PIN(&f, text, 1), position, sizeof(position));
    fixture_input_value(&f, BLOCK_PIN(&f, text, 2), scale, sizeof(scale));
    input_text(&f, BLOCK_PIN(&f, text, 3), "AB");
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    nmo_engine_frame_t frame;
    ASSERT_EQ(NMO_OK, nmo_engine_render_frame(f.engine, &frame));
    ASSERT_TRUE(frame.antialias);
    ASSERT_TRUE((eng_object_visibility(f.engine, front) & CK_OBJECT_VISIBLE) != 0); /* in the camera's view */
    ASSERT_TRUE((eng_object_visibility(f.engine, behind) & CK_OBJECT_VISIBLE) == 0);

    /* A quad a letter at Z 10; 'A' is cell 33: column 1, row 2 of the 16 x 16 texture */
    nmo_object_id_t mesh = nmo_engine_object_named(f.engine, "Mesh", NMO_CID_MESH);
    ASSERT_TRUE(nmo_engine_object_named(f.engine, "Ent", NMO_CID_3DENTITY) != 0 && mesh != 0);
    nmo_engine_mesh_t out;
    ASSERT_TRUE(nmo_engine_mesh(f.engine, mesh, &out));
    ASSERT_EQ(8, out.vertex_count);
    ASSERT_FLOAT_EQ(3.0f, out.vertices[1].position.x, 0.0f);
    ASSERT_FLOAT_EQ(6.0f, out.vertices[1].position.y, 0.0f);
    ASSERT_FLOAT_EQ(10.0f, out.vertices[1].position.z, 0.0f);
    ASSERT_FLOAT_EQ(0.0625f, out.vertices[1].uv.x, 0.0f);
    ASSERT_FLOAT_EQ(0.125f, out.vertices[1].uv.y, 0.0f);
    ASSERT_FLOAT_EQ(5.0f, out.vertices[6].position.x, 0.0f); /* 'B' ends 2 to the right */
    ASSERT_EQ(font, nmo_engine_mesh_material(f.engine, mesh, (int32_t)out.faces[3].material_group_idx));
    fixture_end(&f);
}

TEST(engine_tt, sky_around_follows_the_viewpoint)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t sky = started_block(&f, GUID_SKY_AROUND, "Sky");
    ASSERT_TRUE(sky != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, sky, 1), 2); /* Off two frames on */
    nmo_object_id_t sides = local_of(&f, sky, 1), top = local_of(&f, sky, 2), bottom = local_of(&f, sky, 3);
    ASSERT_TRUE(sides && top && bottom);
    fixture_commit(&f, NULL);
    const int32_t four = 4, yes = 1;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, sides, &four, sizeof(four)));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, top, &yes, sizeof(yes)));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, bottom, &yes, sizeof(yes)));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));

    /* Four square sides of radius 70 (chord 70 sqrt 2), each with a top and a bottom triangle */
    nmo_object_id_t ring = nmo_engine_object_named(f.engine, "TT_SkyAround_Entity", NMO_CID_3DENTITY);
    nmo_object_id_t mesh = nmo_engine_object_named(f.engine, "TT_SkyAround_Mesh", NMO_CID_MESH);
    ASSERT_TRUE(ring != 0 && mesh != 0);
    nmo_engine_mesh_t out;
    ASSERT_TRUE(nmo_engine_mesh(f.engine, mesh, &out));
    ASSERT_EQ(40, out.vertex_count);
    ASSERT_EQ(16, out.face_count);
    ASSERT_TRUE(out.prelit);
    ASSERT_FLOAT_EQ(70.0f, out.vertices[0].position.x, 1e-4f);
    ASSERT_FLOAT_EQ(-35.0f * sqrtf(2.0f), out.vertices[0].position.y, 1e-3f);
    ASSERT_FLOAT_EQ(0.5f, out.vertices[6].uv.x, 0.0f); /* the top fan's middle */
    ASSERT_TRUE((eng_object_visibility(f.engine, ring) & CK_OBJECT_VISIBLE) != 0);
    eng_matrix_t eye;
    eng_render_viewpoint(f.engine, &eye);
    int32_t index = eng_entity_index(f.engine, ring);
    ASSERT_TRUE(index >= 0);
    ASSERT_FLOAT_EQ(eye.m[3][0], eng_entity_at(f.engine, index)->world.m[3][0], 1e-5f);
    ASSERT_FLOAT_EQ(eye.m[3][2], eng_entity_at(f.engine, index)->world.m[3][2], 1e-5f);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_TRUE((eng_object_visibility(f.engine, ring) & CK_OBJECT_VISIBLE) == 0); /* Off */
    fixture_end(&f);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(engine_tt, curve_blocks_pick_points_project_and_collide);
    REGISTER_TEST(engine_tt, bounding_spheres_meet_and_the_missile_homes_in);
    REGISTER_TEST(engine_tt, follow_camera_eases_the_camera_and_its_target);
    REGISTER_TEST(engine_tt, generate_plane_makes_its_entity_and_mesh);
    REGISTER_TEST(engine_tt, sinus_and_magnet_deform_their_meshes);
    REGISTER_TEST(engine_tt, ripple_and_pms_waves_move_only_heights);
    REGISTER_TEST(engine_tt, high_map_meshform_raises_vertices_by_texel_alpha);
    REGISTER_TEST(engine_tt, set_mapping_tiles_offsets_and_copies_materials);
    REGISTER_TEST(engine_tt, cel_shading_and_aniso_add_their_channels);
    REGISTER_TEST(engine_tt, bump_and_refraction_move_uvs_toward_light_and_eye);
    REGISTER_TEST(engine_tt, save_alpha_moves_alpha_into_the_colour_and_saves);
    REGISTER_TEST(engine_tt, fsaa_bitmap_font_and_frustum_clipping);
    REGISTER_TEST(engine_tt, sky_around_follows_the_viewpoint);
TEST_MAIN_END()
