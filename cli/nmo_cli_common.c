/**
 * @file nmo_cli_common.c
 * @brief CLI global options parsing and common utilities
 */

#include "nmo_cli_common.h"
#include "nmo_tool_common.h"
#include "nmo_opt.h"
#include "type/nmo_type_query.h"
#include "io/nmo_artifact_fs.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "../src/platform/platform.h"

typedef struct cli_staged_stream {
    FILE *stream;
    char *temp_path;
    char *final_path;
    struct cli_staged_stream *next;
} cli_staged_stream_t;

static cli_staged_stream_t *g_cli_staged_streams = NULL;

static bool cli_is_path_separator(char c) {
    return c == '/' || c == '\\';
}

static char *cli_build_staged_temp_path(const char *final_path, unsigned long pid, unsigned long seq) {
    size_t name_start = 0u;
    for (size_t i = 0u; final_path[i] != '\0'; ++i) {
        if (cli_is_path_separator(final_path[i])) {
            name_start = i + 1u;
        }
    }
    const char *base = final_path + name_start;
    if (name_start == 0u) {
        return nmo_tool_strdup_fmt(".%s.%lu.%lu.tmp", base, pid, seq);
    }
    return nmo_tool_strdup_fmt("%.*s.%s.%lu.%lu.tmp",
                               (int)name_start, final_path, base, pid, seq);
}

static FILE *cli_create_staged_temp_stream(const char *final_path, char **out_temp_path) {
    *out_temp_path = NULL;
    unsigned long pid = nmo_platform_process_id();
    unsigned long seed = (unsigned long)(nmo_platform_ticks() & 0xFFFFFFFFu);
    for (unsigned long attempt = 0u; attempt < 64u; ++attempt) {
        char *temp_path = cli_build_staged_temp_path(
            final_path, pid, (seed + attempt * 7919u) & 0xFFFFFFFFu);
        if (!temp_path) {
            return NULL;
        }
        FILE *fp = NULL;
        int made = nmo_platform_stream_create_new(temp_path, final_path, false, &fp);
        if (made == 0) {
            *out_temp_path = temp_path;
            return fp;
        }
        free(temp_path);
        if (made < 0) {
            return NULL;
        }
    }
    return NULL;
}

static cli_staged_stream_t *cli_take_staged_stream(FILE *stream) {
    cli_staged_stream_t **link = &g_cli_staged_streams;
    while (*link != NULL) {
        if ((*link)->stream == stream) {
            cli_staged_stream_t *found = *link;
            *link = found->next;
            return found;
        }
        link = &(*link)->next;
    }
    return NULL;
}

static int nmo_cli_stream_isatty(FILE *stream) {
    return (stream == stdout || stream == stderr) && nmo_platform_is_terminal(stream);
}

void nmo_cli_global_opts_init(nmo_cli_global_opts_t *opts) {
    if (!opts) {
        return;
    }
    memset(opts, 0, sizeof(*opts));
    opts->struct_size = sizeof(*opts);
    opts->format = NMO_CLI_FORMAT_TEXT;
    opts->color_mode = NMO_CLI_COLOR_AUTO;
    opts->verbosity = 0;
}

/**
 * Parse format string to enum
 */
static bool parse_format(const char *str, nmo_cli_format_t *out) {
    if (!str || !out) {
        return false;
    }
    if (nmo_tool_streq_ci(str, "text")) {
        *out = NMO_CLI_FORMAT_TEXT;
        return true;
    }
    if (nmo_tool_streq_ci(str, "json")) {
        *out = NMO_CLI_FORMAT_JSON;
        return true;
    }
    if (nmo_tool_streq_ci(str, "json-pretty") || nmo_tool_streq_ci(str, "pretty")) {
        *out = NMO_CLI_FORMAT_JSON_PRETTY;
        return true;
    }
    return false;
}

/**
 * Parse color mode string to enum
 */
