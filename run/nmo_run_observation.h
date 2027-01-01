#ifndef NMO_RUN_OBSERVATION_H
#define NMO_RUN_OBSERVATION_H

#include "nmo_engine.h"
#include <stdbool.h>
#include <string.h>

/* Resolve against the live name index for each observation. Ambiguous names,
 * lists and patterns still need the full walk in slot order. */
static inline nmo_object_id_t run_unique_observed(nmo_engine_t *engine, const char *patterns)
{
    if (!patterns || !*patterns || strpbrk(patterns, ",*")) return 0;
    return nmo_engine_unique_entity_named(engine, patterns);
}

static inline bool run_observe_matches(const char *patterns, const char *name)
{
    if (patterns == NULL || name == NULL) {
        return false;
    }
    for (const char *pattern = patterns; *pattern;) {
        const char *end = strchr(pattern, ',');
        size_t length = end != NULL ? (size_t)(end - pattern) : strlen(pattern);
        bool prefix = length > 0 && pattern[length - 1] == '*';
        size_t match_length = length - (prefix ? 1u : 0u);
        bool length_matches = prefix ? strlen(name) >= match_length : strlen(name) == match_length;
        if (length_matches && memcmp(name, pattern, match_length) == 0) {
            return true;
        }
        if (end == NULL) {
            break;
        }
        pattern = end + 1;
    }
    return false;
}

#ifdef NMO_HAS_CHECKPOINT_PROBE
#include "nmo_run_checkpoint.h"
#include "nmo_run_digest.h"
#include "engine/nmo_physics_ivp.h"

bool run_digest_state(const run_node_world_t *world, const nmo_physics_ivp_t *physics,
                      const char *patterns, run_pool_observation_t *out);
#endif
#endif
