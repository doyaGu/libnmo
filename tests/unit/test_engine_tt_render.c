#include "engine_tt_mesh_fixture.h"

#define GUID_TT_SKY NMO_GUID(0x36691920, 0x3b261630)
#define GUID_TT_SIMPLE_SHADOW NMO_GUID(0x7f0517c2, 0x52cc76bb)
#define GUID_SHADOW_PLANE NMO_GUID(0x137c3d66, 0x3ff1752d)
#define GUID_SHADOW_MAPPING NMO_GUID(0x334c7dfe, 0x47c81a31)
#define GUID_REAL_SHADOW_MAPPING NMO_GUID(0x452816af, 0x681a3a81)
#define GUID_LENS_FLARE NMO_GUID(0x241b32a5, 0x71fe3357)
#define GUID_SCENE_STENCIL_SHADOW NMO_GUID(0x4dcf4ca0, 0x474e25ec)
#define GUID_SET_2D_SPRITE_OLD NMO_GUID(0x56680b62, 0x23083054)
#define GUID_SET_3D_SPRITE NMO_GUID(0x408e30b5, 0x22a07ada)
#define GUID_GET_UV_2D_SPRITE NMO_GUID(0x4f16689a, 0x472b1c63)
#define GUID_TT_PUSH_BUTTON NMO_GUID(0x4df00dac, 0x562c27da)
#define GUID_MOTOR_SOUND NMO_GUID(0x1a1a67aa, 0x664108ed)
#define GUID_LOAD_MOTOR_SETTINGS NMO_GUID(0x0f822838, 0x74116583)
#define GUID_FONT_COORDINATES NMO_GUID(0x73e256e5, 0x6552118e)
#define GUID_CREATE_FONT NMO_GUID(0x7d644088, 0x40dd0349)

/* Whether the world's CKWaveSound of `id` loops (CK_WAVESOUND_LOOPED) */
static bool looped(engine_fixture_t *f, nmo_object_id_t id)
{
    const nmo_wavesound_state_t *state = eng_sound_state(f->engine, id);
    return state != NULL && (state->state_flags & CK_WAVESOUND_LOOPED) != 0;
}

/* The Floor attribute on `object` (while editing) */
static void floor_attribute(engine_fixture_t *f, nmo_object_id_t object)
{
    nmo_manager_entry_create_options_t options = {.enabled = true, .attribute_type_guid = CKPGUID_FLOOR,
        .category = "Floor Manager", .has_compatible_class_id = true, .compatible_class_id = NMO_CID_3DENTITY,
        .has_flags = true, .flags = 0};
    uint32_t attribute = 0;
    ASSERT_EQ(NMO_OK, nmo_object_edit_ensure_attribute_manager_entry(nmo_script_edit_document_edit(f->tx), "Floor",
                                                                     &options, &attribute));
    nmo_object_id_t parameter = fixture_create(f, NMO_CID_PARAMETEROUT, "Floor");
    nmo_parameter_state_t *state = (nmo_parameter_state_t *)fixture_state(f, parameter);
    state->has_state = true;
    state->mode = CKPARAM_MODE_BUFFER;
    state->type_guid = CKPGUID_FLOOR;
    ASSERT_EQ(NMO_OK, nmo_array_alloc(&state->buffer_data, 1, 20, NULL));
    memset(state->buffer_data.data, 0, 20);
    ASSERT_EQ(NMO_OK, nmo_beobject_attribute_array_append(&((nmo_beobject_state_t *)fixture_state(f, object))->attributes,
                                                          parameter, attribute, NULL));
}

static const nmo_engine_draw_t *mesh_draw_of(const nmo_engine_frame_t *frame, nmo_object_id_t mesh)
{
    for (int32_t i = 0; i < frame->draw_count; i++) {
        if (frame->draws[i].kind == NMO_ENGINE_DRAW_MESH && frame->draws[i].mesh == mesh) {
            return &frame->draws[i];
        }
    }
    return NULL;
}

TEST(engine_tt, prism_sky_and_simple_shadow_replay_their_render_state)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 8u * 1024u * 1024u;
#endif
    nmo_object_id_t ground_mesh = 0;
    nmo_object_id_t ground = grid_object(&f, "Ground", 11, &ground_mesh);
    nmo_object_id_t box = unit_cube(&f, "Caster", 5.0f, 2.0f, 5.0f);
    ASSERT_TRUE(ground != 0 && box != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    floor_attribute(&f, ground);
    nmo_object_id_t sky = started_block(&f, GUID_TT_SKY, "Prism sky");
    nmo_object_id_t shadow = started_block(&f, GUID_TT_SIMPLE_SHADOW, "Floor shadow");
    ASSERT_TRUE(sky != 0 && shadow != 0);
    fixture_input_int(&f, fixture_target(&f, shadow), (int32_t)box);
    fixture_input_int(&f, BLOCK_PIN(&f, sky, 2), (int32_t)box);
    const float distortion = 0.25f;
    fixture_input_value(&f, BLOCK_PIN(&f, sky, 0), &distortion, sizeof(distortion));
    const float color[4] = {0.25f, 0.5f, 1.0f, 0.5f};
    fixture_input_value(&f, BLOCK_PIN(&f, sky, 1), color, sizeof(color));
    fixture_link(&f, f.script_in, BLOCK_IN(&f, sky, 1), 2);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, shadow, 1), 2);
    nmo_object_id_t sides = local_of(&f, sky, 0);
    nmo_object_id_t top = local_of(&f, sky, 1);
    nmo_object_id_t bottom = local_of(&f, sky, 2);
    ASSERT_TRUE(sides != 0 && top != 0 && bottom != 0);
    fixture_commit(&f, NULL);
    const int32_t four = 4, yes = 1;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, sides, &four, sizeof(four)));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, top, &yes, sizeof(yes)));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, bottom, &yes, sizeof(yes)));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    const float world[16] = {2, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 5, 2, 5, 1};
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, box, world, false));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));

    nmo_object_id_t prism = nmo_engine_object_named(f.engine, "TT_Sky_Mesh", NMO_CID_MESH);
    ASSERT_TRUE(prism != 0);
    nmo_engine_mesh_t mesh;
    ASSERT_TRUE(nmo_engine_mesh(f.engine, prism, &mesh));
    ASSERT_EQ(40, mesh.vertex_count);
    ASSERT_EQ(16, mesh.face_count);
    ASSERT_EQ(0x804080FFu, mesh.colors[0]);
    ASSERT_TRUE(nmo_engine_mesh(f.engine, ground_mesh, &mesh));
    ASSERT_EQ(0, mesh.channel_count);