static bool parse_color_mode(const char *str, nmo_cli_color_mode_t *out) {
    if (!str || !out) {
        return false;
    }
    if (nmo_tool_streq_ci(str, "auto")) {
        *out = NMO_CLI_COLOR_AUTO;
        return true;
    }
    if (nmo_tool_streq_ci(str, "always") || nmo_tool_streq_ci(str, "yes")) {
        *out = NMO_CLI_COLOR_ALWAYS;
        return true;
    }
    if (nmo_tool_streq_ci(str, "never") || nmo_tool_streq_ci(str, "no")) {
        *out = NMO_CLI_COLOR_NEVER;
        return true;
    }
    return false;
}

static bool add_plugin_path(nmo_cli_global_opts_t *opts, const char *path) {
    if (opts->plugin_count >= NMO_CLI_MAX_PLUGINS) {
        fprintf(stderr, "Error: Too many --plugin options (at most %d)\n",
                NMO_CLI_MAX_PLUGINS);
        return false;
    }
    opts->plugin_paths[opts->plugin_count++] = path;
    return true;
}

/**
 * Match @p arg against a value option spelled @p long_name or @p short_name
 * ("--name value", "--name=value", "-s value").
 *
 * @return Tokens consumed (1 or 2), 0 when @p arg is a different option,
 *         or -1 when the value is missing (message printed).
 */
static int match_value_opt(int argc, char **argv, int i,
                           const char *long_name, const char *short_name,
                           const char **out_value) {
    const char *arg = argv[i];
    size_t long_len = strlen(long_name);
    if (strncmp(arg, long_name, long_len) == 0 && arg[long_len] == '=') {
        *out_value = arg + long_len + 1;
        return 1;
    }
    if (strcmp(arg, long_name) != 0 &&
        (short_name == NULL || strcmp(arg, short_name) != 0)) {
        return 0;
    }
    if (i + 1 >= argc) {
        fprintf(stderr, "Error: %s requires a value\n", arg);
        return -1;
    }
    *out_value = argv[i + 1];
    return 2;
}

static bool is_flag(const char *arg, const char *long_name, const char *short_name) {
    return strcmp(arg, long_name) == 0 ||
           (short_name != NULL && strcmp(arg, short_name) == 0);
}

/**
 * Parse one global option at argv[i].
 *
 * After the action only output and loading options are accepted: -o,
 * --batch, -h and -V must come before the group.
 *
 * @return Tokens consumed, 0 when argv[i] is not a global option, -1 on error.
 */
static int parse_global_opt(int argc, char **argv, int i,
                            nmo_cli_global_opts_t *opts, bool after_action) {
    const char *arg = argv[i];
    const char *value = NULL;
    int n = 0;

    if (is_flag(arg, "--verbose", "-v")) {
        opts->verbosity++;
        return 1;
    }
    if (is_flag(arg, "--quiet", "-q")) {
        opts->quiet = true;
        opts->verbosity--;
        return 1;
    }
    if (is_flag(arg, "--fail-on-warning", NULL)) {
        opts->fail_on_warning = true;
        return 1;
    }
    if (is_flag(arg, "--strict", NULL)) {
        opts->strict_mode = true;
        return 1;
    }
    if ((n = match_value_opt(argc, argv, i, "--format", "-f", &value)) != 0) {
        if (n > 0 && !parse_format(value, &opts->format)) {
            fprintf(stderr, "Error: Invalid format '%s'\n", value);
            return -1;
        }
        return n;
    }
    if ((n = match_value_opt(argc, argv, i, "--color", NULL, &value)) != 0) {
        if (n > 0 && !parse_color_mode(value, &opts->color_mode)) {
            fprintf(stderr, "Error: Invalid color mode '%s'\n", value);
            return -1;
        }
        return n;
    }
    if ((n = match_value_opt(argc, argv, i, "--plugin", NULL, &value)) != 0) {
        if (n > 0 && !add_plugin_path(opts, value)) {
            return -1;
        }
        return n;
    }
    if (after_action) {
        return 0;
    }

    if (is_flag(arg, "--help", "-h")) {
        opts->show_help = true;
        return 1;
    }
    if (is_flag(arg, "--version", "-V")) {
        opts->show_version = true;
        return 1;
    }
    if (is_flag(arg, "--batch", NULL)) {
        opts->batch_mode = true;
        return 1;
    }
    if ((n = match_value_opt(argc, argv, i, "--output", "-o", &value)) != 0) {
        if (n > 0) {
            opts->output_path = value;
        }
        return n;
    }
    return 0;
}

