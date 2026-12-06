#include "test_framework.h"

#include "document/nmo_document_load.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_material_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/builtin/nmo_texture_schemas.h"
#include "object/nmo_context.h"
#include "object/nmo_object_query.h"
#include "project/nmo_project_executor.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"
#include "project/nmo_asset_plan.h"
#include "project/nmo_project_plan.h"
#include "project/nmo_scene_authoring.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_type_query.h"

TEST(asset_authoring, stores_primitive_mesh_and_material_specs) {
    nmo_project_plan_t *plan = NULL;
    uint32_t scene = 0u;
    uint32_t cube = 0u;

    ASSERT_EQ(NMO_OK, nmo_project_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_project_plan_add_scene(plan, "Level", &scene));
    ASSERT_EQ(NMO_OK,
              nmo_project_plan_add_object(
                  plan,
                  &(nmo_project_object_spec_t){
                      .scene_handle = scene,
                      .class_id = NMO_CID_3DENTITY,
                      .name = "Cube",
                      .flags = NMO_PROJECT_OBJECT_FLAG_ACTIVE,
                  },
                  &cube));

    ASSERT_EQ(NMO_OK, nmo_project_plan_set_primitive_mesh(plan, cube, NMO_PRIMITIVE_CUBE));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_external_mesh(plan, cube, "assets/cube.obj"));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_material_color(plan, cube, 1.0f, 0.0f, 0.0f, 1.0f));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_material_ambient(plan, cube, 0.1f, 0.2f, 0.3f, 1.0f));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_material_specular(plan, cube, 0.4f, 0.5f, 0.6f, 1.0f));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_material_emissive(plan, cube, 0.7f, 0.8f, 0.9f, 1.0f));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_material_specular_power(plan, cube, 12.5f));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_material_texture(plan, cube, "assets/cube.png"));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_object_position(plan, cube, 1.0f, 2.0f, 3.0f));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_object_rotation_euler_deg(plan, cube, 10.0f, 20.0f, 30.0f));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_object_scale(plan, cube, 2.0f, 3.0f, 4.0f));

    ASSERT_EQ(1u, nmo_project_plan_asset_count(plan));
    nmo_project_asset_desc_t asset = {0};
    ASSERT_EQ(NMO_OK, nmo_project_plan_get_asset(plan, 0u, &asset));
    ASSERT_EQ(cube, asset.object_handle);
    ASSERT_TRUE(asset.has_primitive_mesh);
    ASSERT_EQ(NMO_PRIMITIVE_CUBE, asset.primitive_mesh);
    ASSERT_TRUE(asset.has_external_mesh);
    ASSERT_STR_EQ("assets/cube.obj", asset.external_mesh_path);
    ASSERT_TRUE(asset.has_material_color);
    ASSERT_FLOAT_EQ(1.0f, asset.material_color[0], 0.0001f);
    ASSERT_FLOAT_EQ(0.0f, asset.material_color[1], 0.0001f);
    ASSERT_FLOAT_EQ(0.0f, asset.material_color[2], 0.0001f);
    ASSERT_FLOAT_EQ(1.0f, asset.material_color[3], 0.0001f);
    ASSERT_TRUE(asset.has_material_diffuse);
    ASSERT_FLOAT_EQ(1.0f, asset.material_diffuse[0], 0.0001f);
    ASSERT_FLOAT_EQ(0.0f, asset.material_diffuse[1], 0.0001f);
    ASSERT_FLOAT_EQ(0.0f, asset.material_diffuse[2], 0.0001f);
    ASSERT_FLOAT_EQ(1.0f, asset.material_diffuse[3], 0.0001f);
    ASSERT_TRUE(asset.has_material_ambient);
    ASSERT_FLOAT_EQ(0.1f, asset.material_ambient[0], 0.0001f);
    ASSERT_FLOAT_EQ(0.2f, asset.material_ambient[1], 0.0001f);
    ASSERT_FLOAT_EQ(0.3f, asset.material_ambient[2], 0.0001f);
    ASSERT_FLOAT_EQ(1.0f, asset.material_ambient[3], 0.0001f);
    ASSERT_TRUE(asset.has_material_specular);
    ASSERT_FLOAT_EQ(0.4f, asset.material_specular[0], 0.0001f);
    ASSERT_FLOAT_EQ(0.5f, asset.material_specular[1], 0.0001f);
    ASSERT_FLOAT_EQ(0.6f, asset.material_specular[2], 0.0001f);
    ASSERT_FLOAT_EQ(1.0f, asset.material_specular[3], 0.0001f);
    ASSERT_TRUE(asset.has_material_emissive);
    ASSERT_FLOAT_EQ(0.7f, asset.material_emissive[0], 0.0001f);
    ASSERT_FLOAT_EQ(0.8f, asset.material_emissive[1], 0.0001f);
    ASSERT_FLOAT_EQ(0.9f, asset.material_emissive[2], 0.0001f);
    ASSERT_FLOAT_EQ(1.0f, asset.material_emissive[3], 0.0001f);
    ASSERT_TRUE(asset.has_material_specular_power);
    ASSERT_FLOAT_EQ(12.5f, asset.material_specular_power, 0.0001f);
    ASSERT_TRUE(asset.has_material_texture);
    ASSERT_STR_EQ("assets/cube.png", asset.material_texture_path);

    nmo_project_object_desc_t object = {0};
    ASSERT_EQ(NMO_OK, nmo_project_plan_get_object(plan, 0u, &object));
    ASSERT_TRUE(object.has_position);
    ASSERT_FLOAT_EQ(1.0f, object.position[0], 0.0001f);
    ASSERT_FLOAT_EQ(2.0f, object.position[1], 0.0001f);
    ASSERT_FLOAT_EQ(3.0f, object.position[2], 0.0001f);
    ASSERT_TRUE(object.has_rotation_euler_deg);
    ASSERT_FLOAT_EQ(10.0f, object.rotation_euler_deg[0], 0.0001f);
    ASSERT_FLOAT_EQ(20.0f, object.rotation_euler_deg[1], 0.0001f);
    ASSERT_FLOAT_EQ(30.0f, object.rotation_euler_deg[2], 0.0001f);
    ASSERT_TRUE(object.has_scale);
    ASSERT_FLOAT_EQ(2.0f, object.scale[0], 0.0001f);
    ASSERT_FLOAT_EQ(3.0f, object.scale[1], 0.0001f);
    ASSERT_FLOAT_EQ(4.0f, object.scale[2], 0.0001f);

    nmo_project_plan_destroy(plan);
}

