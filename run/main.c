/* nmo with the engine and the block packs: the file tools and `behavior run` */

#include "nmo_cli_main.h"
#include "nmo_cmd_behavior_run.h"

#ifdef NMO_RUN_IVP_MESSAGES
#include <ivp/base/ivp_message.h>

#include <stdio.h>

static void ivp_diagnostic(const char *text, void *userdata)
{
    (void)userdata;
    fputs(text, stderr);
}
#endif

int main(int argc, char **argv)
{
#ifdef NMO_RUN_IVP_MESSAGES
    /* Keep process-wide IVP statistics out of stdout's JSON control stream. */
    ivp_set_message_output(ivp_diagnostic, NULL);
#endif
    nmo_run_register_command();
    return nmo_cli_main(argc, argv);
}
