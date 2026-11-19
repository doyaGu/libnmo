#include "CKAll.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

static const CKGUID manager_guid(0x722b0c51, 0x17a348fa);

class AuditManager : public CKBaseManager {
public:
    explicit AuditManager(CKContext *context)
        : CKBaseManager(context, manager_guid, const_cast<char *>("External Audit Manager")), context(context) {}

    CKDWORD GetValidFunctionsMask() override {
        return CKMANAGER_FUNC_OnCKInit | CKMANAGER_FUNC_OnCKEnd | CKMANAGER_FUNC_PreProcess;
    }
    CKERROR OnCKInit() override {
        record("AuditPlugin.Init");
        if (std::getenv("NMO_CK2_PROBE_FAIL_INIT")) throw std::bad_alloc();
        return CK_OK;
    }
    CKERROR PreProcess() override {
        record("AuditPlugin.Frame");
        if (std::getenv("NMO_CK2_PROBE_FAIL_FRAME")) throw std::bad_alloc();
        if (std::getenv("NMO_CK2_PROBE_UPDATE_ARRAY")) {
            auto *array = static_cast<CKDataArray *>(context->GetObjectByNameAndClass(
                const_cast<char *>("Bridge Values"), CKCID_DATAARRAY));
            if (!array) return CKERR_INVALIDPARAMETER;
            int32_t integer;
            float real;
            if (array->GetElementValue(0, 0, &integer) && array->GetElementValue(0, 1, &real)) {
                integer += 3;
                real *= 2.0f;
                array->SetElementValue(0, 0, &integer);
                array->SetElementValue(0, 1, &real);
                if (std::getenv("NMO_CK2_PROBE_REMOVE_COLUMN")) array->RemoveColumn(1);
            }
        }
        return CK_OK;
    }
    CKERROR OnCKEnd() override { record("AuditPlugin.End"); return CK_OK; }

private:
    void record(const char *name) {
        context->GetMessageManager()->AddMessageType(const_cast<char *>(name));
        const char *path = std::getenv("NMO_CK2_PROBE_TRACE");
        if (!path) return;
        if (std::FILE *trace = std::fopen(path, "a")) {
            auto *level = context->GetCurrentLevel();
            if (level && std::strcmp(name, "AuditPlugin.Frame") == 0) {
                std::fprintf(trace, "%s %s\n", name, level->GetName());
            } else {
                std::fprintf(trace, "%s\n", name);
            }
            std::fclose(trace);
        }
    }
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

PLUGIN_EXPORT int CK2AuditDirectBehavior(const CKBehaviorContext &) { return 73; }

PLUGIN_EXPORT CKPluginInfo *CKGetPluginInfo(int index) {
    static CKPluginInfo info;
    if (index != 0) return nullptr;
    info.m_GUID = manager_guid;
    info.m_Type = CKPLUGIN_MANAGER_DLL;
    info.m_InitInstanceFct = initialize;
    info.m_ExitInstanceFct = shutdown;
    return &info;
}