int nmo_cli_parse_global_opts(int argc, char **argv, nmo_cli_global_opts_t *opts) {
    if (!opts) {
        return -1;
    }
    nmo_cli_global_opts_init(opts);

    int i = 1; /* Skip program name */
    while (i < argc) {
        /* "--" ends global options; a non-option is the command group */
        if (strcmp(argv[i], "--") == 0) {
            return i + 1;
        }
        if (argv[i][0] != '-') {
            return i;
        }

        int n = parse_global_opt(argc, argv, i, opts, false);
        if (n < 0) {
            return -1;
        }
        if (n == 0) {
            /* Unknown option: the dispatcher reports it */
            return i;
        }
        i += n;
    }

    return i;
}

int nmo_cli_parse_trailing_global_opt(int argc, char **argv, int index,
                                      void *opts) {
    if (opts == NULL || index < 0 || index >= argc) {
        return 0;
    }
    return parse_global_opt(argc, argv, index,
                            (nmo_cli_global_opts_t *)opts, true);
}

typedef struct cli_fallback_chain {
    nmo_opt_fallback_fn inner;
    void *inner_user;
    nmo_cli_global_opts_t *global;
} cli_fallback_chain_t;

static int cli_fallback_dispatch(int argc, char **argv, int index, void *user) {
    cli_fallback_chain_t *chain = (cli_fallback_chain_t *)user;
    if (chain->inner != NULL) {
        int consumed = chain->inner(argc, argv, index, chain->inner_user);
        if (consumed != 0) {
            return consumed;
        }
    }
    return chain->global != NULL
        ? nmo_cli_parse_trailing_global_opt(argc, argv, index, chain->global)
        : 0;
}

int nmo_cli_parse_args(int argc, char **argv,
                       const nmo_opt_def_t *defs, size_t def_count,
                       nmo_opt_result_t *result,
                       nmo_cli_global_opts_t *global) {
    cli_fallback_chain_t chain = {
        .inner = result->fallback,
        .inner_user = result->fallback_user,
        .global = global,
    };
    result->fallback = (chain.inner || chain.global) ? cli_fallback_dispatch : NULL;
    result->fallback_user = &chain;
    int rc = nmo_opt_parse(argc, argv, defs, def_count, result);
    result->fallback = chain.inner;
    result->fallback_user = chain.inner_user;
    return rc < 0 ? NMO_CLI_EXIT_ARG_ERROR : NMO_CLI_EXIT_SUCCESS;
}

void nmo_cli_print_missing_output(const nmo_cli_global_opts_t *opts,
                                  const char *message) {
    fprintf(stderr, "Error: %s\n", message);
    if (opts && opts->output_path) {
        fprintf(stderr,
                "Note: '-o %s' before the command group only redirects the report; "
                "put -o after the action to name the saved file.\n",
                opts->output_path);
    }
}

bool nmo_cli_should_colorize(const nmo_cli_global_opts_t *opts, FILE *stream) {
    if (!opts || !stream) {
        return false;
    }
    switch (opts->color_mode) {
    case NMO_CLI_COLOR_ALWAYS:
        return true;
    case NMO_CLI_COLOR_NEVER:
        return false;
    case NMO_CLI_COLOR_AUTO:
    default:
        return nmo_cli_stream_isatty(stream) != 0;
    }
}

