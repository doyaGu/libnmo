#ifndef NMO_RUNTIME_WORKSPACE_H
#define NMO_RUNTIME_WORKSPACE_H

#include "runtime/nmo_document.h"
#include "nmo_types.h"
#include "core/nmo_error.h"
#include "object/nmo_edit_flags.h"
#include "runtime/nmo_document_edit.h"

#include <stddef.h>

#define NMO_WORKSPACE_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_WORKSPACE_LIFECYCLE_API_TIER NMO_API_TIER_STABLE_CONSUMER

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nmo_context nmo_context_t;
typedef struct nmo_workspace nmo_workspace_t;

NMO_API nmo_status_t nmo_workspace_create(
    nmo_context_t *ctx,
    nmo_document_t *document,
    nmo_workspace_t **out_workspace);

NMO_API void nmo_workspace_destroy(nmo_workspace_t *workspace);
NMO_API nmo_document_t *nmo_workspace_get_document(const nmo_workspace_t *workspace);

#ifdef __cplusplus
}
#endif

#endif /* NMO_RUNTIME_WORKSPACE_H */
