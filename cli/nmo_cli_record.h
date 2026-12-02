/**
 * @file nmo_cli_record.h
 * @brief Format-neutral output records for CLI commands.
 *
 * A command describes what it wants to show once, as an ordered list of typed
 * fields, and the record renders itself either as a JSON object (yyjson) or as
 * human-readable text (key/value lines or a table row). Each field carries a
 * JSON key, a text label, and a value; either side may be omitted so that the
 * two presentations can differ where they historically did (for example a
 * combined "ID / Name" line in text next to separate "id" and "name" keys in
 * JSON) without duplicating the value-gathering code.
 */
#ifndef NMO_CLI_RECORD_H
#define NMO_CLI_RECORD_H

#include "nmo_cli_output.h"

#include "core/nmo_guid.h"
#include "yyjson.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nmo_cli_record nmo_cli_record_t;

/** Create an empty record. Returns NULL on allocation failure. */
nmo_cli_record_t *nmo_cli_record_new(void);

/** Free a record and every child record it owns. NULL is ignored. */
void nmo_cli_record_free(nmo_cli_record_t *record);

/*
 * Field adders. `key` is the JSON key (NULL: not emitted in JSON); `label` is
 * the text label (NULL: not emitted in text). Strings are copied. All adders
 * return false on allocation failure; the record stays usable.
 */
bool nmo_cli_record_uint(nmo_cli_record_t *record, const char *key,
                         const char *label, uint64_t value);
bool nmo_cli_record_int(nmo_cli_record_t *record, const char *key,
                        const char *label, int64_t value);
/** `text_format` is the printf format used for the text side, e.g. "%.3f". */
bool nmo_cli_record_real(nmo_cli_record_t *record, const char *key,
                         const char *label, double value,
                         const char *text_format);
bool nmo_cli_record_bool(nmo_cli_record_t *record, const char *key,
                         const char *label, bool value);
/** Emits the string on both sides. `value` NULL is written as an empty string. */
bool nmo_cli_record_str(nmo_cli_record_t *record, const char *key,
                        const char *label, const char *value);
/**
 * Emits `value` when it is a non-empty string. Otherwise the JSON field is
 * omitted and the text shows `text_fallback` (NULL: the text line is omitted
 * too).
 */
bool nmo_cli_record_str_opt(nmo_cli_record_t *record, const char *key,
                            const char *label, const char *value,
                            const char *text_fallback);
/** printf-formatted string on both sides; the result may be any length. */
bool nmo_cli_record_str_fmt(nmo_cli_record_t *record, const char *key,
                            const char *label, const char *format, ...);
/** "0x%08X" on both sides. */
bool nmo_cli_record_hex32(nmo_cli_record_t *record, const char *key,
                          const char *label, uint32_t value);
/** GUID in nmo_guid_format's "{D1D1D1D1-D2D2D2D2}" form on both sides. */
bool nmo_cli_record_guid(nmo_cli_record_t *record, const char *key,
                         const char *label, nmo_guid_t guid);
/**
 * Three-component vector. JSON: an object with "x", "y", "z" reals. Text:
 * "(x, y, z)" with each component printed using `component_format`
 * (NULL: "%.4f").
 */
bool nmo_cli_record_vec3(nmo_cli_record_t *record, const char *key,
                         const char *label, double x, double y, double z,
                         const char *component_format);
/** JSON null; text shows `text` (NULL: omitted). */
bool nmo_cli_record_null(nmo_cli_record_t *record, const char *key,
                         const char *label, const char *text);
/** Text-only line. */
bool nmo_cli_record_text(nmo_cli_record_t *record, const char *label,
                         const char *text);
/**
 * Text-only block written verbatim (no label, no trailing newline added).
 * Use for pre-formatted multi-line output.
 */
bool nmo_cli_record_raw(nmo_cli_record_t *record, const char *text);
/** Formatted variant of nmo_cli_record_raw; the result may be any length. */
bool nmo_cli_record_raw_fmt(nmo_cli_record_t *record, const char *format, ...);
/**
 * Text-only section heading: a blank line followed by `title` in the heading
 * style (bold when colorized). Absent from JSON and from table cells.
 */
bool nmo_cli_record_heading(nmo_cli_record_t *record, const char *title);
/**
 * Text-only heading line in the heading style (bold when colorized), without
 * the blank line nmo_cli_record_heading prints first.
 */
