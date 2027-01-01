/**
 * @file nmo_cmd_behavior_run.h
 * @brief `nmo behavior run`: a document's behavior graphs run frame by frame
 */

#ifndef NMO_CMD_BEHAVIOR_RUN_H
#define NMO_CMD_BEHAVIOR_RUN_H

#include "nmo_behavior_run.h"

/** Gives the CLI its `behavior run` command; call before nmo_cli_main. */
void nmo_run_register_command(void);

#endif /* NMO_CMD_BEHAVIOR_RUN_H */