TEST(asset_authoring, stores_material_texture_slots) {
    nmo_project_plan_t *plan = NULL;
    uint32_t scene = 0u;
    uint32_t cube = 0u;

    ASSERT_EQ(NMO_OK, nmo_project_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_project_plan_add_scene(plan, "Level", &scene));
    ASSERT_EQ(NMO_OK,
              nmo_project_plan_add_object(
                  plan,
                  &(nmo_project_object_spec_t){
                      .scene_handle = scene,
                      .class_id = NMO_CID_3DENTITY,
                      .name = "Cube",
                  },
                  &cube));

    ASSERT_EQ(NMO_OK, nmo_project_plan_set_material_texture_slot(
                          plan,
                          cube,
                          1u,
                          "assets/detail.png"));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_material_texture(
                          plan,
                          cube,
                          "assets/base.png"));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_project_plan_set_material_texture_slot(
                  plan,
                  cube,
                  4u,
                  "assets/bad.png"));

    nmo_project_asset_desc_t asset = {0};
    ASSERT_EQ(NMO_OK, nmo_project_plan_get_asset(plan, 0u, &asset));
    ASSERT_TRUE(asset.has_material_texture);
    ASSERT_STR_EQ("assets/base.png", asset.material_texture_path);
    ASSERT_TRUE(asset.has_material_texture_slots[0]);
    ASSERT_TRUE(asset.has_material_texture_slots[1]);
    ASSERT_STR_EQ("assets/base.png", asset.material_texture_paths[0]);
    ASSERT_STR_EQ("assets/detail.png", asset.material_texture_paths[1]);
    ASSERT_FALSE(asset.has_material_texture_slots[2]);
    ASSERT_FALSE(asset.has_material_texture_slots[3]);

    nmo_project_plan_destroy(plan);
}

TEST(asset_authoring, clones_asset_specs) {
    nmo_project_plan_t *plan = NULL;
    nmo_project_plan_t *clone = NULL;
    uint32_t scene = 0u;
    uint32_t cube = 0u;

    ASSERT_EQ(NMO_OK, nmo_project_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_project_plan_add_scene(plan, "Level", &scene));
    ASSERT_EQ(NMO_OK,
              nmo_project_plan_add_object(
                  plan,
                  &(nmo_project_object_spec_t){
                      .scene_handle = scene,
                      .class_id = NMO_CID_3DENTITY,
                      .name = "Cube",
                  },
                  &cube));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_primitive_mesh(plan, cube, NMO_PRIMITIVE_CUBE));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_external_mesh(plan, cube, "assets/clone.obj"));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_material_color(plan, cube, 0.25f, 0.5f, 0.75f, 1.0f));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_material_ambient(plan, cube, 0.05f, 0.10f, 0.15f, 1.0f));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_material_specular(plan, cube, 0.20f, 0.25f, 0.30f, 1.0f));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_material_emissive(plan, cube, 0.35f, 0.40f, 0.45f, 1.0f));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_material_specular_power(plan, cube, 6.25f));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_material_texture(plan, cube, "assets/clone.png"));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_object_position(plan, cube, -1.0f, 4.0f, 8.0f));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_object_rotation_euler_deg(plan, cube, 45.0f, 0.0f, 90.0f));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_object_scale(plan, cube, 0.5f, 1.5f, 2.5f));

    ASSERT_EQ(NMO_OK, nmo_project_plan_clone(plan, &clone));
    ASSERT_EQ(1u, nmo_project_plan_asset_count(clone));

    nmo_project_asset_desc_t asset = {0};
    ASSERT_EQ(NMO_OK, nmo_project_plan_get_asset(clone, 0u, &asset));
    ASSERT_EQ(cube, asset.object_handle);
    ASSERT_EQ(NMO_PRIMITIVE_CUBE, asset.primitive_mesh);
    ASSERT_TRUE(asset.has_external_mesh);
    ASSERT_STR_EQ("assets/clone.obj", asset.external_mesh_path);
    ASSERT_FLOAT_EQ(0.25f, asset.material_color[0], 0.0001f);
    ASSERT_FLOAT_EQ(0.5f, asset.material_color[1], 0.0001f);
    ASSERT_FLOAT_EQ(0.75f, asset.material_color[2], 0.0001f);
    ASSERT_TRUE(asset.has_material_ambient);
    ASSERT_FLOAT_EQ(0.05f, asset.material_ambient[0], 0.0001f);
    ASSERT_TRUE(asset.has_material_specular);
    ASSERT_FLOAT_EQ(0.20f, asset.material_specular[0], 0.0001f);
    ASSERT_TRUE(asset.has_material_emissive);
    ASSERT_FLOAT_EQ(0.35f, asset.material_emissive[0], 0.0001f);
    ASSERT_TRUE(asset.has_material_specular_power);
    ASSERT_FLOAT_EQ(6.25f, asset.material_specular_power, 0.0001f);
    ASSERT_TRUE(asset.has_material_texture);
    ASSERT_STR_EQ("assets/clone.png", asset.material_texture_path);

    nmo_project_object_desc_t object = {0};
    ASSERT_EQ(NMO_OK, nmo_project_plan_get_object(clone, 0u, &object));
    ASSERT_TRUE(object.has_position);
    ASSERT_FLOAT_EQ(-1.0f, object.position[0], 0.0001f);
    ASSERT_FLOAT_EQ(4.0f, object.position[1], 0.0001f);
    ASSERT_FLOAT_EQ(8.0f, object.position[2], 0.0001f);
    ASSERT_TRUE(object.has_rotation_euler_deg);
    ASSERT_FLOAT_EQ(45.0f, object.rotation_euler_deg[0], 0.0001f);
    ASSERT_FLOAT_EQ(0.0f, object.rotation_euler_deg[1], 0.0001f);
    ASSERT_FLOAT_EQ(90.0f, object.rotation_euler_deg[2], 0.0001f);
    ASSERT_TRUE(object.has_scale);
    ASSERT_FLOAT_EQ(0.5f, object.scale[0], 0.0001f);
    ASSERT_FLOAT_EQ(1.5f, object.scale[1], 0.0001f);
    ASSERT_FLOAT_EQ(2.5f, object.scale[2], 0.0001f);

    nmo_project_plan_destroy(clone);
    nmo_project_plan_destroy(plan);
}

