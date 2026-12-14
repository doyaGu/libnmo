/* The program and its scratch space are host-owned. The only persistent
 * execution state is the scheduler's canonical state in the world. */
#include "../../engine_internal.h"

/* These mirrors change only after a successful world-bit transition or
 * during initial binding. No mutable pointer into the world survives here. */
void eng_vm_note_extra(eng_vm_plan_t *plan, uint32_t ordinal, bool on, bool waiting)
{
    if (waiting) {
        if (on) ++plan->waiting_count;
        else --plan->waiting_count;
        return;
    }
    uint64_t *word = &plan->extra_active[(ordinal >> 6) - 1];
    uint64_t mask = UINT64_C(1) << (ordinal & 63);
    if (on) {
        *word |= mask;
        ++plan->active_count;
    } else {
        *word &= ~mask;
        --plan->active_count;
    }
}

void eng_vm_note_links(eng_vm_plan_t *plan, uint32_t head, bool on)
{
    while (head) {
        uint32_t i = head - 1;
        head = plan->proto.edges[i].next_source;
        uint64_t *word = i < 64 ? &plan->pulses : &plan->extra_pulses[(i >> 6) - 1];
        uint64_t mask = UINT64_C(1) << (i & 63);
        /* During binding a new head can already have an initialized tail. */
        if (((*word & mask) != 0) == on) break;
        *word ^= mask;
        if (i >= 64) {
            if (on) ++plan->pulse_count;
            else --plan->pulse_count;
        }
    }
}
