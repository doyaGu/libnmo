#include "test_framework.h"

#include "lua/nmo_lua_bindings.h"
#include "lua/nmo_lua_runtime.h"

#include <stdio.h>

static void assert_lua_ok(nmo_lua_runtime_t *runtime, const char *script)
{
    nmo_status_t status = nmo_lua_runtime_execute_string(runtime, script);
    if (status != NMO_OK) {
        const char *message = nmo_last_error_message();
        if (message != NULL) {
            fprintf(stderr, "Lua failure: %s\n", message);
        }
    }
    ASSERT_EQ(NMO_OK, status);
}

TEST(lua_bindings_runtime, document_module_keeps_index_and_interface_diagnostics)
{
    nmo_lua_runtime_t *runtime = nmo_lua_runtime_create();
    ASSERT_NOT_NULL(runtime);

    ASSERT_EQ(NMO_OK, nmo_lua_register_platform_bindings(runtime));
    assert_lua_ok(
        runtime,
        "local context = require('nmo.context')\n"
        "local document = require('nmo.document')\n"
        "local ctx = context.create()\n"
        "local doc = document.create(ctx)\n"
        "assert(doc ~= nil)\n"
        "assert(type(document.index_build_flags.class) == 'number')\n"
        "assert(type(document.query_index_flags.all) == 'number')\n"
        "document.rebuild_indexes(doc, document.index_build_flags.all)\n"
        "assert(document.object_index_stats(doc).total_objects == 0)\n"
        "document.invalidate_object_query(doc)\n"
        "assert(type(document.behavior_interface_diagnostics(doc)) == 'table')\n");

    nmo_lua_runtime_destroy(runtime);
}

TEST(lua_bindings_runtime, session_module_is_gone)
{
    nmo_lua_runtime_t *runtime = nmo_lua_runtime_create();
    ASSERT_NOT_NULL(runtime);

    ASSERT_EQ(NMO_OK, nmo_lua_register_platform_bindings(runtime));
    assert_lua_ok(
        runtime,
        "assert(pcall(require, 'nmo.session') == false)\n");

    nmo_lua_runtime_destroy(runtime);
}

TEST(lua_bindings_runtime, runtime_module_previews_on_documents)
{
    nmo_lua_runtime_t *runtime = nmo_lua_runtime_create();
    ASSERT_NOT_NULL(runtime);

    ASSERT_EQ(NMO_OK, nmo_lua_register_platform_bindings(runtime));
    assert_lua_ok(
        runtime,
        "local context = require('nmo.context')\n"
        "local document = require('nmo.document')\n"
        "local runtime_mod = require('nmo.runtime')\n"
        "local ctx = context.create()\n"
        "local doc = document.create(ctx)\n"
        "local object = require('nmo.object')\n"
        "local made = object.create_object(doc, 1, 'Preview')\n"
        "assert(#runtime_mod.preview_destroy_ids(doc, {object.id(made)}) == 1)\n"
        "assert(type(runtime_mod.preview_destroy) == 'function')\n"
        "assert(type(runtime_mod.preview_destroy_info) == 'function')\n"
        "assert(type(runtime_mod.preview_destroy_ids) == 'function')\n"
        "assert(type(runtime_mod.request_flags) == 'table')\n"
        "assert(doc ~= nil)\n");

    nmo_lua_runtime_destroy(runtime);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(lua_bindings_runtime,
                  document_module_keeps_index_and_interface_diagnostics);
    REGISTER_TEST(lua_bindings_runtime,
                  session_module_is_gone);
    REGISTER_TEST(lua_bindings_runtime,
                  runtime_module_previews_on_documents);
TEST_MAIN_END()
