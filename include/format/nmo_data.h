/**
 * @file nmo_data.h
 * @brief NMO Data section structures and parsing
 *
 * The Data section contains serialized manager and object state data.
 * Format (CKFile::ReadFileData):
 *
 * 0. Counts (only if file_version < 8):
 *    - save_id_max (4 bytes uint32), the highest object ID saved
 *    - object_count (4 bytes uint32)
 *    From file version 8 on both are in the file header instead.
 *
 * 1. Manager Data (file_version >= 6, if manager_count > 0, which the header
 *    gives):
 *    For each manager:
 *      - CKGUID (8 bytes: d1, d2)
 *      - data_size (4 bytes int32)
 *      - chunk_data (data_size bytes) - CKStateChunk format
 *
 * 2. Object Data:
 *    For each object:
 *      - [only if version < 7] object_id (4 bytes int32)
 *      - data_size (4 bytes int32)
 *      - chunk_data (data_size bytes) - CKStateChunk format
 *
 * For file_version >= 7, object IDs are stored in Header1, not in Data section.
 */

#ifndef NMO_DATA_H
#define NMO_DATA_H

#include "nmo_types.h"
#include "core/nmo_error.h"
#include "core/nmo_guid.h"
#include "core/nmo_arena.h"
#include "format/nmo_chunk_pool.h"

#define NMO_DATA_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_DATA_API_TIER NMO_API_TIER_PUBLIC_PROTOCOL

