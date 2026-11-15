/**
 * @file nmo_cmd_behavior_run_uses.h
 * @brief nmo behavior run --record-uses: what blocks did with messages and arrays.
 *
 * The evidence a static model lacks for keys computed at run time: per block
 * (by its path of names), the messages it sent and to whom, the waits a
 * message ended, the data arrays its target held when it ran, and the
 * scripts an Activate/Deactivate/Execute Script block switched. Written as a
 * Lua chunk returning a list, for Model:annotate().
 */

#ifndef NMO_CMD_BEHAVIOR_RUN_USES_H
#define NMO_CMD_BEHAVIOR_RUN_USES_H

#include "nmo_engine.h"

#include <stdbool.h>

typedef struct run_uses run_uses_t;

run_uses_t *run_uses_create(void);
void run_uses_event(run_uses_t *uses, const nmo_engine_t *engine, const nmo_engine_event_t *event);
/* False (message printed) when the file cannot be written */
bool run_uses_write(const run_uses_t *uses, const char *path);
void run_uses_free(run_uses_t *uses);

#endif /* NMO_CMD_BEHAVIOR_RUN_USES_H */
