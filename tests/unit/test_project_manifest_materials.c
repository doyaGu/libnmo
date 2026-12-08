#include "test_framework.h"

#include "object/nmo_object_enum_defs.h"
#include "project/nmo_asset_plan.h"
#include "project/nmo_project_manifest_json.h"
#include "project/nmo_project_plan.h"

#include <string.h>

TEST(project_manifest_json, parses_named_obj_materials)
{
    const char *json =
        "{"
        "\"version\":1,"
        "\"document\":{\"name\":\"Generated\"},"
        "\"scenes\":[{"
        "\"name\":\"Level\","
        "\"objects\":[{"
        "\"name\":\"Cube\","
        "\"class\":\"CK3dEntity\","
        "\"mesh\":{\"obj\":\"assets/cube.obj\"},"
        "\"materials\":["
        "{\"name\":\"Red\",\"color\":[1,0,0,1]},"
        "{\"name\":\"Blue\",\"texture\":\"assets/blue.png\"}"
        "]"
        "}]"
        "}]"
        "}";
    nmo_project_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_project_manifest_json_read(json, strlen(json), &plan));
    ASSERT_NOT_NULL(plan);
    ASSERT_EQ(1u, nmo_project_plan_object_count(plan));

    nmo_project_object_desc_t object = {0};
    ASSERT_EQ(NMO_OK, nmo_project_plan_get_object(plan, 0u, &object));
    ASSERT_EQ(2u, nmo_project_plan_obj_material_count(plan, object.handle));

    nmo_project_material_spec_t material = {0};
    ASSERT_EQ(NMO_OK, nmo_project_plan_get_obj_material(plan, object.handle, 0u, &material));
    ASSERT_STR_EQ("Red", material.obj_material_name);
    ASSERT_TRUE(material.has_color);
    ASSERT_FLOAT_EQ(1.0f, material.color[0], 0.0001f);

    ASSERT_EQ(NMO_OK, nmo_project_plan_get_obj_material(plan, object.handle, 1u, &material));
    ASSERT_STR_EQ("Blue", material.obj_material_name);
    ASSERT_TRUE(material.has_texture);
    ASSERT_STR_EQ("assets/blue.png", material.texture_path);

    nmo_project_plan_destroy(plan);
}

TEST(project_manifest_json, parses_material_texture_slots)
{
    const char *json =
        "{"
        "\"version\":1,"
        "\"document\":{\"name\":\"Generated\"},"
        "\"scenes\":[{"
        "\"name\":\"Level\","
        "\"objects\":[{"
        "\"name\":\"Cube\","
        "\"class\":\"CK3dEntity\","
        "\"mesh\":{\"obj\":\"assets/cube.obj\"},"
        "\"material\":{\"texture\":\"assets/base.png\","
            "\"textures\":[{\"slot\":1,\"path\":\"assets/detail.png\"}]},"
        "\"materials\":[{"
            "\"name\":\"Layered\","
            "\"texture\":\"assets/layered-base.png\","
            "\"textures\":[{\"slot\":1,\"path\":\"assets/layered-detail.png\"}]"
        "}]"
        "}]"
        "}]"
        "}";
    nmo_project_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_project_manifest_json_read(json, strlen(json), &plan));
    ASSERT_NOT_NULL(plan);

    nmo_project_object_desc_t object = {0};
    ASSERT_EQ(NMO_OK, nmo_project_plan_get_object(plan, 0u, &object));

    nmo_project_asset_desc_t asset = {0};
    ASSERT_EQ(NMO_OK, nmo_project_plan_get_asset(plan, 0u, &asset));
    ASSERT_TRUE(asset.has_material_texture_slots[0]);
    ASSERT_TRUE(asset.has_material_texture_slots[1]);
    ASSERT_STR_EQ("assets/base.png", asset.material_texture_paths[0]);
    ASSERT_STR_EQ("assets/detail.png", asset.material_texture_paths[1]);

    nmo_project_material_spec_t material = {0};
    ASSERT_EQ(NMO_OK, nmo_project_plan_get_obj_material(plan, object.handle, 0u, &material));
    ASSERT_TRUE(material.has_texture_slots[0]);
    ASSERT_TRUE(material.has_texture_slots[1]);
    ASSERT_STR_EQ("assets/layered-base.png", material.texture_paths[0]);
    ASSERT_STR_EQ("assets/layered-detail.png", material.texture_paths[1]);

    nmo_project_plan_destroy(plan);
}

