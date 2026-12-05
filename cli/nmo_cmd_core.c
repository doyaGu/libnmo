/**
 * @file nmo_cmd_core.c
 * @brief Shared command core - reusable logic for CLI and REPL commands
 */

#include "nmo_cmd_core.h"

#include "nmo_tool_owner.h"
#include "nmo_cli_common.h"
#include "nmo_tool_common.h"
#include "behavior/nmo_behavior_view.h"
#include "document/nmo_document.h"
#include "object/nmo_object_diff.h"
#include "object/nmo_object_query.h"
#include "object/nmo_object_refs.h"
#include "object/nmo_context.h"
#include "type/nmo_type_string.h"
#include "object/nmo_object_repository.h"
#include "core/nmo_guid.h"
#include "core/nmo_parse.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * 1. Class utilities
 * ============================================================================ */

const char *nmo_core_class_name(const nmo_cmd_ctx_t *c, nmo_class_id_t id) {
    return nmo_cli_class_name_from_id(c->ctx, id);
}

char *nmo_core_class_name_dup(const nmo_cmd_ctx_t *c, nmo_class_id_t id) {
    const char *name = nmo_core_class_name(c, id);
    return name ? nmo_tool_strdup(name) : nmo_tool_strdup_fmt("Class#%u", (unsigned)id);
}

char *nmo_core_object_path_dup(nmo_context_t *ctx, const nmo_object_t *obj) {
    size_t length = nmo_object_format_path(NULL, 0u, ctx, obj);
    char *path = (char *)malloc(length + 1u);
    if (path) {
        nmo_object_format_path(path, length + 1u, ctx, obj);
    }
    return path;
}

char *nmo_core_type_value_dup(const void *value,
                              const nmo_type_descriptor_t *type,
                              const nmo_type_registry_t *registry) {
    char *text = NULL;
    return nmo_type_value_dup(value, type, registry, &text) == NMO_OK ? text : NULL;
}

char *nmo_core_field_value_dup(const void *state,
                               const nmo_type_descriptor_t *type,
                               const nmo_type_registry_t *registry,
                               const char *field_name) {
    char *text = NULL;
    if (!registry) {
        return NULL;
    }
    return nmo_type_get_field_dup(state, type, registry, field_name, &text) == NMO_OK ? text
                                                                                     : NULL;
}

char *nmo_core_field_dup(const void *state,
                         const nmo_type_descriptor_t *type,
                         const nmo_type_field_t *field,
                         const nmo_type_registry_t *registry) {
    char *text = NULL;
    if (!registry) {
        return NULL;
    }
    return nmo_type_field_dup(state, type, field, registry, &text) == NMO_OK ? text : NULL;
}

char *nmo_core_param_value_dup(const nmo_parameter_state_t *param,
                               const nmo_type_registry_t *registry,
                               const nmo_document_t *document) {
    char *text = NULL;
    return nmo_behavior_param_value_dup(param, registry, document, &text) == NMO_OK ? text
                                                                                   : NULL;
}

nmo_class_id_t nmo_core_class_id(const nmo_cmd_ctx_t *c, const char *name) {
    return nmo_cli_class_id_from_name(c->ctx, name);
}

bool nmo_core_class_derives(const nmo_cmd_ctx_t *c, nmo_class_id_t id,
                            nmo_class_id_t base) {
    return nmo_cli_class_is_derived_from(c->ctx, id, base);
}

/* ============================================================================
 * 2. Object lookup
 * ============================================================================ */

nmo_object_t *nmo_core_find_by_id(const nmo_cmd_ctx_t *c, nmo_object_id_t id) {
    nmo_object_repository_t *repo = nmo_tool_owner_repository(c->document);
    return nmo_object_repository_find_by_id(repo, id);
}

