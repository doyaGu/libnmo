#include "CKAll.h"
#include "core/nmo_shared_library.h"
#include "document/nmo_document_load.h"
#include "engine/nmo_engine.h"
#include "extension/nmo_ck2_bridge.h"
#include "object/nmo_context.h"
#include "runtime/nmo_workspace.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>

static void require(bool value, const char *message) {
    if (!value) throw std::runtime_error(message);
}

static void save_scene(std::string path) {
    CKContext *context = nullptr;
    require(CKCreateContext(&context, nullptr, 0, 0) == CK_OK, "native fixture context");
    auto *level = static_cast<CKLevel *>(context->CreateObject(CKCID_LEVEL, const_cast<char *>("Bridge Fixture")));
    require(level != nullptr, "native fixture level");
    auto *values = static_cast<CKDataArray *>(
        context->CreateObject(CKCID_DATAARRAY, const_cast<char *>("Bridge Values")));
    require(values != nullptr, "native fixture Data Array");
    values->InsertColumn(-1, CKARRAYTYPE_INT, const_cast<char *>("Count"));
    values->InsertColumn(-1, CKARRAYTYPE_FLOAT, const_cast<char *>("Scale"));
    values->InsertColumn(-1, CKARRAYTYPE_STRING, const_cast<char *>("Label"));
    values->AddRow();
    context->SetCurrentLevel(level);
    {
        CKFile writer(context);
        require(writer.StartSave(path.data()) == CK_OK, "open fixture file");
        writer.SaveObject(level);
        writer.SaveObject(values);
        require(writer.EndSave() == CK_OK, "save fixture file");
    }
    require(CKCloseContext(context) == CK_OK, "close native fixture context");
}

static void exchange_arrays(nmo_ck2_bridge_t *bridge, const char *path) {
    std::unique_ptr<nmo_context_t, decltype(&nmo_context_release)> context(nmo_context_create(nullptr), nmo_context_release);
    require(context != nullptr, "libnmo context");
    nmo_document_t *loaded = nullptr;
    require(nmo_document_load_file(context.get(), path, nullptr, NULL, &loaded) == NMO_OK, "libnmo opens native fixture");
    std::unique_ptr<nmo_document_t, decltype(&nmo_document_release)> document(loaded, nmo_document_release);
    nmo_workspace_t *created = nullptr;
    require(nmo_workspace_create(context.get(), document.get(), &created) == NMO_OK, "libnmo workspace");
    std::unique_ptr<nmo_workspace_t, decltype(&nmo_workspace_destroy)> workspace(created, nmo_workspace_destroy);
    nmo_engine_t *built = nullptr;
    require(nmo_engine_create(nmo_workspace_get_document(workspace.get()), nullptr, &built) == NMO_OK, "libnmo engine");
    std::unique_ptr<nmo_engine_t, decltype(&nmo_engine_destroy)> engine(built, nmo_engine_destroy);
    require(nmo_engine_start(engine.get(), NMO_ENGINE_START_NONE) == NMO_OK, "start libnmo engine");
    auto id = nmo_engine_object_named(engine.get(), "Bridge Values", CKCID_DATAARRAY);
    require(id != 0, "locate the runtime Data Array by engine ID");

    nmo_engine_cell_t integer{}, real{};
    integer.type = CKARRAYTYPE_INT;
    integer.value = static_cast<uint32_t>(-17);
    real.type = CKARRAYTYPE_FLOAT;
    const float input = 1.25f;
    std::memcpy(&real.value, &input, sizeof(input));
    require(nmo_engine_array_set_cell(engine.get(), id, 0, 0, &integer) == NMO_OK &&
            nmo_engine_array_set_cell(engine.get(), id, 0, 1, &real) == NMO_OK, "seed live engine cells");
    const nmo_ck2_array_cell_t bindings[] = {{id, "Bridge Values", 0, 0}, {id, "Bridge Values", 0, 1}};
    const nmo_ck2_array_cell_t unsupported[] = {bindings[0], {id, "Bridge Values", 0, 2}};
    require(nmo_ck2_bridge_step_arrays(bridge, engine.get(), unsupported, 2) == NMO_ERR_NOT_SUPPORTED,
            "unsupported second cell rejects the exchange");
    const nmo_ck2_array_cell_t missing[] = {bindings[0], {id, "Missing", 0, 1}};
    require(nmo_ck2_bridge_step_arrays(bridge, engine.get(), missing, 2) == NMO_ERR_NOT_FOUND, "reject missing native object");
    require(setenv("NMO_CK2_PROBE_UPDATE_ARRAY", "1", 1) == 0, "arm the native Data Array callback");
    nmo_status_t exchanged = nmo_ck2_bridge_step_arrays(bridge, engine.get(), bindings, 2);
    unsetenv("NMO_CK2_PROBE_UPDATE_ARRAY");
    require(exchanged == NMO_OK, "exchange data across the engine and native plugin");

    auto require_values = [&] {
        require(nmo_engine_array_get_cell(engine.get(), id, 0, 0, &integer) == NMO_OK &&
                integer.value == static_cast<uint32_t>(-14), "native integer written to live engine cell");
        require(nmo_engine_array_get_cell(engine.get(), id, 0, 1, &real) == NMO_OK, "read live engine float");
        float output;
        std::memcpy(&output, &real.value, sizeof(output));
        require(output == 2.5f, "native float written to live engine cell");
    };
    require_values();
    require(setenv("NMO_CK2_PROBE_UPDATE_ARRAY", "1", 1) == 0 &&
            setenv("NMO_CK2_PROBE_REMOVE_COLUMN", "1", 1) == 0, "arm a native schema change");
    nmo_status_t removed = nmo_ck2_bridge_step_arrays(bridge, engine.get(), bindings, 2);
    unsetenv("NMO_CK2_PROBE_UPDATE_ARRAY");
    unsetenv("NMO_CK2_PROBE_REMOVE_COLUMN");
    require(removed == NMO_ERR_INVALID_STATE, "reject outputs after a native column shifts");
    require_values();
    nmo_engine_destroy_object(engine.get(), id);
    require(nmo_ck2_bridge_step_arrays(bridge, engine.get(), bindings, 1) == NMO_ERR_NOT_FOUND,
            "a destroyed engine object cannot exchange a retained cell");
}

