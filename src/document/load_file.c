/**
 * @file load_file.c
 * @brief High-level file load into a document
 *
 * Selects the IO (mmap for uncompressed files) and delegates to the phased
 * deserializer API in deserializer.c.
 */

#include "document_internal.h"
#include "nmo_deserializer.h"
#include "io/nmo_io.h"
#include "io/nmo_io_file.h"
#include "io/nmo_io_memory.h"
#include "io/nmo_io_mmap.h"
#include "format/nmo_header.h"
#include "core/nmo_logger.h"
#include "core/nmo_error.h"
#include "object/nmo_context.h"
#include "object/nmo_deserialize_context.h"
#include "object/nmo_object_repository.h"
#include "object/nmo_object_system.h"
#include <string.h>

static nmo_load_perf_stats_t *load_perf_sink_from_options(
    const nmo_load_options_t *opts,
    nmo_load_perf_stats_t *local_stats)
{
    if (opts == NULL || !opts->collect_perf_stats) {
        return NULL;
    }
    return (opts->perf_stats != NULL) ? opts->perf_stats : local_stats;
}

static uint64_t load_perf_begin(nmo_load_perf_stats_t *stats) {
    return (stats != NULL) ? nmo_perf_now_ticks() : 0u;
}

static void load_perf_end(nmo_load_perf_stats_t *stats,
                          nmo_load_perf_phase_t phase,
                          uint64_t start_ticks) {
    if (stats == NULL) {
        return;
    }
    uint64_t end_ticks = nmo_perf_now_ticks();
    nmo_load_perf_stats_record(stats, phase, nmo_perf_elapsed_ms(start_ticks, end_ticks));
}

static int nmo_load_profile_is_valid(nmo_load_profile_t profile) {
    return profile == NMO_LOAD_PROFILE_FULL ||
           profile == NMO_LOAD_PROFILE_METADATA ||
           profile == NMO_LOAD_PROFILE_HEADER_ONLY ||
           profile == NMO_LOAD_PROFILE_OBJECTS;
}

/**
 * @brief Detect if a file uses compression by reading its header
 *
 * @param path File path to inspect
 * @return 1 if compressed, 0 if uncompressed, -1 on error
 */