#ifdef NMO_HAS_CHECKPOINTS
    nmo_region_image_t *queued = nmo_region_image_create(f.engine->runtime_region);
    ASSERT_NOT_NULL(queued);
#endif

    nmo_engine_frame_t frame;
    ASSERT_EQ(NMO_OK, nmo_engine_render_frame(f.engine, &frame));
    const nmo_engine_draw_t *sky_draw = mesh_draw_of(&frame, prism);
    ASSERT_NOT_NULL(sky_draw);
    ASSERT_EQ(&frame.draws[0], sky_draw);
    ASSERT_TRUE(sky_draw->no_z_test && sky_draw->no_z_write);
    ASSERT_FLOAT_EQ(2.0f, sky_draw->world[0], 0.0f);
    ASSERT_FLOAT_EQ(frame.view[12], sky_draw->world[12], 0.0f);
    ASSERT_FLOAT_EQ(0.5f + 0.25f * (3.14159265358979f - 0.5f), sky_draw->fov, 1e-6f);
    ASSERT_TRUE(nmo_engine_mesh(f.engine, ground_mesh, &mesh));
    ASSERT_EQ(1, mesh.channel_count);
    nmo_object_id_t material = nmo_engine_object_named(f.engine, "TT_SimpleShadow Material", NMO_CID_MATERIAL);
    ASSERT_EQ(material, mesh.channels[0].material);
    ASSERT_EQ(VXBLEND_SRCCOLOR, mesh.channels[0].dest_blend);

    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_render_frame(f.engine, &frame));
    ASSERT_TRUE(mesh_draw_of(&frame, prism) == NULL);
    ASSERT_TRUE(nmo_engine_mesh(f.engine, ground_mesh, &mesh));
    ASSERT_EQ(0, mesh.channel_count);

#ifdef NMO_HAS_CHECKPOINTS
    ASSERT_EQ(NMO_OK, nmo_memory_region_restore(f.engine->runtime_region, queued));
    ASSERT_EQ(NMO_OK, nmo_engine_render_frame(f.engine, &frame));
    ASSERT_NOT_NULL(mesh_draw_of(&frame, prism));
    ASSERT_TRUE(nmo_engine_mesh(f.engine, ground_mesh, &mesh));
    ASSERT_EQ(1, mesh.channel_count);
    ASSERT_EQ(material, mesh.channels[0].material);
    nmo_region_image_destroy(queued);
#endif
    fixture_end(&f);
}

/* The frame's TRIANGLES draw of `object`; NULL for none */
static const nmo_engine_draw_t *triangles_of(const nmo_engine_frame_t *frame, nmo_object_id_t object)
{
    for (int32_t i = 0; i < frame->draw_count; i++) {
        if (frame->draws[i].kind == NMO_ENGINE_DRAW_TRIANGLES && frame->draws[i].object == object) {
            return &frame->draws[i];
        }
    }
    return NULL;
}

TEST(engine_tt, shadow_plane_and_mapping_project_the_box_from_the_light)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t ground_mesh = 0;
    nmo_object_id_t ground = grid_object(&f, "Ground", 11, &ground_mesh); /* 0 to 10 in X and Z */
    nmo_object_id_t box = unit_cube(&f, "Box", 5.0f, 2.0f, 5.0f);
    nmo_object_id_t lamp = placed(&f, NMO_CID_LIGHT, "Lamp", 5.0f, 10.0f, 5.0f);
    ASSERT_TRUE(ground && box && lamp);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    floor_attribute(&f, ground);
    nmo_object_id_t plane = started_block(&f, GUID_SHADOW_PLANE, "Plane");
    nmo_object_id_t mapping = started_block(&f, GUID_SHADOW_MAPPING, "Mapping");
    ASSERT_TRUE(plane && mapping);
    const float size[2] = {1.0f, 1.0f};
    nmo_object_id_t blocks[2] = {plane, mapping};
    for (int i = 0; i < 2; i++) {
        fixture_input_int(&f, fixture_target(&f, blocks[i]), (int32_t)box);
        fixture_input_int(&f, BLOCK_PIN(&f, blocks[i], 0), (int32_t)lamp);
        fixture_input_value(&f, BLOCK_PIN(&f, blocks[i], 2), size, sizeof(size));
        fixture_input_int(&f, BLOCK_PIN(&f, blocks[i], 3), VXBLEND_ZERO);
        fixture_input_int(&f, BLOCK_PIN(&f, blocks[i], 4), VXBLEND_SRCCOLOR);
    }
    fixture_link(&f, f.script_in, BLOCK_IN(&f, mapping, 1), 2); /* Off two frames on */
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));

    /* Plane: the light 8 above, the floor 10 under it: the box's corners 1.25 times as far out */
    nmo_engine_frame_t frame;
    ASSERT_EQ(NMO_OK, nmo_engine_render_frame(f.engine, &frame));
    const nmo_engine_draw_t *quad = triangles_of(&frame, box);
    ASSERT_TRUE(quad != NULL);
    ASSERT_EQ(6, quad->vertex_count);
    ASSERT_TRUE(quad->no_z_test);
    ASSERT_EQ(VXBLEND_SRCCOLOR, quad->dest_blend);
    const nmo_engine_vertex_t *corner = &frame.vertices[quad->first_vertex];
    ASSERT_FLOAT_EQ(5.625f, corner->x, 1e-4f);
    ASSERT_FLOAT_EQ(0.0f, corner->y, 1e-4f);
    ASSERT_FLOAT_EQ(5.625f, corner->z, 1e-4f);

    /* Mapping: a channel on the floor, its UVs across that rectangle (1.25 wide round the box) */
    nmo_engine_mesh_t out;
    ASSERT_TRUE(nmo_engine_mesh(f.engine, ground_mesh, &out));
    ASSERT_EQ(1, out.channel_count);
    ASSERT_EQ(nmo_engine_object_named(f.engine, "SimpleShadow Material", NMO_CID_MATERIAL), out.channels[0].material);
    ASSERT_EQ(VXBLEND_ZERO, out.channels[0].source_blend);
    nmo_vector2_t under = mesh_uv(&f, ground_mesh, 0, 60), farther = mesh_uv(&f, ground_mesh, 0, 0); /* (5,0,5), (0,0,0) */
    ASSERT_FLOAT_EQ(0.5f, under.x, 1e-5f);
    ASSERT_FLOAT_EQ(0.5f, under.y, 1e-5f);
    ASSERT_FLOAT_EQ(-3.5f, farther.x, 1e-4f);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_TRUE(nmo_engine_mesh(f.engine, ground_mesh, &out));
    ASSERT_EQ(0, out.channel_count); /* Off */
    fixture_end(&f);
}

