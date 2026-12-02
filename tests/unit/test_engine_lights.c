/**
 * @file test_engine_lights.c
 * @brief Graph fixtures for light settings, color progression and sprite lifetime.
 */

#include "engine_fixture.h"
#include "../../src/engine/engine_internal.h"

#include "object/builtin/nmo_light_schemas.h"
#include "object/builtin/nmo_targetlight_schemas.h"
#include "engine/sdk/nmo_engine_light.h"
#include "object/builtin/nmo_object_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameteroperation_schemas.h"
#include "type/nmo_param_guids.h"

#define GUID_NOP NMO_GUID(0x302561c4, 0x0d282980)
#define GUID_SET_LIGHT_COLOR NMO_GUID(0x32115590, 0x78951230)
#define GUID_SET_LIGHT_ATTENUATION NMO_GUID(0xd63d004d, 0xd54d8100)
#define GUID_SET_LINEAR_ATTENUATION NMO_GUID(0x45895551, 0x59486677)
#define GUID_SET_QUADRATIC_ATTENUATION NMO_GUID(0x0a0e0f18, 0x7a01ef09)
#define GUID_SET_LIGHT_RANGE NMO_GUID(0x22252552, 0x00200020)
#define GUID_SET_LIGHT_TYPE NMO_GUID(0x32165a2f, 0x70000000)
#define GUID_SET_SPECULAR_FLAG NMO_GUID(0x1ae11f1a, 0x1a1e1f11)
#define GUID_SPOT_LIGHT_PROPERTIES NMO_GUID(0x01ed010b, 0x01fd010b)
#define GUID_SET_LIGHT_TARGET NMO_GUID(0x02580258, 0x02580258)
#define GUID_LIGHT_COLOR_PROGRESSION NMO_GUID(0x20171e01, 0x234a1b62)
#define GUID_LIGHT_SPRITE NMO_GUID(0x4def3319, 0x075b5cc8)
#define GUID_ADDITION NMO_GUID(0x33cc6b49, 0x3589282b)

#define STEP_MS 10.0f

static void input_float(engine_fixture_t *f, nmo_object_id_t pin, float value)
{
    fixture_input_value(f, pin, &value, sizeof(value));
}

/* A block acting on `object`, run when the script starts */
static nmo_object_id_t block_on(engine_fixture_t *f, nmo_guid_t guid, const char *name,
                                nmo_object_id_t object)
{
    nmo_object_id_t id = fixture_block(f, guid, name);
    nmo_object_id_t target = id != 0 ? fixture_target(f, id) : 0;
    if (target == 0) {
        return 0;
    }
    fixture_input_int(f, target, (int32_t)object);
    fixture_link(f, f->script_in, BLOCK_IN(f, id, 0), 0);
    return id;
}

static void start(engine_fixture_t *f)
{
    fixture_commit(f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f->engine, NMO_ENGINE_START_ALL));
}

static void step(engine_fixture_t *f, int frames)
{
    for (int i = 0; i < frames; i++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f->engine, STEP_MS));
    }
}

static uint32_t entity_flags(engine_fixture_t *f, nmo_object_id_t id)
{
    int32_t index = eng_entity_index(f->engine, id);
    return index >= 0 ? eng_entity_at(f->engine, index)->entity_flags : 0;
}

/*
 * Save the straight curve y = x into the 2D curve parameter `param`: two
 * linear points in the chunk CK2dCurve::Dump writes, under identifier 0xE.
 */
