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

static void assert_lua_error_contains(nmo_lua_runtime_t *runtime,
                                      const char *script,
                                      const char *expected)
{
    nmo_status_t status = nmo_lua_runtime_execute_string(runtime, script);
    ASSERT_NE(NMO_OK, status);
    const char *message = nmo_last_error_message();
    ASSERT_NOT_NULL(message);
    ASSERT_STR_CONTAINS(message, expected);
}

TEST(lua_bindings_plan, plan_module_builds_edit_plan)
{
    nmo_lua_runtime_t *runtime = nmo_lua_runtime_create();
    ASSERT_NOT_NULL(runtime);

    ASSERT_EQ(NMO_OK, nmo_lua_register_platform_bindings(runtime));
    assert_lua_ok(
        runtime,
        "local plan = require('nmo.plan')\n"
        "local p = plan.new()\n"
        "assert(plan.count(p) == 0)\n"
        "plan.add_node(p, 3, '055B29FE-662D5CA0', 'Lua Plan 2D Text', { manager_entry = { policy = 'create_missing', schema = 'message' } })\n"
        "plan.add_io(p, 3, 'input', 'Lua Plan In')\n"
        "assert(plan.count(p) == 2)\n"
        "plan.rename_io(p, 42, 'Lua Renamed IO')\n"
        "plan.remove_io(p, 42, true)\n"
        "plan.remove_node(p, 3, 43, 0)\n"
        "plan.add_behavior_link(p, 6, 5, 2, 3)\n"
        "plan.rewire_behavior_link(p, 75, 78, 25)\n"
        "plan.set_behavior_link_delay(p, 75, 4)\n"
        "plan.remove_behavior_link(p, 6, 75)\n"
        "plan.add_parameter(p, 6, 'local', '5A5716FD-44E276D7', 'Lua Local Int')\n"
        "plan.connect_parameter(p, 7, 8)\n"
        "plan.disconnect_parameter(p, 8)\n"
        "plan.remove_parameter(p, 18, false)\n"
        "plan.add_operation(p, 6, '33CC6B49-3589282B')\n"
        "plan.rewire_operation(p, 17, 16, nil, nil)\n"
        "plan.remove_operation(p, 16)\n"
        "plan.replace_bb(p, 21, '0A6BED1B-3D3825A5', 'Lua Replacement BB')\n"
        "plan.fold(p, 4692, { 2367 }, '42414C07-10000007', 'Lua Fold BB', { anchor = 2367, preserve_boundary = true })\n"
        "plan.interface_policy(p, 3, 'canonicalize')\n"
        "plan.set_parameter_value(p, 5, '1.25')\n"
        "plan.set_parameter_value_from_handle(p, 1, 'input_param:Text', 'Lua Plan Text')\n"
        "plan.set_parameter_bytes(p, 64, string.char(0x2A, 0, 0, 0))\n"
        "plan.set_parameter_bytes_from_handle(p, 1, 'input_param:Text', string.char(0x41, 0), { resize = true })\n"
        "plan.set_data_cell(p, 2261, 0, 1, '0.75')\n"
        "assert(plan.count(p) == 24)\n");

    nmo_lua_runtime_destroy(runtime);
}

TEST(lua_bindings_plan, plan_module_executes_dry_run)
{
    TEST_REQUIRE_FIXTURE("Nop.cmo");
    nmo_lua_runtime_t *runtime = nmo_lua_runtime_create();
    ASSERT_NOT_NULL(runtime);

    ASSERT_EQ(NMO_OK, nmo_lua_register_platform_bindings(runtime));
    assert_lua_ok(
        runtime,
        "local context = require('nmo.context')\n"
        "local document = require('nmo.document')\n"
        "local behavior = require('nmo.behavior')\n"
        "local plan = require('nmo.plan')\n"
        "local ctx = context.create()\n"
        "local doc = document.load_file(ctx, '" NMO_TEST_DATA_FILE("Nop.cmo") "')\n"
        "local ws = doc\n"
        "local script = behavior.script_at(doc, 1)\n"
        "local p = plan.new()\n"
        "plan.add_io(p, script.script_id, 'input', 'Lua Plan Execute In')\n"
        "local report = plan.execute(p, ws, { dry_run = true })\n"
        "assert(report.ok == true)\n"
        "assert(report.dry_run == true)\n"
        "assert(report.operation_count == nil)\n"
        "assert(#report.operations == 1)\n"
        "assert(report.operations[1].op == 'add_io')\n"
        "assert(report.operations[1].handles[1].name == 'io')\n"
        "assert(#report.created_objects == 1)\n"
        "assert(report.validation.final_status == 0)\n"
        "assert(report.diff.changed_object_count == 1)\n"
        "assert(report.diff.created_object_count == 1)\n"
        "assert(report.diff.deleted_object_count == 0)\n"
        "assert(type(report.diff.object_diff) == 'table')\n"
        "assert(#report.diff.object_diff.created == #report.created_objects)\n"
        "assert(report.diff.replay_summary.operation_count == 1)\n"
        "assert(report.diff.replay_summary.created_object_count == 1)\n"
        "assert(type(report.semantic_risks) == 'table')\n"
        "assert(#report.semantic_risks == report.diff.semantic_risk_count)\n");

    nmo_lua_runtime_destroy(runtime);
}

