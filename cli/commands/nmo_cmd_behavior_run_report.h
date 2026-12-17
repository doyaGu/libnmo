#ifndef NMO_CMD_BEHAVIOR_RUN_REPORT_H
#define NMO_CMD_BEHAVIOR_RUN_REPORT_H

#include "../nmo_cli_record.h"
#include "nmo_run_checkpoint.h"

#include <stdio.h>

#ifdef NMO_HAS_PHYSICS_IVP
#include "engine/nmo_physics_ivp.h"

bool run_report_ivp(yyjson_mut_doc *doc, yyjson_mut_val *root, yyjson_mut_val *gameplay,
                    const run_gameplay_t *progress, const nmo_engine_t *engine,
                    const nmo_physics_ivp_t *physics, const float *view, uint32_t mode);
#endif

/* Compare in bounded chunks so a caller can stream two runs through a pipe. */
bool run_vm_frame(FILE *stream, bool record, const nmo_engine_t *engine);
char *run_label_dup(const nmo_engine_t *engine, nmo_object_id_t id);
bool run_add_failure(nmo_cli_record_t *rec, const nmo_engine_t *engine);
bool run_add_unknown(nmo_cli_record_t *rec, const nmo_engine_t *engine,
                     const run_progress_t *progress);
bool run_add_missing_operations(nmo_cli_record_t *rec, const nmo_engine_t *engine);
bool run_add_active_scripts(nmo_cli_record_t *rec, const nmo_engine_t *engine);

#endif
