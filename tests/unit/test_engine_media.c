#include "engine_fixture.h"
#include "engine/sdk/nmo_engine_midi.h"
#include "../../src/engine/engine_internal.h"
#include "../../src/engine/kernel/entity3d/transform.h"
#include "../../src/engine/io/audio/audio_internal.h"
#include "../../src/engine/services/operations/operations_internal.h"
#include "../../src/engine/services/particles/particles_internal.h"

#include "engine/nmo_engine_render.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_animation_schemas.h"
#include "object/builtin/nmo_material_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameterlocal_schemas.h"
#include "object/builtin/nmo_parameteroperation_schemas.h"
#include "object/builtin/nmo_sound_schemas.h"
#include "object/builtin/nmo_texture_schemas.h"
#include "object/nmo_object_enum_defs.h"
#include "object/nmo_ref.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_operations.h"

#include <math.h>
#include <stdio.h>

#define GUID_NOP NMO_GUID(0x302561c4, 0x0d282980)
#define GUID_DELAYER NMO_GUID(0x15d472a5, 0x3bea409f)
#define GUID_WAVE_PLAYER NMO_GUID(0x5bde0e45, 0x2e2107d5)
#define GUID_POINT_PARTICLES NMO_GUID(0x506b40f7, 0x30852e46)
#define GUID_TIME_POINT_PARTICLES NMO_GUID(0x569d2cc2, 0x3bcb01b9)
#define GUID_WAVE_PARTICLES NMO_GUID(0x02da5a18, 0x52227285)
#define GUID_MOVIE_LOAD NMO_GUID(0x798e26a9, 0x34e4169e)
#define GUID_MOVIE_PLAYER NMO_GUID(0x778d16d4, 0x1dd60060)
#define GUID_PLAY_ANIMATION NMO_GUID(0x64221225, 0x769a143f)
#define GUID_PLAY_GLOBAL_ANIMATION NMO_GUID(0x1c9236e1, 0x42f40996)
#define GUID_SOUND_LOAD NMO_GUID(0x02bc537c, 0x147c22e0)
#define GUID_VOLUME_CONTROL NMO_GUID(0x33613f21, 0x776b185b)
#define GUID_PLAY_SOUND_INSTANCE NMO_GUID(0x00283a35, 0x38ef6b48)
#define GUID_TIME_SETTINGS NMO_GUID(0x060a0f8c, 0x09203b5f)
#define GUID_TT_SET_MIP_MAPPING NMO_GUID(0x38c34dab, 0x5dd03bdf)
#define GUID_POSITION_SOUND NMO_GUID(0x4ba42a5b, 0x3ca030dd)
#define GUID_SET_SOUND_TYPE NMO_GUID(0x7734470d, 0x23b221f8)
#define GUID_SET_SOUND_RANGE NMO_GUID(0x27f50a7c, 0x0ee91d0e)
#define GUID_SET_SOUND_CONE_VALUES NMO_GUID(0xabf60a8c, 0x0ff91d0d)
#define GUID_SET_LISTENER NMO_GUID(0x28cd6341, 0x0cad5793)
#define GUID_SOUND_MANAGER_SETUP NMO_GUID(0x04c05c6a, 0x6454792b)
#define GUID_SET_LISTENER_PROPERTIES NMO_GUID(0xbcfde546, 0xfeefd18b)
#define GUID_FADE_IN NMO_GUID(0x742215ea, 0x08a06c46)
#define GUID_FADE_OUT NMO_GUID(0x1b82338f, 0x5a656975)
#define GUID_GET_SOUND_SPECTRUM NMO_GUID(0x47082a75, 0x112b7c1b)
#define GUID_READ_MIDI NMO_GUID(0x408c50ed, 0x68ba5988)
#define GUID_MIDI_EVENT NMO_GUID(0x7c652f90, 0x64404377)
#define GUID_MIDI_PLAYER NMO_GUID(0x843cb43a, 0xa12dac48)
#define GUID_SWITCH_ON_MIDI NMO_GUID(0x624b1bec, 0x509400a8)
#define GUID_SET_MIDI_INPUT_PORT NMO_GUID(0x42d96c11, 0x64242546)

static void input_float(engine_fixture_t *f, nmo_object_id_t pin, float value)
{
    fixture_input_value(f, pin, &value, sizeof(value));
}

/* A CKWaveSound of `length` ms. */
static nmo_object_id_t create_sound(engine_fixture_t *f, int32_t length)
{
    nmo_object_id_t id = fixture_create(f, NMO_CID_WAVESOUND, "Sound");
    nmo_wavesound_state_t *state = (nmo_wavesound_state_t *)fixture_state(f, id);
    if (state == NULL) {
        return 0;
    }
    state->has_duration = 1;
    state->duration = length;
    return id;
}

TEST(engine_media, wave_player_ends_after_the_sound_length)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t sound = create_sound(&f, 100);
    ASSERT_TRUE(sound != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t player = fixture_block(&f, GUID_WAVE_PLAYER, "Wave Player");
    nmo_object_id_t ended = fixture_block(&f, GUID_NOP, "Ended");
    ASSERT_TRUE(player != 0 && fixture_target(&f, player) != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, player, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, player, 1), BLOCK_IN(&f, ended, 0), 0);
    fixture_input_int(&f, fixture_target(&f, player), (int32_t)sound);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 25.0f)); /* frame 0: Play */
    ASSERT_TRUE(nmo_engine_sound_is_playing(f.engine, sound));
    /* The sound plays 100 ms: from frame 1 to frame 4, at 25 ms a frame */
    for (int frame = 1; frame < 4; frame++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 25.0f));
        ASSERT_EQ(0u, runs(&f, ended));
    }
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 25.0f));
    ASSERT_FALSE(nmo_engine_sound_is_playing(f.engine, sound));
    ASSERT_EQ(1u, runs(&f, ended));
    ASSERT_FALSE(nmo_engine_behavior_is_active(f.engine, player));
    fixture_end(&f);
}

TEST(engine_media, particle_system_exits_off_once_its_particles_died)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t ps = fixture_block(&f, GUID_POINT_PARTICLES, "Particles");
    nmo_object_id_t stop = fixture_block(&f, GUID_DELAYER, "Stop Later");
    nmo_object_id_t exit_on = fixture_block(&f, GUID_NOP, "Exit On");
    nmo_object_id_t exit_off = fixture_block(&f, GUID_NOP, "Exit Off");
    ASSERT_TRUE(ps != 0 && stop != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, ps, 0), 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, stop, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, stop, 0), BLOCK_IN(&f, ps, 1), 0);
    fixture_link(&f, BLOCK_OUT(&f, ps, 0), BLOCK_IN(&f, exit_on, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, ps, 1), BLOCK_IN(&f, exit_off, 0), 0);
    input_float(&f, BLOCK_PIN(&f, ps, 8), 100.0f); /* Lifespan */
    input_float(&f, BLOCK_PIN(&f, ps, 9), 0.0f);   /* Lifespan variation */
    input_float(&f, BLOCK_PIN(&f, stop, 0), 50.0f);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    int32_t emitter = eng_entity_index(f.engine, f.owner_id);
    eng_vector_t low, high;
    ASSERT_FALSE(eng_entity_local_box(f.engine, emitter, &low, &high)); /* no mesh, no box */
    uint32_t frames = 0;
    while (runs(&f, exit_off) == 0 && frames < 40) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 25.0f));
        frames++;
    }
    /* each update with particles sets the emitter's box (SetBoundingBox) */
    ASSERT_TRUE(eng_entity_local_box(f.engine, emitter, &low, &high));
    ASSERT_EQ(1u, runs(&f, exit_on));
    ASSERT_EQ(1u, runs(&f, exit_off));
    /* The first frame emits (Emission Delay 200 ms, so only then); those particles live
       100 ms, four updates of 25 ms, and leave in the fifth, after Off at 50 ms */
    ASSERT_EQ(5u, frames);
    ASSERT_FALSE(nmo_engine_behavior_is_active(f.engine, ps));
    fixture_end(&f);
}

TEST(engine_media, wave_particles_stay_where_they_were_emitted)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t ps = fixture_block(&f, GUID_WAVE_PARTICLES, "Wave");
    ASSERT_TRUE(ps != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, ps, 0), 0);
    input_float(&f, BLOCK_PIN(&f, ps, 4), 0.01f);    /* Speed: a point emitter's would fly off */
    input_float(&f, BLOCK_PIN(&f, ps, 8), 1000.0f);  /* Lifespan */
    input_float(&f, BLOCK_PIN(&f, ps, 9), 0.0f);
    input_float(&f, BLOCK_PIN(&f, ps, 0), 0.0f);      /* Emission Delay: emit at every update */
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    int32_t owner = eng_entity_index(f.engine, f.owner_id);
    ASSERT_TRUE(owner >= 0);
    const float origin[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, f.owner_id, origin, false));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 25.0f));
    const float moved[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 5, 0, 0, 1};
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, f.owner_id, moved, false));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 25.0f));
    eng_show(f.engine, f.owner_id, 1);

    /* WaveEmitter: no direction, UpdateParticles2: no move. Each particle's quad is centred where
       the emitter was when it came out, two updates later: x 0 or 5 */
    nmo_engine_frame_t frame;
    ASSERT_EQ(NMO_OK, nmo_engine_render_frame(f.engine, &frame));
    int quads = 0, at_origin = 0;
    for (int32_t d = 0; d < frame.draw_count; d++) {
        const nmo_engine_draw_t *draw = &frame.draws[d];
        if (draw->kind != NMO_ENGINE_DRAW_TRIANGLES || draw->object != f.owner_id) {
            continue;
        }
        for (int32_t q = 0; q + 6 <= draw->vertex_count; q += 6) {
            float low[3] = {1e9f, 1e9f, 1e9f}, high[3] = {-1e9f, -1e9f, -1e9f};
            for (int32_t k = 0; k < 6; k++) {
                const nmo_engine_vertex_t *v = &frame.vertices[draw->first_vertex + q + k];
                const float p[3] = {v->x, v->y, v->z};
                for (int c = 0; c < 3; c++) {
                    low[c] = p[c] < low[c] ? p[c] : low[c];
                    high[c] = p[c] > high[c] ? p[c] : high[c];
                }
            }
            const float x = (low[0] + high[0]) * 0.5f;
            ASSERT_TRUE(fabsf(x) < 1e-4f || fabsf(x - 5.0f) < 1e-4f);
            ASSERT_FLOAT_EQ(0.0f, (low[1] + high[1]) * 0.5f, 1e-4f);
            ASSERT_FLOAT_EQ(0.0f, (low[2] + high[2]) * 0.5f, 1e-4f);
            at_origin += fabsf(x) < 1e-4f;
            quads++;
        }
    }
    ASSERT_TRUE(quads > 0);
    ASSERT_TRUE(at_origin > 0);
    ASSERT_TRUE(at_origin < quads);
    fixture_end(&f);
}

/* The block's local parameter at `pos` */
static nmo_object_id_t local_of(engine_fixture_t *f, nmo_object_id_t block, size_t pos)
{
    const nmo_behavior_state_t *state = (const nmo_behavior_state_t *)fixture_state(f, block);
    return state != NULL && pos < state->local_parameters.count
               ? nmo_behavior_ref_array_get_id(&state->local_parameters, pos)
               : 0;
}

/* A parameter of `type` holding `size` bytes, made as `class_id` */
static nmo_object_id_t value_parameter(engine_fixture_t *f, nmo_class_id_t class_id, nmo_guid_t type,
                                       const void *bytes, uint32_t size)
{
    nmo_object_id_t parameter = fixture_create(f, class_id, "Value");
    nmo_parameter_state_t *state = (nmo_parameter_state_t *)fixture_state(f, parameter);
    if (state == NULL || nmo_array_alloc(&state->buffer_data, 1, size, NULL) != NMO_OK) {
        return 0;
    }
    state->has_state = true;
    state->mode = CKPARAM_MODE_BUFFER;
    state->type_guid = type;
    memcpy(state->buffer_data.data, bytes, size);
    return parameter;
}

/* The attribute `name` of parameter type `type` on `object`, its value `bytes`. After
   fixture_begin_edit(). */
static void value_attribute(engine_fixture_t *f, nmo_object_id_t object, const char *name, nmo_guid_t type,
                            const void *bytes, uint32_t size)
{
    nmo_manager_entry_create_options_t options = {.enabled = true, .attribute_type_guid = type,
        .category = "Particle System Interactors", .has_compatible_class_id = true,
        .compatible_class_id = NMO_CID_3DENTITY, .has_flags = true, .flags = 0};
    uint32_t attribute = 0;
    ASSERT_EQ(NMO_OK, nmo_object_edit_ensure_attribute_manager_entry(nmo_script_edit_document_edit(f->tx), name,
                                                                     &options, &attribute));
    nmo_object_id_t parameter = value_parameter(f, NMO_CID_PARAMETEROUT, type, bytes, size);
    ASSERT_TRUE(parameter != 0);
    ASSERT_EQ(NMO_OK, nmo_beobject_attribute_array_append(&((nmo_beobject_state_t *)fixture_state(f, object))->attributes,
                                                          parameter, attribute, NULL));
}

/* A 3D entity at the origin */
static nmo_object_id_t plain_entity(engine_fixture_t *f, const char *name)
{
    nmo_object_id_t id = fixture_create(f, NMO_CID_3DENTITY, name);
    nmo_3dentity_state_t *state = (nmo_3dentity_state_t *)fixture_state(f, id);
    if (state != NULL) {
        state->has_entityndata_chunk = 1;
        memset(state->world_matrix, 0, sizeof(state->world_matrix));
        state->world_matrix[0] = state->world_matrix[5] = state->world_matrix[10] = state->world_matrix[15] = 1.0f;
    }
    return id;
}

/* A point particle system on a new emitter at the origin, emitting still particles of weight and
   surface 1 at every update and managing `interactors`. After fixture_begin_edit(). */
static nmo_object_id_t still_particles(engine_fixture_t *f, nmo_object_id_t emitter, int32_t interactors)
{
    (void)emitter; /* the script's owner, set before the script */
    nmo_object_id_t ps = fixture_block(f, GUID_POINT_PARTICLES, "Particles");
    if (ps == 0) {
        return 0;
    }
    fixture_link(f, f->script_in, BLOCK_IN(f, ps, 0), 0);
    input_float(f, BLOCK_PIN(f, ps, 0), 0.0f);    /* Emission Delay */
    input_float(f, BLOCK_PIN(f, ps, 4), 0.0f);    /* Speed */
    input_float(f, BLOCK_PIN(f, ps, 8), 1000.0f); /* Lifespan */
    input_float(f, BLOCK_PIN(f, ps, 9), 0.0f);
    fixture_input_int(f, BLOCK_PIN(f, ps, 11), 1); /* Emission */
    input_float(f, BLOCK_PIN(f, ps, 13), 1.0f);   /* Initial Size */
    input_float(f, BLOCK_PIN(f, ps, 19), 1.0f);   /* Weight */
    input_float(f, BLOCK_PIN(f, ps, 21), 1.0f);   /* Surface */
    const float blue[4] = {0, 0, 1, 1};
    fixture_input_value(f, BLOCK_PIN(f, ps, 23), blue, sizeof(blue)); /* Initial Color */
    const int32_t settings[2][2] = {{9, 0}, {12, interactors}}; /* no Variances; Manage Interactors */
    for (int i = 0; i < 2; i++) {
        engine_fixture_value_t *setting = &f->values[f->value_count++];
        setting->param = local_of(f, ps, (size_t)settings[i][0]);
        memcpy(setting->bytes, &settings[i][1], sizeof(int32_t));
        setting->size = sizeof(int32_t);
    }
    return ps;
}

TEST(engine_media, gravity_and_global_wind_push_the_particles)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t emitter = plain_entity(&f, "Emitter");
    nmo_object_id_t field = plain_entity(&f, "Field");
    ASSERT_TRUE(emitter != 0 && field != 0);
    f.owner_id = emitter; /* the particles' target */
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    const float gravity = -0.001f, wind = 0.002f;
    value_attribute(&f, field, "Particle Gravity", CKPGUID_FLOAT, &gravity, sizeof(gravity));
    value_attribute(&f, field, "Particle Global Wind : Force", CKPGUID_FLOAT, &wind, sizeof(wind));
    ASSERT_TRUE(still_particles(&f, emitter, 0x003) != 0); /* Gravity, Global Wind */
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 25.0f));

    /* emitted still, then pushed before it moves: down by gravity * weight * 25 ms, along the
       field's Z by wind * surface * 25 ms, and moved by that for 25 ms */
    const eng_particles_t *particles = eng_particles_state(f.engine);
    ASSERT_EQ(1u, (uint32_t)particles->emitters.count);
    ASSERT_TRUE(NMO_ARRAY_DATA(eng_emitter_t, &particles->emitters)[0].particles.count >= 1);
    const eng_particle_t *p = &NMO_ARRAY_DATA(eng_particle_t, &NMO_ARRAY_DATA(eng_emitter_t, &particles->emitters)[0].particles)[0];
    ASSERT_FLOAT_EQ(0.0f, p->dir[0], 1e-7f);
    ASSERT_FLOAT_EQ(-0.025f, p->dir[1], 1e-6f);
    ASSERT_FLOAT_EQ(0.05f, p->dir[2], 1e-6f);
    ASSERT_FLOAT_EQ(-0.625f, p->pos[1], 1e-5f);
    ASSERT_FLOAT_EQ(1.25f, p->pos[2], 1e-5f);
    fixture_end(&f);
}

TEST(engine_media, a_mutation_box_brings_size_and_color_to_its_own)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t emitter = plain_entity(&f, "Emitter");
    nmo_object_id_t box = plain_entity(&f, "Box");
    ASSERT_TRUE(emitter != 0 && box != 0);
    f.owner_id = emitter; /* the particles' target */
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    /* Size 2 at 0.01 a ms, red at 0.02 a ms (the structure's fields) */
    const float size = 2.0f, size_speed = 0.01f, red[4] = {1, 0, 0, 1}, color_speed = 0.02f;
    const nmo_object_id_t fields[4] = {
        value_parameter(&f, NMO_CID_PARAMETERLOCAL, CKPGUID_FLOAT, &size, sizeof(size)),
        value_parameter(&f, NMO_CID_PARAMETERLOCAL, CKPGUID_FLOAT, &size_speed, sizeof(size_speed)),
        value_parameter(&f, NMO_CID_PARAMETERLOCAL, CKPGUID_COLOR, red, sizeof(red)),
        value_parameter(&f, NMO_CID_PARAMETERLOCAL, CKPGUID_FLOAT, &color_speed, sizeof(color_speed))};
    const nmo_object_id_t structure[5] = {fields[0], fields[1], fields[2], fields[3], 0};
    value_attribute(&f, box, "Particle Mutation Box", CKPGUID_FLOOR, structure, sizeof(structure));
    ASSERT_TRUE(still_particles(&f, emitter, 0x080) != 0); /* Mutation Box */
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    const eng_vector_t low = {-10, -10, -10}, high = {10, 10, 10};
    eng_entity_set_user_box(f.engine, eng_entity_index(f.engine, box), &low, &high, true);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 25.0f));

    /* inside the box: size 1 a quarter of the way to 2, blue half way to red, their own
       evolutions stopped */
    const eng_particles_t *particles = eng_particles_state(f.engine);
    ASSERT_EQ(1u, (uint32_t)particles->emitters.count);
    ASSERT_TRUE(NMO_ARRAY_DATA(eng_emitter_t, &particles->emitters)[0].particles.count >= 1);
    const eng_particle_t *p = &NMO_ARRAY_DATA(eng_particle_t, &NMO_ARRAY_DATA(eng_emitter_t, &particles->emitters)[0].particles)[0];
    ASSERT_FLOAT_EQ(1.25f, p->size, 1e-5f);
    ASSERT_FLOAT_EQ(0.0f, p->dsize, 0.0f);
    ASSERT_FLOAT_EQ(0.5f, p->color[0], 1e-5f);
    ASSERT_FLOAT_EQ(0.5f, p->color[2], 1e-5f);
    ASSERT_FLOAT_EQ(1.0f, p->color[3], 1e-5f);
    fixture_end(&f);
}

/* A point particle system on `emitter` shooting one particle a frame along the emitter's Z at
   0.05 a ms, bounce 1, managing `deflectors` and no interactor. After fixture_begin_edit(). */
static nmo_object_id_t shot_particles(engine_fixture_t *f, int32_t deflectors)
{
    nmo_object_id_t ps = fixture_block(f, GUID_POINT_PARTICLES, "Particles");
    if (ps == 0) {
        return 0;
    }
    fixture_link(f, f->script_in, BLOCK_IN(f, ps, 0), 0);
    input_float(f, BLOCK_PIN(f, ps, 0), 0.0f);    /* Emission Delay */
    input_float(f, BLOCK_PIN(f, ps, 2), 0.0f);    /* Yaw Variance */
    input_float(f, BLOCK_PIN(f, ps, 3), 0.0f);    /* Pitch Variance */
    input_float(f, BLOCK_PIN(f, ps, 4), 0.05f);   /* Speed */
    input_float(f, BLOCK_PIN(f, ps, 8), 1000.0f); /* Lifespan */
    fixture_input_int(f, BLOCK_PIN(f, ps, 11), 1); /* Emission */
    input_float(f, BLOCK_PIN(f, ps, 17), 1.0f);   /* Bounce */
    const int32_t settings[3][2] = {{9, 0}, {10, deflectors}, {12, 0}};
    for (int i = 0; i < 3; i++) {
        engine_fixture_value_t *setting = &f->values[f->value_count++];
        setting->param = local_of(f, ps, (size_t)settings[i][0]);
        memcpy(setting->bytes, &settings[i][1], sizeof(int32_t));
        setting->size = sizeof(int32_t);
    }
    return ps;
}

