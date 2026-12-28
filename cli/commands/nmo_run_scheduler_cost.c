#include "nmo_run_scheduler.h"

#ifdef NMO_HAS_CHECKPOINT_PROBE
#include "nmo_run_scheduler_internal.h"
#include <stdlib.h>
#include <string.h>

/* A direct import and verification cost one estimated edge regardless of parent depth. */
uint64_t run_pool_replay_cost(const logical_t *node, uint32_t lane) {
    const logical_t *top = node;
    uint64_t edges = 0, ephemeral_edges = 0;
    while (!top->root && !((top->present | top->planned) & (1u << lane)) && top->parent) {
#ifdef NMO_COW_ENABLED
        if (top == node && node->view.transfer) return EDGE_COST;
#endif
        if (top != node && run_pool_atomic_load_bool(&top->view.ephemeral))
            ++ephemeral_edges;
        else
            ++edges;
        top = top->parent;
    }
    return (node->frame > top->frame ? node->frame - top->frame : 0) +
           edges * EDGE_COST + ephemeral_edges * EPHEMERAL_EDGE_COST;
}

/* Replaying a deep chain once warms that lane's cache for subsequent descendants.
 * Amortize large replay distances in lane selection so one hot lane cannot hoard
 * an entire deep frontier while idle lanes sit unused, while keeping selection
 * strictly monotonic in actual replay cost. */
static uint64_t effective_replay_cost(uint64_t replay) {
    if (replay <= REPLAY_AMORTIZE_START)
        return replay;
    return REPLAY_AMORTIZE_START + (replay - REPLAY_AMORTIZE_START) / REPLAY_AMORTIZE_DIV;
}

/* Choose the lane expected to finish this job first: its backlog plus amortized
 * replay cost. Ties prefer smaller actual replay, then the publisher, then rotate. */
run_pool_lane_t *run_pool_choose_lane(scheduler_t *p, yyjson_val *requested, logical_t *source,
                                      uint64_t *replay) {
    if (requested) {
        if (!yyjson_is_uint(requested) || yyjson_get_uint(requested) >= p->count)
            return NULL;
        run_pool_lane_t *lane = &p->lanes[yyjson_get_uint(requested)];
        *replay = run_pool_replay_cost(source, lane->index);
        return lane;
    }
    run_pool_lane_t *best = NULL;
    uint64_t best_score = 0, best_replay = 0;
#ifdef NMO_COW_ENABLED
    /* A structural edit can invalidate the entire portable schema. Prefer
     * a live copy while one exists. Explicit worker requests above still
     * exercise verified replay, as do evicted parents. */
    uint32_t resident = !source->root && !source->view.transfer &&
        source->view.transfer_status == NMO_ENGINE_TRANSFER_TOPOLOGY
        ? source->present & ~source->forget_mask : 0;
    for (uint32_t i = 0; resident && i < p->count; ++i)
        if (p->lanes[i].retired) resident &= ~(1u << i);
#endif
    for (uint32_t n = 0; n < p->count; ++n) {
        run_pool_lane_t *lane = &p->lanes[(p->cursor + n) % p->count];
        if (lane->retired)
            continue;
#ifdef NMO_COW_ENABLED
        if (resident && !(resident & (1u << lane->index))) continue;
#endif
        uint64_t cost = run_pool_replay_cost(source, lane->index);
        uint64_t score = lane->backlog + effective_replay_cost(cost);
        if (!best || score < best_score ||
            (score == best_score &&
             (cost < best_replay || (cost == best_replay && source->origin == lane->index)))) {
            best = lane;
            best_score = score;
            best_replay = cost;
        }
    }
    if (best)
        p->cursor = (best->index + 1) % p->count;
    *replay = best_replay;
    return best;
}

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

/* Unpinned, runnable batches only. Place single-replica parents first, then
 * spread the others across verified copies. Never count a planned replay
 * as a replica. The scheduler lock protects presence while planning, and
 * materialization still checks for eviction on the owning worker. */
void run_pool_balance_resident(scheduler_t *p, job_t **jobs, size_t count, yyjson_mut_val *replies)
{
    uint64_t load[MAX_WORKERS], limit = 0;
    uint32_t available = 0;
    for (uint32_t i = 0; i < p->count; ++i) {
        load[i] = p->lanes[i].backlog;
        if (load[i] > limit) limit = load[i];
        if (!p->lanes[i].retired) available |= 1u << i;
    }
    for (size_t i = 0; i < count; ++i) {
        job_t *job = jobs[i];
        if (load[job->lane->index] < job->estimate) return;
        load[job->lane->index] -= job->estimate;
    }
    uint8_t *placement = malloc(count);
    if (!placement) return;
    for (unsigned pass = 0; pass < 2; ++pass) {
        for (size_t i = 0; i < count; ++i) {
            job_t *job = jobs[i];
            logical_t *source = job->source;
            uint32_t mask = source->present & ~source->forget_mask & available;
            if (!mask) goto done;
            if (((mask & (mask - 1u)) != 0) != (pass != 0)) continue;
            uint32_t best = MAX_WORKERS;
            for (uint32_t lane = 0; lane < p->count; ++lane) {
                if (!(mask & (1u << lane))) continue;
                if (best == MAX_WORKERS || load[lane] < load[best] ||
                    (load[lane] == load[best] && lane == source->origin))
                    best = lane;
            }
            if (job->command_cost > limit - load[best]) goto done;
            load[best] += job->command_cost;
            placement[i] = (uint8_t)best;
        }
    }
    /* Only publish a complete plan within the original makespan. No child
     * is visible to a worker or a client before this loop completes. */
    for (uint32_t lane = 0; lane < p->count; ++lane) p->lanes[lane].backlog = load[lane];
    size_t i, n;
    yyjson_mut_val *entry;
    yyjson_mut_arr_foreach(replies, i, n, entry) {
        job_t *job = jobs[i];
        job->lane = &p->lanes[placement[i]];
        if (job->child) job->child->origin = placement[i];
        job->estimate = job->command_cost;
        yyjson_mut_set_uint(yyjson_mut_obj_get(entry, "worker"), job->lane->index);
    }
done:
    free(placement);
}
#endif
