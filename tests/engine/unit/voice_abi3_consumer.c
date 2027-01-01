/* Voice declarations from ac6ffd75. Compile separately from the current engine
 * header so array indexing uses the layout of an already-built consumer. */
#include "nmo_types.h"

typedef struct nmo_engine nmo_engine_t;
typedef struct nmo_engine_voice {
    uint32_t key;
    nmo_object_id_t sound;
    const char *file;
    uint32_t start;
    float position, gain, pitch, pan;
    bool loop, paused;
    uint32_t type;
    float priority, cone[3], min_distance, max_distance;
    bool mute_after_max;
    float world_position[3], world_direction[3];
} nmo_engine_voice_t;

NMO_API const nmo_engine_voice_t *nmo_engine_voices(nmo_engine_t *engine, size_t *out_count);

bool abi3_reads_wave_and_instance(nmo_engine_t *engine, nmo_object_id_t sound)
{
    size_t count = 0;
    const nmo_engine_voice_t *voices = nmo_engine_voices(engine, &count);
    return count == 2 && voices != NULL && voices[0].sound == sound && voices[0].key == sound &&
           voices[1].sound == sound && voices[1].key != sound && voices[1].gain == 0.8f;
}
