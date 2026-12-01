/**
 * @file nmo_load_options.h
 * @brief Load options, diagnostics, profiles, and statistics for
 *        nmo_document_load_file() and nmo_behavior_execute().
 *
 * Advanced C tier; not part of the umbrella header (nmo.h).
 */

#ifndef NMO_LOAD_OPTIONS_H
#define NMO_LOAD_OPTIONS_H

#include "nmo_types.h"
#include "core/nmo_error.h"
#include "format/nmo_perf_stats.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NMO_LOAD_OPTIONS_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_LOAD_OPTIONS_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

/** Default maximum included filename length (bytes, excluding NUL). */
#define NMO_LOAD_DEFAULT_MAX_INCLUDED_NAME_LEN 4096u

/** Default maximum included file payload size (bytes). */
#define NMO_LOAD_DEFAULT_MAX_INCLUDED_FILE_SIZE (512u * 1024u * 1024u)

/** Default maximum bytes Header1 and the data section unpack to (512 MiB). */
#define NMO_LOAD_DEFAULT_MAX_UNPACKED_SIZE (512u * 1024u * 1024u)

/** Default maximum number of objects a file may hold. */
#define NMO_LOAD_DEFAULT_MAX_OBJECT_COUNT (1u << 20)

/** Maximum diagnostic message length, including the terminating NUL. */
#define NMO_LOAD_ISSUE_MESSAGE_MAX 256u

/** A recoverable object-load problem captured during deserialization. */
typedef struct nmo_load_issue {
    nmo_status_t status;
    nmo_object_id_t object_id;
    nmo_object_id_t file_id;
    nmo_class_id_t class_id;
    uint32_t section_id;
    size_t dword_offset;
    char schema_name[64];
    char message[NMO_LOAD_ISSUE_MESSAGE_MAX];
} nmo_load_issue_t;

/** Caller-owned diagnostic list populated by a load operation. */
typedef struct nmo_load_diagnostics {
    nmo_load_issue_t *issues;
    size_t count;
    size_t capacity;
} nmo_load_diagnostics_t;

/** Initialize an empty caller-owned diagnostic list. */
NMO_API void nmo_load_diagnostics_init(nmo_load_diagnostics_t *diagnostics);

/** Clear captured issues while retaining allocated capacity. */
NMO_API void nmo_load_diagnostics_reset(nmo_load_diagnostics_t *diagnostics);

/** Release storage owned by a diagnostic list. */
NMO_API void nmo_load_diagnostics_destroy(nmo_load_diagnostics_t *diagnostics);

/**
 * @brief Load flags
 */
typedef enum nmo_load_flags {
    NMO_LOAD_DEFAULT            = 0,
    NMO_LOAD_DODIALOG           = 0x0001,
    NMO_LOAD_AUTOMATICMODE      = 0x0002,
    NMO_LOAD_CHECKDUPLICATES    = 0x0004,
    NMO_LOAD_AS_DYNAMIC_OBJECT  = 0x0008,
    NMO_LOAD_ONLYBEHAVIORS      = 0x0010,
    NMO_LOAD_CHECK_DEPENDENCIES = 0x0020,
    NMO_LOAD_PRESERVE_SHADOW    = 0x0080,
    NMO_LOAD_STRICT             = 0x0100, /**< Error on unresolved references */
    NMO_LOAD_VERIFY_CRC         = 0x0200, /**< Error on a file checksum mismatch, as CK2 does (default: warn) */
    /**
     * Free each object's source chunk once the load has decoded its state, as
     * CKFile frees its chunks after a load: a document that is only read (an
     * engine's) keeps its states without the bytes they came from. Such a
     * document cannot be saved or compared, which need those bytes
     * (nmo_document_has_source_chunks()). Full profile only, and not with
     * NMO_LOAD_PRESERVE_SHADOW (NMO_ERR_INVALID_ARGUMENT).
     */
    NMO_LOAD_DISCARD_CHUNKS     = 0x0400,
} nmo_load_flags_t;

/**
 * @brief Amount of file data to materialize during load.
 *
 * Every profile but FULL leaves the document read only: it cannot be changed or
 * saved, nor loaded into again.
 */
typedef enum nmo_load_profile {
    NMO_LOAD_PROFILE_FULL = 0,       /**< Parse and finalize the complete file */
    NMO_LOAD_PROFILE_METADATA,       /**< File header and Header1: file info and plugin dependencies */
    NMO_LOAD_PROFILE_HEADER_ONLY,    /**< File header only; Header1 is not read */
    /**
     * The object table: every object with its id, class, name and chunk, and
     * the manager chunks, but no object state, and no manager or finalize
     * hooks. nmo_document_load_object_state() parses an object's state when it
     * is needed.
     */
    NMO_LOAD_PROFILE_OBJECTS
} nmo_load_profile_t;

/**
 * @brief Load pipeline options
 */
typedef struct nmo_load_options {
    nmo_load_flags_t flags;          /**< Standard load flags */
    nmo_load_profile_t profile;      /**< Load depth profile */
    uint32_t max_included_name_len;  /**< Max included filename length */
    uint32_t max_included_file_size; /**< Max included file payload size */
    /**
     * Most bytes Header1, the data section and the packed object entries in it
     * (file version < 4) may take unpacked, in all; 0 sets no limit. A file
     * that declares more fails with NMO_ERR_LIMIT_EXCEEDED before anything is
     * allocated for it.
     */
    uint64_t max_unpacked_size;
    /** Most objects the file may hold; 0 sets no limit (NMO_ERR_LIMIT_EXCEEDED past it) */
    uint32_t max_object_count;
    bool collect_perf_stats;         /**< Collect phase-level timing stats */
    nmo_load_perf_stats_t *perf_stats; /**< Optional caller-owned stats sink */
    nmo_load_diagnostics_t *diagnostics; /**< Optional caller-owned issue sink */
} nmo_load_options_t;

/**
 * @brief Default load options
 */
NMO_API nmo_load_options_t nmo_load_options_default(void);

/**
 * @brief Load statistics
 */
typedef struct nmo_load_stats {
    size_t object_count;             /**< Total objects loaded */
    size_t manager_count;            /**< Manager chunks processed */
    size_t included_file_count;      /**< Included files loaded */
    size_t header1_size;             /**< Header1 uncompressed size */
    size_t data_size;                /**< Data section uncompressed size */
    size_t total_file_size;          /**< Total file size in bytes */
    bool header_compressed;          /**< Header1 was compressed */
    bool data_compressed;            /**< Data section was compressed */
    uint32_t file_version;           /**< File format version */
    uint32_t crc;                    /**< File CRC */
} nmo_load_stats_t;

#ifdef __cplusplus
}
#endif

#endif /* NMO_LOAD_OPTIONS_H */
