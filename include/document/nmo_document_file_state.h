#ifndef NMO_DOCUMENT_FILE_STATE_H
#define NMO_DOCUMENT_FILE_STATE_H

#include "document/nmo_document_load.h"
#include "runtime/nmo_document.h"
#include "core/nmo_arena_array.h"
#include "core/nmo_error.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NMO_DOCUMENT_FILE_STATE_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_SINGLE_TIER
#define NMO_DOCUMENT_FILE_STATE_API_TIER NMO_API_TIER_ADVANCED_C

NMO_API nmo_included_file_t *nmo_document_get_included_files(
    const nmo_document_t *document,
    uint32_t *out_count);

NMO_API nmo_status_t nmo_document_set_file_info(
    nmo_document_t *document,
    const nmo_file_info_t *info);

NMO_API nmo_status_t nmo_document_add_included_file(
    nmo_document_t *document,
    const char *name,
    const void *data,
    uint32_t size);

NMO_API nmo_status_t nmo_document_add_included_file_ex(
    nmo_document_t *document,
    const char *name,
    const void *data,
    uint32_t size,
    const nmo_included_file_metadata_t *meta);

NMO_API nmo_status_t nmo_document_set_included_file_owners(
    nmo_document_t *document,
    uint32_t index,
    const nmo_object_id_t *owner_ids,
    uint32_t owner_count);

NMO_API nmo_status_t nmo_document_replace_included_file(
    nmo_document_t *document,
    uint32_t index,
    const void *new_data,
    uint32_t new_size);

NMO_API nmo_status_t nmo_document_remove_included_file(
    nmo_document_t *document,
    uint32_t index);

#ifdef __cplusplus
}
#endif

#endif /* NMO_DOCUMENT_FILE_STATE_H */
