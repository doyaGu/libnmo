/**
 * @file nmo_cmd_core.h
 * @brief Shared command core - reusable logic for CLI and REPL commands
 *
 * Provides class utilities, object iteration with filtering, reference
 * iteration and regex/wildcard matching helpers.
 * All functions operate on nmo_cmd_ctx_t so they can be used from
 * both CLI commands and REPL commands.
 */

#ifndef NMO_CMD_CORE_H
#define NMO_CMD_CORE_H

#include "nmo_cmd_ctx.h"
#include "nmo.h"
#include "object/nmo_ref_graph.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * 1. Class utilities
 * ============================================================================ */

/**
 * @brief Get class name from class ID
 * @return Class name or NULL if not found
 */
const char *nmo_core_class_name(const nmo_cmd_ctx_t *c, nmo_class_id_t id);

/**
 * @brief malloc'd class name, "Class#N" when the ID is unknown
 * @return String to free() (NULL only on OOM)
 */
char *nmo_core_class_name_dup(const nmo_cmd_ctx_t *c, nmo_class_id_t id);

/**
 * @brief malloc'd "<Class>/<name>" path for an object (see nmo_object_format_path)
 * @return String to free() (NULL only on OOM)
 */
char *nmo_core_object_path_dup(nmo_context_t *ctx, const nmo_object_t *obj);

/**
 * @brief malloc'd text form of a value via the type system (nmo_type_value_to_string)
 *
 * Grows the buffer until the whole representation fits, so nothing is
 * truncated.
 * @return String to free(), or NULL when the value cannot be formatted
 */
char *nmo_core_type_value_dup(const void *value,
                              const nmo_type_descriptor_t *type,
                              const nmo_type_registry_t *registry);

/**
 * @brief malloc'd text of one reflected field (nmo_type_field_to_string)
 *
 * Unlike nmo_core_type_value_dup on the field storage, this honours the
 * field's array, pointer, and reference flags.
 * @return String to free(), or NULL when the field cannot be formatted
 */
char *nmo_core_field_dup(const void *state,
                         const nmo_type_descriptor_t *type,
                         const nmo_type_field_t *field,
                         const nmo_type_registry_t *registry);

/**
 * @brief malloc'd decoded value of a parameter (nmo_behavior_param_value_to_string)
 * @return String to free(), or NULL when the value cannot be formatted
 */
char *nmo_core_param_value_dup(const nmo_parameter_state_t *param,
                               const nmo_type_registry_t *registry,
                               const nmo_document_t *document);

/**
 * @brief malloc'd text form of a named field of a state struct (nmo_type_get_field)
 * @return String to free(), or NULL when the field cannot be formatted
 */
char *nmo_core_field_value_dup(const void *state,
                               const nmo_type_descriptor_t *type,
                               const nmo_type_registry_t *registry,
                               const char *field_name);

/**
 * @brief Get class ID from class name
 * @return Class ID or 0 if not found
 */
nmo_class_id_t nmo_core_class_id(const nmo_cmd_ctx_t *c, const char *name);

/**
 * @brief Check if class derives from base
 */
bool nmo_core_class_derives(const nmo_cmd_ctx_t *c, nmo_class_id_t id,
                            nmo_class_id_t base);

/* ============================================================================
 * 2. Object lookup + pattern matching
 * ============================================================================ */

/**
 * @brief Find object by ID in session repository
 * @return Object pointer or NULL
 */
nmo_object_t *nmo_core_find_by_id(const nmo_cmd_ctx_t *c, nmo_object_id_t id);

/**
 * @brief Return object name by ID, or NULL when id == 0 or object missing.
 */
const char *nmo_core_object_name(const nmo_cmd_ctx_t *c, nmo_object_id_t id);

/**
 * @brief Find the first object with an exact name match.
 */
int nmo_core_find_by_name(const nmo_cmd_ctx_t *c,
                          const char *name,
                          nmo_object_t **out_object);