static bool save_straight_curve(engine_fixture_t *f, nmo_object_id_t param)
{
    nmo_arena_t *arena = nmo_document_internal_arena(f->document);
    nmo_parameter_state_t *state = (nmo_parameter_state_t *)fixture_state(f, param);
    nmo_chunk_t *curve = nmo_chunk_create(arena);
    nmo_chunk_t *saved = nmo_chunk_create(arena);
    if (state == NULL || curve == NULL || saved == NULL) {
        return false;
    }
    nmo_chunk_start_write(curve);
    nmo_chunk_set_data_version(curve, 7);
    nmo_chunk_write_identifier(curve, 0x100u);
    nmo_chunk_write_int(curve, 2);
    nmo_chunk_write_int(curve, 0);
    nmo_chunk_write_int(curve, 0);
    nmo_chunk_write_float(curve, 0.0f);
    for (int i = 0; i < 2; i++) {
        nmo_chunk_write_dword(curve, 0x02u | 0x10000000u); /* linear */
        nmo_chunk_write_float(curve, (float)i);
        nmo_chunk_write_float(curve, (float)i);
        for (int v = 0; v < 9; v++) {
            nmo_chunk_write_float(curve, 0.0f);
        }
    }
    nmo_chunk_close(curve);
    nmo_chunk_start_write(saved);
    nmo_chunk_write_identifier(saved, 0x0eu);
    nmo_chunk_write_sub_chunk(saved, curve);
    nmo_chunk_close(saved);

    nmo_array_dispose(&state->buffer_data);
    state->mode = CKPARAM_MODE_SUBCHUNK;
    state->subchunk = saved;
    state->has_state = true;
    return true;
}

TEST(engine_lights, setters_change_the_light_the_engine_keeps)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t light = fixture_create(&f, NMO_CID_TARGETLIGHT, "Spot");
    ASSERT_TRUE(light != 0);

    nmo_object_id_t attenuation = block_on(&f, GUID_SET_LIGHT_ATTENUATION, "Set Light Attenuation", light);
    nmo_object_id_t range = block_on(&f, GUID_SET_LIGHT_RANGE, "Set Light Range", light);
    nmo_object_id_t type = block_on(&f, GUID_SET_LIGHT_TYPE, "Set Light Type", light);
    nmo_object_id_t specular = block_on(&f, GUID_SET_SPECULAR_FLAG, "Set Specular Flag", light);
    nmo_object_id_t spot = block_on(&f, GUID_SPOT_LIGHT_PROPERTIES, "Spot Light Properties", light);
    ASSERT_TRUE(attenuation != 0 && range != 0 && type != 0 && specular != 0 && spot != 0);
    input_float(&f, BLOCK_PIN(&f, attenuation, 0), 2.0f);
    input_float(&f, BLOCK_PIN(&f, attenuation, 1), 0.5f);
    input_float(&f, BLOCK_PIN(&f, attenuation, 2), 0.25f);
    input_float(&f, BLOCK_PIN(&f, range, 0), 30.0f);
    fixture_input_int(&f, BLOCK_PIN(&f, type, 0), VX_LIGHTSPOT);
    fixture_input_int(&f, BLOCK_PIN(&f, specular, 0), 1);
    input_float(&f, BLOCK_PIN(&f, spot, 0), 0.5f);
    input_float(&f, BLOCK_PIN(&f, spot, 1), 2.0f);
    input_float(&f, BLOCK_PIN(&f, spot, 2), 0.3f);

    /* A frame later the obsolete single attenuation setters overwrite two */
    nmo_object_id_t linear = fixture_block(&f, GUID_SET_LINEAR_ATTENUATION, "Set Linear Attenuation");
    nmo_object_id_t quadratic =
        fixture_block(&f, GUID_SET_QUADRATIC_ATTENUATION, "Set Quadratic Attenuation");
    ASSERT_TRUE(linear != 0 && quadratic != 0);
    fixture_input_int(&f, fixture_target(&f, linear), (int32_t)light);
    fixture_input_int(&f, fixture_target(&f, quadratic), (int32_t)light);
    fixture_link(&f, BLOCK_OUT(&f, attenuation, 0), BLOCK_IN(&f, linear, 0), 1);
    fixture_link(&f, BLOCK_OUT(&f, attenuation, 0), BLOCK_IN(&f, quadratic, 0), 1);
    input_float(&f, BLOCK_PIN(&f, linear, 0), 0.125f);
    input_float(&f, BLOCK_PIN(&f, quadratic, 0), 0.0625f);
    start(&f);

    step(&f, 1);
    const nmo_light_state_t *l = eng_light(f.engine, light);
    ASSERT_NOT_NULL(l);
    ASSERT_FLOAT_EQ(2.0f, l->light_data.attenuation0, 0.0f);
    ASSERT_FLOAT_EQ(0.5f, l->light_data.attenuation1, 0.0f);
    ASSERT_FLOAT_EQ(0.25f, l->light_data.attenuation2, 0.0f);
    ASSERT_FLOAT_EQ(30.0f, l->light_data.range, 0.0f);
    ASSERT_EQ(VX_LIGHTSPOT, l->light_data.type);
    ASSERT_TRUE(eng_light_specular(l));
    ASSERT_FLOAT_EQ(0.5f, l->light_data.outer_spot_cone, 0.0f);
    ASSERT_FLOAT_EQ(2.0f, l->light_data.falloff, 0.0f);
    ASSERT_FLOAT_EQ(0.3f, l->light_data.inner_spot_cone, 0.0f);

    step(&f, 2);
    l = eng_light(f.engine, light);
    ASSERT_FLOAT_EQ(2.0f, l->light_data.attenuation0, 0.0f);
    ASSERT_FLOAT_EQ(0.125f, l->light_data.attenuation1, 0.0f);
    ASSERT_FLOAT_EQ(0.0625f, l->light_data.attenuation2, 0.0f);
    fixture_end(&f);
}

