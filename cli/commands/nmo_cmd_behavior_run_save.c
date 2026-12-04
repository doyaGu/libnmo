/**
 * @file nmo_cmd_behavior_run_save.c
 * @brief Live engine export/save wiring for `nmo behavior run --save`.
 */

#include "nmo_cmd_behavior_run_save.h"
#include "../nmo_cli_common.h"

#include "core/nmo_parse.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void run_save_args_init(run_save_args_t *save)
{
    if (save == NULL) {
        return;
    }
    memset(save, 0, sizeof(*save));
    save->dep_mode = NMO_ENGINE_EXPORT_DEPS_DEFAULT;
}

void run_save_args_dispose(run_save_args_t *save)
{
    if (save == NULL) {
        return;
    }
    free(save->include_ids);
    memset(save, 0, sizeof(*save));
}

static bool match_opt(
    const char *token,
    const char *name,
    const char **out_eq_value)
{
    *out_eq_value = NULL;
    if (strcmp(token, name) == 0) {
        return true;
    }
    size_t len = strlen(name);
    if (strncmp(token, name, len) == 0 && token[len] == '=') {
        *out_eq_value = token + len + 1;
        return true;
    }
    return false;
}

static int take_string_value(
    int argc,
    char **argv,
    int index,
    const char *name,
    const char *eq_value,
    const char **out_val)
{
    if (eq_value != NULL) {
        *out_val = eq_value;
        return 1;
    }
    if (index + 1 >= argc) {
        fprintf(stderr, "Error: %s requires a value\n", name);
        return -1;
    }
    *out_val = argv[index + 1];
    return 2;
}

static bool append_include_id(run_save_args_t *save, nmo_object_id_t id)
{
    if (save->include_count >= save->include_cap) {
        size_t new_cap = save->include_cap != 0u ? save->include_cap * 2u : 8u;
        if (new_cap < save->include_cap || new_cap > SIZE_MAX / sizeof(*save->include_ids)) {
            return false;
        }
        nmo_object_id_t *grown = (nmo_object_id_t *)realloc(
            save->include_ids, new_cap * sizeof(*save->include_ids));
        if (grown == NULL) {
            return false;
        }
        save->include_ids = grown;
        save->include_cap = new_cap;
    }
    save->include_ids[save->include_count++] = id;
    return true;
}

static bool parse_include_list(run_save_args_t *save, const char *list)
{
    if (list == NULL || list[0] == '\0') {
        fprintf(stderr, "Error: --save-include requires one or more object IDs\n");
        return false;
    }

    const char *p = list;
    while (true) {
        const char *comma = strchr(p, ',');
        size_t len = comma != NULL ? (size_t)(comma - p) : strlen(p);
        if (len == 0u || len >= 32u) {
            fprintf(stderr, "Error: Invalid --save-include object ID in '%s'\n", list);
            return false;
        }
        char buf[32];
        memcpy(buf, p, len);
        buf[len] = '\0';

        nmo_object_id_t id = NMO_OBJECT_ID_NONE;
        if (nmo_parse_object_id(buf, &id) != NMO_OK || id == NMO_OBJECT_ID_NONE) {
            fprintf(stderr, "Error: Invalid --save-include object ID '%s'\n", buf);
            return false;
        }
        if (!append_include_id(save, id)) {
            fprintf(stderr, "Error: Out of memory parsing --save-include\n");
            return false;
        }
        if (comma == NULL) {
            break;
        }
        p = comma + 1;
    }
    return true;
}

static bool parse_deps_mode(run_save_args_t *save, const char *value)
{
    if (strcmp(value, "default") == 0) {
        save->dep_mode = NMO_ENGINE_EXPORT_DEPS_DEFAULT;
    } else if (strcmp(value, "none") == 0) {
        save->dep_mode = NMO_ENGINE_EXPORT_DEPS_NONE;
    } else if (strcmp(value, "full") == 0) {
        save->dep_mode = NMO_ENGINE_EXPORT_DEPS_FULL;
    } else {
        fprintf(stderr, "Error: --save-deps must be default, none, or full\n");
        return false;
    }
    save->dep_mode_given = true;
    return true;
}

int run_save_parse_opt(int argc, char **argv, int index, void *user)
{
    run_save_args_t *save = (run_save_args_t *)user;
    if (save == NULL || index < 0 || index >= argc) {
        return 0;
    }
    const char *tok = argv[index];
    const char *eq = NULL;

    if (match_opt(tok, "--save", &eq)) {
        const char *val = NULL;
        int consumed = take_string_value(argc, argv, index, "--save", eq, &val);
        if (consumed < 0) {
            return -1;
        }
        if (val[0] == '\0') {
            fprintf(stderr, "Error: --save requires a non-empty file path\n");
            return -1;
        }
        save->path = val;
        return consumed;
    }
    if (match_opt(tok, "--save-include", &eq)) {
        const char *val = NULL;
        int consumed = take_string_value(argc, argv, index, "--save-include", eq, &val);
        if (consumed < 0) {
            return -1;
        }
        save->any_save_opt = true;
        return parse_include_list(save, val) ? consumed : -1;
    }
    if (match_opt(tok, "--save-deps", &eq)) {
        const char *val = NULL;
        int consumed = take_string_value(argc, argv, index, "--save-deps", eq, &val);
        if (consumed < 0) {
            return -1;
        }
        save->any_save_opt = true;
        return parse_deps_mode(save, val) ? consumed : -1;
    }

    static const struct {
        const char *name;
        uint32_t flag;
    } flag_opts[] = {
        {"--save-include-dynamic", NMO_ENGINE_EXPORT_INCLUDE_DYNAMIC},
        {"--save-runtime-flags", NMO_ENGINE_EXPORT_INCLUDE_RUNTIME_FLAGS},
        {"--save-no-hooks", NMO_ENGINE_EXPORT_NO_SAVE_HOOKS},
        {"--save-skip-unmodeled", NMO_ENGINE_EXPORT_SKIP_UNMODELED},
        {"--save-allow-opaque-shift", NMO_ENGINE_EXPORT_ALLOW_OPAQUE_CHUNK_SHIFT},
    };
    for (size_t i = 0u; i < sizeof(flag_opts) / sizeof(flag_opts[0]); ++i) {
        if (match_opt(tok, flag_opts[i].name, &eq)) {
            if (eq != NULL) {
                fprintf(stderr, "Error: %s does not accept a value\n", flag_opts[i].name);
                return -1;
            }
            save->export_flags |= flag_opts[i].flag;
            save->any_save_opt = true;
            return 1;
        }
    }
    return 0;
}

