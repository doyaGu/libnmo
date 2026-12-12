/* MIDI cases share the media fixtures and the engine_media test runner. */
#pragma once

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

TEST(engine_media, midi_input_disconnection_discards_notes_and_messages)
{
    engine_fixture_t f;
    fixture_begin(&f);
#ifdef NMO_HAS_CHECKPOINTS
    f.region_capacity = 1024u * 1024u;
#endif
    nmo_object_id_t read = fixture_block(&f, GUID_READ_MIDI, "Read");
    nmo_object_id_t pressed = fixture_block(&f, GUID_NOP, "Pressed");
    ASSERT_TRUE(read != 0 && pressed != 0);
    fixture_link(&f, f.script_in, BLOCK_IN(&f, read, 0), 0);
    fixture_link(&f, BLOCK_OUT(&f, read, 0), BLOCK_IN(&f, pressed, 0), 0);
    fixture_input_int(&f, BLOCK_PIN(&f, read, 0), 2);
    fixture_commit(&f, NULL);

    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_EQ(-1, nmo_engine_midi_input_port(f.engine));
    nmo_engine_set_midi_input_devices(f.engine, 2);
    ASSERT_EQ(0, nmo_engine_midi_input_port(f.engine));
    nmo_engine_midi_request_input_port(f.engine, 1);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1, nmo_engine_midi_input_port(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_set_midi_input_connections(f.engine, (uint8_t[]){1, 1, 0}, 3));
    ASSERT_EQ(NMO_OK, nmo_engine_midi_input(f.engine, 0x00643c92u, 10));
    ASSERT_EQ(NMO_OK, nmo_engine_set_midi_input_connections(f.engine, (uint8_t[]){0, 1, 0}, 3));
    ASSERT_EQ(1, nmo_engine_midi_input_port(f.engine));
    ASSERT_TRUE(nmo_engine_midi_note_active(f.engine, 60, 2));
#ifdef NMO_HAS_CHECKPOINTS
    nmo_region_image_t *connected = nmo_region_image_create(f.engine->runtime_region);
    ASSERT_NOT_NULL(connected);
#endif

    nmo_engine_set_midi_input_devices(f.engine, 1);
    ASSERT_EQ(-1, nmo_engine_midi_input_port(f.engine));
    ASSERT_FALSE(nmo_engine_midi_note_active(f.engine, 60, 2));
    ASSERT_EQ(NMO_ERR_INVALID_STATE, nmo_engine_midi_input(f.engine, 0x00643c92u, 11));
    ASSERT_EQ(NMO_OK, nmo_engine_set_midi_input_connections(f.engine, (uint8_t[]){1, 0, 1}, 3));
    ASSERT_EQ(-1, nmo_engine_midi_input_port(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_set_midi_input_connections(f.engine, (uint8_t[]){0, 1, 1}, 3));
    ASSERT_EQ(1, nmo_engine_midi_input_port(f.engine));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(0u, runs(&f, pressed));

    ASSERT_EQ(NMO_OK, nmo_engine_midi_input(f.engine, 0x00643c92u, 12));
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, pressed));
#ifdef NMO_HAS_CHECKPOINTS
    ASSERT_EQ(NMO_OK, nmo_memory_region_restore(f.engine->runtime_region, connected));
    ASSERT_EQ(1, nmo_engine_midi_input_port(f.engine));
    ASSERT_TRUE(nmo_engine_midi_note_active(f.engine, 60, 2));
    ASSERT_EQ(0u, runs(&f, pressed));
    nmo_engine_midi_request_input_port(f.engine, 2);
    ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    ASSERT_EQ(1u, runs(&f, pressed));
    ASSERT_EQ(-1, nmo_engine_midi_input_port(f.engine)); /* Slot 2 was absent in the checkpoint. */
    nmo_region_image_destroy(connected);
#endif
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
        sound->duration = 50.0f;
        eng_midi_sound_pause(sound);
        const nmo_engine_midi_voice_t *voices = nmo_engine_midi_voices(f.engine, &count);
        ASSERT_EQ(1u, count);
        ASSERT_TRUE(voices[0].paused);
        ASSERT_EQ(NMO_OK, nmo_memory_region_restore(f.engine->runtime_region, root));
        ASSERT_EQ(ENG_MIDI_PLAYING, sound->state);
        ASSERT_TRUE(sound->duration == 0.0f);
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
    static const uint8_t midi[] = {
        'M','T','h','d', 0,0,0,6, 0,0, 0,1, 0,96, 'M','T','r','k', 0,0,0,11,
        0,0x90,69,100, 96,69,0, 0,0xff,0x2f,0};
    ASSERT_EQ(sizeof(midi), fwrite(midi, 1, sizeof(midi), song));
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
    ASSERT_TRUE(nmo_engine_midi_sound_control(f.engine, sound, NMO_ENGINE_MIDI_PLAY));
    for (int i = 0; i < 24; ++i) ASSERT_EQ(NMO_OK, nmo_engine_step(f.engine, 20.0f));
    nmo_engine_midi_voices(f.engine, &count);
    ASSERT_EQ(1u, count);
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
