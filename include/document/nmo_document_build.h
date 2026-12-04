/**
 * @file nmo_document_build.h
 * @brief Incremental construction of standalone documents from states and raw chunks.
 *
 * Advanced C tier; not part of the umbrella header (nmo.h).
 */

#ifndef NMO_DOCUMENT_BUILD_H
#define NMO_DOCUMENT_BUILD_H

#include "nmo_types.h"
#include "core/nmo_error.h"
#include "core/nmo_guid.h"
#include "document/nmo_document.h"
#include "document/nmo_object_state_copy.h"
#include "format/nmo_file_state.h"
#include "format/nmo_header1.h"

#include <stddef.h>
#include <stdint.h>

#define NMO_DOCUMENT_BUILD_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_DOCUMENT_BUILD_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nmo_document_builder nmo_document_builder_t;
typedef struct nmo_chunk nmo_chunk_t;
typedef struct nmo_id_remap nmo_id_remap_t;

/** Flags controlling document builder validation and output rules. */
typedef enum nmo_document_build_flags {
    NMO_DOCUMENT_BUILD_DEFAULT = 0,
    /** Allow finishing even when an opaque v4+ file-mode raw chunk could not keep
     *  its source object indices unchanged. */
    NMO_DOCUMENT_BUILD_ALLOW_OPAQUE_CHUNK_SHIFT = 1u << 0
} nmo_document_build_flags_t;

/** Conflict resolution policy when adding a manager chunk for an existing GUID. */
typedef enum nmo_document_build_manager_policy {
    NMO_DOCUMENT_BUILD_MANAGER_REPLACE = 0,
    NMO_DOCUMENT_BUILD_MANAGER_KEEP_EXISTING = 1
} nmo_document_build_manager_policy_t;

/** Relationship between raw chunk object references and the output document layout. */
typedef enum nmo_document_build_chunk_mode {
    /** Source indices or runtime IDs are already aligned with the output document. */
    NMO_DOCUMENT_BUILD_CHUNK_SELF_CONTAINED = 0,
    /** Source file indices differ from the output document; remap trackable IDs or
     *  flag opaque v4+ file-mode chunks. */
    NMO_DOCUMENT_BUILD_CHUNK_SOURCE_SHIFTED = 1
} nmo_document_build_chunk_mode_t;

/** Dual remap tables for source-shifted chunks holding both file indices and 1-based IDs. */
typedef struct nmo_document_build_chunk_remap {
    const nmo_id_remap_t *file_index_remap; /**< 0-based source index -> destination index. */
    const nmo_id_remap_t *object_id_remap;  /**< 1-based source file/object ID -> dest ID. */
} nmo_document_build_chunk_remap_t;

/** Descriptor of an object added to a document builder. */
typedef struct nmo_document_build_object_desc {
    nmo_object_id_t id;
    nmo_class_id_t class_id;
    const char *name;
    uint32_t flags;
    uint32_t save_flags;
    uint32_t creation_flags;
    nmo_guid_t type_guid;
    nmo_object_id_t file_id;
} nmo_document_build_object_desc_t;

/** Summary statistics reported when finishing a document build. */
typedef struct nmo_document_build_stats {
    size_t object_count;
    size_t state_objects;
    size_t raw_chunk_objects;
    size_t manager_chunks;
    size_t plugin_deps;
    size_t included_files;
    size_t unremappable_raw_chunks;
} nmo_document_build_stats_t;

/**
 * @brief Create an incremental builder over a fresh standalone document.
 *
 * @param ctx Runtime context supplying type schemas and allocator defaults.
 * @param desc Optional document descriptor (NULL uses context defaults).
 * @param flags Bitmask of nmo_document_build_flags_t values.
 * @param out_builder Receives the created builder handle on success.
 * @return NMO_OK on success, or an error code on invalid args or allocation failure.
 */
NMO_API nmo_status_t nmo_document_builder_create(
    nmo_context_t *ctx,
    const nmo_document_desc_t *desc,
    uint32_t flags,
    nmo_document_builder_t **out_builder);