TEST(project_manifest_json, parses_material_color_channels)
{
    const char *json =
        "{"
        "\"version\":1,"
        "\"document\":{\"name\":\"Generated\"},"
        "\"scenes\":[{"
        "\"name\":\"Level\","
        "\"objects\":[{"
        "\"name\":\"Cube\","
        "\"class\":\"CK3dEntity\","
        "\"mesh\":{\"obj\":\"assets/cube.obj\"},"
        "\"material\":{"
            "\"diffuse\":[1,0,0,1],"
            "\"ambient\":[0.1,0.2,0.3,1],"
            "\"specular\":[0.4,0.5,0.6,1],"
            "\"emissive\":[0.7,0.8,0.9,1],"
            "\"specular_power\":12.5"
        "},"
        "\"materials\":[{"
            "\"name\":\"Layered\","
            "\"diffuse\":[0.9,0.8,0.7,1],"
            "\"ambient\":[0.6,0.5,0.4,1],"
            "\"specular\":[0.3,0.2,0.1,1],"
            "\"emissive\":[0.05,0.06,0.07,1],"
            "\"specular_power\":6.25"
        "}]"
        "}]"
        "}]"
        "}";
    nmo_project_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_project_manifest_json_read(json, strlen(json), &plan));
    ASSERT_NOT_NULL(plan);

    nmo_project_object_desc_t object = {0};
    ASSERT_EQ(NMO_OK, nmo_project_plan_get_object(plan, 0u, &object));

    nmo_project_asset_desc_t asset = {0};
    ASSERT_EQ(NMO_OK, nmo_project_plan_get_asset(plan, 0u, &asset));
    ASSERT_TRUE(asset.has_material_diffuse);
    ASSERT_FLOAT_EQ(1.0f, asset.material_diffuse[0], 0.0001f);
    ASSERT_TRUE(asset.has_material_ambient);
    ASSERT_FLOAT_EQ(0.1f, asset.material_ambient[0], 0.0001f);
    ASSERT_TRUE(asset.has_material_specular);
    ASSERT_FLOAT_EQ(0.4f, asset.material_specular[0], 0.0001f);
    ASSERT_TRUE(asset.has_material_emissive);
    ASSERT_FLOAT_EQ(0.7f, asset.material_emissive[0], 0.0001f);
    ASSERT_TRUE(asset.has_material_specular_power);
    ASSERT_FLOAT_EQ(12.5f, asset.material_specular_power, 0.0001f);

    nmo_project_material_spec_t material = {0};
    ASSERT_EQ(NMO_OK, nmo_project_plan_get_obj_material(plan, object.handle, 0u, &material));
    ASSERT_STR_EQ("Layered", material.obj_material_name);
    ASSERT_TRUE(material.has_diffuse);
    ASSERT_FLOAT_EQ(0.9f, material.diffuse[0], 0.0001f);
    ASSERT_TRUE(material.has_ambient);
    ASSERT_FLOAT_EQ(0.6f, material.ambient[0], 0.0001f);
    ASSERT_TRUE(material.has_specular);
    ASSERT_FLOAT_EQ(0.3f, material.specular[0], 0.0001f);
    ASSERT_TRUE(material.has_emissive);
    ASSERT_FLOAT_EQ(0.05f, material.emissive[0], 0.0001f);
    ASSERT_TRUE(material.has_specular_power);
    ASSERT_FLOAT_EQ(6.25f, material.specular_power, 0.0001f);

    nmo_project_plan_destroy(plan);
}