/* A deflector attribute `name` on `object`: response, friction and density */
static void deflector_attribute(engine_fixture_t *f, nmo_object_id_t object, const char *name, float response,
                                float friction, float density)
{
    const float values[3] = {response, friction, density};
    nmo_object_id_t structure[3];
    for (int i = 0; i < 3; i++) {
        structure[i] = value_parameter(f, NMO_CID_PARAMETERLOCAL, CKPGUID_FLOAT, &values[i], sizeof(float));
    }
    value_attribute(f, object, name, CKPGUID_FLOOR, structure, sizeof(structure));
}

TEST(engine_media, an_infinite_plane_deflector_sends_the_particles_back)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t emitter = plain_entity(&f, "Emitter");
    nmo_object_id_t plane = plain_entity(&f, "Floor");
    ASSERT_TRUE(emitter != 0 && plane != 0);
    /* the emitter half a unit up, its Z pointing down */
    nmo_3dentity_state_t *state = (nmo_3dentity_state_t *)fixture_state(&f, emitter);
    const float down[16] = {1, 0, 0, 0, 0, 0, 1, 0, 0, -1, 0, 0, 0, 0.5f, 0, 1};
    memcpy(state->world_matrix, down, sizeof(down));
    f.owner_id = emitter;
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    deflector_attribute(&f, plane, "Particle Infinite Plane Deflector", 1.0f, 1.0f, 1.0f);
    ASSERT_TRUE(shot_particles(&f, 0x02 | 0x40) != 0); /* Infinite Plane, impacts */
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 25.0f));

    /* 1.25 down from 0.5 crosses the plane at the origin: sent back up as far, as fast */
    const eng_emitter_t *e = &NMO_ARRAY_DATA(eng_emitter_t, &eng_particles_state(f.engine)->emitters)[0];
    ASSERT_EQ(1u, (uint32_t)e->particles.count);
    const eng_particle_t *p = &NMO_ARRAY_DATA(eng_particle_t, &e->particles)[0];
    ASSERT_FLOAT_EQ(1.25f, p->pos[1], 1e-5f);
    ASSERT_FLOAT_EQ(0.05f, p->dir[1], 1e-6f);
    ASSERT_EQ(1u, (uint32_t)e->impacts.count);
    ASSERT_FLOAT_EQ(0.0f, NMO_ARRAY_DATA(nmo_engine_particle_impact_t, &e->impacts)[0].position[1], 1e-6f);
    ASSERT_FLOAT_EQ(1.0f, NMO_ARRAY_DATA(nmo_engine_particle_impact_t, &e->impacts)[0].direction[1], 1e-6f);
    ASSERT_EQ(plane, NMO_ARRAY_DATA(nmo_engine_particle_impact_t, &e->impacts)[0].object);
    fixture_end(&f);
}

TEST(engine_media, a_sphere_deflector_kills_the_particles_that_hit_it)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t emitter = plain_entity(&f, "Emitter");
    nmo_object_id_t sphere = plain_entity(&f, "Ball");
    ASSERT_TRUE(emitter != 0 && sphere != 0);
    ((nmo_3dentity_state_t *)fixture_state(&f, emitter))->world_matrix[14] = -2.0f; /* 2 back, facing it */
    f.owner_id = emitter;
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    deflector_attribute(&f, sphere, "Particle Sphere Deflector", 1.0f, 1.0f, 1.0f);
    ASSERT_TRUE(shot_particles(&f, 0x08 | 0x80) != 0); /* Sphere, die on impact */
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    const eng_vector_t low = {-1, -1, -1}, high = {1, 1, 1}; /* the ball's box, to meet the emitter's */
    eng_entity_set_user_box(f.engine, eng_entity_index(f.engine, sphere), &low, &high, true);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 25.0f));

    /* from z -2 to -0.75: through the unit sphere's surface at -1, so it dies */
    ASSERT_EQ(0u, (uint32_t)NMO_ARRAY_DATA(eng_emitter_t, &eng_particles_state(f.engine)->emitters)[0].particles.count);
    fixture_end(&f);
}

/* The index of the frame's particle draw of `object`; -1 for none */
static int particle_draw(const nmo_engine_frame_t *frame, nmo_object_id_t object)
{
    for (int32_t i = 0; i < frame->draw_count; i++) {
        if (frame->draws[i].kind == NMO_ENGINE_DRAW_TRIANGLES && frame->draws[i].object == object) {
            return i;
        }
    }
    return -1;
}

TEST(engine_media, particles_draw_where_their_render_last_emitter_sorts)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t nearer = plain_entity(&f, "Near");
    nmo_object_id_t farther = plain_entity(&f, "Far");
    ASSERT_TRUE(nearer != 0 && farther != 0);
    ((nmo_3dentity_state_t *)fixture_state(&f, nearer))->world_matrix[14] = 10.0f;
    ((nmo_3dentity_state_t *)fixture_state(&f, farther))->world_matrix[14] = 30.0f;
    /* a script with a particle system on each, the near one's first */
    f.owner_id = nearer;
    nmo_object_id_t near_in = 0, far_in = 0;
    nmo_object_id_t near_script = fixture_add_script(&f, "Near Script", &near_in);
    f.owner_id = farther;
    nmo_object_id_t far_script = fixture_add_script(&f, "Far Script", &far_in);
    fixture_begin_edit(&f);
    f.script_id = near_script, f.script_in = near_in;
    ASSERT_TRUE(still_particles(&f, nearer, 0) != 0);
    f.script_id = far_script, f.script_in = far_in;
    ASSERT_TRUE(still_particles(&f, farther, 0) != 0);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    /* each owner renders last from the start's new scene (CKM_BEHAVIORNEWSCENE) */
    const nmo_object_id_t owners[2] = {nearer, farther};
    for (int i = 0; i < 2; i++) {
        int32_t at = eng_entity_index(f.engine, owners[i]);
        ASSERT_TRUE((eng_entity_at(f.engine, at)->moveable_flags & VX_MOVEABLE_RENDERLAST) != 0);
        eng_show(f.engine, owners[i], 1);
    }
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 25.0f));
    ASSERT_EQ(2u, (uint32_t)eng_particles_state(f.engine)->emitters.count);
    ASSERT_EQ(nearer, NMO_ARRAY_DATA(eng_emitter_t, &eng_particles_state(f.engine)->emitters)[0].entity);

    /* each emitter's particles draw as its entity renders: among the transparent objects back to
       front, the far one's first (one pass over the emitters would draw the near one's first) */
    nmo_engine_frame_t frame;
    ASSERT_EQ(NMO_OK, nmo_engine_render_frame(f.engine, &frame));
    int near_draw = particle_draw(&frame, nearer), far_draw = particle_draw(&frame, farther);
    ASSERT_TRUE(near_draw >= 0 && far_draw >= 0);
    ASSERT_TRUE(far_draw < near_draw);

    /* a launch of the level scene warns the blocks again */
    int32_t near_at = eng_entity_index(f.engine, nearer);
    eng_entity_at(f.engine, near_at)->moveable_flags &= ~(uint32_t)VX_MOVEABLE_RENDERLAST;
    eng_launch_level_scene(f.engine, 3, 2); /* do nothing, no reset */
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 25.0f));
    ASSERT_TRUE((eng_entity_at(f.engine, near_at)->moveable_flags & VX_MOVEABLE_RENDERLAST) != 0);
    fixture_end(&f);
}

/* A particle system of `guid` on the script's owner at the origin, emitting 20 particles at
   0.001 a ms, no variances, no interactors or deflectors. After fixture_begin_edit(). */
static nmo_object_id_t shaped_particles(engine_fixture_t *f, nmo_guid_t guid)
{
    nmo_object_id_t ps = fixture_block(f, guid, "Particles");
    if (ps == 0) {
        return 0;
    }
    fixture_link(f, f->script_in, BLOCK_IN(f, ps, 0), 0);
    input_float(f, BLOCK_PIN(f, ps, 0), 0.0f);    /* Emission Delay */
    input_float(f, BLOCK_PIN(f, ps, 4), 0.001f);  /* Speed */
    input_float(f, BLOCK_PIN(f, ps, 8), 1000.0f); /* Lifespan */
    fixture_input_int(f, BLOCK_PIN(f, ps, 11), 20); /* Emission */
    const int32_t settings[3][2] = {{9, 0}, {10, 0}, {12, 0}};
    for (int i = 0; i < 3; i++) {
        engine_fixture_value_t *setting = &f->values[f->value_count++];
        setting->param = local_of(f, ps, (size_t)settings[i][0]);
        memcpy(setting->bytes, &settings[i][1], sizeof(int32_t));
        setting->size = sizeof(int32_t);
    }
    return ps;
}

TEST(engine_media, line_cubic_disc_and_cylinder_emitters_place_their_particles)
{
    const nmo_guid_t guids[4] = {NMO_GUID(0x1f1e7188, 0x0ec26d1f), NMO_GUID(0x3d7453f9, 0x1dba691f),
                                 NMO_GUID(0x3fb65480, 0x6ca450e2), NMO_GUID(0x67c90f47, 0x1480721e)};
    for (int shape = 0; shape < 4; shape++) {
        engine_fixture_t f;
        fixture_begin_document(&f);
        nmo_object_id_t emitter = plain_entity(&f, "Emitter");
        ASSERT_TRUE(emitter != 0);
        f.owner_id = emitter;
        f.script_id = fixture_add_script(&f, "Script", &f.script_in);
        fixture_begin_edit(&f);
        ASSERT_TRUE(shaped_particles(&f, guids[shape]) != 0);
        fixture_commit(&f, NULL);
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 25.0f));
        const eng_emitter_t *e = &NMO_ARRAY_DATA(eng_emitter_t, &eng_particles_state(f.engine)->emitters)[0];
        ASSERT_EQ(20u, (uint32_t)e->particles.count);
        for (size_t i = 0; i < e->particles.count; i++) {
            const eng_particle_t *p = &NMO_ARRAY_DATA(eng_particle_t, &e->particles)[i];
            /* where it came out: back by its 25 ms move */
            const float at[3] = {p->pos[0] - p->dir[0] * 25.0f, p->pos[1] - p->dir[1] * 25.0f,
                                 p->pos[2] - p->dir[2] * 25.0f};
            switch (shape) {
            case 0: /* the local X from -1 to 1 */
                ASSERT_TRUE(fabsf(at[0]) <= 1.0f);
                ASSERT_FLOAT_EQ(0.0f, at[1], 1e-6f);
                ASSERT_FLOAT_EQ(0.0f, at[2], 1e-6f);
                break;
            case 1: /* the -1..1 cube */
                ASSERT_TRUE(fabsf(at[0]) <= 1.0f && fabsf(at[1]) <= 1.0f && fabsf(at[2]) <= 1.0f);
                break;
            case 2: /* within the unit disc of XY */
                ASSERT_TRUE(at[0] * at[0] + at[1] * at[1] <= 1.0f + 1e-5f);
                ASSERT_FLOAT_EQ(0.0f, at[2], 1e-6f);
                break;
            default: /* on the unit tube about Z, going straight out */
                ASSERT_FLOAT_EQ(1.0f, at[0] * at[0] + at[1] * at[1], 1e-4f);
                ASSERT_TRUE(fabsf(at[2]) <= 1.0f);
                ASSERT_FLOAT_EQ(0.0f, p->dir[2], 1e-7f);
                ASSERT_FLOAT_EQ(0.0f, p->dir[0] * at[1] - p->dir[1] * at[0], 1e-6f);
                ASSERT_TRUE(p->dir[0] * at[0] + p->dir[1] * at[1] > 0.0f);
                break;
            }
        }
        fixture_end(&f);
    }
}

static void connect_impact_loop(engine_fixture_t *f, nmo_object_id_t block, nmo_object_id_t outputs[4])
{
    nmo_object_id_t input = 0, output = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_io(f->tx, block, NMO_SCRIPT_EDIT_IO_INPUT, "Impacts Loop In", &input));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_io(f->tx, block, NMO_SCRIPT_EDIT_IO_OUTPUT, "Impacts Loop Out", &output));
    fixture_link(f, output, input, 0);
    const nmo_guid_t types[] = {CKPGUID_VECTOR, CKPGUID_VECTOR, CKPGUID_3DENTITY, CKPGUID_2DVECTOR};
    const char *const names[] = {"Position", "Normal", "Object", "UV"};
    for (size_t i = 0; i < 4; i++) {
        ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f->tx, block, NMO_SCRIPT_EDIT_PARAM_OUT,
            types[i], names[i], &outputs[i]));
    }
}

static uint64_t hash_particle_bytes(uint64_t hash, const void *data, size_t size)
{
    const uint8_t *bytes = data;
    for (size_t i = 0; i < size; i++) {
        hash = (hash ^ bytes[i]) * UINT64_C(1099511628211);
    }
    return hash;
}

static void observe_particle_frame(engine_fixture_t *f, nmo_object_id_t source, nmo_object_id_t trail,
                                   const nmo_object_id_t outputs[4], uint64_t *fingerprint)
{
    const eng_particles_t *state = eng_particles_state(f->engine);
    ASSERT_NOT_NULL(state);
    ASSERT_EQ(2u, state->emitters.count);
    const eng_emitter_t *shot = &NMO_ARRAY_DATA(eng_emitter_t, &state->emitters)[0];
    const eng_emitter_t *time_point = &NMO_ARRAY_DATA(eng_emitter_t, &state->emitters)[1];
    ASSERT_EQ(source, shot->entity);
    ASSERT_EQ(trail, time_point->entity);
    ASSERT_TRUE(shot->impacts.count > 0);
    ASSERT_EQ(shot->impacts.count, shot->current_impact);
    ASSERT_TRUE(time_point->trail_started && time_point->particles.count > 0);

    /* The zero-delay loop publishes all impacts and ends with the last record. */
    const nmo_engine_particle_impact_t *last = &NMO_ARRAY_DATA(nmo_engine_particle_impact_t, &shot->impacts)[shot->impacts.count - 1];
    nmo_engine_particle_impact_t published = {0};
    read_value(f, outputs[0], published.position, sizeof(published.position));
    read_value(f, outputs[1], published.direction, sizeof(published.direction));
    read_value(f, outputs[2], &published.object, sizeof(published.object));
    read_value(f, outputs[3], published.uv, sizeof(published.uv));
    ASSERT_MEM_EQ(last->position, published.position, sizeof(published.position));
    ASSERT_MEM_EQ(last->direction, published.direction, sizeof(published.direction));
    ASSERT_EQ(last->object, published.object);
    ASSERT_MEM_EQ(last->uv, published.uv, sizeof(published.uv));

    nmo_engine_frame_t frame;
    ASSERT_EQ(NMO_OK, nmo_engine_render_frame(f->engine, &frame));
    int far_draw = particle_draw(&frame, trail), near_draw = particle_draw(&frame, source);
    ASSERT_TRUE(far_draw >= 0 && near_draw > far_draw);
    uint64_t hash = UINT64_C(14695981039346656037);
    for (size_t i = 0; i < state->emitters.count; i++) {
        const eng_emitter_t *e = &NMO_ARRAY_DATA(eng_emitter_t, &state->emitters)[i];
        hash = hash_particle_bytes(hash, &e->random, sizeof(e->random));
        hash = hash_particle_bytes(hash, &e->trail_time, sizeof(e->trail_time));
        hash = hash_particle_bytes(hash, e->trail_pos, sizeof(e->trail_pos));
        hash = hash_particle_bytes(hash, e->particles.data, e->particles.count * sizeof(eng_particle_t));
        hash = hash_particle_bytes(hash, e->impacts.data, e->impacts.count * sizeof(nmo_engine_particle_impact_t));
    }
    const int draws[] = {far_draw, near_draw};
    for (size_t i = 0; i < sizeof(draws) / sizeof(draws[0]); i++) {
        const nmo_engine_draw_t *draw = &frame.draws[draws[i]];
        hash = hash_particle_bytes(hash, &draw->object, sizeof(draw->object));
        hash = hash_particle_bytes(hash, &draw->vertex_count, sizeof(draw->vertex_count));
        hash = hash_particle_bytes(hash, &frame.vertices[draw->first_vertex],
            (size_t)draw->vertex_count * sizeof(frame.vertices[0]));
    }
    *fingerprint = hash;
}

static void replay_particle_step(engine_fixture_t *f, nmo_object_id_t source, nmo_object_id_t trail,
    const nmo_object_id_t outputs[4], float x, float delta, uint64_t *fingerprint)
{
    const float world[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, x, 0, 30, 1};
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f->engine, trail, world, false));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f->engine, delta));
    observe_particle_frame(f, source, trail, outputs, fingerprint);
}

TEST(engine_media, particle_checkpoint_replays_random_impacts_and_timed_trails)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 8u * 1024u * 1024u;
#endif
    nmo_object_id_t source = plain_entity(&f, "Nozzle");
    nmo_object_id_t trail = plain_entity(&f, "Trail");
    nmo_object_id_t floor = plain_entity(&f, "Floor");
    ASSERT_TRUE(source != 0 && trail != 0 && floor != 0);
    const float down[16] = {1, 0, 0, 0, 0, 0, 1, 0, 0, -1, 0, 0, 0, 0.5f, 10, 1};
    nmo_3dentity_state_t *source_state = fixture_state(&f, source);
    memcpy(source_state->world_matrix, down, sizeof(down));
    nmo_3dentity_state_t *trail_state = fixture_state(&f, trail);
    trail_state->world_matrix[14] = 30.0f;
    nmo_object_id_t source_in = 0, trail_in = 0;
    f.owner_id = source;
    nmo_object_id_t source_script = fixture_add_script(&f, "Shot Script", &source_in);
    f.owner_id = trail;
    nmo_object_id_t trail_script = fixture_add_script(&f, "Trail Script", &trail_in);
    ASSERT_TRUE(source_script != 0 && trail_script != 0);
    fixture_begin_edit(&f);
    deflector_attribute(&f, floor, "Particle Infinite Plane Deflector", 1.0f, 1.0f, 1.0f);
    f.script_id = source_script;
    f.script_in = source_in;
    nmo_object_id_t shot = shot_particles(&f, 0x02 | 0x40);
    ASSERT_TRUE(shot != 0);
    fixture_input_int(&f, BLOCK_PIN(&f, shot, 11), 3);
    input_float(&f, BLOCK_PIN(&f, shot, 5), 0.01f);
    nmo_object_id_t variances = local_of(&f, shot, 9);
    nmo_object_id_t outputs[4] = {0};
    connect_impact_loop(&f, shot, outputs);
    f.script_id = trail_script;
    f.script_in = trail_in;
    nmo_object_id_t time_point = shaped_particles(&f, GUID_TIME_POINT_PARTICLES);
    ASSERT_TRUE(time_point != 0);
    input_float(&f, BLOCK_PIN(&f, time_point, 0), 40.0f);
    nmo_engine_options_t options = nmo_engine_options_default();
    options.random_seed = 73;
    fixture_commit(&f, &options);
    const int32_t vary_speed = 1;
    ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, variances, &vary_speed, sizeof(vary_speed)));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 25.0f));

#ifdef NMO_HAS_CHECKPOINTS
    nmo_region_image_t *image = nmo_region_image_create(f.engine->runtime_region);
    ASSERT_NOT_NULL(image);
#endif
    uint64_t first = 0, second = 0;
    replay_particle_step(&f, source, trail, outputs, 1.0f, 25.0f, &first);
    replay_particle_step(&f, source, trail, outputs, 2.0f, 35.0f, &second);
    ASSERT_TRUE(first != 0 && second != 0 && first != second);
#ifdef NMO_HAS_CHECKPOINTS
    ASSERT_EQ(NMO_OK, nmo_memory_region_restore(f.engine->runtime_region, image));
    uint64_t other = 0;
    replay_particle_step(&f, source, trail, outputs, -2.0f, 65.0f, &other);
    ASSERT_TRUE(other != 0 && other != first);
    ASSERT_EQ(NMO_OK, nmo_memory_region_restore(f.engine->runtime_region, image));
    uint64_t replayed = 0;
    replay_particle_step(&f, source, trail, outputs, 1.0f, 25.0f, &replayed);
    ASSERT_EQ(first, replayed);
    replay_particle_step(&f, source, trail, outputs, 2.0f, 35.0f, &replayed);
    ASSERT_EQ(second, replayed);
    nmo_region_image_destroy(image);
#endif
    fixture_end(&f);
}

bool abi3_reads_wave_and_instance(nmo_engine_t *engine, nmo_object_id_t sound);