TEST(lua_bindings_plan, plan_module_executes_rename_io_dry_run)
{
    TEST_REQUIRE_FIXTURE("BBSamples/Collisions/Prevent Collision.cmo");
    nmo_lua_runtime_t *runtime = nmo_lua_runtime_create();
    ASSERT_NOT_NULL(runtime);

    ASSERT_EQ(NMO_OK, nmo_lua_register_platform_bindings(runtime));
    assert_lua_ok(
        runtime,
        "local context = require('nmo.context')\n"
        "local document = require('nmo.document')\n"
        "local plan = require('nmo.plan')\n"
        "local ctx = context.create()\n"
        "local doc = document.load_file(ctx, '" NMO_TEST_DATA_FILE("BBSamples/Collisions/Prevent Collision.cmo") "')\n"
        "local ws = doc\n"
        "local p = plan.new()\n"
        "plan.rename_io(p, 2, 'Lua Plan Start')\n"
        "local report = plan.execute(p, ws, { dry_run = true })\n"
        "assert(report.ok == true)\n"
        "assert(report.dry_run == true)\n"
        "assert(#report.operations == 1)\n"
        "assert(report.operations[1].op == 'rename_io')\n"
        "assert(report.operations[1].primary_id == 2)\n"
        "assert(#report.changed_objects == 1)\n"
        "assert(report.changed_objects[1].object_id == 2)\n"
        "assert(report.diff.changed_object_count == 1)\n");

    nmo_lua_runtime_destroy(runtime);
}

TEST(lua_bindings_plan, plan_execute_reports_probe_selector_analysis)
{
    TEST_REQUIRE_FIXTURE("Nop.cmo");
    nmo_lua_runtime_t *runtime = nmo_lua_runtime_create();
    ASSERT_NOT_NULL(runtime);

    ASSERT_EQ(NMO_OK, nmo_lua_register_platform_bindings(runtime));
    assert_lua_ok(
        runtime,
        "local context = require('nmo.context')\n"
        "local document = require('nmo.document')\n"
        "local plan = require('nmo.plan')\n"
        "local ctx = context.create()\n"
        "local doc = document.load_file(ctx, '" NMO_TEST_DATA_FILE("Nop.cmo") "')\n"
        "local ws = doc\n"
        "local p = plan.new()\n"
        "plan.set_probe_selector_analysis(p, {\n"
        "  mode = 'explicit_link', status = 'unsafe',\n"
        "  rejection_code = 'unsafe_probe_insertion', selected_link_id = 42,\n"
        "  candidates = { { link_id = 42, boundary_behavior_id = 6, role = 'data_write_link', rejection_code = 'cross_boundary' } }\n"
        "})\n"
        "local report = plan.execute(p, ws, { dry_run = true })\n"
        "assert(report.probe_selector_diagnostics.mode == 'explicit_link')\n"
        "assert(report.probe_selector_diagnostics.status == 'unsafe')\n"
        "assert(report.probe_selector_diagnostics.candidates[1].link_id == 42)\n"
        "local saw = false\n"
        "for _, risk in ipairs(report.semantic_risks) do\n"
        "  if risk.code == 'probe_insertion_unsafe' then saw = true end\n"
        "end\n"
        "assert(saw)\n");

    nmo_lua_runtime_destroy(runtime);
}