struct DirectBehavior : CKBehavior {
    static CKBEHAVIORCALLBACKFCT callback(const CKBehavior &behavior) {
        const auto member = &DirectBehavior::m_BlockData;
        return (behavior.*member)->m_Callback;
    }

    static void enable_callback(CKBehavior &behavior) {
        const auto member = &DirectBehavior::m_BlockData;
        (behavior.*member)->m_CallbackMask = CKCB_BEHAVIORRESET;
    }
};

static int host_callback(const CKBehaviorContext &) { return 91; }

static void unload_direct_callbacks(nmo_ck2_bridge_t *bridge, const char *plugin, bool through_bridge) {
    nmo_shared_library_t *library = nullptr;
    require(nmo_shared_library_open(nullptr, plugin, &library) == NMO_OK, "open direct binding image");
    void *entry = nullptr;
    require(nmo_shared_library_get_symbol(library, "CK2AuditDirectBehavior", &entry) == NMO_OK,
            "lookup native behavior entry");
    auto direct = reinterpret_cast<CKBEHAVIORFCT>(entry);

    auto *context = GetCKContext(0);
    require(context != nullptr, "native context is live");
    auto *external = static_cast<CKBehavior *>(context->CreateObject(CKCID_BEHAVIOR));
    auto *host = static_cast<CKBehavior *>(context->CreateObject(CKCID_BEHAVIOR));
    require(external != nullptr && host != nullptr, "allocate test behaviors");
    external->UseFunction();
    external->SetFunction(direct);
    external->SetCallbackFunction(direct);
    DirectBehavior::enable_callback(*external);
    host->UseFunction();
    host->SetFunction(host_callback);
    host->SetCallbackFunction(host_callback);
    DirectBehavior::enable_callback(*host);
    require(external->GetFunction() == direct && external->CallCallbackFunction(CKM_BEHAVIORRESET) == 73,
            "invoke a direct native binding before unload");
    nmo_shared_library_close(library);

    if (!through_bridge) {
        auto path = std::filesystem::canonical(plugin).u8string();
        auto *manager = CKGetPluginManager();
        int index = -1;
        require(manager->GetPluginDllInfo(path.data(), &index) != nullptr, "locate native plugin");
        const CKERROR unloaded = manager->UnLoadPluginDll(index);
        const auto *record = manager->GetPluginDllInfo(index);
        const bool stale_function = external->GetFunction() == direct;
        const bool stale_callback = DirectBehavior::callback(*external) == direct;
        external->SetFunction(nullptr);
        external->SetCallbackFunction(nullptr);
        require(unloaded == CK_OK && record && !record->m_DllInstance, "unload via NeMo2 directly");
        require(stale_function && stale_callback, "native unload keeps direct Behavior pointers installed");
        require(host->CallCallbackFunction(CKM_BEHAVIORRESET) == 91, "host callback stays callable");
        std::puts("PASS NeMo2 bypass leaves direct callback slots installed after DLL unload");
        return;
    }

    require(nmo_ck2_bridge_unload_plugin(bridge, plugin) == NMO_OK, "unload the native image");
    require(external->GetFunction() == nullptr && external->CallCallbackFunction(CKM_BEHAVIORRESET) == CK_OK,
            "clear both direct bindings before releasing the image");
    require(host->GetFunction() == host_callback && host->CallCallbackFunction(CKM_BEHAVIORRESET) == 91,
            "keep callbacks from other images");
    require(nmo_ck2_bridge_unload_plugin(bridge, plugin) == NMO_ERR_NOT_FOUND,
            "an unloaded plugin cannot be unloaded again");
    require(nmo_ck2_bridge_step(bridge) == NMO_OK, "run a native frame after unloading");
}

