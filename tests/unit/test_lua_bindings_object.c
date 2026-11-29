#include "test_framework.h"

#include "lua/nmo_lua_bindings.h"
#include "lua/nmo_lua_runtime.h"

#include "../../src/lua/lua_bindings_internal.h"
#include "object/nmo_object_edit.h"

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

TEST(lua_bindings_object, object_module_exposes_document_scoped_queries_and_edges)
{
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    nmo_lua_runtime_t *runtime = nmo_lua_runtime_create();
    ASSERT_NOT_NULL(runtime);

    ASSERT_EQ(NMO_OK, nmo_lua_register_platform_bindings(runtime));
    assert_lua_ok(
        runtime,
        "local context = require('nmo.context')\n"
        "local document = require('nmo.document')\n"
        "local object = require('nmo.object')\n"
        "local ctx = context.create()\n"
        "local doc = document.load_file(ctx, '" NMO_TEST_DATA_FILE("Ballance/Camera.nmo") "')\n"
        "assert(object.count(doc) == 18)\n"
        "local first = object.at(doc, 1)\n"
        "assert(first ~= nil)\n"
        "local first_class = object.class_id(first)\n"
        "local first_class_count = object.count_class(doc, first_class)\n"
        "assert(first_class_count >= 1)\n"
        "assert(object.at_class(doc, first_class, 1) ~= nil)\n"
        "assert(object.at_class(doc, first_class, first_class_count + 1) == nil)\n"
        "local cam = object.find_object_by_name(doc, 'InGameCam')\n"
        "assert(cam ~= nil)\n"
        "assert(object.name(cam) == 'InGameCam')\n"
        "assert(object.outgoing_edge_count(cam) == 2)\n"
        "assert(object.incoming_edge_count(cam) == 1)\n"
        "assert(object.has_outgoing_edges(cam) == true)\n"
        "assert(object.has_incoming_edges(cam) == true)\n"
        "assert(type(object.outgoing_edges(cam)) == 'table')\n"
        "assert(type(object.incoming_edges(cam)) == 'table')\n"
        "assert(type(object.all_edges(doc)) == 'table')\n"
        "assert(type(object.total_edge_count(doc)) == 'number')\n"
        "assert(type(object.broken_edge_count(doc)) == 'number')\n"
        "local q = object.query_first(doc, { name = 'InGameCam', name_mode = 'exact' })\n"
        "assert(q ~= nil)\n"
        "local collected = object.query_collect(doc, { class_id = object.class_id(cam) })\n"
        "assert(type(collected) == 'table')\n"
        "local info = object.query_collect_info(doc, { class_id = object.class_id(cam) })\n"
        "assert(type(info) == 'table')\n"
        "assert(type(info.objects) == 'table')\n");

    nmo_lua_runtime_destroy(runtime);
}

TEST(lua_bindings_object, object_module_exposes_workspace_scoped_mutations)
{
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    nmo_lua_runtime_t *runtime = nmo_lua_runtime_create();
    ASSERT_NOT_NULL(runtime);

    ASSERT_EQ(NMO_OK, nmo_lua_register_platform_bindings(runtime));
    assert_lua_ok(
        runtime,
        "local context = require('nmo.context')\n"
        "local session = require('nmo.session')\n"
        "local workspace_mod = require('nmo.workspace')\n"
        "local object = require('nmo.object')\n"
        "local ctx = context.create()\n"
        "local advanced = session.create(ctx)\n"
        "local ws = workspace_mod.create(ctx, require('nmo.document').load_file(ctx, '" NMO_TEST_DATA_FILE("Ballance/Camera.nmo") "'))\n"
        "assert(ws ~= nil)\n"
        "local created = object.create_object(ws, 1, 'Lua Created Object')\n"
        "assert(created ~= nil)\n"
        "assert(object.name(created) == 'Lua Created Object')\n");

    nmo_lua_runtime_destroy(runtime);
}