/* TT RealShadowMapping: the light 8 above the box (Light-Vector from it), the floor 2 under it: the
   corners (the box's radius out) 1.25 times as far out round (5, 0, 5). Off stops the block, but
   its callback places the shadow once more first. */
TEST(engine_tt, real_shadow_mapping_throws_the_square_from_the_light)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t ground_mesh = 0;
    nmo_object_id_t ground = grid_object(&f, "Ground", 11, &ground_mesh);
    nmo_object_id_t box = unit_cube(&f, "Box", 5.0f, 2.0f, 5.0f);
    nmo_object_id_t texture = fixture_create(&f, NMO_CID_TEXTURE, "Shadow");
    ASSERT_TRUE(ground && box && texture);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    floor_attribute(&f, ground);
    nmo_object_id_t block = started_block(&f, GUID_REAL_SHADOW_MAPPING, "Real");
    ASSERT_TRUE(block != 0);
    const float light[3] = {0.0f, 8.0f, 0.0f}, size[2] = {1.0f, 1.0f};
    fixture_input_int(&f, fixture_target(&f, block), (int32_t)box);
    fixture_input_value(&f, BLOCK_PIN(&f, block, 0), light, sizeof(light));
    fixture_input_int(&f, BLOCK_PIN(&f, block, 1), (int32_t)texture);
    fixture_input_value(&f, BLOCK_PIN(&f, block, 2), size, sizeof(size));
    fixture_input_int(&f, BLOCK_PIN(&f, block, 3), VXBLEND_ZERO);
    fixture_input_int(&f, BLOCK_PIN(&f, block, 4), VXBLEND_SRCCOLOR);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, block, 1), 2); /* Off two frames on */
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    nmo_engine_frame_t frame;
    ASSERT_EQ(NMO_OK, nmo_engine_render_frame(f.engine, &frame));
    float r = eng_entity_radius(f.engine, eng_entity_index(f.engine, box));
    ASSERT_TRUE(r > 0.0f);
    float center[3] = {0}, corner[3] = {0};
    read_value(&f, BLOCK_POUT(&f, block, 0), center, sizeof(center));
    read_value(&f, BLOCK_POUT(&f, block, 3), corner, sizeof(corner));
    ASSERT_FLOAT_EQ(5.0f, center[0], 1e-4f);
    ASSERT_FLOAT_EQ(0.0f, center[1], 1e-4f);
    ASSERT_FLOAT_EQ(5.0f, center[2], 1e-4f);
    ASSERT_FLOAT_EQ(5.0f - 1.25f * r, corner[0], 1e-4f); /* the third corner: (-r, -r) */
    ASSERT_FLOAT_EQ(5.0f - 1.25f * r, corner[2], 1e-4f);
    nmo_engine_mesh_t out;
    ASSERT_TRUE(nmo_engine_mesh(f.engine, ground_mesh, &out));
    ASSERT_EQ(1, out.channel_count);
    nmo_object_id_t material = nmo_engine_object_named(f.engine, "SimpleShadow Material", NMO_CID_MATERIAL);
    ASSERT_EQ(material, out.channels[0].material);
    ASSERT_EQ(VXBLEND_ZERO, out.channels[0].source_blend);
    ASSERT_EQ(VXBLEND_SRCCOLOR, out.channels[0].dest_blend);
    nmo_engine_material_t desc;
    ASSERT_TRUE(nmo_engine_material(f.engine, material, &desc));
    ASSERT_EQ(texture, desc.texture);
    nmo_vector2_t under = mesh_uv(&f, ground_mesh, 0, 60), farther = mesh_uv(&f, ground_mesh, 0, 0); /* (5,0,5), (0,0,0) */
    ASSERT_FLOAT_EQ(0.5f, under.x, 1e-5f);
    ASSERT_FLOAT_EQ(0.5f, under.y, 1e-5f);
    ASSERT_FLOAT_EQ(-(5.0f - 1.25f * r) / (2.5f * r), farther.x, 1e-4f);
    /* A second render in the same frame must leave the consumed point outputs alone. */
    const nmo_object_id_t point = BLOCK_POUT(&f, block, 0);
    const float sentinel[3] = {-1.0f, -2.0f, -3.0f};
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, point, sentinel, sizeof(sentinel)));
    ASSERT_EQ(NMO_OK, nmo_engine_render_frame(f.engine, &frame));
    read_value(&f, point, center, sizeof(center));
    ASSERT_EQ(0, memcmp(sentinel, center, sizeof(center)));
    for (int i = 0; i < 3; i++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(NMO_OK, nmo_engine_render_frame(f.engine, &frame));
    }
    ASSERT_TRUE(nmo_engine_mesh(f.engine, ground_mesh, &out));
    ASSERT_EQ(1, out.channel_count); /* left where the last callback put it */
    ASSERT_FALSE(nmo_engine_behavior_is_active(f.engine, block));
    fixture_end(&f);
}