TEST(engine_media, voices_follow_the_sound_settings_and_instances)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t sound = create_sound(&f, 1000);
    ASSERT_TRUE(sound != 0);
    nmo_wavesound_state_t *state = (nmo_wavesound_state_t *)fixture_state(&f, sound);
    ASSERT_NOT_NULL(state);
    state->base.file_name = (char *)"hit.wav";
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t volume = fixture_block(&f, GUID_VOLUME_CONTROL, "Volume");
    nmo_object_id_t first = fixture_block(&f, GUID_PLAY_SOUND_INSTANCE, "First");
    nmo_object_id_t second = fixture_block(&f, GUID_PLAY_SOUND_INSTANCE, "Second");
    nmo_object_id_t player = fixture_block(&f, GUID_WAVE_PLAYER, "Player");
    nmo_object_id_t setup = fixture_block(&f, GUID_SOUND_MANAGER_SETUP, "Change source tone after instance creation");
    ASSERT_TRUE(setup != 0);
    input_float(&f, BLOCK_PIN(&f, setup, 2), 0.75f);
    input_float(&f, BLOCK_PIN(&f, setup, 3), 1.0f);
    nmo_object_id_t blocks[4] = {volume, first, second, player};
    for (int i = 0; i < 4; i++) {
        ASSERT_TRUE(blocks[i] != 0 && fixture_target(&f, blocks[i]) != 0);
        fixture_input_int(&f, fixture_target(&f, blocks[i]), (int32_t)sound);
    }
    fixture_link(&f, f.script_in, BLOCK_IN(&f, volume, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, volume, 0), BLOCK_IN(&f, first, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, first, 0), BLOCK_IN(&f, second, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, second, 0), BLOCK_IN(&f, setup, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, setup, 0), BLOCK_IN(&f, player, 0), 0);
    input_float(&f, BLOCK_PIN(&f, volume, 0), 0.5f);
    for (int i = 1; i <= 2; i++) {
        input_float(&f, BLOCK_PIN(&f, blocks[i], 4), 50.0f); /* Min Delay */
        input_float(&f, BLOCK_PIN(&f, blocks[i], 5), 0.8f);  /* Volume */
    }
    input_float(&f, BLOCK_PIN(&f, player, 0), 100.0f); /* Fade In */
    fixture_commit(&f, NULL);

    size_t count = 0;
    float sentinel = 0;
    const float *tones = &sentinel;
    nmo_engine_voices_with_tones(f.engine, &count, &tones);
    ASSERT_EQ(0u, count);
    ASSERT_NULL(tones);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 25.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 25.0f));
    ASSERT_TRUE(abi3_reads_wave_and_instance(f.engine, sound));
    const nmo_engine_voice_t *voices = nmo_engine_voices_with_tones(f.engine, &count, &tones);
    /* The sound, and one instance: the second came within the first's Min Delay */
    ASSERT_EQ(2u, count);
    ASSERT_EQ(sound, voices[0].sound);
    ASSERT_STR_EQ("hit.wav", voices[0].file);
    ASSERT_FLOAT_EQ(25.0f, voices[0].position, 0.001f);
    ASSERT_FLOAT_EQ(0.5f * 0.25f, voices[0].gain, 0.0001f); /* a quarter into the fade in */
    ASSERT_EQ(sound, voices[1].sound);
    ASSERT_TRUE(voices[1].key != voices[0].key);
    ASSERT_FLOAT_EQ(0.8f, voices[1].gain, 0.0001f);
    ASSERT_NOT_NULL(tones);
    ASSERT_FLOAT_EQ(0.75f, tones[0], 0.0f);
    ASSERT_FLOAT_EQ(1.0f, tones[1], 0.0f); /* instance kept its tone from creation */
    fixture_end(&f);
}

TEST(engine_media, playing_sounds_get_a_velocity_from_their_moves)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t sound = create_sound(&f, 1000);
    ASSERT_TRUE(sound != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t place = fixture_block(&f, GUID_POSITION_SOUND, "Place");
    nmo_object_id_t player = fixture_block(&f, GUID_WAVE_PLAYER, "Player");
    nmo_object_id_t blocks[2] = {place, player};
    for (int i = 0; i < 2; i++) {
        ASSERT_TRUE(blocks[i] != 0 && fixture_target(&f, blocks[i]) != 0);
        fixture_input_int(&f, fixture_target(&f, blocks[i]), (int32_t)sound);
    }
    fixture_link(&f, f.script_in, BLOCK_IN(&f, place, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, place, 0), BLOCK_IN(&f, player, 0), 0);
    const float position[3] = {5.0f, 0.0f, 0.0f};
    fixture_input_value(&f, BLOCK_PIN(&f, place, 1), position, sizeof(position));
    fixture_commit(&f, NULL);
    /* A point sound: the sound manager leaves background sounds where they are */
    ASSERT_NOT_NULL(eng_sound(f.engine, sound));
    nmo_engine_sound_set_type(f.engine, sound, CK_WAVESOUND_POINT);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    /* From the origin to (5, 0, 0) in 20 ms. */
    const eng_sound_t *state = eng_sound(f.engine, sound);
    ASSERT_NOT_NULL(state);
    ASSERT_FLOAT_EQ(250.0f, state->velocity[0], 0.0001f);
    ASSERT_FLOAT_EQ(0.0f, state->velocity[1], 0.0f);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_FLOAT_EQ(0.0f, eng_sound(f.engine, sound)->velocity[0], 0.0f);
    fixture_end(&f);
}

/* The files the engine loads, from the scratch directory */
static const char *resolve_scratch(void *user_data, const char *name)
{
    static char path[512];
    (void)user_data;
    int length = snprintf(path, sizeof(path), "%s/%s", NMO_TEST_SCRATCH_DIR, name);
    return length > 0 && (size_t)length < sizeof(path) ? path : NULL;
}

/* The start of an AVI file: its RIFF header and main header, with `frames` frames */
/* A mono 8-bit WAV of `seconds` of a `tone` Hz sine at 8000 samples a second */
static void write_tone(const char *name, double tone, uint32_t samples)
{
    uint8_t header[44] = {0};
    const uint32_t riff = 36u + samples, format = 16u, rate = 8000u;
    const uint16_t pcm = 1u, channels = 1u, align = 1u, bits = 8u;
    memcpy(header, "RIFF", 4);
    memcpy(header + 4, &riff, 4);
    memcpy(header + 8, "WAVEfmt ", 8);
    memcpy(header + 16, &format, 4);
    memcpy(header + 20, &pcm, 2);
    memcpy(header + 22, &channels, 2);
    memcpy(header + 24, &rate, 4);
    memcpy(header + 28, &rate, 4);
    memcpy(header + 32, &align, 2);
    memcpy(header + 34, &bits, 2);
    memcpy(header + 36, "data", 4);
    memcpy(header + 40, &samples, 4);
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", NMO_TEST_SCRATCH_DIR, name);
    FILE *out = fopen(path, "wb");
    ASSERT_NOT_NULL(out);
    ASSERT_EQ(sizeof(header), fwrite(header, 1, sizeof(header), out));
    for (uint32_t i = 0; i < samples; i++) {
        const uint8_t value = (uint8_t)(128.0 + 100.0 * sin(2.0 * 3.14159265358979 * tone * i / rate));
        fputc(value, out);
    }
    fclose(out);
}

TEST(engine_media, get_sound_spectrum_finds_the_tone_band)
{
    write_tone("tone.wav", 1000.0, 8000u);
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t sound = create_sound(&f, 1000);
    nmo_object_id_t empty_sound = create_sound(&f, 1000);
    ASSERT_TRUE(sound != 0 && empty_sound != 0);
    nmo_wavesound_state_t *state = (nmo_wavesound_state_t *)fixture_state(&f, sound);
    ASSERT_NOT_NULL(state);
    state->base.file_name = (char *)"tone.wav";
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t tone_block = fixture_block(&f, GUID_GET_SOUND_SPECTRUM, "Near");
    nmo_object_id_t other_block = fixture_block(&f, GUID_GET_SOUND_SPECTRUM, "Far");
    nmo_object_id_t blocks[2] = {tone_block, other_block};
    const int32_t ranges[2][2] = {{900, 1100}, {3000, 3500}};
    for (int i = 0; i < 2; i++) {
        ASSERT_TRUE(blocks[i] != 0 && fixture_target(&f, blocks[i]) != 0);
        fixture_input_int(&f, fixture_target(&f, blocks[i]), (int32_t)sound);
        fixture_input_int(&f, BLOCK_PIN(&f, blocks[i], 0), ranges[i][0]);
        fixture_input_int(&f, BLOCK_PIN(&f, blocks[i], 1), ranges[i][1]);
    }
    fixture_link(&f, f.script_in, BLOCK_IN(&f, tone_block, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, tone_block, 0), BLOCK_IN(&f, other_block, 0), 0);
    fixture_commit(&f, NULL);
    nmo_engine_set_file_resolver(f.engine, resolve_scratch, NULL);
    nmo_engine_sound_pcm_view_t pcm = {0};
    ASSERT_TRUE(nmo_engine_sound_pcm(f.engine, sound, &pcm));
    ASSERT_NOT_NULL(pcm.data);
    ASSERT_EQ(8000u, pcm.size);
    ASSERT_EQ(8000u, pcm.sample_rate);
    ASSERT_EQ(8000u, pcm.bytes_per_second);
    ASSERT_EQ(1u, pcm.channels);
    ASSERT_EQ(8u, pcm.bits_per_sample);
    ASSERT_EQ(1u, pcm.block_align);
    ASSERT_FLOAT_EQ(0.0f, pcm.position_ms, 0.0f);
    pcm = (nmo_engine_sound_pcm_view_t){.data = (const uint8_t *)1, .size = 1u};
    ASSERT_TRUE(nmo_engine_sound_pcm(f.engine, empty_sound, &pcm));
    ASSERT_NULL(pcm.data);
    ASSERT_EQ(0u, pcm.size);
    ASSERT_FALSE(nmo_engine_sound_pcm(f.engine, f.owner_id, &pcm));
    /* The Band Count setting's 128 */
    const int32_t band_count = 128;
    for (int i = 0; i < 2; i++) {
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, local_of(&f, blocks[i], 0), &band_count,
                                                     sizeof(band_count)));
    }

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    float tone_level = -1.0f, other_level = -1.0f;
    read_value(&f, BLOCK_POUT(&f, tone_block, 0), &tone_level, sizeof(tone_level));
    read_value(&f, BLOCK_POUT(&f, other_block, 0), &other_level, sizeof(other_level));
    /* Levels of 0 to 1: the tone's bands stand well above the others */
    ASSERT_TRUE(tone_level > 0.0f && tone_level <= 1.0f);
    ASSERT_TRUE(other_level >= 0.0f);
    ASSERT_TRUE(tone_level > other_level + 0.2f);
    fixture_end(&f);
}

TEST(engine_media, midi_blocks_read_the_input_port)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t read = fixture_block(&f, GUID_READ_MIDI, "Read");
    nmo_object_id_t event = fixture_block(&f, GUID_MIDI_EVENT, "Event");
    nmo_object_id_t pressed = fixture_block(&f, GUID_NOP, "Pressed");
    nmo_object_id_t released = fixture_block(&f, GUID_NOP, "Released");
    nmo_object_id_t chord = fixture_block(&f, GUID_NOP, "Chord");
    ASSERT_TRUE(read != 0 && event != 0 && pressed != 0 && released != 0 && chord != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, read, 0), 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, event, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, read, 0), BLOCK_IN(&f, pressed, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, read, 1), BLOCK_IN(&f, released, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, event, 0), BLOCK_IN(&f, chord, 0), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, read, 0), 2);  /* Channel */
    fixture_input_int(&f, BLOCK_PIN(&f, event, 0), 2);
    fixture_input_int(&f, BLOCK_PIN(&f, event, 1), 60); /* Note 1 */
    fixture_commit(&f, NULL);
    nmo_engine_set_midi_input_devices(f.engine, 1);
    /* No port before the start; then the default one, a MIDI block being there */
    ASSERT_EQ(-1, nmo_engine_midi_input_port(f.engine));
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_midi_input(f.engine, 0x00643C92u, 0));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(0, nmo_engine_midi_input_port(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(0u, runs(&f, pressed));

    /* Note On 60 at velocity 100 on channel 2: the next frame sees it */
    ASSERT_EQ(NMO_OK, nmo_engine_midi_input(f.engine, 0x00643C92u, 1000));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, pressed));
    ASSERT_EQ(1u, runs(&f, chord));
    int32_t value = 0;
    read_value(&f, BLOCK_POUT(&f, read, 0), &value, sizeof(value));
    ASSERT_EQ(60, value);
    read_value(&f, BLOCK_POUT(&f, read, 1), &value, sizeof(value));
    ASSERT_EQ(100, value);
    /* Held: no message, nothing new */
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, pressed));
    ASSERT_EQ(1u, runs(&f, chord));
    /* Note Off */
    ASSERT_EQ(NMO_OK, nmo_engine_midi_input(f.engine, 0x00003C82u, 1040));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, released));
    fixture_end(&f);
}

typedef struct midi_port_observation {
    const nmo_engine_t *engine;
    nmo_object_id_t request;
    int32_t port_during_request;
} midi_port_observation_t;

static void observe_midi_port_request(const nmo_engine_event_t *event, void *data)
{
    midi_port_observation_t *observation = data;
    if (event->kind == NMO_ENGINE_EVENT_EXECUTE && event->behavior_id == observation->request) {
        observation->port_during_request = nmo_engine_midi_input_port(observation->engine);
    }
}

TEST(engine_media, midi_switch_uses_ordered_messages_before_the_requested_port_opens)
{
    engine_fixture_t f;
    fixture_begin(&f);
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 1024u * 1024u;
#endif
    nmo_object_id_t read = fixture_block(&f, GUID_READ_MIDI, "Read");
    nmo_object_id_t select = fixture_block(&f, GUID_SWITCH_ON_MIDI, "Switch");
    nmo_object_id_t request = fixture_block(&f, GUID_SET_MIDI_INPUT_PORT, "Set Port");
    ASSERT_TRUE(read != 0 && select != 0 && request != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, read, 0), 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, select, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, select, 0), BLOCK_IN(&f, request, 0), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, read, 0), 2);
    fixture_input_int(&f, BLOCK_PIN(&f, select, 0), 2);
    fixture_input_int(&f, BLOCK_PIN(&f, select, 1), 60);
    fixture_input_int(&f, BLOCK_PIN(&f, request, 0), 1);
    fixture_commit(&f, NULL);

    midi_port_observation_t observation = {.engine = f.engine, .request = request};
    nmo_engine_set_trace(f.engine, observe_midi_port_request, &observation);
    nmo_engine_set_midi_input_devices(f.engine, 2);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(0, nmo_engine_midi_input_port(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_midi_input(f.engine, 0x00213c92u, 100));
    ASSERT_EQ(NMO_OK, nmo_engine_midi_input(f.engine, 0x005b3c92u, 101));
    ASSERT_EQ(NMO_OK, nmo_engine_midi_input(f.engine, 0x007f3c93u, 102));

    unsigned passes = 1;
#ifdef NMO_HAS_CHECKPOINTS
    nmo_region_image_t *pending = nmo_region_image_create(f.engine->runtime_region);
    ASSERT_NOT_NULL(pending);
    passes = 2;
#endif
    for (unsigned pass = 0; pass < passes; ++pass) {
#ifdef NMO_HAS_CHECKPOINTS
        if (pass != 0) ASSERT_EQ(NMO_OK, nmo_memory_region_restore(f.engine->runtime_region, pending));
#endif
        observation.port_during_request = -1;
        ASSERT_EQ(0, nmo_engine_midi_input_port(f.engine));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(0, observation.port_during_request);
        ASSERT_EQ(1, nmo_engine_midi_input_port(f.engine));
        ASSERT_EQ(1u, runs(&f, request));
        int32_t velocity = 0;
        read_value(&f, BLOCK_POUT(&f, read, 1), &velocity, sizeof(velocity));
        ASSERT_EQ(33, velocity);
        read_value(&f, BLOCK_POUT(&f, select, 1), &velocity, sizeof(velocity));
        ASSERT_EQ(91, velocity);
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
        ASSERT_EQ(1u, runs(&f, request));
    }
#ifdef NMO_HAS_CHECKPOINTS
    nmo_region_image_destroy(pending);
#endif
    fixture_end(&f);
}

#ifdef NMO_HAS_CHECKPOINTS
TEST(engine_media, rewinding_restores_midi_queues_notes_and_playback)
{
    const char *path = NMO_TEST_SCRATCH_FILE("checkpoint_song.mid");
    FILE *out = fopen(path, "wb");
    ASSERT_NOT_NULL(out);
    ASSERT_TRUE(fputs("MThd", out) >= 0);
    ASSERT_EQ(0, fclose(out));
    engine_fixture_t f;
    fixture_begin_document(&f);
    f.region_capacity = 1024u * 1024u;
    nmo_object_id_t song = fixture_create(&f, NMO_CID_MIDISOUND, "Song");
    nmo_midisound_state_t *state = fixture_state(&f, song);
    ASSERT_NOT_NULL(state);
    state->base.file_name = (char *)"checkpoint_song.mid";
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit(&f, NULL);
    nmo_engine_set_file_resolver(f.engine, resolve_scratch, NULL);
    nmo_engine_set_midi_input_devices(f.engine, 1);
    eng_midi_add_block_ref(f.engine);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_midi_input(f.engine, 0x00643c92, 100));
    eng_midi_sound_t *sound = eng_midi_sound(f.engine, song);
    ASSERT_NOT_NULL(sound);
    eng_midi_sound_play(sound);
    nmo_region_image_t *root = nmo_region_image_create(f.engine->runtime_region);
    ASSERT_NOT_NULL(root);
    for (unsigned pass = 0; pass < 2; ++pass) {
        ASSERT_TRUE(eng_midi_note_active(f.engine, 60, 2));
        eng_managers_after_pre_process(f.engine);
        size_t count = 0;
        const eng_midi_message_t *messages = eng_midi_messages(f.engine, &count);
        ASSERT_EQ(1u, count);
        ASSERT_EQ(100u, messages[0].time);
        ASSERT_EQ(60u, messages[0].note);
        for (unsigned j = 0; j < 100; ++j) {
            ASSERT_EQ(NMO_OK, nmo_engine_midi_input(f.engine, 0x00003c82, 200 + j));
        }
        eng_managers_after_pre_process(f.engine);
        messages = eng_midi_messages(f.engine, &count);
        ASSERT_EQ(100u, count);
        ASSERT_EQ(299u, messages[99].time);
        ASSERT_FALSE(eng_midi_note_active(f.engine, 60, 2));
        eng_midi_sound_pause(sound);
        const nmo_engine_midi_voice_t *voices = nmo_engine_midi_voices(f.engine, &count);
        ASSERT_EQ(1u, count);
        ASSERT_TRUE(voices[0].paused);
        ASSERT_EQ(NMO_OK, nmo_memory_region_restore(f.engine->runtime_region, root));
        ASSERT_EQ(ENG_MIDI_PLAYING, sound->state);
        ASSERT_STR_EQ("checkpoint_song.mid", sound->file);
    }
    nmo_region_image_destroy(root);
    fixture_end(&f);
    ASSERT_EQ(0, remove(path));
}
#endif

TEST(engine_media, midi_player_follows_midisound_states)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", NMO_TEST_SCRATCH_DIR, "song.mid");
    FILE *song = fopen(path, "wb");
    ASSERT_NOT_NULL(song);
    fputs("MThd", song);
    fclose(song);
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t sound = fixture_create(&f, NMO_CID_MIDISOUND, "Song");
    nmo_midisound_state_t *state = (nmo_midisound_state_t *)fixture_state(&f, sound);
    ASSERT_NOT_NULL(state);
    state->base.file_name = (char *)"song.mid";
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t player = fixture_block(&f, GUID_MIDI_PLAYER, "Player");
    ASSERT_TRUE(player != 0 && fixture_target(&f, player) != 0);
    fixture_input_int(&f, fixture_target(&f, player), (int32_t)sound);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, player, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, player, 0), BLOCK_IN(&f, player, 2), 2);
    fixture_link(&f, BLOCK_OUT(&f, player, 0), BLOCK_IN(&f, player, 2), 4);
    fixture_link(&f, BLOCK_OUT(&f, player, 0), BLOCK_IN(&f, player, 1), 5);
    fixture_commit(&f, NULL);
    nmo_engine_set_file_resolver(f.engine, resolve_scratch, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    size_t count = 0;
    const nmo_engine_midi_voice_t *voices = nmo_engine_midi_voices(f.engine, &count);
    ASSERT_EQ(1u, count);
    ASSERT_EQ(sound, voices[0].sound);
    ASSERT_STR_EQ("song.mid", voices[0].file);
    ASSERT_FLOAT_EQ(20.0f, voices[0].position, 0.0f);
    ASSERT_FALSE(voices[0].paused);
    const uint32_t start = voices[0].start;
    ASSERT_EQ(NMO_OK, nmo_engine_pause(f.engine));
    voices = nmo_engine_midi_voices(f.engine, &count);
    ASSERT_EQ(1u, count);
    ASSERT_TRUE(voices[0].paused);
    ASSERT_EQ(NMO_OK, nmo_engine_play(f.engine));
    voices = nmo_engine_midi_voices(f.engine, &count);
    ASSERT_EQ(1u, count);
    ASSERT_FALSE(voices[0].paused);
    ASSERT_EQ(start, voices[0].start);

    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    voices = nmo_engine_midi_voices(f.engine, &count);
    ASSERT_EQ(1u, count);
    ASSERT_TRUE(voices[0].paused);
    ASSERT_FLOAT_EQ(40.0f, voices[0].position, 0.0f);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    voices = nmo_engine_midi_voices(f.engine, &count);
    ASSERT_EQ(1u, count);
    ASSERT_FALSE(voices[0].paused);
    ASSERT_FLOAT_EQ(40.0f, voices[0].position, 0.0f);
    ASSERT_EQ(start, voices[0].start);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    nmo_engine_midi_voices(f.engine, &count);
    ASSERT_EQ(0u, count);
    fixture_end(&f);
}

