#include "extension/nmo_extension_registry.h"
#include "format/nmo_manager.h"
#include "format/nmo_manager_registry.h"
#include "object/nmo_context.h"
#include "../../src/document/nmo_runtime_kernel.h"
#include "../../src/document/document_internal.h"

#include <stdio.h>

static int run(nmo_context_t *context, nmo_document_t *document, const char *native, const char *bridge)
{
    nmo_extension_registry_t *extensions = nmo_context_get_extension_registry(context);
    nmo_manager_registry_t *managers = nmo_context_get_manager_registry(context);
    nmo_guid_t plugin = NMO_GUID(0x2189357e, 0x9a5c40b1);
    if (nmo_extension_registry_load_library(extensions, native, NULL) != NMO_ERR_NOT_FOUND) {
        fputs("Unexpected direct CK2 plugin result\n", stderr);
        return 1;
    }
    if (nmo_extension_registry_load_library(extensions, bridge, NULL) != NMO_OK) {
        fputs("Could not initialize the dual ABI bridge\n", stderr);
        return 1;
    }
    const uint32_t bridge_id = 0x72323001u;
    const nmo_manager_t *manager = nmo_manager_registry_get(managers, bridge_id);
    const unsigned *frames = manager != NULL ? manager->user_data : NULL;
    nmo_runtime_report_t report;
    nmo_runtime_request_t request = {.kind = NMO_RUNTIME_OP_LOAD};
    if (frames == NULL || *frames != 0 || nmo_runtime_kernel_finalize_load(document, &request, &report) != NMO_OK ||
        report.manager_event_errors != 0 || *frames != 1) {
        fputs("The libnmo post-load event did not execute the CK2 plugin's frame callback\n", stderr);
        return 1;
    }
    if (nmo_extension_registry_unload_by_guid(extensions, plugin) != NMO_OK ||
        nmo_manager_registry_contains(managers, bridge_id)) {
        fputs("Bridge manager survived unload\n", stderr);
        return 1;
    }
    puts("PASS libnmo post-load event executed a plugin in a separate native CK2 context");
    return 0;
}

int main(int argc, char **argv)
{
    if (argc != 3) return 2;
    nmo_context_t *context = nmo_context_create(NULL);
    if (context == NULL) return 1;
    nmo_document_t *document = nmo_document_create(context, NULL);
    int status = document != NULL ? run(context, document, argv[1], argv[2]) : 1;
    if (document != NULL) nmo_document_release(document);
    nmo_context_release(context);
    return status;
}