TEST(lua_bindings_object, object_module_reports_deterministic_errors)
{
    TEST_REQUIRE_FIXTURE("Ballance/Camera.nmo");
    nmo_lua_runtime_t *runtime = nmo_lua_runtime_create();
    ASSERT_NOT_NULL(runtime);

    ASSERT_EQ(NMO_OK, nmo_lua_register_platform_bindings(runtime));
    assert_lua_ok(
        runtime,
        "local context = require('nmo.context')\n"
        "local document = require('nmo.document')\n"
        "local workspace_mod = require('nmo.workspace')\n"
        "local object = require('nmo.object')\n"
        "local ctx = context.create()\n"
        "local doc = document.load_file(ctx, '" NMO_TEST_DATA_FILE("Ballance/Camera.nmo") "')\n"
        "local ws = workspace_mod.create(ctx, doc)\n"
        "local ok, err = pcall(function() object.at(doc, 0) end)\n"
        "assert(ok == false)\n"
        "assert(string.find(err, '1-based', 1, true) ~= nil)\n"
        "ok, err = pcall(function() object.query_collect(doc, 'bad') end)\n"
        "assert(ok == false)\n"
        "assert(string.find(err, 'query', 1, true) ~= nil)\n"
        "ok, err = pcall(function() object.create_object(doc, 1, 'Bad') end)\n"
        "assert(ok == false)\n"
        "assert(string.find(err, 'workspace', 1, true) ~= nil)\n"
        "ok, err = pcall(function() object.copy_objects(ws, {}) end)\n"
        "assert(ok == false)\n"
        "assert(type(err) == 'string')\n");

    nmo_lua_runtime_destroy(runtime);
}

/* Keep the actual Lua userdata alive across mutations through a workspace. */
TEST(lua_bindings_object, deleted_instance_cannot_write_or_destroy_reused_id)
{
    nmo_lua_runtime_t *runtime = nmo_lua_runtime_create();
    ASSERT_NOT_NULL(runtime);
    ASSERT_EQ(NMO_OK, nmo_lua_register_platform_bindings(runtime));
    nmo_context_t *context = nmo_context_create(NULL);
    ASSERT_NOT_NULL(context);
    nmo_document_t *document = nmo_document_create(context, NULL);
    ASSERT_NOT_NULL(document);
    lua_State *state = nmo_lua_runtime_state(runtime);
    nmo_context_retain(context);
    ASSERT_EQ(NMO_OK, nmo_lua_push_context_handle(state, context));
    lua_setglobal(state, "ctx");
    ASSERT_EQ(NMO_OK, nmo_lua_push_document_handle(state, document));
    lua_setglobal(state, "doc");
    assert_lua_ok(runtime,
        "o = require('nmo.object'); t = require('nmo.type')\n"
        "ws = require('nmo.workspace').create(ctx, doc)\n"
        "old = o.create_object(ws, 30, 'First'); id = o.id(old)\n"
        "assert(o.destroy_objects(ws, {old}) == 1)\n"
        "function stale(fn, ...) local ok, err = pcall(fn, ...); "
        "assert(not ok and err:find('stale', 1, true), tostring(err)) end\n"
        "stale(o.id, old)\n"
        "local second = o.create_object(ws, 30, 'Second'); assert(o.id(second) ~= id)\n"
        "stale(o.name, old); assert(o.destroy_objects(ws, {second}) == 1)");
    /* Import a replacement into the freed slot without resetting the allocator. */
    lua_getglobal(state, "id");
    nmo_object_id_t id = (nmo_object_id_t)lua_tointeger(state, -1);
    lua_pop(state, 1);
    nmo_object_t *imported = nmo_object_create(nmo_context_get_allocator(context), id, 1);
    ASSERT_NOT_NULL(imported);
    ASSERT_EQ(NMO_OK, nmo_object_set_name(imported, "Imported"));
    ASSERT_EQ(NMO_OK, nmo_object_repository_add(nmo_document_get_repository(document), &imported));
    assert_lua_ok(runtime,
        "local imported = assert(o.find_object_by_name(doc, 'Imported')); assert(o.id(imported) == id)\n"
        "stale(o.id, old); stale(o.destroy_objects, ws, {old})\n"
        "assert(o.name(imported) == 'Imported'); assert(o.destroy_objects(ws, {imported}) == 1)");
    /* Clearing this now-empty repository resets its numeric ID allocator. */
    ASSERT_EQ(NMO_OK, nmo_object_repository_clear(nmo_document_get_repository(document)));
    assert_lua_ok(runtime,
        "local fresh = o.create_object(ws, 30, 'Replacement'); assert(o.id(fresh) == id)\n"
        "t.set_field(fresh, 'specular_power', '7'); stale(t.set_field, old, 'specular_power', '9')\n"
        "stale(o.destroy_objects, ws, {old}); stale(o.id, old)\n"
        "assert(o.name(fresh) == 'Replacement' and tonumber(t.get_field(fresh, 'specular_power')) == 7)");
    nmo_lua_runtime_destroy(runtime);
    nmo_context_release(context);
}