typedef struct midi_resolver_observation {
    nmo_engine_t *engine;
    nmo_object_id_t other_sounds[32];
    size_t prepared;
} midi_resolver_observation_t;

static const char *resolve_midi_with_other_sounds(void *data, const char *name)
{
    midi_resolver_observation_t *observation = data;
    observation->prepared = 0;
    for (size_t i = 0; i < sizeof(observation->other_sounds) / sizeof(observation->other_sounds[0]); ++i) {
        if (nmo_engine_midi_sound_control(observation->engine, observation->other_sounds[i],
                                          NMO_ENGINE_MIDI_PREPARE)) {
            ++observation->prepared;
        }
    }
    return resolve_scratch(NULL, name);
}

TEST(engine_media, midi_file_resolver_can_prepare_other_sounds)
{
    const char *path = NMO_TEST_SCRATCH_FILE("resolver_song.mid");
    FILE *file = fopen(path, "wb");
    ASSERT_NOT_NULL(file);
    ASSERT_TRUE(fputs("MThd", file) >= 0);
    ASSERT_EQ(0, fclose(file));

    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t sound = fixture_create(&f, NMO_CID_MIDISOUND, "Song");
    nmo_midisound_state_t *state = fixture_state(&f, sound);
    ASSERT_NOT_NULL(state);
    state->base.file_name = (char *)"resolver_song.mid";
    midi_resolver_observation_t observation = {0};
    const size_t count = sizeof(observation.other_sounds) / sizeof(observation.other_sounds[0]);
    for (size_t i = 0; i < count; ++i) {
        observation.other_sounds[i] = fixture_create(&f, NMO_CID_MIDISOUND, "Other Sound");
        ASSERT_TRUE(observation.other_sounds[i] != 0);
    }
    fixture_commit(&f, NULL);
    observation.engine = f.engine;
    nmo_engine_set_file_resolver(f.engine, resolve_midi_with_other_sounds, &observation);
    ASSERT_TRUE(nmo_engine_midi_sound_control(f.engine, sound, NMO_ENGINE_MIDI_PLAY));
    ASSERT_EQ(count, observation.prepared);
    size_t voices_count = 0;
    const nmo_engine_midi_voice_t *voices = nmo_engine_midi_voices(f.engine, &voices_count);
    ASSERT_EQ(1u, voices_count);
    ASSERT_EQ(sound, voices[0].sound);
    ASSERT_STR_EQ("resolver_song.mid", voices[0].file);
    fixture_end(&f);
    ASSERT_EQ(0, remove(path));
}

static void write_movie(const char *name, uint32_t frames)
{
    uint8_t avi[32 + 56] = {0};
    memcpy(avi, "RIFF", 4);
    memcpy(avi + 8, "AVI LIST", 8);
    memcpy(avi + 20, "hdrlavih", 8);
    const uint32_t header_size = 56u, usec_per_frame = 40000u;
    memcpy(avi + 28, &header_size, 4);
    memcpy(avi + 32, &usec_per_frame, 4);
    memcpy(avi + 32 + 16, &frames, 4);
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", NMO_TEST_SCRATCH_DIR, name);
    FILE *out = fopen(path, "wb");
    ASSERT_NOT_NULL(out);
    ASSERT_EQ(sizeof(avi), fwrite(avi, 1, sizeof(avi), out));
    fclose(out);
}

TEST(engine_media, movie_player_shows_the_movie_frames_over_its_duration)
{
    write_movie("movie.avi", 10u);
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t texture = fixture_create(&f, NMO_CID_TEXTURE, "Screen");
    ASSERT_TRUE(texture != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t missing = fixture_block(&f, GUID_MOVIE_LOAD, "Missing");
    nmo_object_id_t load = fixture_block(&f, GUID_MOVIE_LOAD, "Load");
    nmo_object_id_t player = fixture_block(&f, GUID_MOVIE_PLAYER, "Player");
    nmo_object_id_t played = fixture_block(&f, GUID_NOP, "Played");
    ASSERT_TRUE(missing != 0 && load != 0 && player != 0 && played != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, missing, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, missing, 1), BLOCK_IN(&f, load, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, load, 0), BLOCK_IN(&f, player, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, player, 1), BLOCK_IN(&f, played, 0), 0);
    nmo_object_id_t blocks[3] = {missing, load, player};
    for (int i = 0; i < 3; i++) {
        ASSERT_TRUE(fixture_target(&f, blocks[i]) != 0);
        fixture_input_int(&f, fixture_target(&f, blocks[i]), (int32_t)texture);
    }
    fixture_input_value(&f, BLOCK_PIN(&f, missing, 0), "none.avi", sizeof("none.avi"));
    fixture_input_value(&f, BLOCK_PIN(&f, load, 0), "movie.avi", sizeof("movie.avi"));
    input_float(&f, BLOCK_PIN(&f, player, 0), 1000.0f); /* Duration */
    fixture_input_int(&f, BLOCK_PIN(&f, player, 1), 0);  /* no Loop */
    fixture_commit(&f, NULL);
    nmo_engine_set_file_resolver(f.engine, resolve_scratch, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    /* 10 frames over 1000 ms: a frame each 100 ms, from the first */
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 100.0f));
    ASSERT_EQ(1u, runs(&f, player));
    ASSERT_EQ(0, nmo_engine_texture_current_slot(f.engine, texture));
    for (int frame = 1; frame <= 4; frame++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 100.0f));
    }
    ASSERT_EQ(4, nmo_engine_texture_current_slot(f.engine, texture));
    for (int frame = 5; frame <= 9; frame++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 100.0f));
    }
    ASSERT_EQ(9, nmo_engine_texture_current_slot(f.engine, texture));
    ASSERT_EQ(0u, runs(&f, played));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 100.0f));
    ASSERT_EQ(1u, runs(&f, played));
    ASSERT_FALSE(nmo_engine_behavior_is_active(f.engine, player));
    fixture_end(&f);
}

static void put_u32(uint8_t *at, uint32_t value)
{
    memcpy(at, &value, 4);
}

/* A chunk header (a list's when `list` is set) at `at`; its size is set later */
static uint8_t *put_chunk(uint8_t *at, const char *id, const char *list)
{
    memcpy(at, id, 4);
    if (list != NULL) {
        memcpy(at + 8, list, 4);
        return at + 12;
    }
    return at + 8;
}

/*
 * An AVI of two 8x4 MS Video 1 frames. The first: the left block solid
 * red, the right one green in its two bottom rows and blue above. The
 * second skips the left block and fills the right one white.
 */
static void write_cram_movie(const char *name)
{
    static const uint8_t frame0[] = {0x00, 0xFC,             /* solid 0xFC00: red */
                                     0xFF, 0x00,             /* flags 0x00FF: two colors */
                                     0xE0, 0x03, 0x1F, 0x00, /* green, blue */
                                     0x00, 0x00};
    static const uint8_t frame1[] = {0x01, 0x84,  /* skip one block */
                                     0xFF, 0xFF}; /* solid white */
    uint8_t avi[12 + 12 + 64 + 12 + 64 + 48 + 12 + 8 + sizeof(frame0) + 8 + sizeof(frame1)] = {0};
    uint8_t *p = put_chunk(avi, "RIFF", "AVI ");
    uint8_t *hdrl = p;
    p = put_chunk(p, "LIST", "hdrl");
    put_u32(p + 4, 56);
    put_u32(p + 8, 40000);         /* microseconds a frame */
    put_u32(p + 24, 2);            /* frames */
    p = put_chunk(p, "avih", NULL) + 56;
    uint8_t *strl = p;
    p = put_chunk(p, "LIST", "strl");
    put_u32(p + 4, 56);
    memcpy(p + 8, "vidsMSVC", 8);
    p = put_chunk(p, "strh", NULL) + 56;
    put_u32(p + 4, 40);
    put_u32(p + 8, 40);            /* BITMAPINFOHEADER: its size, */
    put_u32(p + 12, 8);            /* width, */
    put_u32(p + 16, 4);            /* height, */
    put_u32(p + 20, 1u | 16u << 16); /* planes and bits, */
    memcpy(p + 24, "CRAM", 4);     /* compression */
    p = put_chunk(p, "strf", NULL) + 40;
    put_u32(strl + 4, (uint32_t)(p - strl) - 8);
    put_u32(hdrl + 4, (uint32_t)(p - hdrl) - 8);
    put_u32(p + 4, (uint32_t)(avi + sizeof(avi) - p) - 8);
    p = put_chunk(p, "LIST", "movi");
    put_u32(p + 4, sizeof(frame0));
    memcpy(put_chunk(p, "00dc", NULL), frame0, sizeof(frame0));
    p += 8 + sizeof(frame0);
    put_u32(p + 4, sizeof(frame1));
    memcpy(put_chunk(p, "00dc", NULL), frame1, sizeof(frame1));
    put_u32(avi + 4, (uint32_t)sizeof(avi) - 8);
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", NMO_TEST_SCRATCH_DIR, name);
    FILE *out = fopen(path, "wb");
    ASSERT_NOT_NULL(out);
    ASSERT_EQ(sizeof(avi), fwrite(avi, 1, sizeof(avi), out));
    fclose(out);
}

static uint32_t image_pixel(const nmo_engine_image_t *image, int x, int y)
{
    const uint8_t *p = &image->rgba[((size_t)y * (size_t)image->width + (size_t)x) * 4u];
    return (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2];
}

TEST(engine_media, movie_texture_shows_the_decoded_frame_of_its_slot)
{
    write_cram_movie("cram.avi");
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t texture = fixture_create(&f, NMO_CID_TEXTURE, "Screen");
    ASSERT_TRUE(texture != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t load = fixture_block(&f, GUID_MOVIE_LOAD, "Load");
    nmo_object_id_t player = fixture_block(&f, GUID_MOVIE_PLAYER, "Player");
    ASSERT_TRUE(load != 0 && player != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, load, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, load, 0), BLOCK_IN(&f, player, 0), 0);
    fixture_input_int(&f, fixture_target(&f, load), (int32_t)texture);
    fixture_input_int(&f, fixture_target(&f, player), (int32_t)texture);
    fixture_input_value(&f, BLOCK_PIN(&f, load, 0), "cram.avi", sizeof("cram.avi"));
    input_float(&f, BLOCK_PIN(&f, player, 0), 200.0f); /* Duration */
    fixture_input_int(&f, BLOCK_PIN(&f, player, 1), 0);
    fixture_commit(&f, NULL);
    nmo_engine_set_file_resolver(f.engine, resolve_scratch, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 50.0f));
    ASSERT_EQ(0, nmo_engine_texture_current_slot(f.engine, texture));
    nmo_engine_image_t image;
    ASSERT_TRUE(nmo_engine_texture_image(f.engine, texture, &image));
    ASSERT_EQ(8, image.width);
    ASSERT_EQ(4, image.height);
    ASSERT_EQ(0xFF0000u, image_pixel(&image, 0, 0));
    ASSERT_EQ(0xFF0000u, image_pixel(&image, 3, 3));
    ASSERT_EQ(0x0000FFu, image_pixel(&image, 4, 0)); /* the right block's top rows */
    ASSERT_EQ(0x00FF00u, image_pixel(&image, 7, 3)); /* and its bottom ones */
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 100.0f));
    ASSERT_EQ(1, nmo_engine_texture_current_slot(f.engine, texture));
    ASSERT_TRUE(nmo_engine_texture_image(f.engine, texture, &image));
    ASSERT_EQ(0xFF0000u, image_pixel(&image, 0, 0)); /* kept from the first frame */
    ASSERT_EQ(0xFFFFFFu, image_pixel(&image, 4, 0));
    fixture_end(&f);
}

/* "key.bmp" in the scratch folder: a 2 x 1 24-bit BMP, black then white (bottom-up BGR rows
 * padded to 4 bytes) */
static void write_key_bmp(void)
{
    uint8_t bmp[54 + 8];
    memset(bmp, 0, sizeof(bmp));
    bmp[0] = 'B';
    bmp[1] = 'M';
    put_u32(bmp + 2, sizeof(bmp));
    put_u32(bmp + 10, 54);
    put_u32(bmp + 14, 40);
    put_u32(bmp + 18, 2);
    put_u32(bmp + 22, 1);
    put_u32(bmp + 26, 1u | 24u << 16);
    memset(bmp + 57, 0xFF, 3);
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", NMO_TEST_SCRATCH_DIR, "key.bmp");
    FILE *out = fopen(path, "wb");
    ASSERT_NOT_NULL(out);
    ASSERT_EQ(sizeof(bmp), fwrite(bmp, 1, sizeof(bmp), out));
    fclose(out);
}

/* A texture of key.bmp, transparent with the file's default color */
static nmo_object_id_t key_texture(engine_fixture_t *f)
{
    nmo_object_id_t texture = fixture_create(f, NMO_CID_TEXTURE, "Keyed");
    nmo_texture_state_t *state = (nmo_texture_state_t *)fixture_state(f, texture);
    nmo_arena_t *arena = nmo_document_internal_arena(f->document);
    char **names = (char **)nmo_arena_alloc(arena, sizeof(char *), _Alignof(char *));
    if (state == NULL || names == NULL) {
        return 0;
    }
    names[0] = (char *)nmo_arena_alloc(arena, sizeof("key.bmp"), 1);
    if (names[0] == NULL) {
        return 0;
    }
    memcpy(names[0], "key.bmp", sizeof("key.bmp"));
    state->slot_count = 1;
    state->slot_filenames = names;
    state->has_slot_filenames = 1;
    state->is_transparent = 1;
    state->has_transparent_color = 0;
    return texture;
}

/* CKBitmapData keeps black as the transparent color when the file saves none */
TEST(engine_media, transparent_texture_clears_black_without_a_saved_color)
{
    write_key_bmp();
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t texture = key_texture(&f);
    ASSERT_TRUE(texture != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit(&f, NULL);
    nmo_engine_set_file_resolver(f.engine, resolve_scratch, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    nmo_engine_image_t image;
    ASSERT_TRUE(nmo_engine_texture_image(f.engine, texture, &image));
    ASSERT_EQ(2, image.width);
    ASSERT_EQ(0x000000u, image_pixel(&image, 0, 0));
    ASSERT_EQ(0, image.rgba[3]);
    ASSERT_EQ(0xFFFFFFu, image_pixel(&image, 1, 0));
    ASSERT_EQ(255, image.rgba[7]);
    fixture_end(&f);
}

/* CKTexture::UseMipmap: a texture saved without mipmaps gets them from TT_SetMipMapping,
 * which also sets its material's filters */
TEST(engine_media, set_mip_mapping_gives_the_texture_its_mipmaps)
{
    write_key_bmp();
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t texture = key_texture(&f);
    nmo_object_id_t material = fixture_create(&f, NMO_CID_MATERIAL, "Keyed Material");
    nmo_material_state_t *material_state = (nmo_material_state_t *)fixture_state(&f, material);
    ASSERT_TRUE(texture != 0 && material_state != NULL);
    material_state->textures[0] = nmo_ref_from_id(texture);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t mip = fixture_block(&f, GUID_TT_SET_MIP_MAPPING, "Mip");
    ASSERT_TRUE(mip != 0 && fixture_target(&f, mip) != 0);
    fixture_input_int(&f, fixture_target(&f, mip), (int32_t)material);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, mip, 0), 1);
    fixture_input_int(&f, BLOCK_PIN(&f, mip, 0), 6); /* LINEARMIPLINEAR */
    fixture_input_int(&f, BLOCK_PIN(&f, mip, 1), 2); /* LINEAR */
    fixture_input_int(&f, BLOCK_PIN(&f, mip, 2), 1);
    fixture_commit(&f, NULL);
    nmo_engine_set_file_resolver(f.engine, resolve_scratch, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    nmo_engine_image_t image;
    ASSERT_TRUE(nmo_engine_texture_image(f.engine, texture, &image));
    ASSERT_FALSE(image.mipmapped);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, mip));
    ASSERT_TRUE(nmo_engine_texture_image(f.engine, texture, &image));
    ASSERT_TRUE(image.mipmapped);
    nmo_engine_material_t desc;
    ASSERT_TRUE(nmo_engine_material(f.engine, material, &desc));
    ASSERT_EQ(6, desc.min_filter);
    ASSERT_EQ(2, desc.mag_filter);
    fixture_end(&f);
}

/* A texture saving its own mipmap levels uses them (CKTexture::Load: SetUserMipMapMode), keyed
 * as its image is */
TEST(engine_media, user_mipmaps_are_decoded_and_keyed)
{
    write_key_bmp();
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t texture = key_texture(&f);
    nmo_texture_state_t *state = (nmo_texture_state_t *)fixture_state(&f, texture);
    ASSERT_TRUE(texture != 0 && state != NULL);
    /* Level 1 of the 2 x 1 image: one black texel, the transparent color */
    nmo_arena_t *arena = nmo_document_internal_arena(f.document);
    nmo_texture_raw_slot_t *level = (nmo_texture_raw_slot_t *)nmo_arena_alloc(
        arena, sizeof(*level), _Alignof(nmo_texture_raw_slot_t));
    uint8_t *planes = (uint8_t *)nmo_arena_alloc(arena, 4u, 1);
    ASSERT_TRUE(level != NULL && planes != NULL);
    memset(level, 0, sizeof(*level));
    planes[0] = planes[1] = planes[2] = 0;
    planes[3] = 255;
    level->bits_per_pixel = 32;
    level->width = level->height = 1;
    level->blue_size = level->green_size = level->red_size = level->alpha_size = 1;
    level->blue_data = &planes[0];
    level->green_data = &planes[1];
    level->red_data = &planes[2];
    level->alpha_data = &planes[3];
    state->has_user_mipmaps = 1;
    state->user_mipmap_count = 1;
    state->user_mipmaps = level;
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit(&f, NULL);
    nmo_engine_set_file_resolver(f.engine, resolve_scratch, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    nmo_engine_image_t image;
    ASSERT_TRUE(nmo_engine_texture_image(f.engine, texture, &image));
    ASSERT_TRUE(image.mipmapped);
    ASSERT_EQ(1, nmo_engine_texture_user_mipmap_count(f.engine, texture));
    ASSERT_TRUE(nmo_engine_texture_user_mipmap(f.engine, texture, 1, &image));
    ASSERT_EQ(1, image.width);
    ASSERT_EQ(1, image.height);
    ASSERT_EQ(0x000000u, image_pixel(&image, 0, 0));
    ASSERT_EQ(0, image.rgba[3]);
    ASSERT_FALSE(nmo_engine_texture_user_mipmap(f.engine, texture, 2, &image));
    fixture_end(&f);
}

/* A WAV file of `data_size` bytes at `bytes_per_second`, an odd-sized chunk before its data */
static void write_wave(const char *name, uint32_t bytes_per_second, uint32_t data_size)
{
    uint8_t wav[12 + 24 + 12 + 8] = {0};
    memcpy(wav, "RIFF", 4);
    memcpy(wav + 8, "WAVEfmt ", 8);
    const uint32_t format_size = 16u, list_size = 3u;
    memcpy(wav + 16, &format_size, 4);
    memcpy(wav + 28, &bytes_per_second, 4);
    memcpy(wav + 36, "LIST", 4);
    memcpy(wav + 40, &list_size, 4); /* 3 bytes, then a pad byte */
    memcpy(wav + 48, "data", 4);
    memcpy(wav + 52, &data_size, 4);
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", NMO_TEST_SCRATCH_DIR, name);
    FILE *out = fopen(path, "wb");
    ASSERT_NOT_NULL(out);
    ASSERT_EQ(sizeof(wav), fwrite(wav, 1, sizeof(wav), out));
    fclose(out);
}

TEST(engine_media, sound_load_gives_the_sound_its_file_length)
{
    write_wave("tick.wav", 1000u, 100u); /* 100 ms */
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t sound = create_sound(&f, 1000);
    nmo_object_id_t other = create_sound(&f, 1000); /* a failed load stops its sound too */
    ASSERT_TRUE(sound != 0 && other != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t load = fixture_block(&f, GUID_SOUND_LOAD, "Load");
    nmo_object_id_t missing = fixture_block(&f, GUID_SOUND_LOAD, "Missing");
    nmo_object_id_t player = fixture_block(&f, GUID_WAVE_PLAYER, "Wave Player");
    nmo_object_id_t ended = fixture_block(&f, GUID_NOP, "Ended");
    nmo_object_id_t failed = fixture_block(&f, GUID_NOP, "Failed");
    ASSERT_TRUE(load != 0 && missing != 0 && player != 0 && ended != 0 && failed != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, load, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, load, 0), BLOCK_IN(&f, player, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, player, 1), BLOCK_IN(&f, ended, 0), 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, missing, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, missing, 1), BLOCK_IN(&f, failed, 0), 0);
    nmo_object_id_t targets[3] = {load, missing, player};
    for (int i = 0; i < 3; i++) {
        ASSERT_TRUE(fixture_target(&f, targets[i]) != 0);
        fixture_input_int(&f, fixture_target(&f, targets[i]), (int32_t)(i == 1 ? other : sound));
    }
    fixture_input_value(&f, BLOCK_PIN(&f, load, 0), "tick.wav", sizeof("tick.wav"));
    fixture_input_value(&f, BLOCK_PIN(&f, missing, 0), "none.wav", sizeof("none.wav"));
    fixture_commit(&f, NULL);
    nmo_engine_set_file_resolver(f.engine, resolve_scratch, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 25.0f)); /* frame 0: loaded, then played */
    ASSERT_EQ(1u, runs(&f, failed));
    ASSERT_TRUE(nmo_engine_sound_is_playing(f.engine, sound));
    /* 100 ms now, not the 1000 the document records */
    for (int frame = 1; frame < 4; frame++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 25.0f));
        ASSERT_EQ(0u, runs(&f, ended));
    }
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 25.0f));
    ASSERT_EQ(1u, runs(&f, ended));
    fixture_end(&f);
}

