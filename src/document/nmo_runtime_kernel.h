#ifndef NMO_DOCUMENT_RUNTIME_KERNEL_H
#define NMO_DOCUMENT_RUNTIME_KERNEL_H

#include "document/nmo_document.h"
#include "document/nmo_document.h"
#include "nmo_types.h"
#include "core/nmo_error.h"
#include "core/nmo_guid.h"
#include "document/nmo_object_state_copy.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nmo_load_options nmo_load_options_t;
typedef struct nmo_save_options nmo_save_options_t;
typedef struct nmo_object_repository nmo_object_repository_t;
typedef struct nmo_object nmo_object_t;
typedef struct nmo_type_runtime nmo_type_runtime_t;
typedef struct nmo_type_descriptor nmo_type_descriptor_t;
typedef struct nmo_id_remap nmo_id_remap_t;
typedef struct nmo_arena nmo_arena_t;

/*
 * Runtime kernel request/ops shaping is kept public for advanced C callers,
 * but it is not the default binding-facing contract.
 */

/**
 * @brief Runtime operation callbacks (set by app layer, called by runtime kernel)
 *
 * These callbacks decouple the document's runtime kernel from
 * app-layer load/save functions and behavior-layer index building.
 */
typedef struct nmo_runtime_ops {
    nmo_status_t (*load_file)(nmo_document_t *document, const char *path,
                              const nmo_load_options_t *opts);
    nmo_status_t (*save_file)(nmo_document_t *document, const char *path,
                              const nmo_save_options_t *opts);
    void (*post_load)(nmo_document_t *document); /**< Called after remap (e.g., build behavior index) */
} nmo_runtime_ops_t;

typedef enum nmo_runtime_op_kind {
    NMO_RUNTIME_OP_LOAD = 0,
    NMO_RUNTIME_OP_SAVE,
    NMO_RUNTIME_OP_CREATE,
    NMO_RUNTIME_OP_COPY,
    NMO_RUNTIME_OP_DELETE
} nmo_runtime_op_kind_t;


typedef struct nmo_runtime_request {
    nmo_runtime_op_kind_t kind;
    uint32_t flags;
    union {
        struct {
            const char *path;
            const nmo_load_options_t *options;
        } load;
        struct {
            const char *path;
            const nmo_save_options_t *options;
        } save;
        struct {
            nmo_class_id_t class_id;
            const char *name;
            nmo_guid_t type_guid;
            nmo_object_id_t *out_created_id;
        } create;
        struct {
            const nmo_object_id_t *ids;
            size_t count;
            /* Optional, `count` entries: each copy's ID in request order, 0 for a
               source that was not found (only without NMO_RUNTIME_REQUEST_STRICT).
               Written only when the copy succeeds. */
            nmo_object_id_t *out_ids;
        } copy;
        struct {
            const nmo_object_id_t *ids;
            size_t count;
            /* Deferred requests in one atomic edit, in submission order. */
            struct nmo_runtime_request *next;
        } destroy;
    } payload;
} nmo_runtime_request_t;

typedef struct nmo_runtime_report {
    nmo_status_t status;
    size_t affected_objects;
    size_t created_objects;
    size_t copied_objects;
    size_t deleted_objects;
    uint32_t manager_event_errors;
    uint32_t object_hook_errors;
} nmo_runtime_report_t;

/**
 * @brief Execute an advanced runtime-kernel request against the document.
 *
 * Ordinary consumers should prefer owner-led document APIs.
 * This header keeps advanced runtime-kernel entry points and document-shaped
 * workflow wrappers for low-level callers.
 */
NMO_API nmo_status_t nmo_document_internal_execute_runtime_request(
    nmo_document_t *document,
    const nmo_runtime_request_t *request,
    nmo_runtime_report_t *out_report);

/**
 * @brief Install runtime operation callbacks for the document.
 *
 * Advanced setup API used by the app/load-save orchestration layer.
 */
NMO_API void nmo_document_internal_set_runtime_ops(
    nmo_document_t *document,
    const nmo_runtime_ops_t *ops);

/**
 * @brief Get the runtime operation callbacks installed on the document.
 * @ownership borrowed
 */
NMO_API const nmo_runtime_ops_t *nmo_document_internal_runtime_ops(
    const nmo_document_t *document);

