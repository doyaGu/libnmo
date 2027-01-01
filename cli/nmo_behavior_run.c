/**
 * @file nmo_behavior_run.c
 * @brief `nmo behavior run`, passed on to the program that has an engine
 */

#include "nmo_behavior_run.h"
#include "commands/nmo_cmd_behavior.h"
#include "commands/nmo_cmd_behavior_internal.h"

static const nmo_cli_behavior_run_t *g_behavior_run;

void nmo_cli_set_behavior_run(const nmo_cli_behavior_run_t *command)
{
    g_behavior_run = command;
}

bool nmo_cli_has_behavior_run(void)
{
    return g_behavior_run != NULL;
}

static int no_engine(void)
{
    fprintf(stderr, "Error: behavior run requires Engine. This nmo has the file tools alone; libnmo-bb builds the one that runs documents.\n");
    return NMO_CLI_EXIT_ARG_ERROR;
}

int nmo_cmd_behavior_run(int argc, char **argv, const nmo_cli_global_opts_t *global)
{
    return g_behavior_run ? g_behavior_run->run(argc, argv, global) : no_engine();
}

int nmo_cmd_behavior_run_in_session(nmo_cmd_ctx_t *ctx, int argc, char **argv)
{
    return g_behavior_run ? g_behavior_run->run_in_session(ctx, argc, argv) : no_engine();
}