TEST(engine_media, play_animation_progresses_over_its_duration)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t entity = fixture_create(&f, NMO_CID_3DENTITY, "Entity");
    nmo_object_id_t animation = fixture_create(&f, NMO_CID_OBJECTANIMATION, "Animation");
    ASSERT_TRUE(entity != 0 && animation != 0);
    /* Over 10 frames: from the origin to x 10, turning a quarter about Y */
    static float positions[] = {0.0f, 0.0f, 0.0f, 0.0f, 10.0f, 10.0f, 0.0f, 0.0f};
    static float rotations[] = {0.0f,  0.0f, 0.0f,        0.0f, 1.0f,
                                10.0f, 0.0f, 0.70710678f, 0.0f, 0.70710678f};
    static nmo_objanim_controller_t controllers[] = {
        {0x637c4301u, 2, sizeof(positions), positions}, /* linear position */
        {0x49ed4002u, 2, sizeof(rotations), rotations}, /* linear rotation */
    };
    nmo_objectanimation_state_t *state = (nmo_objectanimation_state_t *)fixture_state(&f, animation);
    ASSERT_NOT_NULL(state);
    state->entity = nmo_ref_from_id(entity);
    state->has_length = 1;
    state->length = 10.0f;
    state->controller_count = 2;
    state->controllers = controllers;
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t play = fixture_block(&f, GUID_PLAY_ANIMATION, "Play");
    nmo_object_id_t played = fixture_block(&f, GUID_NOP, "Played");
    ASSERT_TRUE(play != 0 && played != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, play, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, play, 0), BLOCK_IN(&f, played, 0), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, play, 0), (int32_t)animation);
    input_float(&f, BLOCK_PIN(&f, play, 1), 100.0f); /* Duration */
    fixture_input_int(&f, BLOCK_PIN(&f, play, 3), 0);  /* no Loop */
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    /* From 0 in the first frame, a quarter each 25 ms */
    for (int frame = 0; frame < 3; frame++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 25.0f));
    }
    float progression = 0.0f;
    read_value(&f, BLOCK_POUT(&f, play, 0), &progression, sizeof(progression));
    ASSERT_FLOAT_EQ(0.5f, progression, 0.0001f);
    /* Halfway: at x 5, turned an eighth (the rotation's first row is (cos 45, 0, sin 45)) */
    float world[16];
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, entity, world));
    ASSERT_FLOAT_EQ(5.0f, world[12], 0.0001f);
    ASSERT_FLOAT_EQ(0.70710678f, world[0], 0.0001f);
    ASSERT_FLOAT_EQ(0.70710678f, world[2], 0.0001f);
    for (int frame = 3; frame < 5; frame++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 25.0f));
    }
    ASSERT_EQ(0u, runs(&f, played));
    /* Past the end: One Loop Played, then it stays at the end and stops */
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 25.0f));
    ASSERT_EQ(1u, runs(&f, played));
    read_value(&f, BLOCK_POUT(&f, play, 0), &progression, sizeof(progression));
    ASSERT_FLOAT_EQ(1.0f, progression, 0.0001f);
    ASSERT_FALSE(nmo_engine_behavior_is_active(f.engine, play));
    fixture_end(&f);
}

TEST(engine_media, play_global_animation_loops_over_its_duration)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t entity = fixture_create(&f, NMO_CID_3DENTITY, "Entity");
    nmo_object_id_t part = fixture_create(&f, NMO_CID_OBJECTANIMATION, "Part");
    nmo_object_id_t animation = fixture_create(&f, NMO_CID_KEYEDANIMATION, "Animation");
    ASSERT_TRUE(entity != 0 && part != 0 && animation != 0);
    /* Its one object animation turns about Y by TCB keys at frames 0, 4 and 10: 0, 90 and 180 degrees */
    static float keys[] = {
        0.0f,  0.0f, 0.0f,        0.0f, 1.0f,        0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
        4.0f,  0.0f, 0.70710678f, 0.0f, 0.70710678f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
        10.0f, 0.0f, 1.0f,        0.0f, 0.0f,        0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
    };
    static nmo_objanim_controller_t controllers[] = {{0x45b52a02u, 3, sizeof(keys), keys}};
    nmo_objectanimation_state_t *part_state = (nmo_objectanimation_state_t *)fixture_state(&f, part);
    nmo_keyedanimation_state_t *state = (nmo_keyedanimation_state_t *)fixture_state(&f, animation);
    ASSERT_TRUE(part_state != NULL && state != NULL);
    part_state->entity = nmo_ref_from_id(entity);
    part_state->has_length = 1;
    part_state->length = 10.0f;
    part_state->controller_count = 1;
    part_state->controllers = controllers;
    static nmo_ref_t parts[1];
    parts[0] = nmo_ref_from_id(part);
    state->animation_count = 1;
    state->animation_ids = parts;
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t play = fixture_block(&f, GUID_PLAY_GLOBAL_ANIMATION, "Play");
    nmo_object_id_t played = fixture_block(&f, GUID_NOP, "Played");
    ASSERT_TRUE(play != 0 && played != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, play, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, play, 0), BLOCK_IN(&f, played, 0), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, play, 0), (int32_t)animation);
    input_float(&f, BLOCK_PIN(&f, play, 1), 100.0f); /* Duration; Loop by default */
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    /* From 0 in the first frame, 0.4 each 40 ms: past 1 at the fourth frame, then on from 0.2 */
    for (int frame = 0; frame < 2; frame++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 40.0f));
    }
    /* At 0.4, frame 4: the middle key's quarter turn, its first row (0, 0, 1) */
    float world[16];
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, entity, world));
    ASSERT_FLOAT_EQ(0.0f, world[0], 0.0001f);
    ASSERT_FLOAT_EQ(1.0f, world[2], 0.0001f);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 40.0f));
    /* At 0.8, frame 8: on the way to the half turn */
    ASSERT_TRUE(nmo_engine_entity_world_matrix(f.engine, entity, world));
    ASSERT_TRUE(world[0] < -0.5f && world[0] > -1.0f);
    float progression = 0.0f;
    read_value(&f, BLOCK_POUT(&f, play, 0), &progression, sizeof(progression));
    ASSERT_FLOAT_EQ(0.8f, progression, 0.0001f);
    ASSERT_EQ(0u, runs(&f, played));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 40.0f));
    ASSERT_EQ(1u, runs(&f, played));
    read_value(&f, BLOCK_POUT(&f, play, 0), &progression, sizeof(progression));
    ASSERT_FLOAT_EQ(0.2f, progression, 0.0001f);
    ASSERT_TRUE(nmo_engine_behavior_is_active(f.engine, play));
    fixture_end(&f);
}

TEST(engine_media, time_settings_bound_and_scale_the_frame_time)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t settings = fixture_block(&f, GUID_TIME_SETTINGS, "Time Settings");
    ASSERT_TRUE(settings != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, settings, 0), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, settings, 0), 3);  /* Frame Rate: limit */
    fixture_input_int(&f, BLOCK_PIN(&f, settings, 1), 30); /* Frame Limit Value */
    input_float(&f, BLOCK_PIN(&f, settings, 2), 2.0f);     /* Scale Time Value */
    input_float(&f, BLOCK_PIN(&f, settings, 5), 5.0f);     /* Min Delta Time */
    input_float(&f, BLOCK_PIN(&f, settings, 6), 100.0f);   /* Max Delta Time */
    fixture_commit(&f, NULL);

    /* CKTimeManager's defaults until it runs: synchronized to the screen, 1 to 200 ms */
    nmo_engine_time_settings_t t;
    nmo_engine_time_settings(f.engine, &t);
    ASSERT_EQ(0x11u, t.limit_options);
    ASSERT_FLOAT_EQ(150.0f, nmo_engine_frame_delta(f.engine, 150.0f), 0.0001f);
    ASSERT_FLOAT_EQ(200.0f, nmo_engine_frame_delta(f.engine, 250.0f), 0.0001f);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    nmo_engine_time_settings(f.engine, &t);
    ASSERT_EQ(0x40u, t.limit_options & 0xF0u);
    ASSERT_FLOAT_EQ(30.0f, t.frame_rate_limit, 0.0001f);
    /* Within 5 to 100 ms, then twice as long */
    ASSERT_FLOAT_EQ(10.0f, nmo_engine_frame_delta(f.engine, 1.0f), 0.0001f);
    ASSERT_FLOAT_EQ(40.0f, nmo_engine_frame_delta(f.engine, 20.0f), 0.0001f);
    ASSERT_FLOAT_EQ(200.0f, nmo_engine_frame_delta(f.engine, 500.0f), 0.0001f);
    fixture_end(&f);
}

/* A CKParameter chunk of CKStructSaver's: a buffer member (state 1) or an object (state 2) */
static nmo_chunk_t *struct_member(engine_fixture_t *f, uint32_t value, nmo_object_id_t object)
{
    nmo_chunk_t *chunk = nmo_chunk_create(nmo_document_internal_arena(f->document));
    if (chunk == NULL || nmo_chunk_start_write(chunk) != NMO_OK ||
        nmo_chunk_write_identifier(chunk, 0x40u) != NMO_OK ||
        nmo_chunk_write_guid(chunk, NMO_GUID(0u, 0u)) != NMO_OK ||
        nmo_chunk_write_dword(chunk, object != 0 ? 2u : 1u) != NMO_OK) {
        return NULL;
    }
    nmo_status_t status = object != 0 ? nmo_chunk_write_object_id(chunk, object)
                                      : nmo_chunk_write_buffer(chunk, &value, sizeof(value));
    if (status != NMO_OK) {
        return NULL;
    }
    nmo_chunk_close(chunk);
    return chunk;
}

/* VXEFFECT_TEXGENREF: its "Tex coords gen+Referential" struct gives the generation and the entity */
TEST(engine_media, texgen_ref_material_reads_its_struct)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t material = fixture_create(&f, NMO_CID_MATERIAL, "Chrome");
    nmo_object_id_t param = fixture_create(&f, NMO_CID_PARAMETER, "TexGen Params");
    nmo_object_id_t referential = fixture_create(&f, NMO_CID_3DENTITY, "Referential");
    nmo_material_state_t *material_state = (nmo_material_state_t *)fixture_state(&f, material);
    nmo_parameter_state_t *param_state = (nmo_parameter_state_t *)fixture_state(&f, param);
    ASSERT_TRUE(material_state != NULL && param_state != NULL && referential != 0);
    material_state->effect = 2u;
    material_state->has_effect = 1;
    material_state->has_effect_param = 1;
    material_state->effect_parameter = nmo_ref_from_id(param);
    nmo_chunk_t *chunk = nmo_chunk_create(nmo_document_internal_arena(f.document));
    nmo_chunk_t *texgen = struct_member(&f, 3u, 0); /* chrome */
    nmo_chunk_t *entity = struct_member(&f, 0u, referential);
    ASSERT_TRUE(chunk != NULL && texgen != NULL && entity != NULL);
    ASSERT_EQ(NMO_OK, nmo_chunk_start_write(chunk));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_identifier(chunk, 0x12348765u));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_int(chunk, 2));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_sub_chunk(chunk, texgen));
    ASSERT_EQ(NMO_OK, nmo_chunk_write_sub_chunk(chunk, entity));
    nmo_chunk_close(chunk);
    param_state->mode = CKPARAM_MODE_SUBCHUNK;
    param_state->subchunk = chunk;
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit(&f, NULL);

    nmo_engine_material_t desc;
    ASSERT_TRUE(nmo_engine_material(f.engine, material, &desc));
    ASSERT_EQ(3, desc.texgen);
    ASSERT_EQ(nmo_engine_object_named(f.engine, "Referential", 0), desc.texgen_referential);
    fixture_end(&f);
}

/* Blocks run one after the other from the script's start, each on `sound` when targetable */
static nmo_object_id_t chain_block(engine_fixture_t *f, nmo_guid_t guid, const char *name,
                                   nmo_object_id_t sound, nmo_object_id_t *previous)
{
    nmo_object_id_t id = fixture_block(f, guid, name);
    if (id == 0) {
        return 0;
    }
    nmo_object_id_t target = fixture_target(f, id);
    if (target != 0) {
        fixture_input_int(f, target, (int32_t)sound);
    }
    fixture_link(f, *previous != 0 ? BLOCK_OUT(f, *previous, 0) : f->script_in, BLOCK_IN(f, id, 0), 0);
    *previous = id;
    return id;
}

TEST(engine_media, sound_3d_settings_and_the_manager_reach_the_voices)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t sound = create_sound(&f, 1000);
    nmo_object_id_t holder = fixture_create(&f, NMO_CID_3DENTITY, "Holder");
    nmo_object_id_t ear = fixture_create(&f, NMO_CID_3DENTITY, "Ear");
    nmo_wavesound_state_t *state = (nmo_wavesound_state_t *)fixture_state(&f, sound);
    nmo_3dentity_state_t *entity = (nmo_3dentity_state_t *)fixture_state(&f, holder);
    ASSERT_TRUE(state != NULL && entity != NULL && ear != 0);
    state->base.file_name = (char *)"hit.wav";
    const float world[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 5, 0, 0, 1};
    memcpy(entity->world_matrix, world, sizeof(world));
    entity->has_entityndata_chunk = 1;
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    nmo_object_id_t previous = 0;
    nmo_object_id_t position = chain_block(&f, GUID_POSITION_SOUND, "Position Sound", sound, &previous);
    nmo_object_id_t type = chain_block(&f, GUID_SET_SOUND_TYPE, "Set Sound Type", sound, &previous);
    nmo_object_id_t range = chain_block(&f, GUID_SET_SOUND_RANGE, "Set Sound Range", sound, &previous);
    nmo_object_id_t cone = chain_block(&f, GUID_SET_SOUND_CONE_VALUES, "Set Sound Cone Values", sound, &previous);
    nmo_object_id_t listener = chain_block(&f, GUID_SET_LISTENER, "Set Listener", sound, &previous);
    nmo_object_id_t setup = chain_block(&f, GUID_SOUND_MANAGER_SETUP, "Sound Manager Setup", sound, &previous);
    nmo_object_id_t player = chain_block(&f, GUID_WAVE_PLAYER, "Player", sound, &previous);
    ASSERT_TRUE(position != 0 && type != 0 && range != 0 && cone != 0 && listener != 0 && setup != 0 &&
                player != 0);
    fixture_input_int(&f, BLOCK_PIN(&f, position, 0), (int32_t)holder);
    const float at[3] = {1.0f, 0.0f, 0.0f};
    fixture_input_value(&f, BLOCK_PIN(&f, position, 1), at, sizeof(at));
    fixture_input_int(&f, BLOCK_PIN(&f, type, 0), 2); /* point */
    input_float(&f, BLOCK_PIN(&f, range, 0), 2.0f);
    input_float(&f, BLOCK_PIN(&f, range, 1), 50.0f);
    input_float(&f, BLOCK_PIN(&f, cone, 0), 1.0f);
    input_float(&f, BLOCK_PIN(&f, cone, 1), 2.0f);
    input_float(&f, BLOCK_PIN(&f, cone, 2), 0.25f);
    fixture_input_int(&f, BLOCK_PIN(&f, listener, 0), (int32_t)ear);
    input_float(&f, BLOCK_PIN(&f, setup, 3), 0.5f); /* Global Gain */
    input_float(&f, BLOCK_PIN(&f, setup, 2), 0.75f); /* Global Tone */
    input_float(&f, BLOCK_PIN(&f, player, 0), 0.0f); /* no fade in */
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 10.0f));

    size_t count = 0;
    const float *tones = NULL;
    const nmo_engine_voice_t *voices = nmo_engine_voices_with_tones(f.engine, &count, &tones);
    ASSERT_EQ(1u, count);
    ASSERT_EQ(2u, voices[0].type);
    ASSERT_FLOAT_EQ(6.0f, voices[0].world_position[0], 1e-5f); /* Position in the holder's space */
    ASSERT_FLOAT_EQ(1.0f, voices[0].world_direction[2], 1e-5f);
    ASSERT_FLOAT_EQ(2.0f, voices[0].min_distance, 0.0f);
    ASSERT_FLOAT_EQ(50.0f, voices[0].max_distance, 0.0f);
    ASSERT_TRUE(voices[0].mute_after_max);
    ASSERT_FLOAT_EQ(57.295776f, voices[0].cone[0], 1e-4f); /* radians made degrees */
    ASSERT_FLOAT_EQ(0.25f, voices[0].cone[2], 0.0f);
    ASSERT_FLOAT_EQ(0.5f, voices[0].gain, 1e-6f); /* the global gain */
    ASSERT_NOT_NULL(tones);
    ASSERT_FLOAT_EQ(0.75f, tones[0], 0.0f);
    nmo_object_id_t heard_by = 0;
    float distance_factor = 0.0f;
    ASSERT_TRUE(nmo_engine_sound_listener(f.engine, &heard_by, &distance_factor, NULL, NULL));
    ASSERT_EQ(ear, heard_by);
    ASSERT_FLOAT_EQ(1.0f, distance_factor, 0.0f); /* no Distance Factor given */
    fixture_end(&f);
}

TEST(engine_media, fade_out_lowers_the_global_gain_over_its_delay)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t fade = fixture_block(&f, GUID_FADE_OUT, "Fade Out");
    nmo_object_id_t done = fixture_block(&f, GUID_NOP, "Done");
    ASSERT_TRUE(fade != 0 && done != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, fade, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, fade, 0), BLOCK_IN(&f, done, 0), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, fade, 0), 20);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));

    float gain = 0.0f;
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 10.0f));
    ASSERT_TRUE(nmo_engine_sound_listener(f.engine, NULL, NULL, NULL, &gain));
    ASSERT_FLOAT_EQ(1.0f, gain, 0.0f);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 10.0f));
    ASSERT_TRUE(nmo_engine_sound_listener(f.engine, NULL, NULL, NULL, &gain));
    ASSERT_FLOAT_EQ(0.5f, gain, 1e-6f);
    ASSERT_EQ(0u, runs(&f, done));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 10.0f));
    ASSERT_TRUE(nmo_engine_sound_listener(f.engine, NULL, NULL, NULL, &gain));
    ASSERT_FLOAT_EQ(0.0f, gain, 0.0f);
    ASSERT_EQ(1u, runs(&f, done));
    fixture_end(&f);
}

TEST(engine_media, a_nonpositive_global_fade_finishes_on_activation)
{
    for (int32_t duration = -10; duration <= 0; duration += 10) {
        engine_fixture_t f;
        fixture_begin(&f);
        nmo_object_id_t fade = fixture_block(&f, GUID_FADE_OUT, "Fade Out");
        nmo_object_id_t done = fixture_block(&f, GUID_NOP, "Done");
        ASSERT_TRUE(fade != 0 && done != 0);
        fixture_link(&f, f.script_in, BLOCK_IN(&f, fade, 0), 0);
        fixture_link(&f, BLOCK_OUT(&f, fade, 0), BLOCK_IN(&f, done, 0), 0);
        fixture_input_int(&f, BLOCK_PIN(&f, fade, 0), duration);
        fixture_commit(&f, NULL);
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));

        float gain = 1.0f;
        ASSERT_TRUE(nmo_engine_sound_listener(f.engine, NULL, NULL, NULL, &gain));
        ASSERT_FLOAT_EQ(0.0f, gain, 0.0f);
        ASSERT_EQ(1u, runs(&f, done));
        ASSERT_FALSE(nmo_engine_behavior_is_active(f.engine, fade));
        fixture_end(&f);
    }
}

static const eng_manager_desc_t *stock_sound_manager(const nmo_engine_t *engine)
{
    for (size_t i = 0; i < engine->managers.count; i++) {
        const eng_manager_desc_t *desc = NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[i].desc;
        if (nmo_guid_equals(desc->guid, NMO_GUID(0xdce135f6, 0))) return desc;
    }
    return NULL;
}