TEST(asset_authoring, stores_named_obj_material_specs) {
    nmo_project_plan_t *plan = NULL;
    uint32_t scene = 0u;
    uint32_t cube = 0u;

    ASSERT_EQ(NMO_OK, nmo_project_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_project_plan_add_scene(plan, "Level", &scene));
    ASSERT_EQ(NMO_OK,
              nmo_project_plan_add_object(
                  plan,
                  &(nmo_project_object_spec_t){
                      .scene_handle = scene,
                      .class_id = NMO_CID_3DENTITY,
                      .name = "Cube",
                  },
                  &cube));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_external_mesh(plan, cube, "assets/cube.obj"));

    ASSERT_EQ(NMO_OK,
              nmo_project_plan_add_obj_material(
                  plan,
                  cube,
                  &(nmo_project_material_spec_t){
                      .obj_material_name = "Red",
                      .has_color = true,
                      .color = {1.0f, 0.0f, 0.0f, 1.0f},
                      .has_ambient = true,
                      .ambient = {0.1f, 0.0f, 0.0f, 1.0f},
                      .has_specular = true,
                      .specular = {0.4f, 0.4f, 0.4f, 1.0f},
                      .has_emissive = true,
                      .emissive = {0.0f, 0.0f, 0.1f, 1.0f},
                      .has_specular_power = true,
                      .specular_power = 12.5f,
                  }));
    ASSERT_EQ(NMO_OK,
              nmo_project_plan_add_obj_material(
                  plan,
                  cube,
                  &(nmo_project_material_spec_t){
                      .obj_material_name = "Blue",
                      .has_texture = true,
                      .texture_path = "assets/blue.png",
                  }));

    ASSERT_EQ(2u, nmo_project_plan_obj_material_count(plan, cube));
    nmo_project_material_spec_t material = {0};
    ASSERT_EQ(NMO_OK, nmo_project_plan_get_obj_material(plan, cube, 0u, &material));
    ASSERT_STR_EQ("Red", material.obj_material_name);
    ASSERT_TRUE(material.has_color);
    ASSERT_FLOAT_EQ(1.0f, material.color[0], 0.0001f);
    ASSERT_FLOAT_EQ(0.0f, material.color[1], 0.0001f);
    ASSERT_FLOAT_EQ(0.0f, material.color[2], 0.0001f);
    ASSERT_FLOAT_EQ(1.0f, material.color[3], 0.0001f);
    ASSERT_TRUE(material.has_diffuse);
    ASSERT_FLOAT_EQ(1.0f, material.diffuse[0], 0.0001f);
    ASSERT_TRUE(material.has_ambient);
    ASSERT_FLOAT_EQ(0.1f, material.ambient[0], 0.0001f);
    ASSERT_TRUE(material.has_specular);
    ASSERT_FLOAT_EQ(0.4f, material.specular[0], 0.0001f);
    ASSERT_TRUE(material.has_emissive);
    ASSERT_FLOAT_EQ(0.1f, material.emissive[2], 0.0001f);
    ASSERT_TRUE(material.has_specular_power);
    ASSERT_FLOAT_EQ(12.5f, material.specular_power, 0.0001f);

    ASSERT_EQ(NMO_OK, nmo_project_plan_get_obj_material(plan, cube, 1u, &material));
    ASSERT_STR_EQ("Blue", material.obj_material_name);
    ASSERT_TRUE(material.has_texture);
    ASSERT_STR_EQ("assets/blue.png", material.texture_path);

    nmo_project_plan_destroy(plan);
}

TEST(asset_authoring, stores_named_obj_material_texture_slots) {
    nmo_project_plan_t *plan = NULL;
    uint32_t scene = 0u;
    uint32_t cube = 0u;

    ASSERT_EQ(NMO_OK, nmo_project_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_project_plan_add_scene(plan, "Level", &scene));
    ASSERT_EQ(NMO_OK,
              nmo_project_plan_add_object(
                  plan,
                  &(nmo_project_object_spec_t){
                      .scene_handle = scene,
                      .class_id = NMO_CID_3DENTITY,
                      .name = "Cube",
                  },
                  &cube));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_external_mesh(plan, cube, "assets/cube.obj"));
    ASSERT_EQ(NMO_OK,
              nmo_project_plan_add_obj_material(
                  plan,
                  cube,
                  &(nmo_project_material_spec_t){
                      .obj_material_name = "Layered",
                      .has_color = true,
                      .color = {1.0f, 1.0f, 1.0f, 1.0f},
                      .has_texture_slots = {true, true, false, false},
                      .texture_paths = {"assets/base.png", "assets/detail.png", NULL, NULL},
                  }));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT,
              nmo_project_plan_set_obj_material_texture_slot(
                  plan,
                  cube,
                  0u,
                  4u,
                  "assets/bad.png"));

    nmo_project_material_spec_t material = {0};
    ASSERT_EQ(NMO_OK, nmo_project_plan_get_obj_material(plan, cube, 0u, &material));
    ASSERT_TRUE(material.has_texture);
    ASSERT_STR_EQ("assets/base.png", material.texture_path);
    ASSERT_TRUE(material.has_texture_slots[0]);
    ASSERT_TRUE(material.has_texture_slots[1]);
    ASSERT_STR_EQ("assets/base.png", material.texture_paths[0]);
    ASSERT_STR_EQ("assets/detail.png", material.texture_paths[1]);

    nmo_project_plan_destroy(plan);
}

