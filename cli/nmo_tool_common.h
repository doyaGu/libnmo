#ifndef NMO_TOOL_COMMON_H
#define NMO_TOOL_COMMON_H

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Case-insensitive string compare (ASCII, locale-independent). */
int nmo_tool_stricmp(const char *a, const char *b);

/** Case-insensitive compare of at most `n` characters (ASCII, locale-independent). */
int nmo_tool_strnicmp(const char *a, const char *b, size_t n);

/** "<dir><separator><file>", no separator added when `dir` is empty or ends with one; malloc'd. */
char *nmo_tool_join_path(const char *dir, const char *file);

/** Returns true if a readable regular file exists at `path`. */
bool nmo_tool_file_exists(const char *path);

/**
 * Make the directory at `path` unless something is there already. -1 when
 * it cannot be made, with the system's reason in *out_reason (malloc'd,
 * free with free()) when out_reason is not NULL.
 */
int nmo_tool_ensure_directory(const char *path, char **out_reason);

/** Ensure `dir_path` exists; logs `"Error: <err_verb> '<dir>' (<reason>)\n"` on failure. */
bool nmo_tool_ensure_directory_logged(const char *dir_path, const char *err_verb);

typedef enum nmo_tool_read_file_status {
    NMO_TOOL_READ_OK = 0,
    NMO_TOOL_READ_OPEN_FAILED,
    NMO_TOOL_READ_EMPTY,
    NMO_TOOL_READ_TOO_LARGE,
    NMO_TOOL_READ_NOMEM,
    NMO_TOOL_READ_IO_ERROR,
} nmo_tool_read_file_status_t;

/**
 * Read a whole binary file into a malloc'd buffer (free with free()).
 * On `NMO_TOOL_READ_TOO_LARGE`, `*out_size` still receives the observed size.
 * On open/seek/stat failure, `*out_errno` receives the captured `errno`.
 */
nmo_tool_read_file_status_t nmo_tool_read_file_alloc(
    const char *path,
    size_t max_bytes,
    bool allow_empty,
    bool nul_terminate,
    uint8_t **out_data,
    size_t *out_size,
    int *out_errno);

/**
 * Read a file via nmo_tool_read_file_alloc() and print standardized errors on failure.
 * Returns `NMO_CLI_EXIT_SUCCESS`, `NMO_CLI_EXIT_IO_ERROR`, or `NMO_CLI_EXIT_INTERNAL_ERROR`.
 */
int nmo_tool_read_file_logged(
    const char *path,
    size_t max_bytes,
    bool allow_empty,
    bool nul_terminate,
    const char *label,
    uint8_t **out_data,
    size_t *out_size);

/** Case-insensitive equality check (ASCII, locale-independent). */
bool nmo_tool_streq_ci(const char *a, const char *b);

/** Simple wildcard matcher supporting '*' and '?' (case-insensitive ASCII). */
bool nmo_tool_match_wildcard_ci(const char *pattern, const char *value);

/**
 * Glob matching with capture groups (case-insensitive ASCII).
 *
 * Each '*' captures the text it matched; '?' matches one character without
 * capturing. On a match, *out_captures receives a malloc'd array holding one
 * malloc'd string per '*' (NULL when the pattern has no stars) and
 * *out_capture_count its length. Release it with nmo_tool_captures_free().
 * A NULL or empty pattern matches everything with zero captures.
 *
 * @return true if pattern matches value; false on mismatch or allocation failure
 */
bool nmo_tool_wildcard_capture_ci(const char *pattern, const char *value,
                                  char ***out_captures,
                                  size_t *out_capture_count);

/** Free an array returned by nmo_tool_wildcard_capture_ci (NULL is ignored). */
void nmo_tool_captures_free(char **captures, size_t count);

/**
 * Template substitution for batch rename.
 *
 * Placeholders: {0} = full_match, {1}-{N} = captures[0]-captures[N-1].
 * Literal braces: {{ produces {, }} produces }.
 *
 * @return A malloc'd result of exactly the needed size, or NULL when the
 *         template is NULL, malformed, references a missing capture, or
 *         memory is exhausted.
 */
char *nmo_tool_apply_rename_template(const char *tmpl,
                                     const char *full_match,
                                     const char *const *captures,
                                     size_t capture_count);

/** Heap-duplicate a string (malloc). Returns NULL on OOM or if src is NULL. */
char *nmo_tool_strdup(const char *src);

