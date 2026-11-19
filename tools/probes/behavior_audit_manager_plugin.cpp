#include "CKAll.h"

static const CKGUID manager_guid(0x722b0c51, 0x17a348fa);

class AuditManager : public CKBaseManager {
public:
    explicit AuditManager(CKContext *context)
        : CKBaseManager(context, manager_guid, const_cast<char *>("External Audit Manager")), context(context) {}

    CKDWORD GetValidFunctionsMask() override {
        return CKMANAGER_FUNC_OnCKInit | CKMANAGER_FUNC_OnCKEnd | CKMANAGER_FUNC_PreProcess;
    }
    CKERROR OnCKInit() override { record("AuditPlugin.Init"); return CK_OK; }
    CKERROR PreProcess() override { record("AuditPlugin.Frame"); return CK_OK; }
    CKERROR OnCKEnd() override { record("AuditPlugin.End"); return CK_OK; }

private:
    void record(const char *name) { context->GetMessageManager()->AddMessageType(const_cast<char *>(name)); }
    CKContext *context;
};

static CKERROR initialize(CKContext *context) {
    auto *manager = new AuditManager(context);
    return context->RegisterNewManager(manager);
}

static CKERROR shutdown(CKContext *context) {
    auto *manager = context->GetManagerByGuid(manager_guid);
    if (manager) {
        context->ActivateManager(manager, FALSE);
        delete manager;
    }
    return CK_OK;
}

PLUGIN_EXPORT int CKGetPluginInfoCount() { return 1; }

PLUGIN_EXPORT CKPluginInfo *CKGetPluginInfo(int index) {
    static CKPluginInfo info;
    if (index != 0) return nullptr;
    info.m_GUID = manager_guid;
    info.m_Type = CKPLUGIN_MANAGER_DLL;
    info.m_InitInstanceFct = initialize;
    info.m_ExitInstanceFct = shutdown;
    return &info;
}