TEST(lua_bindings_plan, plan_module_executes_behavior_link_dry_run)
{
    TEST_REQUIRE_FIXTURE("Nop.cmo");
    nmo_lua_runtime_t *runtime = nmo_lua_runtime_create();
    ASSERT_NOT_NULL(runtime);

    ASSERT_EQ(NMO_OK, nmo_lua_register_platform_bindings(runtime));
    assert_lua_ok(
        runtime,
        "local context = require('nmo.context')\n"
        "local document = require('nmo.document')\n"
        "local plan = require('nmo.plan')\n"
        "local ctx = context.create()\n"
        "local doc = document.load_file(ctx, '" NMO_TEST_DATA_FILE("Nop.cmo") "')\n"
        "local ws = doc\n"
        "local p = plan.new()\n"
        "plan.add_behavior_link(p, 6, 5, 2, 3)\n"
        "local report = plan.execute(p, ws, { dry_run = true })\n"
        "assert(report.ok == true)\n"
        "assert(report.dry_run == true)\n"
        "assert(#report.operations == 1)\n"
        "assert(report.operations[1].op == 'add_behavior_link')\n"
        "assert(report.operations[1].primary_id == 6)\n"
        "assert(report.operations[1].result_id ~= 0)\n"
        "assert(#report.created_objects == 1)\n"
        "assert(report.diff.created_object_count == 1)\n"
        "assert(type(report.diff.graph_edge_diff) == 'table')\n"
        "assert(#report.diff.graph_edge_diff.created == 1)\n"
        "assert(report.diff.graph_edge_diff.created[1].before == nil)\n"
        "assert(report.diff.graph_edge_diff.created[1].after.from_io_id == 5)\n"
        "assert(report.diff.graph_edge_diff.created[1].after.to_io_id == 2)\n"
        "assert(report.diff.graph_edge_diff.created[1].after.activation_delay == 3)\n"
        "assert(report.diff.graph_edge_diff.changed_count == #report.diff.graph_edge_diff.changed)\n"
        "assert(report.diff.graph_edge_diff.created_count == 1)\n"
        "assert(report.diff.graph_edge_diff.deleted_count == #report.diff.graph_edge_diff.deleted)\n"
        "assert(type(report.diff.parameter_edge_diff) == 'table')\n"
        "assert(#report.diff.parameter_edge_diff.created == 0)\n");

    nmo_lua_runtime_destroy(runtime);
}

TEST(lua_bindings_plan, plan_module_executes_add_parameter_dry_run)
{
    TEST_REQUIRE_FIXTURE("Nop.cmo");
    nmo_lua_runtime_t *runtime = nmo_lua_runtime_create();
    ASSERT_NOT_NULL(runtime);

    ASSERT_EQ(NMO_OK, nmo_lua_register_platform_bindings(runtime));
    assert_lua_ok(
        runtime,
        "local context = require('nmo.context')\n"
        "local document = require('nmo.document')\n"
        "local plan = require('nmo.plan')\n"
        "local ctx = context.create()\n"
        "local doc = document.load_file(ctx, '" NMO_TEST_DATA_FILE("Nop.cmo") "')\n"
        "local ws = doc\n"
        "local p = plan.new()\n"
        "plan.add_parameter(p, 6, 'local', '5A5716FD-44E276D7', 'Lua Local Int')\n"
        "local report = plan.execute(p, ws, { dry_run = true })\n"
        "assert(report.ok == true)\n"
        "assert(report.dry_run == true)\n"
        "assert(#report.operations == 1)\n"
        "assert(report.operations[1].op == 'add_parameter')\n"
        "assert(report.operations[1].primary_id == 6)\n"
        "assert(report.operations[1].result_id ~= 0)\n"
        "assert(#report.created_objects == 1)\n"
        "assert(report.diff.created_object_count == 1)\n"
        "assert(type(report.diff.parameter_edge_diff) == 'table')\n"
        "assert(#report.diff.parameter_edge_diff.created == 1)\n"
        "assert(report.diff.parameter_edge_diff.changed_count == #report.diff.parameter_edge_diff.changed)\n"
        "assert(report.diff.parameter_edge_diff.created_count == 1)\n"
        "assert(report.diff.parameter_edge_diff.deleted_count == #report.diff.parameter_edge_diff.deleted)\n"
        "assert(#report.diff.operation_graph_diff.created == 0)\n");

    nmo_lua_runtime_destroy(runtime);
}

