#include "extension/nmo_ck2_bridge.h"
#include "core/nmo_shared_library.h"

#if defined(__GNUC__) && !defined(__clang__)
// The C API gives some functions and struct tags the same public name.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wshadow"
#endif
#include "engine/nmo_engine.h"
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif

#include "CKAll.h"

#include <atomic>
#include <filesystem>
#include <memory>
#include <new>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#else
#include <dlfcn.h>
#endif

struct nmo_ck2_bridge {
    CKContext *context = nullptr;
    std::thread::id thread = std::this_thread::get_id();
    bool failed = false;
};

namespace {

std::atomic_flag native_in_use = ATOMIC_FLAG_INIT;
nmo_ck2_bridge *active = nullptr;

class NativeCall {
public:
    NativeCall() : acquired(!native_in_use.test_and_set(std::memory_order_acquire)) {}
    ~NativeCall() { if (acquired) native_in_use.clear(std::memory_order_release); }
    const bool acquired;
};

nmo_status_t status(CKERROR result) {
    switch (result) {
    case CK_OK: return NMO_OK;
    case CKERR_OUTOFMEMORY: return NMO_ERR_NOMEM;
    case CKERR_ALREADYPRESENT: return NMO_ERR_ALREADY_EXISTS;
    case CKERR_INVALIDPLUGIN: return NMO_ERR_NOT_SUPPORTED;
    default: return NMO_ERR_INVALID_STATE;
    }
}

nmo_status_t resolve_path(const char *path, std::string &resolved) {
    if (!path || !*path) return NMO_ERR_INVALID_ARGUMENT;
    std::error_code error;
#if defined(__cpp_char8_t)
    const std::string_view utf8(path);
    const std::filesystem::path native_path(std::u8string(utf8.begin(), utf8.end()));
#else
    const std::filesystem::path native_path = std::filesystem::u8path(path);
#endif
    const auto canonical = std::filesystem::canonical(native_path, error);
    if (error || !std::filesystem::is_regular_file(canonical, error)) return NMO_ERR_FILE_NOT_FOUND;
    const auto canonical_utf8 = canonical.u8string();
    resolved.assign(reinterpret_cast<const char *>(canonical_utf8.data()), canonical_utf8.size());
    return NMO_OK;
}

nmo_status_t close_runtime() noexcept {
    try {
        nmo_status_t closed = NMO_OK;
        // CKCreateContext publishes the native context before running plugin init.
        while (CKContext *context = GetCKContext(0)) {
            nmo_status_t result = status(CKCloseContext(context));
            if (closed == NMO_OK) closed = result;
        }
        nmo_status_t stopped = status(CKShutdown());
        return closed != NMO_OK ? closed : stopped;
    } catch (const std::bad_alloc &) {
        return NMO_ERR_NOMEM;
    } catch (...) {
        return NMO_ERR_INTERNAL;
    }
}

nmo_status_t choose_level(CKContext *context, std::string &scene) {
    CKLevel *level = nullptr;
    if (scene.empty()) {
        level = static_cast<CKLevel *>(context->CreateObject(CKCID_LEVEL));
        if (!level) return NMO_ERR_NOMEM;
    } else {
        CKFile file(context);
        CKObjectArray objects;
        if (file.Load(scene.data(), &objects) != CK_OK) return NMO_ERR_INVALID_FORMAT;
        level = context->GetCurrentLevel();
        if (!level) {
            for (objects.Reset(); !objects.EndOfList(); objects.Next()) {
                CKObject *object = objects.GetData(context);
                if (CKIsChildClassOf(object, CKCID_LEVEL)) {
                    level = static_cast<CKLevel *>(object);
                    break;
                }
            }
        }
        if (!level) return NMO_ERR_NOT_FOUND;
    }
    context->SetCurrentLevel(level);
    return status(context->Reset());
}

nmo_status_t start(nmo_ck2_bridge &bridge, std::vector<std::string> &modules, std::string &scene) {
    CKERROR result = CKStartUp();
    if (result != CK_OK) return status(result);
    for (auto &module : modules) {
        result = CKGetPluginManager()->RegisterPlugin(module.data());
        if (result != CK_OK) return status(result);
    }
    result = CKCreateContext(&bridge.context, nullptr, 0, 0);
    if (result != CK_OK) return status(result);
    if (!bridge.context) return NMO_ERR_INVALID_STATE;
    return choose_level(bridge.context, scene);
}

bool can_step(const nmo_ck2_bridge *bridge) {
    return bridge && bridge == active && bridge->thread == std::this_thread::get_id() && !bridge->failed;
}

const void *function_image(const void *address) {
    if (!address) return nullptr;
#if defined(_WIN32)
    HMODULE module = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCSTR>(address), &module);
    return module;
#else
    Dl_info information{};
    return dladdr(address, &information) ? information.dli_fbase : nullptr;
#endif
}