TEST(asset_authoring, clones_named_obj_material_specs) {
    nmo_project_plan_t *plan = NULL;
    nmo_project_plan_t *clone = NULL;
    uint32_t scene = 0u;
    uint32_t cube = 0u;

    ASSERT_EQ(NMO_OK, nmo_project_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_project_plan_add_scene(plan, "Level", &scene));
    ASSERT_EQ(NMO_OK,
              nmo_project_plan_add_object(
                  plan,
                  &(nmo_project_object_spec_t){
                      .scene_handle = scene,
                      .class_id = NMO_CID_3DENTITY,
                      .name = "Cube",
                  },
                  &cube));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_external_mesh(plan, cube, "assets/cube.obj"));
    ASSERT_EQ(NMO_OK,
              nmo_project_plan_add_obj_material(
                  plan,
                  cube,
                  &(nmo_project_material_spec_t){
                      .obj_material_name = "CloneMat",
                      .has_color = true,
                      .color = {0.25f, 0.5f, 0.75f, 1.0f},
                      .has_ambient = true,
                      .ambient = {0.05f, 0.10f, 0.15f, 1.0f},
                      .has_specular = true,
                      .specular = {0.20f, 0.25f, 0.30f, 1.0f},
                      .has_emissive = true,
                      .emissive = {0.35f, 0.40f, 0.45f, 1.0f},
                      .has_specular_power = true,
                      .specular_power = 6.25f,
                      .has_texture = true,
                      .texture_path = "assets/clone.png",
                  }));

    ASSERT_EQ(NMO_OK, nmo_project_plan_clone(plan, &clone));
    ASSERT_EQ(1u, nmo_project_plan_obj_material_count(clone, cube));

    nmo_project_material_spec_t material = {0};
    ASSERT_EQ(NMO_OK, nmo_project_plan_get_obj_material(clone, cube, 0u, &material));
    ASSERT_STR_EQ("CloneMat", material.obj_material_name);
    ASSERT_TRUE(material.has_color);
    ASSERT_FLOAT_EQ(0.25f, material.color[0], 0.0001f);
    ASSERT_TRUE(material.has_ambient);
    ASSERT_FLOAT_EQ(0.05f, material.ambient[0], 0.0001f);
    ASSERT_TRUE(material.has_specular);
    ASSERT_FLOAT_EQ(0.20f, material.specular[0], 0.0001f);
    ASSERT_TRUE(material.has_emissive);
    ASSERT_FLOAT_EQ(0.35f, material.emissive[0], 0.0001f);
    ASSERT_TRUE(material.has_specular_power);
    ASSERT_FLOAT_EQ(6.25f, material.specular_power, 0.0001f);
    ASSERT_TRUE(material.has_texture);
    ASSERT_STR_EQ("assets/clone.png", material.texture_path);

    nmo_project_plan_destroy(clone);
    nmo_project_plan_destroy(plan);
}

TEST(asset_authoring, stores_camera_and_light_specs) {
    nmo_project_plan_t *plan = NULL;
    uint32_t scene = 0u;
    uint32_t camera = 0u;
    uint32_t light = 0u;

    ASSERT_EQ(NMO_OK, nmo_project_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_project_plan_add_scene(plan, "Level", &scene));
    ASSERT_EQ(NMO_OK,
              nmo_project_plan_add_object(
                  plan,
                  &(nmo_project_object_spec_t){
                      .scene_handle = scene,
                      .class_id = NMO_CID_CAMERA,
                      .name = "Camera",
                  },
                  &camera));
    ASSERT_EQ(NMO_OK,
              nmo_project_plan_add_object(
                  plan,
                  &(nmo_project_object_spec_t){
                      .scene_handle = scene,
                      .class_id = NMO_CID_LIGHT,
                      .name = "Light",
                  },
                  &light));

    ASSERT_EQ(NMO_OK, nmo_project_plan_set_camera_settings(plan, camera, 0.75f, 0.25f, 500.0f));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_light_settings(
                          plan,
                          light,
                          0.1f,
                          0.2f,
                          0.3f,
                          1.0f,
                          123.0f,
                          VX_LIGHTDIREC));
    ASSERT_EQ(NMO_ERR_INVALID_ARGUMENT, nmo_project_plan_set_light_settings(
                                            plan, light, 0.1f, 0.2f, 0.3f, 1.0f,
                                            123.0f, VX_LIGHTPARA));

    nmo_project_object_desc_t camera_desc = {0};
    ASSERT_EQ(NMO_OK, nmo_project_plan_get_object(plan, 0u, &camera_desc));
    ASSERT_TRUE(camera_desc.has_camera);
    ASSERT_FLOAT_EQ(0.75f, camera_desc.camera_fov, 0.0001f);
    ASSERT_FLOAT_EQ(0.25f, camera_desc.camera_near, 0.0001f);
    ASSERT_FLOAT_EQ(500.0f, camera_desc.camera_far, 0.0001f);

    nmo_project_object_desc_t light_desc = {0};
    ASSERT_EQ(NMO_OK, nmo_project_plan_get_object(plan, 1u, &light_desc));
    ASSERT_TRUE(light_desc.has_light);
    ASSERT_FLOAT_EQ(0.1f, light_desc.light_diffuse[0], 0.0001f);
    ASSERT_FLOAT_EQ(0.2f, light_desc.light_diffuse[1], 0.0001f);
    ASSERT_FLOAT_EQ(0.3f, light_desc.light_diffuse[2], 0.0001f);
    ASSERT_FLOAT_EQ(1.0f, light_desc.light_diffuse[3], 0.0001f);
    ASSERT_FLOAT_EQ(123.0f, light_desc.light_range, 0.0001f);
    ASSERT_EQ(VX_LIGHTDIREC, light_desc.light_type);

    nmo_project_plan_destroy(plan);
}

