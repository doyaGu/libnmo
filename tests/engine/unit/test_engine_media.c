#include "engine_fixture.h"
#include "fail_once_allocator.h"
#include "engine/sdk/nmo_engine_bitmap.h"
#include "engine/sdk/nmo_engine_manager_sdk.h"
#include "engine/sdk/nmo_engine_midi.h"
#include "engine/sdk/nmo_engine_sound.h"
#include "engine/engine_internal.h"
#include "engine/kernel/entity3d/transform.h"
#include "engine/io/audio/audio_internal.h"
#include "engine/services/operations/operations_internal.h"
#include "engine/services/particles/particles_internal.h"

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

/* The files the engine loads, from the scratch directory */
static const char *resolve_scratch(void *user_data, const char *name)
{
    static char path[512];
    (void)user_data;
    int length = snprintf(path, sizeof(path), "%s/%s", NMO_TEST_SCRATCH_DIR, name);
    return length > 0 && (size_t)length < sizeof(path) ? path : NULL;
}

static void put_u32(uint8_t *at, uint32_t value)
{
    memcpy(at, &value, 4);
}

static uint32_t image_pixel(const nmo_engine_image_t *image, int x, int y)
{
    const uint8_t *p = &image->rgba[((size_t)y * (size_t)image->width + (size_t)x) * 4u];
    return (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2];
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
static void fail_after_render(nmo_engine_t *engine, void *state, nmo_engine_render_stage_t stage,
                              const nmo_engine_render_args_t *args)
{
    (void)engine;
    (void)args;
    fail_once_state_t *faults = *(fail_once_state_t **)state;
    if (faults && stage == NMO_ENGINE_RENDER_POST) faults->fail_at = faults->calls + 1;
}

TEST(engine_media, buffer_copies_survive_allocation_pressure)
{
    fail_once_state_t faults = {0};
    nmo_allocator_t allocator = fail_once_allocator(&faults);
    engine_fixture_t f;
    fixture_begin_document_with_allocator(&f, &allocator);
    nmo_object_id_t texture = fixture_create(&f, NMO_CID_TEXTURE, "Target");
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit_nop(&f, NULL);
    static const nmo_engine_manager_desc_t manager = {
        .name = "Copy fault", .state_size = sizeof(fail_once_state_t *), .render = fail_after_render,
    };
    void *state = NULL;
    ASSERT_EQ(NMO_OK, nmo_engine_register_manager(f.engine, &manager, NULL, &state));
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    nmo_engine_frame_t frame;
    ASSERT_EQ(NMO_OK, nmo_engine_render_frame(f.engine, &frame));
    (void)nmo_engine_bitmap_file_name(f.engine, texture);
    const float rect[] = {0, 0, 4, 4}, dest[] = {4, 4, 8, 8};
    faults.fail_at = faults.calls + 1;
    ASSERT_FALSE(nmo_engine_queue_bitmap_buffer_copy(f.engine, texture, rect, rect));
    ASSERT_TRUE(nmo_engine_queue_bitmap_buffer_copy(f.engine, texture, rect, dest));
    ASSERT_TRUE(nmo_engine_queue_bitmap_buffer_copy(f.engine, texture, dest, rect));

    /* Publishing a complete batch needs no second allocation. */
    *(fail_once_state_t **)state = &faults;
    ASSERT_EQ(NMO_OK, nmo_engine_render_frame(f.engine, &frame));
    ASSERT_EQ(faults.calls + 1, faults.fail_at);
    *(fail_once_state_t **)state = NULL;
    faults.fail_at = 0;
    ASSERT_EQ(2, frame.copy_count);
    ASSERT_EQ(texture, frame.copies[0].texture);
    ASSERT_EQ(0, memcmp(dest, frame.copies[0].dest, sizeof(dest)));
    ASSERT_EQ(0, memcmp(rect, frame.copies[1].dest, sizeof(rect)));
    ASSERT_EQ(NMO_OK, nmo_engine_render_frame(f.engine, &frame));
    ASSERT_EQ(0, frame.copy_count);
    fixture_end(&f);
}

TEST(engine_media, transparent_texture_clears_black_without_a_saved_color)
{
    write_key_bmp();
    engine_fixture_t f;
    fixture_begin_document(&f);
    nmo_object_id_t texture = key_texture(&f);
    ASSERT_TRUE(texture != 0);
    f.script_id = fixture_add_script(&f, "Script", &f.script_in);
    fixture_begin_edit(&f);
    fixture_commit_nop(&f, NULL);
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
    fixture_commit_nop(&f, NULL);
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
    fixture_commit_nop(&f, NULL);

    nmo_engine_material_t desc;
    ASSERT_TRUE(nmo_engine_material(f.engine, material, &desc));
    ASSERT_EQ(3, desc.texgen);
    ASSERT_EQ(nmo_engine_object_named(f.engine, "Referential", 0), desc.texgen_referential);
    fixture_end(&f);
}

static const eng_manager_desc_t *stock_sound_manager(const nmo_engine_t *engine)
{
    for (size_t i = 0; i < engine->managers.count; i++) {
        const eng_manager_desc_t *desc = NMO_ARRAY_DATA(eng_manager_t, &engine->managers)[i].desc;
        if (nmo_guid_equals(desc->guid, NMO_GUID(0xdce135f6, 0))) return desc;
    }
    return NULL;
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

TEST(engine_media, wave_sound_queries_the_manager_it_was_created_with)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t existing = create_sound(&f, 1000);
    nmo_object_id_t other_listener = fixture_create(&f, NMO_CID_3DENTITY, "Replacement Listener");
    ASSERT_TRUE(existing != 0 && other_listener != 0);
    fixture_commit_nop(&f, NULL);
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

#ifdef NMO_HAS_CHECKPOINTS
TEST(engine_media, rollback_restores_expired_sound_instances_and_their_source)
{
    engine_fixture_t f;
    fixture_begin(&f);
    f.region_capacity = 1024u * 1024u;
    nmo_object_id_t id = create_sound(&f, 10);
    fixture_commit_nop(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    eng_sound_t *sound = eng_sound(f.engine, id);
    ASSERT_NOT_NULL(sound);
    eng_sound_set_file(f.engine, sound, "parent.wav");
    eng_sound_placement_t placement = {.background = true};
    size_t begin = sizeof(placement.background);
    size_t end = offsetof(eng_sound_placement_t, attached);
    memset((unsigned char *)&placement + begin, 0xa5, end - begin);
    uint32_t key = eng_sound_play_instance(f.engine, sound, 0, &placement);
    ASSERT_TRUE(key != 0);
    const eng_sound_instance_t *saved = eng_audio_state(f.engine)->instances.data;
    for (size_t i = begin; i < end; ++i)
        ASSERT_EQ(0, ((const unsigned char *)&saved->placement)[i]);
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

TEST(engine_media, checked_sound_controls_reject_missing_targets_and_update_stopped_waves)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t wave = create_sound(&f, 100);
    fixture_commit_nop(&f, NULL);
    ASSERT_EQ(NMO_OK, nmo_engine_start(f.engine, NMO_ENGINE_START_ALL));
    ASSERT_FALSE(nmo_engine_sound_try_set_control(f.engine, 0, NMO_ENGINE_SOUND_GAIN, 0.5f));
    ASSERT_FALSE(nmo_engine_sound_try_set_control(f.engine, f.owner_id, NMO_ENGINE_SOUND_PITCH, 2));
    ASSERT_TRUE(nmo_engine_sound_try_set_control(f.engine, wave, NMO_ENGINE_SOUND_PITCH, 1.25f));
    ASSERT_TRUE(nmo_engine_sound_try_set_control(f.engine, wave, NMO_ENGINE_SOUND_PAN, -0.25f));
    float value;
    ASSERT_TRUE(nmo_engine_sound_read_control(f.engine, wave, NMO_ENGINE_SOUND_PITCH, &value));
    ASSERT_FLOAT_EQ(1.25f, value, 0);
    ASSERT_TRUE(nmo_engine_sound_read_control(f.engine, wave, NMO_ENGINE_SOUND_PAN, &value));
    ASSERT_FLOAT_EQ(-0.25f, value, 0);
    ASSERT_FALSE(nmo_engine_sound_is_playing(f.engine, wave));
    fixture_end(&f);
}

TEST(engine_media, switching_device_providers_clears_published_input_and_audio)
{
    engine_fixture_t f;
    fixture_begin(&f);
    nmo_object_id_t id = create_sound(&f, 1000);
    fixture_commit_nop(&f, NULL);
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
REGISTER_TEST(engine_media, wave_sound_queries_the_manager_it_was_created_with);
#ifdef NMO_HAS_CHECKPOINTS
REGISTER_TEST(engine_media, rollback_restores_expired_sound_instances_and_their_source);
#endif
REGISTER_TEST(engine_media, switching_device_providers_clears_published_input_and_audio);
REGISTER_TEST(engine_media, checked_sound_controls_reject_missing_targets_and_update_stopped_waves);
REGISTER_TEST(engine_media, buffer_copies_survive_allocation_pressure);
REGISTER_TEST(engine_media, transparent_texture_clears_black_without_a_saved_color);
REGISTER_TEST(engine_media, user_mipmaps_are_decoded_and_keyed);
REGISTER_TEST(engine_media, texgen_ref_material_reads_its_struct);
TEST_MAIN_END()
