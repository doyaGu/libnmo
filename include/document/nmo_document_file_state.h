#ifndef NMO_DOCUMENT_FILE_STATE_H
#define NMO_DOCUMENT_FILE_STATE_H

#include "document/nmo_document_load.h"
#include "document/nmo_document.h"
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

/* Changing the file info or the included files is an edit: see the
 * nmo_document_edit_*_file* functions in runtime/nmo_document_edit.h. */

#ifdef __cplusplus
}
#endif

#endif /* NMO_DOCUMENT_FILE_STATE_H */
