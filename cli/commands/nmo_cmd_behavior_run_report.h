#ifndef NMO_CMD_BEHAVIOR_RUN_REPORT_H
#define NMO_CMD_BEHAVIOR_RUN_REPORT_H

#include "../nmo_cli_record.h"
#include "nmo_run_checkpoint.h"

#include <stdio.h>

/* Compare in bounded chunks so a caller can stream two runs through a pipe. */
bool run_vm_frame(FILE *stream, bool record, const nmo_engine_t *engine);
char *run_label_dup(const nmo_engine_t *engine, nmo_object_id_t id);
bool run_add_failure(nmo_cli_record_t *rec, const nmo_engine_t *engine);
bool run_add_unknown(nmo_cli_record_t *rec, const nmo_engine_t *engine,
                     const run_progress_t *progress);
bool run_add_missing_operations(nmo_cli_record_t *rec, const nmo_engine_t *engine);
bool run_add_active_scripts(nmo_cli_record_t *rec, const nmo_engine_t *engine);

#endif
