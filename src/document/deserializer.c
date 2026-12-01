/**
 * @file deserializer.c
 * @brief Phased deserializer pipeline and internal ID-remapping
 */

#include "nmo_deserializer.h"
#include "nmo_id_mapping.h"
#include "document_internal.h"

#include "nmo_document_pipeline.h"
#include "object/nmo_context.h"
#include "object/nmo_statesave_ids.h"
#include "nmo_runtime_kernel.h"
#include "nmo_reference_resolver.h"

/* Plugin dependency checking uses extension layer (diagnostic only).
 * The document layer accesses this through its accessors, not direct include. */

#include "object/nmo_object_repository.h"
#include "object/nmo_object_system.h"
#include "object/nmo_shadow_storage.h"
#include "object/nmo_serialize_context.h"
#include "object/nmo_deserialize_context.h"

#include "format/nmo_header.h"
#include "format/nmo_header1.h"
#include "format/nmo_data.h"
#include "format/nmo_chunk.h"
#include "format/nmo_chunk_api.h"
#include "format/nmo_object.h"
#include "format/nmo_manager.h"
#include "format/nmo_manager_registry.h"

#include "type/nmo_type_system.h"

#include "io/nmo_io.h"

#include "core/nmo_arena.h"
#include "core/nmo_hash_table.h"
#include "core/nmo_hash.h"
#include "core/nmo_logger.h"
#include "core/nmo_guid.h"
#include "core/nmo_error.h"
#include "core/nmo_utils.h"

#include <stdlib.h>
#include <string.h>
#include <stdalign.h>

#include "load_diagnostics_internal.h"

#include "miniz.h"

#define NMO_PARSER_MAX_HEADER1_SIZE (64u * 1024u * 1024u)

/* ============================================================================
 * Deserializer context (opaque)
 * ============================================================================ */

typedef struct nmo_deserializer {
    /* Document + IO */
    nmo_document_t *document;
    nmo_io_interface_t *io;
    nmo_load_options_t options;
    nmo_load_stats_t stats;
    nmo_load_perf_stats_t local_perf_stats;
    nmo_load_perf_stats_t *perf_stats;

    /* Derived from the document */
    nmo_context_t *ctx;
    nmo_arena_t *arena;
    /* What only the load reads: the file's sections as read and unpacked,
     * Header1's object table and the data section's entries. It goes with
     * the deserializer; what the document keeps stays in arena. */
    nmo_arena_t *load_arena;
    /* The data section as read and as unpacked, from the document arena's
     * allocator. They are freed once the section is parsed: every chunk
     * copies its bytes out. */
    nmo_allocator_t section_allocator;
    uint8_t *section_packed;
    uint8_t *section_unpacked;
    nmo_object_repository_t *repo;
    nmo_logger_t *logger;
    nmo_shadow_storage_t *shadow_storage;
    nmo_chunk_pool_t *chunk_pool;
    /* NMO_LOAD_DISCARD_CHUNKS: the objects' chunks, freed once their states are decoded */
    nmo_arena_t *chunk_arena;

    /* Header data */
    nmo_file_header_t header;
    nmo_header1_t hdr1;
    const uint8_t *hdr1_packed;     /* Header1 as stored, for the file checksum (load arena) */

    /* Data section */
    nmo_data_section_t data_sect;

    /* ID remapping */
    nmo_id_mapping_t *id_mapping;

    /* Phase tracking: 0=none, 1=header, 2=objects, 3=finalized */
    int phase_completed;
} nmo_deserializer_t;

/* ============================================================================
 * Callback wrappers for object_system decoupling
 * ============================================================================ */

static nmo_status_t cb_id_register(void *ctx, nmo_object_t *obj, nmo_object_id_t file_index) {
    return nmo_id_mapping_register((nmo_id_mapping_t *)ctx, obj, file_index);
}

static nmo_status_t cb_id_lookup(void *ctx, nmo_object_id_t file_index, nmo_object_id_t *out_id) {
    return nmo_id_mapping_get_runtime_id((const nmo_id_mapping_t *)ctx, file_index, out_id);
}

static uint64_t load_perf_begin(const nmo_deserializer_t *ds) {
    return (ds != NULL && ds->perf_stats != NULL) ? nmo_perf_now_ticks() : 0u;
}

static void load_perf_end(const nmo_deserializer_t *ds,
                          nmo_load_perf_phase_t phase,
                          uint64_t start_ticks) {
    if (ds == NULL || ds->perf_stats == NULL) {
        return;
    }
    uint64_t end_ticks = nmo_perf_now_ticks();
    nmo_load_perf_stats_record(ds->perf_stats, phase,
                               nmo_perf_elapsed_ms(start_ticks, end_ticks));
}

/* ============================================================================
 * Static helpers (migrated from load.c)
 * ============================================================================ */

static int nmo_shadow_buffer_append(nmo_arena_t *arena,
                                    uint8_t **buffer,
                                    size_t *size,
                                    size_t *capacity,
                                    const void *data,
                                    size_t data_size) {
    if (data_size == 0) {
        return NMO_OK;
    }

    const size_t max_size = (size_t)-1;
    if (*size > max_size - data_size) {
        return NMO_ERR_INVALID_FORMAT;
    }

    size_t required = *size + data_size;

    if (required > *capacity) {
        size_t new_capacity = (*capacity != 0) ? (*capacity * 2) : 256;

        if (*capacity != 0 && new_capacity < *capacity) {
            return NMO_ERR_INVALID_FORMAT;
        }

        while (new_capacity < required) {
            if (new_capacity > (max_size / 2)) {
                new_capacity = required;
                break;
            }
            new_capacity *= 2;
        }

        uint8_t *new_buffer = (uint8_t *)nmo_arena_alloc(arena, new_capacity, 1);
        if (new_buffer == NULL) {
            return NMO_ERR_NOMEM;
        }

        if (*buffer != NULL && *size > 0) {
            memcpy(new_buffer, *buffer, *size);
        }

        *buffer = new_buffer;
        *capacity = new_capacity;
    }

    memcpy(*buffer + *size, data, data_size);
    *size += data_size;
    return NMO_OK;
}

static int nmo_shadow_buffer_append_u32(nmo_arena_t *arena,
                                        uint8_t **buffer,
                                        size_t *size,
                                        size_t *capacity,
                                        uint32_t value) {
    uint8_t bytes[4];
    bytes[0] = (uint8_t)(value & 0xFFu);
    bytes[1] = (uint8_t)((value >> 8) & 0xFFu);
    bytes[2] = (uint8_t)((value >> 16) & 0xFFu);
    bytes[3] = (uint8_t)((value >> 24) & 0xFFu);
    return nmo_shadow_buffer_append(arena, buffer, size, capacity, bytes, sizeof(bytes));
}

/* Seekable sources can reject impossible wire extents before allocating their
 * advertised size. Streaming backends still use the normal exact-read checks. */
static nmo_status_t deserializer_require_bytes(nmo_io_interface_t *io, uint64_t size)
{
    if (size == 0u || io->seek == NULL || io->tell == NULL) {
        return NMO_OK;
    }
    const int64_t position = nmo_io_tell(io);
    if (position < 0 || nmo_io_seek(io, 0, NMO_SEEK_END) != NMO_OK) {
        return NMO_OK;
    }
    const int64_t end = nmo_io_tell(io);
    const nmo_status_t restore_status = nmo_io_seek(io, position, NMO_SEEK_SET);
    if (restore_status != NMO_OK) {
        return restore_status;
    }
    if (end < 0) {
        return NMO_OK;
    }
    return end < position || size > (uint64_t)(end - position)
        ? NMO_ERR_TRUNCATED_CHUNK : NMO_OK;
}