int main(int argc, char **argv) {
    if (argc != 4) return 2;
    const char *modules[] = {argv[1], argv[1]};
    nmo_ck2_bridge_t *bridge = nullptr;
    nmo_ck2_bridge_options_t options{modules, 1, argv[2]};
    bool native_owned = false;
    int result = 0;
    try {
        require(CKStartUp() == CK_OK, "native fixture startup");
        native_owned = true;
        save_scene(argv[2]);
        require(nmo_ck2_bridge_open(&options, &bridge) == NMO_ERR_INVALID_STATE && !bridge,
                "do not adopt an already initialized runtime");
        require(CKShutdown() == CK_OK, "release native fixture runtime");
        native_owned = false;

        options.plugin_count = 2;
        require(nmo_ck2_bridge_open(&options, &bridge) == NMO_ERR_ALREADY_EXISTS && !bridge,
                "duplicate library unwinds startup");
        options.plugin_count = 1;
        require(setenv("NMO_CK2_PROBE_FAIL_INIT", "1", 1) == 0, "arm native initialization failure");
        nmo_status_t initialization = nmo_ck2_bridge_open(&options, &bridge);
        unsetenv("NMO_CK2_PROBE_FAIL_INIT");
        require(initialization == NMO_ERR_NOMEM && !bridge, "close the context published before native init throws");
        options.scene_path = argv[1];
        require(nmo_ck2_bridge_open(&options, &bridge) == NMO_ERR_INVALID_FORMAT && !bridge,
                "invalid scene closes a partially initialized runtime");
        std::filesystem::remove(argv[3]);

        options.scene_path = argv[2];
        require(nmo_ck2_bridge_open(&options, &bridge) == NMO_OK && bridge, "open native scene and plugin");
        nmo_ck2_bridge_t *second = nullptr;
        require(nmo_ck2_bridge_open(&options, &second) == NMO_ERR_INVALID_STATE && !second,
                "exclusive process-owned context");
        nmo_status_t foreign_step = NMO_OK, foreign_close = NMO_OK;
        std::thread thread([&] {
            foreign_step = nmo_ck2_bridge_step(bridge);
            foreign_close = nmo_ck2_bridge_close(bridge);
        });
        thread.join();
        require(foreign_step == NMO_ERR_INVALID_STATE && foreign_close == NMO_ERR_INVALID_STATE,
                "wrong-thread calls leave the native context intact");
        require(nmo_ck2_bridge_step(bridge) == NMO_OK && nmo_ck2_bridge_step(bridge) == NMO_OK, "run native frames");
        nmo_status_t closed = nmo_ck2_bridge_close(bridge);
        bridge = nullptr;
        require(closed == NMO_OK, "close bridge");

        std::ifstream input(argv[3]);
        std::ostringstream trace;
        trace << input.rdbuf();
        require(trace.str() == "AuditPlugin.Init\nAuditPlugin.Frame Bridge Fixture\n"
                               "AuditPlugin.Frame Bridge Fixture\nAuditPlugin.End\n",
                "real plugin saw init, two frames of the loaded level and shutdown");
        require(nmo_ck2_bridge_open(&options, &bridge) == NMO_OK, "open native exchange scene");
        exchange_arrays(bridge, argv[2]);
        closed = nmo_ck2_bridge_close(bridge);
        bridge = nullptr;
        require(closed == NMO_OK, "close exchange context");
        require(nmo_ck2_bridge_open(&options, &bridge) == NMO_OK, "open native unload scene");
        unload_direct_callbacks(bridge, argv[1], true);
        closed = nmo_ck2_bridge_close(bridge);
        bridge = nullptr;
        require(closed == NMO_OK, "close context after dynamic unload");
        require(nmo_ck2_bridge_open(&options, &bridge) == NMO_OK, "open native bypass scene");
        unload_direct_callbacks(bridge, argv[1], false);
        closed = nmo_ck2_bridge_close(bridge);
        bridge = nullptr;
        require(closed == NMO_OK, "close context after native bypass probe");
        options.scene_path = nullptr;
        require(nmo_ck2_bridge_open(&options, &bridge) == NMO_OK && bridge && nmo_ck2_bridge_step(bridge) == NMO_OK,
                "reopen with a generated native level");
        require(setenv("NMO_CK2_PROBE_FAIL_FRAME", "1", 1) == 0, "arm native frame failure");
        nmo_status_t frame_failure = nmo_ck2_bridge_step(bridge);
        unsetenv("NMO_CK2_PROBE_FAIL_FRAME");
        require(frame_failure == NMO_ERR_NOMEM && nmo_ck2_bridge_step(bridge) == NMO_ERR_INVALID_STATE,
                "a failed native frame requires closing the context");
    } catch (const std::exception &error) {
        std::fprintf(stderr, "CK2 host bridge: %s\n", error.what());
        result = 1;
    }
    if (bridge && nmo_ck2_bridge_close(bridge) != NMO_OK) result = 1;
    if (native_owned) CKShutdown();
    std::error_code ignored;
    std::filesystem::remove(argv[2], ignored);
    std::filesystem::remove(argv[3], ignored);
    if (result == 0) std::puts("PASS host bridge runs a native plugin against a loaded CK2 Level");
    return result;
}
