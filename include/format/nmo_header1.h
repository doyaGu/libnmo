/**
 * @file nmo_header1.h
 * @brief NMO Header1 (object descriptors and plugin dependencies)
 */

#ifndef NMO_HEADER1_H
#define NMO_HEADER1_H

#include "nmo_types.h"
#include "core/nmo_error.h"
#include "core/nmo_guid.h"
#include "core/nmo_arena.h"

#define NMO_HEADER1_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_HEADER1_API_TIER NMO_API_TIER_PUBLIC_PROTOCOL

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Object descriptor (from file)
 *
 * Represents an object stored in the NMO file with its metadata.
 * File IDs can have the sign bit (0x80000000) set to indicate reference-only objects.
 */
typedef struct nmo_object_desc {
    nmo_object_id_t file_id;    /**< Object ID from file, sign bit may be set for reference-only */
    nmo_class_id_t class_id;    /**< Class ID (oit->ObjectCid) */
    nmo_object_id_t file_index; /**< FileIndex offset in uncompressed file buffer (oit->FileIndex) */
    char *name;               /**< Object name (allocated from arena) */
    uint32_t flags;           /**< Object flags (sign bit = reference-only) */
} nmo_object_desc_t;

/**
 * @brief Plugin dependency
 *
 * Represents a required plugin with its GUID, category, and version.
 */
typedef struct nmo_plugin_dep {
    nmo_guid_t guid;   /**< Plugin GUID */
    uint32_t category; /**< Plugin category (behavior, manager, render, sound, input) */
    uint32_t version;  /**< Plugin version */
} nmo_plugin_dep_t;

typedef struct nmo_included_file_desc {
    char *name;        /**< Null-terminated filename */
    uint32_t data_size;/**< Size of payload in bytes */
} nmo_included_file_desc_t;

/**
 * @brief Header1 structure
 *
 * Contains object descriptors, plugin dependencies, and included files metadata
 * as stored by CK2. Included files only carry a count in Header1; filenames and
 * payload sizes live in the data section.
 * This section is present in file version 7+ and may be compressed.
 */
typedef struct nmo_header1 {
    /* Object table (version 7+) */
    uint32_t object_count;
    nmo_object_desc_t *objects; /**< Array allocated from arena */

    /* Plugin dependencies (version 8+) */
    uint32_t plugin_dep_count;
    nmo_plugin_dep_t *plugin_deps; /**< Array allocated from arena */

    /* Included files (Header1 stores only the count) */
    uint32_t included_file_count;
    nmo_included_file_desc_t *included_files; /**< Optional descriptors (not serialized in Header1) */
} nmo_header1_t;

/**
 * @brief Header1 serialized layout plan.
 *
 * The size fields describe the three Header1 regions. Plugin category order is
 * cached in the caller-provided arena so a planned write does not need to
 * rediscover grouping.
 */
typedef struct nmo_header1_layout {
    size_t total_size;              /**< Complete serialized Header1 size */
    size_t object_table_size;       /**< Serialized object descriptor bytes */
    size_t plugin_dep_size;         /**< Serialized plugin dependency bytes */
    size_t included_metadata_size;  /**< Serialized included-file metadata bytes */
    uint32_t *plugin_categories;    /**< Unique plugin categories in first-seen order */
    size_t plugin_category_count;   /**< Number of plugin_categories entries */
} nmo_header1_layout_t;

/**
 * @brief Parse Header1 from buffer
 *
 * Parses object descriptors, plugin dependencies, and included files stub
 * from a compressed or decompressed Header1 buffer.
 *
 * @param data Buffer containing Header1 data
 * @param size Size of buffer in bytes
 * @param header Output Header1 structure
 * @param arena Arena allocator for memory allocations
 * @return NMO_OK on success, error code otherwise
 */
NMO_API nmo_status_t nmo_header1_parse(
    const void *data,
    size_t size,
    nmo_header1_t *header,
    nmo_arena_t *arena);

/**
 * @brief Serialize Header1 to buffer
 *
 * Serializes object descriptors, plugin dependencies, and included files stub
 * to a buffer. The buffer is allocated from the arena.
 *
 * @param header Header1 structure to serialize
 * @param out_data Output buffer pointer (allocated from arena)
 * @param out_size Output buffer size
 * @param arena Arena allocator for memory allocations
 * @return NMO_OK on success, error code otherwise
 */
NMO_API nmo_status_t nmo_header1_serialize(
    const nmo_header1_t *header,
    void **out_data,
    size_t *out_size,
    nmo_arena_t *arena);

/**
 * @brief Plan Header1 serialized layout without writing bytes.
 *
 * @param header Header1 structure to plan
 * @param arena Arena allocator for cached planning data
 * @param out_layout Output layout
 * @return NMO_OK on success, error code otherwise
 */
NMO_API nmo_status_t nmo_header1_plan(
    const nmo_header1_t *header,
    nmo_arena_t *arena,
    nmo_header1_layout_t *out_layout);

/**
 * @brief Serialize Header1 using a previously computed layout.
 *
 * @param header Header1 structure to serialize
 * @param layout Layout produced by nmo_header1_plan
 * @param arena Arena allocator for output bytes
 * @param out_buffer Output buffer pointer
 * @param out_size Output buffer size
 * @return NMO_OK on success, error code otherwise
 */
NMO_API nmo_status_t nmo_header1_write_planned(
    const nmo_header1_t *header,
    const nmo_header1_layout_t *layout,
    nmo_arena_t *arena,
    uint8_t **out_buffer,
    size_t *out_size);

/**
 * @brief Free Header1 resources
 *
 * If arena allocation was used, this is typically a no-op.
 * Otherwise, frees dynamically allocated strings.
 *
 * @param header Header1 structure to free
 */
NMO_API void nmo_header1_free(nmo_header1_t *header);

#ifdef __cplusplus
}
#endif

#endif /* NMO_HEADER1_H */