typedef struct attenuation_reads {
    nmo_engine_t *engine;
    nmo_object_id_t light;
    nmo_object_id_t operations[3];
    nmo_object_id_t seen[3];
    float before[3][3];
    size_t count;
} attenuation_reads_t;

static void observe_attenuation_read(const nmo_engine_event_t *event, void *data)
{
    attenuation_reads_t *reads = data;
    if (event->kind != NMO_ENGINE_EVENT_OPERATION) return;
    for (size_t i = 0; i < 3; ++i) {
        if (event->object_id == reads->operations[i] && reads->count < 3) {
            const nmo_light_state_t *light = eng_light(reads->engine, reads->light);
            if (light == NULL) return;
            const size_t row = reads->count++;
            reads->seen[row] = event->object_id;
            reads->before[row][0] = light->light_data.attenuation0;
            reads->before[row][1] = light->light_data.attenuation1;
            reads->before[row][2] = light->light_data.attenuation2;
            return;
        }
    }
}

TEST(engine_lights, attenuation_commits_each_coefficient_before_the_next_active_read)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t light = fixture_create(&f, NMO_CID_LIGHT, "Light");
    nmo_light_state_t *state = fixture_state(&f, light);
    ASSERT_NOT_NULL(state);
    state->light_data.attenuation0 = 11.0f;
    state->light_data.attenuation1 = 12.0f;
    state->light_data.attenuation2 = 13.0f;
    nmo_object_id_t setter = block_on(&f, GUID_SET_LIGHT_ATTENUATION, "Attenuation", light);
    ASSERT_TRUE(setter != 0);
    attenuation_reads_t reads = {.light = light};
    nmo_object_id_t zero = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
        CKPGUID_FLOAT, "Zero", &zero));
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_value(f.tx, zero, "0"));
    const char *values[] = {"2", "4", "8"};
    for (int i = 0; i < 3; ++i) {
        nmo_object_id_t value = 0;
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
            CKPGUID_FLOAT, "Coefficient", &value));
        ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_value(f.tx, value, values[i]));
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_operation(f.tx, f.script_id, GUID_ADDITION,
            value, zero, 0, &reads.operations[i]));
        const nmo_parameteroperation_state_t *operation = fixture_state(&f, reads.operations[i]);
        ASSERT_NOT_NULL(operation);
        ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, nmo_parameteroperation_out_id(operation),
            BLOCK_PIN(&f, setter, i)));
    }
    start(&f);
    reads.engine = f.engine;
    nmo_engine_set_trace(f.engine, observe_attenuation_read, &reads);
    step(&f, 1);

    ASSERT_EQ(3u, reads.count);
    const float expected[3][3] = {{11, 12, 13}, {2, 12, 13}, {2, 4, 13}};
    for (size_t i = 0; i < 3; ++i) {
        ASSERT_EQ(reads.operations[i], reads.seen[i]);
        for (size_t c = 0; c < 3; ++c) {
            ASSERT_FLOAT_EQ(expected[i][c], reads.before[i][c], 0.0f);
        }
    }
    const nmo_light_state_t *out = eng_light(f.engine, light);
    ASSERT_NOT_NULL(out);
    ASSERT_FLOAT_EQ(2.0f, out->light_data.attenuation0, 0.0f);
    ASSERT_FLOAT_EQ(4.0f, out->light_data.attenuation1, 0.0f);
    ASSERT_FLOAT_EQ(8.0f, out->light_data.attenuation2, 0.0f);
    fixture_end(&f);
}