typedef struct nmo_core_object_selector {
    bool has_id;
    nmo_object_id_t id;
    const char *positional_id;
    const char *name;
    nmo_class_id_t required_base_class;
    const nmo_class_id_t *allowed_class_ids;
    size_t allowed_class_count;
    const char *selector_label;
    const char *type_label;
} nmo_core_object_selector_t;

/**
 * @brief Resolve one object from shared CLI selector inputs.
 */
int nmo_core_resolve_one_object(
    const nmo_cmd_ctx_t *c,
    const nmo_core_object_selector_t *selector,
    nmo_object_t **out_object,
    nmo_object_id_t *out_id);

/* ============================================================================
 * 3. Object iteration with visitor pattern
 * ============================================================================ */

/**
 * @brief Visitor callback for object iteration
 * @return 0 to continue, non-zero to stop
 */
typedef int (*nmo_core_object_fn)(size_t index, nmo_object_t *obj,
                                  const nmo_cmd_ctx_t *c, void *user);

/**
 * @brief Iteration result counters
 */
typedef struct {
    size_t total;                   /**< Total objects in session */
    size_t matched;                 /**< Objects passing all filters */
    size_t visited;                 /**< Objects visited (may be < matched if stopped early) */
} nmo_core_iter_result_t;

/**
 * @brief Common CLI object query inputs.
 */
typedef struct nmo_core_query_build_options {
    const char *class_name;
    const char *name_wildcard;
    bool include_derived_classes;
    bool has_object_id;
    nmo_object_id_t object_id;
} nmo_core_query_build_options_t;

/**
 * @brief Set query class filter from a CLI class name.
 */
nmo_status_t nmo_core_query_set_class_name(
    const nmo_cmd_ctx_t *c,
    nmo_object_query_t *query,
    const char *class_name,
    bool include_derived);

/**
 * @brief Set query class filter from a known class ID.
 */
void nmo_core_query_set_class_id(
    nmo_object_query_t *query,
    nmo_class_id_t class_id,
    bool include_derived);

/**
 * @brief Set query name filter to the CLI wildcard semantics.
 */
void nmo_core_query_set_name_wildcard(
    nmo_object_query_t *query,
    const char *pattern);

/**
 * @brief Set query object ID filter.
 */
void nmo_core_query_set_object_id(
    nmo_object_query_t *query,
    nmo_object_id_t object_id);

/**
 * @brief Build a query from common CLI filters and print user-facing errors.
 */
int nmo_core_query_build(
    const nmo_cmd_ctx_t *c,
    nmo_object_query_t *query,
    const nmo_core_query_build_options_t *opts);

/**
 * @brief Match one object against query criteria using command context.
 */
bool nmo_core_query_matches_object(
    const nmo_cmd_ctx_t *c,
    const nmo_object_query_t *query,
    const nmo_object_t *object);

/**
 * @brief Run a library object query with CLI visitor/result conventions.
 *
 * This is the single tools-layer bridge from the session query runner to
 * nmo_core_object_fn visitors used by CLI and REPL commands.
 */
int nmo_core_object_query_run(const nmo_cmd_ctx_t *c,
                              const nmo_object_query_t *query,
                              nmo_core_object_fn visitor,
                              void *user,
                              nmo_core_iter_result_t *result);

/**
 * @brief Return the first object matching a shared object query.
 */
int nmo_core_object_query_first(const nmo_cmd_ctx_t *c,
                                const nmo_object_query_t *query,
                                nmo_object_t **out_object,
                                size_t *out_index);

/**
 * @brief Count session objects through the shared query runner.
 */
int nmo_core_object_count(const nmo_cmd_ctx_t *c, size_t *out_count);

typedef struct nmo_core_object_vec {
    nmo_object_t **objects;
    size_t count;
    size_t capacity;
} nmo_core_object_vec_t;

void nmo_core_object_vec_free(nmo_core_object_vec_t *vec);

