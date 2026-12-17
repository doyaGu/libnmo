#include "sim_pool.h"

static const char *finish(sim_worker_t *worker, const sim_ops_t *ops, void *ctx,
                          sim_phase_t phase, uint64_t start)
{
    uint64_t end;
    if (!ops->clock_ns(&end) || end < start) return "clock_failed";
    worker->elapsed_ns[phase] += end - start;
    if (ops->report && (phase == SIM_MATERIALIZE || phase == SIM_ROLLBACK))
        return ops->report(ctx, phase, end - start);
    return NULL;
}

const char *sim_pool_execute(sim_worker_t *worker, const sim_ops_t *ops, void *ctx,
                             const sim_request_t *r)
{
    if (!worker || !ops || !ops->clock_ns || !ops->materialize || !ops->observe ||
        !r || !r->source || (unsigned)r->action > SIM_ADVANCE ||
        (r->action == SIM_ADVANCE) != (r->child != NULL) ||
        (r->child && !ops->capture) || (r->action == SIM_RESTORE) != (r->count == 0) ||
        (r->count && (!ops->apply || !ops->rollback || !r->inputs || !r->stride ||
                      r->count > SIZE_MAX / r->stride)))
        return "invalid_request";
    if (worker->retired) return "worker_retired";
    uint64_t start;
    if (!ops->clock_ns(&start)) return "clock_failed";
    uint32_t borrowed = 0;
    const char *error = ops->materialize(ctx, r->source, &borrowed);
    if (error) return error;
    error = finish(worker, ops, ctx, SIM_MATERIALIZE, start);
    if (error) return error;

    bool mutated = false;
    if (r->count) {
        if (!ops->clock_ns(&start)) return "clock_failed";
        const unsigned char *inputs = r->inputs;
        for (size_t i = 0; i < r->count; ++i) {
            bool changed = false;
            error = ops->apply(ctx, inputs + i * r->stride, &changed);
            mutated |= changed;
            if (error || (r->stop && r->stop(ctx, i + 1))) break;
        }
        const char *timing = finish(worker, ops, ctx, SIM_EXECUTE, start);
        if (!error) error = timing;
    }
    if (!error) {
        if (!ops->clock_ns(&start)) error = "clock_failed";
        else {
            error = ops->observe(ctx, r->output);
            const char *timing = finish(worker, ops, ctx, SIM_OBSERVE, start);
            if (!error) error = timing;
        }
    }
    if (!error && r->child) {
        /* Once capture succeeds the child exists. A missing timing sample
         * must never turn it into a failed, unpublished advance. */
        bool timed = ops->clock_ns(&start);
        error = ops->capture(ctx, r->child);
        if (timed) (void)finish(worker, ops, ctx, SIM_CAPTURE, start);
    }
    if (mutated && (r->action == SIM_PROBE || error)) {
        bool timed = ops->clock_ns(&start);
        const char *rollback = ops->rollback(ctx, r->source, borrowed);
        if (rollback) {
            worker->retired = true;
            return rollback;
        }
        const char *timing = timed ? finish(worker, ops, ctx, SIM_ROLLBACK, start) : "clock_failed";
        if (!error) error = timing;
    }
    return error;
}

const char *sim_pool_probe_batch(sim_worker_t *worker, const sim_ops_t *ops, void *ctx,
                                 const sim_request_t *requests, size_t count, size_t *completed)
{
    if (!completed || (!requests && count)) return "invalid_request";
    *completed = 0;
    for (size_t i = 0; i < count; ++i) {
        if (requests[i].action != SIM_PROBE) return "invalid_request";
        const char *error = sim_pool_execute(worker, ops, ctx, &requests[i]);
        if (error) return error;
        ++*completed;
    }
    return NULL;
}