TEST(engine_tt, lens_flare_draws_its_flares_in_front_of_the_eye)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t camera = placed(&f, NMO_CID_CAMERA, "Camera", 0.0f, 0.0f, 0.0f);
    nmo_object_id_t sun = placed(&f, NMO_CID_LIGHT, "Sun", 0.0f, 0.0f, 100.0f);
    ASSERT_TRUE(camera && sun);
    nmo_camera_state_t *lens = (nmo_camera_state_t *)fixture_state(&f, camera);
    lens->fov = 1.0f;
    lens->near_plane = 1.0f;
    lens->far_plane = 1000.0f;
    lens->aspect_width = 4;
    lens->aspect_height = 3;
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t flare = started_block(&f, GUID_LENS_FLARE, "Flare");
    ASSERT_TRUE(flare != 0);
    fixture_input_int(&f, fixture_target(&f, flare), (int32_t)sun);
    const float multiplier[2] = {1.0f, 1.0f};
    fixture_input_value(&f, BLOCK_PIN(&f, flare, 2), multiplier, sizeof(multiplier));
    fixture_input_int(&f, BLOCK_PIN(&f, flare, 3), VXBLEND_ONE);
    fixture_input_int(&f, BLOCK_PIN(&f, flare, 4), VXBLEND_ONE);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, flare, 1), 2); /* Off two frames on */
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    eng_render_attach_camera(f.engine, camera);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));

    /* The default flare (at the light, 1 by 1) straight ahead: a quad round the axis at twice the
       near plane (1.01) */
    nmo_engine_frame_t frame;
    ASSERT_EQ(NMO_OK, nmo_engine_render_frame(f.engine, &frame));
    const nmo_engine_draw_t *quad = triangles_of(&frame, sun);
    ASSERT_TRUE(quad != NULL);
    ASSERT_EQ(6, quad->vertex_count);
    const nmo_engine_vertex_t *corner = &frame.vertices[quad->first_vertex];
    ASSERT_FLOAT_EQ(-1.0f, corner->x, 1e-5f);
    ASSERT_FLOAT_EQ(1.0f, corner->y, 1e-5f);
    ASSERT_FLOAT_EQ(2.02f, corner->z, 1e-5f);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_render_frame(f.engine, &frame));
    ASSERT_TRUE(triangles_of(&frame, sun) == NULL); /* Off */
    fixture_end(&f);
}

/* The StencilShadow attribute on `object` (while editing): mesh 0, fixed, length, redrawn */
static void stencil_shadow_attribute(engine_fixture_t *f, nmo_object_id_t object, bool fixed, float length, bool redraw)
{
    const nmo_guid_t type = NMO_GUID(469842135u, 437651951u);
    nmo_manager_entry_create_options_t options = {.enabled = true, .attribute_type_guid = type,
        .category = "Visuals FX", .has_compatible_class_id = true, .compatible_class_id = NMO_CID_3DENTITY,
        .has_flags = true, .flags = 0};
    uint32_t attribute = 0;
    ASSERT_EQ(NMO_OK, nmo_object_edit_ensure_attribute_manager_entry(nmo_script_edit_document_edit(f->tx),
                                                                     "StencilShadow", &options, &attribute));
    nmo_object_id_t parameter = fixture_create(f, NMO_CID_PARAMETEROUT, "StencilShadow");
    nmo_parameter_state_t *state = (nmo_parameter_state_t *)fixture_state(f, parameter);
    state->has_state = true;
    state->mode = CKPARAM_MODE_BUFFER;
    state->type_guid = type;
    ASSERT_EQ(NMO_OK, nmo_array_alloc(&state->buffer_data, 1, 16, NULL));
    memset(state->buffer_data.data, 0, 16);
    int32_t values[4] = {0, fixed ? 1 : 0, 0, redraw ? 1 : 0};
    memcpy(&values[2], &length, sizeof(length));
    const nmo_guid_t types[4] = {CKPGUID_INT, CKPGUID_BOOL, CKPGUID_FLOAT, CKPGUID_BOOL};
    for (int i = 0; i < 4; i++) {
        nmo_object_id_t field = fixture_create(f, NMO_CID_PARAMETERLOCAL, "Field");
        nmo_parameter_state_t *value = (nmo_parameter_state_t *)fixture_state(f, field);
        value->has_state = true;
        value->mode = CKPARAM_MODE_BUFFER;
        value->type_guid = types[i];
        ASSERT_EQ(NMO_OK, nmo_array_alloc(&value->buffer_data, 1, 4, NULL));
        memcpy(value->buffer_data.data, &values[i], 4);
        memcpy((uint8_t *)state->buffer_data.data + 4 * i, &field, 4);
    }
    ASSERT_EQ(NMO_OK, nmo_beobject_attribute_array_append(&((nmo_beobject_state_t *)fixture_state(f, object))->attributes,
                                                          parameter, attribute, NULL));
}

TEST(engine_tt, scene_stencil_shadow_extrudes_the_silhouette_and_masks_the_sprite)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t square_mesh = 0;
    nmo_object_id_t square = grid_object(&f, "Square", 2, &square_mesh); /* two faces, 1 by 1 */
    nmo_object_id_t lamp = placed(&f, NMO_CID_LIGHT, "Lamp", 0.5f, 10.0f, 0.5f);
    ASSERT_TRUE(square && lamp);
    ((nmo_3dentity_state_t *)fixture_state(&f, square))->world_matrix[13] = 2.0f;
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    stencil_shadow_attribute(&f, square, false, 100.0f, true);
    nmo_object_id_t shadow = started_block(&f, GUID_SCENE_STENCIL_SHADOW, "Shadows");
    ASSERT_TRUE(shadow != 0);
    fixture_input_int(&f, BLOCK_PIN(&f, shadow, 0), (int32_t)lamp);
    const float color[4] = {0.0f, 0.0f, 0.0f, 0.5f};
    fixture_input_value(&f, BLOCK_PIN(&f, shadow, 1), color, sizeof(color));
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));

    /* Lit from above, the square's four outer edges are its silhouette (the diagonal between two
       lit faces is not): five edges, four quads pushed 100 away from the light */
    nmo_object_id_t volume = nmo_engine_object_named(f.engine, "ShadowMesh", NMO_CID_MESH);
    nmo_object_id_t holder = nmo_engine_object_named(f.engine, "ShadowEnt", NMO_CID_3DENTITY);
    nmo_object_id_t sprite = nmo_engine_object_named(f.engine, "ShadowSprite", NMO_CID_2DENTITY);
    ASSERT_TRUE(volume != 0 && holder != 0 && sprite != 0);
    nmo_engine_mesh_t out;
    ASSERT_TRUE(nmo_engine_mesh(f.engine, volume, &out));
    ASSERT_EQ(20, out.vertex_count);
    const double reach = sqrt(0.25 + 64.0 + 0.25);
    ASSERT_FLOAT_EQ(0.0f, out.vertices[0].position.x, 0.0f);
    ASSERT_FLOAT_EQ((float)(-0.5 / reach * 100.0), out.vertices[2].position.x, 1e-3f);
    ASSERT_FLOAT_EQ((float)(-8.0 / reach * 100.0), out.vertices[2].position.y, 1e-3f);
    ASSERT_FLOAT_EQ(0.0f, out.vertices[16].position.y, 0.0f); /* the fifth slot unused */

    nmo_engine_frame_t frame;
    ASSERT_EQ(NMO_OK, nmo_engine_render_frame(f.engine, &frame));
    int volumes = 0, mirrored = 0, masked = 0, redrawn = 0;
    for (int32_t i = 0; i < frame.draw_count; i++) {
        const nmo_engine_draw_t *draw = &frame.draws[i];
        if (draw->object == holder && draw->stencil_only) {
            volumes++;
            mirrored += draw->mirrored ? 1 : 0;
        } else if (draw->object == sprite && draw->stencil.enabled && draw->stencil.func == VXCMP_NOTEQUAL &&
                   draw->stencil.ref == 0) {
            masked++;
        } else if (draw->object == square && draw->no_z_test && draw->stencil.enabled) {
            redrawn++;
        }
    }
    ASSERT_EQ(2, volumes); /* front, then turned over */
    ASSERT_EQ(1, mirrored);
    ASSERT_EQ(1, masked);
    ASSERT_EQ(1, redrawn);
    fixture_end(&f);
}