int nmo_core_find_by_name(const nmo_cmd_ctx_t *c,
                          const char *name,
                          nmo_object_t **out_object)
{
    if (c == NULL || c->document == NULL || name == NULL || out_object == NULL) {
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    nmo_object_query_t query = {
        .name = name,
        .name_mode = NMO_OBJECT_QUERY_NAME_EXACT,
        .name_case_insensitive = false
    };
    nmo_status_t status = nmo_object_query_find_first(
        c->document,
        &query,
        out_object,
        NULL);
    if (status == NMO_ERR_NOT_FOUND) {
        return NMO_CLI_EXIT_NOT_FOUND;
    }
    return status == NMO_OK ? NMO_CLI_EXIT_SUCCESS : NMO_CLI_EXIT_INTERNAL_ERROR;
}

int nmo_core_resolve_one_object(
    const nmo_cmd_ctx_t *c,
    const nmo_core_object_selector_t *selector,
    nmo_object_t **out_object,
    nmo_object_id_t *out_id)
{
    if (c == NULL || selector == NULL || out_object == NULL) {
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    *out_object = NULL;
    if (out_id != NULL) {
        *out_id = 0;
    }

    const char *label = selector->selector_label != NULL
        ? selector->selector_label
        : "Object";
    const char *type_label = selector->type_label != NULL
        ? selector->type_label
        : label;

    nmo_object_t *obj = NULL;
    nmo_object_id_t id = 0;
    bool has_id = selector->has_id;
    if (!has_id && selector->positional_id != NULL) {
        uint32_t parsed_id = 0;
        if (!nmo_tool_parse_u32(selector->positional_id, &parsed_id) || parsed_id == 0) {
            fprintf(stderr, "Error: Invalid %s ID '%s'\n", label, selector->positional_id);
            return NMO_CLI_EXIT_ARG_ERROR;
        }
        id = (nmo_object_id_t)parsed_id;
        has_id = true;
    } else if (selector->has_id) {
        id = selector->id;
    }

    if (!has_id && (selector->name == NULL || selector->name[0] == '\0')) {
        fprintf(stderr, "Error: No %s selector specified\n", label);
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    nmo_object_selector_t object_selector = {
        .has_id = has_id,
        .id = id,
        .name = selector->name,
        .required_base_class = selector->required_base_class,
        .allowed_class_ids = selector->allowed_class_ids,
        .allowed_class_count = selector->allowed_class_count
    };
    nmo_status_t status = c->document != NULL
        ? nmo_object_query_resolve_one(c->document, &object_selector, &obj, &id)
        : NMO_ERR_INVALID_ARGUMENT;
    if (status == NMO_ERR_NOT_FOUND) {
        if (object_selector.has_id) {
            fprintf(stderr, "Error: Object %u not found\n", object_selector.id);
        } else {
            fprintf(stderr, "Error: %s '%s' not found\n", label, selector->name);
        }
        return NMO_CLI_EXIT_NOT_FOUND;
    }
    if (status != NMO_OK) {
        /* resolve_one clears its outputs on failure, so look the ID up again
         * to tell a class mismatch from a malformed selector. */
        if (status == NMO_ERR_INVALID_ARGUMENT && object_selector.has_id &&
            c->document != NULL) {
            obj = nmo_object_repository_find_by_id(
                nmo_document_get_repository(c->document), object_selector.id);
        }
        if (status == NMO_ERR_INVALID_ARGUMENT && obj != NULL) {
            fprintf(stderr, "Error: Object %u is not a %s (class %u)\n",
                    object_selector.id, type_label, nmo_object_get_class_id(obj));
            return NMO_CLI_EXIT_ARG_ERROR;
        }
        if (status == NMO_ERR_INVALID_ARGUMENT) {
            fprintf(stderr, "Error: Invalid %s selector\n", label);
            return NMO_CLI_EXIT_ARG_ERROR;
        }
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    *out_object = obj;
    if (out_id != NULL) {
        *out_id = id;
    }
    return NMO_CLI_EXIT_SUCCESS;
}

/* ============================================================================
 * 3. Object iteration
 * ============================================================================ */

typedef struct nmo_core_object_query_bridge {
    const nmo_cmd_ctx_t *cmd;
    nmo_core_object_fn visitor;
    void *user;
} nmo_core_object_query_bridge_t;

static bool nmo_core_object_query_visit(
    size_t object_index,
    nmo_object_t *object,
    void *user_data)
{
    nmo_core_object_query_bridge_t *bridge =
        (nmo_core_object_query_bridge_t *)user_data;
    if (bridge == NULL || bridge->visitor == NULL) {
        return true;
    }
    return bridge->visitor(object_index, object, bridge->cmd, bridge->user) == 0;
}

int nmo_core_object_query_run(const nmo_cmd_ctx_t *c,
                              const nmo_object_query_t *query,
                              nmo_core_object_fn visitor,
                              void *user,
                              nmo_core_iter_result_t *result)
{
    if (c == NULL || c->document == NULL) {
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    nmo_core_object_query_bridge_t bridge = {
        .cmd = c,
        .visitor = visitor,
        .user = user
    };
    nmo_object_query_context_t query_ctx = {
        .repository = nmo_tool_owner_repository(c->document),
        .index = NULL,
        .registry = c->registry
    };
    nmo_object_query_result_t query_result = {0};
    nmo_status_t status = nmo_object_query_iterate(
        &query_ctx,
        query,
        visitor != NULL ? nmo_core_object_query_visit : NULL,
        &bridge,
        &query_result);

    if (result != NULL) {
        result->total = query_result.total;
        result->matched = query_result.matched;
        result->visited = query_result.visited;
    }

    return status == NMO_OK ? NMO_CLI_EXIT_SUCCESS : NMO_CLI_EXIT_INTERNAL_ERROR;
}

int nmo_core_object_query_first(const nmo_cmd_ctx_t *c,
                                const nmo_object_query_t *query,
                                nmo_object_t **out_object,
                                size_t *out_index)
{
    if (c == NULL || c->document == NULL || out_object == NULL) {
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    nmo_status_t status = nmo_object_query_find_first(
        c->document, query, out_object, out_index);
    if (status == NMO_ERR_NOT_FOUND) {
        return NMO_CLI_EXIT_NOT_FOUND;
    }
    return status == NMO_OK ? NMO_CLI_EXIT_SUCCESS : NMO_CLI_EXIT_INTERNAL_ERROR;
}

int nmo_core_object_count(const nmo_cmd_ctx_t *c, size_t *out_count)
{
    if (c == NULL || c->document == NULL || out_count == NULL) {
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    nmo_status_t status = nmo_object_query_count(c->document, NULL, out_count);
    return status == NMO_OK ? NMO_CLI_EXIT_SUCCESS : NMO_CLI_EXIT_INTERNAL_ERROR;
}

nmo_status_t nmo_core_query_set_class_name(
    const nmo_cmd_ctx_t *c,
    nmo_object_query_t *query,
    const char *class_name,
    bool include_derived)
{
    if (c == NULL || query == NULL || class_name == NULL || class_name[0] == '\0') {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_class_id_t class_id = nmo_core_class_id(c, class_name);
    if (class_id == 0) {
        return NMO_ERR_NOT_FOUND;
    }

    query->class_id = class_id;
    query->include_derived_classes = include_derived;
    return NMO_OK;
}

void nmo_core_query_set_class_id(
    nmo_object_query_t *query,
    nmo_class_id_t class_id,
    bool include_derived)
{
    if (query == NULL) {
        return;
    }
    query->class_id = class_id;
    query->include_derived_classes = include_derived;
}

void nmo_core_query_set_name_wildcard(
    nmo_object_query_t *query,
    const char *pattern)
{
    if (query == NULL) {
        return;
    }
    if (pattern == NULL) {
        query->name = NULL;
        query->name_mode = NMO_OBJECT_QUERY_NAME_NONE;
        query->name_case_insensitive = false;
        return;
    }

    query->name = pattern;
    query->name_mode = NMO_OBJECT_QUERY_NAME_WILDCARD;
    query->name_case_insensitive = true;
}

void nmo_core_query_set_object_id(
    nmo_object_query_t *query,
    nmo_object_id_t object_id)
{
    if (query == NULL) {
        return;
    }
    query->object_id = object_id;
}

int nmo_core_query_build(
    const nmo_cmd_ctx_t *c,
    nmo_object_query_t *query,
    const nmo_core_query_build_options_t *opts)
{
    if (c == NULL || query == NULL || opts == NULL) {
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    memset(query, 0, sizeof(*query));

    if (opts->class_name != NULL) {
        if (nmo_core_query_set_class_name(
                c, query, opts->class_name,
                opts->include_derived_classes) != NMO_OK) {
            fprintf(stderr, "Error: Unknown class '%s'\n", opts->class_name);
            return NMO_CLI_EXIT_ARG_ERROR;
        }
    }

    if (opts->name_wildcard != NULL) {
        nmo_core_query_set_name_wildcard(query, opts->name_wildcard);
    }

    if (opts->has_object_id) {
        nmo_core_query_set_object_id(query, opts->object_id);
    }

    return NMO_CLI_EXIT_SUCCESS;
}

bool nmo_core_query_matches_object(
    const nmo_cmd_ctx_t *c,
    const nmo_object_query_t *query,
    const nmo_object_t *object)
{
    if (query == NULL) {
        return true;
    }
    if (c == NULL || object == NULL) {
        return false;
    }

    bool matches = false;
    return nmo_object_query_matches(object, query, c->registry, &matches) == NMO_OK &&
           matches;
}

/* ============================================================================
 * 4. Reference iteration
 * ============================================================================ */

typedef struct nmo_core_ref_bridge {
    const nmo_cmd_ctx_t *cmd;
    nmo_core_ref_fn visitor;
    void *user;
} nmo_core_ref_bridge_t;

static bool nmo_core_visit_ref_edge(
    const nmo_object_refs_edge_t *edge,
    void *user_data)
{
    nmo_core_ref_bridge_t *state = (nmo_core_ref_bridge_t *)user_data;
    if (state == NULL || state->visitor == NULL || edge == NULL || edge->edge == NULL) {
        return true;
    }
    nmo_core_ref_info_t info = {
        .edge = edge->edge,
        .is_incoming = edge->is_incoming,
        .peer = edge->peer,
        .peer_name = edge->peer != NULL ? nmo_object_get_name(edge->peer) : NULL,
        .peer_class_name = edge->peer != NULL
            ? nmo_core_class_name(state->cmd, nmo_object_get_class_id(edge->peer))
            : NULL
    };
    return state->visitor(&info, state->cmd, state->user) == 0;
}

int nmo_core_iter_refs(const nmo_cmd_ctx_t *c,
                       nmo_object_id_t obj_id,
                       unsigned dir,
                       nmo_core_ref_fn visitor, void *user,
                       nmo_core_ref_result_t *result) {
    if (c == NULL || c->document == NULL) {
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    nmo_core_ref_bridge_t bridge = {
        .cmd = c,
        .visitor = visitor,
        .user = user
    };
    nmo_object_refs_result_t refs_result = {0};
    nmo_object_refs_direction_t direction = 0;
    if ((dir & NMO_CORE_REFS_OUT) != 0u) {
        direction = (nmo_object_refs_direction_t)(direction | NMO_OBJECT_REFS_OUTGOING);
    }
    if ((dir & NMO_CORE_REFS_IN) != 0u) {
        direction = (nmo_object_refs_direction_t)(direction | NMO_OBJECT_REFS_INCOMING);
    }

    nmo_status_t status = nmo_object_refs_iterate(
        c->document,
        obj_id,
        direction,
        visitor != NULL ? nmo_core_visit_ref_edge : NULL,
        &bridge,
        &refs_result);
    if (status != NMO_OK) {
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    if (result != NULL) {
        result->outgoing = refs_result.outgoing;
        result->incoming = refs_result.incoming;
    }
    return NMO_CLI_EXIT_SUCCESS;
}

/* ============================================================================
 * 5. Field mutation
 * ============================================================================ */

int nmo_core_set_fields(nmo_cmd_ctx_t *c, nmo_object_id_t object_id,
                        const nmo_field_set_entry_t *entries, size_t entry_count,
                        bool dry_run, nmo_field_set_result_t *out_result)
{
    nmo_field_set_result_t result = {0};
    if (out_result) *out_result = result;

    /* Resolve object -> state + type descriptor once */
    nmo_object_repository_t *repo = nmo_tool_owner_repository(c->document);
    if (!repo) {
        fprintf(stderr, "Error: No object repository\n");
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    nmo_object_t *obj = nmo_object_repository_find_by_id(repo, object_id);
    if (!obj) {
        fprintf(stderr, "Error: Object #%u not found\n", object_id);
        return NMO_CLI_EXIT_NOT_FOUND;
    }

    void *state = nmo_object_get_state(obj);
    if (!state) {
        fprintf(stderr, "Error: Object #%u has no typed state\n", object_id);
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    const nmo_type_descriptor_t *type =
        nmo_type_registry_find_by_class_id_inherited(
            c->registry, nmo_object_get_class_id(obj));
    if (!type) {
        fprintf(stderr, "Error: No type descriptor for object #%u\n", object_id);
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    nmo_document_edit_t *edit = NULL;
    nmo_status_t begin_rc = c->document != NULL
        ? nmo_document_edit_begin(c->document, "cli set fields", &edit)
        : NMO_ERR_INVALID_ARGUMENT;
    if (begin_rc != NMO_OK) {
        fprintf(stderr, "Error: Failed to begin edit: %s\n",
                nmo_error_string(begin_rc));
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    result.changes = entry_count > 0
        ? (nmo_field_set_change_t *)calloc(entry_count, sizeof(*result.changes))
        : NULL;
    if (entry_count > 0 && result.changes == NULL) {
        fprintf(stderr, "Error: Out of memory\n");
        nmo_document_edit_rollback(edit);
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    for (size_t i = 0; i < entry_count; i++) {
        const char *fname = entries[i].field_name;
        const char *vstr  = entries[i].value_str;

        /* Read old value */
        char *old_value = nmo_core_field_value_dup(state, type, c->registry, fname);

        nmo_object_field_edit_t field = {
            .field_name = fname,
            .value_str = vstr,
        };
        nmo_status_t rc =
            nmo_object_edit_set_fields(edit, object_id, &field, 1, NULL);
        if (rc != NMO_OK) {
            fprintf(stderr, "Error: Failed to set '%s' = '%s': %s\n",
                    fname, vstr, nmo_error_string(rc));
            result.failed++;
            free(old_value);
            continue;
        }

        /* Read new value */
        char *new_value = nmo_core_field_value_dup(state, type, c->registry, fname);

        result.changes[result.applied++] = (nmo_field_set_change_t){
            .field_name = fname,
            .old_value = old_value,
            .new_value = new_value,
        };
    }

    if (dry_run || result.failed > 0) {
        nmo_document_edit_rollback(edit);
    } else {
        nmo_status_t commit_rc = nmo_document_edit_commit(edit);
        if (commit_rc != NMO_OK) {
            fprintf(stderr, "Error: Failed to commit edit: %s\n",
                    nmo_error_string(commit_rc));
            result.failed++;
        }
    }

    if (out_result) *out_result = result;
    return result.failed > 0 ? NMO_CLI_EXIT_INTERNAL_ERROR : NMO_CLI_EXIT_SUCCESS;
}

void nmo_field_set_result_free(nmo_field_set_result_t *result)
{
    if (result == NULL) {
        return;
    }
    for (size_t i = 0; i < result->applied && result->changes != NULL; i++) {
        free(result->changes[i].old_value);
        free(result->changes[i].new_value);
    }
    free(result->changes);
    *result = (nmo_field_set_result_t){0};
}

bool nmo_field_set_result_add(nmo_field_set_result_t *result,
                              const char *field_name,
                              char *old_value, char *new_value)
{
    nmo_field_set_change_t *changes = NULL;
    if (result != NULL && old_value != NULL && new_value != NULL) {
        changes = (nmo_field_set_change_t *)realloc(
            result->changes, (result->applied + 1) * sizeof(*changes));
    }
    if (changes == NULL) {
        free(old_value);
        free(new_value);
        return false;
    }
    result->changes = changes;
    changes[result->applied++] = (nmo_field_set_change_t){
        .field_name = field_name,
        .old_value = old_value,
        .new_value = new_value,
    };
    return true;
}

/* "id", "dry_run" and "changes" in JSON; "<label> #<id>:" and the change
 * lines in text. */
static nmo_cli_record_t *nmo_core_field_set_record(
    const char *label, nmo_object_id_t object_id,
    const nmo_field_set_result_t *result, bool dry_run)
{
    nmo_cli_record_t *rec = nmo_cli_record_new();
    bool ok = rec != NULL &&
              nmo_cli_record_uint(rec, "id", NULL, (uint64_t)object_id) &&
              nmo_cli_record_bool(rec, "dry_run", NULL, dry_run) &&
              (label == NULL ||
               nmo_cli_record_raw_fmt(rec, "%s #%u:\n", label, object_id));
    nmo_cli_record_array_t *changes =
        ok ? nmo_cli_record_array(rec, "changes", NULL) : NULL;
    ok = changes != NULL;
    if (ok) {
        nmo_cli_record_array_omit_heading(changes);
        nmo_cli_record_array_inline_items(changes);
    }
    for (size_t i = 0; ok && i < result->applied; i++) {
        const nmo_field_set_change_t *change = &result->changes[i];
        const char *old_value = change->old_value ? change->old_value : "";
        const char *new_value = change->new_value ? change->new_value : "";
        nmo_cli_record_t *item = nmo_cli_record_new();
        ok = item != NULL &&
             nmo_cli_record_str(item, "field", NULL, change->field_name) &&
             nmo_cli_record_str(item, "old", NULL, old_value) &&
             nmo_cli_record_str(item, "new", NULL, new_value) &&
             nmo_cli_record_raw_fmt(item, "  %s: %s -> %s%s\n",
                                    change->field_name, old_value, new_value,
                                    dry_run ? " (dry-run)" : "");
        ok = nmo_cli_record_array_add(ok ? changes : NULL, item);
    }
    if (!ok) {
        nmo_cli_record_free(rec);
        return NULL;
    }
    return rec;
}

void nmo_core_field_set_preview(nmo_cmd_ctx_t *c, const char *label,
                                nmo_object_id_t object_id,
                                const nmo_field_set_result_t *result,
                                bool dry_run)
{
    if (c == NULL || c->is_json || result == NULL) {
        return;
    }
    nmo_cli_record_t *rec =
        nmo_core_field_set_record(label, object_id, result, dry_run);
    if (rec == NULL) {
        fprintf(stderr, "Error: Out of memory\n");
        return;
    }
    nmo_cli_record_print_kv(rec, c->out, 0, c->colorize);
    nmo_cli_record_free(rec);
}

int nmo_core_field_set_report(nmo_cmd_ctx_t *c, const char *cmd_name,
                              nmo_object_id_t object_id,
                              const nmo_field_set_result_t *result,
                              bool dry_run, const char *output_path)
{
    if (c == NULL || result == NULL) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    bool saved = !dry_run && output_path != NULL;
    if (!c->is_json) {
        if (saved) {
            fprintf(c->out, "Saved to: %s\n", output_path);
        }
        return NMO_CLI_EXIT_SUCCESS;
    }
    nmo_cli_record_t *rec =
        nmo_core_field_set_record(NULL, object_id, result, dry_run);
    if (rec != NULL && saved &&
        !nmo_cli_record_str(rec, "output", NULL, output_path)) {
        nmo_cli_record_free(rec);
        rec = NULL;
    }
    return nmo_cmd_ctx_emit_record(c, rec, cmd_name, 0, c->colorize);
}

void nmo_core_object_vec_free(nmo_core_object_vec_t *vec) {
    if (vec) {
        free(vec->objects);
        memset(vec, 0, sizeof(*vec));
    }
}

typedef struct core_vec_collect {
    nmo_core_object_vec_t *vec;
    bool oom;
} core_vec_collect_t;

static int core_object_vec_visitor(size_t index, nmo_object_t *obj,
                                   const nmo_cmd_ctx_t *c, void *user) {
    (void)index;
    (void)c;
    core_vec_collect_t *col = (core_vec_collect_t *)user;
    if (!obj || !col || !col->vec) return 0;
    nmo_core_object_vec_t *vec = col->vec;
    if (vec->count == vec->capacity) {
        size_t cap = vec->capacity ? vec->capacity * 2u : 32u;
        nmo_object_t **grown = (nmo_object_t **)realloc(vec->objects, cap * sizeof(*grown));
        if (!grown) {
            col->oom = true;
            return 1;
        }
        vec->objects = grown;
        vec->capacity = cap;
    }
    vec->objects[vec->count++] = obj;
    return 0;
}

int nmo_core_object_query_collect(const nmo_cmd_ctx_t *c,
                                  const nmo_object_query_t *query,
                                  nmo_core_object_vec_t *out_vec,
                                  nmo_core_iter_result_t *out_result) {
    if (!out_vec) return NMO_CLI_EXIT_ARG_ERROR;
    memset(out_vec, 0, sizeof(*out_vec));
    core_vec_collect_t col = {.vec = out_vec};
    int rc = nmo_core_object_query_run(c, query, core_object_vec_visitor,
                                       &col, out_result);
    if (col.oom) {
        nmo_core_object_vec_free(out_vec);
        fprintf(stderr, "Error: Out of memory\n");
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }
    if (rc != NMO_CLI_EXIT_SUCCESS) {
        nmo_core_object_vec_free(out_vec);
    }
    return rc;
}

nmo_object_id_t *nmo_core_object_vec_extract_ids_alloc(const nmo_core_object_vec_t *vec,
                                                       size_t *out_count) {
    if (out_count) *out_count = 0;
    if (!vec || vec->count == 0) return NULL;
    nmo_object_id_t *ids = (nmo_object_id_t *)malloc(vec->count * sizeof(*ids));
    if (!ids) return NULL;
    for (size_t i = 0; i < vec->count; ++i) {
        ids[i] = nmo_object_get_id(vec->objects[i]);
    }
    if (out_count) *out_count = vec->count;
    return ids;
}

int nmo_core_object_query_collect_ids(const nmo_cmd_ctx_t *c,
                                      const nmo_object_query_t *query,
                                      nmo_object_id_t **out_ids,
                                      size_t *out_count) {
    if (out_ids) *out_ids = NULL;
    if (out_count) *out_count = 0;
    if (!out_ids || !out_count) return NMO_CLI_EXIT_ARG_ERROR;
    nmo_core_object_vec_t vec = {0};
    int rc = nmo_core_object_query_collect(c, query, &vec, NULL);
    if (rc != NMO_CLI_EXIT_SUCCESS) return rc;
    if (vec.count > 0) {
        *out_ids = nmo_core_object_vec_extract_ids_alloc(&vec, out_count);
        if (!*out_ids) rc = NMO_CLI_EXIT_INTERNAL_ERROR;
    }
    nmo_core_object_vec_free(&vec);
    return rc;
}

const char *nmo_core_object_name(const nmo_cmd_ctx_t *c, nmo_object_id_t id) {
    if (id == 0) {
        return NULL;
    }
    nmo_object_t *obj = nmo_core_find_by_id(c, id);
    return obj ? nmo_object_get_name(obj) : NULL;
}

void nmo_core_record_list_push(nmo_core_record_list_t *list,
                               nmo_cli_record_t *item,
                               bool ok)
{
    if (list == NULL) {
        nmo_cli_record_free(item);
        return;
    }
    if (!ok || item == NULL) {
        nmo_cli_record_free(item);
        list->out_of_memory = true;
        return;
    }
    if (list->count == list->capacity) {
        size_t cap = list->capacity ? list->capacity * 2u : 16u;
        nmo_cli_record_t **grown = (nmo_cli_record_t **)realloc(
            list->items, cap * sizeof(*grown));
        if (!grown) {
            nmo_cli_record_free(item);
            list->out_of_memory = true;
            return;
        }
        list->items = grown;
        list->capacity = cap;
    }
    list->items[list->count++] = item;
}

void nmo_core_record_list_free(nmo_core_record_list_t *list) {
    if (list == NULL) {
        return;
    }
    for (size_t i = 0; i < list->count; ++i) {
        nmo_cli_record_free(list->items[i]);
    }
    free(list->items);
    memset(list, 0, sizeof(*list));
}

bool nmo_core_record_list_to_array(nmo_core_record_list_t *list,
                                   nmo_cli_record_t *rec,
                                   const char *key,
                                   const nmo_cli_table_col_t *columns,
                                   size_t column_count)
{
    if (list == NULL) {
        return false;
    }
    nmo_cli_record_array_t *array =
        rec ? nmo_cli_record_array(rec, key, NULL) : NULL;
    bool ok = array != NULL && !list->out_of_memory;
    if (ok && columns != NULL) {
        ok = nmo_cli_record_array_set_table(array, columns, column_count);
    }
    for (size_t i = 0; i < list->count; ++i) {
        if (ok) {
            ok = nmo_cli_record_array_add(array, list->items[i]);
        } else {
            nmo_cli_record_free(list->items[i]);
        }
    }
    free(list->items);
    memset(list, 0, sizeof(*list));
    return ok;
}

typedef struct core_object_list_state {
    const nmo_core_object_list_spec_t *spec;
    nmo_core_record_list_t list;
} core_object_list_state_t;

static int core_object_list_visitor(size_t index,
                                    nmo_object_t *obj,
                                    const nmo_cmd_ctx_t *c,
                                    void *user)
{
    (void)index;
    core_object_list_state_t *st = (core_object_list_state_t *)user;
    if (obj == NULL || st == NULL || st->spec == NULL || st->spec->build_row == NULL) {
        return 0;
    }
    nmo_cli_record_t *rec = nmo_cli_record_new();
    if (rec == NULL) {
        st->list.out_of_memory = true;
        return 1;
    }
    int row_rc = st->spec->build_row(c, obj, rec, st->spec->user_data);
    if (row_rc < 0) {
        nmo_cli_record_free(rec);
        st->list.out_of_memory = true;
        return 1;
    }
    if (row_rc == 0) {
        nmo_cli_record_free(rec);
        return 0;
    }
    nmo_core_record_list_push(&st->list, rec, true);
    return 0;
}

int nmo_core_build_object_list_record(nmo_cmd_ctx_t *c,
                                      const nmo_object_query_t *query,
                                      const nmo_core_object_list_spec_t *spec,
                                      nmo_cli_record_t **out_rec)
{
    if (out_rec == NULL) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    *out_rec = NULL;
    if (c == NULL || spec == NULL || spec->build_row == NULL) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    core_object_list_state_t st = {.spec = spec};
    if (query != NULL) {
        int rc = nmo_core_object_query_run(c, query, core_object_list_visitor, &st, NULL);
        if (rc != NMO_CLI_EXIT_SUCCESS) {
            nmo_core_record_list_free(&st.list);
            return rc;
        }
    }
    nmo_cli_record_t *rec = nmo_cli_record_new();
    bool ok = rec != NULL &&
              nmo_cli_record_uint(rec, "count", NULL, st.list.count) &&
              nmo_cli_record_raw_fmt(rec, "%s: %zu\n\n", spec->title_prefix, st.list.count);
    if (!nmo_core_record_list_to_array(&st.list, ok ? rec : NULL,
                                       spec->array_key, spec->columns, spec->column_count)) {
        nmo_cli_record_free(rec);
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }
    *out_rec = rec;
    return NMO_CLI_EXIT_SUCCESS;
}

int nmo_core_run_object_list(nmo_cmd_ctx_t *c,
                             const nmo_object_query_t *query,
                             const nmo_core_object_list_spec_t *spec)
{
    nmo_cli_record_t *rec = NULL;
    int rc = nmo_core_build_object_list_record(c, query, spec, &rec);
    if (rc != NMO_CLI_EXIT_SUCCESS && rc != NMO_CLI_EXIT_INTERNAL_ERROR) {
        return rc;
    }
    return nmo_cmd_ctx_emit_record(c, rec, spec->command_name, 0, c->colorize);
}

int nmo_core_cmd_object_list(int argc, char **argv,
                             const nmo_cli_global_opts_t *global,
                             const char *usage, const nmo_object_query_t *query,
                             const nmo_core_object_list_spec_t *spec)
{
    nmo_cmd_ctx_t c;
    nmo_cmd_ctx_begin_readonly(&c, global);
    int rc = nmo_cmd_ctx_open_without_args(&c, argc, argv, usage);
    if (rc == NMO_CLI_EXIT_SUCCESS) {
        nmo_object_query_t effective = query ? *query : (nmo_object_query_t){0};
        if (effective.predicate != NULL && effective.predicate_user_data == NULL) {
            effective.predicate_user_data = &c;
        }
        rc = nmo_core_run_object_list(&c, query ? &effective : NULL, spec);
    }
    return nmo_cmd_ctx_done(&c, rc);
}

int nmo_core_parse_show_selector(nmo_cmd_ctx_t *c, int argc, char **argv,
                                 bool in_session,
                                 const nmo_core_show_selector_spec_t *spec,
                                 nmo_core_object_selector_t *out_selector)
{
    if (c == NULL || spec == NULL || out_selector == NULL) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    const nmo_opt_def_t opts[] = {
        {"--id", spec->id_short, NMO_OPT_UINT, spec->id_help},
        {"--name", "-n", NMO_OPT_STRING, spec->name_help},
    };
    enum { OPT_ID, OPT_NAME, OPT_COUNT };
    nmo_opt_val_t vals[OPT_COUNT];
    const char *pos[16];
    nmo_opt_result_t r = NMO_OPT_RESULT(vals, pos);
    int rc = nmo_cmd_ctx_parse(c, argc, argv, opts, OPT_COUNT, &r);
    if (rc != NMO_CLI_EXIT_SUCCESS) {
        return rc;
    }
    bool has_selector_opt = vals[OPT_ID].present || vals[OPT_NAME].present;
    uint32_t min_pos = in_session ? 1u : 2u;
    const char *positional_id =
        (!has_selector_opt && r.pos_count >= min_pos) ? r.pos_args[0] : NULL;
    if (in_session && !has_selector_opt && r.pos_count != 1) {
        fprintf(stderr, "%s\n", spec->in_session_usage);
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    *out_selector = (nmo_core_object_selector_t){
        .has_id = vals[OPT_ID].present,
        .id = nmo_opt_uint_or(&vals[OPT_ID], 0),
        .positional_id = positional_id,
        .name = nmo_opt_str(&vals[OPT_NAME]),
        .required_base_class = spec->required_base_class,
        .allowed_class_ids = spec->allowed_class_ids,
        .allowed_class_count = spec->allowed_class_count,
        .selector_label = spec->selector_label,
        .type_label = spec->type_label,
    };
    return NMO_CLI_EXIT_SUCCESS;
}