bool nmo_cli_record_title(nmo_cli_record_t *record, const char *title);
/** Formatted variant of nmo_cli_record_title; the result may be any length. */
bool nmo_cli_record_title_fmt(nmo_cli_record_t *record, const char *format, ...);
/**
 * Hex dump of a byte buffer, limited to `max_bytes` (0: no limit). JSON: the
 * "data_hex" / "data_emit_size" / "data_truncated" / "data_total_size" keys
 * of nmo_cli_json_add_data_hex, nothing when `size` is zero. Text: a
 * "<label>: (empty)" line for an empty buffer, a "<label>: showing N/M bytes"
 * line when truncated, then a canonical hex dump. The bytes are copied.
 */
bool nmo_cli_record_hex_bytes(nmo_cli_record_t *record, const char *label,
                              const void *bytes, size_t size,
                              size_t max_bytes);
/**
 * JSON array of reals. Text shows `text` (NULL: omitted).
 */
bool nmo_cli_record_real_list(nmo_cli_record_t *record, const char *key,
                              const char *label, const double *values,
                              size_t count, const char *text);
/**
 * JSON array of strings; NULL entries become JSON null. Text shows `text`
 * (NULL: omitted).
 */
bool nmo_cli_record_str_list(nmo_cli_record_t *record, const char *key,
                             const char *label, const char *const *values,
                             size_t count, const char *text);
/**
 * JSON array of unsigned integers. Text shows `text` (NULL: omitted).
 */
bool nmo_cli_record_uint_list(nmo_cli_record_t *record, const char *key,
                              const char *label, const uint64_t *values,
                              size_t count, const char *text);
/**
 * JSON array of signed integers. Text shows `text` (NULL: omitted).
 */
bool nmo_cli_record_int_list(nmo_cli_record_t *record, const char *key,
                             const char *label, const int64_t *values,
                             size_t count, const char *text);
/**
 * Object reference. JSON: `id_key` as an unsigned integer and, when `name`
 * is non-empty, `name_key` as a string (either key may be NULL to skip it).
 * Text: "#<id> (<name>)", "#<id>" when unnamed, or `none_text` when the id is
 * zero (NULL: the text line is omitted for a zero id).
 */
bool nmo_cli_record_ref(nmo_cli_record_t *record, const char *id_key,
                        const char *name_key, const char *label,
                        uint64_t id, const char *name, const char *none_text);
/** Like nmo_cli_record_ref, but emits nothing in JSON when the id is zero. */
bool nmo_cli_record_ref_opt(nmo_cli_record_t *record, const char *id_key,
                            const char *name_key, const char *label,
                            uint64_t id, const char *name,
                            const char *none_text);
/** Text-only line with a printf-formatted value of any length. */
bool nmo_cli_record_text_fmt(nmo_cli_record_t *record, const char *label,
                             const char *format, ...);
/**
 * Override the text of the most recently added field. Use when the text
 * presentation has a shape the typed adders cannot express.
 */
bool nmo_cli_record_set_text(nmo_cli_record_t *record, const char *text);
/** Emits `value` on both sides, falling back to "-" in text when empty. */
static inline bool nmo_cli_record_str_dash(nmo_cli_record_t *record,
                                           const char *key,
                                           const char *label,
                                           const char *value) {
    bool ok = nmo_cli_record_str(record, key, label, value);
    if (ok && (!value || !value[0])) {
        ok = nmo_cli_record_set_text(record, "-");
    }
    return ok;
}
/** Like nmo_cli_record_set_text, formatted; the result may be any length. */
bool nmo_cli_record_set_text_fmt(nmo_cli_record_t *record, const char *format, ...);
/** Replace the text label of the most recently added field with a formatted one. */
bool nmo_cli_record_set_label_fmt(nmo_cli_record_t *record, const char *format, ...);

/**
 * Nested array of records. The returned child list is owned by the record;
 * add items with nmo_cli_record_array_add(). In JSON the field becomes an
 * array of objects. In text, `label` (when non-NULL) is printed as
 * "\n<label> (<count>):\n" followed by one line per item using the item's
 * summary text (see nmo_cli_record_set_summary); items without a summary are
 * skipped in text.
 */
typedef struct nmo_cli_record_array nmo_cli_record_array_t;
nmo_cli_record_array_t *nmo_cli_record_array(nmo_cli_record_t *record,
                                             const char *key,
                                             const char *label);
/** Append an item; the array takes ownership of `item`. */
bool nmo_cli_record_array_add(nmo_cli_record_array_t *array,
                              nmo_cli_record_t *item);