TEST(lua_bindings_plan, plan_module_executes_add_operation_dry_run)
{
    TEST_REQUIRE_FIXTURE("Nop.cmo");
    nmo_lua_runtime_t *runtime = nmo_lua_runtime_create();
    ASSERT_NOT_NULL(runtime);

    ASSERT_EQ(NMO_OK, nmo_lua_register_platform_bindings(runtime));
    assert_lua_ok(
        runtime,
        "local context = require('nmo.context')\n"
        "local document = require('nmo.document')\n"
        "local plan = require('nmo.plan')\n"
        "local ctx = context.create()\n"
        "local doc = document.load_file(ctx, '" NMO_TEST_DATA_FILE("Nop.cmo") "')\n"
        "local ws = doc\n"
        "local p = plan.new()\n"
        "plan.add_operation(p, 6, '33CC6B49-3589282B')\n"
        "local report = plan.execute(p, ws, { dry_run = true })\n"
        "assert(report.ok == true)\n"
        "assert(report.dry_run == true)\n"
        "assert(#report.operations == 1)\n"
        "assert(report.operations[1].op == 'add_operation')\n"
        "assert(report.operations[1].primary_id == 6)\n"
        "assert(report.operations[1].result_id ~= 0)\n"
        /* An operation is created together with its in1, in2 and out slot
         * parameters; all four count towards the operation graph. */
        "assert(#report.created_objects == 4)\n"
        "assert(report.created_objects[1].id == report.operations[1].result_id)\n"
        "assert(report.diff.created_object_count == 4)\n"
        "assert(type(report.diff.operation_graph_diff) == 'table')\n"
        "assert(#report.diff.operation_graph_diff.created == 4)\n"
        "assert(#report.diff.parameter_edge_diff.created == 0)\n");

    nmo_lua_runtime_destroy(runtime);
}

TEST(lua_bindings_plan, plan_module_executes_parameter_value_dry_run)
{
    TEST_REQUIRE_FIXTURE("Ballance/MenuLevel.nmo");
    nmo_lua_runtime_t *runtime = nmo_lua_runtime_create();
    ASSERT_NOT_NULL(runtime);

    ASSERT_EQ(NMO_OK, nmo_lua_register_platform_bindings(runtime));
    assert_lua_ok(
        runtime,
        "local context = require('nmo.context')\n"
        "local document = require('nmo.document')\n"
        "local plan = require('nmo.plan')\n"
        "local ctx = context.create()\n"
        "local doc = document.load_file(ctx, '" NMO_TEST_DATA_FILE("Ballance/MenuLevel.nmo") "')\n"
        "local ws = doc\n"
        "local p = plan.new()\n"
        "plan.set_parameter_value(p, 5, '1.25')\n"
        "local report = plan.execute(p, ws, { dry_run = true })\n"
        "assert(report.ok == true)\n"
        "assert(report.dry_run == true)\n"
        "assert(#report.operations == 1)\n"
        "assert(report.operations[1].op == 'set_parameter_value')\n"
        "assert(report.operations[1].primary_id == 5)\n"
        "assert(#report.changed_objects == 1)\n"
        "assert(report.changed_objects[1].object_id == 5)\n"
        "assert(report.diff.changed_object_count == 1)\n");

    nmo_lua_runtime_destroy(runtime);
}

TEST(lua_bindings_plan, plan_module_executes_connect_parameter_to_handle_dry_run)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    nmo_lua_runtime_t *runtime = nmo_lua_runtime_create();
    ASSERT_NOT_NULL(runtime);

    ASSERT_EQ(NMO_OK, nmo_lua_register_platform_bindings(runtime));
    assert_lua_ok(
        runtime,
        "local context = require('nmo.context')\n"
        "local document = require('nmo.document')\n"
        "local plan = require('nmo.plan')\n"
        "local ctx = context.create({ data_dir = '" NMO_TEST_DATA_DIR "' })\n"
        "local doc = document.load_file(ctx, '" NMO_TEST_DATA_FILE("Ballance/base.cmo") "')\n"
        "local ws = doc\n"
        "local p = plan.new()\n"
        "plan.add_node(p, 237, '18655B3F-68291DC3', 'Lua Parameter Logger')\n"
        "plan.connect_parameter_to_handle(p, 234, 1, 'input_param:String')\n"
        "local report = plan.execute(p, ws, { dry_run = true })\n"
        "assert(report.ok == true)\n"
        "assert(report.dry_run == true)\n"
        "assert(#report.operations == 2)\n"
        "assert(report.operations[1].op == 'add_node')\n"
        "assert(report.operations[2].op == 'connect_parameter')\n"
        "assert(report.operations[2].result_id ~= 0)\n"
        "assert(#report.created_objects > 1)\n"
        "assert(report.diff.changed_object_count >= 1)\n");

    nmo_lua_runtime_destroy(runtime);
}