static float out_float(engine_fixture_t *f, nmo_object_id_t block, size_t pos)
{
    float value = -1.0f;
    read_value(f, BLOCK_POUT(f, block, pos), &value, sizeof(value));
    return value;
}

TEST(engine_tt, sprite_blocks_place_the_sprites_and_read_the_uvs)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t panel = fixture_create(&f, NMO_CID_2DENTITY, "Panel");
    nmo_object_id_t sprite = fixture_create(&f, NMO_CID_SPRITE3D, "Sprite");
    ASSERT_TRUE(panel != 0 && sprite != 0);
    nmo_sprite3d_state_t *state = (nmo_sprite3d_state_t *)fixture_state(&f, sprite);
    state->has_data = 1;
    nmo_sprite3d_state_set_size(state, (nmo_vector2_t){4.0f, 6.0f});
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t old = started_block(&f, GUID_SET_2D_SPRITE_OLD, "Old");
    nmo_object_id_t uv = fixture_block(&f, GUID_GET_UV_2D_SPRITE, "UV");
    nmo_object_id_t set3d = started_block(&f, GUID_SET_3D_SPRITE, "3D");
    ASSERT_TRUE(old && uv && set3d);
    fixture_link(&f, BLOCK_OUT(&f, old, 0), BLOCK_IN(&f, uv, 0), 0);
    fixture_input_int(&f, fixture_target(&f, old), (int32_t)panel);
    fixture_input_int(&f, fixture_target(&f, uv), (int32_t)panel);
    fixture_input_int(&f, fixture_target(&f, set3d), (int32_t)sprite);
    const float position[2] = {0.1f, 0.2f}, size[2] = {0.5f, 0.25f};
    const float left_right[2] = {0.25f, 0.75f}, top_bottom[2] = {0.0f, 0.5f};
    fixture_input_value(&f, BLOCK_PIN(&f, old, 0), position, sizeof(position));
    fixture_input_value(&f, BLOCK_PIN(&f, old, 1), size, sizeof(size));
    fixture_input_value(&f, BLOCK_PIN(&f, old, 2), left_right, sizeof(left_right));
    fixture_input_value(&f, BLOCK_PIN(&f, old, 3), top_bottom, sizeof(top_bottom));
    const float place[3] = {1.0f, 2.0f, 3.0f}, sprite_size[2] = {4.0f, 2.0f}, offset[2] = {0.5f, 0.0f};
    const float left_top[2] = {0.1f, 0.2f}, right_bottom[2] = {0.9f, 0.8f};
    fixture_input_value(&f, BLOCK_PIN(&f, set3d, 0), place, sizeof(place));
    fixture_input_value(&f, BLOCK_PIN(&f, set3d, 1), sprite_size, sizeof(sprite_size));
    fixture_input_value(&f, BLOCK_PIN(&f, set3d, 2), offset, sizeof(offset));
    fixture_input_value(&f, BLOCK_PIN(&f, set3d, 3), left_top, sizeof(left_top));
    fixture_input_value(&f, BLOCK_PIN(&f, set3d, 4), right_bottom, sizeof(right_bottom));
    fixture_commit(&f, NULL);
    const int32_t all_2d = 7, all_3d = 15; /* every input of "Add Input" */
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, local_of(&f, old, 0), &all_2d, sizeof(all_2d)));
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, local_of(&f, set3d, 0), &all_3d, sizeof(all_3d)));

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    /* The old one: the rect from the two vectors, the position and size homogeneous */
    const nmo_2dentity_state_t *entity = eng_2d(f.engine, panel);
    ASSERT_TRUE(entity != NULL && (entity->flags & CK_2DENTITY_USEHOMOGENEOUSCOORD) != 0);
    ASSERT_FLOAT_EQ(0.1f, entity->homogeneous_rect.left, 1e-6f);
    ASSERT_FLOAT_EQ(0.6f, entity->homogeneous_rect.right, 1e-6f);
    ASSERT_FLOAT_EQ(0.45f, entity->homogeneous_rect.bottom, 1e-6f);
    nmo_rect_t read = {0};
    read_value(&f, BLOCK_POUT(&f, uv, 0), &read, sizeof(read));
    ASSERT_FLOAT_EQ(0.25f, read.left, 0.0f);
    ASSERT_FLOAT_EQ(0.0f, read.top, 0.0f);
    ASSERT_FLOAT_EQ(0.75f, read.right, 0.0f);
    ASSERT_FLOAT_EQ(0.5f, read.bottom, 0.0f);
    /* The 3D one: sized 4 x 2, then the box moved to the offset with its size kept */
    const nmo_sprite3d_state_t *placed_sprite = eng_sprite3d(f.engine, sprite);
    ASSERT_TRUE(placed_sprite != NULL);
    ASSERT_FLOAT_EQ(-1.0f, placed_sprite->box_min.x, 1e-6f);
    ASSERT_FLOAT_EQ(3.0f, placed_sprite->box_max.x, 1e-6f);
    ASSERT_FLOAT_EQ(-1.0f, placed_sprite->box_min.y, 1e-6f);
    ASSERT_FLOAT_EQ(1.0f, placed_sprite->box_max.y, 1e-6f);
    ASSERT_FLOAT_EQ(0.9f, placed_sprite->uv_rect.right, 0.0f);
    ASSERT_FLOAT_EQ(0.2f, placed_sprite->uv_rect.top, 0.0f);
    eng_vector_t at = eng_entity_position(f.engine, eng_entity_index(f.engine, sprite), -1);
    ASSERT_FLOAT_EQ(2.0f, at.y, 1e-6f);
    ASSERT_FLOAT_EQ(3.0f, at.z, 1e-6f);
    fixture_end(&f);
}

