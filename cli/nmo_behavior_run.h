/**
 * @file nmo_behavior_run.h
 * @brief The seam between the CLI and the program that runs behavior graphs
 *
 * The CLI works on files and links no engine. A program with one gives the
 * implementation of `nmo behavior run` before it calls nmo_cli_main; without
 * it the command says that it needs the engine.
 */

#ifndef NMO_BEHAVIOR_RUN_H
#define NMO_BEHAVIOR_RUN_H

#include "nmo_command_registry.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nmo_cli_behavior_run {
    nmo_cli_action_handler_t run;
    nmo_cli_group_session_handler_t run_in_session; /* In the REPL's open document */
} nmo_cli_behavior_run_t;

/** `command` must outlive the CLI; NULL takes the command away. */
void nmo_cli_set_behavior_run(const nmo_cli_behavior_run_t *command);

bool nmo_cli_has_behavior_run(void);

#ifdef __cplusplus
}
#endif

#endif /* NMO_BEHAVIOR_RUN_H */
