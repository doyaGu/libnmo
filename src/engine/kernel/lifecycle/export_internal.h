/**
 * @file kernel/lifecycle/export_internal.h
 * @brief Internal helpers shared between engine export and kernel sidecar projection.
 */

#ifndef ENG_KERNEL_LIFECYCLE_EXPORT_INTERNAL_H
#define ENG_KERNEL_LIFECYCLE_EXPORT_INTERNAL_H

#include "../../engine_internal.h"
#include "document/nmo_document_build.h"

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