TEST(engine_tt, push_button_swaps_materials_and_starts_with_the_button_down)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t frame = fixture_create(&f, NMO_CID_2DENTITY, "Frame");
    nmo_object_id_t materials[3];
    const char *names[3] = {"Released", "Pressed", "Rollover"};
    for (int i = 0; i < 3; i++) {
        materials[i] = fixture_create(&f, NMO_CID_MATERIAL, names[i]);
        ASSERT_TRUE(materials[i] != 0);
    }
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t button = started_block(&f, GUID_TT_PUSH_BUTTON, "Button");
    ASSERT_TRUE(frame != 0 && button != 0);
    fixture_input_int(&f, fixture_target(&f, button), (int32_t)frame);
    for (int i = 0; i < 3; i++) {
        fixture_input_int(&f, BLOCK_PIN(&f, button, (size_t)i), (int32_t)materials[i]);
    }
    /* Released, Roll Over, Mouse Down, Mouse Up */
    nmo_object_id_t outputs[4];
    for (size_t i = 0; i < 4; i++) {
        outputs[i] = fixture_block(&f, GUID_NOP, "Output");
        fixture_link(&f, BLOCK_OUT(&f, button, i), BLOCK_IN(&f, outputs[i], 0), 0);
    }
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    nmo_engine_set_entity_under_mouse(f.engine, frame);
    /* On over the button with the mouse up: Roll Over, and Mouse Up since On left it down */
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, outputs[1]));
    ASSERT_EQ(1u, runs(&f, outputs[3]));
    ASSERT_EQ(materials[2], eng_2d_material(f.engine, frame));
    nmo_engine_set_mouse_button(f.engine, 0, true);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, outputs[2]));
    ASSERT_EQ(materials[1], eng_2d_material(f.engine, frame));
    nmo_engine_set_mouse_button(f.engine, 0, false);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(2u, runs(&f, outputs[3]));
    ASSERT_EQ(materials[2], eng_2d_material(f.engine, frame));
    nmo_engine_set_entity_under_mouse(f.engine, 0);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, outputs[0]));
    ASSERT_EQ(materials[0], eng_2d_material(f.engine, frame));
    ASSERT_EQ(1u, runs(&f, outputs[1]));
    ASSERT_EQ(1u, runs(&f, outputs[2]));
    fixture_end(&f);
}

static nmo_object_id_t motor_sound(engine_fixture_t *f, const char *name)
{
    nmo_object_id_t id = fixture_create(f, NMO_CID_WAVESOUND, name);
    nmo_wavesound_state_t *state = (nmo_wavesound_state_t *)fixture_state(f, id);
    if (state == NULL) {
        return 0;
    }
    state->has_duration = 1;
    state->duration = 1000;
    return id;
}

TEST(engine_tt, motor_sound_plays_the_bands_of_the_loaded_settings)
{
    /* Two bands in the file; the third keeps the DLL's {2, 0.5, 20, 10, 0, 0} */
    static const char settings[] =
        "Volume:0.5\n"
        "PitchMax:2 PitchMin:1 vMax:10 vMin:0 vFadeIn:2 vFadeOut:8\n"
        "PitchMax:3 PitchMin:1 vMax:20 vMin:10 vFadeIn:12 vFadeOut:18\n";
    size_t length = strlen(NMO_TEST_SCRATCH_DIR) + sizeof("/motor.txt");
    char *path = (char *)malloc(length);
    ASSERT_NOT_NULL(path);
    memcpy(path, NMO_TEST_SCRATCH_DIR, strlen(NMO_TEST_SCRATCH_DIR));
    memcpy(path + strlen(NMO_TEST_SCRATCH_DIR), "/motor.txt", sizeof("/motor.txt"));
    FILE *out = fopen(path, "wb");
    free(path);
    ASSERT_NOT_NULL(out);
    ASSERT_EQ(sizeof(settings) - 1u, fwrite(settings, 1, sizeof(settings) - 1u, out));
    fclose(out);

    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t sounds[3] = {motor_sound(&f, "Low"), motor_sound(&f, "Middle"), motor_sound(&f, "High")};
    ASSERT_TRUE(sounds[0] && sounds[1] && sounds[2]);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t load = started_block(&f, GUID_LOAD_MOTOR_SETTINGS, "Load");
    nmo_object_id_t motor = fixture_block(&f, GUID_MOTOR_SOUND, "Motor");
    nmo_object_id_t missing = started_block(&f, GUID_LOAD_MOTOR_SETTINGS, "Missing");
    nmo_object_id_t error = fixture_block(&f, GUID_NOP, "Error");
    ASSERT_TRUE(load && motor && missing && error);
    input_text(&f, BLOCK_PIN(&f, load, 0), "motor.txt");
    input_text(&f, BLOCK_PIN(&f, missing, 0), "no motor.txt");
    fixture_link(&f, BLOCK_OUT(&f, missing, 1), BLOCK_IN(&f, error, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, load, 0), BLOCK_IN(&f, motor, 0), 0);
    const float speed = 1.0f, global_volume = 0.8f;
    fixture_input_value(&f, BLOCK_PIN(&f, motor, 0), &speed, sizeof(speed));
    for (int i = 0; i < 3; i++) {
        fixture_input_int(&f, BLOCK_PIN(&f, motor, (size_t)i + 1u), (int32_t)sounds[i]);
    }
    fixture_input_value(&f, BLOCK_PIN(&f, motor, 4), &global_volume, sizeof(global_volume));
    nmo_object_id_t speed_source =
        nmo_parameterin_source_id((const nmo_parameterin_state_t *)fixture_state(&f, BLOCK_PIN(&f, motor, 0)));
    fixture_commit(&f, NULL);
    nmo_engine_set_file_resolver(f.engine, resolve_scratch, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, error));
    /* Speed 1 is in the first band only: pitch 1 + 1/10, half way up its fade in */
    ASSERT_FLOAT_EQ(1.1f, out_float(&f, motor, 0), 1e-6f);
    ASSERT_FLOAT_EQ(0.5f, out_float(&f, motor, 1), 1e-6f);
    ASSERT_FLOAT_EQ(0.0f, out_float(&f, motor, 3), 0.0f);
    const eng_sound_t *low = eng_sound(f.engine, sounds[0]);
    ASSERT_TRUE(low->playing && looped(&f, sounds[0]));
    ASSERT_FLOAT_EQ(0.2f, eng_sound_state(f.engine, sounds[0])->gain, 1e-6f); /* 0.5 x 0.8 x 0.5 */
    ASSERT_FALSE(eng_sound(f.engine, sounds[1])->playing); /* started silent, then stopped */
    ASSERT_TRUE(looped(&f, sounds[1]));

    const float faster = 15.0f;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, speed_source, &faster, sizeof(faster)));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_FALSE(eng_sound(f.engine, sounds[0])->playing);
    ASSERT_FLOAT_EQ(0.0f, out_float(&f, motor, 0), 0.0f);
    ASSERT_FLOAT_EQ(2.0f, out_float(&f, motor, 2), 1e-6f);
    ASSERT_FLOAT_EQ(1.0f, out_float(&f, motor, 3), 0.0f);
    ASSERT_TRUE(eng_sound(f.engine, sounds[1])->playing);
    ASSERT_FLOAT_EQ(0.4f, eng_sound_state(f.engine, sounds[1])->gain, 1e-6f);
    /* The default third band fades out from 0: 1 - 15/20 */
    ASSERT_FLOAT_EQ(1.25f, out_float(&f, motor, 4), 1e-6f);
    ASSERT_FLOAT_EQ(0.25f, out_float(&f, motor, 5), 1e-6f);
    ASSERT_FLOAT_EQ(1.25f, eng_sound_state(f.engine, sounds[2])->pitch, 1e-6f);
    ASSERT_TRUE(nmo_engine_behavior_is_active(f.engine, motor));
    fixture_end(&f);
}