TEST(project_manifest_json, rejects_material_color_alias_conflict)
{
    const char *json =
        "{"
        "\"version\":1,"
        "\"document\":{\"name\":\"Generated\"},"
        "\"scenes\":[{"
        "\"name\":\"Level\","
        "\"objects\":[{"
        "\"name\":\"Cube\","
        "\"class\":\"CK3dEntity\","
        "\"mesh\":{\"obj\":\"assets/cube.obj\"},"
        "\"material\":{\"color\":[1,0,0,1],\"diffuse\":[1,0,0,1]}"
        "}]"
        "}]"
        "}";
    nmo_project_plan_t *plan = NULL;
    ASSERT_EQ(NMO_ERR_INVALID_FORMAT,
              nmo_project_manifest_json_read(json, strlen(json), &plan));
    ASSERT_NULL(plan);
}

TEST(project_manifest_json, parses_material_render_flags)
{
    const char *json =
        "{"
        "\"version\":1,"
        "\"document\":{\"name\":\"Generated\"},"
        "\"scenes\":[{"
        "\"name\":\"Level\","
        "\"objects\":[{"
        "\"name\":\"Cube\","
        "\"class\":\"CK3dEntity\","
        "\"mesh\":{\"primitive\":\"cube\"},"
        "\"material\":{"
        "\"blend\":{\"texture\":\"modulate\",\"source\":\"src_alpha\",\"destination\":\"inv_src_alpha\"},"
        "\"filter\":{\"min\":\"linear\",\"mag\":\"nearest\"},"
        "\"wrap\":\"clamp\","
        "\"alpha\":{\"func\":\"greater_equal\"}"
        "},"
        "\"materials\":[{"
        "\"name\":\"Layered\","
        "\"blend\":{\"texture\":\"add\"},"
        "\"filter\":{\"min\":\"mip_linear\"},"
        "\"wrap\":\"mirror\","
        "\"alpha\":{\"func\":\"always\"}"
        "}]"
        "}]"
        "}]"
        "}";
    nmo_project_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_project_manifest_json_read(json, strlen(json), &plan));
    ASSERT_NOT_NULL(plan);

    nmo_project_asset_desc_t asset = {0};
    ASSERT_EQ(NMO_OK, nmo_project_plan_get_asset(plan, 0u, &asset));
    ASSERT_TRUE(asset.has_material_render_flags);
    ASSERT_TRUE(asset.material_render_flags.has_texture_blend);
    ASSERT_EQ(VXTEXTUREBLEND_MODULATE, asset.material_render_flags.texture_blend);
    ASSERT_TRUE(asset.material_render_flags.has_source_blend);
    ASSERT_EQ(VXBLEND_SRCALPHA, asset.material_render_flags.source_blend);
    ASSERT_TRUE(asset.material_render_flags.has_destination_blend);
    ASSERT_EQ(VXBLEND_INVSRCALPHA, asset.material_render_flags.destination_blend);
    ASSERT_TRUE(asset.material_render_flags.has_min_filter);
    ASSERT_EQ(VXTEXTUREFILTER_LINEAR, asset.material_render_flags.min_filter);
    ASSERT_TRUE(asset.material_render_flags.has_mag_filter);
    ASSERT_EQ(VXTEXTUREFILTER_NEAREST, asset.material_render_flags.mag_filter);
    ASSERT_TRUE(asset.material_render_flags.has_wrap);
    ASSERT_EQ(VXTEXTURE_ADDRESSCLAMP, asset.material_render_flags.wrap);
    ASSERT_TRUE(asset.material_render_flags.has_alpha_func);
    ASSERT_EQ(VXCMP_GREATEREQUAL, asset.material_render_flags.alpha_func);

    nmo_project_material_spec_t material = {0};
    ASSERT_EQ(NMO_OK, nmo_project_plan_get_obj_material(plan, asset.object_handle, 0u, &material));
    ASSERT_TRUE(material.has_render_flags);
    ASSERT_EQ(VXTEXTUREBLEND_ADD, material.render_flags.texture_blend);
    ASSERT_EQ(VXTEXTUREFILTER_MIPLINEAR, material.render_flags.min_filter);
    ASSERT_EQ(VXTEXTURE_ADDRESSMIRROR, material.render_flags.wrap);
    ASSERT_EQ(VXCMP_ALWAYS, material.render_flags.alpha_func);

    nmo_project_plan_destroy(plan);
}