TEST(engine_media, inactive_sound_manager_preserves_control_inputs_and_values)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t blocks[] = {
        fixture_block(&f, GUID_FADE_IN, "Fade In"),
        fixture_block(&f, GUID_FADE_OUT, "Fade Out"),
        fixture_block(&f, GUID_SET_LISTENER, "Set Listener"),
        fixture_block(&f, GUID_SOUND_MANAGER_SETUP, "Sound Manager Setup"),
        fixture_block(&f, GUID_SET_LISTENER_PROPERTIES, "Set Listener Properties"),
    };
    nmo_object_id_t exit = fixture_block(&f, GUID_NOP, "Exit");
    nmo_object_id_t inputs[sizeof(blocks) / sizeof(blocks[0])];
    for (size_t i = 0; i < sizeof(blocks) / sizeof(blocks[0]); i++) {
        inputs[i] = BLOCK_IN(&f, blocks[i], 0);
        fixture_link(&f, f.script_in, inputs[i], 0);
        fixture_link(&f, BLOCK_OUT(&f, blocks[i], 0), BLOCK_IN(&f, exit, 0), 0);
    }
    fixture_input_int(&f, BLOCK_PIN(&f, blocks[0], 0), 30);
    fixture_input_int(&f, BLOCK_PIN(&f, blocks[1], 0), 40);
    fixture_input_int(&f, BLOCK_PIN(&f, blocks[2], 0), 0);
    input_float(&f, BLOCK_PIN(&f, blocks[3], 3), 0.5f);
    input_float(&f, BLOCK_PIN(&f, blocks[4], 1), 3.0f);
    const nmo_object_id_t elapsed[] = {BLOCK_POUT(&f, blocks[0], 0), BLOCK_POUT(&f, blocks[1], 0)};
    fixture_commit(&f, NULL);
    const eng_manager_desc_t *desc = stock_sound_manager(f.engine);
    ASSERT_NOT_NULL(desc);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    eng_sound_manager_ref_t provider = eng_sound_manager(f.engine);
    ASSERT_NOT_NULL(provider.service);
    const eng_listener_settings_t values = {.global_gain = 0.25f, .rolloff_factor = 2.0f};
    provider.service->set_listener(provider.state, f.owner_id);
    provider.service->update_listener(provider.state, ENG_LISTENER_GAIN | ENG_LISTENER_ROLLOFF, &values);
    ASSERT_EQ(NMO_OK, eng_set_manager_active(f.engine, desc, false));
    const float sentinel = 73.0f;
    for (size_t i = 0; i < 2; i++) {
        ASSERT_EQ(NMO_OK, nmo_engine_set_param_value(f.engine, elapsed[i], &sentinel, sizeof(sentinel)));
    }
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    for (size_t i = 0; i < sizeof(blocks) / sizeof(blocks[0]); i++) {
        ASSERT_EQ(1u, runs(&f, blocks[i]));
        ASSERT_TRUE(nmo_engine_io_is_active(f.engine, inputs[i]));
        ASSERT_FALSE(nmo_engine_behavior_is_active(f.engine, blocks[i]));
    }
    ASSERT_EQ(0u, runs(&f, exit));
    for (size_t i = 0; i < 2; i++) {
        float value;
        read_value(&f, elapsed[i], &value, sizeof(value));
        ASSERT_FLOAT_EQ(sentinel, value, 0.0f);
    }
    ASSERT_EQ(NMO_OK, eng_set_manager_active(f.engine, desc, true));
    const eng_listener_settings_t *manager = eng_sound_listener_settings(f.engine);
    ASSERT_EQ(f.owner_id, manager->listener);
    ASSERT_FLOAT_EQ(0.25f, manager->global_gain, 0.0f);
    ASSERT_FLOAT_EQ(2.0f, manager->rolloff_factor, 0.0f);
    fixture_end(&f);
}

static void count_sound_parameter_reads(const nmo_engine_event_t *event, void *user_data)
{
    if (event->kind == NMO_ENGINE_EVENT_OPERATION) ++*(unsigned *)user_data;
}

typedef struct sound_recorder {
    eng_listener_settings_t listener;
    unsigned masks[8], updates, listener_changes;
    unsigned initializations, ends;
    bool visible_at_init, visible_at_end;
    unsigned instance_updates;
    uint32_t instance;
    float instance_gain;
} sound_recorder_t;

static void recording_sound_init(nmo_engine_t *engine, void *state)
{
    sound_recorder_t *recorder = state;
    recorder->initializations++;
    recorder->visible_at_init = eng_sound_manager(engine).state == state;
}

static void recording_sound_end(nmo_engine_t *engine, void *state)
{
    sound_recorder_t *recorder = state;
    recorder->ends++;
    recorder->visible_at_end = eng_sound_manager(engine).state == state;
}

static const eng_listener_settings_t *recording_listener_settings(const void *state)
{
    return &((const sound_recorder_t *)state)->listener;
}

static void recording_update_listener(void *state, unsigned mask, const eng_listener_settings_t *values)
{
    sound_recorder_t *recorder = state;
    if (recorder->updates < sizeof(recorder->masks) / sizeof(recorder->masks[0])) {
        recorder->masks[recorder->updates] = mask;
    }
    recorder->updates++;
    if (mask & ENG_LISTENER_GAIN) recorder->listener.global_gain = values->global_gain;
    if (mask & ENG_LISTENER_ROLLOFF) recorder->listener.rolloff_factor = values->rolloff_factor;
    if (mask & ENG_LISTENER_DISTANCE) recorder->listener.distance_factor = values->distance_factor;
    if (mask & ENG_LISTENER_DOPPLER) recorder->listener.doppler_factor = values->doppler_factor;
}

static void recording_set_listener(void *state, nmo_object_id_t listener)
{
    sound_recorder_t *recorder = state;
    recorder->listener_changes++;
    recorder->listener.listener = listener;
}

static void recording_instance_gain(nmo_engine_t *engine, void *state, uint32_t key, float gain)
{
    (void)engine;
    sound_recorder_t *recorder = state;
    recorder->instance_updates++;
    recorder->instance = key;
    recorder->instance_gain = gain;
}

static const eng_sound_manager_interface_t recording_sound_interface = {
    .base = {ENG_SOUND_MANAGER_GUID},
    .settings = recording_listener_settings, .update_listener = recording_update_listener,
    .set_listener = recording_set_listener, .set_instance_gain = recording_instance_gain,
};

static const eng_manager_desc_t replacement_sound_manager = {
    .name = "Test Sound Manager", .guid = ENG_SOUND_MANAGER_GUID, .state_size = sizeof(sound_recorder_t),
    .init = recording_sound_init, .end = recording_sound_end, .service = &recording_sound_interface.base,
};

typedef struct sound_manager_switch {
    nmo_engine_t *engine;
    nmo_object_id_t operation;
    nmo_status_t result;
    unsigned count;
} sound_manager_switch_t;

static void switch_sound_manager_on_read(const nmo_engine_event_t *event, void *data)
{
    sound_manager_switch_t *change = data;
    if (event->kind == NMO_ENGINE_EVENT_OPERATION && event->object_id == change->operation) {
        change->count++;
        change->result = eng_set_manager_active(change->engine, &replacement_sound_manager, true);
    }
}

TEST(engine_media, sound_manager_setup_keeps_the_provider_selected_before_input_evaluation)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t previous = 0;
    nmo_object_id_t setup = chain_block(&f, GUID_SOUND_MANAGER_SETUP, "Setup", 0, &previous);
    nmo_object_id_t done = chain_block(&f, GUID_NOP, "Done", 0, &previous);
    ASSERT_TRUE(setup != 0 && done != 0);

    nmo_object_id_t operand = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
        CKPGUID_FLOAT, "Gain half", &operand));
    ASSERT_EQ(NMO_OK, nmo_script_edit_set_parameter_value(f.tx, operand, "0.25"));
    sound_manager_switch_t change = {0};
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_operation(f.tx, f.script_id, NMO_OP_GUID_ADD,
        operand, operand, 0, &change.operation));
    const nmo_parameteroperation_state_t *operation = fixture_state(&f, change.operation);
    ASSERT_NOT_NULL(operation);
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, nmo_parameteroperation_out_id(operation),
        BLOCK_PIN(&f, setup, 3)));

    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    const eng_sound_manager_ref_t original = eng_sound_manager(f.engine);
    ASSERT_NOT_NULL(original.service);
    void *state = NULL;
    ASSERT_EQ(NMO_ERR_ALREADY_EXISTS, eng_add_manager(f.engine, &replacement_sound_manager, &state));
    sound_recorder_t *recorder = state;
    ASSERT_NOT_NULL(recorder);
    recorder->listener.global_gain = 0.75f;

    change.engine = f.engine;
    nmo_engine_set_trace(f.engine, switch_sound_manager_on_read, &change);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 5.0f));
    nmo_engine_set_trace(f.engine, NULL, NULL);
    ASSERT_EQ(1u, change.count);
    ASSERT_EQ(NMO_OK, change.result);
    ASSERT_TRUE(eng_sound_manager(f.engine).state == recorder);
    ASSERT_FLOAT_EQ(0.5f, original.service->settings(original.state)->global_gain, 0.0f);
    ASSERT_FLOAT_EQ(0.75f, recorder->listener.global_gain, 0.0f);
    ASSERT_EQ(0u, recorder->updates);
    ASSERT_EQ(1u, runs(&f, done));

    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, true, true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 5.0f));
    ASSERT_FLOAT_EQ(0.5f, recorder->listener.global_gain, 0.0f);
    ASSERT_EQ(1u, recorder->updates);
    ASSERT_EQ(2u, runs(&f, done));
    fixture_end(&f);
}

TEST(engine_media, replaced_sound_manager_owns_listener_state_but_fade_progress_stays_in_script)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t sound = create_sound(&f, 1000);
    nmo_object_id_t ear = fixture_create(&f, NMO_CID_3DENTITY, "Replacement Listener");
    ASSERT_TRUE(sound != 0 && ear != 0);
    nmo_object_id_t previous = 0;
    nmo_object_id_t setup = chain_block(&f, GUID_SOUND_MANAGER_SETUP, "Setup", sound, &previous);
    nmo_object_id_t properties = chain_block(&f, GUID_SET_LISTENER_PROPERTIES, "Properties", sound, &previous);
    nmo_object_id_t listener = chain_block(&f, GUID_SET_LISTENER, "Listener", sound, &previous);
    nmo_object_id_t instance = chain_block(&f, GUID_PLAY_SOUND_INSTANCE, "Instance", sound, &previous);
    nmo_object_id_t fade = chain_block(&f, GUID_FADE_IN, "Fade", sound, &previous);
    nmo_object_id_t done = chain_block(&f, GUID_NOP, "Done", sound, &previous);
    const float setup_values[] = {2.0f, 3.0f, 1.0f, 0.75f, 4.0f};
    for (size_t i = 0; i < 5; i++) input_float(&f, BLOCK_PIN(&f, setup, i), setup_values[i]);
    const float properties_values[] = {0.75f, 5.0f, 4.0f, 2.0f};
    for (size_t i = 0; i < 4; i++) input_float(&f, BLOCK_PIN(&f, properties, i), properties_values[i]);
    fixture_input_int(&f, BLOCK_PIN(&f, listener, 0), (int32_t)ear);
    input_float(&f, BLOCK_PIN(&f, instance, 5), 0.625f);
    fixture_input_int(&f, BLOCK_PIN(&f, fade, 0), 10);
    nmo_object_id_t inputs[] = {BLOCK_IN(&f, setup, 0), BLOCK_IN(&f, properties, 0),
                               BLOCK_IN(&f, listener, 0), BLOCK_IN(&f, instance, 0), BLOCK_IN(&f, fade, 0)};
    nmo_object_id_t elapsed = BLOCK_POUT(&f, fade, 0);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    const eng_manager_desc_t *stock = stock_sound_manager(f.engine);
    ASSERT_NOT_NULL(stock);
    eng_sound_manager_ref_t original = eng_sound_manager(f.engine);
    const eng_listener_settings_t original_values = {.global_gain = 0.25f, .rolloff_factor = 2.0f};
    original.service->update_listener(original.state, ENG_LISTENER_GAIN | ENG_LISTENER_ROLLOFF, &original_values);
    original.service->set_listener(original.state, f.owner_id);
    void *state;
    ASSERT_EQ(NMO_ERR_ALREADY_EXISTS, eng_add_manager(f.engine, &replacement_sound_manager, &state));
    sound_recorder_t *recorder = state;
    ASSERT_EQ(0u, recorder->initializations);
    ASSERT_TRUE(eng_sound_manager(f.engine).state == original.state);

    ASSERT_EQ(NMO_OK, eng_set_manager_active(f.engine, &replacement_sound_manager, true));
    ASSERT_EQ(1u, recorder->initializations);
    ASSERT_TRUE(recorder->visible_at_init);
    ASSERT_FALSE(eng_audio_has_active_provider(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 5.0f));
    for (size_t i = 0; i < sizeof(inputs) / sizeof(*inputs); i++) {
        ASSERT_FALSE(nmo_engine_io_is_active(f.engine, inputs[i]));
    }
    ASSERT_EQ(0u, runs(&f, done));
    ASSERT_EQ(3u, recorder->updates);
    ASSERT_EQ(ENG_LISTENER_GAIN | ENG_LISTENER_ROLLOFF | ENG_LISTENER_DISTANCE | ENG_LISTENER_DOPPLER,
              recorder->masks[0]);
    ASSERT_EQ(recorder->masks[0], recorder->masks[1]);
    ASSERT_EQ(ENG_LISTENER_GAIN, recorder->masks[2]);
    ASSERT_FLOAT_EQ(5.0f, recorder->listener.rolloff_factor, 0.0f);
    ASSERT_FLOAT_EQ(2.0f, recorder->listener.distance_factor, 0.0f);
    ASSERT_FLOAT_EQ(4.0f, recorder->listener.doppler_factor, 0.0f);
    ASSERT_FLOAT_EQ(0.0f, recorder->listener.global_gain, 0.0f);
    ASSERT_EQ(1u, recorder->listener_changes);
    ASSERT_EQ(1u, recorder->instance_updates);
    ASSERT_EQ(0u, recorder->instance);
    ASSERT_FLOAT_EQ(0.625f, recorder->instance_gain, 0.0f);
    ASSERT_EQ(0u, eng_audio_instance_count(f.engine));
    nmo_object_id_t heard_by;
    ASSERT_TRUE(nmo_engine_sound_listener(f.engine, &heard_by, NULL, NULL, NULL));
    ASSERT_EQ(ear, heard_by);
    float time;
    read_value(&f, elapsed, &time, sizeof(time));
    ASSERT_FLOAT_EQ(0.0f, time, 0.0f);

    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 5.0f));
    read_value(&f, elapsed, &time, sizeof(time));
    ASSERT_FLOAT_EQ(5.0f, time, 0.0f);
    ASSERT_FLOAT_EQ(0.5f, recorder->listener.global_gain, 0.0f);
    ASSERT_EQ(0u, runs(&f, done));

    ASSERT_EQ(NMO_OK, eng_set_manager_active(f.engine, stock, true));
    ASSERT_EQ(1u, recorder->ends);
    ASSERT_TRUE(recorder->visible_at_end);
    ASSERT_TRUE(eng_audio_has_active_provider(f.engine));
    const eng_listener_settings_t *restored = eng_sound_listener_settings(f.engine);
    ASSERT_EQ(f.owner_id, restored->listener);
    ASSERT_FLOAT_EQ(0.25f, restored->global_gain, 0.0f);
    ASSERT_FLOAT_EQ(2.0f, restored->rolloff_factor, 0.0f);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 5.0f));
    read_value(&f, elapsed, &time, sizeof(time));
    ASSERT_FLOAT_EQ(10.0f, time, 0.0f);
    ASSERT_EQ(1u, runs(&f, done));
    ASSERT_FLOAT_EQ(1.0f, restored->global_gain, 0.0f);
    ASSERT_EQ(4u, recorder->updates);
    ASSERT_EQ(ear, recorder->listener.listener);
    ASSERT_FLOAT_EQ(0.5f, recorder->listener.global_gain, 0.0f);
    fixture_end(&f);
}

TEST(engine_media, wave_sound_queries_the_manager_it_was_created_with)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t existing = create_sound(&f, 1000);
    nmo_object_id_t other_listener = fixture_create(&f, NMO_CID_3DENTITY, "Replacement Listener");
    ASSERT_TRUE(existing != 0 && other_listener != 0);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    const eng_manager_desc_t *stock = stock_sound_manager(f.engine);
    ASSERT_NOT_NULL(stock);
    eng_sound_manager_ref_t original = eng_sound_manager(f.engine);
    original.service->set_listener(original.state, f.owner_id);
    const float original_world[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 3, 0, 0, 1};
    const float other_world[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 5, 0, 0, 1};
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, f.owner_id, original_world, false));
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, other_listener, other_world, false));
    void *state;
    ASSERT_EQ(NMO_ERR_ALREADY_EXISTS, eng_add_manager(f.engine, &replacement_sound_manager, &state));
    sound_recorder_t *recorder = state;
    recorder->listener.listener = other_listener;
    ASSERT_EQ(NMO_OK, eng_set_manager_active(f.engine, &replacement_sound_manager, true));
    nmo_object_id_t added = eng_create_object(f.engine, NMO_CID_WAVESOUND, "New Wave");
    nmo_object_id_t copy = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_copy_objects(f.engine, &existing, 1, false, &copy));
    ASSERT_TRUE(added != 0 && copy != 0 && copy != existing);

    eng_builtin_op_fn distance = eng_operation_builtin_query(NMO_GUID(0x265c7d00, 0x5c8f1702),
                                                            CKPGUID_FLOAT, CKPGUID_WAVESOUND,
                                                            NMO_GUID(0, 0));
    ASSERT_NOT_NULL(distance);
    nmo_object_id_t waves[] = {existing, copy, added};
    const float expected[] = {9.0f, 9.0f, 25.0f};
    for (size_t phase = 0; phase < 2; phase++) {
        for (size_t i = 0; i < sizeof(waves) / sizeof(*waves); i++) {
            float result = -1.0f;
            eng_param_t in = {.value.data = (uint8_t *)&waves[i], .value.size = sizeof(waves[i])};
            eng_param_t out = {.kind = ENG_PARAM_OUTPUT, .value.data = (uint8_t *)&result, .value.size = sizeof(result)};
            ASSERT_EQ(NMO_OK, distance(f.engine, &in, NULL, &out));
            ASSERT_FLOAT_EQ(expected[i], result, 0.0f);
        }
        if (phase == 0) ASSERT_EQ(NMO_OK, eng_set_manager_active(f.engine, stock, true));
    }
    fixture_end(&f);
}

TEST(engine_media, play_sound_instance_passes_the_pulse_but_skips_gain_without_manager)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t sound = create_sound(&f, 1000);
    nmo_object_id_t play = fixture_block(&f, GUID_PLAY_SOUND_INSTANCE, "Instance");
    nmo_object_id_t exit = fixture_block(&f, GUID_NOP, "Exit");
    fixture_input_int(&f, fixture_target(&f, play), (int32_t)sound);
    nmo_object_id_t value = 0, operation = 0;
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, f.script_id, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                    CKPGUID_FLOAT, "Gain Operand", &value));
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_operation(f.tx, f.script_id, NMO_OP_GUID_ADD,
                                                    value, value, 0, &operation));
    const nmo_parameteroperation_state_t *state = fixture_state(&f, operation);
    ASSERT_NOT_NULL(state);
    ASSERT_EQ(NMO_OK, nmo_script_edit_connect_parameter(f.tx, nmo_parameteroperation_out_id(state),
                                                        BLOCK_PIN(&f, play, 5)));
    nmo_object_id_t input = BLOCK_IN(&f, play, 0);
    fixture_link(&f, f.script_in, input, 0);
    fixture_link(&f, BLOCK_OUT(&f, play, 0), BLOCK_IN(&f, exit, 0), 0);
    fixture_commit(&f, NULL);
    const eng_manager_desc_t *desc = stock_sound_manager(f.engine);
    ASSERT_NOT_NULL(desc);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, eng_set_manager_active(f.engine, desc, false));
    unsigned reads = 0;
    nmo_engine_set_trace(f.engine, count_sound_parameter_reads, &reads);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_FALSE(nmo_engine_io_is_active(f.engine, input));
    ASSERT_EQ(1u, runs(&f, exit));
    ASSERT_EQ(0u, reads);
    ASSERT_EQ(0u, eng_audio_instance_count(f.engine));

    ASSERT_EQ(NMO_OK, eng_set_manager_active(f.engine, desc, true));
    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, true, true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16.0f));
    ASSERT_EQ(1u, reads);
    ASSERT_EQ(1u, eng_audio_instance_count(f.engine));
    fixture_end(&f);
}