TEST(lua_bindings_plan, plan_module_executes_parameter_writes_to_handle_dry_run)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    nmo_lua_runtime_t *runtime = nmo_lua_runtime_create();
    ASSERT_NOT_NULL(runtime);

    ASSERT_EQ(NMO_OK, nmo_lua_register_platform_bindings(runtime));
    assert_lua_ok(
        runtime,
        "local context = require('nmo.context')\n"
        "local document = require('nmo.document')\n"
        "local plan = require('nmo.plan')\n"
        "local ctx = context.create({ data_dir = '" NMO_TEST_DATA_DIR "' })\n"
        "local doc = document.load_file(ctx, '" NMO_TEST_DATA_FILE("Ballance/base.cmo") "')\n"
        "local ws = doc\n"
        "local p = plan.new()\n"
        "plan.add_node(p, 237, '055B29FE-662D5CA0', 'Lua Plan 2D Text Logger')\n"
        "plan.set_parameter_value_from_handle(p, 1, 'input_param:Text', 'lua trace')\n"
        "plan.set_parameter_bytes_from_handle(p, 1, 'input_param:Text', string.char(0x72, 0x61, 0x77, 0), { resize = true })\n"
        "local report = plan.execute(p, ws, { dry_run = true })\n"
        "assert(report.ok == true)\n"
        "assert(report.dry_run == true)\n"
        "assert(#report.operations == 3)\n"
        "assert(report.operations[1].op == 'add_node')\n"
        "assert(report.operations[2].op == 'set_parameter_value')\n"
        "assert(report.operations[3].op == 'set_parameter_bytes')\n"
        "assert(report.operations[2].result_id ~= 0)\n"
        "assert(report.operations[3].result_id ~= 0)\n"
        "assert(#report.created_objects > 1)\n"
        "assert(report.diff.changed_object_count >= 1)\n");

    nmo_lua_runtime_destroy(runtime);
}

TEST(lua_bindings_plan, plan_parameter_value_accepts_manager_entry_policy)
{
    TEST_REQUIRE_FIXTURE("Nop.cmo");
    nmo_lua_runtime_t *runtime = nmo_lua_runtime_create();
    ASSERT_NOT_NULL(runtime);

    ASSERT_EQ(NMO_OK, nmo_lua_register_platform_bindings(runtime));
    assert_lua_ok(
        runtime,
        "local context = require('nmo.context')\n"
        "local document = require('nmo.document')\n"
        "local behavior = require('nmo.behavior')\n"
        "local plan = require('nmo.plan')\n"
        "local ctx = context.create({ data_dir = '" NMO_TEST_DATA_DIR "' })\n"
        "local doc = document.load_file(ctx, '" NMO_TEST_DATA_FILE("Nop.cmo") "')\n"
        "local ws = doc\n"
        "local script = behavior.script_at(doc, 1)\n"
        "local p = plan.new()\n"
        "plan.add_node(p, script.script_id, 'A20E8D5B-DF002150', 'Lua Plan Send Message', { manager_entry = { policy = 'create_missing', schema = 'message', manager_guid = '{466A0FAC-00000000}', key = 'LuaPlanNodeMessage' } })\n"
        "plan.set_parameter_value_from_handle(p, 1, 'input_param:Message', 'LuaPlanCreatedMessage', { manager_entry = { policy = 'create_missing', schema = 'message', manager_guid = '{466A0FAC-00000000}', key = 'LuaPlanParamMessage' } })\n"
        "local report = plan.execute(p, ws, { dry_run = true })\n"
        "assert(report.ok == true)\n"
        "assert(report.dry_run == true)\n"
        "assert(#report.operations == 2)\n"
        "assert(report.operations[2].op == 'set_parameter_value')\n");

    nmo_lua_runtime_destroy(runtime);
}

TEST(lua_bindings_plan, plan_manager_entry_reports_policy_path)
{
    nmo_lua_runtime_t *runtime = nmo_lua_runtime_create();
    ASSERT_NOT_NULL(runtime);

    ASSERT_EQ(NMO_OK, nmo_lua_register_platform_bindings(runtime));
    assert_lua_error_contains(
        runtime,
        "local plan = require('nmo.plan')\n"
        "local p = plan.new()\n"
        "plan.set_parameter_value(p, 5, 'hello', { manager_entry = { policy = 'bad' } })\n",
        "manager_entry.policy");

    nmo_lua_runtime_destroy(runtime);
}

TEST(lua_bindings_plan, plan_manager_entry_rejects_unknown_fields)
{
    nmo_lua_runtime_t *runtime = nmo_lua_runtime_create();
    ASSERT_NOT_NULL(runtime);

    ASSERT_EQ(NMO_OK, nmo_lua_register_platform_bindings(runtime));
    assert_lua_error_contains(
        runtime,
        "local plan = require('nmo.plan')\n"
        "local p = plan.new()\n"
        "plan.set_parameter_value(p, 5, 'hello', { manager_entry = { manager = 'message' } })\n",
        "Unknown manager_entry field 'manager'");

    nmo_lua_runtime_destroy(runtime);
}