TEST(project_manifest_json, rejects_duplicate_material_texture_slots)
{
    const char *json =
        "{"
        "\"version\":1,"
        "\"document\":{\"name\":\"Generated\"},"
        "\"scenes\":[{"
        "\"name\":\"Level\","
        "\"objects\":[{"
        "\"name\":\"Cube\","
        "\"class\":\"CK3dEntity\","
        "\"material\":{\"textures\":["
            "{\"slot\":1,\"path\":\"a.png\"},"
            "{\"slot\":1,\"path\":\"b.png\"}"
        "]}"
        "}]"
        "}]"
        "}";

    nmo_project_plan_t *plan = NULL;
    ASSERT_NE(NMO_OK, nmo_project_manifest_json_read(json, strlen(json), &plan));
    ASSERT_NULL(plan);
}

TEST(project_manifest_json, rejects_out_of_range_material_texture_slot)
{
    const char *json =
        "{"
        "\"version\":1,"
        "\"document\":{\"name\":\"Generated\"},"
        "\"scenes\":[{"
        "\"name\":\"Level\","
        "\"objects\":[{"
        "\"name\":\"Cube\","
        "\"class\":\"CK3dEntity\","
        "\"materials\":[{"
            "\"name\":\"Bad\","
            "\"textures\":[{\"slot\":4,\"path\":\"bad.png\"}]"
        "}]"
        "}]"
        "}]"
        "}";

    nmo_project_plan_t *plan = NULL;
    ASSERT_NE(NMO_OK, nmo_project_manifest_json_read(json, strlen(json), &plan));
    ASSERT_NULL(plan);
}

TEST(project_manifest_json, parses_external_texture_save)
{
    const char *json =
        "{"
        "\"version\":1,"
        "\"document\":{\"name\":\"Level_01\"},"
        "\"scenes\":[{"
        "\"name\":\"Level\","
        "\"objects\":[{"
        "\"name\":\"A01_Floor_01\","
        "\"class\":\"CK3dObject\","
        "\"mesh\":{\"obj\":\"floor.obj\"},"
        "\"material\":{\"texture\":\"Floor_Top_Flat.bmp\",\"texture_save\":\"external\"},"
        "\"materials\":["
            "{\"name\":\"Side\",\"texture\":\"Floor_Side.bmp\",\"texture_save\":\"external\"},"
            "{\"name\":\"Top\",\"texture\":\"top.png\",\"texture_save\":\"embedded\"}"
        "]"
        "}]"
        "}]"
        "}";
    nmo_project_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_project_manifest_json_read(json, strlen(json), &plan));
    ASSERT_NOT_NULL(plan);

    nmo_project_asset_desc_t asset = {0};
    ASSERT_EQ(NMO_OK, nmo_project_plan_get_asset(plan, 0u, &asset));
    ASSERT_TRUE(asset.material_texture_external);
    ASSERT_STR_EQ("Floor_Top_Flat.bmp", asset.material_texture_paths[0]);

    nmo_project_material_spec_t material = {0};
    ASSERT_EQ(NMO_OK, nmo_project_plan_get_obj_material(plan, asset.object_handle, 0u, &material));
    ASSERT_TRUE(material.texture_external);
    ASSERT_EQ(NMO_OK, nmo_project_plan_get_obj_material(plan, asset.object_handle, 1u, &material));
    ASSERT_FALSE(material.texture_external);

    nmo_project_plan_destroy(plan);

    const char *invalid =
        "{"
        "\"version\":1,"
        "\"document\":{\"name\":\"Level_01\"},"
        "\"scenes\":[{\"name\":\"Level\",\"objects\":[{"
        "\"name\":\"A01_Floor_01\",\"class\":\"CK3dObject\","
        "\"material\":{\"texture\":\"a.bmp\",\"texture_save\":\"raw\"}"
        "}]}]"
        "}";
    ASSERT_EQ(NMO_ERR_INVALID_FORMAT,
              nmo_project_manifest_json_read(invalid, strlen(invalid), &plan));
    ASSERT_NULL(plan);
}

