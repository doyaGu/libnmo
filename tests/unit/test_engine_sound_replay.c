#include "engine_fixture.h"
#include "engine/sdk/nmo_engine_sound.h"
#include "../../src/engine/io/audio/audio_internal.h"

#include "engine/nmo_engine_render.h"
#include "object/builtin/nmo_sound_schemas.h"
#include "object/nmo_object_enum_defs.h"

#define GUID_WAVE_PLAYER NMO_GUID(0x5bde0e45, 0x2e2107d5)

/* A Wave Player that plays its sound again every two frames of 25 ms */
static nmo_object_id_t replayed_sound(engine_fixture_t *f, uint32_t flags, bool loop)
{
    nmo_object_id_t sound = fixture_create(f, NMO_CID_WAVESOUND, "Sound");
    nmo_wavesound_state_t *state = (nmo_wavesound_state_t *)fixture_state(f, sound);
    if (state == NULL) return 0;
    state->has_duration = 1;
    state->duration = 100;
    state->state_flags |= flags;
    state->base.file_name = (char *)"hit.wav";
    f->script_id = fixture_add_script(f, "Script", &f->script_in);
    fixture_begin_edit(f);
    nmo_object_id_t player = fixture_block(f, GUID_WAVE_PLAYER, "Wave Player");
    if (player == 0 || fixture_target(f, player) == 0) return 0;
    fixture_link(f, f->script_in, BLOCK_IN(f, player, 0), 0);
    fixture_link(f, BLOCK_OUT(f, player, 0), BLOCK_IN(f, player, 0), 2);
    fixture_input_int(f, fixture_target(f, player), (int32_t)sound);
    const float fade_in = 100.0f;
    fixture_input_value(f, BLOCK_PIN(f, player, 0), &fade_in, sizeof(fade_in));
    fixture_input_int(f, BLOCK_PIN(f, player, 2), loop);
    fixture_commit(f, NULL);
    return sound;
}

/* CKWaveSound::Play leaves a buffer that is still playing where it is, and only the fade starts over */
TEST(engine_sound_replay, playing_a_sound_again_goes_on_from_where_it_is)
{
    static const struct {
        uint32_t flags;
        bool rewinds;
    } cases[] = {
        {0, false},
        {CK_WAVESOUND_COULDBERESTARTED, true},
        {CK_WAVESOUND_COULDBERESTARTED | CK_WAVESOUND_FILESTREAMED, false},
        {CK_WAVESOUND_COULDBERESTARTED | CK_WAVESOUND_FILESTREAMED | CK_WAVESOUND_STREAMFULLYLOADED, true},
    };
    for (size_t c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        engine_fixture_t f;
        fixture_begin_document(&f);
        nmo_object_id_t sound = replayed_sound(&f, cases[c].flags, true);
        ASSERT_TRUE(sound != 0);
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        for (int frame = 0; frame < 4; frame++) {
            ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 25.0f));
        }
        const eng_sound_t *played = eng_sound(f.engine, sound);
        ASSERT_NOT_NULL(played);
        /* Played in frames 0 and 2; frame 3 is 25 ms after */
        ASSERT_FLOAT_EQ(cases[c].rewinds ? 25.0f : 75.0f, played->position, 0.001f);
        ASSERT_EQ(cases[c].rewinds ? 2u : 1u, played->starts);
        size_t count = 0;
        const nmo_engine_voice_t *voices = nmo_engine_voices(f.engine, &count);
        ASSERT_EQ(1u, count);
        ASSERT_FLOAT_EQ(0.25f, voices[0].gain / eng_sound_state(f.engine, sound)->gain, 0.0001f);
        if (!cases[c].rewinds) {
            /* Its third round of the loop: the position stays inside the sound */
            for (int frame = 4; frame < 11; frame++) {
                ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 25.0f));
            }
            ASSERT_TRUE(nmo_engine_sound_is_playing(f.engine, sound));
            ASSERT_EQ(1u, eng_sound(f.engine, sound)->starts);
            ASSERT_FLOAT_EQ(50.0f, eng_sound(f.engine, sound)->position, 0.001f);
        }
        fixture_end(&f);
    }
}

/* A paused sound goes on, a stopped one starts over */
TEST(engine_sound_replay, playing_a_paused_sound_goes_on_and_a_stopped_one_starts_over)
{
    for (int stopped = 0; stopped < 2; stopped++) {
        engine_fixture_t f;
        fixture_begin_document(&f);
        nmo_object_id_t sound = replayed_sound(&f, 0, true);
        ASSERT_TRUE(sound != 0);
        ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 25.0f));
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 25.0f));
        if (stopped) {
            nmo_engine_sound_stop(f.engine, sound, 0.0f);
        } else {
            ASSERT_TRUE(nmo_engine_sound_pause(f.engine, sound));
        }
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 25.0f));
        ASSERT_TRUE(nmo_engine_sound_is_playing(f.engine, sound));
        ASSERT_FLOAT_EQ(stopped ? 0.0f : 25.0f, eng_sound(f.engine, sound)->position, 0.001f);
        ASSERT_EQ(stopped ? 2u : 1u, eng_sound(f.engine, sound)->starts);
        fixture_end(&f);
    }
}

#ifdef NMO_HAS_CHECKPOINTS
/* A branch that plays the sound again moves the fade's start; restored, the first fade goes on */
TEST(engine_sound_replay, rollback_restores_where_the_fade_started)
{
    engine_fixture_t f;
    fixture_begin_document(&f);
    f.region_capacity = 4u * 1024u * 1024u;
    nmo_object_id_t sound = replayed_sound(&f, 0, true);
    ASSERT_TRUE(sound != 0);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 25.0f));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 25.0f));
    nmo_region_image_t *root = nmo_region_image_create(f.engine->runtime_region);
    ASSERT_NOT_NULL(root);
    for (int pass = 0; pass < 2; pass++) {
        ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 25.0f));
        ASSERT_FLOAT_EQ(50.0f, eng_sound(f.engine, sound)->fade_start, 0.001f);
        ASSERT_EQ(NMO_OK, nmo_memory_region_restore(f.engine->runtime_region, root));
        size_t count = 0;
        const nmo_engine_voice_t *voices = nmo_engine_voices(f.engine, &count);
        ASSERT_EQ(1u, count);
        ASSERT_FLOAT_EQ(25.0f, voices[0].position, 0.001f);
        ASSERT_FLOAT_EQ(0.25f, voices[0].gain / eng_sound_state(f.engine, sound)->gain, 0.0001f);
    }
    nmo_region_image_destroy(root);
    fixture_end(&f);
}
#endif

TEST_MAIN_BEGIN()
REGISTER_TEST(engine_sound_replay, playing_a_sound_again_goes_on_from_where_it_is);
REGISTER_TEST(engine_sound_replay, playing_a_paused_sound_goes_on_and_a_stopped_one_starts_over);
#ifdef NMO_HAS_CHECKPOINTS
REGISTER_TEST(engine_sound_replay, rollback_restores_where_the_fade_started);
#endif
TEST_MAIN_END()
