/**
 * @file media_load.c
 * @brief Wave, texture and sprite loading blocks.
 */

#include "../../block_util.h"
#include "narratives.h"

#include "engine/sdk/nmo_engine_bitmap.h"
#include "engine/sdk/nmo_engine_sound.h"
#include "object/nmo_class_ids.h"

/* Sound Load's asynchronous load: the result it reports the frame after */
typedef struct sound_load_state {
    bool pending;
    bool loaded;
} sound_load_state_t;

static int cb_loader_ports(nmo_engine_block_t *b, uint32_t message)
{
    uint8_t unused;
    if (message != NMO_ENGINE_MSG_SETTINGSEDITED ||
        nmo_engine_block_get_local_value(b, 2, &unused, 0) != NMO_OK)
        return NMO_ENGINE_BR_OK;
    bool threaded = bb_local_int(b, 2, 0) != 0;
    int count = nmo_engine_block_input_count(b);
    if (threaded && count == 1 && !nmo_engine_block_append_input(b, "Kill Thread")) {
        return NMO_ENGINE_BR_GENERICERROR;
    }
    if (!threaded && count == 2) nmo_engine_block_detach_input(b, 1);
    return NMO_ENGINE_BR_OK;
}

static int cb_sound_load(nmo_engine_block_t *b, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_RESET || message == NMO_ENGINE_MSG_DETACH) {
        sound_load_state_t *state = nmo_engine_block_state(b, 0);
        if (state != NULL) *state = (sound_load_state_t){0};
    }
    return cb_loader_ports(b, message);
}

/*
 * Sound Load (SoundLoader): the sound file into the target sound, which
 * stops (CKWaveSound::SetSoundFileName, then SetFileStreaming): Out, or
 * Failed when it is not a sound file. With "Use asynchonized loading" the
 * load thread's result comes on a later frame; the engine has it the next.
 */
static int bb_sound_load(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t sound = nmo_engine_block_target(b);
    if (!nmo_engine_sound_get_settings(engine, sound, NULL)) {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    sound_load_state_t *state = (sound_load_state_t *)nmo_engine_block_state(b, sizeof(*state));
    if (state == NULL) {
        return NMO_ENGINE_BR_GENERICERROR;
    }
    int32_t async = 0;
    nmo_engine_block_get_local_value(b, 2, &async, sizeof(async));
    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bool loaded = nmo_engine_sound_load(engine, sound, bb_input_c_string(b, 0));
        if (async == 0) {
            bb_activate_output(b, loaded ? 0 : 1);
            return NMO_ENGINE_BR_OK;
        }
        state->pending = true;
        state->loaded = loaded;
        return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    }
    if (nmo_engine_block_input_count(b) > 1 && bb_input_active(b, 1)) {
        state->pending = false; /* the thread stopped */
        return NMO_ENGINE_BR_OK;
    }
    if (async != 0 && state->pending) {
        state->pending = false;
        bb_activate_output(b, state->loaded ? 0 : 1);
        return NMO_ENGINE_BR_OK;
    }
    return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
}

/*
 * Texture Load (TextureLoader): the image file into a slot of the target
 * texture, which gets that many slots (CKBitmapData::LoadSlotImage); Error
 * when the file is not there or the texture plays a movie.
 */
static int bb_texture_load(nmo_engine_block_t *b)
{
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    nmo_object_id_t texture = nmo_engine_block_target(b);
    if (!nmo_engine_bitmap_exists(engine, texture)) {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    if (!bb_input_active(b, 0)) {
        return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    }
    bb_deactivate_input(b, 0);
    const char *name = bb_input_c_string(b, 0);
    if (name == NULL || name[0] == '\0') {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    int32_t slot = bb_input_int(b, 1, 0);
    if (!nmo_engine_bitmap_load(engine, texture, name, slot)) {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    if (nmo_engine_block_output_parameter_count(b) > 0) {
        nmo_engine_block_set_output_value(b, 0, &texture, sizeof(texture));
    }
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/*
 * sprite Load (SpriteLoader, not in Ballance's Narratives.dll; ported from
 * the SDK's): the image file into a slot of the target sprite
 * (CKSprite::LoadImage), which takes the image's size, and on slot 0 shows
 * the whole of it (its source rect). Error when the file is not there or
 * cannot be read as an image.
 */
static int bb_sprite_load(nmo_engine_block_t *b)
{
    nmo_object_id_t target = nmo_engine_block_target(b);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    if (nmo_engine_object_class(engine, target) != NMO_CID_SPRITE ||
        !nmo_engine_bitmap_exists(engine, target)) {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_PARAMETERERROR;
    }
    if (!bb_input_active(b, 0)) {
        return NMO_ENGINE_BR_ACTIVATENEXTFRAME;
    }
    bb_deactivate_input(b, 0);
    const char *name = bb_input_c_string(b, 0);
    int32_t slot = bb_input_int(b, 1, 0);
    if (!nmo_engine_sprite_load_image(engine, target, name, slot)) {
        bb_activate_output(b, 1);
        return NMO_ENGINE_BR_OK;
    }
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

static const nmo_engine_block_desc_t blocks[] = {
    {NMO_GUID_INIT(0x02bc537c, 0x147c22e0), "Sound Load", bb_sound_load, cb_sound_load, NULL},
    {NMO_GUID_INIT(0x00e85ab1, 0x312a731c), "Texture Load", bb_texture_load, cb_loader_ports, NULL},
    {NMO_GUID_INIT(0x00e85ae1, 0x317a771c), "sprite Load", bb_sprite_load, cb_loader_ports, NULL},
};

nmo_status_t bb_virtools_register_narratives_media(nmo_engine_t *engine)
{
    return bb_register_blocks(engine, blocks, sizeof(blocks) / sizeof(blocks[0]));
}