static nmo_status_t nmo_detect_file_compression(const char *path,
                                                int *out_is_compressed) {
    if (path == NULL || out_is_compressed == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_io_interface_t *io = nmo_file_io_open(path, NMO_IO_READ);
    if (io == NULL) {
        return NMO_ERR_FILE_NOT_FOUND;
    }

    /* Parse the file header to check compression flags */
    nmo_file_header_t header;
    nmo_status_t result = nmo_file_header_parse(io, &header);
    nmo_io_close(io);

    if (result != NMO_OK) {
        return result;
    }

    /* Check if any compression is enabled */
    const uint32_t compression_mask =
        NMO_FILE_WRITE_CHUNK_COMPRESSED_OLD |
        NMO_FILE_WRITE_WHOLE_COMPRESSED;
    int is_compressed = (header.file_write_mode & compression_mask) != 0;

    /* Also check if header1 is compressed (pack_size != unpack_size) */
    if (header.hdr1_pack_size != header.hdr1_unpack_size) {
        is_compressed = 1;
    }

    /* And data section compression */
    if (header.data_pack_size != header.data_unpack_size) {
        is_compressed = 1;
    }

    *out_is_compressed = is_compressed;
    return NMO_OK;
}

static nmo_status_t normalize_load_options(
    nmo_document_t *document,
    const nmo_load_options_t *opts,
    nmo_load_options_t *local_opts,
    nmo_load_perf_stats_t *local_perf_stats,
    const nmo_load_options_t **out_opts,
    nmo_load_perf_stats_t **out_perf_stats) {
    if (opts == NULL) {
        *local_opts = nmo_load_options_default();
        opts = local_opts;
    }
    memset(local_perf_stats, 0, sizeof(*local_perf_stats));
    if (opts->collect_perf_stats && opts->perf_stats == NULL) {
        *local_opts = *opts;
        local_opts->perf_stats = local_perf_stats;
        opts = local_opts;
    }
    if (!nmo_load_profile_is_valid(opts->profile)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (opts->profile != NMO_LOAD_PROFILE_FULL &&
        nmo_document_has_materialized_load_state(document)) {
        return NMO_ERR_INVALID_STATE;
    }
    *out_opts = opts;
    *out_perf_stats = load_perf_sink_from_options(opts, local_perf_stats);
    return NMO_OK;
}

static nmo_status_t run_deserializer_pipeline(
    nmo_document_t *document,
    nmo_io_interface_t *io,
    const nmo_load_options_t *opts) {
    nmo_deserializer_t *ds = nmo_deserializer_create(document, io, opts);
    if (ds == NULL) {
        nmo_io_close(io);
        return NMO_ERR_NOMEM;
    }

    nmo_status_t st = nmo_deserializer_parse_header(ds);
    if (st == NMO_OK && (opts->profile == NMO_LOAD_PROFILE_METADATA ||
                         opts->profile == NMO_LOAD_PROFILE_HEADER_ONLY)) {
        nmo_deserializer_destroy(ds);
        return NMO_OK;
    }
    if (st == NMO_OK) {
        st = nmo_deserializer_parse_objects(ds);
    }
    if (st == NMO_OK) {
        st = nmo_deserializer_finalize(ds);
    }

    nmo_deserializer_destroy(ds);
    return st;
}

/**
 * @brief Load file with automatic IO selection
 *
 * Detects compression and uses mmap for uncompressed files when
 * supported, falling back to standard file IO otherwise.
 */
nmo_status_t nmo_load_file(nmo_document_t *document,
                           const char *path,
                           const nmo_load_options_t *opts) {
    if (document == NULL || path == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_load_options_t local_opts;
    nmo_load_perf_stats_t local_perf_stats;
    nmo_load_perf_stats_t *perf_stats = NULL;
    nmo_status_t norm_status = normalize_load_options(
        document, opts, &local_opts, &local_perf_stats, &opts, &perf_stats);
    if (norm_status != NMO_OK) {
        return norm_status;
    }

    nmo_context_t *ctx = nmo_document_get_context(document);
    nmo_logger_t *logger = nmo_context_get_logger(ctx);

    /* Select best IO path automatically (mmap for uncompressed, fallback to standard) */
    uint64_t open_detect_start = load_perf_begin(perf_stats);
    int is_compressed = 0;
    nmo_status_t detect_result =
        nmo_detect_file_compression(path, &is_compressed);
    if (detect_result != NMO_OK) {
        load_perf_end(perf_stats, NMO_LOAD_PERF_OPEN_DETECT, open_detect_start);
        nmo_log(logger, NMO_LOG_ERROR,
                "Failed to inspect file header for compression: %s", path);
        return detect_result;
    }

    nmo_io_interface_t *io = NULL;

    if (!is_compressed && nmo_io_mmap_supported()) {
        nmo_log(logger, NMO_LOG_INFO, "Phase 1: Opening file (mmap): %s", path);
        io = nmo_mmap_io_open(path);
        if (io == NULL) {
            nmo_log(logger, NMO_LOG_WARN,
                    "Failed to open mmap for file, falling back to standard IO: %s", path);
        }
    }

    if (io == NULL) {
        nmo_log(logger, NMO_LOG_INFO, "Phase 1: Opening file: %s", path);
        io = nmo_file_io_open(path, NMO_IO_READ);
        if (io == NULL) {
            nmo_log(logger, NMO_LOG_ERROR, "Failed to open file: %s", path);
            load_perf_end(perf_stats, NMO_LOAD_PERF_OPEN_DETECT, open_detect_start);
            return NMO_ERR_FILE_NOT_FOUND;
        }
    }
    load_perf_end(perf_stats, NMO_LOAD_PERF_OPEN_DETECT, open_detect_start);

    return run_deserializer_pipeline(document, io, opts);
}

nmo_status_t nmo_load_memory(nmo_document_t *document,
                             const void *data,
                             size_t size,
                             const nmo_load_options_t *opts) {
    if (document == NULL || (data == NULL && size > 0u)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_load_options_t local_opts;
    nmo_load_perf_stats_t local_perf_stats;
    nmo_load_perf_stats_t *perf_stats = NULL;
    nmo_status_t norm_status = normalize_load_options(
        document, opts, &local_opts, &local_perf_stats, &opts, &perf_stats);
    if (norm_status != NMO_OK) {
        return norm_status;
    }
    if (size == 0u) {
        return NMO_ERR_TRUNCATED_CHUNK;
    }

    uint64_t open_detect_start = load_perf_begin(perf_stats);
    nmo_io_interface_t *io = nmo_memory_io_open_read(data, size);
    load_perf_end(perf_stats, NMO_LOAD_PERF_OPEN_DETECT, open_detect_start);
    if (io == NULL) {
        return NMO_ERR_NOMEM;
    }

    return run_deserializer_pipeline(document, io, opts);
}

/*
 * What a full load does for one object: the schema reads its chunk, then its
 * own dependency hooks run as finalize runs them (a failed hook is logged and
 * the state kept). The document-wide steps of finalize are not run.
 */
nmo_status_t nmo_document_load_object_state(nmo_document_t *document, nmo_object_id_t id)
{
    if (document == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (!document->deferred_object_states) {
        return NMO_ERR_INVALID_STATE;
    }
    nmo_object_repository_t *repo = nmo_document_internal_repository(document);
    nmo_object_t *obj = repo != NULL ? nmo_object_repository_find_by_id(repo, id) : NULL;
    if (obj == NULL) {
        return NMO_ERR_NOT_FOUND;
    }
    if (obj->state != NULL) {
        return NMO_OK;
    }
    nmo_context_t *ctx = nmo_document_get_context(document);
    const nmo_type_runtime_t *type_rt = ctx != NULL ? nmo_context_get_type_runtime(ctx) : NULL;
    if (type_rt == NULL) {
        return NMO_ERR_INVALID_STATE;
    }

    nmo_status_t result = nmo_object_system_deserialize_object(
        obj, repo, type_rt, nmo_document_internal_arena(document),
        NMO_DESER_FLAG_FILE_MODE | NMO_DESER_FLAG_PRESERVE_RAW);
    if (result != NMO_OK || obj->state == NULL) {
        return result;
    }

    const nmo_type_descriptor_t *type = runtime_find_type_for_object(type_rt, obj);
    if (type == NULL || type->vtable == NULL) {
        return NMO_OK;
    }
    nmo_status_t hook_result = NMO_OK;
    if (type->vtable->prepare_dependencies != NULL) {
        hook_result = type->vtable->prepare_dependencies(obj->state, type, repo);
    }
    if (hook_result == NMO_OK && type->vtable->remap_dependencies != NULL) {
        hook_result = type->vtable->remap_dependencies(obj->state, type, repo);
    }
    if (hook_result == NMO_ERR_NOMEM || hook_result == NMO_ERR_INTERNAL) {
        return hook_result;
    }
    if (hook_result != NMO_OK) {
        nmo_log(nmo_context_get_logger(ctx), NMO_LOG_WARN,
                "Load hook failed for object %u: %d", obj->id, hook_result);
    }
    return NMO_OK;
}
