/** @file nmo_audio.h In-memory audio decoding for sound resources. */
#ifndef NMO_AUDIO_H
#define NMO_AUDIO_H

#include "core/nmo_allocator.h"
#include <stdint.h>

#define NMO_AUDIO_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_AUDIO_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nmo_audio_pcm {
    int16_t *samples; /**< Interleaved signed PCM. Release with nmo_free(allocator, samples). */
    uint32_t frames;
    uint32_t rate;
    uint16_t channels;
} nmo_audio_pcm_t;

/** Decode Ogg Vorbis, or MP3 when built with mpg123. */
NMO_API bool nmo_audio_decode(nmo_allocator_t *allocator, const uint8_t *bytes, size_t size,
                              nmo_audio_pcm_t *out);

/** Playback time in milliseconds without rendering. Zero for unknown lengths. */
NMO_API float nmo_audio_midi_duration(nmo_allocator_t *allocator, const uint8_t *bytes, size_t size);

/** Render a standard format 0/1 MIDI sequence with a simple sine instrument.
 * Output is mono at 44100 Hz. Timing follows tempo changes and PPQN. */
NMO_API bool nmo_audio_render_midi(nmo_allocator_t *allocator, const uint8_t *bytes, size_t size,
                                  nmo_audio_pcm_t *out);

#ifdef __cplusplus
}
#endif
#endif
