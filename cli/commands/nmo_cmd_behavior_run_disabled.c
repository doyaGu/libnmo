#include "nmo_cmd_behavior.h"
#include "nmo_cmd_behavior_internal.h"

int nmo_cmd_behavior_run(int argc, char **argv, const nmo_cli_global_opts_t *global)
{
    (void)global;
    return nmo_cmd_behavior_run_in_session(NULL, argc, argv);
}

int nmo_cmd_behavior_run_in_session(nmo_cmd_ctx_t *ctx, int argc, char **argv)
{
    (void)ctx;
    (void)argc;
    (void)argv;
    fprintf(stderr, "Error: behavior run requires Engine. Rebuild with -DNMO_BUILD_ENGINE=ON.\n");
    return NMO_CLI_EXIT_ARG_ERROR;
}