/**
 * @brief Destroy a builder, releasing any unfinished document and scratch allocations.
 *
 * @param builder Builder to destroy (NULL-safe).
 */
NMO_API void nmo_document_builder_destroy(nmo_document_builder_t *builder);

/**
 * @brief Borrow the target document's arena for builder-owned allocations.
 *
 * @param builder Builder instance.
 * @return Borrowed arena pointer, or NULL if @p builder is NULL or finished.
 */
NMO_API nmo_arena_t *nmo_document_builder_get_arena(nmo_document_builder_t *builder);

/**
 * @brief Pre-size the target repository before adding a known number of objects.
 *
 * @param builder Builder instance.
 * @param count Expected object count.
 * @return NMO_OK on success, or an error code on invalid state or allocation failure.
 */
NMO_API nmo_status_t nmo_document_builder_reserve_objects(
    nmo_document_builder_t *builder,
    size_t count);

/**
 * @brief Set the target document's file info header fields.
 *
 * @param builder Builder instance.
 * @param info File header metadata to copy into the target document.
 * @return NMO_OK on success, or an error code on invalid arguments or state.
 */
NMO_API nmo_status_t nmo_document_builder_set_file_info(
    nmo_document_builder_t *builder,
    const nmo_file_info_t *info);

/**
 * @brief Add a plugin dependency, deduplicating by (guid, category) with max version.
 *
 * @param builder Builder instance.
 * @param dep Plugin dependency entry to record.
 * @return NMO_OK on success, or an error code on invalid state or allocation failure.
 */
NMO_API nmo_status_t nmo_document_builder_add_plugin_dep(
    nmo_document_builder_t *builder,
    nmo_plugin_dep_t dep);

/**
 * @brief Append a deep copy of an included file and optional owner metadata.
 *
 * @param builder Builder instance.
 * @param name File name or path recorded on the entry.
 * @param data File payload bytes (copied into document storage).
 * @param size Payload length in bytes.
 * @param meta Optional owner metadata (NULL for unowned entry).
 * @return NMO_OK on success, or an error code on invalid args or allocation failure.
 */
NMO_API nmo_status_t nmo_document_builder_add_included_file(
    nmo_document_builder_t *builder,
    const char *name,
    const void *data,
    uint32_t size,
    const nmo_included_file_metadata_t *meta);

/**
 * @brief Clone and attach a manager chunk according to @p policy and @p chunk_mode.
 *
 * @param builder Builder instance.
 * @param guid Target manager GUID.
 * @param source_chunk Source chunk to clone and optionally remap.
 * @param manager_flags Source manager flags (DISPATCHED bit is cleared).
 * @param policy Replace vs keep-existing policy on duplicate @p guid.
 * @param chunk_mode Whether references are self-contained or source-shifted.
 * @param chunk_remap Remap tables used when @p chunk_mode is SOURCE_SHIFTED.
 * @return NMO_OK on success, or an error code on invalid args or remap failure.
 */
NMO_API nmo_status_t nmo_document_builder_add_manager_chunk(
    nmo_document_builder_t *builder,
    nmo_guid_t guid,
    const nmo_chunk_t *source_chunk,
    uint32_t manager_flags,
    nmo_document_build_manager_policy_t policy,
    nmo_document_build_chunk_mode_t chunk_mode,
    const nmo_document_build_chunk_remap_t *chunk_remap);

/**
 * @brief Serialize a manager schema state struct into a file-mode chunk and attach it.
 *
 * Looks up the manager's registered type descriptor for @p guid, serializes @p manager_state
 * into a fresh file-mode chunk in the target document's arena (mapping document object IDs
 * added so far to 0-based file indices and NULL references to @c 0xFFFFFFFF), and attaches
 * it under @p policy. Any referenced objects should be added to @p builder before calling.
 *
 * @param builder       Builder instance.
 * @param guid          Target manager GUID (e.g. @c NMO_MANAGER_GUID_ATTRIBUTE).
 * @param manager_state Non-NULL schema state struct matching @p guid.
 * @param manager_flags Source manager flags (DISPATCHED and ORIGINAL_NO_FILE bits are cleared).
 * @param policy        Replace vs keep-existing policy on duplicate @p guid.
 * @return NMO_OK on success, or an error code on invalid args, missing schema, or serialize error.
 */