TEST(lua_bindings_plan, plan_module_executes_fold_dry_run)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    nmo_lua_runtime_t *runtime = nmo_lua_runtime_create();
    ASSERT_NOT_NULL(runtime);

    ASSERT_EQ(NMO_OK, nmo_lua_register_platform_bindings(runtime));
    assert_lua_ok(
        runtime,
        "local context = require('nmo.context')\n"
        "local document = require('nmo.document')\n"
        "local plan = require('nmo.plan')\n"
        "local ctx = context.create()\n"
        "local doc = document.load_file(ctx, '" NMO_TEST_DATA_FILE("Ballance/base.cmo") "')\n"
        "local ws = doc\n"
        "local p = plan.new()\n"
        "plan.fold(p, 4692, { 2367 }, '42414C07-10000007', 'Lua Fold BB', { anchor = 2367, preserve_boundary = true })\n"
        "local report = plan.execute(p, ws, { dry_run = true })\n"
        "assert(report.ok == true)\n"
        "assert(report.dry_run == true)\n"
        "assert(#report.operations == 1)\n"
        "assert(report.operations[1].op == 'fold')\n"
        "assert(report.operations[1].primary_id == 4692)\n"
        "assert(report.operations[1].result_id == 2367)\n"
        "assert(#report.changed_objects >= 1)\n"
        "assert(report.diff.changed_object_count >= 1)\n");

    nmo_lua_runtime_destroy(runtime);
}

TEST(lua_bindings_plan, plan_module_executes_fold_with_maps_dry_run)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    nmo_lua_runtime_t *runtime = nmo_lua_runtime_create();
    ASSERT_NOT_NULL(runtime);

    ASSERT_EQ(NMO_OK, nmo_lua_register_platform_bindings(runtime));
    assert_lua_ok(
        runtime,
        "local context = require('nmo.context')\n"
        "local document = require('nmo.document')\n"
        "local plan = require('nmo.plan')\n"
        "local ctx = context.create()\n"
        "local doc = document.load_file(ctx, '" NMO_TEST_DATA_FILE("Ballance/base.cmo") "')\n"
        "local ws = doc\n"
        "local p = plan.new()\n"
        "plan.fold(p, 4692, { 2364, 2208 }, '42414C07-10000007', 'Lua Fold Mapped BB', {\n"
        "    anchor = 2364,\n"
        "    preserve_boundary = true,\n"
        "    inputs = {\n"
        "        { old_index = 0, new_index = 0 },\n"
        "        { old_index = 1, new_index = 1 },\n"
        "    },\n"
        "})\n"
        "local report = plan.execute(p, ws, { dry_run = true })\n"
        "assert(report.ok == true)\n"
        "assert(#report.operations == 1)\n"
        "assert(report.operations[1].op == 'fold')\n"
        "assert(report.operations[1].primary_id == 4692)\n"
        "assert(report.operations[1].result_id == 2364)\n");

    nmo_lua_runtime_destroy(runtime);
}

/* Steps name what earlier steps make: { operation = N, handle = ... } goes
 * wherever an object id does in links, parameter connections and operations. */
TEST(lua_bindings_plan, plan_steps_reference_what_earlier_steps_make)
{
    TEST_REQUIRE_FIXTURE("Ballance/Gameplay.nmo");
    nmo_lua_runtime_t *runtime = nmo_lua_runtime_create();
    ASSERT_NOT_NULL(runtime);

    ASSERT_EQ(NMO_OK, nmo_lua_register_platform_bindings(runtime));
    assert_lua_ok(
        runtime,
        "local context = require('nmo.context')\n"
        "local document = require('nmo.document')\n"
        "local plan = require('nmo.plan')\n"
        "local ctx = context.create({ data_dir = '" NMO_TEST_DATA_DIR "' })\n"
        "local doc = document.load_file(ctx, '" NMO_TEST_DATA_FILE("Ballance/Gameplay.nmo") "')\n"
        "local ws = doc\n"
        "local p = plan.new()\n"
        "plan.add_node(p, 4969, '33B99F51-07D95C45', 'Lua Get Points')\n"
        "plan.add_node(p, 4969, '30ED1C6D-4A3B7067', 'Lua Set Points')\n"
        "plan.add_parameter(p, 4969, 'local', '5A5716FD-44E276D7', 'Lua Penalty')\n"
        "plan.add_operation(p, 4969, '67641171-6499077A',\n"
        "    { operation = 1, handle = 'output_param:Cell Value' },\n"
        "    { operation = 3, handle = 'parameter' })\n"
        "plan.connect_parameter(p, { operation = 4, handle = 'out' },\n"
        "    { operation = 2, handle = 'input_param:Value' })\n"
        "plan.add_behavior_link(p, 4969, { operation = 1, handle = 'output:Found' },\n"
        "    { operation = 2, handle = 'input:In' })\n"
        "local report = plan.execute(p, ws, { dry_run = true })\n"
        "assert(report.ok == true)\n"
        "assert(#report.operations == 6)\n"
        "assert(report.operations[4].op == 'add_operation')\n"
        "assert(report.operations[5].op == 'connect_parameter')\n"
        "assert(report.operations[5].result_id ~= 0)\n"
        "assert(report.operations[6].op == 'add_behavior_link')\n"
        "assert(report.operations[6].result_id ~= 0)\n");
    assert_lua_error_contains(
        runtime,
        "local plan = require('nmo.plan')\n"
        "plan.connect_parameter(plan.new(), { operation = 0, handle = 'out' }, 5)\n",
        "a step reference needs a positive operation and a handle");

    nmo_lua_runtime_destroy(runtime);
}

