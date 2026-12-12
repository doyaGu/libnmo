/**
 * @file kernel/lifecycle/export_internal.h
 * @brief Internal helpers shared between engine export, parameter projection,
 *        kernel sidecars, and authoritative manager emitters.
 */

#ifndef ENG_KERNEL_LIFECYCLE_EXPORT_INTERNAL_H
#define ENG_KERNEL_LIFECYCLE_EXPORT_INTERNAL_H

#include "../../engine_internal.h"
#include "document/nmo_document_build.h"
#include "engine/nmo_engine_export.h"

typedef struct nmo_id_remap nmo_id_remap_t;
typedef struct nmo_parameter_state nmo_parameter_state_t;
typedef struct nmo_dataarray_state nmo_dataarray_state_t;

#define ENG_EXPORT_BEHAVIOR_SERIALIZED_RUNTIME_FLAGS                                      \
    ((uint32_t)(CKBEHAVIOR_ACTIVE | CKBEHAVIOR_EXECUTEDLASTFRAME |                        \
                CKBEHAVIOR_DEACTIVATENEXTFRAME | CKBEHAVIOR_RESETNEXTFRAME |              \
                CKBEHAVIOR_ACTIVATENEXTFRAME))

#define ENG_EXPORT_BEHAVIOR_INTERNAL_FLAGS                                                \
    ((uint32_t)(CKBEHAVIOR_PRIORITY | CKBEHAVIOR_COMPATIBLECLASSID |                      \
                CKBEHAVIOR_LAUNCHEDONCE | CKBEHAVIOR_RESERVED0))

#define ENG_EXPORT_BEHAVIOR_RUNTIME_FLAGS                                                 \
    ((uint32_t)(ENG_EXPORT_BEHAVIOR_SERIALIZED_RUNTIME_FLAGS | CKBEHAVIOR_LAUNCHEDONCE |  \
                CKBEHAVIOR_RESERVED0 | CKBEHAVIOR_WAITSFORMESSAGE))

/** Source metadata carried from Pass A/B into M3 graph projection. */
typedef struct eng_export_graph_source {
    nmo_object_id_t document_id;
    const eng_module_t *source_module;
    const nmo_object_t *source_obj;
    bool from_doc_state;
    bool module_identity_preserved;
    const nmo_id_remap_t *module_object_id_remap;
} eng_export_graph_source_t;

/** Read-only auxiliary index built in host memory for M3 graph projection. */
typedef struct eng_export_graph_ctx {
    const nmo_engine_t *engine;
    const eng_export_context_t *exp;
    eng_map_t link_map;
    nmo_arena_t *scratch;
    size_t unremappable_interface_chunks;
    bool keep_runtime_flags;
} eng_export_graph_ctx_t;

nmo_object_id_t eng_export_resolve_module_local_id(
    const nmo_engine_t *engine,
    const eng_module_t *mod,
    nmo_object_id_t local);

nmo_status_t eng_export_graph_init(
    const nmo_engine_t *engine,
    const eng_export_context_t *exp,
    bool keep_runtime_flags,
    eng_export_graph_ctx_t *out_ctx);

void eng_export_graph_dispose(eng_export_graph_ctx_t *gctx);

uint32_t eng_export_graph_adjust_object_flags(
    const nmo_engine_t *engine,
    const eng_map_t *engine_to_export,
    nmo_object_id_t engine_id,
    nmo_class_id_t class_id,
    uint32_t flags,
    bool keep_runtime_flags);

nmo_status_t eng_export_project_graph_object(
    eng_export_graph_ctx_t *gctx,
    nmo_object_id_t engine_id,
    nmo_class_id_t class_id,
    const eng_export_graph_source_t *source,
    void *exported_state);

/** Iterator visiting each non-world source document owner once. */
typedef struct eng_export_module_iter {
    const nmo_engine_t *engine;
    int32_t *seen_owners;
    size_t seen_count;
    size_t index;
} eng_export_module_iter_t;

bool eng_export_module_iter_init(
    const nmo_engine_t *engine,
    eng_export_module_iter_t *it);

const eng_module_t *eng_export_module_iter_next(
    eng_export_module_iter_t *it);

void eng_export_module_iter_dispose(
    eng_export_module_iter_t *it);

