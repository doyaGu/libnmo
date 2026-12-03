#include "nmo_tool_common.h"
#include "nmo_cli_common.h"
#include "nmo_cli_json.h"
#include "nmo_cli_output.h"
#include "core/nmo_error.h"
#include "core/nmo_parse.h"
#include "yyjson.h"
#include "../src/platform/platform.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int nmo_tool_stricmp(const char *a, const char *b) {
    if (a == b) {
        return 0;
    }
    if (!a) {
        return -1;
    }
    if (!b) {
        return 1;
    }
    while (*a && *b) {
        int da = tolower((unsigned char)*a);
        int db = tolower((unsigned char)*b);
        if (da != db) {
            return da - db;
        }
        ++a;
        ++b;
    }
    return tolower((unsigned char)*a) - tolower((unsigned char)*b);
}

int nmo_tool_strnicmp(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        int da = tolower((unsigned char)a[i]);
        int db = tolower((unsigned char)b[i]);
        if (da != db || da == '\0') {
            return da - db;
        }
    }
    return 0;
}

bool nmo_tool_streq_ci(const char *a, const char *b) {
    return nmo_tool_stricmp(a, b) == 0;
}

char *nmo_tool_join_path(const char *dir, const char *file) {
    if (!dir || !file) {
        return NULL;
    }
    size_t dir_len = strlen(dir);
    if (dir_len == 0 || nmo_platform_is_separator(dir[dir_len - 1])) {
        return nmo_tool_strdup_fmt("%s%s", dir, file);
    }
    return nmo_tool_strdup_fmt("%s%c%s", dir, nmo_platform_separator(), file);
}

bool nmo_tool_file_exists(const char *path) {
    if (!path || !*path) {
        return false;
    }
    FILE *f = fopen(path, "rb");
    if (!f) {
        return false;
    }
    fclose(f);
    return true;
}

int nmo_tool_ensure_directory(const char *path, char **out_reason) {
    if (out_reason) {
        *out_reason = NULL;
    }
    if (path && *path && nmo_platform_make_directory(path) >= 0) {
        return 0;
    }
    if (out_reason) {
        char *reason = path && *path ? nmo_platform_error_message() : NULL;
        *out_reason = reason ? reason : nmo_tool_strdup_fmt("%s", path && *path ? "unknown error" : "no path");
    }
    return -1;
}

bool nmo_tool_ensure_directory_logged(const char *dir_path, const char *err_verb) {
    char *reason = NULL;
    if (nmo_tool_ensure_directory(dir_path, &reason) == 0) {
        return true;
    }
    fprintf(stderr, "Error: %s '%s' (%s)\n",
            err_verb ? err_verb : "Failed to create directory",
            dir_path ? dir_path : "",
            reason ? reason : "unknown error");
    free(reason);
    return false;
}

nmo_tool_read_file_status_t nmo_tool_read_file_alloc(
    const char *path,
    size_t max_bytes,
    bool allow_empty,
    bool nul_terminate,
    uint8_t **out_data,
    size_t *out_size,
    int *out_errno)
{
    if (out_data) {
        *out_data = NULL;
    }
    if (out_size) {
        *out_size = 0;
    }
    if (out_errno) {
        *out_errno = 0;
    }
    if (!path || !out_data || !out_size) {
        return NMO_TOOL_READ_IO_ERROR;
    }

    FILE *f = fopen(path, "rb");
    if (!f) {
        if (out_errno) {
            *out_errno = errno;
        }
        return NMO_TOOL_READ_OPEN_FAILED;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        if (out_errno) {
            *out_errno = errno;
        }
        fclose(f);
        return NMO_TOOL_READ_IO_ERROR;
    }
    long sz = ftell(f);
    if (sz < 0) {
        if (out_errno) {
            *out_errno = errno;
        }
        fclose(f);
        return NMO_TOOL_READ_IO_ERROR;
    }
    if (fseek(f, 0, SEEK_SET) != 0) {
        if (out_errno) {
            *out_errno = errno;
        }
        fclose(f);
        return NMO_TOOL_READ_IO_ERROR;
    }

    if (sz == 0 && !allow_empty) {
        fclose(f);
        return NMO_TOOL_READ_EMPTY;
    }
    size_t size = (size_t)sz;
    if (max_bytes > 0u && size > max_bytes) {
        *out_size = size;
        fclose(f);
        return NMO_TOOL_READ_TOO_LARGE;
    }

    size_t alloc_size = size > 0u ? (size + (nul_terminate ? 1u : 0u)) : 1u;
    uint8_t *buf = (uint8_t *)malloc(alloc_size);
    if (!buf) {
        fclose(f);
        return NMO_TOOL_READ_NOMEM;
    }
    if (size > 0u) {
        size_t rd = fread(buf, 1, size, f);
        if (rd != size) {
            if (out_errno) {
                *out_errno = errno;
            }
            free(buf);
            fclose(f);
            return NMO_TOOL_READ_IO_ERROR;
        }
    }
    if (nul_terminate) {
        buf[size] = '\0';
    }
    fclose(f);
    *out_data = buf;
    *out_size = size;
    return NMO_TOOL_READ_OK;
}