/* Model:edit() outside nmo script run: a plan of its own, run by commit(). */
TEST(lua_bindings_plan, model_edit_commits_on_a_document)
{
    TEST_REQUIRE_FIXTURE("Ballance/Gameplay.nmo");
    nmo_lua_runtime_t *runtime = nmo_lua_runtime_create();
    ASSERT_NOT_NULL(runtime);

    ASSERT_EQ(NMO_OK, nmo_lua_register_platform_bindings(runtime));
    assert_lua_ok(
        runtime,
        "local context = require('nmo.context')\n"
        "local document = require('nmo.document')\n"
        "local script = require('nmo.script')\n"
        "local ctx = context.create({ data_dir = '" NMO_TEST_DATA_DIR "' })\n"
        "local doc = document.load_file(ctx, '" NMO_TEST_DATA_FILE("Ballance/Gameplay.nmo") "')\n"
        "local ws = doc\n"
        "local m = script.model(ws)\n"
        "assert(m.catalog:block('Get Cell').pins[1].name == 'Row Index')\n"
        "assert(m.catalog:type('Integer') == m.catalog:type('int'))\n"
        "local energy = m:find{ kind = 'Script', name = 'Gameplay_Energy' }[1]\n"
        "local e = m:edit()\n"
        "local get = e:bb(energy, 'Get Cell', 'Lua Get', { ['Row Index'] = 0 })\n"
        "local half = e:op(energy, 'Division', get:pout('Cell Value'), e:param(energy, 'Integer', 'Two', 2))\n"
        "e:link(get:output('Found'), get:input('In'), 1)\n"
        "assert(tostring(half) == 'Division[6]')\n"
        "local report = e:commit(ws, { dry_run = true })\n"
        "assert(report.ok == true)\n"
        "assert(#report.operations == 7)\n"
        /* given no target, the targetable block acts on its script's owner */
        "assert(report.operations[2].op == 'remove_parameter')\n"
        "assert(report.operations[7].op == 'add_behavior_link')\n");

    nmo_lua_runtime_destroy(runtime);
}

/* set_parameter_type gives a new block's open input a type; positional
 * handles ("input_param#1") name ports that share or lack a name */
TEST(lua_bindings_plan, plan_retypes_and_names_ports_by_position)
{
    TEST_REQUIRE_FIXTURE("Ballance/Gameplay.nmo");
    nmo_lua_runtime_t *runtime = nmo_lua_runtime_create();
    ASSERT_NOT_NULL(runtime);
    ASSERT_EQ(NMO_OK, nmo_lua_register_platform_bindings(runtime));
    assert_lua_ok(
        runtime,
        "local context = require('nmo.context')\n"
        "local document = require('nmo.document')\n"
        "local script = require('nmo.script')\n"
        "local ctx = context.create({ data_dir = '" NMO_TEST_DATA_DIR "' })\n"
        "local doc = document.load_file(ctx, '" NMO_TEST_DATA_FILE("Ballance/Gameplay.nmo") "')\n"
        "local ws = doc\n"
        "local m = script.model(ws)\n"
        "local energy = m:find{ kind = 'Script', name = 'Gameplay_Energy' }[1]\n"
        "local e = m:edit()\n"
        "local test = e:bb(energy, 'Test')\n"
        "e:retype(test:pin(2), 'Integer')\n"
        "e:retype(test:pin(3), 'Integer')\n"
        "local n = e:param(energy, 'Integer', 'N', 3)\n"
        "e:connect(n, test:pin(2))\n"
        "e:connect(n, test:pin('B'))\n"
        "local report = e:commit(ws, { dry_run = true })\n"
        "assert(report.ok == true)\n"
        "assert(report.operations[2].op == 'set_parameter_type')\n");
    nmo_lua_runtime_destroy(runtime);
}