TEST(engine_lights, set_light_target_takes_plain_3d_entities_only)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t light = fixture_create(&f, NMO_CID_TARGETLIGHT, "Spot");
    nmo_object_id_t aim = fixture_create(&f, NMO_CID_3DENTITY, "Aim");
    nmo_object_id_t object = fixture_create(&f, NMO_CID_3DOBJECT, "Object");
    ASSERT_TRUE(light != 0 && aim != 0 && object != 0);

    nmo_object_id_t first = block_on(&f, GUID_SET_LIGHT_TARGET, "Set Light Target", light);
    nmo_object_id_t second = fixture_block(&f, GUID_SET_LIGHT_TARGET, "Set Light Target");
    ASSERT_TRUE(first != 0 && second != 0);
    fixture_input_int(&f, BLOCK_PIN(&f, first, 0), (int32_t)aim);
    fixture_input_int(&f, fixture_target(&f, second), (int32_t)light);
    fixture_input_int(&f, BLOCK_PIN(&f, second, 0), (int32_t)object);
    fixture_link(&f, BLOCK_OUT(&f, first, 0), BLOCK_IN(&f, second, 0), 1);
    start(&f);

    step(&f, 1);
    ASSERT_EQ(aim, eng_light_target(f.engine, light));
    ASSERT_TRUE((entity_flags(&f, aim) & CK_3DENTITY_TARGETLIGHT) != 0);
    ASSERT_TRUE((entity_flags(&f, aim) & CK_3DENTITY_FRAME) == 0);

    /* A 3D object derives from 3D Entity but is not one: no target */
    step(&f, 2);
    ASSERT_EQ(0u, eng_light_target(f.engine, light));
    ASSERT_TRUE((entity_flags(&f, aim) & CK_3DENTITY_TARGETLIGHT) == 0);
    ASSERT_TRUE((entity_flags(&f, aim) & CK_3DENTITY_FRAME) != 0);
    ASSERT_TRUE((entity_flags(&f, object) & CK_3DENTITY_TARGETLIGHT) == 0);
    fixture_end(&f);
}

/* A light's state is the world's CKLight layer alone: what blocks write is what the world holds,
   and a copy takes it as it is now */