#ifdef __cplusplus
extern "C" {

#endif

/* Forward declarations */
typedef struct nmo_chunk nmo_chunk_t;

/**
 * @brief Manager data from file
 *
 * Contains the serialized state of a manager plugin, including its GUID
 * and associated chunk data.
 */
typedef struct nmo_manager_data {
    nmo_guid_t guid;    /**< Manager GUID */
    uint32_t data_size; /**< Size of chunk data in bytes */
    nmo_chunk_t *chunk; /**< Chunk containing manager state (may be NULL if size=0) */
    uint32_t flags;     /**< Internal flags for loader bookkeeping */
} nmo_manager_data_t;

#define NMO_MANAGER_DATA_FLAG_DISPATCHED 0x00000001u
#define NMO_MANAGER_DATA_FLAG_ERROR      0x00000002u
/** The original compact chunk header omitted FILE, even though loading uses file context. */
#define NMO_MANAGER_DATA_FLAG_ORIGINAL_NO_FILE 0x00000004u

/**
 * @brief Object data from file
 *
 * Contains the serialized state of an object. The object ID is stored
 * in Header1 for file_version >= 8.
 */
typedef struct nmo_object_data {
    nmo_object_id_t object_id; /**< Object ID for legacy formats (file_version < 7) */
    uint32_t data_size; /**< Size of chunk data in bytes */
    nmo_chunk_t *chunk; /**< Chunk containing object state (may be NULL if size=0) */
} nmo_object_data_t;

/**
 * @brief Data section container
 *
 * Contains all manager and object data from the file's Data section.
 */
typedef struct nmo_data_section {
    /* Manager data */
    uint32_t manager_count;     /**< Number of managers */
    nmo_manager_data_t *managers; /**< Array of manager data */

    /* Object data */
    uint32_t object_count;    /**< Number of objects */
    nmo_object_data_t *objects; /**< Array of object data */

    /**
     * Highest object ID saved. The section holds it only below file version 8
     * (CKFile::ReadFileData then replaces the header's value with it); parse
     * sets it from there and serialize writes it there. From version 8 on it
     * is in the header, and parse leaves this field as the caller set it.
     */
    uint32_t save_id_max;

    /**
     * The header's FileWriteMode; parse reads it and leaves it unchanged. Below
     * file version 4 an object entry whose stored size differs from its size is
     * zlib packed when NMO_FILE_WRITE_CHUNK_COMPRESSED_OLD is set.
     */
    uint32_t file_write_mode;

    /**
     * Limits parse holds the section to before it allocates, failing with
     * NMO_ERR_LIMIT_EXCEEDED past one; parse reads them and leaves them
     * unchanged, and 0 sets no limit. max_unpacked_size counts the section's
     * own bytes and what its packed object entries (file version < 4) unpack
     * to; max_object_count counts the object entries it holds.
     */
    uint64_t max_unpacked_size;
    uint32_t max_object_count;
} nmo_data_section_t;

/**
 * @brief Planned serialized bytes for one Data section chunk.
 *
 * The bytes are serialized into the caller-provided arena during plan construction.
 */
typedef struct nmo_data_chunk_slice {
    const uint8_t *bytes; /**< Serialized chunk bytes, or NULL for an empty chunk */
    size_t size;          /**< Serialized byte count */
} nmo_data_chunk_slice_t;

/**
 * @brief Single-serialize plan for writing a Data section.
 */
typedef struct nmo_data_section_plan {
    nmo_data_chunk_slice_t *manager_slices; /**< One slice per manager entry */
    size_t manager_count;                   /**< Number of manager slices */
    nmo_data_chunk_slice_t *object_slices;  /**< One slice per object entry */
    size_t object_count;                    /**< Number of object slices */
    size_t total_size;                      /**< Complete serialized Data section size */
} nmo_data_section_plan_t;

/**
 * @brief Parse Data section from buffer
 *
 * Parses the Data section which contains manager and object state chunks.
 * The object_count and manager_count must be set before calling (from file header).
 *
 * Below file version 8 the section starts with its own save_id_max and
 * object_count. The engine uses that object count instead of the header's, so
 * on return object_count is the section's, and save_id_max is its value. At
 * file version 7, whose header holds the object table, a section that claims
 * more objects than the header is corrupt (the engine would run past the
 * table); one with fewer leaves the remaining header objects without a chunk.
 *
 * @param data Buffer containing data section
 * @param size Size of buffer
 * @param file_version File format version
 * @param data_section Data section structure (object_count and manager_count must be set)
 * @param chunk_pool Optional chunk pool used for chunk allocation (can be NULL)
 * @param arena Arena allocator for temporary data
 * @return NMO_OK on success, error code otherwise
 */
NMO_API nmo_status_t nmo_data_section_parse(
    const void *data,
    size_t size,
    uint32_t file_version,
     nmo_data_section_t *data_section,
     nmo_chunk_pool_t *chunk_pool,
    nmo_arena_t *arena);

/**
 * @brief Parse Data section, keeping what outlives the parse apart
 *
 * As nmo_data_section_parse, with the manager array and the chunks made
 * without the pool in keep_arena, and the object entry array and the buffers
 * of packed entries in scratch_arena. A loader that has handed the chunks on
 * can release scratch_arena.
 *
 * @param keep_arena Arena for the manager array and chunks
 * @param scratch_arena Arena for the object entries and temporary buffers
 * @return NMO_OK on success, error code otherwise
 */
NMO_API nmo_status_t nmo_data_section_parse_ex(
    const void *data,
    size_t size,
    uint32_t file_version,
    nmo_data_section_t *data_section,
    nmo_chunk_pool_t *chunk_pool,
    nmo_arena_t *keep_arena,
    nmo_arena_t *scratch_arena);

/**
 * @brief Serialize Data section to buffer
 *
 * @param data_section Data section to serialize
 * @param file_version File format version
 * @param buffer Output buffer
 * @param buffer_size Size of output buffer
 * @param bytes_written Number of bytes written
 * @param arena Arena for temporary allocations (required for chunk serialization)
 * @return NMO_OK on success, error code otherwise
 */
NMO_API nmo_status_t nmo_data_section_serialize(
    const nmo_data_section_t *data_section,
    uint32_t file_version,
    void *buffer,
    size_t buffer_size,
    size_t *bytes_written,
    nmo_arena_t *arena);

/**
 * @brief Build a single-serialize Data section plan.
 *
 * Each chunk is serialized once into the provided arena and then referenced by
 * the plan.
 *
 * @param data_section Data section to plan
 * @param file_version File format version
 * @param arena Arena for generated chunk bytes and slice arrays
 * @param out_plan Output plan
 * @return NMO_OK on success, error code otherwise
 */
NMO_API nmo_status_t nmo_data_section_plan_build(
    const nmo_data_section_t *data_section,
    uint32_t file_version,
    nmo_arena_t *arena,
    nmo_data_section_plan_t *out_plan);

/**
 * @brief Write a Data section from a previously built plan.
 *
 * @param data_section Data section associated with the plan
 * @param plan Plan built by nmo_data_section_plan_build
 * @param file_version File format version
 * @param output Output buffer
 * @param output_size Output buffer size
 * @return NMO_OK on success, error code otherwise
 */
NMO_API nmo_status_t nmo_data_section_plan_write(
    const nmo_data_section_t *data_section,
    const nmo_data_section_plan_t *plan,
    uint32_t file_version,
    uint8_t *output,
    size_t output_size);

/**
 * @brief Calculate serialized size of Data section
 *
 * @param data_section Data section
 * @param file_version File format version
 * @return Size in bytes
 */
NMO_API size_t nmo_data_section_calculate_size(
    const nmo_data_section_t *data_section,
    uint32_t file_version,
    nmo_arena_t *arena);

/**
 * @brief Free Data section resources
 *
 * Frees all chunks and arrays in the data section.
 * Does not free the data_section structure itself.
 *
 * @param data_section Data section to free
 */
NMO_API void nmo_data_section_free(nmo_data_section_t *data_section);

#ifdef __cplusplus
}
#endif

#endif /* NMO_DATA_H */