NMO_API nmo_status_t nmo_document_builder_add_manager_state(
    nmo_document_builder_t *builder,
    nmo_guid_t guid,
    const void *manager_state,
    uint32_t manager_flags,
    nmo_document_build_manager_policy_t policy);

/**
 * @brief Create a write-started file-mode chunk for custom manager serialization.
 *
 * Allocates a chunk and its file-index mapping context in @p arena using the objects
 * currently registered in @p builder. Writing document object IDs via
 * @c nmo_chunk_write_object_id() encodes exported IDs as 0-based file indices and
 * @c NMO_OBJECT_ID_NONE as @c 0xFFFFFFFF, matching Virtools @c CreateCKStateChunk(0, SavedFile).
 * Close the chunk and attach it with @c nmo_document_builder_add_manager_chunk() in
 * @c NMO_DOCUMENT_BUILD_CHUNK_SELF_CONTAINED mode.
 *
 * @param builder   Builder instance.
 * @param arena     Caller-owned arena for the chunk and its transient file context.
 * @param out_chunk Output receiving the write-started file-mode chunk.
 * @return NMO_OK on success, or an error code on invalid args/state or allocation failure.
 */
NMO_API nmo_status_t nmo_document_builder_begin_manager_chunk(
    nmo_document_builder_t *builder,
    nmo_arena_t *arena,
    nmo_chunk_t **out_chunk);

/**
 * @brief Create an object with default-initialized schema state if its class has one.
 *
 * @param builder Builder instance.
 * @param desc Object metadata descriptor.
 * @param out_state Optional output receiving the allocated state (or NULL if stateless).
 * @param out_state_size Optional output receiving state byte size (0 if stateless).
 * @return NMO_OK on success, or an error code on invalid args, duplicate ID, or OOM.
 */
NMO_API nmo_status_t nmo_document_builder_add_object(
    nmo_document_builder_t *builder,
    const nmo_document_build_object_desc_t *desc,
    void **out_state,
    size_t *out_state_size);

/**
 * @brief Create an object and deep-copy @p source_state into the document, remapping IDs.
 *
 * @param builder Builder instance.
 * @param desc Object metadata descriptor.
 * @param source_state Source schema state struct pointer.
 * @param source_state_size Byte size of @p source_state, or 0 for exact schema size.
 * @param id_map Optional reference-remapping callback (NULL keeps IDs unchanged).
 * @param id_map_user Opaque context pointer passed to @p id_map.
 * @param out_state Optional output receiving borrowed pointer to copied state.
 * @return NMO_OK on success, or an error code on validation, copy, or OOM failure.
 */
NMO_API nmo_status_t nmo_document_builder_add_object_copy(
    nmo_document_builder_t *builder,
    const nmo_document_build_object_desc_t *desc,
    const void *source_state,
    size_t source_state_size,
    nmo_object_id_map_fn id_map,
    void *id_map_user,
    void **out_state);

/** Merge the source object's unmodeled sections and tail into the projected
 * state after all object IDs and values are final. Map source file indices to
 * output indices (NULL for identity). Strict mode rejects ambiguous residue.
 * Source storage is borrowed only during this call. */
NMO_API nmo_status_t nmo_document_builder_preserve_object_residue(
    nmo_document_builder_t *builder, nmo_object_id_t id,
    const nmo_document_t *source, nmo_object_id_t source_id,
    const nmo_id_remap_t *source_to_file, bool strict);

/**
 * @brief Create a chunk-backed object by cloning and optionally remapping @p source_chunk.
 *
 * @param builder Builder instance.
 * @param desc Object metadata descriptor.
 * @param source_chunk Source chunk to clone and attach to the new object.
 * @param chunk_mode Whether references are self-contained or source-shifted.
 * @param chunk_remap Remap tables used when @p chunk_mode is SOURCE_SHIFTED.
 * @return NMO_OK on success, or an error code on invalid args or remap failure.
 */