static int nmo_load_included_files(
    nmo_document_t *document,
    nmo_io_interface_t *io,
    const nmo_header1_t *hdr1,
    nmo_logger_t *logger,
    nmo_shadow_storage_t *shadow_storage,
    int preserve_shadow,
    uint32_t max_name_len,
    uint32_t max_data_size
) {
    if (document == NULL || io == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    uint32_t expected = (hdr1 != NULL) ? hdr1->included_file_count : 0;
    uint32_t parsed = 0;
    uint32_t initial_count = 0;
    (void)nmo_document_get_included_files(document, &initial_count);
    nmo_arena_t *arena = nmo_document_internal_arena(document);

    uint8_t *shadow_blob = NULL;
    size_t shadow_size = 0;
    size_t shadow_capacity = 0;

    if (!preserve_shadow || shadow_storage == NULL) {
        shadow_storage = NULL;
    }

    int result = NMO_OK;

    while (parsed < expected) {
        uint32_t name_len = 0;
        int read_result = nmo_io_read_u32(io, &name_len);
        if (read_result != NMO_OK) {
            if (read_result == NMO_ERR_EOF) {
                break;
            }

            nmo_log(logger, NMO_LOG_WARN,
                    "Failed to read included filename length: %d", read_result);
            result = read_result;
            goto cleanup;
        }

        if (max_name_len == 0) {
            max_name_len = NMO_LOAD_DEFAULT_MAX_INCLUDED_NAME_LEN;
        }
        if (name_len > INT32_MAX || name_len > max_name_len) {
            nmo_log(logger, NMO_LOG_ERROR,
                    "Included filename too large (%u bytes)", name_len);
            result = NMO_ERR_INVALID_FORMAT;
            goto cleanup;
        }

        result = deserializer_require_bytes(io, (uint64_t)name_len + sizeof(uint32_t));
        if (result != NMO_OK) {
            goto cleanup;
        }

        const size_t name_alloc_size = (size_t)name_len + 1u;

        if (shadow_storage != NULL) {
            int append_result = nmo_shadow_buffer_append_u32(
                arena, &shadow_blob, &shadow_size, &shadow_capacity, name_len);
            if (append_result != NMO_OK) {
                result = append_result;
                goto cleanup;
            }
        }

        char *name_buf = (char *) nmo_arena_alloc(arena, name_alloc_size, 1);
        if (name_buf == NULL) {
            result = NMO_ERR_NOMEM;
            goto cleanup;
        }

        if (name_len > 0) {
            size_t bytes_read = 0;
            int name_read = nmo_io_read(io, name_buf, name_len, &bytes_read);
            if (name_read != NMO_OK || bytes_read != name_len) {
                nmo_log(logger, NMO_LOG_ERROR,
                        "Failed to read included filename payload");
                result = (name_read != NMO_OK) ? name_read : NMO_ERR_TRUNCATED_CHUNK;
                goto cleanup;
            }
        }
        name_buf[name_len] = '\0';

        if (shadow_storage != NULL && name_len > 0) {
            int append_result = nmo_shadow_buffer_append(
                arena, &shadow_blob, &shadow_size, &shadow_capacity, name_buf, name_len);
            if (append_result != NMO_OK) {
                result = append_result;
                goto cleanup;
            }
        }

        uint32_t data_size_val = 0;
        int size_result = nmo_io_read_u32(io, &data_size_val);
        if (size_result != NMO_OK) {
            nmo_log(logger, NMO_LOG_ERROR,
                    "Failed to read included file size for '%s'", name_buf);
            result = size_result == NMO_ERR_EOF
                ? NMO_ERR_TRUNCATED_CHUNK
                : size_result;
            goto cleanup;
        }

        if (max_data_size == 0) {
            max_data_size = NMO_LOAD_DEFAULT_MAX_INCLUDED_FILE_SIZE;
        }
        if (data_size_val > INT32_MAX || data_size_val > max_data_size) {
            nmo_log(logger, NMO_LOG_ERROR,
                "Included file '%s' too large (%u bytes)", name_buf, data_size_val);
            result = NMO_ERR_INVALID_FORMAT;
            goto cleanup;
        }

        result = deserializer_require_bytes(io, data_size_val);
        if (result != NMO_OK) {
            goto cleanup;
        }

        if (shadow_storage != NULL) {
            int append_result = nmo_shadow_buffer_append_u32(
                arena, &shadow_blob, &shadow_size, &shadow_capacity, data_size_val);
            if (append_result != NMO_OK) {
                result = append_result;
                goto cleanup;
            }
        }

        void *payload = NULL;
        if (data_size_val > 0) {
            payload = nmo_arena_alloc(arena, data_size_val, 1);
            if (payload == NULL) {
                result = NMO_ERR_NOMEM;
                goto cleanup;
            }

            size_t bytes_read = 0;
            int data_result = nmo_io_read(io, payload, data_size_val, &bytes_read);
            if (data_result != NMO_OK || bytes_read != data_size_val) {
                nmo_log(logger, NMO_LOG_ERROR,
                        "Failed to read included payload for '%s'", name_buf);
                result = (data_result != NMO_OK) ? data_result : NMO_ERR_TRUNCATED_CHUNK;
                goto cleanup;
            }
        }

        if (shadow_storage != NULL && data_size_val > 0) {
            int append_result = nmo_shadow_buffer_append(
                arena, &shadow_blob, &shadow_size, &shadow_capacity, payload, data_size_val);
            if (append_result != NMO_OK) {
                result = append_result;
                goto cleanup;
            }
        }

        int add_result = nmo_document_internal_add_included_file_borrowed(
            document,
            name_buf,
            payload,
            data_size_val);
        if (add_result != NMO_OK) {
            result = add_result;
            goto cleanup;
        }

        if (hdr1 != NULL && hdr1->included_files != NULL && parsed < hdr1->included_file_count) {
            const nmo_included_file_desc_t *desc = &hdr1->included_files[parsed];
            if (desc->name != NULL && strcmp(desc->name, name_buf) != 0) {
                nmo_log(logger, NMO_LOG_WARN,
                        "Included file #%u name mismatch (Header1='%s', Payload='%s')",
                        parsed, desc->name, name_buf);
            }
            if (desc->data_size != data_size_val) {
                nmo_log(logger, NMO_LOG_INFO,
                        "Included file '%s' size mismatch (Header1=%u, Payload=%u)",
                        name_buf, desc->data_size, data_size_val);
            }
        }

        parsed++;
    }

    if (expected > parsed) {
        nmo_log(logger, NMO_LOG_ERROR,
                "  Header references %u included file(s), parsed %u entries",
                expected, parsed);
        result = NMO_ERR_TRUNCATED_CHUNK;
        goto cleanup;
    }

cleanup:
    if (shadow_storage != NULL && result == NMO_OK) {
        int shadow_result = nmo_shadow_capture_included_files(
            shadow_storage, shadow_blob, shadow_size);
        if (shadow_result != NMO_OK) {
            result = shadow_result;
        }
    }

    if (result != NMO_OK) {
        uint32_t current_count = 0;
        (void)nmo_document_get_included_files(document, &current_count);
        while (current_count > initial_count) {
            int rollback_result = nmo_document_internal_remove_included_file(
                document, current_count - 1u);
            if (rollback_result != NMO_OK) {
                nmo_log(logger, NMO_LOG_ERROR,
                        "Failed to roll back included file after load error: %d",
                        rollback_result);
                result = rollback_result;
                break;
            }
            current_count--;
        }
    }

    return result;
}

/* ============================================================================
 * Default load options
 * ============================================================================ */

nmo_load_options_t nmo_load_options_default(void) {
    nmo_load_options_t opts;
    memset(&opts, 0, sizeof(opts));
    opts.flags = NMO_LOAD_DEFAULT;
    opts.profile = NMO_LOAD_PROFILE_FULL;
    opts.max_included_name_len = NMO_LOAD_DEFAULT_MAX_INCLUDED_NAME_LEN;
    opts.max_included_file_size = NMO_LOAD_DEFAULT_MAX_INCLUDED_FILE_SIZE;
    opts.max_unpacked_size = NMO_LOAD_DEFAULT_MAX_UNPACKED_SIZE;
    opts.max_object_count = NMO_LOAD_DEFAULT_MAX_OBJECT_COUNT;
    return opts;
}

void nmo_load_diagnostics_init(nmo_load_diagnostics_t *diagnostics)
{
    if (diagnostics != NULL) {
        memset(diagnostics, 0, sizeof(*diagnostics));
    }
}

void nmo_load_diagnostics_reset(nmo_load_diagnostics_t *diagnostics)
{
    if (diagnostics != NULL) {
        diagnostics->count = 0;
    }
}

void nmo_load_diagnostics_destroy(nmo_load_diagnostics_t *diagnostics)
{
    if (diagnostics == NULL) {
        return;
    }
    free(diagnostics->issues);
    memset(diagnostics, 0, sizeof(*diagnostics));
}

/* ============================================================================
 * Phased deserializer API
 * ============================================================================ */

nmo_deserializer_t *nmo_deserializer_create(
    nmo_document_t *document,
    nmo_io_interface_t *io,
    const nmo_load_options_t *options)
{
    if (document == NULL || io == NULL) {
        return NULL;
    }

    nmo_arena_t *arena = nmo_document_internal_arena(document);
    if (arena == NULL) {
        return NULL;
    }

    nmo_allocator_t arena_allocator;
    if (nmo_arena_get_allocator(arena, &arena_allocator) != NMO_OK) {
        return NULL;
    }
    nmo_arena_t *load_arena = nmo_arena_create(&arena_allocator, 64u * 1024u);
    if (load_arena == NULL) {
        return NULL;
    }

    nmo_deserializer_t *ds = (nmo_deserializer_t *)nmo_arena_alloc(
        arena, sizeof(nmo_deserializer_t), sizeof(void *));
    if (ds == NULL) {
        nmo_arena_destroy(load_arena);
        return NULL;
    }
    memset(ds, 0, sizeof(nmo_deserializer_t));
    ds->load_arena = load_arena;
    ds->section_allocator = arena_allocator;

    ds->document = document;
    ds->io = io;

    if (options != NULL) {
        ds->options = *options;
    } else {
        ds->options = nmo_load_options_default();
    }
    if (ds->options.diagnostics != NULL) {
        nmo_load_diagnostics_reset(ds->options.diagnostics);
    }
    if (ds->options.collect_perf_stats) {
        ds->perf_stats = (ds->options.perf_stats != NULL)
            ? ds->options.perf_stats
            : &ds->local_perf_stats;
        ds->options.perf_stats = ds->perf_stats;
    }

    /* Derive subsystems from document */
    ds->ctx = nmo_document_get_context(document);
    ds->arena = arena;
    ds->repo = nmo_document_internal_repository(document);
    ds->logger = nmo_context_get_logger(ds->ctx);
    ds->shadow_storage = nmo_document_internal_shadow_storage(document);
    ds->chunk_pool = NULL;
    ds->phase_completed = 0;
    ds->id_mapping = NULL;

    return ds;
}

/* NMO_LOAD_DISCARD_CHUNKS: the data section was parsed into the chunk arena. The manager array
   and chunks are copied into the document's arena, which keeps them, and what decoding a state
   takes from an object's chunk (the sub-chunks it reads: a behavior's interface chunk, a
   parameter's value) is made there too */
static nmo_status_t deserializer_keep_managers(nmo_deserializer_t *ds, nmo_arena_t *arena)
{
    nmo_data_section_t *section = &ds->data_sect;
    if (section->managers != NULL && section->manager_count != 0) {
        nmo_manager_data_t *managers = nmo_arena_alloc(
            arena, (size_t)section->manager_count * sizeof(*managers), alignof(nmo_manager_data_t));
        if (managers == NULL) return NMO_ERR_NOMEM;
        for (uint32_t i = 0; i < section->manager_count; i++) {
            managers[i] = section->managers[i];
            if (managers[i].chunk != NULL) {
                managers[i].chunk = nmo_chunk_clone(section->managers[i].chunk, arena);
                if (managers[i].chunk == NULL) return NMO_ERR_NOMEM;
            }
        }
        section->managers = managers;
    }
    for (uint32_t i = 0; section->objects != NULL && i < section->object_count; i++) {
        if (section->objects[i].chunk != NULL) section->objects[i].chunk->arena = arena;
    }
    return NMO_OK;
}

/* NMO_LOAD_DISCARD_CHUNKS: the objects this load made let go of their chunks, which go */
static void deserializer_discard_chunks(nmo_deserializer_t *ds)
{
    if (ds->chunk_arena == NULL) return;
    size_t count = ds->repo != NULL ? nmo_object_repository_get_count(ds->repo) : 0u;
    for (size_t i = 0; i < count; i++) {
        nmo_object_t *object = nmo_object_repository_get_by_index(ds->repo, i);
        if (object != NULL && object->chunk != NULL && nmo_arena_owns(ds->chunk_arena, object->chunk)) {
            object->chunk = NULL;
        }
    }
    for (uint32_t i = 0; ds->data_sect.objects != NULL && i < ds->data_sect.object_count; i++) {
        ds->data_sect.objects[i].chunk = NULL;
    }
    nmo_arena_destroy(ds->chunk_arena);
    ds->chunk_arena = NULL;
    nmo_document_internal_set_chunks_discarded(ds->document);
}

static void deserializer_clear_chunk_file_context(nmo_chunk_t *chunk)
{
    if (chunk == NULL) return;
    chunk->file_context = NULL;
    nmo_chunk_t **subs = chunk->chunks.count > 0
        ? NMO_ARENA_ARRAY_DATA(nmo_chunk_t *, &chunk->chunks)
        : NULL;
    for (size_t i = 0; i < chunk->chunks.count; ++i) {
        deserializer_clear_chunk_file_context(subs[i]);
    }
}

nmo_status_t nmo_deserializer_parse_header(nmo_deserializer_t *ds)
{
    if (ds == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (ds->phase_completed != 0) {
        return NMO_ERR_INVALID_STATE;
    }

    nmo_document_t *document = ds->document;
    nmo_io_interface_t *io = ds->io;
    nmo_arena_t *arena = ds->arena;
    nmo_logger_t *logger = ds->logger;
    const nmo_load_flags_t flags = ds->options.flags;
    const int preserve_shadow = (flags & NMO_LOAD_PRESERVE_SHADOW) != 0;

    if (ds->options.profile != NMO_LOAD_PROFILE_FULL &&
        nmo_document_has_materialized_load_state(document)) {
        return NMO_ERR_INVALID_STATE;
    }
    if ((flags & NMO_LOAD_DISCARD_CHUNKS) != 0 &&
        (ds->options.profile != NMO_LOAD_PROFILE_FULL || preserve_shadow)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    if (ds->shadow_storage != NULL) {
        nmo_shadow_storage_reset(ds->shadow_storage);
        if (!preserve_shadow) {
            ds->shadow_storage = NULL;
        }
    }

    nmo_document_internal_reset_reference_resolver(document);

    /* Phase 2: Parse File Header */
    nmo_log(logger, NMO_LOG_INFO, "Phase 2: Parsing file header");
    nmo_status_t result = nmo_file_header_parse(io, &ds->header);
    if (result != NMO_OK) {
        nmo_log(logger, NMO_LOG_ERROR, "Failed to parse file header");
        return result;
    }

    result = nmo_file_header_validate(&ds->header);
    if (result != NMO_OK) {
        nmo_log(logger, NMO_LOG_ERROR, "Invalid file header");
        return result;
    }

    /* CKFile's parser and decompressor take signed byte counts. Below version
     * 5 there are no data size fields; below version 7 Header1 is ignored. */
    if (ds->header.file_version >= 5u &&
        (ds->header.data_pack_size > INT32_MAX || ds->header.data_unpack_size > INT32_MAX)) {
        return NMO_ERR_INVALID_FORMAT;
    }
    const uint64_t packed_header_size = ds->header.file_version >= 7u
        ? ds->header.hdr1_pack_size : 0u;
    const uint64_t packed_data_size = ds->header.file_version >= 5u
        ? ds->header.data_pack_size : 0u;
    result = deserializer_require_bytes(io, packed_header_size + packed_data_size);
    if (result != NMO_OK) {
        return result;
    }

    /* The caller's limits, checked against what the header declares before
     * anything is allocated for it. From version 7 the header holds the object
     * table; below it the data section has the count, checked there. */
    const uint64_t unpacked_size =
        (ds->header.file_version >= 7u ? (uint64_t)ds->header.hdr1_unpack_size : 0u) +
        (ds->header.file_version >= 5u ? (uint64_t)ds->header.data_unpack_size : 0u);
    if (ds->options.max_unpacked_size != 0u && unpacked_size > ds->options.max_unpacked_size) {
        nmo_log(logger, NMO_LOG_ERROR, "File unpacks to %llu bytes, over the limit of %llu",
                (unsigned long long)unpacked_size,
                (unsigned long long)ds->options.max_unpacked_size);
        return NMO_ERR_LIMIT_EXCEEDED;
    }
    if (ds->header.file_version >= 7u && ds->options.max_object_count != 0u &&
        ds->header.object_count > ds->options.max_object_count) {
        nmo_log(logger, NMO_LOG_ERROR, "File holds %u objects, over the limit of %u",
                ds->header.object_count, ds->options.max_object_count);
        return NMO_ERR_LIMIT_EXCEEDED;
    }

    /* Phase 3: Read and Decompress Header1 */
    nmo_log(logger, NMO_LOG_INFO, "Phase 3: Reading header1 (size: %u bytes)",
            ds->header.hdr1_pack_size);

    memset(&ds->hdr1, 0, sizeof(nmo_header1_t));
    ds->hdr1_packed = NULL;
    ds->hdr1.object_count = ds->header.object_count;

    if (ds->header.file_version >= 7u &&
        ((ds->header.hdr1_pack_size > 0 && ds->header.hdr1_unpack_size == 0) ||
         (ds->header.hdr1_pack_size == 0 && ds->header.hdr1_unpack_size > 0))) {
        nmo_log(logger, NMO_LOG_ERROR, "Invalid header1 size fields");
        return NMO_ERR_INVALID_ARGUMENT;
    }

    if (ds->header.file_version >= 7u &&
        (ds->header.hdr1_pack_size > NMO_PARSER_MAX_HEADER1_SIZE ||
         ds->header.hdr1_unpack_size > NMO_PARSER_MAX_HEADER1_SIZE)) {
        nmo_log(logger, NMO_LOG_ERROR, "Header1 size exceeds limit");
        return NMO_ERR_INVALID_ARGUMENT;
    }

    /* The header-only profile stops at the file header. Below version 7 the
     * engine reads no Header1 (CKFile::ReadFileHeaders leaves the cursor at the
     * data section whatever the size fields say); the object table is built
     * from the data section in Phase 8. */
    if (ds->options.profile == NMO_LOAD_PROFILE_HEADER_ONLY) {
        nmo_log(logger, NMO_LOG_INFO, "  Header1 not read (header-only profile)");
        ds->hdr1.object_count = 0;
    } else if (ds->header.file_version < 7u) {
        nmo_log(logger, NMO_LOG_INFO, "  No header1 below file version 7");
        ds->hdr1.object_count = 0;
    } else if (ds->header.hdr1_pack_size == 0 || ds->header.hdr1_unpack_size == 0) {
        nmo_log(logger, NMO_LOG_INFO, "  No header1 data (empty file or minimal format)");
        ds->hdr1.plugin_dep_count = 0;
        ds->hdr1.plugin_deps = NULL;
    } else {
        /* Read packed header1 data */
        void *packed_hdr1 = nmo_arena_alloc(ds->load_arena, ds->header.hdr1_pack_size, 16);
        if (packed_hdr1 == NULL) {
            nmo_log(logger, NMO_LOG_ERROR, "Failed to allocate packed header1 buffer");
            return NMO_ERR_NOMEM;
        }

        size_t bytes_read = 0;
        uint64_t read_start = load_perf_begin(ds);
        int read_result = nmo_io_read(io, packed_hdr1, ds->header.hdr1_pack_size, &bytes_read);
        load_perf_end(ds, NMO_LOAD_PERF_HEADER1_READ, read_start);
        if (read_result != NMO_OK) {
            nmo_log(logger, NMO_LOG_ERROR, "Failed to read header1 data");
            return read_result;
        }
        if (bytes_read != ds->header.hdr1_pack_size) {
            nmo_log(logger, NMO_LOG_ERROR, "Truncated header1 data");
            return NMO_ERR_TRUNCATED_CHUNK;
        }

        ds->hdr1_packed = (const uint8_t *)packed_hdr1;

        /* Decompress if needed */
        void *hdr1_data = NULL;
        size_t hdr1_size = 0;

        if (ds->header.hdr1_pack_size != ds->header.hdr1_unpack_size) {
            nmo_log(logger, NMO_LOG_INFO, "  Decompressing header1: %u -> %u bytes",
                    ds->header.hdr1_pack_size, ds->header.hdr1_unpack_size);

            if (!nmo_inflate_size_possible(ds->header.hdr1_pack_size,
                                           ds->header.hdr1_unpack_size)) {
                nmo_log(logger, NMO_LOG_ERROR,
                        "Header1 cannot inflate from %u to %u bytes",
                        ds->header.hdr1_pack_size, ds->header.hdr1_unpack_size);
                return NMO_ERR_INVALID_FORMAT;
            }
            hdr1_data = nmo_arena_alloc(ds->load_arena, ds->header.hdr1_unpack_size, 16);
            if (hdr1_data == NULL) {
                nmo_log(logger, NMO_LOG_ERROR, "Failed to allocate unpacked header1 buffer");
                return NMO_ERR_NOMEM;
            }

            mz_ulong dest_len = ds->header.hdr1_unpack_size;
            uint64_t inflate_start = load_perf_begin(ds);
            int uncompress_result = mz_uncompress((unsigned char *) hdr1_data, &dest_len,
                                                  (const unsigned char *) packed_hdr1,
                                                  ds->header.hdr1_pack_size);
            load_perf_end(ds, NMO_LOAD_PERF_HEADER1_INFLATE, inflate_start);
            if (uncompress_result != MZ_OK) {
                nmo_log(logger, NMO_LOG_ERROR, "Failed to decompress header1: %d",
                        uncompress_result);
                return NMO_ERR_DECOMPRESSION_FAILED;
            }

            if (dest_len != ds->header.hdr1_unpack_size) {
                nmo_log(logger, NMO_LOG_ERROR, "Header1 decompression size mismatch: expected %u, got %lu",
                        ds->header.hdr1_unpack_size, dest_len);
                return NMO_ERR_DECOMPRESSION_FAILED;
            }

            hdr1_size = dest_len;
            nmo_log(logger, NMO_LOG_INFO, "  Decompression successful: %zu bytes", hdr1_size);
        } else {
            /* Already uncompressed */
            hdr1_data = packed_hdr1;
            hdr1_size = ds->header.hdr1_pack_size;
        }

        /* Phase 4: Parse Header1 */
        nmo_log(logger, NMO_LOG_INFO, "Phase 4: Parsing header1");
        uint64_t parse_start = load_perf_begin(ds);
        result = nmo_header1_parse(hdr1_data, hdr1_size, &ds->hdr1, ds->load_arena);
        load_perf_end(ds, NMO_LOAD_PERF_HEADER1_PARSE, parse_start);
        if (result != NMO_OK) {
            nmo_log(logger, NMO_LOG_ERROR, "Failed to parse header1");
            return result;
        }
    }

    /* The document keeps the plugin dependencies; the rest of Header1 goes
     * with the load. */
    nmo_plugin_dep_t *session_deps = NULL;
    if (ds->hdr1.plugin_dep_count > 0 && ds->hdr1.plugin_deps != NULL) {
        size_t deps_bytes = 0;
        if (!nmo_safe_mul_size(ds->hdr1.plugin_dep_count, sizeof(nmo_plugin_dep_t), &deps_bytes)) {
            return NMO_ERR_NOMEM;
        }
        session_deps = (nmo_plugin_dep_t *)nmo_arena_alloc(
            arena, deps_bytes, alignof(nmo_plugin_dep_t));
        if (session_deps == NULL) {
            nmo_log(logger, NMO_LOG_ERROR, "Failed to keep plugin dependencies");
            return NMO_ERR_NOMEM;
        }
        memcpy(session_deps, ds->hdr1.plugin_deps, deps_bytes);
    }
    int dep_store_result = nmo_document_internal_set_plugin_dependencies(document, session_deps, ds->hdr1.plugin_dep_count);
    if (dep_store_result != NMO_OK) {
        nmo_log(logger, NMO_LOG_ERROR,
                "Failed to store plugin dependencies (code=%d)", dep_store_result);
        return dep_store_result;
    }

    /* Publish file metadata only after the complete Header1 has parsed. */
    nmo_file_info_t file_info;
    memset(&file_info, 0, sizeof(file_info));
    file_info.file_version = ds->header.file_version;
    file_info.file_version2 = ds->header.file_version2;
    file_info.ck_version = ds->header.ck_version;
    file_info.product_version = ds->header.product_version;
    file_info.product_build = ds->header.product_build;
    file_info.file_size = (size_t)((ds->header.file_version >= 5u) ? 64u : 32u) +
                          (size_t)ds->header.hdr1_pack_size +
                          (size_t)ds->header.data_pack_size;
    file_info.object_count = ds->header.object_count;
    file_info.manager_count = ds->header.manager_count;
    file_info.write_mode = ds->header.file_write_mode;
    int info_result = nmo_document_internal_set_file_info(document, &file_info);
    if (info_result != NMO_OK) {
        return info_result;
    }

    int header_store_result = nmo_document_internal_set_file_header(
        document, &ds->header, sizeof(nmo_file_header_t));
    if (header_store_result != NMO_OK) {
        return header_store_result;
    }

    nmo_log(logger, NMO_LOG_INFO, "Found %u objects, %u managers, %u plugins",
            ds->hdr1.object_count, ds->header.manager_count, ds->hdr1.plugin_dep_count);

    /* Populate stats */
    ds->stats.file_version = ds->header.file_version;
    ds->stats.crc = ds->header.crc;
    ds->stats.header_compressed = (ds->header.hdr1_pack_size != ds->header.hdr1_unpack_size);
    ds->stats.header1_size = ds->header.hdr1_unpack_size;
    if (ds->perf_stats != NULL) {
        ds->perf_stats->packed_header1_bytes = ds->header.hdr1_pack_size;
        ds->perf_stats->unpacked_header1_bytes = ds->header.hdr1_unpack_size;
        ds->perf_stats->packed_data_bytes = ds->header.data_pack_size;
        ds->perf_stats->unpacked_data_bytes = ds->header.data_unpack_size;
    }

    ds->phase_completed = 1;
    nmo_document_internal_set_partial_load(
        document, ds->options.profile != NMO_LOAD_PROFILE_FULL);
    return NMO_OK;
}

/* Below file version 5 the header has no section sizes, and CKFile::ReadFileData
 * takes the rest of the file as the data section. */
static nmo_status_t deserializer_read_to_end(nmo_io_interface_t *io,
                                             nmo_allocator_t *allocator,
                                             uint64_t max_size,
                                             void **out_buffer,
                                             size_t *out_size)
{
    size_t capacity = 64u * 1024u;
    size_t size = 0;
    uint8_t *buffer = (uint8_t *)malloc(capacity);
    *out_buffer = NULL;
    *out_size = 0;
    if (buffer == NULL) {
        return NMO_ERR_NOMEM;
    }
    for (;;) {
        if (size == capacity) {
            if (capacity > SIZE_MAX / 2u) {
                free(buffer);
                return NMO_ERR_NOMEM;
            }
            uint8_t *grown = (uint8_t *)realloc(buffer, capacity * 2u);
            if (grown == NULL) {
                free(buffer);
                return NMO_ERR_NOMEM;
            }
            buffer = grown;
            capacity *= 2u;
        }
        size_t got = 0;
        nmo_status_t st = nmo_io_read(io, buffer + size, capacity - size, &got);
        if (st != NMO_OK) {
            free(buffer);
            return st;
        }
        if (got == 0) {
            break;
        }
        size += got;
        if (max_size != 0u && (uint64_t)size > max_size) {
            free(buffer);
            return NMO_ERR_LIMIT_EXCEEDED;
        }
    }
    if (size > 0) {
        void *copy = nmo_alloc(allocator, size, 16);
        if (copy == NULL) {
            free(buffer);
            return NMO_ERR_NOMEM;
        }
        memcpy(copy, buffer, size);
        *out_buffer = copy;
        *out_size = size;
    }
    free(buffer);
    return NMO_OK;
}

/* Frees the data section's buffers. */
static void deserializer_release_section(nmo_deserializer_t *ds)
{
    if (ds->section_unpacked != NULL && ds->section_unpacked != ds->section_packed) {
        nmo_free(&ds->section_allocator, ds->section_unpacked);
    }
    if (ds->section_packed != NULL) {
        nmo_free(&ds->section_allocator, ds->section_packed);
    }
    ds->section_unpacked = NULL;
    ds->section_packed = NULL;
}

/* Files below version 7 have no Header1 object table. CKFile::ReadFileData takes
 * the object id from the data section, the class id from the chunk and the name
 * from the string of the chunk's CK_STATESAVE_NAME section (it seeks
 * CKCID_OBJECT, the same value 1); an entry without a chunk keeps class 0 and no
 * name. */
static nmo_status_t deserializer_build_legacy_object_table(nmo_deserializer_t *ds)
{
    const uint32_t count = ds->data_sect.object_count;
    ds->hdr1.object_count = count;
    ds->hdr1.objects = NULL;
    if (count == 0 || ds->data_sect.objects == NULL) {
        return NMO_OK;
    }
    size_t bytes = 0;
    if (!nmo_safe_mul_size(count, sizeof(nmo_object_desc_t), &bytes)) {
        NMO_RETURN_ERROR(NMO_ERR_CORRUPT, NMO_SEVERITY_ERROR,
                         "Object table allocation overflow");
    }
    nmo_object_desc_t *objects = (nmo_object_desc_t *)nmo_arena_alloc(
        ds->load_arena, bytes, alignof(nmo_object_desc_t));
    if (objects == NULL) {
        return NMO_ERR_NOMEM;
    }
    memset(objects, 0, bytes);
    for (uint32_t i = 0; i < count; ++i) {
        const nmo_object_data_t *entry = &ds->data_sect.objects[i];
        nmo_object_desc_t *desc = &objects[i];
        desc->flags = (entry->object_id & NMO_OBJECT_REFERENCE_FLAG) ? NMO_OBJECT_REFERENCE_FLAG : 0u;
        desc->file_id = entry->object_id & ~NMO_OBJECT_REFERENCE_FLAG;
        if (entry->chunk == NULL) {
            continue;
        }
        desc->class_id = entry->chunk->class_id;
        char *name = NULL;
        if (nmo_chunk_start_read(entry->chunk) == NMO_OK &&
            nmo_chunk_seek_identifier(entry->chunk, CK_STATESAVE_NAME) == NMO_OK &&
            nmo_chunk_read_string(entry->chunk, &name) > 0) {
            desc->name = name;
        }
    }
    ds->hdr1.objects = objects;
    return NMO_OK;
}

/* Compare the stored file checksum with the one the file version defines. CK2 refuses a file
 * whose checksums differ; libnmo records the result and warns, and fails only when asked
 * (NMO_LOAD_VERIFY_CRC), so a file edited by another tool can still be opened and repaired. */
static nmo_status_t deserializer_check_crc(nmo_deserializer_t *ds,
                                           const void *data_packed,
                                           const void *data_unpacked,
                                           size_t data_unpacked_size)
{
    const nmo_file_header_t *header = &ds->header;
    nmo_file_info_t info = nmo_document_get_file_info(ds->document);
    info.crc_stored = header->crc;
    info.crc_status = NMO_CRC_OK;
    info.crc_computed = header->crc;

    if (header->file_version >= 2) {
        info.crc_computed = nmo_file_crc_for_version(
            header,
            ds->hdr1_packed, header->hdr1_pack_size,
            (const uint8_t *)data_packed, header->data_pack_size,
            (const uint8_t *)data_unpacked, data_unpacked_size);
        if (info.crc_computed != header->crc) {
            info.crc_status = NMO_CRC_MISMATCH;
        }
    }
    (void)nmo_document_internal_set_file_info(ds->document, &info);

    if (info.crc_status != NMO_CRC_MISMATCH) {
        return NMO_OK;
    }
    nmo_log(ds->logger, NMO_LOG_WARN,
            "File checksum mismatch (stored 0x%08X, computed 0x%08X)",
            (unsigned)info.crc_stored, (unsigned)info.crc_computed);
    if ((ds->options.flags & NMO_LOAD_VERIFY_CRC) != 0) {
        NMO_RETURN_ERROR(NMO_ERR_CHECKSUM_MISMATCH, NMO_SEVERITY_ERROR,
                         "File checksum mismatch (stored 0x%08X, computed 0x%08X)",
                         (unsigned)info.crc_stored, (unsigned)info.crc_computed);
    }
    return NMO_OK;
}

nmo_status_t nmo_deserializer_parse_objects(nmo_deserializer_t *ds)
{
    if (ds == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (ds->phase_completed != 1) {
        return NMO_ERR_INVALID_STATE;
    }
    /* The object table profile stops before the object states */
    const bool objects_only = ds->options.profile == NMO_LOAD_PROFILE_OBJECTS;
    if (ds->options.profile != NMO_LOAD_PROFILE_FULL && !objects_only) {
        return NMO_ERR_INVALID_STATE;
    }

    nmo_document_t *document = ds->document;
    nmo_io_interface_t *io = ds->io;
    nmo_arena_t *arena = ds->arena;
    nmo_logger_t *logger = ds->logger;
    nmo_object_repository_t *repo = ds->repo;
    nmo_shadow_storage_t *shadow_storage = ds->shadow_storage;
    const nmo_load_flags_t flags = ds->options.flags;
    const int preserve_shadow = (flags & NMO_LOAD_PRESERVE_SHADOW) != 0;
    const int enforce_plugin_dependencies = (flags & NMO_LOAD_CHECK_DEPENDENCIES) != 0;
    nmo_status_t result;

    nmo_document_internal_set_partial_load(document, objects_only);

    /* Phase 5: Start Load Session */
    nmo_log(logger, NMO_LOG_INFO, "Phase 5: Starting load session (max ID: %u)",
            ds->header.max_id_saved);

    nmo_id_mapping_t *id_map = nmo_id_mapping_create(repo, ds->header.max_id_saved);
    if (id_map == NULL) {
        nmo_log(logger, NMO_LOG_ERROR, "Failed to start load session");
        return NMO_ERR_NOMEM;
    }
    ds->id_mapping = id_map;

    /* Phase 6: Check Plugin Dependencies */
    nmo_log(logger, NMO_LOG_INFO, "Phase 6: Checking plugin dependencies (%u plugins)",
            ds->hdr1.plugin_dep_count);

    nmo_extension_registry_t *ext_registry = nmo_document_internal_extension_registry(document);

    if (ds->hdr1.plugin_dep_count > 0 && ext_registry == NULL) {
        nmo_log(logger, NMO_LOG_WARN, "  Plugin dependencies present but extension registry is unavailable");
    }

    const nmo_plugin_diagnostics_t *diag = nmo_document_get_plugin_diagnostics(document);
    size_t missing_plugins = (diag != NULL) ? diag->missing_count : 0;
    size_t outdated_plugins = (diag != NULL) ? diag->outdated_count : 0;
    (void)outdated_plugins;
    if (diag != NULL && diag->entries != NULL) {
        for (size_t i = 0; i < diag->entry_count; i++) {
            const nmo_plugin_dependency_status_t *entry = &diag->entries[i];
            char guid_buffer[32];
            nmo_guid_format(entry->guid, guid_buffer, sizeof(guid_buffer));

            if (entry->status_flags & NMO_PLUGIN_DEP_STATUS_MISSING) {
                nmo_log(logger, NMO_LOG_WARN,
                        "  Missing plugin %zu: guid=%s category=%u version=%u",
                        i,
                        guid_buffer,
                        (unsigned)entry->category,
                        entry->required_version);
                continue;
            }

            const char *resolved_name = (entry->resolved_name != NULL)
                ? entry->resolved_name
                : "<unnamed>";

            if (entry->status_flags & NMO_PLUGIN_DEP_STATUS_VERSION_TOO_OLD) {
                nmo_log(logger, NMO_LOG_WARN,
                        "  Plugin %s (guid=%s) version %u is older than required version %u",
                        resolved_name,
                        guid_buffer,
                        entry->resolved_version,
                        entry->required_version);
            } else {
                nmo_log(logger, NMO_LOG_INFO,
                        "  Plugin %s (guid=%s) satisfied dependency (version=%u)",
                        resolved_name,
                        guid_buffer,
                        entry->resolved_version);
            }
        }
    } else if (ds->hdr1.plugin_dep_count > 0) {
        nmo_log(logger, NMO_LOG_INFO,
                "  Plugin diagnostics unavailable (dependencies=%u)", ds->hdr1.plugin_dep_count);
    }

    if (missing_plugins > 0 && enforce_plugin_dependencies) {
        nmo_log(logger, NMO_LOG_ERROR,
                "Missing %zu required plugin(s); aborting due to NMO_LOAD_CHECK_DEPENDENCIES", missing_plugins);
        nmo_id_mapping_destroy(id_map);
        ds->id_mapping = NULL;
        return NMO_ERR_NOT_FOUND;
    }

    /* Phase 7: Manager Pre-Load Hooks */
    nmo_log(logger, NMO_LOG_INFO, "Phase 7: Executing manager pre-load hooks");

    /* The object table profile leaves the managers alone: it hands them no data */
    nmo_manager_registry_t *manager_reg = nmo_context_get_manager_registry(ds->ctx);
    if (manager_reg != NULL && !objects_only) {
        uint32_t manager_count = nmo_manager_registry_get_count(manager_reg);
        nmo_log(logger, NMO_LOG_INFO, "  Found %u registered managers", manager_count);

        for (uint32_t i = 0; i < manager_count; i++) {
            uint32_t manager_id = nmo_manager_registry_get_id_at(manager_reg, i);
            nmo_manager_t *manager = (nmo_manager_t *) nmo_manager_registry_get(manager_reg, manager_id);

            if (manager != NULL) {
                nmo_runtime_event_ctx_t event_ctx;
                memset(&event_ctx, 0, sizeof(event_ctx));
                event_ctx.event = NMO_RUNTIME_EVENT_PRE_LOAD;
                event_ctx.manager_id = manager_id;
                event_ctx.manager_guid = manager->guid;
                int hook_result = nmo_manager_invoke_event(manager, document, &event_ctx);
                if (hook_result != NMO_OK) {
                    nmo_log(logger, NMO_LOG_WARN, "  Manager %u pre-load hook failed: %d",
                            manager_id, hook_result);
                } else {
                    nmo_log(logger, NMO_LOG_INFO, "  Manager %u pre-load hook executed", manager_id);
                }
            }
        }
    }

    /* Phase 8: Read and Decompress Data Section */
    nmo_log(logger, NMO_LOG_INFO, "Phase 8: Reading data section (size: %u bytes)",
            ds->header.data_pack_size);

    memset(&ds->data_sect, 0, sizeof(nmo_data_section_t));
    ds->data_sect.manager_count = ds->header.manager_count;
    ds->data_sect.object_count = ds->header.object_count;
    ds->data_sect.file_write_mode = ds->header.file_write_mode;
    /* What Header1 leaves of the size limit. The header check keeps it at least
     * the data section's declared size, so it is not 0 with a section to parse. */
    if (ds->options.max_unpacked_size != 0u) {
        ds->data_sect.max_unpacked_size = ds->options.max_unpacked_size -
            (ds->header.file_version >= 7u ? (uint64_t)ds->header.hdr1_unpack_size : 0u);
    }
    ds->data_sect.max_object_count = ds->options.max_object_count;
    const bool data_to_end = ds->header.file_version < 5u;

    const void *crc_data_packed = NULL;
    const void *crc_data_unpacked = NULL;
    size_t crc_data_unpacked_size = 0;

    /* Skip data section if empty */
    if (!data_to_end &&
        (ds->header.data_pack_size == 0 || ds->header.data_unpack_size == 0)) {
        nmo_log(logger, NMO_LOG_INFO, "  No data section (empty file or minimal format)");
        nmo_status_t crc_status = deserializer_check_crc(ds, NULL, NULL, 0);
        if (crc_status != NMO_OK) {
            nmo_id_mapping_destroy(id_map);
            ds->id_mapping = NULL;
            return crc_status;
        }
    } else {
        /* Read packed data */
        void *packed_buffer = NULL;
        size_t packed_size = ds->header.data_pack_size;
        size_t bytes_read = 0;
        uint64_t data_read_start = load_perf_begin(ds);
        int read_result = NMO_OK;
        if (data_to_end) {
            read_result = deserializer_read_to_end(
                io, &ds->section_allocator, ds->data_sect.max_unpacked_size,
                &packed_buffer, &packed_size);
            bytes_read = packed_size;
        } else {
            packed_buffer = nmo_alloc(&ds->section_allocator, packed_size, 16);
            read_result = packed_buffer != NULL
                ? nmo_io_read(io, packed_buffer, packed_size, &bytes_read)
                : NMO_ERR_NOMEM;
        }
        ds->section_packed = (uint8_t *)packed_buffer;
        load_perf_end(ds, NMO_LOAD_PERF_DATA_READ, data_read_start);
        if (read_result != NMO_OK) {
            nmo_log(logger, NMO_LOG_ERROR, "Failed to read data section");
            nmo_id_mapping_destroy(id_map);
            ds->id_mapping = NULL;
            return read_result;
        }
        if (bytes_read != packed_size) {
            nmo_log(logger, NMO_LOG_ERROR, "Truncated data section");
            nmo_id_mapping_destroy(id_map);
            ds->id_mapping = NULL;
            return NMO_ERR_TRUNCATED_CHUNK;
        }

        /* Decompress if needed */
        void *data_buffer = NULL;
        size_t data_size = 0;

        const bool compression_flag = (ds->header.file_write_mode &
            (NMO_FILE_WRITE_CHUNK_COMPRESSED_OLD | NMO_FILE_WRITE_WHOLE_COMPRESSED)) != 0u;
        if (!data_to_end && (compression_flag ||
                ds->header.data_pack_size != ds->header.data_unpack_size)) {
            nmo_log(logger, NMO_LOG_INFO, "  Decompressing data: %u -> %u bytes",
                    ds->header.data_pack_size, ds->header.data_unpack_size);

            if (!nmo_inflate_size_possible(ds->header.data_pack_size,
                                           ds->header.data_unpack_size)) {
                nmo_log(logger, NMO_LOG_ERROR,
                        "Data section cannot inflate from %u to %u bytes",
                        ds->header.data_pack_size, ds->header.data_unpack_size);
                nmo_id_mapping_destroy(id_map);
                ds->id_mapping = NULL;
                return NMO_ERR_INVALID_FORMAT;
            }
            data_buffer = nmo_alloc(&ds->section_allocator, ds->header.data_unpack_size, 16);
            ds->section_unpacked = (uint8_t *)data_buffer;
            if (data_buffer == NULL) {
                nmo_log(logger, NMO_LOG_ERROR, "Failed to allocate unpacked data buffer");
                nmo_id_mapping_destroy(id_map);
                ds->id_mapping = NULL;
                return NMO_ERR_NOMEM;
            }

            mz_ulong dest_len = ds->header.data_unpack_size;
            uint64_t data_inflate_start = load_perf_begin(ds);
            int uncompress_result = mz_uncompress((unsigned char *) data_buffer, &dest_len,
                                                  (const unsigned char *) packed_buffer,
                                                  ds->header.data_pack_size);
            load_perf_end(ds, NMO_LOAD_PERF_DATA_INFLATE, data_inflate_start);
            if (uncompress_result != MZ_OK &&
                ds->header.data_pack_size != ds->header.data_unpack_size) {
                nmo_log(logger, NMO_LOG_ERROR, "Failed to decompress data section: %d",
                        uncompress_result);
                nmo_id_mapping_destroy(id_map);
                ds->id_mapping = NULL;
                return NMO_ERR_DECOMPRESSION_FAILED;
            }

            if (uncompress_result != MZ_OK) {
                /* CKFile first tries flagged compression even when sizes are
                 * equal, and only falls back to raw bytes if unpacking fails. */
                data_buffer = packed_buffer;
                data_size = packed_size;
                nmo_log(logger, NMO_LOG_INFO, "  Equal-size data uses the raw fallback");
            } else if (dest_len != ds->header.data_unpack_size) {
                nmo_log(logger, NMO_LOG_ERROR, "Data decompression size mismatch: expected %u, got %lu",
                        ds->header.data_unpack_size, dest_len);
                nmo_id_mapping_destroy(id_map);
                ds->id_mapping = NULL;
                return NMO_ERR_DECOMPRESSION_FAILED;
            } else {
                data_size = dest_len;
                nmo_log(logger, NMO_LOG_INFO, "  Decompression successful: %zu bytes", data_size);
            }
        } else {
            /* Already uncompressed */
            data_buffer = packed_buffer;
            data_size = packed_size;
        }

        crc_data_packed = packed_buffer;
        crc_data_unpacked = data_buffer;
        crc_data_unpacked_size = data_size;

        nmo_status_t crc_status = deserializer_check_crc(
            ds, crc_data_packed, crc_data_unpacked, crc_data_unpacked_size);
        if (crc_status != NMO_OK) {
            nmo_id_mapping_destroy(id_map);
            ds->id_mapping = NULL;
            return crc_status;
        }

        /* Parse Data section */
        if (ds->chunk_pool == NULL) {
            /* The counts come from the file header. Every manager and object
             * entry takes at least a dword of the data section, so no more of
             * them fit than it has dwords; the pool grows if the hint is low. */
            size_t pool_hint = (size_t)ds->header.object_count + (size_t)ds->header.manager_count;
            if (pool_hint > data_size / sizeof(uint32_t)) {
                pool_hint = data_size / sizeof(uint32_t);
            }
            ds->chunk_pool = nmo_document_internal_ensure_chunk_pool(document, pool_hint);
            if (ds->chunk_pool == NULL) {
                nmo_log(logger, NMO_LOG_WARN,
                        "Chunk pool unavailable; falling back to direct chunk allocations");
            }
        }

        uint64_t data_parse_start = load_perf_begin(ds);
        /* The chunks and the manager array stay with the document; the object
         * entries and unpacked entry buffers go with the load. Chunks to be
         * discarded go to an arena of their own, the managers' copied out. */
        if ((ds->options.flags & NMO_LOAD_DISCARD_CHUNKS) != 0 && ds->chunk_arena == NULL) {
            ds->chunk_arena = nmo_arena_create(&ds->section_allocator, 64u * 1024u);
            if (ds->chunk_arena == NULL) {
                nmo_id_mapping_destroy(id_map);
                ds->id_mapping = NULL;
                return NMO_ERR_NOMEM;
            }
        }
        result = nmo_data_section_parse_ex(data_buffer, data_size, ds->header.file_version,
                                           &ds->data_sect,
                                           ds->chunk_arena != NULL ? NULL : ds->chunk_pool,
                                           ds->chunk_arena != NULL ? ds->chunk_arena : arena,
                                           ds->load_arena);
        if (result == NMO_OK && ds->chunk_arena != NULL) {
            result = deserializer_keep_managers(ds, arena);
        }
        load_perf_end(ds, NMO_LOAD_PERF_DATA_PARSE, data_parse_start);
        deserializer_release_section(ds);
        if (result != NMO_OK) {
            nmo_log(logger, NMO_LOG_ERROR, "Failed to parse data section");
            nmo_id_mapping_destroy(id_map);
            ds->id_mapping = NULL;
            return result;
        }

        if (data_to_end) {
            nmo_file_info_t info = nmo_document_get_file_info(document);
            info.file_size = 32u + data_size;
            (void)nmo_document_internal_set_file_info(document, &info);
        }

        nmo_log(logger, NMO_LOG_INFO, "  Data section parsed successfully");
        nmo_log(logger, NMO_LOG_INFO, "  Managers parsed: %u", ds->data_sect.manager_count);
        nmo_log(logger, NMO_LOG_INFO, "  Objects parsed: %u", ds->data_sect.object_count);
    }

    if (ds->header.file_version < 7u) {
        result = deserializer_build_legacy_object_table(ds);
        if (result != NMO_OK) {
            nmo_id_mapping_destroy(id_map);
            ds->id_mapping = NULL;
            return result;
        }
    }

    /* Load included files */
    {
        int included_result = nmo_load_included_files(
            document,
            io,
            &ds->hdr1,
            logger,
            shadow_storage,
            preserve_shadow,
            ds->options.max_included_name_len,
            ds->options.max_included_file_size);
        if (included_result != NMO_OK) {
            nmo_log(logger, NMO_LOG_ERROR,
                    "Failed to load included files (code=%d)", included_result);
            nmo_id_mapping_destroy(id_map);
            ds->id_mapping = NULL;
            return included_result;
        }
    }

    /* Phase 9: Parse Manager Chunks */
    nmo_log(logger, NMO_LOG_INFO, "Phase 9: Parsing manager chunks");

    if (ds->data_sect.managers != NULL) {
        for (uint32_t i = 0; i < ds->data_sect.manager_count; i++) {
            nmo_manager_data_t *mgr_data = &ds->data_sect.managers[i];
            nmo_log(logger, NMO_LOG_INFO, "  Manager %u: GUID={0x%08X,0x%08X}, DataSize=%u",
                    i, mgr_data->guid.d1, mgr_data->guid.d2, mgr_data->data_size);

            if (mgr_data->chunk != NULL) {
                nmo_log(logger, NMO_LOG_INFO, "    Manager chunk present (version %u)",
                        mgr_data->chunk->chunk_version);
            }
        }

        /* Store manager data in document for round-trip */
        nmo_document_internal_set_manager_data(document, ds->data_sect.managers, ds->data_sect.manager_count);
    } else {
        nmo_log(logger, NMO_LOG_INFO, "  No manager chunks to process");
    }

    /* Phase 10: Create Objects */
    nmo_log(logger, NMO_LOG_INFO, "Phase 10: Creating %u objects", ds->hdr1.object_count);

    size_t remap_error_count = 0;

    /* Skip object creation if no header1 data or no object descriptors */
    if (ds->hdr1.objects == NULL || ds->hdr1.object_count == 0) {
        nmo_log(logger, NMO_LOG_INFO, "  No objects to create (empty file or no object descriptors)");
        goto skip_object_processing;
    }

    {
        /* Objects live in the allocator of the document they load into. */
        const nmo_allocator_t *obj_allocator = &ds->document->allocator;
        uint64_t object_create_start = load_perf_begin(ds);
        int prep_result = nmo_object_system_prepare_loaded_objects(
            obj_allocator,
            arena,
            repo,
            cb_id_register,
            id_map,
            ds->hdr1.objects,
            ds->hdr1.object_count,
            ds->data_sect.objects,
            ds->data_sect.object_count,
            ds->data_sect.managers,
            ds->data_sect.manager_count,
            logger,
            &remap_error_count);
        load_perf_end(ds, NMO_LOAD_PERF_OBJECT_CREATE, object_create_start);

        if (prep_result != NMO_OK) {
            nmo_log(logger, NMO_LOG_ERROR,
                    "Failed to prepare loaded objects (code=%d)", prep_result);
            nmo_id_mapping_destroy(id_map);
            ds->id_mapping = NULL;
            return prep_result;
        }

        if (remap_error_count > 0) {
            nmo_log(logger, NMO_LOG_WARN,
                    "  ID remapping completed with %zu errors", remap_error_count);
        }
    }

    /* Phase 13b: Dispatch manager chunks to registered managers */
    nmo_log(logger, NMO_LOG_INFO, "Phase 13b: Dispatching manager chunks");

    if (objects_only) {
        nmo_log(logger, NMO_LOG_INFO, "  Manager chunks kept, not dispatched (object table profile)");
    } else if (ds->data_sect.managers != NULL && ds->data_sect.manager_count > 0) {
        if (manager_reg == NULL) {
            nmo_log(logger, NMO_LOG_WARN, "  Manager registry unavailable; preserving %u chunk(s) for round-trip",
                    ds->data_sect.manager_count);
        } else {
            for (uint32_t i = 0; i < ds->data_sect.manager_count; i++) {
                nmo_manager_data_t *mgr_data = &ds->data_sect.managers[i];
                char guid_buffer[64];
                nmo_guid_format(mgr_data->guid, guid_buffer, sizeof(guid_buffer));

                nmo_manager_t *manager = (nmo_manager_t *) nmo_manager_registry_find_by_guid(
                    manager_reg,
                    mgr_data->guid);

                if (manager == NULL) {
                    nmo_log(logger, NMO_LOG_WARN,
                            "  Skipping manager chunk GUID=%s (no registered manager); data preserved",
                            guid_buffer);
                    continue;
                }

                const nmo_chunk_t *chunk = mgr_data->chunk;
                if (chunk == NULL) {
                    nmo_log(logger, NMO_LOG_INFO,
                            "  Manager %s (GUID=%s) has no chunk payload; nothing to dispatch",
                            manager->name ? manager->name : "<unnamed>", guid_buffer);
                    continue;
                }

                nmo_runtime_event_ctx_t event_ctx;
                memset(&event_ctx, 0, sizeof(event_ctx));
                event_ctx.event = NMO_RUNTIME_EVENT_POST_LOAD;
                event_ctx.manager_id = 0;
                event_ctx.manager_guid = mgr_data->guid;
                event_ctx.manager_chunk_in = chunk;
                int load_result = nmo_manager_invoke_event(manager, document, &event_ctx);
                if (load_result == NMO_OK) {
                    mgr_data->flags |= NMO_MANAGER_DATA_FLAG_DISPATCHED;
                    nmo_log(logger, NMO_LOG_INFO,
                            "  Manager %s (GUID=%s) consumed its chunk", manager->name ? manager->name : "<unnamed>",
                            guid_buffer);
                } else {
                    mgr_data->flags |= NMO_MANAGER_DATA_FLAG_ERROR;
                    nmo_log(logger, NMO_LOG_WARN,
                            "  Manager %s (GUID=%s) failed to load data (code=%d); chunk preserved",
                            manager->name ? manager->name : "<unnamed>", guid_buffer, load_result);
                }
            }
        }
    } else {
        nmo_log(logger, NMO_LOG_INFO, "  No manager chunks to dispatch");
    }

    nmo_log(logger, NMO_LOG_INFO, "Phase 13b completed");

    /* Phase 14: Deserialize Objects */
    nmo_log(logger, NMO_LOG_INFO, "Phase 14: Deserializing objects");

    if (objects_only) {
        nmo_log(logger, NMO_LOG_INFO, "  Object states are parsed on request (object table profile)");
    } else {
        const nmo_type_runtime_t *type_rt = nmo_context_get_type_runtime(ds->ctx);
        if (type_rt == NULL) {
            nmo_log(logger, NMO_LOG_ERROR, "Type registry not initialized in context");
            nmo_id_mapping_end(id_map);
            nmo_id_mapping_destroy(id_map);
            ds->id_mapping = NULL;
            return NMO_ERR_INVALID_STATE;
        }

        nmo_object_system_deserialize_stats_t deser_stats;
        memset(&deser_stats, 0, sizeof(deser_stats));
        /* Only a strict load needs the references counted as it goes: it
         * fails on one that does not resolve. Otherwise they are counted
         * when the load statistics are asked for. */
        nmo_reference_resolver_t *reference_resolver = NULL;
        if ((ds->options.flags & NMO_LOAD_STRICT) != 0) {
            reference_resolver = nmo_document_internal_ensure_reference_resolver(document);
            if (reference_resolver == NULL) {
                nmo_log(logger, NMO_LOG_ERROR,
                        "  Failed to create document reference resolver");
                nmo_id_mapping_end(id_map);
                nmo_id_mapping_destroy(id_map);
                ds->id_mapping = NULL;
                return NMO_ERR_NOMEM;
            }
        }

        uint64_t object_deser_start = load_perf_begin(ds);
        nmo_status_t deser_result = nmo_object_system_deserialize_loaded_objects(
            repo,
            type_rt,
            arena,
            logger,
            shadow_storage,
            NMO_DESER_FLAG_FILE_MODE | NMO_DESER_FLAG_PRESERVE_RAW,
            reference_resolver,
            cb_id_lookup,
            id_map,
            ds->hdr1.object_count,
            ds->options.diagnostics,
            &deser_stats);
        load_perf_end(ds, NMO_LOAD_PERF_OBJECT_DESERIALIZE, object_deser_start);

        if (deser_result != NMO_OK) {
            nmo_log(logger, NMO_LOG_ERROR, "  Repository deserialization failed (code=%d)", deser_result);
            nmo_id_mapping_end(id_map);
            nmo_id_mapping_destroy(id_map);
            ds->id_mapping = NULL;
            return deser_result;
        }

        nmo_log(logger, NMO_LOG_INFO,
                "  Deserialization summary: %zu deserialized, %zu no schema, %zu skipped (no chunk), %zu errors",
                deser_stats.deserialized,
                deser_stats.no_schema,
                deser_stats.skipped_no_chunk + deser_stats.skipped_null + deser_stats.skipped_empty_chunk,
                deser_stats.errors);

        if ((ds->options.flags & NMO_LOAD_STRICT) != 0 && deser_stats.errors > 0) {
            nmo_id_mapping_end(id_map);
            nmo_id_mapping_destroy(id_map);
            ds->id_mapping = NULL;
            return NMO_ERR_VALIDATION_FAILED;
        }

        ds->stats.object_count = deser_stats.deserialized;
    }

skip_object_processing:
    /* Update stats */
    {
        size_t repo_count = nmo_object_repository_get_count(repo);
        ds->stats.object_count = repo_count;
    }
    ds->stats.manager_count = ds->data_sect.manager_count;
    ds->stats.data_compressed = (ds->header.data_pack_size != ds->header.data_unpack_size);
    ds->stats.data_size = ds->header.data_unpack_size;

    /* End ID mapping active phase but keep the remap table alive.
     * Sub-chunks with file_context may still reference it through finalize. */
    nmo_id_mapping_end(id_map);

    /* Close IO now that all reads are done */
    nmo_io_close(io);
    ds->io = NULL;

    nmo_log(logger, NMO_LOG_INFO, "Load complete: %zu objects loaded", ds->stats.object_count);

    nmo_document_internal_set_deferred_object_states(document, objects_only);
    ds->phase_completed = 2;
    return NMO_OK;
}

nmo_status_t nmo_deserializer_finalize(nmo_deserializer_t *ds)
{
    if (ds == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    if (ds->phase_completed != 2) {
        return NMO_ERR_INVALID_STATE;
    }
    if (ds->options.profile == NMO_LOAD_PROFILE_OBJECTS) {
        /* No state to finalize: the object table is complete as parsed */
        nmo_id_mapping_destroy(ds->id_mapping);
        ds->id_mapping = NULL;
        ds->phase_completed = 3;
        return NMO_OK;
    }
    if (ds->options.profile != NMO_LOAD_PROFILE_FULL) {
        return NMO_ERR_INVALID_STATE;
    }

    nmo_logger_t *logger = ds->logger;

    /* Runtime kernel finalizes load semantics (dependency remap, post-hooks, indexing). */
    nmo_runtime_request_t request;
    memset(&request, 0, sizeof(request));
    request.kind = NMO_RUNTIME_OP_LOAD;
    request.flags = NMO_RUNTIME_REQUEST_DEFAULT;
    request.payload.load.options = &ds->options;

    nmo_runtime_report_t report;
    memset(&report, 0, sizeof(report));

    int runtime_result = nmo_runtime_kernel_finalize_load(ds->document, &request, &report);
    if (runtime_result != NMO_OK) {
        /* Recoverable hook and manager failures are counted inside the kernel.
         * Any error returned here means finalization itself did not complete. */
        nmo_log(logger, NMO_LOG_ERROR,
                "Runtime load finalization failed: %d", runtime_result);
        if (ds->id_mapping != NULL) {
            nmo_id_mapping_destroy(ds->id_mapping);
            ds->id_mapping = NULL;
        }
        ds->phase_completed = 3;
        return runtime_result;
    }

    /* The load is complete: remember what each object's state serializes to, so
       that a save can tell the objects that changed from those that did not; or,
       with NMO_LOAD_DISCARD_CHUNKS, let the chunks go, as nothing will save it. */
    if (ds->chunk_arena != NULL) {
        deserializer_discard_chunks(ds);
    } else {
        const nmo_type_runtime_t *type_rt = nmo_context_get_type_runtime(ds->ctx);
        nmo_object_repository_t *repo = nmo_document_internal_repository(ds->document);
        if (type_rt != NULL && repo != NULL) {
            nmo_object_system_fidelity_stats_t fidelity = {0};
            nmo_status_t fidelity_status =
                nmo_object_system_capture_fidelity(repo, type_rt, logger, &fidelity);
            if (fidelity_status == NMO_OK) {
                nmo_log(logger, NMO_LOG_INFO,
                        "Fidelity: %zu objects captured, %zu hold more than their schema writes, %zu skipped",
                        fidelity.captured, fidelity.with_residue, fidelity.skipped);
            }
        }
        if (repo != NULL) {
            const size_t obj_count = nmo_object_repository_get_count(repo);
            for (size_t i = 0; i < obj_count; ++i) {
                nmo_object_t *object = nmo_object_repository_get_by_index(repo, i);
                if (object != NULL) {
                    deserializer_clear_chunk_file_context(object->chunk);
                }
            }
        }
        for (uint32_t i = 0; ds->data_sect.managers != NULL && i < ds->data_sect.manager_count; ++i) {
            deserializer_clear_chunk_file_context(ds->data_sect.managers[i].chunk);
        }
    }

    /* Now safe to release the ID mapping; finalize (remap + post_load) is complete. */
    if (ds->id_mapping != NULL) {
        nmo_id_mapping_destroy(ds->id_mapping);
        ds->id_mapping = NULL;
    }

    ds->phase_completed = 3;
    return NMO_OK;
}

nmo_load_stats_t nmo_deserializer_get_stats(const nmo_deserializer_t *ds)
{
    nmo_load_stats_t stats;
    memset(&stats, 0, sizeof(stats));
    if (ds != NULL) {
        stats = ds->stats;
    }
    return stats;
}

nmo_load_perf_stats_t nmo_deserializer_get_perf_stats(const nmo_deserializer_t *ds)
{
    nmo_load_perf_stats_t stats;
    memset(&stats, 0, sizeof(stats));
    if (ds != NULL && ds->perf_stats != NULL) {
        stats = *ds->perf_stats;
    }
    return stats;
}

void nmo_deserializer_destroy(nmo_deserializer_t *ds)
{
    if (ds == NULL) {
        return;
    }

    /* Clean up load document if still active (error path) */
    if (ds->id_mapping != NULL) {
        nmo_id_mapping_destroy(ds->id_mapping);
        ds->id_mapping = NULL;
    }

    /* Close IO if still open (error path) */
    if (ds->io != NULL) {
        nmo_io_close(ds->io);
        ds->io = NULL;
    }

    /* What only the load read goes now. The deserializer struct itself is
     * in the document arena and goes with the document. */
    deserializer_release_section(ds);
    deserializer_discard_chunks(ds);
    nmo_arena_destroy(ds->load_arena);
    ds->load_arena = NULL;
}