int nmo_core_object_query_collect(const nmo_cmd_ctx_t *c,
                                  const nmo_object_query_t *query,
                                  nmo_core_object_vec_t *out_vec,
                                  nmo_core_iter_result_t *out_result);

/**
 * @brief Allocate a malloc'd array of object IDs from @p vec; caller owns
 * and must free() the returned buffer (or NULL when @p vec is empty / OOM).
 */
nmo_object_id_t *nmo_core_object_vec_extract_ids_alloc(
    const nmo_core_object_vec_t *vec,
    size_t *out_count);

int nmo_core_object_query_collect_ids(const nmo_cmd_ctx_t *c,
                                      const nmo_object_query_t *query,
                                      nmo_object_id_t **out_ids,
                                      size_t *out_count);

typedef struct nmo_core_record_list {
    nmo_cli_record_t **items;
    size_t count;
    size_t capacity;
    bool out_of_memory;
} nmo_core_record_list_t;

void nmo_core_record_list_push(nmo_core_record_list_t *list,
                               nmo_cli_record_t *item,
                               bool ok);
void nmo_core_record_list_free(nmo_core_record_list_t *list);
bool nmo_core_record_list_to_array(nmo_core_record_list_t *list,
                                   nmo_cli_record_t *rec,
                                   const char *key,
                                   const nmo_cli_table_col_t *columns,
                                   size_t column_count);

/* Returns > 0 to append row, 0 to skip object, < 0 on record build error. */
typedef int (*nmo_core_list_row_fn)(const nmo_cmd_ctx_t *c,
                                    nmo_object_t *obj,
                                    nmo_cli_record_t *rec,
                                    void *user_data);

typedef struct nmo_core_object_list_spec {
    const char *command_name;
    const char *title_prefix;
    const char *array_key;
    const nmo_cli_table_col_t *columns;
    size_t column_count;
    nmo_core_list_row_fn build_row;
    void *user_data;
} nmo_core_object_list_spec_t;

int nmo_core_build_object_list_record(nmo_cmd_ctx_t *c,
                                      const nmo_object_query_t *query,
                                      const nmo_core_object_list_spec_t *spec,
                                      nmo_cli_record_t **out_rec);
int nmo_core_run_object_list(nmo_cmd_ctx_t *c,
                             const nmo_object_query_t *query,
                             const nmo_core_object_list_spec_t *spec);
int nmo_core_cmd_object_list(int argc, char **argv,
                             const nmo_cli_global_opts_t *global,
                             const char *usage,
                             const nmo_object_query_t *query,
                             const nmo_core_object_list_spec_t *spec);

typedef struct nmo_core_show_selector_spec {
    const char *id_short;
    const char *id_help;
    const char *name_help;
    nmo_class_id_t required_base_class;
    const nmo_class_id_t *allowed_class_ids;
    size_t allowed_class_count;
    const char *selector_label;
    const char *type_label;
    const char *in_session_usage;
} nmo_core_show_selector_spec_t;

int nmo_core_parse_show_selector(nmo_cmd_ctx_t *c,
                                 int argc,
                                 char **argv,
                                 bool in_session,
                                 const nmo_core_show_selector_spec_t *spec,
                                 nmo_core_object_selector_t *out_selector);

/* ============================================================================
 * 4. Reference iteration
 * ============================================================================ */

#define NMO_CORE_REFS_OUT  0x1
#define NMO_CORE_REFS_IN   0x2
#define NMO_CORE_REFS_BOTH (NMO_CORE_REFS_OUT | NMO_CORE_REFS_IN)

/**
 * @brief Reference info passed to visitor
 */
typedef struct {
    const nmo_ref_edge_t *edge;     /**< Edge descriptor */
    bool is_incoming;               /**< true if incoming reference */
    nmo_object_t *peer;             /**< Peer object (may be NULL if broken) */
    const char *peer_name;          /**< Peer object name (may be NULL) */
    const char *peer_class_name;    /**< Peer class name (may be NULL) */
} nmo_core_ref_info_t;