struct BehaviorDispatch : CKBehavior {
    static const BehaviorBlockData *get(const CKBehavior &behavior) {
        // The bridge is built against NeMo2's SDK, which exposes the callback
        // slot as a protected member and supplies only a public setter.
        const auto member = &BehaviorDispatch::m_BlockData;
        return behavior.*member;
    }
};

void clear_image_callbacks(CKContext &context, const void *image) {
    const auto count = context.GetObjectsCountByClassID(CKCID_BEHAVIOR);
    const CK_ID *ids = context.GetObjectsListByClassID(CKCID_BEHAVIOR);
    for (int i = 0; i < count; i++) {
        auto *behavior = static_cast<CKBehavior *>(context.GetObject(ids[i]));
        if (!behavior) continue;
        const auto *dispatch = BehaviorDispatch::get(*behavior);
        if (!dispatch) continue;
        if (function_image(reinterpret_cast<const void *>(dispatch->m_Function)) == image) {
            behavior->SetFunction(nullptr);
        }
        if (function_image(reinterpret_cast<const void *>(dispatch->m_Callback)) == image) {
            behavior->SetCallbackFunction(nullptr);
        }
    }
}

nmo_status_t step_native(nmo_ck2_bridge &bridge) {
    try {
        CKERROR result = bridge.context->Play();
        if (result == CK_OK) result = bridge.context->Process();
        bridge.failed = result != CK_OK;
        return status(result);
    } catch (const std::bad_alloc &) {
        bridge.failed = true;
        return NMO_ERR_NOMEM;
    } catch (...) {
        bridge.failed = true;
        return NMO_ERR_INTERNAL;
    }
}

struct ArrayValue {
    CK_ID id;
    int32_t type;
    uint32_t value;
};

nmo_status_t resolve_cell(CKContext &context, const nmo_ck2_array_cell_t &cell,
                          CKDataArray *&array) {
    auto *name = const_cast<char *>(cell.native_array);
    CKObject *object = context.GetObjectByNameAndParentClass(name, CKCID_DATAARRAY, nullptr);
    if (object == nullptr) return NMO_ERR_NOT_FOUND;
    if (context.GetObjectByNameAndParentClass(name, CKCID_DATAARRAY, object)) return NMO_ERR_ALREADY_EXISTS;
    array = static_cast<CKDataArray *>(object);
    if (cell.row >= array->GetRowCount() || cell.column >= array->GetColumnCount()) return NMO_ERR_NOT_FOUND;
    return NMO_OK;
}

} // namespace

nmo_status_t nmo_ck2_bridge_open(const nmo_ck2_bridge_options_t *options, nmo_ck2_bridge_t **out_bridge) {
    if (!out_bridge) return NMO_ERR_INVALID_ARGUMENT;
    *out_bridge = nullptr;
    if (!options || (options->plugin_count && !options->plugin_paths)) return NMO_ERR_INVALID_ARGUMENT;
    NativeCall call;
    if (!call.acquired || active || GetCKContext(0) || CKGetPluginManager()->GetCategoryCount() != 0) {
        return NMO_ERR_INVALID_STATE;
    }
    std::unique_ptr<nmo_ck2_bridge> bridge;
    bool started = false;
    nmo_status_t result;
    try {
        std::vector<std::string> modules(options->plugin_count);
        for (size_t i = 0; i < modules.size(); i++) {
            result = resolve_path(options->plugin_paths[i], modules[i]);
            if (result != NMO_OK) return result;
        }
        std::string scene;
        if (options->scene_path) {
            result = resolve_path(options->scene_path, scene);
            if (result != NMO_OK) return result;
        }
        bridge = std::make_unique<nmo_ck2_bridge>();
        started = true;
        result = start(*bridge, modules, scene);
        if (result == NMO_OK) {
            *out_bridge = active = bridge.release();
            return NMO_OK;
        }
    } catch (const std::bad_alloc &) {
        result = NMO_ERR_NOMEM;
    } catch (...) {
        result = NMO_ERR_INTERNAL;
    }
    if (started) {
        nmo_status_t closed = close_runtime();
        if (closed != NMO_OK) return closed;
    }
    return result;
}

nmo_status_t nmo_ck2_bridge_step(nmo_ck2_bridge_t *bridge) {
    NativeCall call;
    if (!call.acquired || !can_step(bridge)) return NMO_ERR_INVALID_STATE;
    return step_native(*bridge);
}