FILE *nmo_cli_get_output_stream(const nmo_cli_global_opts_t *opts, char **out_error) {
    if (!opts) {
        if (out_error) {
            *out_error = nmo_tool_strdup("Invalid options");
        }
        return NULL;
    }

    if (!opts->output_path) {
        return stdout;
    }

    int kind = nmo_platform_path_kind(opts->output_path);
    if (kind == 0 || kind == 1) {
        char *temp_path = NULL;
        FILE *fp = cli_create_staged_temp_stream(opts->output_path, &temp_path);
        if (!fp) {
            if (out_error) {
                *out_error = nmo_tool_strdup_fmt("Cannot open '%s' for writing", opts->output_path);
            }
            return NULL;
        }

        cli_staged_stream_t *staged =
            (cli_staged_stream_t *)calloc(1u, sizeof(*staged));
        char *final_copy = staged ? nmo_tool_strdup(opts->output_path) : NULL;
        if (!staged || !final_copy) {
            fclose(fp);
            (void)nmo_platform_remove(temp_path);
            free(temp_path);
            free(final_copy);
            free(staged);
            if (out_error) {
                *out_error = nmo_tool_strdup("Out of memory");
            }
            return NULL;
        }

        staged->stream = fp;
        staged->temp_path = temp_path;
        staged->final_path = final_copy;
        staged->next = g_cli_staged_streams;
        g_cli_staged_streams = staged;
        return fp;
    }

    FILE *fp = fopen(opts->output_path, "w");
    if (!fp) {
        if (out_error) {
            *out_error = nmo_tool_strdup_fmt("Cannot open '%s' for writing", opts->output_path);
        }
        return NULL;
    }
    return fp;
}

nmo_cli_stream_status_t nmo_cli_finish_output_stream_ex(const nmo_cli_global_opts_t *opts,
                                                         FILE *stream,
                                                         bool commit) {
    if (!stream) {
        return NMO_CLI_STREAM_OK;
    }

    int prior_err = errno;
    errno = 0;
    int flush_rc = fflush(stream);
    int flush_err = errno;
    bool ok = (flush_rc == 0) && !ferror(stream);
    cli_staged_stream_t *staged = cli_take_staged_stream(stream);
    if (staged != NULL) {
        if (fclose(stream) != 0) {
            ok = false;
        }
        if (commit && ok) {
            if (nmo_platform_replace(staged->temp_path, staged->final_path, false) != 0) {
                (void)nmo_platform_remove(staged->temp_path);
                ok = false;
            }
        } else {
            (void)nmo_platform_remove(staged->temp_path);
        }
        free(staged->temp_path);
        free(staged->final_path);
        free(staged);
        return ok ? NMO_CLI_STREAM_OK : NMO_CLI_STREAM_ERROR;
    }

    if (opts && opts->output_path && stream != stdout && stream != stderr) {
        if (fclose(stream) != 0) {
            ok = false;
        }
        return ok ? NMO_CLI_STREAM_OK : NMO_CLI_STREAM_ERROR;
    }

    if (ok) {
        return NMO_CLI_STREAM_OK;
    }

    int err = (flush_rc != 0 && flush_err != 0) ? flush_err : prior_err;
    if (stream == stdout && (!opts || !opts->output_path) &&
        nmo_platform_is_broken_pipe_error(err)) {
        clearerr(stream);
        return NMO_CLI_STREAM_BROKEN_PIPE;
    }
    return NMO_CLI_STREAM_ERROR;
}

bool nmo_cli_finish_output_stream(const nmo_cli_global_opts_t *opts, FILE *stream, bool commit) {
    return nmo_cli_finish_output_stream_ex(opts, stream, commit) == NMO_CLI_STREAM_OK;
}

bool nmo_cli_close_output_stream(const nmo_cli_global_opts_t *opts, FILE *stream) {
    return nmo_cli_finish_output_stream(opts, stream, true);
}

const char *nmo_cli_class_name_from_id(nmo_context_t *ctx, nmo_class_id_t class_id) {
    return nmo_type_query_class_name_from_id(nmo_context_get_type_registry(ctx), class_id);
}

nmo_class_id_t nmo_cli_class_id_from_name(nmo_context_t *ctx, const char *name) {
    return nmo_type_query_class_id_from_name(nmo_context_get_type_registry(ctx), name);
}

nmo_class_id_t nmo_cli_class_get_parent(nmo_context_t *ctx, nmo_class_id_t class_id) {
    return nmo_type_query_class_get_parent(nmo_context_get_type_registry(ctx), class_id);
}

bool nmo_cli_class_is_derived_from(nmo_context_t *ctx, nmo_class_id_t class_id, nmo_class_id_t base_id) {
    return nmo_type_query_class_is_derived_from(nmo_context_get_type_registry(ctx), class_id, base_id);
}
