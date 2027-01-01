#include "nmo_run_scheduler.h"

#ifdef NMO_HAS_CHECKPOINT_PROBE
#include <stdlib.h>
#include <string.h>

/* Estimate timeouts for steer commands at one third of the requested frames,
 * with a minimum of 36. For lookahead, count both the step and probe frames. */
uint64_t run_pool_estimate_command_frames(char *const *commands, size_t count) {
    uint64_t frames = 0;
    for (size_t i = 0; i < count; ++i) {
        const char *s = strchr(commands[i], ' ');
        if (!s)
            continue;
        char *end = NULL;
        unsigned long long hold = strtoull(s + 1, &end, 10), after = 0;
        if (!strncmp(commands[i], "steer ", 6)) {
            uint64_t est = (uint64_t)hold / 3u;
            frames += est < 36u ? 36u : est;
        } else if (!strncmp(commands[i], "lookahead ", 10) && *end == ' ') {
            after = strtoull(end + 1, NULL, 10);
            frames += (uint64_t)hold + (uint64_t)after;
        } else {
            frames += (uint64_t)hold;
        }
    }
    return frames;
}
#endif