nmo_status_t nmo_ck2_bridge_unload_plugin(nmo_ck2_bridge_t *bridge, const char *path) {
    NativeCall call;
    if (!call.acquired || !can_step(bridge)) return NMO_ERR_INVALID_STATE;
    try {
        std::string file;
        nmo_status_t result = resolve_path(path, file);
        if (result != NMO_OK) return result;
        auto *plugins = CKGetPluginManager();
        int index = -1;
        auto *plugin = plugins->GetPluginDllInfo(file.data(), &index);
        if (!plugin || !plugin->m_DllInstance || plugin->m_Static) return NMO_ERR_NOT_FOUND;

        // Keep the image mapped through ExitInstance and the final sweep.
        nmo_shared_library_t *library = nullptr;
        result = nmo_shared_library_open(nullptr, file.c_str(), &library);
        if (result != NMO_OK) return result;
        const std::unique_ptr<nmo_shared_library_t, decltype(&nmo_shared_library_close)>
            lease(library, nmo_shared_library_close);
        void *entry = nullptr;
        result = nmo_shared_library_get_symbol(library, "CKGetPluginInfo", &entry);
        if (result != NMO_OK) return result;
        if (entry != plugin->GetFunctionPtr(const_cast<char *>("CKGetPluginInfo"))) return NMO_ERR_INVALID_STATE;
        const void *image = function_image(entry);
        if (!image) return NMO_ERR_NOT_SUPPORTED;

        clear_image_callbacks(*bridge->context, image);
        result = status(plugins->UnLoadPluginDll(index));
        clear_image_callbacks(*bridge->context, image);
        return result;
    } catch (const std::bad_alloc &) {
        bridge->failed = true;
        return NMO_ERR_NOMEM;
    } catch (...) {
        bridge->failed = true;
        return NMO_ERR_INTERNAL;
    }
}

nmo_status_t nmo_ck2_bridge_step_arrays(nmo_ck2_bridge_t *bridge, nmo_engine_t *engine,
                                       const nmo_ck2_array_cell_t *cells, size_t cell_count) {
    if (!engine || (cell_count && !cells)) return NMO_ERR_INVALID_ARGUMENT;
    NativeCall call;
    if (!call.acquired || !can_step(bridge)) return NMO_ERR_INVALID_STATE;
    try {
        std::vector<ArrayValue> values(cell_count);
        for (size_t i = 0; i < cell_count; i++) {
            const auto &cell = cells[i];
            if (!cell.native_array || !*cell.native_array || cell.row < 0 || cell.column < 0) {
                return NMO_ERR_INVALID_ARGUMENT;
            }
            if (nmo_engine_object_class(engine, cell.engine_array) == 0) return NMO_ERR_NOT_FOUND;
            nmo_engine_cell_t input;
            nmo_status_t result = nmo_engine_array_get_cell(engine, cell.engine_array, cell.row, cell.column, &input);
            if (result != NMO_OK) return result;
            if (input.type != CKARRAYTYPE_INT && input.type != CKARRAYTYPE_FLOAT) return NMO_ERR_NOT_SUPPORTED;
            CKDataArray *array = nullptr;
            result = resolve_cell(*bridge->context, cell, array);
            if (result != NMO_OK) return result;
            if (array->GetColumnType(cell.column) != input.type) return NMO_ERR_INVALID_ARGUMENT;
            values[i] = {array->GetID(), input.type, input.value};
        }
        for (size_t i = 0; i < cell_count; i++) {
            auto *array = static_cast<CKDataArray *>(bridge->context->GetObject(values[i].id));
            if (!array->SetElementValue(cells[i].row, cells[i].column, &values[i].value)) return NMO_ERR_INTERNAL;
        }
        nmo_status_t result = step_native(*bridge);
        if (result != NMO_OK) return result;

        // The plugin may change the native table during the frame.
        for (size_t i = 0; i < cell_count; i++) {
            const auto &cell = cells[i];
            CKDataArray *array = nullptr;
            result = resolve_cell(*bridge->context, cell, array);
            if (result != NMO_OK) return result;
            if (array->GetID() != values[i].id || array->GetColumnType(cell.column) != values[i].type) {
                return NMO_ERR_INVALID_STATE;
            }
            if (!array->GetElementValue(cell.row, cell.column, &values[i].value)) return NMO_ERR_INTERNAL;
        }
        for (size_t i = 0; i < cell_count; i++) {
            nmo_engine_cell_t output{};
            output.type = values[i].type;
            output.value = values[i].value;
            result = nmo_engine_array_set_cell(engine, cells[i].engine_array, cells[i].row, cells[i].column, &output);
            if (result != NMO_OK) return result;
        }
        return NMO_OK;
    } catch (const std::bad_alloc &) {
        return NMO_ERR_NOMEM;
    } catch (...) {
        return NMO_ERR_INTERNAL;
    }
}

nmo_status_t nmo_ck2_bridge_close(nmo_ck2_bridge_t *bridge) {
    NativeCall call;
    if (!call.acquired || !bridge || bridge != active || bridge->thread != std::this_thread::get_id()) {
        return NMO_ERR_INVALID_STATE;
    }
    nmo_status_t result = close_runtime();
    active = nullptr;
    delete bridge;
    return result;
}
