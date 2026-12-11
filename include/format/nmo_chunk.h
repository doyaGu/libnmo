/**
 * @file nmo_chunk.h
 * @brief CKStateChunk - Low-level chunk structure and core operations
 *
 * This header defines the fundamental chunk structure and core lifecycle operations.
 * For high-level read/write operations, see nmo_chunk_api.h.
 */

#ifndef NMO_CHUNK_H
#define NMO_CHUNK_H

#include "nmo_types.h"
#include "core/nmo_error.h"
#include "core/nmo_arena.h"
#include "core/nmo_arena_array.h"

#define NMO_CHUNK_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_CHUNK_API_TIER NMO_API_TIER_PUBLIC_PROTOCOL

#ifdef __cplusplus
extern "C" {
#endif

#define NMO_CHUNK_MAX_SUBCHUNK_DEPTH 64u

/**
 * @brief Chunk option flags
 *
 * These flags control what optional data is serialized with the chunk.
 */
typedef enum nmo_chunk_options {
    NMO_CHUNK_OPTION_IDS        = 0x01, /**< Contains object ID references */
    NMO_CHUNK_OPTION_MAN        = 0x02, /**< Contains manager int refs */
    NMO_CHUNK_OPTION_CHN        = 0x04, /**< Contains sub-chunks */
    NMO_CHUNK_OPTION_FILE       = 0x08, /**< Written with file context */
    NMO_CHUNK_OPTION_ALLOWDYN   = 0x10, /**< Allow dynamic objects */
    NMO_CHUNK_OPTION_LISTBIG    = 0x20, /**< Lists in big endian (unused) */
    NMO_CHUNK_DONTDELETE_PTR    = 0x40, /**< Data not owned by chunk */
    NMO_CHUNK_DONTDELETE_PARSER = 0x80, /**< Parser state not owned by chunk */
    NMO_CHUNK_OPTION_PACKED     = 0x100, /**< Data is compressed */
    NMO_CHUNK_OPTION_FILE_KEPT  = 0x200, /**< FILE came from a sub-chunk header and is written back unchanged */
} nmo_chunk_options_t;

/**
 * @brief An array of a chunk
 *
 * Its memory comes from the chunk's arena and its element type is fixed by the
 * field that holds it, so it keeps neither: a loaded file has a chunk for every
 * object. Grow it with the nmo_chunk_array_* functions.
 */
typedef struct nmo_chunk_array {
    void *data;      /**< Elements */
    size_t count;    /**< Elements in use */
    size_t capacity; /**< Elements allocated */
} nmo_chunk_array_t;

/**
 * @brief CKStateChunk structure
 *
 * This is the fundamental serialization container in Virtools.
 * It stores DWORD-aligned data with optional object IDs, sub-chunks,
 * and manager references.
 */
typedef struct nmo_chunk {
    /* Identity */
    nmo_class_id_t class_id;  /**< Object class ID */
    uint32_t data_version;  /**< Custom version per class */
    uint32_t chunk_version; /**< Chunk format version (7) */
    uint8_t chunk_class_id; /**< Legacy class ID (8-bit) */
    uint32_t chunk_options; /**< Option flags */

    /* Data buffer and tracking lists (in the chunk's arena) */
    nmo_chunk_array_t data;       /**< Payload buffer (uint32_t), count in DWORDs */
    nmo_chunk_array_t ids;        /**< Object ID tracking list (uint32_t) */
    nmo_chunk_array_t chunks;     /**< Sub-chunk list (nmo_chunk_t *) */
    nmo_chunk_array_t chunk_refs; /**< Sub-chunk offset/int-list data (uint32_t) */
    nmo_chunk_array_t managers;   /**< Manager int list (uint32_t) */

    /* Compression info (for statistics and pack/unpack) */
    size_t uncompressed_size; /**< Original size for stats */
    size_t compressed_size;   /**< Compressed size for stats */
    int is_compressed;        /**< Legacy compression flag */
    size_t unpack_size;       /**< Uncompressed size in DWORDs (for pack/unpack) */

    /* Memory management */
    nmo_arena_t *arena; /**< Arena for allocations */
    int owns_data;      /**< Whether to free data */

    /* Parser state for read/write operations */
    void *parser_state; /**< Opaque parser state */

    /* Optional file-context mapping (CKStateChunk::m_File equivalent) */
    const struct nmo_chunk_file_context *file_context;
} nmo_chunk_t;

/**
 * @brief Chunk header info
 *
 * Compact representation of chunk metadata.
 */
typedef struct nmo_chunk_header {
    uint32_t chunk_id;        /**< Chunk class identifier */
    uint32_t chunk_size;      /**< Chunk data size in bytes */
    uint32_t sub_chunk_count; /**< Number of sub-chunks */
    uint32_t flags;           /**< Chunk option flags */
} nmo_chunk_header_t;

// =============================================================================
// CHUNK ARRAYS
// =============================================================================

/**
 * @brief Make room for capacity elements
 *
 * A larger buffer comes from the arena; the old one stays there until the
 * arena goes.
 * @return NMO_OK, NMO_ERR_INVALID_ARGUMENT or NMO_ERR_NOMEM
 */
NMO_API nmo_status_t nmo_chunk_array_reserve(nmo_chunk_array_t *array,
                                             nmo_arena_t *arena,
                                             size_t element_size,
                                             size_t capacity);

/**
 * @brief Make room for additional elements past count, doubling the capacity
 * @return NMO_OK, NMO_ERR_INVALID_ARGUMENT or NMO_ERR_NOMEM
 */
NMO_API nmo_status_t nmo_chunk_array_ensure_space(nmo_chunk_array_t *array,
                                                  nmo_arena_t *arena,
                                                  size_t element_size,
                                                  size_t additional);

/**
 * @brief Set the element count; new elements are zeroed
 * @return NMO_OK, NMO_ERR_INVALID_ARGUMENT or NMO_ERR_NOMEM
 */
NMO_API nmo_status_t nmo_chunk_array_resize(nmo_chunk_array_t *array,
                                            nmo_arena_t *arena,
                                            size_t element_size,
                                            size_t count);

/**
 * @brief Append a copy of one element
 * @return NMO_OK, NMO_ERR_INVALID_ARGUMENT or NMO_ERR_NOMEM
 */
NMO_API nmo_status_t nmo_chunk_array_append(nmo_chunk_array_t *array,
                                            nmo_arena_t *arena,
                                            size_t element_size,
                                            const void *element);

/**
 * @brief Drop every element, keeping the buffer
 */
static inline void nmo_chunk_array_clear(nmo_chunk_array_t *array) {
    if (array != NULL) {
        array->count = 0;
    }
}

/**
 * @brief Use a buffer the caller allocated (in the chunk's arena) as the array
 */
static inline void nmo_chunk_array_set_data(nmo_chunk_array_t *array,
                                            void *data,
                                            size_t count) {
    if (array != NULL) {
        array->data = data;
        array->count = count;
        array->capacity = count;
    }
}

// =============================================================================
// LIFECYCLE OPERATIONS
// =============================================================================

/**
 * @brief Create empty chunk
 *
 * Creates a new chunk allocated from the given arena.
 * All fields are initialized to 0/NULL except:
 * - chunk_version is set to NMO_CHUNK_VERSION4 (7)
 * - owns_data is set to 1
 *
 * @param arena Arena for allocations (required)
 * @return New chunk or NULL on allocation failure
 * @ownership arena
 */
NMO_API nmo_chunk_t *nmo_chunk_create(nmo_arena_t *arena);

/**
 * @brief Destroy chunk
 *
 * Since chunks use arena allocation, this is mostly a no-op.
 * The arena itself handles cleanup.
 *
 * @param chunk Chunk to destroy (can be NULL)
 */
NMO_API void nmo_chunk_destroy(nmo_chunk_t *chunk);

/**
 * @brief Clone a chunk (deep copy)
 *
 * Creates a complete copy of the chunk including:
 * - Data buffer
 * - ID list
 * - Sub-chunks (recursive)
 * - Manager list
 *
 * Matches CKStateChunk::Clone behavior.
 *
 * Implemented in: chunk.c
 *
 * @param src Source chunk to clone (required)
 * @param arena Arena for allocations (required)
 * @return New chunk or NULL on error
 * @ownership arena
 */
NMO_API nmo_chunk_t *nmo_chunk_clone(const nmo_chunk_t *src, nmo_arena_t *arena);

/**
 * @brief Set file context used for object ID remap during read/write.
 *
 * When set, object IDs written/read through the high-level chunk API are
 * translated via the provided file-context remap tables to match CKFile
 * SaveFindObjectIndex/LoadFindObject behavior.
 */
NMO_API void nmo_chunk_set_file_context(nmo_chunk_t *chunk,
                                        const struct nmo_chunk_file_context *ctx);

/**
 * @brief Get file context associated with a chunk (may be NULL).
 * @ownership borrowed
 */
NMO_API const struct nmo_chunk_file_context *nmo_chunk_get_file_context(const nmo_chunk_t *chunk);

// =============================================================================
// SERIALIZATION
// =============================================================================

/**
 * @brief Serialize chunk to binary format
 *
 * Serializes the chunk according to the Virtools binary format:
 * - [4 bytes] Version Info (packed)
 * - [4 bytes] Chunk Size (in DWORDs)
 * - [Size*4 bytes] Data buffer
 * - [Optional] IDs List if OPTION_IDS set
 * - [Optional] Chunks List if OPTION_CHN set
 * - [Optional] Managers List if OPTION_MAN set
 *
 * @param chunk Chunk to serialize (required)
 * @param out_data Output buffer pointer (required)
 * @param out_size Output size in bytes (required)
 * @param arena Arena for output buffer allocation (required)
 * @return NMO_OK on success, error code on failure
 */
NMO_API nmo_status_t nmo_chunk_serialize(const nmo_chunk_t *chunk,
                                         void **out_data,
                                         size_t *out_size,
                                         nmo_arena_t *arena);

/**
 * @brief Serialize chunk in Virtools VERSION1 format
 *
 * Serializes a chunk using the original Virtools VERSION1 format that is
 * compatible with nmo_chunk_parse(). Use this for saving chunks to .nmo files.
 *
 * VERSION1 Format:
 *   - version_info (4 bytes): (data_version & 0xFF) | ((chunk_version & 0xFF) << 16)
 *   - chunk_class_id (4 bytes)
 *   - chunk_size (4 bytes, in DWORDs)
 *   - reserved (4 bytes)
 *   - id_count (4 bytes)
 *   - chunk_count (4 bytes)
 *   - data buffer (chunk_size * 4 bytes)
 *   - IDs array (id_count * 4 bytes)
 *   - chunk positions (chunk_count * 4 bytes)
 *
 * @param chunk Input chunk (required)
 * @param out_data Output buffer pointer (required)
 * @param out_size Output size in bytes (required)
 * @param arena Arena for output buffer allocation (required)
 * @return NMO_OK on success, error code on failure
 */
NMO_API nmo_status_t nmo_chunk_serialize_version1(const nmo_chunk_t *chunk,
                                                  void **out_data,
                                                  size_t *out_size,
                                                  nmo_arena_t *arena);

/**
 * @brief Deserialize chunk from binary format
 *
 * Parses a chunk from binary data according to the Virtools format.
 * All memory is allocated from the given arena.
 *
 * @param data Input binary data (required)
 * @param size Input data size in bytes (required)
 * @param arena Arena for allocations (required)
 * @param out_chunk Output chunk pointer (required)
 * @return NMO_OK on success, error code on failure
 */
NMO_API nmo_status_t nmo_chunk_deserialize(const void *data,
                                           size_t size,
                                           nmo_arena_t *arena,
                                           nmo_chunk_t **out_chunk);

/**
 * @brief Parse chunk from data (alternative to deserialize)
 *
 * Parses serialized chunk data in Virtools VERSION1 format.
 * Similar to deserialize but operates on an existing chunk structure.
 *
 * @note The input buffer must be 4-byte aligned. Everything is copied into
 *       the chunk, so the buffer may be released afterwards; serializing the
 *       chunk again gives back the bytes it was parsed from.
 *
 * @param chunk Chunk to parse into (required)
 * @param data Serialized data buffer (required)
 * @param size Data size in bytes
 * @return NMO_OK on success, error code on failure
 */
NMO_API nmo_status_t nmo_chunk_parse(nmo_chunk_t *chunk, const void *data, size_t size);

/**
 * @brief Write chunk to data buffer
 *
 * Use nmo_chunk_serialize() or nmo_chunk_serialize_version1() instead.
 *
 * @param chunk Chunk to write (required)
 * @param buffer Output buffer (required)
 * @param size Buffer size in bytes
 * @return Number of bytes written or negative on error
 */
NMO_API size_t nmo_chunk_write(const nmo_chunk_t *chunk, void *buffer, size_t size);

/**
 * @brief Get chunk header information
 *
 * Fills a header structure with chunk metadata.
 *
 * @param chunk Chunk (required)
 * @param out_header Output header structure (required)
 * @return NMO_OK on success, error code on failure
 */
NMO_API nmo_status_t nmo_chunk_get_header(const nmo_chunk_t *chunk, nmo_chunk_header_t *out_header);

#ifdef __cplusplus
}
#endif

#endif /* NMO_CHUNK_H */
