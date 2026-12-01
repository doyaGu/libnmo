/**
 * @file document_load.c
 * @brief Loading a document and reading what the load recorded; the load
 *        pipeline is load_file.c
 */

#include "document/nmo_document_load.h"
#include "document_internal.h"
#include "core/nmo_error.h"
#include <string.h>

nmo_status_t nmo_document_load_file_ex(
    nmo_context_t *ctx,
    const char *path,
    const nmo_load_options_t *options,
    const nmo_document_desc_t *desc,
    nmo_document_t **out_document)
{
    nmo_document_t *document = NULL;
    nmo_status_t status = NMO_OK;

    if (ctx == NULL || path == NULL || out_document == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    *out_document = NULL;

    document = nmo_document_create(ctx, desc);
    if (document == NULL) {
        return NMO_ERR_NOMEM;
    }

    status = nmo_document_internal_load_file(document, path, options, NULL);
    if (status != NMO_OK) {
        nmo_document_release(document);
        return status;
    }

    *out_document = document;
    return NMO_OK;
}

nmo_status_t nmo_document_load_file(
    nmo_context_t *ctx,
    const char *path,
    const nmo_load_options_t *options,
    nmo_document_t **out_document)
{
    return nmo_document_load_file_ex(ctx, path, options, NULL, out_document);
}

nmo_status_t nmo_document_load_memory_ex(
    nmo_context_t *ctx,
    const void *data,
    size_t size,
    const nmo_load_options_t *options,
    const nmo_document_desc_t *desc,
    nmo_document_t **out_document)
{
    nmo_document_t *document = NULL;
    nmo_status_t status = NMO_OK;

    if (out_document == NULL || ctx == NULL || (data == NULL && size > 0u)) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    *out_document = NULL;

    document = nmo_document_create(ctx, desc);
    if (document == NULL) {
        return NMO_ERR_NOMEM;
    }

    status = nmo_load_memory(document, data, size, options);
    if (status != NMO_OK) {
        nmo_document_release(document);
        return status;
    }

    *out_document = document;
    return NMO_OK;
}

nmo_status_t nmo_document_load_memory(
    nmo_context_t *ctx,
    const void *data,
    size_t size,
    const nmo_load_options_t *options,
    nmo_document_t **out_document)
{
    return nmo_document_load_memory_ex(ctx, data, size, options, NULL, out_document);
}

