/**
 * @file view_audio.h
 * @brief The engine's voices through SDL3 audio streams.
 */

#ifndef NMO_VIEW_AUDIO_H
#define NMO_VIEW_AUDIO_H

#include "engine/nmo_engine.h"
#include <SDL3/SDL_events.h>

typedef struct view_audio view_audio_t;

/* Keeps listening for playback devices when the default cannot be opened. */
view_audio_t *view_audio_open(void);
void view_audio_close(view_audio_t *audio);
SDL_AudioDeviceID view_audio_device_id(const view_audio_t *audio);
void view_audio_device_event(view_audio_t *audio, const SDL_AudioDeviceEvent *event);
/* Start, follow and stop a stream for each voice the engine has now. */
void view_audio_play(view_audio_t *audio, nmo_engine_t *engine);
/* Scale everything the device plays by `gain` (1 as the voices have it, 0 silent). */
void view_audio_set_gain(view_audio_t *audio, float gain);

#endif /* NMO_VIEW_AUDIO_H */
