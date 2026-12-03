/**
 * @file kernel/lifecycle/export_internal.h
 * @brief Internal helpers shared between engine export, parameter projection,
 *        kernel sidecars, and authoritative manager emitters.
 */

#ifndef ENG_KERNEL_LIFECYCLE_EXPORT_INTERNAL_H
#define ENG_KERNEL_LIFECYCLE_EXPORT_INTERNAL_H

#include "../../engine_internal.h"
#include "document/nmo_document_build.h"

typedef struct nmo_parameter_state nmo_parameter_state_t;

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

/**
 * @brief Emit authoritative merged CKAttributeManager and CKMessageManager chunks.
 */
nmo_status_t eng_export_emit_authoritative_managers(
    const nmo_engine_t *engine,
    nmo_document_builder_t *builder);

#endif /* ENG_KERNEL_LIFECYCLE_EXPORT_INTERNAL_H */