TEST(engine_tt, toolbox_checkpoint_replays_time_texture_residency_and_motor_sound)
{
    FILE *settings = fopen(NMO_TEST_SCRATCH_FILE("toolbox-checkpoint-motor.txt"), "wb");
    ASSERT_NOT_NULL(settings);
    ASSERT_TRUE(fputs("Volume:0.25\n", settings) >= 0);
    ASSERT_EQ(0, fclose(settings));

    engine_fixture_t f;
    fixture_begin_document(&f);
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 4u * 1024u * 1024u;
#endif
    ASSERT_TRUE(fixture_create(&f, NMO_CID_TEXTURE, "First texture") != 0);
    ASSERT_TRUE(fixture_create(&f, NMO_CID_TEXTURE, "Second texture") != 0);
    const nmo_object_id_t sounds[] = {motor_sound(&f, "Low"), motor_sound(&f, "Middle"), motor_sound(&f, "High")};
    ASSERT_TRUE(sounds[0] && sounds[1] && sounds[2]);
    nmo_object_id_t run_in, preload_in, settings_in;
    nmo_object_id_t run = fixture_add_script(&f, "Run timer and motor", &run_in);
    nmo_object_id_t preload_script = fixture_add_script(&f, "Preload textures", &preload_in);
    nmo_object_id_t settings_script = fixture_add_script(&f, "Change motor settings", &settings_in);
    fixture_begin_edit(&f);
    nmo_object_id_t timer = fixture_block_in(&f, run, GUID_TT_TIMER, "Timer");
    nmo_object_id_t motor = fixture_block_in(&f, run, GUID_MOTOR_SOUND, "Motor");
    nmo_object_id_t preload = fixture_block_in(&f, preload_script, GUID_PRELOAD_TEXTURES, "Preload");
    nmo_object_id_t load = fixture_block_in(&f, settings_script, GUID_LOAD_MOTOR_SETTINGS, "Load");
    nmo_object_id_t loaded = fixture_block_in(&f, settings_script, GUID_NOP, "Loaded");
    ASSERT_TRUE(timer && motor && preload && load && loaded);
    fixture_link_in(&f, run, run_in, BLOCK_IN(&f, timer, 0), 0);
    fixture_link_in(&f, run, run_in, BLOCK_IN(&f, motor, 0), 0);
    fixture_link_in(&f, preload_script, preload_in, BLOCK_IN(&f, preload, 0), 0);
    fixture_link_in(&f, settings_script, settings_in, BLOCK_IN(&f, load, 0), 0);
    fixture_link_in(&f, settings_script, BLOCK_OUT(&f, load, 0), BLOCK_IN(&f, loaded, 0), 0);
    nmo_object_id_t settings_source = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_ensure_input_parameter_source(f.tx, BLOCK_PIN(&f, load, 0), &settings_source));
    const float initial_speed = 1.0f, gain = 0.8f;
    fixture_input_value(&f, BLOCK_PIN(&f, motor, 0), &initial_speed, sizeof(initial_speed));
    fixture_input_value(&f, BLOCK_PIN(&f, motor, 4), &gain, sizeof(gain));
    for (size_t band = 0; band < 3; band++) {
        fixture_input_int(&f, BLOCK_PIN(&f, motor, band + 1), (int32_t)sounds[band]);
    }
    nmo_object_id_t speed_source =
        nmo_parameterin_source_id((const nmo_parameterin_state_t *)fixture_state(&f, BLOCK_PIN(&f, motor, 0)));
    fixture_commit(&f, NULL);
    nmo_engine_set_file_resolver(f.engine, resolve_scratch, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, run, true, true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_FLOAT_EQ(20.0f, out_float(&f, timer, 0), 0.0f);
    ASSERT_TRUE(nmo_engine_sound_is_playing(f.engine, sounds[0]));

#ifdef NMO_HAS_CHECKPOINTS
    ASSERT_TRUE(nmo_engine_at_checkpoint_boundary(f.engine));
    nmo_region_image_t *image = nmo_region_image_create(f.engine->runtime_region);
    ASSERT_NOT_NULL(image);
    const bool branches[] = {false, true, false};
#else
    const bool branches[] = {true};
#endif
    for (size_t pass = 0; pass < sizeof(branches) / sizeof(branches[0]); pass++) {
#ifdef NMO_HAS_CHECKPOINTS
        if (pass != 0) {
            ASSERT_TRUE(nmo_engine_at_checkpoint_boundary(f.engine));
            ASSERT_EQ(NMO_OK, nmo_memory_region_restore(f.engine->runtime_region, image));
            ASSERT_FLOAT_EQ(20.0f, out_float(&f, timer, 0), 0.0f);
            ASSERT_TRUE(nmo_engine_sound_is_playing(f.engine, sounds[0]));
            ASSERT_FALSE(nmo_engine_sound_is_playing(f.engine, sounds[2]));
        }
#endif
        bool alternate = branches[pass];
        if (alternate) {
            const float speed = 15.0f;
            const char name[] = "toolbox-checkpoint-motor.txt";
            ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, speed_source, &speed, sizeof(speed)));
            ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, settings_script, true, true));
            ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, settings_source, name, sizeof(name)));
        }
        for (int frame = 0; frame < 2; frame++) {
            ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, preload_script, true, true));
            ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, alternate ? 17.0f : 13.0f));
            int32_t moved = -1;
            read_value(&f, BLOCK_POUT(&f, preload, 0), &moved, sizeof(moved));
            ASSERT_EQ(frame == 0 ? 2 : 0, moved);
            ASSERT_EQ(alternate ? 1u : 0u, runs(&f, load));
            ASSERT_EQ(alternate ? 1u : 0u, runs(&f, loaded));
        }
        ASSERT_FLOAT_EQ(alternate ? 54.0f : 46.0f, out_float(&f, timer, 0), 0.0f);
        size_t band = alternate ? 2u : 0u;
        const eng_sound_t *sound = eng_sound(f.engine, sounds[band]);
        ASSERT_TRUE(sound->playing && looped(&f, sounds[band]));
        ASSERT_FALSE(nmo_engine_sound_is_playing(f.engine, sounds[alternate ? 0 : 2]));
        ASSERT_FLOAT_EQ(alternate ? 1.25f : 0.8f, out_float(&f, motor, 2 * band), 1e-6f);
        ASSERT_FLOAT_EQ(alternate ? 0.25f : 0.8f, out_float(&f, motor, 2 * band + 1), 1e-6f);
        ASSERT_FLOAT_EQ(alternate ? 0.05f : 0.64f, eng_sound_state(f.engine, sounds[band])->gain, 1e-6f);
        ASSERT_EQ(alternate ? 2u : 1u, sound->starts);
    }