static nmo_object_t *find_named(nmo_document_t *doc, nmo_class_id_t class_id, const char *name)
{
    nmo_object_t *object = NULL;
    if (nmo_object_query_find_first(
            doc,
            &(nmo_object_query_t){
                .class_id = class_id,
                .name = name,
                .name_mode = NMO_OBJECT_QUERY_NAME_EXACT,
            },
            &object,
            NULL) != NMO_OK) {
        return NULL;
    }
    return object;
}

TEST(asset_authoring, executor_shares_external_textures) {
    const char *output_path = "test_asset_authoring_external_textures.nmo";
    remove(output_path);

    nmo_project_plan_t *plan = NULL;
    uint32_t handles[3] = {0u, 0u, 0u};
    const char *names[3] = {"A01_Floor_01", "A01_Floor_02", "A01_Wall_01"};
    /* The paths are not files: the engine resolves them when the level loads. */
    const char *textures[3] = {"Floor_Top_Flat.bmp", "Floor_Top_Flat.bmp", "Textures\\Floor_Side.bmp"};

    ASSERT_EQ(NMO_OK, nmo_project_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_document_name(plan, "GeneratedLevel"));
    for (size_t i = 0u; i < 3u; ++i) {
        ASSERT_EQ(NMO_OK, nmo_project_plan_add_object(
                              plan,
                              &(nmo_project_object_spec_t){
                                  .class_id = NMO_CID_3DOBJECT,
                                  .name = names[i],
                              },
                              &handles[i]));
        ASSERT_EQ(NMO_OK, nmo_project_plan_set_primitive_mesh(plan, handles[i], NMO_PRIMITIVE_CUBE));
        ASSERT_EQ(NMO_OK, nmo_project_plan_set_material_texture(plan, handles[i], textures[i]));
        ASSERT_EQ(NMO_OK, nmo_project_plan_set_material_texture_external(plan, handles[i], true));
    }

    nmo_project_plan_t *clone = NULL;
    ASSERT_EQ(NMO_OK, nmo_project_plan_clone(plan, &clone));
    nmo_project_asset_desc_t asset = {0};
    ASSERT_EQ(NMO_OK, nmo_project_plan_get_asset(clone, 0u, &asset));
    ASSERT_TRUE(asset.material_texture_external);
    nmo_project_plan_destroy(clone);

    nmo_project_report_t report;
    nmo_project_report_init(&report);
    ASSERT_EQ(NMO_OK, nmo_project_executor_execute_to_file(plan, output_path, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_TRUE(nmo_project_report_diff_has_created_asset(&report, "Floor_Top_Flat"));
    ASSERT_TRUE(nmo_project_report_diff_has_created_asset(&report, "Floor_Side"));
    ASSERT_FALSE(nmo_project_report_diff_has_created_asset(&report, "A01_Floor_01_Texture"));

    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *doc = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, output_path, NULL, &doc));
    ASSERT_NOT_NULL(doc);

    size_t texture_count = 0u;
    ASSERT_EQ(NMO_OK, nmo_object_query_count(
                          doc,
                          &(nmo_object_query_t){.class_id = NMO_CID_TEXTURE},
                          &texture_count));
    ASSERT_EQ(2u, texture_count);

    nmo_object_t *flat = find_named(doc, NMO_CID_TEXTURE, "Floor_Top_Flat");
    ASSERT_NOT_NULL(flat);
    const nmo_texture_state_t *flat_state =
        (const nmo_texture_state_t *)nmo_object_get_state(flat);
    ASSERT_NOT_NULL(flat_state);
    ASSERT_EQ(1u, flat_state->has_slot_filenames);
    ASSERT_EQ(1u, flat_state->slot_count);
    ASSERT_STR_EQ("Floor_Top_Flat.bmp", flat_state->slot_filenames[0]);
    ASSERT_EQ(NMO_CKTEXTURE_EXTERNAL, flat_state->save_options);
    ASSERT_NULL(flat_state->reader_slots);
    ASSERT_NULL(flat_state->raw_slots);

    nmo_object_t *side = find_named(doc, NMO_CID_TEXTURE, "Floor_Side");
    ASSERT_NOT_NULL(side);
    const nmo_texture_state_t *side_state =
        (const nmo_texture_state_t *)nmo_object_get_state(side);
    ASSERT_STR_EQ("Textures\\Floor_Side.bmp", side_state->slot_filenames[0]);

    const char *floor_materials[2] = {"A01_Floor_01_Material", "A01_Floor_02_Material"};
    for (size_t i = 0u; i < 2u; ++i) {
        nmo_object_t *material = find_named(doc, NMO_CID_MATERIAL, floor_materials[i]);
        ASSERT_NOT_NULL(material);
        const nmo_material_state_t *material_state =
            (const nmo_material_state_t *)nmo_object_get_state(material);
        ASSERT_EQ(nmo_object_get_id(flat), nmo_ref_runtime_id(&material_state->textures[0]));
    }

    nmo_document_release(doc);
    nmo_context_release(ctx);
    nmo_project_report_dispose(&report);
    nmo_project_plan_destroy(plan);
    remove(output_path);
}

/* An object can use another's mesh, as Virtools objects share one: one CKMesh,
 * with its materials; an object using one has no material of its own to add. */
