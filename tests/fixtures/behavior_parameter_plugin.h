#ifndef TEST_BEHAVIOR_PARAMETER_PLUGIN_H
#define TEST_BEHAVIOR_PARAMETER_PLUGIN_H

#include "engine/nmo_engine.h"

#define TEST_PARAM_PLUGIN_GUID NMO_GUID(0x95c104f3, 0x78ab2901)
#define TEST_PARAM_TYPE_GUID NMO_GUID(0x95c104f3, 0x78ab2902)
#define TEST_PARAM_HOOKS_SYMBOL "nmo_test_parameter_hooks"

typedef struct test_param_plugin_probe {
    unsigned copies;
    unsigned checks;
    unsigned deletes;
    unsigned shutdowns;
    nmo_status_t attempted_copy_unload;
    nmo_status_t attempted_unload;
    nmo_status_t attempted_shutdown_unload;
    nmo_status_t (*try_unload)(void *registry);
    void *registry;
} test_param_plugin_probe_t;

typedef void (*test_param_hooks_fn)(test_param_plugin_probe_t *, nmo_engine_param_delete_hooks_t *);

#endif