NMO_API nmo_status_t nmo_runtime_kernel_execute(
    nmo_document_t *document,
    const nmo_runtime_request_t *request,
    nmo_runtime_report_t *out_report);

/* Load-specific finalization used by parser once deserialize is complete. */
NMO_API nmo_status_t nmo_runtime_kernel_finalize_load(
    nmo_document_t *document,
    const nmo_runtime_request_t *request,
    nmo_runtime_report_t *out_report);

NMO_API nmo_status_t nmo_runtime_execute_delete(
    nmo_document_t *document,
    const nmo_runtime_request_t *request,
    nmo_runtime_report_t *report);
NMO_API nmo_status_t nmo_runtime_preview_delete(
    nmo_object_repository_t *repo,
    const nmo_type_runtime_t *type_rt,
    nmo_arena_t *arena,
    const nmo_object_id_t *object_ids,
    size_t object_count,
    uint32_t flags,
    nmo_object_id_t **out_ids,
    size_t *out_count);
NMO_API nmo_status_t nmo_runtime_remap_copy_refs(
    const nmo_type_runtime_t *type_rt,
    const nmo_type_descriptor_t *type,
    void *instance,
    const nmo_id_remap_t *remap);
/* Each layer of `type` created in `state` (zeroed, the type's full state), the base first, with
   `context` and `storage` for what a layer allocates; on failure the layers made are destroyed
   again: a new object's default state, as a document's create makes it */
NMO_API nmo_status_t nmo_runtime_create_state(const nmo_type_registry_t *types,
                                              const nmo_type_descriptor_t *type, void *state,
                                              void *context, const nmo_allocator_t *storage);
void nmo_runtime_destroy_state(const nmo_type_registry_t *types,
                               const nmo_type_descriptor_t *type,
                               void *state,
                               void *context);
/* Map every reference of `instance` (a `type` state, its ancestors included) through `map`,
   which is called for every stored ID and maps each one, 0 included */
NMO_API nmo_status_t nmo_runtime_map_refs(
    const nmo_type_descriptor_t *type,
    void *instance,
    nmo_object_id_map_fn map,
    void *user);
/* nmo_runtime_map_refs, but a parameter's sub-chunk is left alone, and `mismatched` is told
   of each reference held where its class is not expected: those keep their index unmapped */
nmo_status_t nmo_runtime_map_refs_but_subchunks(
    const nmo_type_descriptor_t *type,
    void *instance,
    nmo_object_id_map_fn map,
    void (*mismatched)(void *user, nmo_object_id_t id),
    void *user);
/* Whether a state of `type` refers to any of the `count` objects of `from`;
   the state is left as it is */
nmo_status_t nmo_runtime_refs_hold(
    const nmo_type_descriptor_t *type,
    void *instance,
    const nmo_object_id_t *from,
    size_t count,
    bool *out_holds);
/* Point every reference to from[i] in a state of `type` at to[i]. Only a
   parameter sub-chunk that refers to one is rewritten. NMO_ERR_VALIDATION_FAILED
   when one is held where its class is not expected: such a reference keeps the
   index it was read with. */
nmo_status_t nmo_runtime_redirect_refs(
    const nmo_type_descriptor_t *type,
    void *instance,
    const nmo_object_id_t *from,
    const nmo_object_id_t *to,
    size_t count);
void nmo_runtime_clear_chunk_file_contexts(
    const nmo_type_descriptor_t *type,
    void *instance);
NMO_API nmo_status_t nmo_runtime_remap_all_refs(
    nmo_object_repository_t *repo,
    const nmo_type_runtime_t *type_rt,
    uint32_t request_flags);
NMO_API nmo_status_t nmo_runtime_normalize_invalid_refs(
    nmo_object_repository_t *repo,
    const nmo_type_runtime_t *type_rt,
    size_t *out_change_count);
NMO_API nmo_status_t nmo_runtime_normalize_object_invalid_refs(
    nmo_object_repository_t *repo,
    const nmo_type_runtime_t *type_rt,
    nmo_object_t *object,
    size_t *out_change_count);

#ifdef __cplusplus
}
#endif

#endif /* NMO_DOCUMENT_RUNTIME_KERNEL_H */
