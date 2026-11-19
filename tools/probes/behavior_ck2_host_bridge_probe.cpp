#include "CKAll.h"
#include "extension/nmo_ck2_bridge.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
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
    context->SetCurrentLevel(level);
    {
        CKFile writer(context);
        require(writer.StartSave(path.data()) == CK_OK, "open fixture file");
        writer.SaveObject(level);
        require(writer.EndSave() == CK_OK, "save fixture file");
    }
    require(CKCloseContext(context) == CK_OK, "close native fixture context");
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