TEST(asset_authoring, executor_shares_a_mesh_between_objects) {
    const char *output_path = "test_asset_authoring_mesh_of.nmo";
    remove(output_path);
    nmo_project_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_project_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_document_name(plan, "MeshOf"));
    uint32_t handles[3] = {0u, 0u, 0u};
    const char *names[3] = {"A", "B", "C"};
    for (size_t i = 0u; i < 3u; ++i) {
        ASSERT_EQ(NMO_OK, nmo_project_plan_add_object(
                              plan,
                              &(nmo_project_object_spec_t){.class_id = NMO_CID_3DOBJECT,
                                                           .name = names[i]},
                              &handles[i]));
    }
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_primitive_mesh(plan, handles[0], NMO_PRIMITIVE_CUBE));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_material_color(plan, handles[0], 1.0f, 0.0f, 0.0f, 1.0f));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_object_mesh_of(plan, handles[1], handles[0]));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_primitive_mesh(plan, handles[2], NMO_PRIMITIVE_CUBE));
    ASSERT_NE(NMO_OK, nmo_project_plan_set_object_mesh_of(plan, handles[2], handles[0]));

    nmo_project_report_t report;
    nmo_project_report_init(&report);
    ASSERT_EQ(NMO_OK, nmo_project_executor_execute_to_file(plan, output_path, &report));
    ASSERT_TRUE(report.ok);
    nmo_project_report_dispose(&report);

    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *doc = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, output_path, NULL, &doc));
    size_t mesh_count = 0u;
    ASSERT_EQ(NMO_OK, nmo_object_query_count(
                          doc, &(nmo_object_query_t){.class_id = NMO_CID_MESH}, &mesh_count));
    ASSERT_EQ(2u, mesh_count);
    nmo_object_id_t meshes[3] = {0u, 0u, 0u};
    for (size_t i = 0u; i < 3u; ++i) {
        nmo_object_t *entity = find_named(doc, NMO_CID_3DOBJECT, names[i]);
        ASSERT_NOT_NULL(entity);
        const nmo_3dentity_state_t *state =
            (const nmo_3dentity_state_t *)nmo_object_get_state(entity);
        ASSERT_NOT_NULL(state);
        ASSERT_EQ(1u, state->mesh_count);
        meshes[i] = nmo_ref_runtime_id(&state->mesh_ids[0]);
    }
    ASSERT_EQ(meshes[0], meshes[1]);
    ASSERT_NE(meshes[0], meshes[2]);
    nmo_document_release(doc);
    nmo_context_release(ctx);

    /* a material of its own on an object using another's mesh is refused */
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_material_color(plan, handles[1], 0.0f, 1.0f, 0.0f, 1.0f));
    nmo_project_report_init(&report);
    ASSERT_NE(NMO_OK, nmo_project_executor_execute_to_file(plan, output_path, &report));
    nmo_project_report_dispose(&report);
    nmo_project_plan_destroy(plan);
    remove(output_path);
}

