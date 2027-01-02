/**
 * @file behavior_acceleration.c
 * @brief The behavior acceleration of a document: the behavior index it caches,
 *        the parsed behavior interfaces, and the interface views built on them
 *
 * The document (src/document/document_internal.h) keeps the cached index and
 * the dirty flags; this file builds the index with the behavior layer and leaves
 * the document the function that releases it, so the layers below never call
 * into the behavior layer.
 */

#include "behavior_internal.h"
#include "behavior/nmo_behavior_analyze.h"
#include "core/nmo_logger.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/nmo_context.h"

#include <string.h>

static int nmo_document_internal_build_behavior_index(nmo_document_t *document);
static int nmo_document_internal_ensure_behavior_index(nmo_document_t *document);

nmo_behavior_index_t *nmo_document_internal_behavior_index(nmo_document_t *document) {
    if (document == NULL) return NULL;
    int index_result = nmo_document_internal_ensure_behavior_index(document);
    if (index_result != NMO_OK) {
        return NULL;
    }
    return document->behavior_index;
}

static int nmo_document_internal_build_behavior_index(nmo_document_t *document) {
    if (document == NULL || document->context == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    /* Build clears the slots. Reuse the arena-owned header across refreshes. */
    if (document->behavior_index == NULL) {
        document->behavior_index = nmo_behavior_index_create(document->arena);
        document->behavior_index_destroy = nmo_behavior_index_destroy;
        if (document->behavior_index == NULL) {
            return NMO_ERR_NOMEM;
        }
    }
    return nmo_behavior_index_build(document->behavior_index, document);
}

static int nmo_document_internal_ensure_behavior_index(nmo_document_t *document) {
    if (document == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    if (document->behavior_accel_dirty || document->behavior_index == NULL) {
        int build_result = nmo_document_internal_build_behavior_index(document);
        if (build_result != NMO_OK) {
            document->behavior_accel_built = 0;
            document->behavior_accel_dirty = 1;
            return build_result;
        }
        document->behavior_accel_dirty = 0;
    }

    return NMO_OK;
}

nmo_status_t nmo_document_internal_ensure_behavior_acceleration(nmo_document_t *document) {
    if (document == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    if (document->behavior_accel_built &&
        !document->behavior_accel_dirty &&
        !document->behavior_interface_dirty) {
        return NMO_OK;
    }

    int index_result = nmo_document_internal_ensure_behavior_index(document);
    if (index_result != NMO_OK) {
        return index_result;
    }

    if ((document->behavior_interface_dirty || !document->behavior_accel_built) &&
        document->repository != NULL) {
        nmo_logger_t *logger = document->context
            ? nmo_context_get_logger(document->context)
            : NULL;
        nmo_behavior_interface_parse_stats_t stats;
        memset(&stats, 0, sizeof(stats));
        nmo_status_t parse_result = nmo_behavior_parse_all_interfaces_ex(
            document->repository, logger, &stats);
        document->behavior_interface_parse_stats = stats;
        document->behavior_interface_parse_attempted = 1;
        if (parse_result != NMO_OK) {
            if (logger) {
                nmo_log(logger, NMO_LOG_WARN,
                        "Behavior interface parsing reported errors; first status=%d object=%u file_id=%u offset=%zu/%zu",
                        parse_result,
                        stats.first_error_object_id,
                        stats.first_error_file_id,
                        stats.first_error_reader_offset,
                        stats.first_error_chunk_dwords);
            }
        }
        document->behavior_interface_dirty = 0;
    }

    document->behavior_accel_built = 1;
    document->behavior_accel_dirty = 0;
    return NMO_OK;
}

nmo_behavior_index_t *nmo_behavior_get_document_index(nmo_document_t *document) {
    return nmo_document_internal_behavior_index(document);
}

nmo_status_t nmo_behavior_ensure_document_acceleration(nmo_document_t *document) {
    return nmo_document_internal_ensure_behavior_acceleration(document);
}

void nmo_behavior_get_interface_diagnostics(
    const nmo_document_t *document,
    nmo_behavior_interface_diagnostics_t *out_diag)
{
    if (!out_diag) {
        return;
    }
    memset(out_diag, 0, sizeof(*out_diag));
    if (!document) {
        out_diag->status = NMO_ERR_INVALID_ARGUMENT;
        return;
    }

    const nmo_behavior_interface_parse_stats_t *stats =
        &document->behavior_interface_parse_stats;
    out_diag->attempted = document->behavior_interface_parse_attempted;
    out_diag->status = stats->first_error;
    out_diag->available = document->behavior_interface_parse_attempted &&
                          stats->first_error == NMO_OK &&
                          stats->parsed_count > 0;
    out_diag->attempted_count = stats->attempted_count;
    out_diag->parsed_count = stats->parsed_count;
    out_diag->failed_count = stats->failed_count;
    out_diag->skipped_no_arena_count = stats->skipped_no_arena_count;
    out_diag->allocation_failure_count = stats->allocation_failure_count;
    out_diag->first_error_object_id = stats->first_error_object_id;
    out_diag->first_error_file_id = stats->first_error_file_id;
    out_diag->first_error_chunk_version = stats->first_error_chunk_version;
    out_diag->first_error_data_version = stats->first_error_data_version;
    out_diag->first_error_reader_offset = stats->first_error_reader_offset;
    out_diag->first_error_chunk_dwords = stats->first_error_chunk_dwords;
}

void nmo_document_internal_get_behavior_interface_diagnostics(
    const nmo_document_t *document,
    nmo_behavior_interface_diagnostics_t *out_diag)
{
    nmo_behavior_get_interface_diagnostics(document, out_diag);
}