TEST(engine_lights, a_light_is_the_worlds_alone)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t light = fixture_create(&f, NMO_CID_TARGETLIGHT, "Spot");
    nmo_object_id_t aim = fixture_create(&f, NMO_CID_3DENTITY, "Aim");
    ASSERT_TRUE(light != 0 && aim != 0);
    start(&f);

    const float range = 42.0f, color[4] = {0.25f, 0.5f, 0.75f, 1.0f};
    const int32_t on = 1;
    ASSERT_TRUE(nmo_engine_light_write(f.engine, light, NMO_ENGINE_LIGHT_RANGE, &range, sizeof(range)));
    ASSERT_TRUE(nmo_engine_light_write(f.engine, light, NMO_ENGINE_LIGHT_COLOR, color, sizeof(color)));
    ASSERT_TRUE(nmo_engine_light_write(f.engine, light, NMO_ENGINE_LIGHT_SPECULAR, &on, sizeof(on)));
    ASSERT_TRUE(nmo_engine_light_set_target(f.engine, light, aim));

    nmo_world_t *world = nmo_engine_world(f.engine);
    const nmo_light_state_t *state = nmo_world_get(world, light, NMO_CID_LIGHT);
    ASSERT_NOT_NULL(state);
    ASSERT_FLOAT_EQ(42.0f, state->light_data.range, 0.0f);
    ASSERT_FLOAT_EQ(0.75f, state->light_data.diffuse.b, 0.0f);
    ASSERT_TRUE((state->flags & NMO_LIGHT_FLAG_SPECULAR) != 0);
    const nmo_targetlight_state_t *target = nmo_world_get(world, light, NMO_CID_TARGETLIGHT);
    ASSERT_NOT_NULL(target);
    ASSERT_TRUE(target->has_target);
    ASSERT_EQ(aim, nmo_world_ref(world, light, &target->target));
    nmo_engine_light_settings_t settings;
    ASSERT_TRUE(nmo_engine_light_get(f.engine, light, &settings));
    ASSERT_FLOAT_EQ(42.0f, settings.range, 0.0f);
    ASSERT_EQ(aim, settings.target);

    /* A copy without its target keeps the original's, and its settings as they are now */
    nmo_object_id_t copy = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_copy_objects(f.engine, &light, 1, false, &copy));
    ASSERT_TRUE(copy != 0);
    ASSERT_TRUE(nmo_engine_light_get(f.engine, copy, &settings));
    ASSERT_FLOAT_EQ(42.0f, settings.range, 0.0f);
    ASSERT_FLOAT_EQ(0.5f, settings.color.g, 0.0f);
    ASSERT_TRUE(settings.specular);
    ASSERT_EQ(aim, settings.target);

    /* A destroyed light has no settings */
    nmo_engine_destroy_object(f.engine, copy);
    ASSERT_FALSE(nmo_engine_light_get(f.engine, copy, &settings));
    fixture_end(&f);
}

TEST(engine_lights, light_color_progression_stops_short_of_the_end_color)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t light = fixture_create(&f, NMO_CID_TARGETLIGHT, "Spot");
    ASSERT_TRUE(light != 0);
    nmo_object_id_t flash = block_on(&f, GUID_LIGHT_COLOR_PROGRESSION, "Light Color Progression", light);
    nmo_object_id_t done = fixture_block(&f, GUID_NOP, "Done");
    nmo_object_id_t curve = 0;
    ASSERT_TRUE(flash != 0 && done != 0);
    ASSERT_EQ(NMO_OK, nmo_script_edit_ensure_input_parameter_source(f.tx, BLOCK_PIN(&f, flash, 1), &curve));
    ASSERT_TRUE(save_straight_curve(&f, curve));
    fixture_link(&f, BLOCK_OUT(&f, flash, 1), BLOCK_IN(&f, flash, 1), 1);
    fixture_link(&f, BLOCK_OUT(&f, flash, 0), BLOCK_IN(&f, done, 0), 0);
    input_float(&f, BLOCK_PIN(&f, flash, 0), 4.0f * STEP_MS);
    const float from[4] = {0.0f, 0.0f, 0.0f, 0.5f};
    const float to[4] = {1.0f, 0.5f, 0.25f, 1.0f};
    fixture_input_value(&f, BLOCK_PIN(&f, flash, 2), from, sizeof(from));
    fixture_input_value(&f, BLOCK_PIN(&f, flash, 3), to, sizeof(to));
    start(&f);

    /* The curve is read before the time advances: 0, 1/4, 2/4, then 3/4 and out */
    step(&f, 2);
    const nmo_light_state_t *l = eng_light(f.engine, light);
    ASSERT_FLOAT_EQ(0.25f, l->light_data.diffuse.r, 1e-5f);
    ASSERT_EQ(0u, runs(&f, done));
    step(&f, 6);
    l = eng_light(f.engine, light);
    ASSERT_EQ(1u, runs(&f, done));
    ASSERT_FLOAT_EQ(0.75f, l->light_data.diffuse.r, 1e-5f);
    ASSERT_FLOAT_EQ(0.375f, l->light_data.diffuse.g, 1e-5f);
    ASSERT_FLOAT_EQ(0.1875f, l->light_data.diffuse.b, 1e-5f);
    ASSERT_FLOAT_EQ(0.5f, l->light_data.diffuse.a, 0.0f); /* the start alpha */
    fixture_end(&f);
}