int nmo_tool_read_file_logged(
    const char *path,
    size_t max_bytes,
    bool allow_empty,
    bool nul_terminate,
    const char *label,
    uint8_t **out_data,
    size_t *out_size)
{
    const char *kind = label ? label : "file";
    int read_err = 0;
    size_t size = 0;
    nmo_tool_read_file_status_t st = nmo_tool_read_file_alloc(
        path, max_bytes, allow_empty, nul_terminate, out_data, &size, &read_err);
    if (out_size) {
        *out_size = size;
    }
    switch (st) {
        case NMO_TOOL_READ_OK:
            return NMO_CLI_EXIT_SUCCESS;
        case NMO_TOOL_READ_OPEN_FAILED:
            fprintf(stderr, "Error: Cannot open %s '%s': %s\n",
                    kind, path ? path : "(null)", strerror(read_err));
            return NMO_CLI_EXIT_IO_ERROR;
        case NMO_TOOL_READ_EMPTY:
        case NMO_TOOL_READ_TOO_LARGE:
            fprintf(stderr, "Error: %s size invalid or too large (%zu bytes)\n",
                    kind, size);
            return NMO_CLI_EXIT_IO_ERROR;
        case NMO_TOOL_READ_NOMEM:
            fprintf(stderr, "Error: Out of memory\n");
            return NMO_CLI_EXIT_INTERNAL_ERROR;
        case NMO_TOOL_READ_IO_ERROR:
        default:
            fprintf(stderr, "Error: Failed to read %s\n", kind);
            return NMO_CLI_EXIT_IO_ERROR;
    }
}

bool nmo_tool_match_wildcard_ci(const char *pattern, const char *value) {
    if (!pattern || !*pattern) {
        return true;
    }
    if (!value) {
        value = "";
    }

    char pc = *pattern;
    if (pc == '*') {
        pattern++;
        if (!*pattern) {
            return true;
        }
        while (*value) {
            if (nmo_tool_match_wildcard_ci(pattern, value)) {
                return true;
            }
            value++;
        }
        return nmo_tool_match_wildcard_ci(pattern, value);
    }
    if (pc == '?') {
        if (!*value) {
            return false;
        }
        return nmo_tool_match_wildcard_ci(pattern + 1, value + 1);
    }
    if (tolower((unsigned char)pc) != tolower((unsigned char)*value)) {
        return false;
    }
    return nmo_tool_match_wildcard_ci(pattern + 1, value + 1);
}

/* ----------------------------------------------------------------------------
 * Wildcard capture (case-insensitive)
 * -------------------------------------------------------------------------- */

/* Text matched by one '*': a view into the value being matched. */
typedef struct capture_span {
    const char *start;
    size_t length;
} capture_span_t;