#ifdef NMO_HAS_CHECKPOINTS
    nmo_region_image_destroy(image);
#endif
    fixture_end(&f);
}

TEST(engine_tt, font_coordinates_fill_a_new_array)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t texture = fixture_create(&f, NMO_CID_TEXTURE, "Font Texture");
    ASSERT_TRUE(texture != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t font = started_block(&f, GUID_CREATE_FONT, "Font");
    nmo_object_id_t coordinates = fixture_block(&f, GUID_FONT_COORDINATES, "Coordinates");
    nmo_object_id_t none = started_block(&f, GUID_FONT_COORDINATES, "None");
    ASSERT_TRUE(font && coordinates && none);
    fixture_link(&f, BLOCK_OUT(&f, font, 0), BLOCK_IN(&f, coordinates, 0), 0);
    input_text(&f, BLOCK_PIN(&f, font, 0), "Grid");
    fixture_input_int(&f, BLOCK_PIN(&f, font, 1), (int32_t)texture);
    const float characters[2] = {16.0f, 8.0f};
    const nmo_rect_t zone = {0.0f, 0.0f, 16.0f, 8.0f};
    fixture_input_value(&f, BLOCK_PIN(&f, font, 2), characters, sizeof(characters));
    fixture_input_int(&f, BLOCK_PIN(&f, font, 3), 0); /* fixed width */
    fixture_input_value(&f, BLOCK_PIN(&f, font, 4), &zone, sizeof(zone));
    input_text(&f, BLOCK_PIN(&f, coordinates, 0), "GridData");
    fixture_input_int(&f, BLOCK_PIN(&f, coordinates, 1), 1);
    input_text(&f, BLOCK_PIN(&f, none, 0), "NoData");
    fixture_input_int(&f, BLOCK_PIN(&f, none, 1), 7);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    eng_texture_t *bitmap = eng_texture(f.engine, texture);
    ASSERT_TRUE(bitmap != NULL && eng_texture_create(f.engine, bitmap, 16, 8, 0));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    nmo_object_id_t array = 0;
    read_value(&f, BLOCK_POUT(&f, coordinates, 0), &array, sizeof(array));
    ASSERT_TRUE(array != 0);
    ASSERT_EQ(array, eng_object_named(f.engine, "GridData", NMO_CID_DATAARRAY));
    ASSERT_EQ(6, nmo_engine_array_column_count(f.engine, array));
    ASSERT_STR_EQ("upostwidth", nmo_engine_array_column_name(f.engine, array, 4));
    ASSERT_EQ(255, nmo_engine_array_row_count(f.engine, array)); /* character 255 left out */
    /* Character 17 of a 16 x 8 grid: the second column of the second row */
    nmo_engine_cell_t cell;
    float value = 0.0f;
    ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(f.engine, array, 17, 0, &cell));
    memcpy(&value, &cell.value, sizeof(value));
    ASSERT_FLOAT_EQ(1.0f / 16.0f, value, 1e-6f);
    ASSERT_EQ(NMO_OK, nmo_engine_array_get_cell(f.engine, array, 17, 5, &cell));
    memcpy(&value, &cell.value, sizeof(value));
    ASSERT_FLOAT_EQ(1.0f / 8.0f, value, 1e-6f);
    /* No font 7: the columns, no rows */
    read_value(&f, BLOCK_POUT(&f, none, 0), &array, sizeof(array));
    ASSERT_EQ(6, nmo_engine_array_column_count(f.engine, array));
    ASSERT_EQ(0, nmo_engine_array_row_count(f.engine, array));
    fixture_end(&f);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(engine_tt, prism_sky_and_simple_shadow_replay_their_render_state);
    REGISTER_TEST(engine_tt, shadow_plane_and_mapping_project_the_box_from_the_light);
    REGISTER_TEST(engine_tt, real_shadow_mapping_throws_the_square_from_the_light);
    REGISTER_TEST(engine_tt, lens_flare_draws_its_flares_in_front_of_the_eye);
    REGISTER_TEST(engine_tt, scene_stencil_shadow_extrudes_the_silhouette_and_masks_the_sprite);
    REGISTER_TEST(engine_tt, sprite_blocks_place_the_sprites_and_read_the_uvs);
    REGISTER_TEST(engine_tt, push_button_swaps_materials_and_starts_with_the_button_down);
    REGISTER_TEST(engine_tt, motor_sound_plays_the_bands_of_the_loaded_settings);
    REGISTER_TEST(engine_tt, toolbox_checkpoint_replays_time_texture_residency_and_motor_sound);
    REGISTER_TEST(engine_tt, font_coordinates_fill_a_new_array);
TEST_MAIN_END()