TEST(engine_media, point_sound_instances_keep_their_placement_and_limit_only_live_sources)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t sound = create_sound(&f, 10);
    nmo_wavesound_state_t *saved = fixture_state(&f, sound);
    saved->base.file_name = "short.wav";
    nmo_object_id_t play = fixture_block(&f, GUID_PLAY_SOUND_INSTANCE, "Instance");
    fixture_input_int(&f, fixture_target(&f, play), (int32_t)sound);
    fixture_input_int(&f, BLOCK_PIN(&f, play, 0), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, play, 1), (int32_t)f.owner_id);
    const float position[] = {2, 3, 4}, direction[] = {0, 1, 0};
    fixture_input_value(&f, BLOCK_PIN(&f, play, 2), position, sizeof(position));
    fixture_input_value(&f, BLOCK_PIN(&f, play, 3), direction, sizeof(direction));
    input_float(&f, BLOCK_PIN(&f, play, 4), 100.0f);
    input_float(&f, BLOCK_PIN(&f, play, 5), 0.5f);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, play, 0), 0);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    const float world[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 5, 0, 0, 1};
    ASSERT_EQ(NMO_OK, nmo_engine_set_entity_world_matrix(f.engine, f.owner_id, world, false));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1));
    size_t count = 0;
    const nmo_engine_voice_t *voices = nmo_engine_voices(f.engine, &count);
    ASSERT_EQ(1u, count);
    ASSERT_EQ(CK_WAVESOUND_POINT, voices[0].type);
    ASSERT_FLOAT_EQ(7, voices[0].world_position[0], 0);
    ASSERT_FLOAT_EQ(1, voices[0].world_direction[1], 0);
    ASSERT_FLOAT_EQ(0.5f, voices[0].gain, 0);
    uint32_t first = voices[0].key;

    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, true, true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1));
    voices = nmo_engine_voices(f.engine, &count);
    ASSERT_EQ(1u, count);
    ASSERT_EQ(first, voices[0].key);

    ASSERT_EQ(NMO_OK, nmo_engine_activate_script(f.engine, f.script_id, true, true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 12));
    voices = nmo_engine_voices(f.engine, &count);
    ASSERT_EQ(1u, count);
    ASSERT_TRUE(voices[0].key != first);
    ASSERT_EQ(CK_WAVESOUND_BACKGROUND, eng_sound_type(eng_sound_state(f.engine, sound)));
    fixture_end(&f);
}

#ifdef NMO_HAS_CHECKPOINTS
TEST(engine_media, rollback_restores_expired_sound_instances_and_their_source)
{
    engine_fixture_t f;
    fixture_begin(&f);
    f.region_capacity = 1024u * 1024u;
    nmo_object_id_t id = create_sound(&f, 10);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    eng_sound_t *sound = eng_sound(f.engine, id);
    ASSERT_NOT_NULL(sound);
    eng_sound_set_file(f.engine, sound, "parent.wav");
    uint32_t key = eng_sound_play_instance(f.engine, sound, 0, NULL);
    ASSERT_TRUE(key != 0);
    nmo_region_image_t *root = nmo_region_image_create(f.engine->runtime_region);
    ASSERT_NOT_NULL(root);
    for (int pass = 0; pass < 3; ++pass) {
        eng_sound_set_file(f.engine, sound, "branch.wav");
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20));
        ASSERT_EQ(0u, eng_audio_instance_count(f.engine));
        for (int i = 0; i < 24; ++i) ASSERT_TRUE(eng_sound_play_instance(f.engine, sound, 0, NULL) != 0);
        ASSERT_EQ(NMO_OK, nmo_memory_region_restore(f.engine->runtime_region, root));
        size_t count = 0;
        const nmo_engine_voice_t *voices = nmo_engine_voices(f.engine, &count);
        ASSERT_EQ(1u, count);
        ASSERT_EQ(UINT32_MAX - key, voices[0].key);
        ASSERT_STR_EQ("parent.wav", voices[0].file);
        ASSERT_STR_EQ("parent.wav", eng_sound_file(f.engine, id));
    }
    nmo_region_image_destroy(root);
    fixture_end(&f);
}
#endif

TEST(engine_media, sound_controls_subscribe_only_to_load_callbacks)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t controls[] = {
        fixture_block(&f, GUID_VOLUME_CONTROL, "Volume"),
        fixture_block(&f, NMO_GUID(0x7b7c731e, 0x175b27a3), "Pitch"),
        fixture_block(&f, NMO_GUID(0x6a5f17af, 0x63480864), "Panning"),
    };
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    for (size_t i = 0; i < sizeof(controls) / sizeof(*controls); ++i) {
        int32_t index = eng_map_get(&f.engine->node_map, controls[i]);
        ASSERT_TRUE(index >= 0);
        const eng_block_entry_t *entry = NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[index].block;
        ASSERT_NOT_NULL(entry);
        ASSERT_EQ(NMO_ENGINE_CB_LOAD, entry->callback_mask);
    }
    fixture_end(&f);
}

TEST(engine_media, builtin_callback_bodies_update_existing_ports_and_orbit_locals)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t orbit = fixture_block(&f, NMO_GUID(0x07610f4d, 0x69747b9d), "Keyboard Orbit");
    nmo_object_id_t mouse = fixture_block(&f, NMO_GUID(0x2356342f, 0x9542674f), "Mouse Orbit");
    nmo_object_id_t stats = fixture_block(&f, NMO_GUID(0x5fb70201, 0x65595af3), "Statistics");
    nmo_object_id_t text = fixture_block(&f, NMO_GUID(0x1f5b2fe7, 0x6d355175), "3D Text");
    ASSERT_TRUE(orbit && mouse && stats && text);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    const nmo_object_id_t orbits[] = {orbit, mouse};
    for (size_t i = 0; i < sizeof(orbits) / sizeof(*orbits); i++) {
        int32_t index = eng_map_get(&f.engine->node_map, orbits[i]);
        nmo_engine_block_t b = {f.engine, index};
        const float authored[3] = {2, 3, 4};
        ASSERT_EQ(NMO_OK, nmo_engine_block_set_local_value(&b, 1, authored, sizeof(authored)));
        ASSERT_EQ(NMO_ENGINE_BR_OK, eng_block_callback(f.engine, index, NMO_ENGINE_MSG_CREATE));
        float angles[3] = {0};
        ASSERT_EQ(NMO_OK, nmo_engine_block_get_local_value(&b, 0, angles, sizeof(angles)));
        ASSERT_FLOAT_EQ(12345789.0f, angles[0], 0);
        ASSERT_EQ(NMO_OK, nmo_engine_block_get_local_value(&b, 1, angles, sizeof(angles)));
        ASSERT_FLOAT_EQ(i == 0 ? 0.0f : 2.0f, angles[0], 0);

        int32_t off = 0;
        ASSERT_EQ(NMO_OK, nmo_engine_block_set_local_value(&b, 3, &off, sizeof(off)));
        ASSERT_EQ(NMO_OK, nmo_engine_block_set_local_value(&b, 4, &off, sizeof(off)));
        ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_settings_edited(f.engine, orbits[i], NULL));
        for (size_t pos = 0; pos < 11; pos++) {
            int32_t pin = eng_map_get(&f.engine->param_map, BLOCK_PIN(&f, orbits[i], pos));
            ASSERT_TRUE(pin >= 0);
            ASSERT_EQ(pos >= 3 && pos != 8, NMO_ARRAY_DATA(eng_param_t, &f.engine->params)[pin].disabled);
        }
    }

    nmo_engine_block_t stat_block = {f.engine, eng_map_get(&f.engine->node_map, stats)};
    const int32_t settings[] = {0, 0x42, 0x04, 0x10};
    for (int i = 0; i < 4; i++) {
        ASSERT_EQ(NMO_OK, nmo_engine_block_set_local_value(&stat_block, i, &settings[i], sizeof(settings[i])));
    }
    ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_settings_edited(f.engine, stats, NULL));
    for (size_t pos = 0; pos < 19; pos++) {
        int32_t out = eng_map_get(&f.engine->param_map, BLOCK_POUT(&f, stats, pos));
        ASSERT_TRUE(out >= 0);
        ASSERT_EQ(pos != 2 && pos != 7 && pos != 11 && pos != 18, NMO_ARRAY_DATA(eng_param_t, &f.engine->params)[out].disabled);
    }

    nmo_engine_block_t text_block = {f.engine, eng_map_get(&f.engine->node_map, text)};
    int32_t options = 512;
    ASSERT_EQ(NMO_OK, nmo_engine_block_set_local_value(&text_block, 0, &options, sizeof(options)));
    ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_settings_edited(f.engine, text, NULL));
    for (size_t pos = 6; pos < 9; pos++) {
        int32_t pin = eng_map_get(&f.engine->param_map, BLOCK_PIN(&f, text, pos));
        ASSERT_TRUE(pin >= 0);
        ASSERT_EQ(pos == 6, NMO_ARRAY_DATA(eng_param_t, &f.engine->params)[pin].disabled);
    }
    fixture_end(&f);
}

TEST(engine_media, sound_load_reset_and_detach_cancel_pending_result)
{
    for (int detach = 0; detach < 2; detach++) {
        engine_fixture_t f;
        fixture_begin_document(&f);
        nmo_object_id_t sound = create_sound(&f, 1000);
        f.script_id = fixture_add_script(&f, "Script", &f.script_in);
        fixture_begin_edit(&f);
        nmo_object_id_t load = fixture_block(&f, GUID_SOUND_LOAD, "Load");
        nmo_object_id_t failed = fixture_block(&f, GUID_NOP, "Failed");
        ASSERT_TRUE(sound && load && failed);
        fixture_link(&f, f.script_in, BLOCK_IN(&f, load, 0), 0);
        fixture_link(&f, BLOCK_OUT(&f, load, 1), BLOCK_IN(&f, failed, 0), 0);
        fixture_input_int(&f, fixture_target(&f, load), (int32_t)sound);
        fixture_input_value(&f, BLOCK_PIN(&f, load, 0), "missing.wav", sizeof("missing.wav"));
        fixture_commit(&f, NULL);
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        int32_t index = eng_map_get(&f.engine->node_map, load);
        nmo_engine_block_t b = {f.engine, index};
        int32_t async = 1;
        ASSERT_EQ(NMO_OK, nmo_engine_block_set_local_value(&b, 2, &async, sizeof(async)));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
        ASSERT_EQ(0u, runs(&f, failed));
        ASSERT_EQ(NMO_ENGINE_BR_OK, eng_block_callback(f.engine, index,
            detach ? NMO_ENGINE_MSG_DETACH : NMO_ENGINE_MSG_RESET));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 16));
        ASSERT_EQ(0u, runs(&f, failed));
        fixture_end(&f);
    }
}

TEST(engine_media, stock_settings_update_runtime_control_and_parameter_ports)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t pixel = fixture_block(&f, NMO_GUID(0x473167b6, 0x48f75a1d), "Pixel");
    nmo_object_id_t loader = fixture_block(&f, GUID_SOUND_LOAD, "Sound");
    nmo_object_id_t text = fixture_block(&f, NMO_GUID(0x1f5b2fe7, 0x6d355175), "Text");
    nmo_object_id_t mouse = fixture_block(&f, NMO_GUID(0x2356342f, 0x9542674f), "Mouse");
    ASSERT_TRUE(pixel && loader && text && mouse);
    nmo_object_id_t uv_id = BLOCK_PIN(&f, pixel, 1), old_address = BLOCK_PIN(&f, pixel, 2);
    float uv[] = {0.25f, 0.5f};
    fixture_input_value(&f, uv_id, uv, sizeof(uv));
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    nmo_engine_block_t p = {f.engine, eng_map_get(&f.engine->node_map, pixel)};
    int32_t off = 0, on = 1, result = -1;
    int32_t uv_index = eng_map_get(&f.engine->param_map, uv_id);
    ASSERT_TRUE(uv_index >= 0);
    int32_t source = NMO_ARRAY_DATA(eng_param_t, &f.engine->params)[uv_index].source;
    ASSERT_TRUE(source >= 0);
    ASSERT_EQ(NMO_OK, nmo_engine_block_set_local_value(&p, 0, &off, sizeof(off)));
    ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_settings_edited(f.engine, pixel, &result));
    ASSERT_EQ(NMO_ENGINE_BR_OK, result);
    const eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[p.node];
    ASSERT_EQ(4, nmo_engine_block_input_parameter_count(&p));
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_FLOAT, nmo_engine_block_input_parameter_type(&p, 1)));
    ASSERT_EQ(source, NMO_ARRAY_DATA(eng_param_t, &f.engine->params)[uv_index].source);
    ASSERT_EQ(0, strcmp(nmo_engine_object_name(f.engine, uv_id), "U"));
    ASSERT_FALSE(nmo_world_has(f.engine->world, old_address));
    eng_param_t *v = eng_node_param(f.engine, node->first_pin, node->pin_count, 2);
    eng_param_t *address = eng_node_param(f.engine, node->first_pin, node->pin_count, 3);
    ASSERT_NOT_NULL(v);
    ASSERT_NOT_NULL(address);
    nmo_object_id_t v_id = v->id, address_id = address->id;
    ASSERT_EQ(0, strcmp(nmo_engine_object_name(f.engine, v_id), "V"));
    ASSERT_EQ(NMO_OK, nmo_engine_block_set_local_value(&p, 0, &on, sizeof(on)));
    ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_settings_edited(f.engine, pixel, &result));
    ASSERT_EQ(NMO_ENGINE_BR_OK, result);
    ASSERT_EQ(3, nmo_engine_block_input_parameter_count(&p));
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_2DVECTOR, nmo_engine_block_input_parameter_type(&p, 1)));
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_ADDRESSMODE, nmo_engine_block_input_parameter_type(&p, 2)));
    ASSERT_EQ(v_id, eng_node_param(f.engine, node->first_pin, node->pin_count, 2)->id);
    ASSERT_FALSE(nmo_world_has(f.engine->world, address_id));

    nmo_engine_block_t l = {f.engine, eng_map_get(&f.engine->node_map, loader)};
    ASSERT_EQ(NMO_OK, nmo_engine_block_set_local_value(&l, 2, &off, sizeof(off)));
    ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_settings_edited(f.engine, loader, &result));
    ASSERT_EQ(1, nmo_engine_block_input_count(&l));
    ASSERT_EQ(NMO_OK, nmo_engine_block_set_local_value(&l, 2, &on, sizeof(on)));
    ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_settings_edited(f.engine, loader, &result));
    ASSERT_EQ(NMO_ENGINE_BR_OK, result);
    ASSERT_EQ(2, nmo_engine_block_input_count(&l));
    nmo_object_id_t kill = eng_node_io(f.engine, &NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[l.node], false, 1)->id;
    ASSERT_EQ(0, strcmp(nmo_engine_object_name(f.engine, kill), "Kill Thread"));
    ASSERT_EQ(NMO_OK, nmo_engine_block_set_local_value(&l, 2, &off, sizeof(off)));
    ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_settings_edited(f.engine, loader, &result));
    ASSERT_EQ(1, nmo_engine_block_input_count(&l));
    ASSERT_TRUE(nmo_world_has(f.engine->world, kill)); /* native RemoveInput retains the object */

    nmo_engine_block_t m = {f.engine, eng_map_get(&f.engine->node_map, mouse)};
    ASSERT_EQ(NMO_OK, nmo_engine_block_set_local_value(&m, 4, &off, sizeof(off)));
    ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_settings_edited(f.engine, mouse, &result));
    ASSERT_EQ(2, nmo_engine_block_input_count(&m));
    ASSERT_EQ(NMO_OK, nmo_engine_block_set_local_value(&m, 4, &on, sizeof(on)));
    ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_settings_edited(f.engine, mouse, &result));
    ASSERT_EQ(3, nmo_engine_block_input_count(&m));
    ASSERT_EQ(3, nmo_engine_block_output_count(&m));

    nmo_engine_block_t t = {f.engine, eng_map_get(&f.engine->node_map, text)};
    int32_t multiple = 256;
    ASSERT_EQ(NMO_OK, nmo_engine_block_set_local_value(&t, 0, &multiple, sizeof(multiple)));
    ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_settings_edited(f.engine, text, &result));
    ASSERT_EQ(NMO_ENGINE_BR_OK, result);
    ASSERT_EQ(1, nmo_engine_block_input_count(&t));
    ASSERT_EQ(1, nmo_engine_block_output_count(&t));
    ASSERT_EQ(0, nmo_engine_block_output_parameter_count(&t));
    ASSERT_EQ(NMO_OK, nmo_engine_block_set_local_value(&t, 0, &off, sizeof(off)));
    ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_settings_edited(f.engine, text, &result));
    ASSERT_EQ(NMO_ENGINE_BR_OK, result);
    ASSERT_EQ(2, nmo_engine_block_input_count(&t));
    ASSERT_EQ(2, nmo_engine_block_output_count(&t));
    ASSERT_EQ(2, nmo_engine_block_output_parameter_count(&t));
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_RECT, nmo_engine_block_output_parameter_type(&t, 0)));
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_INT, nmo_engine_block_output_parameter_type(&t, 1)));
    ASSERT_EQ(uv_id, BLOCK_PIN(&f, pixel, 1)); /* the authored edit model remains untouched */
    fixture_end(&f);
}

TEST(engine_media, edited_callbacks_match_copy_outputs_and_string_formats)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t copy = fixture_block(&f, NMO_GUID(0x3f6b0ac7, 0x47d20f78), "Copy");
    nmo_object_id_t string = fixture_block(&f, NMO_GUID(0x4bcd2f9d, 0x382652e2), "String");
    ASSERT_TRUE(copy && string);
    nmo_object_id_t first_out = BLOCK_POUT(&f, copy, 0);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    int32_t result = -1;
    nmo_engine_block_t c = {f.engine, eng_map_get(&f.engine->node_map, copy)};
    ASSERT_TRUE(eng_block_retype_parameter(&c, ENG_PARAM_INPUT, 1, CKPGUID_3DENTITY, "Entity"));
    ASSERT_TRUE(eng_block_append_parameter(&c, ENG_PARAM_INPUT, CKPGUID_GROUP, "Group"));
    ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_edited(f.engine, copy, &result));
    ASSERT_EQ(NMO_ENGINE_BR_OK, result);
    ASSERT_EQ(2, nmo_engine_block_output_parameter_count(&c));
    const eng_node_t *copy_node = &NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[c.node];
    ASSERT_EQ(first_out, eng_node_param(f.engine, copy_node->first_pout, copy_node->pout_count, 0)->id);
    ASSERT_EQ(0, strcmp(nmo_engine_object_name(f.engine, first_out), "Entity"));
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_3DENTITY, nmo_engine_block_output_parameter_type(&c, 0)));
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_GROUP, nmo_engine_block_output_parameter_type(&c, 1)));
    eng_block_remove_parameter(&c, ENG_PARAM_INPUT, 2);
    ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_edited(f.engine, copy, &result));
    ASSERT_EQ(2, nmo_engine_block_output_parameter_count(&c));

    nmo_engine_block_t s = {f.engine, eng_map_get(&f.engine->node_map, string)};
    ASSERT_TRUE(eng_block_append_parameter(&s, ENG_PARAM_INPUT, CKPGUID_INT, "Count"));
    ASSERT_TRUE(eng_block_append_parameter(&s, ENG_PARAM_INPUT, CKPGUID_FLOAT, "Weight"));
    ASSERT_TRUE(eng_block_append_parameter(&s, ENG_PARAM_INPUT, CKPGUID_STRING, "Name"));
    /* Force the first format local to grow the parameter table. */
    size_t before = f.engine->params.count;
    f.engine->params.capacity = before;
    ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_edited(f.engine, string, &result));
    ASSERT_TRUE(f.engine->params.capacity > before);
    ASSERT_EQ(NMO_ENGINE_BR_OK, result);
    const eng_node_t *string_node = &NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[s.node];
    ASSERT_EQ(3u, string_node->local_count);
    const char *formats[] = {"%d", "%g", "%s"};
    for (uint32_t i = 0; i < 3; i++) {
        eng_param_t *local = eng_node_param(f.engine, string_node->first_local, string_node->local_count, i);
        ASSERT_TRUE(nmo_guid_equals(CKPGUID_STRING, local->type));
        ASSERT_TRUE(nmo_engine_block_local_is_setting(&s, (int)i));
        ASSERT_EQ(0, strcmp((const char *)eng_param_value(f.engine, local)->data, formats[i]));
    }
    nmo_object_id_t format = eng_node_param(f.engine, string_node->first_local, string_node->local_count, 0)->id;
    nmo_object_id_t removed = eng_node_param(f.engine, string_node->first_local, string_node->local_count, 2)->id;
    ASSERT_TRUE(eng_block_retype_parameter(&s, ENG_PARAM_INPUT, 1, CKPGUID_FLOAT, "Score"));
    eng_block_remove_parameter(&s, ENG_PARAM_INPUT, 3);
    ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_edited(f.engine, string, &result));
    ASSERT_EQ(NMO_ENGINE_BR_OK, result);
    ASSERT_EQ(2u, string_node->local_count);
    const eng_param_t *local = eng_node_param(f.engine, string_node->first_local, string_node->local_count, 0);
    ASSERT_EQ(format, local->id);
    ASSERT_EQ(0, strcmp(nmo_engine_object_name(f.engine, format), "Score"));
    ASSERT_EQ(0, strcmp((const char *)eng_param_value(f.engine, local)->data, "%d"));
    ASSERT_FALSE(nmo_world_has(f.engine->world, removed));
    fixture_end(&f);
}

TEST(engine_media, create_string_load_exposes_authored_locals_as_runtime_settings)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t string = fixture_block(&f, NMO_GUID(0x4bcd2f9d, 0x382652e2), "String");
    nmo_object_id_t local = 0;
    ASSERT_TRUE(string != 0);
    ASSERT_EQ(NMO_OK, nmo_script_edit_add_parameter(f.tx, string, NMO_SCRIPT_EDIT_PARAM_LOCAL,
                                                   CKPGUID_STRING, "Format", &local));
    fixture_commit(&f, NULL);
    nmo_engine_block_t block = {f.engine, eng_map_get(&f.engine->node_map, string)};
    ASSERT_FALSE(nmo_engine_block_local_is_setting(&block, 0));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    ASSERT_TRUE(nmo_engine_block_local_is_setting(&block, 0));
    ASSERT_FALSE(nmo_engine_block_local_is_setting(&block, 1));
    const nmo_parameterlocal_state_t *authored = fixture_state(&f, local);
    ASSERT_NOT_NULL(authored);
    ASSERT_FALSE(authored->is_setting);
    fixture_end(&f);
}