/**
 * @brief Reference iteration result counters
 */
typedef struct {
    size_t outgoing;                /**< Outgoing edge count */
    size_t incoming;                /**< Incoming edge count */
} nmo_core_ref_result_t;

/**
 * @brief Visitor callback for reference iteration
 * @return 0 to continue, non-zero to stop
 */
typedef int (*nmo_core_ref_fn)(const nmo_core_ref_info_t *info,
                               const nmo_cmd_ctx_t *c, void *user);

/**
 * @brief Iterate references for an object
 *
 * @param c       Command context
 * @param obj_id  Object ID to enumerate refs for
 * @param dir     Direction mask (NMO_CORE_REFS_OUT, IN, or BOTH)
 * @param visitor Callback per reference (NULL = count only)
 * @param user    User data passed to visitor
 * @param result  Output counters (NULL = don't collect)
 * @return NMO_CLI_EXIT_SUCCESS or NMO_CLI_EXIT_INTERNAL_ERROR
 */
int nmo_core_iter_refs(const nmo_cmd_ctx_t *c,
                       nmo_object_id_t obj_id,
                       unsigned dir,
                       nmo_core_ref_fn visitor, void *user,
                       nmo_core_ref_result_t *result);

/* ============================================================================
 * 5. Field mutation
 * ============================================================================ */

typedef struct nmo_field_set_entry {
    const char *field_name;
    const char *value_str;
} nmo_field_set_entry_t;

typedef struct nmo_field_set_change {
    const char *field_name;  /**< Borrowed from the entry */
    char *old_value;         /**< Owned; NULL when unreadable */
    char *new_value;         /**< Owned; NULL when unreadable */
} nmo_field_set_change_t;

typedef struct nmo_field_set_result {
    size_t applied;
    size_t failed;
    nmo_field_set_change_t *changes;  /**< `applied` changes, owned */
} nmo_field_set_result_t;

/**
 * @brief Set one or more fields on an object's typed state.
 *
 * For each entry, looks up the field by name in the object's type descriptor,
 * parses the value string via nmo_type_value_from_string, and writes it.
 * Records old->new for each applied field in out_result, which the caller
 * releases with nmo_field_set_result_free().
 *
 * @return NMO_CLI_EXIT_SUCCESS on success
 */
int nmo_core_set_fields(
    nmo_cmd_ctx_t *c,
    nmo_object_id_t object_id,
    const nmo_field_set_entry_t *entries,
    size_t entry_count,
    bool dry_run,
    nmo_field_set_result_t *out_result);

void nmo_field_set_result_free(nmo_field_set_result_t *result);

/**
 * @brief Append one applied change to a result.
 *
 * Takes ownership of @p old_value and @p new_value. Fails, freeing both,
 * when either is NULL or on out of memory.
 */
bool nmo_field_set_result_add(nmo_field_set_result_t *result,
                              const char *field_name,
                              char *old_value, char *new_value);

/**
 * @brief Text preview of a field set: "<label> #<id>:" and one
 * "  field: old -> new" line per applied change. Prints nothing in JSON mode.
 *
 * Call it right after nmo_core_set_fields(), before the file is saved, so
 * the preview is shown even when the command fails later.
 */
void nmo_core_field_set_preview(nmo_cmd_ctx_t *c, const char *label,
                                nmo_object_id_t object_id,
                                const nmo_field_set_result_t *result,
                                bool dry_run);

/**
 * @brief Final field set report.
 *
 * JSON mode: the whole report (id, dry_run, changes and output when saved).
 * Text mode: only the "Saved to:" line, after nmo_core_field_set_preview().
 */
int nmo_core_field_set_report(nmo_cmd_ctx_t *c, const char *cmd_name,
                              nmo_object_id_t object_id,
                              const nmo_field_set_result_t *result,
                              bool dry_run, const char *output_path);

#ifdef __cplusplus
}
#endif

#endif /* NMO_CMD_CORE_H */