TEST(engine_lights, light_sprite_follows_the_light_until_off)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 8u * 1024u * 1024u;
#endif
    nmo_object_id_t light = fixture_create(&f, NMO_CID_LIGHT, "Omni");
    nmo_light_state_t *state = (nmo_light_state_t *)fixture_state(&f, light);
    nmo_object_id_t texture = fixture_create(&f, NMO_CID_TEXTURE, "Glow");
    ASSERT_TRUE(state != NULL && texture != 0);
    const float world[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 3, 4, 5, 1};
    memcpy(state->entity.world_matrix, world, sizeof(world));
    state->entity.has_entityndata_chunk = 1;
    state->light_data.range = 20.0f;
    f.owner_id = light; /* the script is the light's */
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    ASSERT_TRUE(f.script_id != 0);
    fixture_begin_edit(&f);
    nmo_object_id_t sprite_block = fixture_block(&f, GUID_LIGHT_SPRITE, "Light Sprite");
    nmo_object_id_t color_block = block_on(&f, GUID_SET_LIGHT_COLOR, "Color", light);
    ASSERT_TRUE(sprite_block != 0 && color_block != 0);
    const nmo_color_t color = {0.5f, 0.25f, 1.0f, 0.5f};
    fixture_input_value(&f, BLOCK_PIN(&f, color_block, 0), &color, sizeof(color));
    fixture_link(&f, BLOCK_OUT(&f, color_block, 0), BLOCK_IN(&f, sprite_block, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, sprite_block, 0), BLOCK_IN(&f, sprite_block, 1), 3);
    fixture_input_int(&f, BLOCK_PIN(&f, sprite_block, 0), (int32_t)texture);
    float scale = 0.5f;
    fixture_input_value(&f, BLOCK_PIN(&f, sprite_block, 1), &scale, sizeof(scale));
    start(&f);

    step(&f, 1);
    nmo_object_id_t sprite = nmo_engine_object_named(f.engine, "DOL Sprite3D", NMO_CID_SPRITE3D);
    ASSERT_TRUE(sprite != 0);
    ASSERT_TRUE(nmo_engine_object_is_visible(f.engine, sprite));
    float at[16];
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, sprite, at));
    ASSERT_FLOAT_EQ(3.0f, at[12], 0.0f);
    ASSERT_FLOAT_EQ(5.0f, at[14], 0.0f);
    nmo_vector2_t size;
    nmo_object_id_t material;
    ASSERT_TRUE(nmo_engine_sprite3d_get(f.engine, sprite, &size, &material));
    ASSERT_FLOAT_EQ(10.0f, size.x, 1e-5f);
    nmo_engine_material_t desc;
    ASSERT_TRUE(nmo_engine_material(f.engine, material, &desc));
    ASSERT_EQ(texture, desc.texture);
    ASSERT_FLOAT_EQ((float)(127.0 * 0.0039215689), desc.diffuse[0], 0.0f);
    ASSERT_FLOAT_EQ((float)(63.0 * 0.0039215689), desc.diffuse[1], 0.0f);
    ASSERT_FLOAT_EQ((float)(255.0 * 0.0039215689), desc.diffuse[3], 0.0f);
    ASSERT_TRUE(desc.alpha_blend && !desc.z_write);
    ASSERT_EQ(VXBLEND_ONE, desc.source_blend);
    ASSERT_EQ(VXBLEND_ONE, desc.dest_blend);

#ifdef NMO_HAS_CHECKPOINTS
    nmo_region_image_t *root = nmo_region_image_create(f.engine->runtime_region);
    ASSERT_NOT_NULL(root);
#endif
    float moved[16];
    memcpy(moved, world, sizeof(moved));
    moved[12] = 8.0f;
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, light, moved, false));
    step(&f, 1);
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, sprite, at));
    ASSERT_FLOAT_EQ(8.0f, at[12], 0.0f);
    step(&f, 3);
    ASSERT_TRUE(!nmo_engine_object_is_visible(f.engine, sprite));