TEST(lua_bindings_object, rollback_and_reload_preserve_document_and_instance_boundaries)
{
    nmo_lua_runtime_t *runtime = nmo_lua_runtime_create();
    ASSERT_NOT_NULL(runtime);
    ASSERT_EQ(NMO_OK, nmo_lua_register_platform_bindings(runtime));
    assert_lua_ok(runtime,
        "ctx = require('nmo.context').create(); d = require('nmo.document'); o = require('nmo.object')\n"
        "workspace = require('nmo.workspace'); path = '" NMO_SOURCE_DIR "/tests/fixtures/player-render-size.nmo'\n"
        "doc = d.load_file(ctx, path); ws = workspace.create(ctx, doc)\n"
        "old = o.at(doc, 1); original = o.name(old); id = o.id(old)");
    lua_State *state = nmo_lua_runtime_state(runtime);
    lua_getglobal(state, "ws");
    nmo_workspace_t *workspace = NULL;
    ASSERT_EQ(NMO_OK, nmo_lua_check_workspace_handle(state, -1, &workspace, NULL, NULL));
    lua_pop(state, 1);
    lua_getglobal(state, "id");
    nmo_object_id_t id = (nmo_object_id_t)lua_tointeger(state, -1);
    lua_pop(state, 1);
    nmo_document_edit_t *edit = NULL;
    ASSERT_EQ(NMO_OK, nmo_document_edit_begin(nmo_workspace_get_document(workspace), "identity", &edit));
    ASSERT_EQ(NMO_OK, nmo_object_edit_rename(edit, id, "OnlyOld"));
    ASSERT_EQ(NMO_OK, nmo_workspace_edit_defer_destroy_objects(edit, &id, 1, 0));
    nmo_object_create_desc_t desc = {.class_id = 1, .name = "Transient"};
    nmo_object_id_t transient;
    ASSERT_EQ(NMO_OK, nmo_object_edit_create(edit, &desc, &transient));
    assert_lua_ok(runtime,
        "tmp = assert(o.find_object_by_name(doc, 'Transient')); assert(o.name(old) == 'OnlyOld')\n"
        "other = d.load_file(ctx, path); fresh = o.at(other, 1)\n"
        "assert(o.id(fresh) == id and o.name(fresh) == original)\n"
        "local ok, err = pcall(o.copy_objects, workspace.create(ctx, other), {old})\n"
        "assert(not ok and err:find('different document', 1, true))");
    nmo_document_edit_rollback(edit);
    assert_lua_ok(runtime,
        "assert(o.name(old) == original and not pcall(o.id, tmp))\n"
        "o.create_object(ws, 1, 'AfterRollback'); assert(not pcall(o.name, tmp))\n"
        "ws = nil; collectgarbage(); doc = nil; collectgarbage(); collectgarbage()\n"
        "local ok, err = pcall(o.id, old); assert(not ok and err:find('owner scope is stale', 1, true))\n"
        "assert(o.name(fresh) == original)");
    nmo_lua_runtime_destroy(runtime);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(lua_bindings_object, deleted_instance_cannot_write_or_destroy_reused_id);
    REGISTER_TEST(lua_bindings_object, rollback_and_reload_preserve_document_and_instance_boundaries);
    REGISTER_TEST(lua_bindings_object,
                  object_module_exposes_document_scoped_queries_and_edges);
    REGISTER_TEST(lua_bindings_object,
                  object_module_exposes_workspace_scoped_mutations);
    REGISTER_TEST(lua_bindings_object,
                  object_module_reports_deterministic_errors);
TEST_MAIN_END()