TEST(asset_authoring, executor_binds_shared_materials) {
    const char *obj_path = "test_asset_authoring_shared.obj";
    const char *output_path = "test_asset_authoring_shared.nmo";
    remove(output_path);
    FILE *obj = fopen(obj_path, "w");
    ASSERT_NOT_NULL(obj);
    fputs("v 0 0 0\nv 1 0 0\nv 1 0 1\nv 0 -1 0\n"
          "usemtl Floor_Top_Flat\nf 1 2 3\n"
          "usemtl Floor_Side\nf 1 4 2\n",
          obj);
    fclose(obj);

    nmo_project_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_project_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_document_name(plan, "GeneratedLevel"));

    nmo_project_material_spec_t top = {
        .obj_material_name = "Floor_Top_Flat",
        .has_diffuse = true,
        .diffuse = {1.0f, 1.0f, 1.0f, 1.0f},
        .has_texture = true,
        .texture_path = "Floor_Top_Flat.bmp",
        .texture_external = true,
        .has_texture_format = true,
        .texture_format = _16_ARGB1555,
    };
    nmo_project_material_spec_t side = {
        .obj_material_name = "Floor_Side",
        .has_diffuse = true,
        .diffuse = {0.5f, 0.5f, 0.5f, 1.0f},
    };
    nmo_project_material_spec_t glass = {
        .obj_material_name = "Laterne_Verlauf",
        .has_texture = true,
        .texture_path = "Laterne_Verlauf.tga",
        .texture_external = true,
        .has_texture_format = true,
        .texture_format = _32_ARGB8888,
        .has_render_flags = true,
        .render_flags = {
            .has_alpha_func = true,
            .alpha_func = VXCMP_GREATER,
            .has_alpha_ref = true,
            .alpha_ref = 1u,
            .has_two_sided = true,
            .two_sided = true,
        },
    };
    ASSERT_EQ(NMO_OK, nmo_project_plan_add_shared_material(plan, &top));
    ASSERT_EQ(NMO_OK, nmo_project_plan_add_shared_material(plan, &side));
    ASSERT_EQ(NMO_OK, nmo_project_plan_add_shared_material(plan, &glass));

    uint32_t floors[2] = {0u, 0u};
    const char *floor_names[2] = {"A01_Floor_01", "A01_Floor_02"};
    for (size_t i = 0u; i < 2u; ++i) {
        ASSERT_EQ(NMO_OK, nmo_project_plan_add_object(
                              plan,
                              &(nmo_project_object_spec_t){
                                  .class_id = NMO_CID_3DOBJECT,
                                  .name = floor_names[i],
                              },
                              &floors[i]));
        ASSERT_EQ(NMO_OK, nmo_project_plan_set_external_mesh(plan, floors[i], obj_path));
    }
    uint32_t lamp = 0u;
    ASSERT_EQ(NMO_OK, nmo_project_plan_add_object(
                          plan,
                          &(nmo_project_object_spec_t){
                              .class_id = NMO_CID_3DOBJECT,
                              .name = "Lamp",
                          },
                          &lamp));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_primitive_mesh(plan, lamp, NMO_PRIMITIVE_CUBE));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_object_shared_material(plan, lamp, "Laterne_Verlauf"));

    nmo_project_plan_t *clone = NULL;
    ASSERT_EQ(NMO_OK, nmo_project_plan_clone(plan, &clone));
    ASSERT_EQ(3u, nmo_project_plan_shared_material_count(clone));
    nmo_project_material_spec_t cloned = {0};
    ASSERT_EQ(NMO_OK, nmo_project_plan_get_shared_material(clone, 2u, &cloned));
    ASSERT_STR_EQ("Laterne_Verlauf", cloned.obj_material_name);
    ASSERT_STR_EQ("Laterne_Verlauf.tga", cloned.texture_path);
    ASSERT_TRUE(cloned.render_flags.two_sided);
    ASSERT_EQ(_32_ARGB8888, cloned.texture_format);
    nmo_project_asset_desc_t lamp_asset = {0};
    ASSERT_EQ(NMO_OK, nmo_project_plan_get_asset(clone, 2u, &lamp_asset));
    ASSERT_STR_EQ("Laterne_Verlauf", lamp_asset.shared_material_name);
    nmo_project_plan_destroy(clone);

    nmo_project_report_t report;
    nmo_project_report_init(&report);
    ASSERT_EQ(NMO_OK, nmo_project_executor_execute_to_file(plan, output_path, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_TRUE(nmo_project_report_diff_has_created_asset(&report, "Floor_Side"));
    ASSERT_TRUE(nmo_project_report_diff_has_created_asset(&report, "Floor_Top_Flat"));

    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *doc = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, output_path, NULL, &doc));
    ASSERT_NOT_NULL(doc);

    /* Three shared materials and nothing per object. */
    size_t material_count = 0u;
    ASSERT_EQ(NMO_OK, nmo_object_query_count(
                          doc,
                          &(nmo_object_query_t){.class_id = NMO_CID_MATERIAL},
                          &material_count));
    ASSERT_EQ(3u, material_count);
    nmo_object_t *top_material = find_named(doc, NMO_CID_MATERIAL, "Floor_Top_Flat");
    nmo_object_t *side_material = find_named(doc, NMO_CID_MATERIAL, "Floor_Side");
    nmo_object_t *glass_material = find_named(doc, NMO_CID_MATERIAL, "Laterne_Verlauf");
    ASSERT_NOT_NULL(top_material);
    ASSERT_NOT_NULL(side_material);
    ASSERT_NOT_NULL(glass_material);

    for (size_t i = 0u; i < 2u; ++i) {
        const char *mesh_names[2] = {"A01_Floor_01_Mesh", "A01_Floor_02_Mesh"};
        nmo_object_t *mesh = find_named(doc, NMO_CID_MESH, mesh_names[i]);
        ASSERT_NOT_NULL(mesh);
        const nmo_mesh_state_t *mesh_state = (const nmo_mesh_state_t *)nmo_object_get_state(mesh);
        ASSERT_EQ(2u, mesh_state->material_group_count);
        ASSERT_EQ(nmo_object_get_id(top_material),
                  nmo_ref_runtime_id(&mesh_state->material_groups[0].material));
        ASSERT_EQ(nmo_object_get_id(side_material),
                  nmo_ref_runtime_id(&mesh_state->material_groups[1].material));
    }

    const nmo_material_state_t *glass_state =
        (const nmo_material_state_t *)nmo_object_get_state(glass_material);
    /* Two-sided, alpha tested above 1: bits 0 and 4, the function in bits
       16-19 and the reference in the top byte. */
    ASSERT_EQ(0x01u, nmo_material_packed_flags(glass_state) & 0x01u);
    ASSERT_EQ(0x10u, nmo_material_packed_flags(glass_state) & 0x10u);
    ASSERT_EQ((uint32_t)VXCMP_GREATER, (nmo_material_packed_flags(glass_state) >> 16) & 0xFu);
    ASSERT_EQ(1u, nmo_material_packed_flags(glass_state) >> 24);

    nmo_object_t *glass_texture = find_named(doc, NMO_CID_TEXTURE, "Laterne_Verlauf");
    ASSERT_NOT_NULL(glass_texture);
    const nmo_texture_state_t *texture_state =
        (const nmo_texture_state_t *)nmo_object_get_state(glass_texture);
    ASSERT_EQ(1u, texture_state->has_transparent_color);
    ASSERT_EQ(0u, texture_state->transparent_color);
    ASSERT_EQ(1u, texture_state->has_desired_video_format);
    ASSERT_EQ((uint32_t)_32_ARGB8888, texture_state->desired_video_format);

    nmo_document_release(doc);
    nmo_context_release(ctx);
    nmo_project_report_dispose(&report);
    nmo_project_plan_destroy(plan);
    remove(output_path);
    remove(obj_path);
}

static void write_minimal_1x1_bmp(const char *path) {
    /* 1x1 24-bit BGR BMP (58 bytes) */
    static const uint8_t bmp[58] = {
        'B', 'M', 58, 0, 0, 0, 0, 0, 0, 0, 54, 0, 0, 0,
        40, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 24, 0,
        0, 0, 0, 0, 4, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0,
        0x20, 0x80, 0xE0, 0x00,
    };
    FILE *fp = fopen(path, "wb");
    ASSERT_NOT_NULL(fp);
    ASSERT_EQ(sizeof(bmp), fwrite(bmp, 1u, sizeof(bmp), fp));
    fclose(fp);
}

