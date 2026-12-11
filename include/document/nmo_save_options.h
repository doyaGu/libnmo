/**
 * @file nmo_save_options.h
 * @brief Save options, pre-write object layout observation, and save-time ID
 *        remap planning for nmo_document_save_file() and nmo_behavior_execute().
 *
 * Advanced C tier; not part of the umbrella header (nmo.h).
 */

#ifndef NMO_SAVE_OPTIONS_H
#define NMO_SAVE_OPTIONS_H

#include "nmo_types.h"
#include "core/nmo_error.h"
#include "format/nmo_perf_stats.h"
#include "io/nmo_txn.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NMO_SAVE_OPTIONS_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_SAVE_OPTIONS_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nmo_object_repository nmo_object_repository_t;
typedef struct nmo_object nmo_object_t;
typedef struct nmo_id_remap nmo_id_remap_t;
typedef struct nmo_save_id_remap_plan nmo_save_id_remap_plan_t;

/**
 * @brief Save phase identifiers for progress callbacks
 */
typedef enum nmo_save_phase {
    NMO_SAVE_PHASE_SERIALIZE,  /**< Phase 1: Layout & Serialize */
    NMO_SAVE_PHASE_COMPRESS,   /**< Phase 2.1: Compress sections */
    NMO_SAVE_PHASE_CRC,        /**< Phase 2.2: CRC calculation */
    NMO_SAVE_PHASE_WRITE,      /**< Phase 2.2: Write file */
    NMO_SAVE_PHASE_POST_HOOKS  /**< Phase 2.3: Post-save hooks */
} nmo_save_phase_t;

/**
 * @brief Save progress callback
 *
 * Return false to request cancellation when allow_cancel is enabled.
 */
typedef bool (*nmo_save_progress_callback_t)(
    void *user_data,
    nmo_save_phase_t phase,
    float progress,
    const char *status_text);

typedef enum nmo_save_chunk_source {
    NMO_SAVE_CHUNK_NONE,
    NMO_SAVE_CHUNK_SERIALIZED, /**< Serialized state, possibly with retained residue */
    NMO_SAVE_CHUNK_REUSED,     /**< Reused the existing chunk */
    NMO_SAVE_CHUNK_REMAPPED    /**< Reused a chunk after translating file references */
} nmo_save_chunk_source_t;

typedef struct nmo_save_object_layout {
    nmo_object_id_t runtime_id;
    nmo_object_id_t file_id;
    uint32_t file_object_index; /**< Zero-based object table slot, independent of byte offset */
    bool reference_only;
    nmo_save_chunk_source_t chunk_source;
} nmo_save_object_layout_t;

/**
 * Inspect the object table prepared for this save before any output is written.
 * Records are ordered by file_object_index and borrowed only during the callback.
 * The callback must not modify the document or reenter the serializer. Returning
 * an error aborts this layout and prevents it from being committed. A successful
 * callback reports the prepared layout. File commit can still fail separately.
 */
typedef nmo_status_t (*nmo_save_layout_callback_t)(
    void *user_data,
    const nmo_save_object_layout_t *objects,
    size_t object_count);

/**
 * @brief Save flags
 */
typedef enum nmo_save_flags {
    NMO_SAVE_DEFAULT              = 0,
    NMO_SAVE_AS_OBJECTS           = 0x0001, /**< Save as referenced objects */
    NMO_SAVE_COMPRESSED           = 0x0002, /**< Force compression on both sections */
    NMO_SAVE_SEQUENTIAL_IDS       = 0x0004, /**< Use sequential file IDs */
    NMO_SAVE_INCLUDE_MANAGERS     = 0x0008, /**< Include manager state */
    NMO_SAVE_VALIDATE_BEFORE      = 0x0010, /**< Validate before writing */
    NMO_SAVE_STRIP_INCLUDED_FILES = 0x0020, /**< Drop included payloads during save */
    NMO_SAVE_REQUIRE_SCHEMA       = 0x0040, /**< Require schema serialization (no raw chunk reuse) */
    NMO_SAVE_CHANGED_OBJECTS_ONLY = 0x0080, /**< Re-serialize only changed_object_ids */
    NMO_SAVE_EDIT_DELTA           = 0x0100, /**< Complete ordered edit result; unchanged loaded objects keep their file indices/chunks */
    NMO_SAVE_STRICT_FIDELITY      = 0x0200, /**< Fail save if opaque unmodeled residue references remapped object IDs */
    NMO_SAVE_CLUSTER_MESHES       = 0x0400, /**< Group identical/similar CKMesh objects adjacent on save for better zlib compression */
} nmo_save_flags_t;

