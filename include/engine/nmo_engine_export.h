/**
 * @file nmo_engine_export.h
 * @brief Export live engine state to standalone documents or Virtools files.
 */

#ifndef NMO_ENGINE_EXPORT_H
#define NMO_ENGINE_EXPORT_H

#include "engine/nmo_engine.h"

#define NMO_ENGINE_EXPORT_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_ENGINE_EXPORT_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nmo_document_desc nmo_document_desc_t;
typedef struct nmo_save_options nmo_save_options_t;

/** Flags controlling engine-to-document export and save semantics. */
typedef enum nmo_engine_export_flags {
    NMO_ENGINE_EXPORT_DEFAULT = 0,
    /** Include dynamic runtime objects (CK_OBJECTCREATION_DYNAMIC). By default they
     *  are excluded, matching CKFile::Save. */
    NMO_ENGINE_EXPORT_INCLUDE_DYNAMIC = 1u << 0,
    /** Preserve transient execution flags (activation/deletion/update bits) instead of
     *  stripping them as CKFile::Save does. */
    NMO_ENGINE_EXPORT_INCLUDE_RUNTIME_FLAGS = 1u << 1,
    /** Skip unmodeled objects whose source chunks were discarded instead of failing
     *  with NMO_ERR_INVALID_STATE. */
    NMO_ENGINE_EXPORT_SKIP_UNMODELED = 1u << 2,
    /** Allow export even when an opaque v4+ file-mode raw chunk could not preserve
     *  source object indices. */
    NMO_ENGINE_EXPORT_ALLOW_OPAQUE_CHUNK_SHIFT = 1u << 3,
    /** Snapshot mode: bypass PRE_SAVE/PRESAVE/POSTSAVE/SAVE_DATA/POST_SAVE lifecycle
     *  hooks and allow exporting unstarted or failed engines. */
    NMO_ENGINE_EXPORT_NO_SAVE_HOOKS = 1u << 4
} nmo_engine_export_flags_t;

/** Mapping entry between an engine runtime object ID and its exported document ID. */
typedef struct nmo_engine_export_id_entry {
    nmo_object_id_t engine_id;
    nmo_object_id_t document_id;
    nmo_class_id_t class_id;
} nmo_engine_export_id_entry_t;

/**
 * Observer invoked after export ID assignment locks, before manager SAVE_DATA and
 * serialization. Must not mutate or reenter the engine. Returning non-NMO_OK aborts.
 */
typedef nmo_status_t (*nmo_engine_export_id_map_fn)(
    void *user_data,
    const nmo_engine_export_id_entry_t *entries,
    size_t count);

/** Dependency expansion mode for subset exports (include_ids / include_count). */
typedef enum nmo_engine_export_dependency_mode {
    /** Virtools CK_DEPENDENCIES_SAVE default class dependency masks. */
    NMO_ENGINE_EXPORT_DEPS_DEFAULT = 0,
    /** No transitive dependency expansion: export only the requested include_ids. */
    NMO_ENGINE_EXPORT_DEPS_NONE = 1,
    /** Expand all modeled class dependencies transitively (0xFFFF per class). */
    NMO_ENGINE_EXPORT_DEPS_FULL = 2,
    /** Apply explicit per-class dependency mask overrides (optionally starting
     *  from CK_DEPENDENCIES_SAVE defaults when start_from_defaults is true). */
    NMO_ENGINE_EXPORT_DEPS_CUSTOM = 3
} nmo_engine_export_dependency_mode_t;

/** Per-class Virtools dependency bitmask override for CK_DEPENDENCIES_SAVE. */
typedef struct nmo_engine_export_class_dep {
    nmo_class_id_t class_id;
    uint32_t mask;
} nmo_engine_export_class_dep_t;

/** Dependency closure configuration applied when include_ids is specified. */
typedef struct nmo_engine_export_dependencies {
    nmo_engine_export_dependency_mode_t mode;
    /** In CUSTOM mode, start from CK_DEPENDENCIES_SAVE defaults before applying
     *  overrides; when false, all unspecified classes start with mask 0. */
    bool start_from_defaults;
    const nmo_engine_export_class_dep_t *overrides;
    size_t override_count;
} nmo_engine_export_dependencies_t;

/** Options for nmo_engine_export_document() and nmo_engine_save_file(). */
typedef struct nmo_engine_export_options {
    size_t struct_size;
    uint32_t flags;
    const nmo_document_desc_t *document_desc;
    nmo_engine_export_id_map_fn on_id_map;
    void *on_id_map_user_data;
    /** Optional subset of engine object IDs to export. When NULL and
     *  include_count == 0, all exportable engine objects are exported. When
     *  non-NULL and include_count == 0, an empty document (0 objects) is exported. */
    const nmo_object_id_t *include_ids;
    size_t include_count;
    /** Optional CKDependencies closure policy applied when include_ids is set.
     *  NULL uses NMO_ENGINE_EXPORT_DEPS_DEFAULT (Virtools CK_DEPENDENCIES_SAVE). */
    const nmo_engine_export_dependencies_t *dependencies;
} nmo_engine_export_options_t;

/** Summary metrics produced by engine export and save calls. */
typedef struct nmo_engine_export_stats {
    size_t exported_objects;
    size_t state_objects;
    size_t raw_chunk_objects;
    size_t skipped_dynamic;
    size_t skipped_unmodeled;
    size_t unremappable_raw_chunks;
    size_t manager_chunks;
    size_t plugin_deps;
    size_t included_files;
    nmo_object_id_t first_skipped_id;
    nmo_class_id_t first_skipped_class_id;
} nmo_engine_export_stats_t;

/**
 * @brief Return default export options with struct_size initialized.
 *
 * @return Value-initialized options structure with @c struct_size set.
 */
NMO_API nmo_engine_export_options_t nmo_engine_export_options_default(void);

/**
 * @brief Export the engine's live state into a fresh standalone document owned by caller.
 *
 * Source documents loaded into the engine are never mutated.
 *
 * @param engine Engine instance to export from.
 * @param options Optional export configuration (NULL uses defaults).
 * @param out_document Receives the newly built caller-owned document on success.
 * @param out_stats Optional output receiving export summary metrics.
 * @return NMO_OK on success, or an error code on invalid state/arguments or OOM.
 */
NMO_API nmo_status_t nmo_engine_export_document(
    nmo_engine_t *engine,
    const nmo_engine_export_options_t *options,
    nmo_document_t **out_document,
    nmo_engine_export_stats_t *out_stats);

/**
 * @brief Export the engine's live state to a standalone document and serialize it to @p path.
 *
 * @param engine Engine instance to export and save.
 * @param path Destination `.nmo` / `.cmo` file path.
 * @param export_options Optional export configuration (NULL uses defaults).
 * @param save_options Optional serializer options passed to nmo_document_save_file().
 * @param out_stats Optional output receiving export summary metrics.
 * @return NMO_OK on success, or an error code on invalid state, export failure, or I/O error.
 */
NMO_API nmo_status_t nmo_engine_save_file(
    nmo_engine_t *engine,
    const char *path,
    const nmo_engine_export_options_t *export_options,
    const nmo_save_options_t *save_options,
    nmo_engine_export_stats_t *out_stats);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_EXPORT_H */
