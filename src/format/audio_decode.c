#include "format/nmo_audio.h"
#include <limits.h>
#include <string.h>

#ifdef NMO_HAS_MPG123
#include <mpg123.h>
#endif

#define STB_VORBIS_NO_STDIO
#define STB_VORBIS_NO_PUSHDATA_API
#if defined(_MSC_VER)
#pragma warning(push)
/* The first seek probe initializes mid before the second probe uses it. */
#pragma warning(disable: 4244 4456 4457 4701)
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wtautological-compare"
#pragma GCC diagnostic ignored "-Wunused-function"
#if !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#endif
#endif
#include "stb/stb_vorbis.c"
#if defined(_MSC_VER)
#pragma warning(pop)
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

/* The engine caches decoded waves. Bound each entry independently of any
 * duration or sample count stored in the container. */
#define PCM_LIMIT (256u * 1024u * 1024u)

#ifdef NMO_HAS_MPG123
static bool decode_mp3(nmo_allocator_t *allocator, const uint8_t *data, size_t size,
                       nmo_audio_pcm_t *pcm)
{
    mpg123_handle *decoder = mpg123_new(NULL, NULL);
    if (!decoder) return false;
    int status = mpg123_open_feed(decoder);
    if (status == MPG123_OK) status = mpg123_feed(decoder, data, size);
    size_t used = 0, capacity = 0;
    uint8_t buffer[16384];
    while (status == MPG123_OK) {
        size_t bytes = 0;
        status = mpg123_read(decoder, buffer, sizeof(buffer), &bytes);
        if (status == MPG123_NEW_FORMAT) {
            long rate;
            int channels, encoding;
            if (mpg123_getformat(decoder, &rate, &channels, &encoding) != MPG123_OK ||
                rate <= 0 || rate > 384000 || (channels != 1 && channels != 2) ||
                encoding != MPG123_ENC_SIGNED_16 ||
                (used && (rate != pcm->rate || channels != pcm->channels))) break;
            pcm->rate = (uint32_t)rate;
            pcm->channels = (uint16_t)channels;
            status = MPG123_OK;
        }
        if (bytes > PCM_LIMIT - used) { status = MPG123_ERR; break; }
        if (used + bytes > capacity) {
            size_t next = capacity ? 2 * capacity : sizeof(buffer);
            int16_t *samples = nmo_alloc(allocator, next, 0);
            if (!samples) { status = MPG123_ERR; break; }
            if (used) memcpy(samples, pcm->samples, used);
            if (pcm->samples) nmo_free(allocator, pcm->samples);
            pcm->samples = samples;
            capacity = next;
        }
        if (bytes) memcpy((uint8_t *)pcm->samples + used, buffer, bytes);
        used += bytes;
        if (!bytes && status == MPG123_OK && !pcm->rate) break;
    }
    mpg123_delete(decoder);
    if ((status != MPG123_DONE && status != MPG123_NEED_MORE) || !used || !pcm->channels) {
        if (pcm->samples) nmo_free(allocator, pcm->samples);
        *pcm = (nmo_audio_pcm_t){0};
        return false;
    }
    pcm->frames = (uint32_t)(used / (2u * pcm->channels));
    return pcm->frames != 0;
}
#endif

bool nmo_audio_decode(nmo_allocator_t *allocator, const uint8_t *bytes, size_t size, nmo_audio_pcm_t *out)
{
    if (!out) return false;
    *out = (nmo_audio_pcm_t){0};
    if (!allocator || !bytes || size < 4 || size > INT_MAX) return false;
#ifdef NMO_HAS_MPG123
    if (memcmp(bytes, "ID3", 3) == 0 || (bytes[0] == 0xff && (bytes[1] & 0xe0) == 0xe0))
        return decode_mp3(allocator, bytes, size, out);
#endif
    if (memcmp(bytes, "OggS", 4) != 0) return false;
    stb_vorbis *file = stb_vorbis_open_memory(bytes, (int)size, NULL, NULL);
    if (!file) return false;
    stb_vorbis_info info = stb_vorbis_get_info(file);
    unsigned frames = stb_vorbis_stream_length_in_samples(file);
    int channels = info.channels == 1 ? 1 : 2;
    if (info.sample_rate > 0 && info.sample_rate <= 384000 && frames &&
        frames <= PCM_LIMIT / (2u * channels)) {
        int16_t *samples = nmo_alloc(allocator, frames * channels * sizeof(int16_t), 0);
        if (samples) {
            int n = stb_vorbis_get_samples_short_interleaved(file, channels, samples, (int)frames * channels);
            if (n > 0) *out = (nmo_audio_pcm_t){samples, (uint32_t)n, info.sample_rate, (uint16_t)channels};
            else nmo_free(allocator, samples);
        }
    }
    stb_vorbis_close(file);
    return out->samples != NULL;
}
