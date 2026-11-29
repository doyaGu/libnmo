#include "engine_fixture.h"
#include "../../src/engine/engine_internal.h"
#include "engine/nmo_engine_render.h"
#include "object/builtin/nmo_material_schemas.h"

typedef struct subsystem_fixture {
    engine_fixture_t f;
    nmo_object_id_t first_material, second_material, first_texture, second_texture;
} subsystem_fixture_t;

static void textured_material(subsystem_fixture_t *g, const char *name, nmo_object_id_t texture,
                              nmo_object_id_t *out)
{
    *out = fixture_create(&g->f, NMO_CID_MATERIAL, name);
    ASSERT_TRUE(*out != 0);
    nmo_material_state_t *state = fixture_state(&g->f, *out);
    ASSERT_NOT_NULL(state);
    state->has_material_data = 1;
    state->textures[0] = nmo_ref_from_id(texture);
}

static void begin(subsystem_fixture_t *g)
{
    memset(g, 0, sizeof(*g));
    fixture_begin_document(&g->f);
    g->first_texture = fixture_create(&g->f, NMO_CID_TEXTURE, "First Texture");
    g->second_texture = fixture_create(&g->f, NMO_CID_TEXTURE, "Second Texture");
    ASSERT_TRUE(g->first_texture != 0 && g->second_texture != 0);
    textured_material(g, "First Material", g->first_texture, &g->first_material);
    textured_material(g, "Second Material", g->second_texture, &g->second_material);
    g->f.script_id = fixture_add_script(&g->f, "Script", &g->f.script_in);
    ASSERT_TRUE(g->f.script_id != 0);
    fixture_begin_edit(&g->f);
    nmo_engine_options_t options = nmo_engine_options_default();
    options.fail_on = NMO_ENGINE_FAIL_ALL;
    fixture_commit(&g->f, &options);
    ASSERT_EQ(NMO_OK, nmo_engine_start(g->f.engine, NMO_ENGINE_START_ALL));
    /* A block's change gives each material its live state, which keeps the texture reference */
    const nmo_color_t diffuse = {0.5f, 0.5f, 0.5f, 1.0f};
    ASSERT_TRUE(nmo_engine_material_set_colors(g->f.engine, g->first_material, &diffuse, NULL));
    ASSERT_TRUE(nmo_engine_material_set_colors(g->f.engine, g->second_material, &diffuse, NULL));
    ASSERT_TRUE(eng_map_get(&g->f.engine->materials.material_map, g->first_material) >= 0);
    ASSERT_TRUE(eng_map_get(&g->f.engine->materials.material_map, g->second_material) >= 0);
}

/* The material's live texture; 0 also when the engine has no such material */
static nmo_object_id_t material_texture(subsystem_fixture_t *g, nmo_object_id_t material)
{
    nmo_engine_material_t desc;
    return nmo_engine_material(g->f.engine, material, &desc) ? desc.texture : 0;
}

TEST(engine_subsystems, destroying_a_texture_clears_it_from_live_materials_only)
{
    subsystem_fixture_t g;
    begin(&g);
    ASSERT_EQ(g.first_texture, material_texture(&g, g.first_material));
    ASSERT_EQ(g.second_texture, material_texture(&g, g.second_material));

    nmo_engine_destroy_object(g.f.engine, g.first_texture);
    ASSERT_EQ(0u, material_texture(&g, g.first_material));
    ASSERT_EQ(g.second_texture, material_texture(&g, g.second_material));
    fixture_end(&g.f);
}

TEST(engine_subsystems, destroying_a_material_leaves_the_other_materials_texture)
{
    subsystem_fixture_t g;
    begin(&g);
    ASSERT_EQ(g.first_texture, material_texture(&g, g.first_material));
    ASSERT_EQ(g.second_texture, material_texture(&g, g.second_material));

    nmo_engine_destroy_object(g.f.engine, g.first_material);
    ASSERT_EQ(g.second_texture, material_texture(&g, g.second_material));
    fixture_end(&g.f);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(engine_subsystems, destroying_a_texture_clears_it_from_live_materials_only);
REGISTER_TEST(engine_subsystems, destroying_a_material_leaves_the_other_materials_texture);
TEST_MAIN_END()