/*
 * Recursive matcher. `spans` has one slot per '*' in the whole pattern;
 * `index` is the slot owned by the next star encountered. Backtracking simply
 * overwrites the slot, so no allocation happens while matching.
 */
static bool wildcard_capture_impl(const char *pattern, const char *value,
                                  capture_span_t *spans, size_t index) {
    if (!*pattern) {
        return *value == '\0';
    }

    char pc = *pattern;
    if (pc == '*') {
        pattern++;
        /* Try matching star against 0..N characters */
        const char *end = value;
        while (1) {
            spans[index].start = value;
            spans[index].length = (size_t)(end - value);
            if (wildcard_capture_impl(pattern, end, spans, index + 1)) {
                return true;
            }
            if (*end == '\0') {
                break;
            }
            end++;
        }
        return false;
    }

    if (pc == '?') {
        if (*value == '\0') {
            return false;
        }
        return wildcard_capture_impl(pattern + 1, value + 1, spans, index);
    }

    if (tolower((unsigned char)pc) != tolower((unsigned char)*value)) {
        return false;
    }
    return wildcard_capture_impl(pattern + 1, value + 1, spans, index);
}

bool nmo_tool_wildcard_capture_ci(const char *pattern, const char *value,
                                  char ***out_captures,
                                  size_t *out_capture_count) {
    if (!out_captures || !out_capture_count) {
        return false;
    }
    *out_captures = NULL;
    *out_capture_count = 0;

    if (!pattern || !*pattern) {
        return true;
    }
    if (!value) {
        value = "";
    }

    size_t star_count = 0;
    for (const char *p = pattern; *p; ++p) {
        if (*p == '*') {
            star_count++;
        }
    }

    capture_span_t *spans = NULL;
    if (star_count > 0) {
        spans = (capture_span_t *)calloc(star_count, sizeof(*spans));
        if (!spans) {
            return false;
        }
    }

    bool ok = wildcard_capture_impl(pattern, value, spans, 0);
    if (ok && star_count > 0) {
        char **captures = (char **)calloc(star_count, sizeof(char *));
        if (!captures) {
            free(spans);
            return false;
        }
        for (size_t i = 0; i < star_count; ++i) {
            captures[i] = (char *)malloc(spans[i].length + 1u);
            if (!captures[i]) {
                nmo_tool_captures_free(captures, i);
                free(spans);
                return false;
            }
            memcpy(captures[i], spans[i].start, spans[i].length);
            captures[i][spans[i].length] = '\0';
        }
        *out_captures = captures;
        *out_capture_count = star_count;
    }
    free(spans);
    return ok;
}

void nmo_tool_captures_free(char **captures, size_t count) {
    if (!captures) {
        return;
    }
    for (size_t i = 0; i < count; ++i) {
        free(captures[i]);
    }
    free(captures);
}

/* Growable byte string used by the template expander. */
typedef struct text_builder {
    char *data;
    size_t length;
    size_t capacity;
} text_builder_t;

static bool text_builder_append(text_builder_t *builder, const char *text, size_t length) {
    if (builder->length + length + 1u > builder->capacity) {
        size_t capacity = builder->capacity ? builder->capacity : 32u;
        while (capacity < builder->length + length + 1u) {
            capacity *= 2u;
        }
        char *grown = (char *)realloc(builder->data, capacity);
        if (!grown) {
            return false;
        }
        builder->data = grown;
        builder->capacity = capacity;
    }
    memcpy(builder->data + builder->length, text, length);
    builder->length += length;
    builder->data[builder->length] = '\0';
    return true;
}

/* ----------------------------------------------------------------------------
 * Template substitution
 * -------------------------------------------------------------------------- */