/** printf into a freshly malloc'd string of exactly the needed size. Returns NULL on OOM. */
char *nmo_tool_strdup_fmt(const char *format, ...);

/** va_list form of nmo_tool_strdup_fmt. */
char *nmo_tool_vstrdup_fmt(const char *format, va_list args);

/**
 * malloc'd copy of the calling thread's last libnmo error chain (an empty
 * string when none is recorded). Returns NULL on OOM; free with free().
 */
char *nmo_tool_last_error_chain_dup(void);

/** Parse an unsigned 32-bit decimal integer. Returns false on failure. */
bool nmo_tool_parse_u32_dec(const char *text, uint32_t *out);

/** Parse an unsigned 32-bit integer (base 0: supports 123, 0x7B). Returns false on failure. */
bool nmo_tool_parse_u32(const char *text, uint32_t *out);

/** Parse a decimal size_t. Returns false on failure. */
bool nmo_tool_parse_size_dec(const char *text, size_t *out);

/* ============================================================================
 * File Name Helpers
 * ============================================================================ */

/**
 * malloc'd copy of `name` made safe for use as a file name: path separators
 * and control characters become '_'. A NULL or empty name yields
 * "resource_<index>.bin". Returns NULL on OOM; free with free().
 */
char *nmo_tool_sanitize_filename_dup(const char *name, uint32_t index);

/* ============================================================================
 * Batch Processing Framework
 * ============================================================================ */

/* Forward declarations */
struct nmo_cli_global_opts;
struct yyjson_mut_doc;
struct yyjson_mut_val;

/**
 * Per-file handler for batch processing.
 * Called once per file. Should populate result_data with command-specific JSON.
 * Returns an NMO_CLI_EXIT_* code (0 = success).
 */
typedef int (*nmo_batch_handler_t)(
    const char *file_path,
    const struct nmo_cli_global_opts *global,
    void *user_data,
    struct yyjson_mut_doc *doc,
    struct yyjson_mut_val *result_data);

typedef struct nmo_tool_text_output_ctx {
    FILE *out;
    bool colorize;
    void *user_data;
} nmo_tool_text_output_ctx_t;

/**
 * Run a command handler over multiple files.
 *
 * In JSON mode, produces:
 *   { "schema_version": ..., "command": ..., "batch_mode": true,
 *     "results": [ { "file": ..., "success": bool, "data": {...} }, ... ],
 *     "summary": { "total": N, "succeeded": N, "failed": N } }
 *
 * In text mode, prints a per-file heading followed by handler output,
 * then a summary line.
 *
 * @param file_paths  Array of file path strings
 * @param file_count  Number of files
 * @param global      Global options
 * @param command     Command name for envelope (e.g. "validate.all")
 * @param handler     Per-file handler
 * @param user_data   Opaque pointer forwarded to handler
 * @return Worst exit code across all files
 */
int nmo_tool_batch_run(
    const char **file_paths,
    size_t file_count,
    const struct nmo_cli_global_opts *global,
    const char *command,
    nmo_batch_handler_t handler,
    void *user_data);

/**
 * Per-file handler for batch write processing.
 * Called once per file with computed output path.
 * Returns an NMO_CLI_EXIT_* code (0 = success).
 */
typedef int (*nmo_batch_write_handler_t)(
    const char *input_path,
    const char *output_path,
    const struct nmo_cli_global_opts *global,
    void *user_data,
    struct yyjson_mut_doc *doc,
    struct yyjson_mut_val *result_data);

/**
 * Expand output template: replace {} with input basename (no extension).
 * E.g. input="dir/file.cmo", template="{}.stripped.cmo" -> "file.stripped.cmo"
 *
 * @return A malloc'd path (free with free()), or NULL on invalid arguments or OOM
 */
char *nmo_tool_expand_output_template(
    const char *input_path,
    const char *output_template);

/**
 * Run a write command handler over multiple files with output template.
 * Similar to nmo_tool_batch_run but each file gets a computed output path.
 */
int nmo_tool_batch_write_run(
    const char **file_paths,
    size_t file_count,
    const char *output_template,
    const struct nmo_cli_global_opts *global,
    const char *command,
    nmo_batch_write_handler_t handler,
    void *user_data);

#ifdef __cplusplus
}
#endif

#endif /* NMO_TOOL_COMMON_H */