#ifdef NMO_HAS_CHECKPOINTS
    ASSERT_EQ(NMO_OK, nmo_memory_region_restore(f.engine->runtime_region, root));
    ASSERT_TRUE(nmo_engine_object_is_visible(f.engine, sprite));
    step(&f, 1);
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, sprite, at));
    ASSERT_FLOAT_EQ(3.0f, at[12], 0.0f);
    step(&f, 3);
    ASSERT_TRUE(!nmo_engine_object_is_visible(f.engine, sprite));
    nmo_region_image_destroy(root);
#endif
    fixture_end(&f);
}

static bool frame_has_light(const nmo_engine_frame_t *frame, nmo_object_id_t id)
{
    for (int32_t i = 0; i < frame->light_count; i++) {
        if (frame->lights[i].id == id) {
            return true;
        }
    }
    return false;
}

TEST(engine_lights, frame_lights_skip_hidden_and_hierarchically_hidden_lights)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t visible = fixture_create(&f, NMO_CID_TARGETLIGHT, "Visible");
    nmo_object_id_t hidden = fixture_create(&f, NMO_CID_TARGETLIGHT, "Hidden");
    nmo_object_id_t parent = fixture_create(&f, NMO_CID_3DENTITY, "Parent");
    nmo_object_id_t child = fixture_create(&f, NMO_CID_LIGHT, "Child");
    ASSERT_TRUE(visible != 0 && hidden != 0 && parent != 0 && child != 0);

    nmo_light_state_t *hidden_state = (nmo_light_state_t *)fixture_state(&f, hidden);
    nmo_light_state_t *child_state = (nmo_light_state_t *)fixture_state(&f, child);
    ASSERT_NOT_NULL(hidden_state);
    ASSERT_NOT_NULL(child_state);
    hidden_state->entity.base.base.base.base.visibility_flags = 0;
    child_state->entity.parent = nmo_ref_from_id(parent);
    child_state->entity.has_parent_chunk = 1;
    start(&f);

    nmo_engine_frame_t frame;
    ASSERT_EQ(NMO_OK, nmo_engine_render_frame(f.engine, &frame));
    ASSERT_EQ(2, frame.light_count);
    ASSERT_TRUE(frame_has_light(&frame, visible));
    ASSERT_TRUE(!frame_has_light(&frame, hidden));
    ASSERT_TRUE(frame_has_light(&frame, child));

    /* Show/Hide toggles a light in the rendered frame, matching CKObject::Show. */
    eng_show(f.engine, hidden, 1);
    ASSERT_EQ(NMO_OK, nmo_engine_render_frame(f.engine, &frame));
    ASSERT_EQ(3, frame.light_count);
    ASSERT_TRUE(frame_has_light(&frame, hidden));

    eng_show(f.engine, hidden, 0);
    ASSERT_EQ(NMO_OK, nmo_engine_render_frame(f.engine, &frame));
    ASSERT_EQ(2, frame.light_count);
    ASSERT_TRUE(!frame_has_light(&frame, hidden));

    /* Hierarchical hide on an ancestor suppresses descendant lights too. */
    eng_show(f.engine, parent, 2);
    ASSERT_EQ(NMO_OK, nmo_engine_render_frame(f.engine, &frame));
    ASSERT_EQ(1, frame.light_count);
    ASSERT_TRUE(frame_has_light(&frame, visible));
    ASSERT_TRUE(!frame_has_light(&frame, child));

    eng_show(f.engine, parent, 1);
    ASSERT_EQ(NMO_OK, nmo_engine_render_frame(f.engine, &frame));
    ASSERT_EQ(2, frame.light_count);
    ASSERT_TRUE(frame_has_light(&frame, child));
    fixture_end(&f);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(engine_lights, setters_change_the_light_the_engine_keeps);
    REGISTER_TEST(engine_lights, attenuation_commits_each_coefficient_before_the_next_active_read);
    REGISTER_TEST(engine_lights, set_light_target_takes_plain_3d_entities_only);
    REGISTER_TEST(engine_lights, a_light_is_the_worlds_alone);
    REGISTER_TEST(engine_lights, light_color_progression_stops_short_of_the_end_color);
    REGISTER_TEST(engine_lights, light_sprite_follows_the_light_until_off);
    REGISTER_TEST(engine_lights, frame_lights_skip_hidden_and_hierarchically_hidden_lights);
TEST_MAIN_END()