TEST(lua_bindings_plan, plan_fold_handles_errors_without_leaking_and_copies_labels)
{
    TEST_REQUIRE_FIXTURE("Ballance/base.cmo");
    nmo_lua_runtime_t *runtime = nmo_lua_runtime_create();
    ASSERT_NOT_NULL(runtime);
    ASSERT_EQ(NMO_OK, nmo_lua_register_platform_bindings(runtime));
    assert_lua_ok(
        runtime,
        "local context = require('nmo.context')\n"
        "local document = require('nmo.document')\n"
        "local plan = require('nmo.plan')\n"
        "local ctx = context.create()\n"
        "local doc = document.load_file(ctx, '" NMO_TEST_DATA_FILE("Ballance/base.cmo") "')\n"
        "local p = plan.new()\n"
        "local ok, err = pcall(plan.fold, p, 4692, { 'bad-id' }, '42414C07-10000007', 'Name')\n"
        "assert(not ok and type(err) == 'string')\n"
        "ok, err = pcall(plan.fold, p, 4692, { 2364 }, 'not-a-guid', 'Name')\n"
        "assert(not ok and type(err) == 'string')\n"
        "ok, err = pcall(plan.fold, p, 4692, { 2364 }, '42414C07-10000007', 'Name', { anchor = 'bad' })\n"
        "assert(not ok and type(err) == 'string')\n"
        "ok, err = pcall(plan.fold, p, 4692, { 2364 }, '42414C07-10000007', 'Name', {\n"
        "    inputs = { { old_index = 0, new_index = 0, label = 12345 } },\n"
        "})\n"
        "assert(not ok and type(err) == 'string')\n"
        "local dynamic_entry = setmetatable({ old_index = 0, new_index = 0 }, {\n"
        "    __index = function(_, key)\n"
        "        if key == 'label' then\n"
        "            return string.rep('In', 20)\n"
        "        end\n"
        "        return nil\n"
        "    end,\n"
        "})\n"
        "plan.fold(p, 4692, { 2364, 2208 }, '42414C07-10000007', 'Lua Fold Copied Label', {\n"
        "    anchor = 2364,\n"
        "    preserve_boundary = true,\n"
        "    inputs = { dynamic_entry, { old_index = 1, new_index = 1 } },\n"
        "})\n"
        "collectgarbage()\n"
        "local report = plan.execute(p, doc, { dry_run = true })\n"
        "assert(report.ok == true)\n");
    nmo_lua_runtime_destroy(runtime);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(lua_bindings_plan, plan_module_builds_edit_plan);
    REGISTER_TEST(lua_bindings_plan, plan_module_executes_dry_run);
    REGISTER_TEST(lua_bindings_plan, plan_module_executes_rename_io_dry_run);
    REGISTER_TEST(lua_bindings_plan, plan_execute_reports_probe_selector_analysis);
    REGISTER_TEST(lua_bindings_plan, plan_module_executes_behavior_link_dry_run);
    REGISTER_TEST(lua_bindings_plan, plan_module_executes_add_parameter_dry_run);
    REGISTER_TEST(lua_bindings_plan, plan_module_executes_add_operation_dry_run);
    REGISTER_TEST(lua_bindings_plan, plan_module_executes_parameter_value_dry_run);
    REGISTER_TEST(lua_bindings_plan, plan_module_executes_connect_parameter_to_handle_dry_run);
    REGISTER_TEST(lua_bindings_plan, plan_module_executes_parameter_writes_to_handle_dry_run);
    REGISTER_TEST(lua_bindings_plan, plan_parameter_value_accepts_manager_entry_policy);
    REGISTER_TEST(lua_bindings_plan, plan_manager_entry_reports_policy_path);
    REGISTER_TEST(lua_bindings_plan, plan_manager_entry_rejects_unknown_fields);
    REGISTER_TEST(lua_bindings_plan, plan_module_executes_fold_dry_run);
    REGISTER_TEST(lua_bindings_plan, plan_module_executes_fold_with_maps_dry_run);
    REGISTER_TEST(lua_bindings_plan, plan_steps_reference_what_earlier_steps_make);
    REGISTER_TEST(lua_bindings_plan, model_edit_commits_on_a_document);
    REGISTER_TEST(lua_bindings_plan, plan_retypes_and_names_ports_by_position);
    REGISTER_TEST(lua_bindings_plan, plan_fold_handles_errors_without_leaking_and_copies_labels);
TEST_MAIN_END()
