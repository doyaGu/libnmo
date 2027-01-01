/**
 * @file nmo_cli_main.h
 * @brief The CLI as a function, for the programs built on it
 */

#ifndef NMO_CLI_MAIN_H
#define NMO_CLI_MAIN_H

#ifdef __cplusplus
extern "C" {
#endif

/** Runs one nmo command line; returns the process's exit code. */
int nmo_cli_main(int argc, char **argv);

#ifdef __cplusplus
}
#endif

#endif /* NMO_CLI_MAIN_H */