TEST(project_manifest_json, parses_shared_materials)
{
    const char *json =
        "{"
        "\"version\":1,"
        "\"document\":{\"name\":\"Level_01\"},"
        "\"materials\":["
            "{\"name\":\"Floor_Top_Flat\",\"diffuse\":[1,1,1,1],"
                "\"texture\":\"Floor_Top_Flat.bmp\",\"texture_save\":\"external\","
                "\"texture_format\":\"argb1555\"},"
            "{\"name\":\"Laterne_Verlauf\",\"texture\":\"Laterne_Verlauf.tga\","
                "\"blend\":{\"source\":\"src_alpha\",\"destination\":\"inv_src_alpha\"},"
                "\"alpha\":{\"func\":\"greater\",\"ref\":1},"
                "\"two_sided\":true,\"z_write\":false}"
        "],"
        "\"scenes\":[{"
            "\"name\":\"Level\","
            "\"objects\":["
                "{\"name\":\"Lamp\",\"class\":\"CK3dObject\","
                    "\"mesh\":{\"primitive\":\"cube\"},\"material\":\"Laterne_Verlauf\"}"
            "]"
        "}]"
        "}";
    nmo_project_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_project_manifest_json_read(json, strlen(json), &plan));
    ASSERT_NOT_NULL(plan);

    ASSERT_EQ(2u, nmo_project_plan_shared_material_count(plan));
    nmo_project_material_spec_t material = {0};
    ASSERT_EQ(NMO_OK, nmo_project_plan_get_shared_material(plan, 0u, &material));
    ASSERT_STR_EQ("Floor_Top_Flat", material.obj_material_name);
    ASSERT_STR_EQ("materials[0]", material.source_path);
    ASSERT_STR_EQ("materials[0].texture", material.texture_source_path);
    ASSERT_TRUE(material.texture_external);
    ASSERT_TRUE(material.has_texture_format);
    ASSERT_EQ(_16_ARGB1555, material.texture_format);

    ASSERT_EQ(NMO_OK, nmo_project_plan_get_shared_material(plan, 1u, &material));
    ASSERT_FALSE(material.texture_external);
    ASSERT_TRUE(material.has_render_flags);
    ASSERT_TRUE(material.render_flags.has_alpha_ref);
    ASSERT_EQ(1u, material.render_flags.alpha_ref);
    ASSERT_EQ(VXCMP_GREATER, material.render_flags.alpha_func);
    ASSERT_TRUE(material.render_flags.has_two_sided);
    ASSERT_TRUE(material.render_flags.two_sided);
    ASSERT_TRUE(material.render_flags.has_z_write);
    ASSERT_FALSE(material.render_flags.z_write);

    nmo_project_asset_desc_t asset = {0};
    ASSERT_EQ(NMO_OK, nmo_project_plan_get_asset(plan, 0u, &asset));
    ASSERT_STR_EQ("Laterne_Verlauf", asset.shared_material_name);
    ASSERT_FALSE(asset.has_material_texture);

    nmo_project_plan_destroy(plan);
}

TEST(project_manifest_json, rejects_bad_texture_format_and_alpha_ref)
{
    const char *format =
        "{\"version\":1,\"document\":{\"name\":\"L\"},"
        "\"materials\":[{\"name\":\"M\",\"texture\":\"a.bmp\",\"texture_format\":\"dxt1\"}]}";
    const char *ref =
        "{\"version\":1,\"document\":{\"name\":\"L\"},"
        "\"materials\":[{\"name\":\"M\",\"diffuse\":[1,1,1,1],\"alpha\":{\"ref\":256}}]}";
    nmo_project_plan_t *plan = NULL;
    ASSERT_EQ(NMO_ERR_INVALID_FORMAT,
              nmo_project_manifest_json_read(format, strlen(format), &plan));
    ASSERT_NULL(plan);
    ASSERT_EQ(NMO_ERR_INVALID_FORMAT,
              nmo_project_manifest_json_read(ref, strlen(ref), &plan));
    ASSERT_NULL(plan);
}