nmo_status_t eng_export_project_param_value(
    const nmo_engine_t *engine,
    nmo_object_id_t owner,
    nmo_guid_t type_guid,
    const nmo_type_descriptor_t *type_desc,
    const uint8_t *data,
    uint32_t size,
    bool is_existing_param,
    nmo_parameter_state_t *dst,
    const eng_export_context_t *ctx);

nmo_status_t eng_export_synthesize_value_parameter(
    const nmo_engine_t *engine,
    nmo_class_id_t class_id,
    const char *name,
    nmo_guid_t type_guid,
    const nmo_type_descriptor_t *type_desc,
    const uint8_t *data,
    uint32_t size,
    const eng_export_context_t *ctx,
    nmo_object_id_t *out_doc_id);

nmo_status_t eng_export_project_attribute_struct(
    const nmo_engine_t *engine,
    const eng_attribute_t *attr,
    const char *attr_name,
    const eng_export_context_t *ctx,
    nmo_object_id_t *io_param_doc_id);

void eng_export_project_uncached_manager_param(
    const nmo_engine_t *engine,
    nmo_object_id_t engine_id,
    nmo_parameter_state_t *pstate);

nmo_status_t eng_export_populate_dataarray(
    const nmo_engine_t *engine,
    const eng_array_t *arr,
    nmo_arena_t *arena,
    bool embed_param_chunks,
    nmo_dataarray_state_t *dst,
    const eng_export_context_t *ctx);

/**
 * @brief Project kernel runtime sidecars and live parameter values onto @p exported_state.
 *
 * Strictly read-only on @p engine: never mutates world components, entity pointer caches,
 * or source documents.
 */
nmo_status_t eng_export_project_kernel_sidecars(
    const nmo_engine_t *engine,
    nmo_object_id_t engine_id,
    nmo_class_id_t class_id,
    void *exported_state,
    const eng_export_context_t *ctx);

/** Remap tables translating one loaded source module into exported document space. */
typedef struct eng_export_module_remap {
    bool identity_preserved;
    nmo_id_remap_t *file_index_remap;
    nmo_id_remap_t *object_id_remap;
} eng_export_module_remap_t;

/** Read-only context for M4 live scene, level, and IC export projection. */
typedef struct eng_export_scene_ctx {
    const nmo_engine_t *engine;
    nmo_document_builder_t *builder;
    const eng_export_context_t *exp;
    const eng_export_module_remap_t *module_remaps;
    size_t module_count;
    const nmo_id_remap_t *engine_to_export_remap;
    nmo_arena_t *scratch;
    nmo_arena_t *level_src_arena;
    void *level_src_ics;
    size_t level_src_ic_count;
    eng_map_t level_src_ic_map;
    int32_t level_src_mod_index;
    bool level_src_loaded;
    size_t unremappable_ic_chunks;
} eng_export_scene_ctx_t;

nmo_status_t eng_export_scene_init(
    const nmo_engine_t *engine,
    nmo_document_builder_t *builder,
    const eng_export_context_t *exp,
    const eng_export_module_remap_t *module_remaps,
    size_t module_count,
    const nmo_id_remap_t *engine_to_export_remap,
    eng_export_scene_ctx_t *out_ctx);

void eng_export_scene_dispose(eng_export_scene_ctx_t *sctx);

nmo_status_t eng_export_project_scene_object(
    eng_export_scene_ctx_t *sctx,
    nmo_object_id_t engine_id,
    nmo_class_id_t class_id,
    int32_t module_index,
    void *exported_state);

/**
 * @brief Expand caller-provided include_ids via Virtools CK_DEPENDENCIES_SAVE rules.
 *
 * Strictly read-only on @p engine. Populates @p out_allowed (initialized with
 * engine->host_allocator) with every engine object ID permitted in the export.
 */
nmo_status_t eng_export_expand_include_set(
    const nmo_engine_t *engine,
    const nmo_engine_export_options_t *opts,
    eng_map_t *out_allowed);

/**
 * @brief Emit authoritative live attribute, message, and behavior manager chunks.
 */
nmo_status_t eng_export_emit_authoritative_managers(
    const nmo_engine_t *engine,
    nmo_document_builder_t *builder, bool has_level);

#endif /* ENG_KERNEL_LIFECYCLE_EXPORT_INTERNAL_H */