TEST(asset_authoring, executor_applies_world_matrix_and_shares_embedded_textures) {
    const char *output_path = "test_asset_authoring_matrix_and_embedded.nmo";
    const char *bmp_path = "test_asset_authoring_shared.bmp";
    remove(output_path);
    remove(bmp_path);
    write_minimal_1x1_bmp(bmp_path);

    nmo_project_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_project_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_document_name(plan, "MatrixAndEmbedded"));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_document_kind(plan, NMO_PROJECT_DOCUMENT_OBJECTS));

    ASSERT_EQ(NMO_OK, nmo_project_plan_add_shared_material(
        plan, &(nmo_project_material_spec_t){
            .obj_material_name = "MatA",
            .has_diffuse = true,
            .diffuse = {1.0f, 1.0f, 1.0f, 1.0f},
            .has_texture = true,
            .texture_path = bmp_path,
            .texture_names = {"SharedTex", NULL, NULL, NULL},
        }));
    ASSERT_EQ(NMO_OK, nmo_project_plan_add_shared_material(
        plan, &(nmo_project_material_spec_t){
            .obj_material_name = "MatB",
            .has_diffuse = true,
            .diffuse = {0.5f, 0.5f, 0.5f, 1.0f},
            .has_texture = true,
            .texture_path = bmp_path,
            .texture_names = {"SharedTex", NULL, NULL, NULL},
        }));
    ASSERT_EQ(NMO_OK, nmo_project_plan_add_shared_material(
        plan, &(nmo_project_material_spec_t){
            .obj_material_name = "MatC",
            .has_diffuse = true,
            .diffuse = {0.8f, 0.2f, 0.2f, 1.0f},
            .has_texture = true,
            .texture_path = bmp_path,
            .texture_names = {"SeparateTex", NULL, NULL, NULL},
        }));

    uint32_t obj = 0u;
    const float expected_matrix[16] = {
        -1.0f, 0.25f, 0.0f, 0.0f,
         0.0f, 1.5f,  0.0f, 0.0f,
         0.0f, 0.0f,  2.0f, 0.0f,
        12.5f, -3.0f, 7.25f, 1.0f,
    };
    ASSERT_EQ(NMO_OK, nmo_project_plan_add_object(
        plan, &(nmo_project_object_spec_t){
            .class_id = NMO_CID_3DOBJECT,
            .name = "SkewedCube",
        }, &obj));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_object_world_matrix(plan, obj, expected_matrix));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_primitive_mesh(plan, obj, NMO_PRIMITIVE_CUBE));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_object_shared_material(plan, obj, "MatA"));

    nmo_project_report_t report;
    nmo_project_report_init(&report);
    ASSERT_EQ(NMO_OK, nmo_project_executor_execute_to_file(plan, output_path, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_TRUE(nmo_project_report_diff_has_created_asset(&report, "SharedTex"));
    ASSERT_TRUE(nmo_project_report_diff_has_created_asset(&report, "SeparateTex"));

    nmo_context_t *ctx = nmo_context_create(&(nmo_context_desc_t){0});
    ASSERT_NOT_NULL(ctx);
    nmo_document_t *doc = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_load_file(ctx, output_path, NULL, &doc));
    ASSERT_NOT_NULL(doc);

    /* SharedTex reused by MatA and MatB; SeparateTex distinct for MatC => 2 textures total */
    size_t tex_count = 0u;
    ASSERT_EQ(NMO_OK, nmo_object_query_count(
        doc, &(nmo_object_query_t){.class_id = NMO_CID_TEXTURE}, &tex_count));
    ASSERT_EQ(2u, tex_count);

    nmo_object_t *shared_tex = find_named(doc, NMO_CID_TEXTURE, "SharedTex");
    nmo_object_t *sep_tex = find_named(doc, NMO_CID_TEXTURE, "SeparateTex");
    ASSERT_NOT_NULL(shared_tex);
    ASSERT_NOT_NULL(sep_tex);

    nmo_object_t *mat_a = find_named(doc, NMO_CID_MATERIAL, "MatA");
    nmo_object_t *mat_b = find_named(doc, NMO_CID_MATERIAL, "MatB");
    nmo_object_t *mat_c = find_named(doc, NMO_CID_MATERIAL, "MatC");
    ASSERT_NOT_NULL(mat_a);
    ASSERT_NOT_NULL(mat_b);
    ASSERT_NOT_NULL(mat_c);
    ASSERT_EQ(nmo_object_get_id(shared_tex),
              nmo_ref_runtime_id(&((const nmo_material_state_t *)nmo_object_get_state(mat_a))->textures[0]));
    ASSERT_EQ(nmo_object_get_id(shared_tex),
              nmo_ref_runtime_id(&((const nmo_material_state_t *)nmo_object_get_state(mat_b))->textures[0]));
    ASSERT_EQ(nmo_object_get_id(sep_tex),
              nmo_ref_runtime_id(&((const nmo_material_state_t *)nmo_object_get_state(mat_c))->textures[0]));

    nmo_object_t *cube = find_named(doc, NMO_CID_3DOBJECT, "SkewedCube");
    ASSERT_NOT_NULL(cube);
    const nmo_3dentity_state_t *ent =
        (const nmo_3dentity_state_t *)nmo_type_query_object_get_ancestor_state_by_guid(
            nmo_context_get_type_registry(ctx), cube, CKPGUID_3DENTITY);
    ASSERT_NOT_NULL(ent);
    for (size_t i = 0u; i < 16u; ++i) {
        ASSERT_FLOAT_EQ(expected_matrix[i], ent->world_matrix[i], 0.0001f);
    }

    nmo_document_release(doc);
    nmo_context_release(ctx);
    nmo_project_report_dispose(&report);
    nmo_project_plan_destroy(plan);
    remove(output_path);
    remove(bmp_path);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(asset_authoring, stores_primitive_mesh_and_material_specs);
REGISTER_TEST(asset_authoring, stores_material_texture_slots);
REGISTER_TEST(asset_authoring, clones_asset_specs);
REGISTER_TEST(asset_authoring, stores_named_obj_material_specs);
REGISTER_TEST(asset_authoring, stores_named_obj_material_texture_slots);
REGISTER_TEST(asset_authoring, clones_named_obj_material_specs);
REGISTER_TEST(asset_authoring, stores_camera_and_light_specs);
REGISTER_TEST(asset_authoring, executor_shares_external_textures);
REGISTER_TEST(asset_authoring, executor_shares_a_mesh_between_objects);
REGISTER_TEST(asset_authoring, executor_binds_shared_materials);
REGISTER_TEST(asset_authoring, executor_applies_world_matrix_and_shares_embedded_textures);
TEST_MAIN_END()