bool run_save_validate(const run_save_args_t *save, bool has_pool)
{
    if (save == NULL) {
        return true;
    }
    if (save->any_save_opt && save->path == NULL) {
        fprintf(stderr, "Error: --save-* options require --save <path>\n");
        return false;
    }
    if (save->dep_mode_given && save->include_count == 0u) {
        fprintf(stderr, "Error: --save-deps requires --save-include\n");
        return false;
    }
    if (save->path != NULL && has_pool) {
        fprintf(stderr, "Error: --save cannot be used with --pool\n");
        return false;
    }
    return true;
}

static int exit_code_for_save_error(nmo_status_t status)
{
    switch (status) {
    case NMO_ERR_NOT_FOUND:
        return NMO_CLI_EXIT_NOT_FOUND;
    case NMO_ERR_INVALID_ARGUMENT:
        return NMO_CLI_EXIT_ARG_ERROR;
    case NMO_ERR_FILE_NOT_FOUND:
    case NMO_ERR_CANT_OPEN_FILE:
    case NMO_ERR_CANT_READ_FILE:
    case NMO_ERR_CANT_WRITE_FILE:
        return NMO_CLI_EXIT_IO_ERROR;
    default:
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }
}

bool run_save_execute(
    nmo_engine_t *engine,
    const run_save_args_t *save,
    nmo_engine_export_stats_t *out_stats,
    int *io_exit_code)
{
    if (out_stats != NULL) {
        memset(out_stats, 0, sizeof(*out_stats));
    }
    if (engine == NULL || save == NULL || save->path == NULL ||
        io_exit_code == NULL || *io_exit_code != NMO_CLI_EXIT_SUCCESS) {
        return false;
    }

    nmo_engine_export_options_t export_opts = nmo_engine_export_options_default();
    export_opts.flags = save->export_flags;

    nmo_engine_export_dependencies_t deps_cfg;
    memset(&deps_cfg, 0, sizeof(deps_cfg));
    if (save->include_count > 0u) {
        export_opts.include_ids = save->include_ids;
        export_opts.include_count = save->include_count;
        deps_cfg.mode = save->dep_mode;
        export_opts.dependencies = &deps_cfg;
    }

    nmo_status_t st = nmo_engine_save_file(engine, save->path, &export_opts, NULL, out_stats);
    if (st != NMO_OK) {
        if (st == NMO_ERR_NOT_FOUND && save->include_count > 0u) {
            fprintf(stderr, "Error: --save-include object ID not found in engine (%s)\n",
                    nmo_error_string(st));
        } else {
            fprintf(stderr, "Error: Failed to save engine state to %s (%s)\n",
                    save->path, nmo_error_string(st));
        }
        *io_exit_code = exit_code_for_save_error(st);
        return false;
    }
    return true;
}

bool run_save_add_record(
    nmo_cli_record_t *rec,
    const run_save_args_t *save,
    const nmo_engine_export_stats_t *stats,
    bool saved)
{
    if (!saved || rec == NULL || save == NULL || save->path == NULL || stats == NULL) {
        return true;
    }
    nmo_cli_record_t *obj = nmo_cli_record_object(rec, "save");
    if (obj == NULL) {
        return false;
    }
    bool ok = nmo_cli_record_str(obj, "path", "Saved file", save->path);
    ok = ok && nmo_cli_record_uint(
        obj, "exported_objects", "Exported objects", stats->exported_objects);
    ok = ok && nmo_cli_record_uint(
        obj, "state_objects", "State objects", stats->state_objects);
    ok = ok && nmo_cli_record_uint(
        obj, "raw_chunk_objects", "Raw chunk objects", stats->raw_chunk_objects);
    ok = ok && nmo_cli_record_uint(
        obj, "skipped_dynamic", "Skipped dynamic", stats->skipped_dynamic);
    ok = ok && nmo_cli_record_uint(
        obj, "skipped_unmodeled", "Skipped unmodeled", stats->skipped_unmodeled);
    ok = ok && nmo_cli_record_uint(
        obj, "unremappable_raw_chunks", "Unremappable raw chunks",
        stats->unremappable_raw_chunks);
    ok = ok && nmo_cli_record_uint(
        obj, "manager_chunks", "Manager chunks", stats->manager_chunks);
    ok = ok && nmo_cli_record_uint(
        obj, "plugin_deps", "Plugin dependencies", stats->plugin_deps);
    ok = ok && nmo_cli_record_uint(
        obj, "included_files", "Included files", stats->included_files);
    return ok;
}
