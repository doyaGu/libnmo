/**
 * @file nmo_cmd_behavior_run_save.h
 * @brief CLI option parsing, execution, and reporting for `nmo behavior run --save`.
 */

#ifndef NMO_CMD_BEHAVIOR_RUN_SAVE_H
#define NMO_CMD_BEHAVIOR_RUN_SAVE_H

#include "../nmo_cli_record.h"
#include "engine/nmo_engine_export.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct run_save_args {
    const char *path;
    nmo_object_id_t *include_ids;
    size_t include_count;
    size_t include_cap;
    nmo_engine_export_dependency_mode_t dep_mode;
    bool dep_mode_given;
    uint32_t export_flags;
    bool any_save_opt;
} run_save_args_t;

void run_save_args_init(run_save_args_t *save);
void run_save_args_dispose(run_save_args_t *save);

/* nmo_opt_fallback_fn parsing --save and --save-* options. */
int run_save_parse_opt(int argc, char **argv, int index, void *user);

bool run_save_validate(const run_save_args_t *save, bool has_pool);

/* Export and save live engine state when save->path is set and *io_exit_code == 0.
   Returns true iff a save actually succeeded. */
bool run_save_execute(
    nmo_engine_t *engine,
    const run_save_args_t *save,
    nmo_engine_export_stats_t *out_stats,
    int *io_exit_code);

/* Attach a nested "save" summary object to `rec` when `saved` is true. */
bool run_save_add_record(
    nmo_cli_record_t *rec,
    const run_save_args_t *save,
    const nmo_engine_export_stats_t *stats,
    bool saved);

#endif /* NMO_CMD_BEHAVIOR_RUN_SAVE_H */
