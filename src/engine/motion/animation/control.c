/**
 * @file animation_control.c
 * @brief Live animation and character playback interfaces.
 */

#include "../../engine_internal.h"
#include "animation.h"
#include "animation_character.h"
#include "engine/sdk/nmo_engine_animation.h"
#include "engine/sdk/nmo_engine_character.h"

bool nmo_engine_animation_exists(const nmo_engine_t *engine, nmo_object_id_t animation)
{
    return engine != NULL && eng_animation_state(engine, animation) != NULL;
}

nmo_object_id_t nmo_engine_animation_character(const nmo_engine_t *engine, nmo_object_id_t animation)
{
    return engine != NULL ? eng_animation_character(engine, animation) : 0;
}

bool nmo_engine_animation_set_playback(nmo_engine_t *engine, nmo_object_id_t animation, uint32_t mask,
                                       uint32_t flags, float frame_rate)
{
    return engine != NULL && eng_animation_set_playback(engine, animation, mask, flags, frame_rate);
}

bool nmo_engine_animation_frame(nmo_engine_t *engine, nmo_object_id_t animation, float *out)
{
    return engine != NULL && out != NULL && eng_animation_frame(engine, animation, out);
}

bool nmo_engine_animation_step(nmo_engine_t *engine, nmo_object_id_t animation, float *out)
{
    return engine != NULL && out != NULL && eng_animation_current_step(engine, animation, out);
}

bool nmo_engine_animation_set_frame(nmo_engine_t *engine, nmo_object_id_t animation, float frame)
{
    return engine != NULL && eng_animation_set_frame(engine, animation, frame);
}

nmo_object_id_t nmo_engine_keyed_animation_part(nmo_engine_t *engine, nmo_object_id_t animation,
                                                nmo_object_id_t entity)
{
    return engine != NULL ? eng_keyed_animation_part(engine, animation, entity) : 0;
}

bool nmo_engine_object_animation_set_frame(nmo_engine_t *engine, nmo_object_id_t animation, float frame,
                                           bool force)
{
    return engine != NULL && eng_object_animation_set_frame(engine, animation, frame, force);
}

bool nmo_engine_animation_set_merge_factor(nmo_engine_t *engine, nmo_object_id_t animation, float factor)
{
    return engine != NULL && eng_animation_set_merge_factor(engine, animation, factor);
}

nmo_object_id_t nmo_engine_keyed_animation_merge(nmo_engine_t *engine, nmo_object_id_t first,
                                                 nmo_object_id_t second, bool intersection)
{
    return engine != NULL ? eng_keyed_animation_merge(engine, first, second, intersection) : 0;
}

nmo_status_t nmo_engine_character_add_animation(nmo_engine_t *engine, nmo_object_id_t character,
                                                nmo_object_id_t animation)
{
    return engine != NULL ? eng_character_add_animation(engine, character, animation)
                          : NMO_ERR_INVALID_ARGUMENT;
}

nmo_object_id_t nmo_engine_character_active_animation(nmo_engine_t *engine, nmo_object_id_t character)
{
    return engine != NULL ? eng_character_active_animation(engine, character) : 0;
}

bool nmo_engine_character_set_automatic(nmo_engine_t *engine, nmo_object_id_t character, bool automatic)
{
    return engine != NULL && eng_character_set_automatic(engine, character, automatic);
}

void nmo_engine_character_stop_automatic(nmo_engine_t *engine, nmo_object_id_t character)
{
    if (engine != NULL) eng_character_stop_automatic(engine, character);
}

nmo_status_t nmo_engine_character_set_next_animation(nmo_engine_t *engine, nmo_object_id_t character,
                                                     nmo_object_id_t animation, uint32_t mode, float length)
{
    return engine != NULL ? eng_character_set_next_animation_warp(engine, character, animation, mode, length)
                          : NMO_ERR_INVALID_ARGUMENT;
}

nmo_status_t nmo_engine_character_play_secondary(nmo_engine_t *engine, nmo_object_id_t character,
                                                 nmo_object_id_t animation, float frame, uint32_t mode,
                                                 float length, uint32_t loops)
{
    return engine != NULL
               ? eng_character_play_secondary_warp(engine, character, animation, frame, mode, length, loops)
               : NMO_ERR_INVALID_ARGUMENT;
}

nmo_status_t nmo_engine_character_stop_secondary(nmo_engine_t *engine, nmo_object_id_t character,
                                                 nmo_object_id_t animation, bool warp, float length)
{
    return engine != NULL ? eng_character_stop_secondary_warp(engine, character, animation, warp, length)
                          : NMO_ERR_INVALID_ARGUMENT;
}

bool nmo_engine_character_align_root(nmo_engine_t *engine, nmo_object_id_t character)
{
    return engine != NULL && eng_character_align_root(engine, character);
}

bool nmo_engine_character_set_animation_lod(nmo_engine_t *engine, nmo_object_id_t character, float lod)
{
    return engine != NULL && eng_character_set_animation_lod(engine, character, lod);
}

bool nmo_engine_character_set_floor_reference(nmo_engine_t *engine, nmo_object_id_t character,
                                              nmo_object_id_t floor)
{
    return engine != NULL && eng_character_set_floor_reference(engine, character, floor);
}

bool nmo_engine_animation_get_playback(const nmo_engine_t *engine, nmo_object_id_t animation,
                                       nmo_engine_animation_playback_t *out)
{
    const nmo_animation_state_t *state =
        engine != NULL ? eng_animation_playback_state(engine, animation) : NULL;
    if (state == NULL || out == NULL) return false;
    *out = (nmo_engine_animation_playback_t){
        .flags = state->flags,
        .frame_rate = state->frame_rate,
        .length = eng_animation_length(state),
    };
    return true;
}

bool nmo_engine_character_uses_animation(nmo_engine_t *engine, nmo_object_id_t character,
                                         nmo_object_id_t animation)
{
    if (engine == NULL || animation == 0) return false;
    if (animation == eng_character_active_animation(engine, character)) return true;
    const size_t count = eng_character_secondary_count(engine, character);
    for (size_t i = 0; i < count; ++i) {
        if (animation == eng_character_secondary_animation(engine, character, i)) return true;
    }
    return false;
}

bool nmo_engine_entity_ignore_animations(nmo_engine_t *engine, nmo_object_id_t entity, bool ignore,
                                         bool hierarchy)
{
    const int32_t index = engine != NULL ? eng_entity_index(engine, entity) : -1;
    if (index < 0) return false;
    eng_entity_ignore_animations(engine, index, ignore, hierarchy);
    return true;
}