char *nmo_tool_apply_rename_template(const char *tmpl,
                                     const char *full_match,
                                     const char *const *captures,
                                     size_t capture_count) {
    if (!tmpl) {
        return NULL;
    }

    text_builder_t out = {0};
    const char *p = tmpl;
    bool ok = text_builder_append(&out, "", 0u);

    while (ok && *p) {
        if (*p == '{') {
            if (*(p + 1) == '{') {
                /* Escaped literal brace: {{ -> { */
                ok = text_builder_append(&out, "{", 1u);
                p += 2;
                continue;
            }
            /* Parse placeholder: {N} */
            p++;
            if (*p < '0' || *p > '9') {
                ok = false;
                break;
            }
            size_t ref = 0;
            while (*p >= '0' && *p <= '9') {
                ref = ref * 10 + (size_t)(*p - '0');
                p++;
            }
            if (*p != '}') {
                ok = false;
                break;
            }
            p++; /* skip closing brace */

            /* Resolve reference */
            const char *replacement;
            if (ref == 0) {
                replacement = full_match ? full_match : "";
            } else {
                if (ref > capture_count || !captures || !captures[ref - 1]) {
                    ok = false;
                    break;
                }
                replacement = captures[ref - 1];
            }
            ok = text_builder_append(&out, replacement, strlen(replacement));
        } else if (*p == '}') {
            if (*(p + 1) == '}') {
                /* Escaped literal brace: }} -> } */
                ok = text_builder_append(&out, "}", 1u);
                p += 2;
                continue;
            }
            /* Stray closing brace */
            ok = false;
            break;
        } else {
            ok = text_builder_append(&out, p, 1u);
            p++;
        }
    }

    if (!ok) {
        free(out.data);
        return NULL;
    }
    return out.data;
}

char *nmo_tool_strdup(const char *src) {
    if (!src) {
        return NULL;
    }
    /*
     * Plain malloc so the copy pairs with free() like every other string the
     * tools own. The library allocator uses _aligned_malloc on Windows, and
     * releasing one of its blocks with free() corrupts the heap.
     */
    size_t length = strlen(src) + 1u;
    char *copy = (char *)malloc(length);
    if (!copy) {
        return NULL;
    }
    memcpy(copy, src, length);
    return copy;
}

char *nmo_tool_vstrdup_fmt(const char *format, va_list args) {
    va_list copy;
    va_copy(copy, args);
    int n = vsnprintf(NULL, 0, format, copy);
    va_end(copy);
    if (n < 0) {
        return NULL;
    }
    char *text = (char *)malloc((size_t)n + 1u);
    if (text) {
        vsnprintf(text, (size_t)n + 1u, format, args);
    }
    return text;
}

char *nmo_tool_strdup_fmt(const char *format, ...) {
    va_list args;
    va_start(args, format);
    char *text = nmo_tool_vstrdup_fmt(format, args);
    va_end(args);
    return text;
}

char *nmo_tool_last_error_chain_dup(void) {
    size_t length = nmo_last_error_chain_copy(NULL, 0u);
    char *text = (char *)malloc(length + 1u);
    if (text) {
        nmo_last_error_chain_copy(text, length + 1u);
    }
    return text;
}

bool nmo_tool_parse_u32_dec(const char *text, uint32_t *out) {
    return nmo_parse_u32_range(text, 0, UINT32_MAX, out) == NMO_OK;
}

bool nmo_tool_parse_u32(const char *text, uint32_t *out) {
    return nmo_parse_u32_range_base(text, 0, 0, UINT32_MAX, out) == NMO_OK;
}

bool nmo_tool_parse_size_dec(const char *text, size_t *out) {
    return nmo_parse_size_range_base(text, 10, 0, SIZE_MAX, out) == NMO_OK;
}

/* ============================================================================
 * File Name Helpers
 * ============================================================================ */

char *nmo_tool_sanitize_filename_dup(const char *name, uint32_t index) {
    if (!name || !*name) {
        return nmo_tool_strdup_fmt("resource_%u.bin", index);
    }

    char *safe = nmo_tool_strdup(name);
    if (!safe) {
        return NULL;
    }
    for (unsigned char *p = (unsigned char *)safe; *p; ++p) {
        unsigned char c = *p;
        if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' ||
            c == '"' || c == '<' || c == '>' || c == '|' || c < 0x20) {
            *p = '_';
        }
    }
    return safe;
}