TEST(project_manifest_json, parses_material_texture_names)
{
    const char *json =
        "{"
        "\"version\":1,"
        "\"document\":{\"name\":\"TexName\",\"kind\":\"objects\"},"
        "\"materials\":["
            "{\"name\":\"Wood\",\"texture\":\"textures/wood.png\",\"texture_name\":\"CustomWood\","
             "\"textures\":[{\"slot\":1,\"path\":\"textures/detail.png\",\"name\":\"DetailTex\"}]}"
        "],"
        "\"scenes\":[{\"name\":\"Level\",\"objects\":[{"
            "\"name\":\"Box\",\"class\":\"CK3dObject\","
            "\"mesh\":{\"primitive\":\"cube\"},"
            "\"material\":{\"texture\":\"textures/box.png\",\"texture_name\":\"BoxTex\"}"
        "}]}]"
        "}";
    nmo_project_plan_t *plan = NULL;
    ASSERT_EQ(NMO_OK, nmo_project_manifest_json_read(json, strlen(json), &plan));
    ASSERT_NOT_NULL(plan);

    nmo_project_material_spec_t mat = {0};
    ASSERT_EQ(NMO_OK, nmo_project_plan_get_shared_material(plan, 0u, &mat));
    ASSERT_STR_EQ("CustomWood", mat.texture_names[0]);
    ASSERT_STR_EQ("DetailTex", mat.texture_names[1]);

    nmo_project_asset_desc_t asset = {0};
    ASSERT_EQ(NMO_OK, nmo_project_plan_get_asset(plan, 0u, &asset));
    ASSERT_STR_EQ("BoxTex", asset.material_texture_names[0]);

    nmo_project_plan_t *cloned = NULL;
    ASSERT_EQ(NMO_OK, nmo_project_plan_clone(plan, &cloned));
    nmo_project_material_spec_t cmat = {0};
    ASSERT_EQ(NMO_OK, nmo_project_plan_get_shared_material(cloned, 0u, &cmat));
    ASSERT_STR_EQ("CustomWood", cmat.texture_names[0]);
    ASSERT_STR_EQ("DetailTex", cmat.texture_names[1]);
    nmo_project_asset_desc_t casset = {0};
    ASSERT_EQ(NMO_OK, nmo_project_plan_get_asset(cloned, 0u, &casset));
    ASSERT_STR_EQ("BoxTex", casset.material_texture_names[0]);
    nmo_project_plan_destroy(cloned);
    nmo_project_plan_destroy(plan);

    const char *orphan_name =
        "{\"version\":1,\"document\":{\"name\":\"Bad\"},"
        "\"materials\":[{\"name\":\"M\",\"color\":[1,1,1,1],\"texture_name\":\"Orphan\"}],"
        "\"scenes\":[]}";
    ASSERT_EQ(NMO_ERR_INVALID_FORMAT,
              nmo_project_manifest_json_read(orphan_name, strlen(orphan_name), &plan));
    ASSERT_NULL(plan);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(project_manifest_json, parses_named_obj_materials);
REGISTER_TEST(project_manifest_json, parses_material_texture_slots);
REGISTER_TEST(project_manifest_json, parses_material_color_channels);
REGISTER_TEST(project_manifest_json, rejects_material_color_alias_conflict);
REGISTER_TEST(project_manifest_json, parses_material_render_flags);
REGISTER_TEST(project_manifest_json, rejects_duplicate_material_texture_slots);
REGISTER_TEST(project_manifest_json, rejects_out_of_range_material_texture_slot);
REGISTER_TEST(project_manifest_json, parses_external_texture_save);
REGISTER_TEST(project_manifest_json, parses_shared_materials);
REGISTER_TEST(project_manifest_json, rejects_bad_texture_format_and_alpha_ref);
REGISTER_TEST(project_manifest_json, parses_material_texture_names);
TEST_MAIN_END()
