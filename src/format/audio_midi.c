/** Standard MIDI files, format 0 and synchronous format 1, PPQN timing.
 * A small sine synthesizer for hosts without an instrument bank. */
#include "format/nmo_audio.h"
#include "core/nmo_allocator_util.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct midi_event {
    uint32_t tick, order, tempo;
    uint16_t key;
    uint8_t velocity;
} midi_event_t;

typedef struct midi_track {
    const uint8_t *at, *end;
    uint32_t tick;
    uint8_t status;
} midi_track_t;

static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static bool variable(midi_track_t *track, uint32_t *out)
{
    *out = 0;
    for (int i = 0; i < 4 && track->at < track->end; i++) {
        uint8_t byte = *track->at++;
        *out = (*out << 7) | (byte & 127u);
        if (byte < 128) return true;
    }
    return false;
}

static bool parse_track(midi_track_t *t, midi_event_t *events, size_t *count)
{
    while (t->at < t->end) {
        uint32_t delta;
        if (!variable(t, &delta) || delta > UINT32_MAX - t->tick || t->at == t->end) return false;
        t->tick += delta;
        uint8_t status = *t->at;
        if (status >= 128) {
            t->at++;
            t->status = status < 0xf0 ? status : 0;
        } else {
            status = t->status;
            if (!status) return false;
        }
        midi_event_t ev = {.tick = t->tick, .order = (uint32_t)*count, .key = UINT16_MAX};
        if (status == 0xff || status == 0xf0 || status == 0xf7) {
            if (t->at == t->end) return false;
            uint8_t kind = status == 0xff ? *t->at++ : 0;
            uint32_t len;
            if (!variable(t, &len) || (size_t)(t->end - t->at) < len) return false;
            if (kind == 0x51 && len == 3)
                ev.tempo = ((uint32_t)t->at[0] << 16) | ((uint32_t)t->at[1] << 8) | t->at[2];
            t->at += len;
            if (kind == 0x2f) break;
            if (!ev.tempo) continue;
        } else {
            unsigned command = status >> 4;
            if (command == 15 || t->at == t->end || *t->at >= 128) return false;
            uint8_t note = *t->at++;
            if (command == 12 || command == 13) continue;
            if (t->at == t->end || *t->at >= 128) return false;
            uint8_t velocity = *t->at++;
            if (command != 8 && command != 9) continue;
            ev.key = (uint16_t)((status & 15) * 128 + note);
            ev.velocity = command == 9 ? velocity : 0;
        }
        events[(*count)++] = ev;
    }
    return true;
}

static int by_time(const void *a, const void *b)
{
    const midi_event_t *x = a, *y = b;
    if (x->tick != y->tick) return x->tick < y->tick ? -1 : 1;
    return x->order < y->order ? -1 : x->order > y->order;
}

static void render_note(int16_t *samples, uint16_t key, uint8_t velocity,
                        uint32_t start, uint32_t end)
{
    const double phase = (6.283185307179586 * 440 / 44100) * exp2(((int)(key % 128) - 69) / 12.0);
    for (uint32_t i = start; i < end; ++i) {
        double envelope = fmin(1, fmin((i-start)/110.0, (end-i)/220.0));
        double value = samples[i] + velocity * 32 * envelope * sin(phase * (i-start));
        samples[i] = (int16_t)fmax(-32768, fmin(32767, value));
    }
}

/* Duration queries and synthesis must use the same tempo map and rounding. */
static uint32_t midi_sequence(nmo_allocator_t *allocator, const uint8_t *bytes, size_t size,
                              nmo_audio_pcm_t *out)
{
    uint32_t result = 0;
    if (!allocator || !bytes || size < 14 || size > 16u*1024*1024 || memcmp(bytes, "MThd", 4) ||
        be32(bytes+4) != 6 || bytes[8] != 0 || bytes[9] > 1) return false;
    unsigned tracks = bytes[10]*256 + bytes[11], division = bytes[12]*256 + bytes[13];
    if (!tracks || !division || division >= 0x8000 || (bytes[9] == 0 && tracks != 1)) return false;
    /* Every recorded event occupies at least three bytes, even with running status. */
    midi_event_t *events = nmo_alloc(allocator, (size/3+1) * sizeof(*events), 0);
    if (!events) return false;
    size_t offset = 14, count = 0;
    uint32_t last = 0;
    for (unsigned t = 0; t < tracks; ++t) {
        if (size-offset < 8 || memcmp(bytes+offset, "MTrk", 4)) goto done;
        uint32_t len = be32(bytes+offset+4);
        offset += 8;
        if (len > size-offset) goto done;
        midi_track_t track = {.at = bytes+offset, .end = bytes+offset+len};
        if (!parse_track(&track, events, &count)) goto done;
        if (track.tick > last) last = track.tick;
        offset += len;
    }
    if (!count) goto done;
    qsort(events, count, sizeof(*events), by_time);
    events[count] = (midi_event_t){.tick = last, .key = UINT16_MAX};
    double frames = 0;
    uint32_t tempo = 500000, tick = 0;
    for (size_t i = 0; i <= count; ++i) {
        frames += (events[i].tick-tick) * (double)tempo * 0.0441 / division;
        if (frames > 44100.0 * 60 * 20) goto done;
        tick = events[i].tick;
        events[i].tick = (uint32_t)(frames + 0.5);
        if (events[i].tempo) tempo = events[i].tempo;
    }
    last = events[count].tick;
    if (!last) goto done;
    if (!out) {
        result = last;
        goto done;
    }
    int16_t *samples = nmo_alloc_zeroed_array(allocator, last, sizeof(*samples), 0);
    if (!samples) goto done;
    const midi_event_t *notes[2048] = {0};
    for (size_t i = 0; i < count; ++i) {
        const midi_event_t *ev = &events[i];
        if (ev->key == UINT16_MAX) continue;
        const midi_event_t *prev = notes[ev->key];
        if (prev) render_note(samples, prev->key, prev->velocity, prev->tick, ev->tick);
        notes[ev->key] = ev->velocity ? ev : NULL;
    }
    for (int k = 0; k < 2048; ++k) {
        if (notes[k]) render_note(samples, notes[k]->key, notes[k]->velocity, notes[k]->tick, last);
    }
    *out = (nmo_audio_pcm_t){samples, last, 44100, 1};
    result = last;
done:
    nmo_free(allocator, events);
    return result;
}

float nmo_audio_midi_duration(nmo_allocator_t *allocator, const uint8_t *bytes, size_t size)
{
    return (float)(midi_sequence(allocator, bytes, size, NULL) * 1000.0 / 44100);
}

bool nmo_audio_render_midi(nmo_allocator_t *allocator, const uint8_t *bytes, size_t size, nmo_audio_pcm_t *out)
{
    if (!out) return false;
    *out = (nmo_audio_pcm_t){0};
    return midi_sequence(allocator, bytes, size, out) != 0;
}