/* ============================================================================
 * Batch Processing Framework
 * ============================================================================ */

int nmo_tool_batch_run(
    const char **file_paths,
    size_t file_count,
    const nmo_cli_global_opts_t *global,
    const char *command,
    nmo_batch_handler_t handler,
    void *user_data)
{
    if (!file_paths || file_count == 0 || !global || !handler) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    bool is_json = (global->format == NMO_CLI_FORMAT_JSON ||
                    global->format == NMO_CLI_FORMAT_JSON_PRETTY);

    char *out_error = NULL;
    FILE *out = nmo_cli_get_output_stream(global, &out_error);
    if (!out) {
        fprintf(stderr, "Error: %s\n", out_error ? out_error : "Cannot open output");
        free(out_error);
        return NMO_CLI_EXIT_IO_ERROR;
    }

    int worst_exit = NMO_CLI_EXIT_SUCCESS;
    size_t succeeded = 0;
    size_t failed = 0;

    /* JSON mode: build a single document with results array */
    yyjson_mut_doc *doc = NULL;
    yyjson_mut_val *results_arr = NULL;

    if (is_json) {
        doc = nmo_cli_json_create_doc();
        if (!doc) {
            (void)nmo_cli_finish_output_stream(global, out, false);
            return NMO_CLI_EXIT_INTERNAL_ERROR;
        }
        results_arr = yyjson_mut_arr(doc);
    }

    /* Process each file */
    for (size_t i = 0; i < file_count; ++i) {
        const char *path = file_paths[i];

        if (is_json) {
            /* Create per-file result object */
            yyjson_mut_val *result_obj = yyjson_mut_obj(doc);
            yyjson_mut_obj_add_str(doc, result_obj, "file", path);

            yyjson_mut_val *data_obj = yyjson_mut_obj(doc);
            int rc = handler(path, global, user_data, doc, data_obj);

            yyjson_mut_obj_add_bool(doc, result_obj, "success", rc == NMO_CLI_EXIT_SUCCESS);
            if (rc != NMO_CLI_EXIT_SUCCESS) {
                yyjson_mut_obj_add_int(doc, result_obj, "exit_code", rc);
                failed++;
            } else {
                succeeded++;
            }
            yyjson_mut_obj_add_val(doc, result_obj, "data", data_obj);
            yyjson_mut_arr_append(results_arr, result_obj);

            if (rc > worst_exit) {
                worst_exit = rc;
            }
        } else {
            /* Text mode: print per-file heading */
            bool colorize = nmo_cli_should_colorize(global, out);
            nmo_tool_text_output_ctx_t text_ctx = {
                .out = out,
                .colorize = colorize,
                .user_data = user_data
            };

            if (i > 0) {
                fprintf(out, "\n");
            }
            fprintf(out, "%s--- [%zu/%zu] %s ---%s\n",
                    colorize ? NMO_CLI_COLOR_CYAN : "",
                    i + 1, file_count, path,
                    colorize ? NMO_CLI_COLOR_RESET : "");

            int rc = handler(path, global, &text_ctx, NULL, NULL);
            if (rc != NMO_CLI_EXIT_SUCCESS) {
                failed++;
            } else {
                succeeded++;
            }

            if (rc > worst_exit) {
                worst_exit = rc;
            }
        }
    }

    /* Output */
    if (is_json) {
        yyjson_mut_val *envelope = yyjson_mut_obj(doc);
        yyjson_mut_obj_add_str(doc, envelope, "schema_version", NMO_CLI_JSON_SCHEMA_VERSION);
        yyjson_mut_obj_add_str(doc, envelope, "tool", "nmo");
        yyjson_mut_obj_add_str(doc, envelope, "command", command);
        yyjson_mut_obj_add_bool(doc, envelope, "batch_mode", true);
        yyjson_mut_obj_add_val(doc, envelope, "results", results_arr);

        /* Summary */
        yyjson_mut_val *summary = yyjson_mut_obj(doc);
        yyjson_mut_obj_add_uint(doc, summary, "total", (uint64_t)file_count);
        yyjson_mut_obj_add_uint(doc, summary, "succeeded", (uint64_t)succeeded);
        yyjson_mut_obj_add_uint(doc, summary, "failed", (uint64_t)failed);
        yyjson_mut_obj_add_val(doc, envelope, "summary", summary);

        yyjson_mut_doc_set_root(doc, envelope);
        nmo_cli_json_write(doc, out, global->format == NMO_CLI_FORMAT_JSON_PRETTY);
        nmo_cli_json_free_doc(doc);
    } else {
        /* Text mode: print summary */
        bool colorize = nmo_cli_should_colorize(global, out);
        fprintf(out, "\n%s=== Batch Summary ===%s\n",
                colorize ? NMO_CLI_COLOR_BOLD : "",
                colorize ? NMO_CLI_COLOR_RESET : "");
        fprintf(out, "Total: %zu  Succeeded: %zu  Failed: %zu\n",
                file_count, succeeded, failed);
    }

    if (!nmo_cli_close_output_stream(global, out) && worst_exit == NMO_CLI_EXIT_SUCCESS) {
        fprintf(stderr, "Error: Failed to write output\n");
        worst_exit = NMO_CLI_EXIT_IO_ERROR;
    }
    return worst_exit;
}

