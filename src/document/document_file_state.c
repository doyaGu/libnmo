#include "document/nmo_document_file_state.h"

#include "../runtime/runtime_internal.h"

nmo_included_file_t *nmo_document_get_included_files(
    const nmo_document_t *document,
    uint32_t *out_count)
{
    const nmo_session_t *session = nmo_document_internal_session_const(document);
    return session != NULL ? nmo_session_get_included_files(session, out_count) : NULL;
}
