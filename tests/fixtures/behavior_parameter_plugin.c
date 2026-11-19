#include "behavior_parameter_plugin.h"
#include "extension/nmo_extension_abi.h"
#include "type/nmo_type_system.h"

#include <string.h>

#ifdef _WIN32
#define TEST_PLUGIN_EXPORT __declspec(dllexport)
#else
#define TEST_PLUGIN_EXPORT __attribute__((visibility("default")))
#endif

static test_param_plugin_probe_t *probe;

static nmo_status_t init(const nmo_extension_host_t *host, void *host_user)
{
    const nmo_extension_type_desc_t type = {
        .guid = TEST_PARAM_TYPE_GUID,
        .name = "Lifecycle Probe Value",
        .size = sizeof(uint32_t),
        .category = NMO_TYPE_CATEGORY_SCALAR,
    };
    return host->register_types(host_user, TEST_PARAM_PLUGIN_GUID, &type, 1);
}

static void shutdown(const nmo_extension_host_t *host, void *host_user)
{
    (void)host;
    (void)host_user;
    test_param_plugin_probe_t *log = probe;
    probe = NULL;
    if (log) {
        log->shutdowns++;
        log->attempted_shutdown_unload = log->try_unload(log->registry);
    }
}

static void check(const nmo_engine_t *engine, nmo_object_id_t id,
                  void *value, size_t size, void *user)
{
    (void)engine;
    (void)id;
    test_param_plugin_probe_t *log = user;
    if (size == sizeof(uint32_t) && value) {
        log->checks++;
        log->attempted_unload = log->try_unload(log->registry);
    }
}

static void copy(const nmo_engine_t *engine, nmo_object_id_t destination,
                 void *destination_value, size_t destination_size,
                 nmo_object_id_t source, const void *source_value,
                 size_t source_size, void *user)
{
    (void)engine;
    (void)destination;
    (void)source;
    test_param_plugin_probe_t *log = user;
    if (destination_value && source_value && destination_size == source_size) {
        memcpy(destination_value, source_value, source_size);
        log->copies++;
        log->attempted_copy_unload = log->try_unload(log->registry);
    }
}

static void destroy(const nmo_engine_t *engine, nmo_object_id_t id,
                    void *value, size_t size, void *user)
{
    (void)engine;
    (void)id;
    (void)value;
    (void)size;
    test_param_plugin_probe_t *log = user;
    log->deletes++;
}

TEST_PLUGIN_EXPORT void nmo_test_parameter_hooks(test_param_plugin_probe_t *log,
                                                 nmo_engine_param_delete_hooks_t *out)
{
    probe = log;
    *out = (nmo_engine_param_delete_hooks_t){
        .type = TEST_PARAM_TYPE_GUID,
        .copy_value = copy,
        .delete_value = destroy,
        .check_references = check,
        .user_data = log,
    };
}

TEST_PLUGIN_EXPORT nmo_status_t nmo_extension_query(const nmo_extension_plugin_t **out,
                                                   size_t *count)
{
    static const nmo_extension_plugin_t plugin = {
        .abi_version = NMO_EXTENSION_ABI_VERSION,
        .struct_size = sizeof(nmo_extension_plugin_t),
        .guid = NMO_GUID_INIT(0x95c104f3, 0x78ab2901),
        .version = 1,
        .category = NMO_PLUGIN_CUSTOM_DLL,
        .name = "Behavior parameter lifecycle probe",
        .init = init,
        .shutdown = shutdown,
    };
    *out = &plugin;
    *count = 1;
    return NMO_OK;
}