size_t nmo_cli_record_array_count(const nmo_cli_record_array_t *array);
/**
 * Replace the default "\n<label> (<count>):\n" text heading with a literal
 * line (printed as "\n<heading>\n").
 */
bool nmo_cli_record_array_set_heading(nmo_cli_record_array_t *array,
                                      const char *heading);
/** Emit nothing, in JSON or text, when the array has no items. */
void nmo_cli_record_array_omit_empty(nmo_cli_record_array_t *array);
/** Text line printed under the heading when the array has no items. */
bool nmo_cli_record_array_set_empty_text(nmo_cli_record_array_t *array,
                                         const char *text);
/** In text, print only the item summaries, without a heading line. */
void nmo_cli_record_array_omit_heading(nmo_cli_record_array_t *array);
/**
 * In text, print each item's own fields, inline, in place of its summary.
 * Combine with nmo_cli_record_array_omit_heading for multi-line item text.
 */
void nmo_cli_record_array_inline_items(nmo_cli_record_array_t *array);
/**
 * In text, print the items as a table with `columns` (borrowed: they must
 * outlive the record), one row per item from its text-visible fields (see
 * nmo_cli_record_add_table_row), under the heading when the array has one.
 * The header row is printed even for an empty array, unless the array has
 * an empty text, which then replaces the table. A table array is shown in
 * text even without a label.
 */
bool nmo_cli_record_array_set_table(nmo_cli_record_array_t *array,
                                    const nmo_cli_table_col_t *columns,
                                    size_t column_count);
/**
 * Keep this record out of JSON when it is rendered as an array item; in text
 * it still prints its summary. Use for text-only lines between items.
 */
void nmo_cli_record_omit_json(nmo_cli_record_t *record);
/**
 * In text, print this record's own fields "label: value" lines with
 * `key_width` in place of the width passed down by the caller. Use for a
 * nested object whose lines are aligned differently from its parent's.
 */
void nmo_cli_record_set_key_width(nmo_cli_record_t *record, int key_width);
/** One-line text used when this record is rendered as an array item. */
bool nmo_cli_record_set_summary(nmo_cli_record_t *record, const char *text);
/** Formatted variant of nmo_cli_record_set_summary. */
bool nmo_cli_record_set_summary_fmt(nmo_cli_record_t *record,
                                    const char *format, ...);

/**
 * Nested record. The returned child is owned by `record`. In JSON the field
 * becomes an object under `key` (NULL: omitted from JSON). In text the
 * child's fields are printed inline, at this position.
 */
nmo_cli_record_t *nmo_cli_record_object(nmo_cli_record_t *record,
                                        const char *key);

/**
 * JSON-only splice: while rendering JSON, `fn` is called to add fields to the
 * object this record renders into. Use it to reuse an existing yyjson helper.
 * `data` is borrowed and must stay valid until the record has been rendered.
 * Absent from text and table cells.
 */
typedef bool (*nmo_cli_record_json_fn)(yyjson_mut_doc *doc,
                                       yyjson_mut_val *obj,
                                       const void *data);
bool nmo_cli_record_json(nmo_cli_record_t *record, nmo_cli_record_json_fn fn,
                         const void *data);

/**
 * Text-only splice: while printing text, `fn` is called to write to `out` at
 * this position. Use it for output that an existing helper streams itself.
 * `data` is borrowed and must stay valid until the record has been rendered.
 * Absent from JSON and table cells.
 */
typedef void (*nmo_cli_record_text_fn)(FILE *out, bool colorize,
                                       const void *data);
bool nmo_cli_record_text_splice(nmo_cli_record_t *record,
                                nmo_cli_record_text_fn fn, const void *data);

/* Rendering */

/** Add every JSON-visible field to `obj` in insertion order. */
bool nmo_cli_record_to_json(const nmo_cli_record_t *record,
                            yyjson_mut_doc *doc, yyjson_mut_val *obj);
/** Print every text-visible field as "label: value" lines. */
void nmo_cli_record_print_kv(const nmo_cli_record_t *record, FILE *out,
                             int key_width, bool colorize);
/**
 * Append one table row holding the text of every text-visible field, in
 * order. The table copies the cells.
 */
bool nmo_cli_record_add_table_row(const nmo_cli_record_t *record,
                                  nmo_cli_table_t *table);

#ifdef __cplusplus
}
#endif

#endif /* NMO_CLI_RECORD_H */