NMO_API nmo_status_t nmo_document_builder_add_object_chunk(
    nmo_document_builder_t *builder,
    const nmo_document_build_object_desc_t *desc,
    const nmo_chunk_t *source_chunk,
    nmo_document_build_chunk_mode_t chunk_mode,
    const nmo_document_build_chunk_remap_t *chunk_remap);

/**
 * @brief Look up the mutable schema state pointer of an already-added object.
 *
 * Returns NULL if @p builder is invalid/finished, @p id is not present, or the
 * object was added with a stateless raw chunk rather than typed schema state.
 */
NMO_API void *nmo_document_builder_find_object_state(
    nmo_document_builder_t *builder,
    nmo_object_id_t id,
    nmo_class_id_t *out_class_id);

/**
 * @brief Serialize an object schema state struct into a memory-mode (non-file) chunk.
 *
 * Allocates a fresh chunk in the builder's document arena, serializes @p state using the
 * type registered for @p class_id in non-file mode with @p save_flags, and marks
 * @c NMO_CHUNK_OPTION_FILE_KEPT (with @c NMO_CHUNK_OPTION_FILE clear) so embedding the
 * chunk inside a file-mode parent (such as @c CKScene::object_descs[].initial_value)
 * preserves its memory-mode flag and tracked object IDs.
 *
 * @param builder    Builder instance.
 * @param class_id   Class ID selecting the schema serializer.
 * @param state      Non-NULL schema state matching @p class_id.
 * @param save_flags Memory-mode @c CK_STATESAVE_* mask.
 * @param out_chunk  Receives the arena-owned serialized chunk on success.
 * @return NMO_OK on success, or an error code on invalid args, missing schema, or error.
 */
NMO_API nmo_status_t nmo_document_builder_serialize_state_chunk(
    nmo_document_builder_t *builder,
    nmo_class_id_t class_id,
    const void *state,
    uint32_t save_flags,
    nmo_chunk_t **out_chunk);

/**
 * @brief Clone and optionally remap a source sub-chunk into the builder's document arena.
 *
 * Preserves memory-mode chunks via @c NMO_CHUNK_OPTION_FILE_KEPT so non-file sub-chunks
 * stay non-file when embedded into file-mode objects.
 *
 * @param builder            Builder instance.
 * @param source_chunk       Source chunk to clone.
 * @param chunk_mode         Self-contained vs source-shifted remap mode.
 * @param chunk_remap        Remap tables used when @p chunk_mode is SOURCE_SHIFTED.
 * @param out_chunk          Receives the arena-owned cloned chunk on success.
 * @param out_opaque_shifted Optional output set true if an opaque v4+ file-mode chunk shifted.
 * @return NMO_OK on success, or an error code on invalid args, OOM, or remap error.
 */
NMO_API nmo_status_t nmo_document_builder_clone_chunk(
    nmo_document_builder_t *builder,
    const nmo_chunk_t *source_chunk,
    nmo_document_build_chunk_mode_t chunk_mode,
    const nmo_document_build_chunk_remap_t *chunk_remap,
    nmo_chunk_t **out_chunk,
    bool *out_opaque_shifted);

/**
 * @brief Finalize metadata, indexes, and opaque-chunk checks, transferring the document out.
 *
 * @param builder Builder instance (cannot be reused after success).
 * @param out_document Receives the newly constructed caller-owned document.
 * @param out_stats Optional output receiving build summary metrics.
 * @return NMO_OK on success, or an error code (e.g. NMO_ERR_VALIDATION_FAILED on
 *         unremappable opaque chunks without NMO_DOCUMENT_BUILD_ALLOW_OPAQUE_CHUNK_SHIFT).
 */
NMO_API nmo_status_t nmo_document_builder_finish(
    nmo_document_builder_t *builder,
    nmo_document_t **out_document,
    nmo_document_build_stats_t *out_stats);

#ifdef __cplusplus
}
#endif

#endif /* NMO_DOCUMENT_BUILD_H */