/* ============================================================================
 * Batch write support
 * ============================================================================ */

char *nmo_tool_expand_output_template(
    const char *input_path,
    const char *output_template)
{
    if (!input_path || !output_template) {
        return NULL;
    }

    /* Find {} in template and replace */
    const char *placeholder = strstr(output_template, "{}");
    if (!placeholder) {
        return nmo_tool_strdup(output_template);
    }

    /* Extract basename without extension */
    const char *slash = strrchr(input_path, '/');
    const char *bslash = strrchr(input_path, '\\');
    const char *base = input_path;
    if (slash && (!bslash || slash > bslash)) base = slash + 1;
    else if (bslash) base = bslash + 1;
    const char *dot = strrchr(base, '.');
    size_t base_len = dot ? (size_t)(dot - base) : strlen(base);

    return nmo_tool_strdup_fmt("%.*s%.*s%s",
                               (int)(placeholder - output_template), output_template,
                               (int)base_len, base,
                               placeholder + 2);
}

int nmo_tool_batch_write_run(
    const char **file_paths,
    size_t file_count,
    const char *output_template,
    const nmo_cli_global_opts_t *global,
    const char *command,
    nmo_batch_write_handler_t handler,
    void *user_data)
{
    if (!file_paths || file_count == 0 || !global || !handler || !output_template) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    /* Check: if multiple files and no {} in template, error */
    if (file_count > 1 && !strstr(output_template, "{}")) {
        fprintf(stderr, "Error: Output template must contain {} when processing multiple files\n");
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    bool is_json = (global->format == NMO_CLI_FORMAT_JSON ||
                    global->format == NMO_CLI_FORMAT_JSON_PRETTY);

    char *out_error = NULL;
    FILE *out = nmo_cli_get_output_stream(global, &out_error);
    if (!out) {
        fprintf(stderr, "Error: %s\n", out_error ? out_error : "Cannot open output");
        free(out_error);
        return NMO_CLI_EXIT_IO_ERROR;
    }

    int worst_exit = NMO_CLI_EXIT_SUCCESS;
    size_t succeeded = 0;
    size_t failed = 0;

    yyjson_mut_doc *doc = NULL;
    yyjson_mut_val *results_arr = NULL;

    if (is_json) {
        doc = nmo_cli_json_create_doc();
        if (!doc) {
            (void)nmo_cli_finish_output_stream(global, out, false);
            return NMO_CLI_EXIT_INTERNAL_ERROR;
        }
        results_arr = yyjson_mut_arr(doc);
    }

    for (size_t i = 0; i < file_count; ++i) {
        const char *path = file_paths[i];

        /* Expand output path from template */
        char *output_path = nmo_tool_expand_output_template(path, output_template);
        if (!output_path) {
            fprintf(stderr, "Error: Out of memory\n");
            worst_exit = NMO_CLI_EXIT_INTERNAL_ERROR;
            failed++;
            continue;
        }

        if (is_json) {
            yyjson_mut_val *result_obj = yyjson_mut_obj(doc);
            yyjson_mut_obj_add_str(doc, result_obj, "file", path);
            yyjson_mut_obj_add_strcpy(doc, result_obj, "output", output_path);

            yyjson_mut_val *data_obj = yyjson_mut_obj(doc);
            int rc = handler(path, output_path, global, user_data, doc, data_obj);

            yyjson_mut_obj_add_bool(doc, result_obj, "success", rc == NMO_CLI_EXIT_SUCCESS);
            if (rc != NMO_CLI_EXIT_SUCCESS) {
                yyjson_mut_obj_add_int(doc, result_obj, "exit_code", rc);
                failed++;
            } else {
                succeeded++;
            }
            yyjson_mut_obj_add_val(doc, result_obj, "data", data_obj);
            yyjson_mut_arr_append(results_arr, result_obj);

            if (rc > worst_exit) worst_exit = rc;
        } else {
            bool colorize = nmo_cli_should_colorize(global, out);

            if (i > 0) fprintf(out, "\n");
            fprintf(out, "%s--- [%zu/%zu] %s -> %s ---%s\n",
                    colorize ? NMO_CLI_COLOR_CYAN : "",
                    i + 1, file_count, path, output_path,
                    colorize ? NMO_CLI_COLOR_RESET : "");

            nmo_tool_text_output_ctx_t text_ctx = {
                .out = out,
                .colorize = colorize,
                .user_data = user_data
            };

            int rc = handler(path, output_path, global, &text_ctx, NULL, NULL);
            if (rc != NMO_CLI_EXIT_SUCCESS) failed++;
            else succeeded++;

            if (rc > worst_exit) worst_exit = rc;
        }
        free(output_path);
    }

    if (is_json) {
        yyjson_mut_val *envelope = yyjson_mut_obj(doc);
        yyjson_mut_obj_add_str(doc, envelope, "schema_version", NMO_CLI_JSON_SCHEMA_VERSION);
        yyjson_mut_obj_add_str(doc, envelope, "tool", "nmo");
        yyjson_mut_obj_add_str(doc, envelope, "command", command);
        yyjson_mut_obj_add_bool(doc, envelope, "batch_mode", true);
        yyjson_mut_obj_add_val(doc, envelope, "results", results_arr);

        yyjson_mut_val *summary = yyjson_mut_obj(doc);
        yyjson_mut_obj_add_uint(doc, summary, "total", (uint64_t)file_count);
        yyjson_mut_obj_add_uint(doc, summary, "succeeded", (uint64_t)succeeded);
        yyjson_mut_obj_add_uint(doc, summary, "failed", (uint64_t)failed);
        yyjson_mut_obj_add_val(doc, envelope, "summary", summary);

        yyjson_mut_doc_set_root(doc, envelope);
        nmo_cli_json_write(doc, out, global->format == NMO_CLI_FORMAT_JSON_PRETTY);
        nmo_cli_json_free_doc(doc);
    } else {
        bool colorize = nmo_cli_should_colorize(global, out);
        fprintf(out, "\n%s=== Batch Write Summary ===%s\n",
                colorize ? NMO_CLI_COLOR_BOLD : "",
                colorize ? NMO_CLI_COLOR_RESET : "");
        fprintf(out, "Total: %zu  Succeeded: %zu  Failed: %zu\n",
                file_count, succeeded, failed);
    }

    if (!nmo_cli_close_output_stream(global, out) && worst_exit == NMO_CLI_EXIT_SUCCESS) {
        fprintf(stderr, "Error: Failed to write output\n");
        worst_exit = NMO_CLI_EXIT_IO_ERROR;
    }
    return worst_exit;
}
