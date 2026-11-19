#include "CKAll.h"

#include "core/nmo_error.h"
#include "extension/nmo_extension_abi.h"
#include "format/nmo_manager.h"

#include <cstdlib>
#include <cstring>

/* Crossing the ABI boundary does not pass any libnmo objects into CK2. */
static CKContext *native_context;
static unsigned observed_frames;
static constexpr nmo_guid_t plugin_guid = NMO_GUID_INIT(0x2189357e, 0x9a5c40b1);

static bool saw_native_event(const char *event) {
    auto *messages = native_context->GetMessageManager();
    for (int i = 0; i < messages->GetMessageTypeCount(); i++) {
        const char *name = messages->GetMessageTypeName(i);
        if (name && std::strcmp(name, event) == 0) return true;
    }
    return false;
}

static int post_load(void *, const nmo_runtime_event_ctx_t *event, void *data) {
    if (event->event != NMO_RUNTIME_EVENT_POST_LOAD) return NMO_OK;
    if (native_context->Play() != CK_OK || native_context->Process() != CK_OK ||
        !saw_native_event("AuditPlugin.Frame")) return NMO_ERR_INVALID_STATE;
    ++*static_cast<unsigned *>(data);
    return NMO_OK;
}

static void shutdown(const nmo_extension_host_t *, void *) {
    if (native_context) CKCloseContext(native_context);
    native_context = nullptr;
    CKShutdown();
}

static nmo_status_t initialize(const nmo_extension_host_t *host, void *user) {
    auto *module_path = std::getenv("NMO_CK2_AUDIT_PLUGIN");
    if (!module_path || native_context || CKStartUp() != CK_OK) return NMO_ERR_INVALID_STATE;
    if (CKGetPluginManager()->RegisterPlugin(module_path) != CK_OK ||
        CKCreateContext(&native_context, nullptr, 0, 0) != CK_OK || !native_context ||
        !saw_native_event("AuditPlugin.Init")) {
        shutdown(host, user);
        return NMO_ERR_INVALID_STATE;
    }
    auto *level = static_cast<CKLevel *>(native_context->CreateObject(CKCID_LEVEL));
    if (!level) {
        shutdown(host, user);
        return NMO_ERR_INVALID_STATE;
    }
    native_context->SetCurrentLevel(level);
    observed_frames = 0;
    const nmo_extension_manager_desc_t manager = {
        .manager_id = 0x72323001u,
        .guid = NMO_GUID_INIT(0x72323001, 0x1ab307ba),
        .name = "CK2 ABI audit bridge",
        .category = NMO_PLUGIN_MANAGER_DLL,
        .on_event = post_load,
        .user_data = &observed_frames,
    };
    nmo_status_t status = host->register_managers(user, plugin_guid, &manager, 1);
    if (status != NMO_OK) shutdown(host, user);
    return status;
}

extern "C" nmo_status_t nmo_extension_query(const nmo_extension_plugin_t **plugins, size_t *count) {
    static const nmo_extension_plugin_t descriptor = {
        .abi_version = NMO_EXTENSION_ABI_VERSION,
        .struct_size = sizeof(nmo_extension_plugin_t),
        .guid = plugin_guid,
        .version = 1,
        .category = NMO_PLUGIN_MANAGER_DLL,
        .name = "CK2 ABI audit bridge",
        .init = initialize,
        .shutdown = shutdown,
    };
    *plugins = &descriptor;
    *count = 1;
    return NMO_OK;
}