/**
 * @brief Save transaction durability mode.
 */
typedef enum nmo_save_durability {
    NMO_SAVE_DURABILITY_DEFAULT = 0, /**< Current durable default behavior */
    NMO_SAVE_DURABILITY_FSYNC,       /**< Explicit durable fsync/write-through behavior */
    NMO_SAVE_DURABILITY_FAST         /**< Atomic write without explicit flush/write-through */
} nmo_save_durability_t;

/**
 * @brief Save pipeline options
 */
typedef struct nmo_save_options {
    uint32_t flags;                           /**< nmo_save_flags_t bitmask */
    nmo_save_durability_t durability;         /**< Transaction durability mode */
    bool compress_header;                     /**< Compress Header1 section */
    bool compress_data;                       /**< Compress Data section */
    bool compute_crc;                         /**< Compute and write CRC (default: true) */
    bool validate_before_write;               /**< Validate buffer before IO (default: false) */
    int compression_level;                    /**< zlib compression level (0-9, default: 6) */
    nmo_save_progress_callback_t progress_fn; /**< Progress callback (optional) */
    void *progress_user_data;                 /**< User data for progress callback */
    bool allow_cancel;                        /**< Allow cancellation via callback */
    bool collect_perf_stats;                  /**< Collect phase-level timing stats */
    nmo_save_perf_stats_t *perf_stats;        /**< Optional caller-owned stats sink */

    /** Object filter: if non-NULL, only save objects whose IDs appear
     *  in this array. The array must remain valid until save completes. */
    const nmo_object_id_t *include_ids; /**< Object IDs to include (NULL = all) */
    size_t include_count;               /**< Number of entries in include_ids */

    /** Authoritative sorted list of changed objects when
     *  NMO_SAVE_CHANGED_OBJECTS_ONLY or NMO_SAVE_EDIT_DELTA is set. Unlisted loaded objects reuse
     *  their original chunks. This mode requires unchanged object membership
     *  and file IDs, and cannot be combined with filtered or remapped saves.
     *  EDIT_DELTA instead requires include_ids to be a complete permutation
     *  of the repository. Every surviving loaded object must retain its old
     *  file index; new objects fill deleted slots and/or append. Callers must
     *  validate removals, including opaque-reference constraints. New objects
     *  must appear in this changed list. No sequential-ID or schema-only save. */
    const nmo_object_id_t *changed_object_ids;
    size_t changed_object_count;
    /** Optional persistent role identities for new EDIT_DELTA objects only.
     * Existing objects must retain their file IDs; all identities must be unique.
     * Borrowed through save; does not change file-index ordering. */
    const nmo_id_remap_t *new_object_file_ids;

    nmo_save_layout_callback_t layout_fn; /**< Optional pre-write layout observer */
    void *layout_user_data;
} nmo_save_options_t;

/**
 * @brief Default save options (compression enabled, CRC enabled)
 */
NMO_API nmo_save_options_t nmo_save_options_default(void);

/** Save with an optional read-only check of the staged file before publication.
 * The check follows the nmo_txn_commit_checked contract. */
typedef struct nmo_document nmo_document_t;
NMO_API nmo_status_t nmo_document_save_file_checked(
    nmo_document_t *document, const char *path, const nmo_save_options_t *options,
    nmo_txn_check_fn check, void *user);

NMO_API nmo_save_id_remap_plan_t *nmo_save_id_remap_plan_create(
    const nmo_object_repository_t *repo,
    nmo_object_t **objects_to_save,
    size_t object_count);
NMO_API nmo_save_id_remap_plan_t *nmo_save_id_remap_plan_create_fixed(
    const nmo_object_repository_t *repo,
    nmo_object_t **objects_to_save,
    size_t object_count,
    const nmo_id_remap_t *new_object_file_ids);
NMO_API nmo_id_remap_t *nmo_save_id_remap_plan_get_table(
    const nmo_save_id_remap_plan_t *plan);
NMO_API size_t nmo_save_id_remap_plan_get_remapped_count(
    const nmo_save_id_remap_plan_t *plan);
NMO_API void nmo_save_id_remap_plan_destroy(
    nmo_save_id_remap_plan_t *plan);

#ifdef __cplusplus
}
#endif

#endif /* NMO_SAVE_OPTIONS_H */
