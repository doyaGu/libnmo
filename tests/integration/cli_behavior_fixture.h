/* Shared CLI behavior run fixtures and checkpoint test registration. */
#ifndef NMO_TEST_CLI_BEHAVIOR_FIXTURE_H
#define NMO_TEST_CLI_BEHAVIOR_FIXTURE_H

#include "nmo_types.h"

typedef enum run_fixture_kind {
    RUN_UNKNOWN, RUN_LOOP, RUN_OPERATION, RUN_OK
} run_fixture_kind_t;

typedef struct run_result {
    char output[32768];
    int exit_code;
} run_result_t;

void write_run_fixture(const char *path, run_fixture_kind_t kind, nmo_object_id_t *out_behavior);
void write_text_file(const char *path, const char *text);
run_result_t run_cli(const char *args);
run_result_t run_cli_stdout(const char *args);

#ifdef NMO_HAS_CHECKPOINT_PROBE
void register_cli_behavior_checkpoint_tests(void);
#endif

#endif