TEST(engine_media, modify_component_preserves_retained_ports_and_resets_on_type_change)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t modify = fixture_block(&f, NMO_GUID(0xe5b234f3, 0x35fbacf7), "Modify");
    ASSERT_TRUE(modify != 0);
    nmo_object_id_t main_out = BLOCK_POUT(&f, modify, 0);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    nmo_engine_block_t b = {f.engine, eng_map_get(&f.engine->node_map, modify)};
    const eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[b.node];
    int32_t result = -1;
    uint32_t flags = 0;
    ASSERT_EQ(NMO_OK, nmo_engine_block_set_local_value(&b, 0, &flags, sizeof(flags)));
    ASSERT_EQ(NMO_ENGINE_BR_OK, eng_block_callback(f.engine, b.node, NMO_ENGINE_MSG_CREATE));
    ASSERT_EQ(NMO_OK, nmo_engine_block_get_local_value(&b, 0, &flags, sizeof(flags)));
    ASSERT_EQ(0x70000000u, flags);
    flags |= 4;
    ASSERT_EQ(NMO_OK, nmo_engine_block_set_local_value(&b, 0, &flags, sizeof(flags)));
    ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_settings_edited(f.engine, modify, &result));
    ASSERT_EQ(NMO_ENGINE_BR_OK, result);
    ASSERT_EQ(2u, node->pin_count);
    nmo_object_id_t y = eng_node_param(f.engine, node->first_pin, node->pin_count, 1)->id;
    ASSERT_STR_EQ("Y", nmo_engine_object_name(f.engine, y));

    flags |= 1;
    ASSERT_EQ(NMO_OK, nmo_engine_block_set_local_value(&b, 0, &flags, sizeof(flags)));
    ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_settings_edited(f.engine, modify, &result));
    ASSERT_EQ(NMO_ENGINE_BR_OK, result);
    ASSERT_EQ(3u, node->pin_count);
    ASSERT_EQ(y, eng_node_param(f.engine, node->first_pin, node->pin_count, 2)->id);
    nmo_object_id_t x = eng_node_param(f.engine, node->first_pin, node->pin_count, 1)->id;
    ASSERT_STR_EQ("X", nmo_engine_object_name(f.engine, x));

    ASSERT_TRUE(eng_block_retype_parameter(&b, ENG_PARAM_INPUT, 0, CKPGUID_EULERANGLES, NULL));
    ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_edited(f.engine, modify, &result));
    ASSERT_EQ(NMO_ENGINE_BR_OK, result);
    ASSERT_EQ(1u, node->pin_count);
    ASSERT_FALSE(nmo_world_has(f.engine->world, x));
    ASSERT_FALSE(nmo_world_has(f.engine->world, y));
    ASSERT_EQ(main_out, eng_node_param(f.engine, node->first_pout, node->pout_count, 0)->id);
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_EULERANGLES, nmo_engine_block_output_parameter_type(&b, 0)));
    const eng_param_t *local = eng_node_param(f.engine, node->first_local, node->local_count, 0);
    ASSERT_TRUE(nmo_guid_equals(NMO_GUID(0x741f6152, 0x574d1dc3), local->type));
    ASSERT_EQ(NMO_OK, nmo_engine_block_get_local_value(&b, 0, &flags, sizeof(flags)));
    ASSERT_EQ(0x40000000u, flags);
    flags |= 16;
    ASSERT_EQ(NMO_OK, nmo_engine_block_set_local_value(&b, 0, &flags, sizeof(flags)));
    ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_settings_edited(f.engine, modify, &result));
    ASSERT_EQ(NMO_ENGINE_BR_OK, result);
    ASSERT_EQ(2u, node->pin_count);
    const eng_param_t *angle = eng_node_param(f.engine, node->first_pin, node->pin_count, 1);
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_ANGLE, angle->type));
    ASSERT_STR_EQ("Angle 3", nmo_engine_object_name(f.engine, angle->id));
    fixture_end(&f);
}

TEST(engine_media, material_effect_edits_update_the_owned_source_chain)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t material_effect = fixture_block(&f, NMO_GUID(0x3bd73009, 0x7aa01dac), "Effect");
    ASSERT_TRUE(material_effect != 0);
    fixture_input_int(&f, BLOCK_PIN(&f, material_effect, 0), 1);
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    nmo_engine_block_t b = {f.engine, eng_map_get(&f.engine->node_map, material_effect)};
    const eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[b.node];
    int32_t result = -1;
    ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_edited(f.engine, material_effect, &result));
    ASSERT_EQ(NMO_ENGINE_BR_OK, result);
    ASSERT_EQ(5u, node->pin_count);
    nmo_object_id_t fifth = eng_node_param(f.engine, node->first_pin, node->pin_count, 4)->id;
    ASSERT_STR_EQ("TexGen Type", nmo_engine_object_name(f.engine, fifth));

    nmo_engine_block_t graph = {f.engine, node->parent};
    const eng_node_t *parent = &NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[graph.node];
    ASSERT_TRUE(eng_block_append_parameter(&graph, ENG_PARAM_INPUT, CKPGUID_TEXGENEFFECT, "Shared Effect"));
    ASSERT_TRUE(eng_block_append_parameter(&graph, ENG_PARAM_LOCAL, CKPGUID_TEXGENEFFECT, "Global Effect"));
    int32_t shared = NMO_ARRAY_DATA(int32_t, &f.engine->indexes)[parent->first_pin + parent->pin_count - 1];
    int32_t local = NMO_ARRAY_DATA(int32_t, &f.engine->indexes)[parent->first_local + parent->local_count - 1];
    int32_t pin = eng_map_get(&f.engine->param_map, fifth);
    NMO_ARRAY_DATA(eng_param_t, &f.engine->params)[shared].source = local;
    NMO_ARRAY_DATA(eng_param_t, &f.engine->params)[pin].source = shared;
    NMO_ARRAY_DATA(eng_param_t, &f.engine->params)[pin].shared = true;
    eng_param_t *selector = eng_param_real_source(f.engine, eng_node_param(f.engine, node->first_pin, node->pin_count, 0));
    ASSERT_NOT_NULL(selector);
    const nmo_guid_t types[] = {CKPGUID_TEXGENREFEFFECT, CKPGUID_BUMPMAPPARAM, CKPGUID_LIGHT,
                                CKPGUID_COMBINE2TEX, CKPGUID_COMBINE3TEX};
    const char *names[] = {"TexGen Params", "Params", "Light", "Params", "Params"};
    for (int32_t effect = 2; effect <= 6; effect++) {
        ASSERT_EQ(NMO_OK, eng_param_write(f.engine, selector, &effect, sizeof(effect)));
        ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_edited(f.engine, material_effect, &result));
        ASSERT_EQ(NMO_ENGINE_BR_OK, result);
        ASSERT_EQ(fifth, eng_node_param(f.engine, node->first_pin, node->pin_count, 4)->id);
        ASSERT_TRUE(nmo_guid_equals(types[effect - 2], NMO_ARRAY_DATA(eng_param_t, &f.engine->params)[pin].type));
        ASSERT_TRUE(nmo_guid_equals(types[effect - 2], NMO_ARRAY_DATA(eng_param_t, &f.engine->params)[shared].type));
        ASSERT_EQ(local, NMO_ARRAY_DATA(eng_param_t, &f.engine->params)[shared].source); /* source belongs to this graph, not its parent */
        ASSERT_TRUE(nmo_guid_equals(CKPGUID_TEXGENEFFECT, NMO_ARRAY_DATA(eng_param_t, &f.engine->params)[local].type));
        ASSERT_STR_EQ(names[effect - 2], nmo_engine_object_name(f.engine, fifth));
    }
    NMO_ARRAY_DATA(eng_param_t, &f.engine->params)[pin].shared = false;
    NMO_ARRAY_DATA(eng_param_t, &f.engine->params)[pin].source = local;
    int32_t effect = 2;
    ASSERT_EQ(NMO_OK, eng_param_write(f.engine, selector, &effect, sizeof(effect)));
    ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_edited(f.engine, material_effect, &result));
    ASSERT_EQ(NMO_ENGINE_BR_OK, result);
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_TEXGENREFEFFECT, NMO_ARRAY_DATA(eng_param_t, &f.engine->params)[local].type));
    ASSERT_STR_EQ("TexGen Params", nmo_engine_object_name(f.engine, NMO_ARRAY_DATA(eng_param_t, &f.engine->params)[local].id));

    char gain_name[] = "Gain";
    int32_t gain = -1, empty = -1;
    ASSERT_EQ(NMO_OK, nmo_engine_register_material_effect_port(f.engine, CKPGUID_FLOAT, gain_name, &gain));
    ASSERT_EQ(NMO_OK, nmo_engine_register_material_effect_port(f.engine, NMO_GUID(0, 0), NULL, &empty));
    ASSERT_EQ(7, gain);
    ASSERT_EQ(8, empty);
    gain_name[0] = 'X';
    ASSERT_EQ(NMO_OK, eng_param_write(f.engine, selector, &gain, sizeof(gain)));
    ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_edited(f.engine, material_effect, &result));
    ASSERT_EQ(NMO_ENGINE_BR_OK, result);
    ASSERT_EQ(fifth, eng_node_param(f.engine, node->first_pin, node->pin_count, 4)->id);
    ASSERT_EQ(local, NMO_ARRAY_DATA(eng_param_t, &f.engine->params)[pin].source);
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_FLOAT, NMO_ARRAY_DATA(eng_param_t, &f.engine->params)[pin].type));
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_FLOAT, NMO_ARRAY_DATA(eng_param_t, &f.engine->params)[local].type));
    ASSERT_STR_EQ("Gain", nmo_engine_object_name(f.engine, fifth));

    effect = empty;
    ASSERT_EQ(NMO_OK, eng_param_write(f.engine, selector, &effect, sizeof(effect)));
    ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_edited(f.engine, material_effect, &result));
    ASSERT_EQ(NMO_ENGINE_BR_OK, result);
    ASSERT_EQ(4u, node->pin_count);
    ASSERT_FALSE(nmo_world_has(f.engine->world, fifth));
    ASSERT_TRUE(nmo_world_has(f.engine->world, NMO_ARRAY_DATA(eng_param_t, &f.engine->params)[local].id));

    ASSERT_EQ(NMO_OK, eng_param_write(f.engine, selector, &gain, sizeof(gain)));
    ASSERT_EQ(NMO_OK, nmo_engine_notify_behavior_edited(f.engine, material_effect, &result));
    ASSERT_EQ(NMO_ENGINE_BR_OK, result);
    ASSERT_EQ(5u, node->pin_count);
    ASSERT_TRUE(nmo_guid_equals(CKPGUID_FLOAT, nmo_engine_block_input_parameter_type(&b, 4)));
    fixture_end(&f);
}

TEST(engine_media, builtin_explicit_callback_masks_match_prototypes_by_guid)
{
    static const struct {
        nmo_guid_t guid;
        uint32_t expected;
    } cases[] = {
        {NMO_GUID_INIT(0x07610f4d, 0x69747b9d), 0x0a40u},
        {NMO_GUID_INIT(0x2356342f, 0x9542674f), 0x0a40u},
        {NMO_GUID_INIT(0x400f0e6f, 0x72822162), 0x0a40u},
        {NMO_GUID_INIT(0x104d0913, 0x766563dd), 0x0a40u},
        {NMO_GUID_INIT(0x055b29fe, 0x662d5ca0), 0x0a40u},
        {NMO_GUID_INIT(0x1f5b2fe7, 0x6d355175), 0x0a40u},
        {NMO_GUID_INIT(0x473167b6, 0x48f75a1d), 0x0a40u},
        {NMO_GUID_INIT(0x5fb70201, 0x65595af3), 0x0a00u},
        {NMO_GUID_INIT(0x4bcd2f9d, 0x382652e2), 0x0600u},
        {NMO_GUID_INIT(0xe5b234f3, 0x35fbacf7), 0x0c4eu},
        {NMO_GUID_INIT(0x3bd73009, 0x7aa01dac), 0x0400u},
        {NMO_GUID_INIT(0x3f6b0ac7, 0x47d20f78), 0x0400u},
        {NMO_GUID_INIT(0x02bc537c, 0x147c22e0), 0x1808u},
        {NMO_GUID_INIT(0x00e85ab1, 0x312a731c), 0x1808u},
        {NMO_GUID_INIT(0x00e85ae1, 0x317a771c), 0x1808u},
    };
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t orbits[4];
    for (size_t i = 0; i < sizeof(orbits) / sizeof(*orbits); i++) {
        orbits[i] = fixture_block(&f, cases[i].guid, "Orbit");
    }
    fixture_commit(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); i++) {
        const eng_block_entry_t *entry = NULL;
        for (size_t j = 0; j < f.engine->blocks.count; j++) {
            if (nmo_guid_equals(NMO_ARRAY_DATA(eng_block_entry_t, &f.engine->blocks)[j].desc.guid, cases[i].guid)) {
                entry = &NMO_ARRAY_DATA(eng_block_entry_t, &f.engine->blocks)[j];
                break;
            }
        }
        ASSERT_NOT_NULL(entry);
        ASSERT_EQ(cases[i].expected, entry->callback_mask);
        if (i < sizeof(orbits) / sizeof(*orbits)) {
            int32_t index = eng_map_get(&f.engine->node_map, orbits[i]);
            ASSERT_TRUE(index >= 0);
            ASSERT_TRUE(NMO_ARRAY_DATA(eng_node_t, &f.engine->nodes)[index].block == entry);
            ASSERT_NOT_NULL(entry->desc.callback);
        }
    }
    fixture_end(&f);
}

TEST(engine_media, switching_device_providers_clears_published_input_and_audio)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t id = create_sound(&f, 1000);
    fixture_commit(&f, NULL);
    const eng_manager_desc_t *input = NULL, *sound = NULL;
    for (size_t i = 0; i < f.engine->managers.count; i++) {
        const eng_manager_desc_t *desc = NMO_ARRAY_DATA(eng_manager_t, &f.engine->managers)[i].desc;
        if (nmo_guid_equals(desc->guid, NMO_GUID(0xf787c904, 0))) input = desc;
        if (nmo_guid_equals(desc->guid, NMO_GUID(0xdce135f6, 0))) sound = desc;
    }
    ASSERT_NOT_NULL(input);
    ASSERT_NOT_NULL(sound);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_NONE));
    nmo_engine_set_key(f.engine, 30, true);
    nmo_engine_joystick_state_t joystick = {.attached = true};
    nmo_engine_set_joystick(f.engine, 0, &joystick);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1));
    ASSERT_TRUE(nmo_engine_is_key_down(f.engine, 30));
    ASSERT_TRUE(nmo_engine_joystick_state(f.engine, 0, NULL));
    eng_sound_t *audio = eng_sound(f.engine, id);
    ASSERT_NOT_NULL(audio);
    nmo_engine_block_t b = {f.engine, eng_map_get(&f.engine->node_map, f.script_id)};
    eng_sound_play(&b, audio, true, 0);
    eng_sound_play_instance(f.engine, audio, 0, NULL);
    ASSERT_TRUE(nmo_engine_sound_is_playing(f.engine, id));
    ASSERT_EQ(1u, eng_audio_instance_count(f.engine));

    ASSERT_EQ(NMO_OK, eng_set_manager_active(f.engine, input, false));
    ASSERT_EQ(NMO_OK, eng_set_manager_active(f.engine, sound, false));
    ASSERT_FALSE(nmo_engine_is_key_down(f.engine, 30));
    ASSERT_FALSE(nmo_engine_joystick_state(f.engine, 0, NULL));
    ASSERT_FALSE(nmo_engine_sound_is_playing(f.engine, id));
    ASSERT_EQ(0u, eng_audio_instance_count(f.engine));
    eng_sound_play(&b, audio, true, 0);
    eng_sound_play_instance(f.engine, audio, 0, NULL);
    ASSERT_FALSE(nmo_engine_sound_is_playing(f.engine, id));
    ASSERT_EQ(0u, eng_audio_instance_count(f.engine));
    nmo_engine_set_key(f.engine, 30, true);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1));
    ASSERT_FALSE(nmo_engine_is_key_down(f.engine, 30));
    ASSERT_EQ(NMO_OK, eng_set_manager_active(f.engine, input, true));
    ASSERT_EQ(NMO_OK, eng_set_manager_active(f.engine, sound, true));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1));
    ASSERT_FALSE(nmo_engine_is_key_down(f.engine, 30));
    ASSERT_FALSE(nmo_engine_sound_is_playing(f.engine, id));
    nmo_engine_set_key(f.engine, 30, true);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 1));
    ASSERT_TRUE(nmo_engine_is_key_down(f.engine, 30));
    fixture_end(&f);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(engine_media, inactive_sound_manager_preserves_control_inputs_and_values);
REGISTER_TEST(engine_media, sound_manager_setup_keeps_the_provider_selected_before_input_evaluation);
REGISTER_TEST(engine_media, replaced_sound_manager_owns_listener_state_but_fade_progress_stays_in_script);
REGISTER_TEST(engine_media, wave_sound_queries_the_manager_it_was_created_with);
REGISTER_TEST(engine_media, play_sound_instance_passes_the_pulse_but_skips_gain_without_manager);
#ifdef NMO_HAS_CHECKPOINTS
REGISTER_TEST(engine_media, rollback_restores_expired_sound_instances_and_their_source);
#endif
REGISTER_TEST(engine_media, point_sound_instances_keep_their_placement_and_limit_only_live_sources);
REGISTER_TEST(engine_media, switching_device_providers_clears_published_input_and_audio);
REGISTER_TEST(engine_media, builtin_explicit_callback_masks_match_prototypes_by_guid);
REGISTER_TEST(engine_media, builtin_callback_bodies_update_existing_ports_and_orbit_locals);
REGISTER_TEST(engine_media, sound_load_reset_and_detach_cancel_pending_result);
REGISTER_TEST(engine_media, stock_settings_update_runtime_control_and_parameter_ports);
REGISTER_TEST(engine_media, edited_callbacks_match_copy_outputs_and_string_formats);
REGISTER_TEST(engine_media, create_string_load_exposes_authored_locals_as_runtime_settings);
REGISTER_TEST(engine_media, modify_component_preserves_retained_ports_and_resets_on_type_change);
REGISTER_TEST(engine_media, material_effect_edits_update_the_owned_source_chain);
REGISTER_TEST(engine_media, sound_controls_subscribe_only_to_load_callbacks);
REGISTER_TEST(engine_media, wave_player_ends_after_the_sound_length);
REGISTER_TEST(engine_media, voices_follow_the_sound_settings_and_instances);
    REGISTER_TEST(engine_media, playing_sounds_get_a_velocity_from_their_moves);
    REGISTER_TEST(engine_media, get_sound_spectrum_finds_the_tone_band);
    REGISTER_TEST(engine_media, midi_blocks_read_the_input_port);
    REGISTER_TEST(engine_media, midi_switch_uses_ordered_messages_before_the_requested_port_opens);
    REGISTER_TEST(engine_media, midi_player_follows_midisound_states);
    REGISTER_TEST(engine_media, midi_file_resolver_can_prepare_other_sounds);
#ifdef NMO_HAS_CHECKPOINTS
    REGISTER_TEST(engine_media, rewinding_restores_midi_queues_notes_and_playback);
#endif
REGISTER_TEST(engine_media, particle_system_exits_off_once_its_particles_died);
REGISTER_TEST(engine_media, wave_particles_stay_where_they_were_emitted);
REGISTER_TEST(engine_media, gravity_and_global_wind_push_the_particles);
REGISTER_TEST(engine_media, a_mutation_box_brings_size_and_color_to_its_own);
REGISTER_TEST(engine_media, an_infinite_plane_deflector_sends_the_particles_back);
REGISTER_TEST(engine_media, a_sphere_deflector_kills_the_particles_that_hit_it);
REGISTER_TEST(engine_media, particles_draw_where_their_render_last_emitter_sorts);
REGISTER_TEST(engine_media, line_cubic_disc_and_cylinder_emitters_place_their_particles);
REGISTER_TEST(engine_media, particle_checkpoint_replays_random_impacts_and_timed_trails);
REGISTER_TEST(engine_media, movie_player_shows_the_movie_frames_over_its_duration);
REGISTER_TEST(engine_media, movie_texture_shows_the_decoded_frame_of_its_slot);
REGISTER_TEST(engine_media, transparent_texture_clears_black_without_a_saved_color);
REGISTER_TEST(engine_media, set_mip_mapping_gives_the_texture_its_mipmaps);
REGISTER_TEST(engine_media, user_mipmaps_are_decoded_and_keyed);
REGISTER_TEST(engine_media, play_animation_progresses_over_its_duration);
REGISTER_TEST(engine_media, play_global_animation_loops_over_its_duration);
REGISTER_TEST(engine_media, sound_load_gives_the_sound_its_file_length);
REGISTER_TEST(engine_media, time_settings_bound_and_scale_the_frame_time);
REGISTER_TEST(engine_media, texgen_ref_material_reads_its_struct);
    REGISTER_TEST(engine_media, sound_3d_settings_and_the_manager_reach_the_voices);
    REGISTER_TEST(engine_media, fade_out_lowers_the_global_gain_over_its_delay);
    REGISTER_TEST(engine_media, a_nonpositive_global_fade_finishes_on_activation);
TEST_MAIN_END()
