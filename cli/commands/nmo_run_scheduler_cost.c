#include "nmo_run_scheduler.h"

#ifdef NMO_HAS_CHECKPOINT_PROBE
#include "nmo_run_scheduler_internal.h"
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

/* Compare the original load-balanced plan with a replay-free placement for
 * an entire batch. A single hot parent must not serialize a wide frontier.
 * Only probe batches with neither pins nor holds are eligible. The scheduler
 * lock protects presence while planning. Eviction before the job runs still
 * goes through the normal verified restore/replay path. */
void run_pool_balance_resident(scheduler_t *p, job_t **jobs, size_t count, yyjson_mut_val *replies)
{
    uint64_t load[MAX_WORKERS], limit = 0;
    for (uint32_t i = 0; i < p->count; ++i) {
        load[i] = p->lanes[i].backlog;
        if (load[i] > limit) limit = load[i];
    }
    for (size_t i = 0; i < count; ++i) {
        job_t *job = jobs[i];
        logical_t *source = job->source;
        uint32_t origin = source->origin;
        if (origin >= p->count || p->lanes[origin].retired ||
            !(source->present & ~source->forget_mask & (1u << origin))) return;
        if (load[job->lane->index] < job->estimate) return;
        load[job->lane->index] -= job->estimate;
    }
    for (size_t i = 0; i < count; ++i) {
        job_t *job = jobs[i];
        uint32_t origin = job->source->origin;
        uint64_t work = job->command_cost;
        if (work > limit - load[origin]) return;
        load[origin] += work;
    }
    /* No allocation or failure past here. Replies already contain a worker
       field and match the original submission order. */
    for (uint32_t i = 0; i < p->count; ++i) p->lanes[i].backlog = load[i];
    size_t i, n;
    yyjson_mut_val *entry;
    yyjson_mut_arr_foreach(replies, i, n, entry) {
        job_t *job = jobs[i];
        job->lane = &p->lanes[job->source->origin];
        job->estimate = job->command_cost;
        yyjson_mut_set_uint(yyjson_mut_obj_get(entry, "worker"), job->lane->index);
    }
}
#endif
