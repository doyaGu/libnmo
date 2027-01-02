# API Documentation

Entry points by area. See [API Tiers](api-tiers.md) for which of these
are stable for long-lived callers and bindings.

## Context and Document

The primary entry points are `nmo_context_t` and `nmo_document_t`. A context owns the global
registries (type, extension, manager). A document is the one handle on a loaded file: it holds
the objects, the file state and the derived caches, and it is reference-counted in its own
allocator. A document changes only through an edit transaction, which journals every change
and commits or rolls back as a whole; a running engine borrows the document read-only
and keeps its mutable runtime state in `nmo_world_t`.

| Function                          | Purpose                                         | Header                              |
|-----------------------------------|-------------------------------------------------|-------------------------------------|
| `nmo_context_create()`            | Create a library context (owns registries)      | `include/object/nmo_context.h`      |
| `nmo_context_release()`           | Release context (atomic refcount)               | `include/object/nmo_context.h`      |
| `nmo_context_retain()`            | Retain context (atomic refcount)                | `include/object/nmo_context.h`      |
| `nmo_document_create()`           | Create an empty document (`nmo_document_desc_t`: allocator, arena block size, initial file info, `borrow_context`) | `include/document/nmo_document.h`   |
| `nmo_document_retain()` / `_release()` | Hold a document / let it go; the last release frees it | `include/document/nmo_document.h`   |
| `nmo_document_clone()`            | Copy a document's objects, keeping their IDs    | `include/document/nmo_document.h`   |
| `nmo_document_load_file()` / `_file_ex()` / `_memory()` / `_memory_ex()` | Load a file or memory buffer into a new document | `include/document/nmo_document_load.h` |
| `nmo_document_save_file()`        | Save document to file (two-phase commit)        | `include/document/nmo_document_save.h` |
| `nmo_document_get_repository()`   | Read the object repository (const)              | `include/document/nmo_document.h`   |
| `nmo_document_object_count()` / `_object_at()` / `_object_name()` | Walk the document's objects | `include/document/nmo_document_objects.h` |
| `nmo_document_edit_begin()` / `_commit()` / `_rollback()` | Open, commit or discard an edit transaction | `include/document/nmo_document_edit.h` |
| `nmo_document_edit_set_file_info()` and the `nmo_document_edit_*_included_file*()` functions | Change the file info and included files inside an edit | `include/document/nmo_document_edit.h` |
| `nmo_object_state_create()` / `nmo_object_state_copy()` | A new object's state, or a copy of an object's with its references mapped, made outside a document | `include/document/nmo_object_state_copy.h` |

Save modes (`include/document/nmo_save_options.h`): `NMO_SAVE_DEFAULT` reuses unchanged objects'
loaded chunks as-is and carries unmodeled sections, tails, and manager ints onto edited objects
(failing the save if unmodeled residue cannot be preserved); `NMO_SAVE_STRICT_FIDELITY` adds strict
validation that rejects saving (`NMO_ERR_VALIDATION_FAILED`, rolling back `obj->chunk`) when opaque
unmodeled residue without recorded ID offsets references remapped object IDs; `NMO_SAVE_REQUIRE_SCHEMA`
refuses raw chunk reuse and requires every object to serialize through its schema. Round-trip
equivalence is defined per object chunk modulo trailing zeroed padding dwords after strings, without
promising whole-container byte identity.

## Error Handling

All fallible public APIs return `nmo_status_t`. Success is `NMO_OK` (0).
Pointer-returning constructors return `NULL` on failure and set thread-local
last-error state.

```c
nmo_document_t *doc = NULL;
if (nmo_document_load_file(ctx, "missing.nmo", NULL, &doc) != NMO_OK) {
    printf("Error %d: %s (%s:%d)\n",
           nmo_last_error_code(),
           nmo_last_error_message(),
           nmo_last_error_file(),
           nmo_last_error_line());
}
```

Error codes are defined in `include/core/nmo_error.h`: `NMO_OK`,
`NMO_ERR_NOMEM`, `NMO_ERR_FILE_NOT_FOUND`, `NMO_ERR_TRUNCATED_CHUNK`,
`NMO_ERR_INVALID_SIGNATURE`, `NMO_ERR_UNSUPPORTED_VERSION`,
`NMO_ERR_CHECKSUM_MISMATCH`, and others.

| API                             | Header                     |
|---------------------------------|----------------------------|
| `nmo_last_error_code()`         | `include/core/nmo_error.h` |
| `nmo_last_error_message()`      | `include/core/nmo_error.h` |
| `nmo_last_error_file()`         | `include/core/nmo_error.h` |
| `nmo_last_error_chain_copy()`   | `include/core/nmo_error.h` |
| `NMO_RETURN_ERROR()`            | `include/core/nmo_error.h` |
| `NMO_RETURN_IF_ERROR()`         | `include/core/nmo_error.h` |
| `NMO_ENSURE()`                  | `include/core/nmo_error.h` |

## Chunk API

All chunk positions and sizes are in DWORDs (4 bytes), not bytes.

| Function                      | Purpose                                  | Header                              |
|-------------------------------|------------------------------------------|-------------------------------------|
| `nmo_chunk_create()`          | Create a new chunk (arena-backed)        | `include/format/nmo_chunk.h`        |
| `nmo_chunk_read_dword()`      | Read a DWORD from chunk                  | `include/format/nmo_chunk_api.h`    |
| `nmo_chunk_write_dword()`     | Write a DWORD to chunk                   | `include/format/nmo_chunk_api.h`    |
| `nmo_chunk_reserve_dwords()`  | Reserve a DWORD span for forward references; also `_reserve_u32()`, `_reserve_u64()` | `include/format/nmo_chunk_api.h` |
| `nmo_chunk_patch_dwords()`    | Patch a previously reserved span; also `_patch_u32()`, `_patch_u64()` | `include/format/nmo_chunk_api.h` |
| `nmo_chunk_compress()`        | Compress chunk data                      | `include/format/nmo_chunk_api.h`    |
| `nmo_chunk_decompress()`      | Decompress chunk data                    | `include/format/nmo_chunk_api.h`    |
| `nmo_chunk_index_collect_entries()` | Collect chunk index entries from a document | `include/chunk/nmo_chunk_index.h` |
| `nmo_chunk_index_build_map()` / `nmo_chunk_index_lookup()` | Build and query a chunk-pointer index | `include/chunk/nmo_chunk_index.h` |
| `nmo_inspector_dump_chunk()`  | Dump chunk structure                     | `include/chunk/nmo_chunk_inspect.h` |
| `nmo_inspector_validate_chunk()` | Validate chunk structure              | `include/chunk/nmo_chunk_inspect.h` |

Reserve returns a `nmo_chunk_patch_token_t`; pass it to the matching `patch` call once the value is known.

## Type System API

| Function                                  | Purpose                              | Header                              |
|-------------------------------------------|--------------------------------------|-------------------------------------|
| `nmo_type_query_find_by_guid()`           | O(1) type lookup by GUID             | `include/type/nmo_type_query.h`     |
| `nmo_type_registry_register_enum()`       | Register enum type                   | `include/type/nmo_dynamic_types.h`  |
| `nmo_type_registry_register_flags()`      | Register bitfield flags type         | `include/type/nmo_dynamic_types.h`  |
| `nmo_field_resolve_count()`               | Resolve reflected pointer-array count | `include/type/nmo_reflection.h`    |
| `nmo_operation_registry_execute()`        | Execute a typed operation            | `include/type/nmo_operation_system.h` |
| `nmo_type_value_to_string()`              | Convert typed value to string        | `include/type/nmo_type_string.h`    |
| `nmo_type_value_from_string()`            | Parse string to typed value          | `include/type/nmo_type_string.h`    |
| `nmo_type_guids_compatible()`             | Whether two types connect (CK's IsTypeCompatible: one derives from the other) | `include/type/nmo_type_system.h` |

Repeated fields stored as raw pointers must declare explicit count metadata
(`count_field_name` plus optional `count_multiplier`) through the reflection
schema. Consumers do not infer count fields from naming conventions.

## Object System

| Function                                | Purpose                                | Header                                       |
|-----------------------------------------|----------------------------------------|----------------------------------------------|
| `nmo_object_repository_add()`           | Add object (transfers ownership)       | `include/object/nmo_object_repository.h`     |
| `nmo_object_repository_find_by_id()`    | Lookup by object ID                    | `include/object/nmo_object_repository.h`     |
| `nmo_object_repository_take()`          | Take object (transfers ownership out)  | `include/object/nmo_object_repository.h`     |
| `nmo_object_repository_find_by_class()` | All objects of a class                 | `include/object/nmo_object_repository.h`     |
| `nmo_object_index_get_by_class()`       | O(1) lookup by class ID                | `include/object/nmo_object_index.h`          |
| `nmo_object_index_find_by_name()`       | O(1) lookup by name                    | `include/object/nmo_object_index.h`          |
| `nmo_object_index_find_by_guid()`       | O(1) lookup by GUID                    | `include/object/nmo_object_index.h`          |
| `nmo_object_edit_rename()`              | Rename an object (inside a document edit) | `include/object/nmo_object_edit.h`        |
| `nmo_object_edit_create()`              | Create a new object (inside a document edit) | `include/object/nmo_object_edit.h`     |
| `nmo_object_edit_copy()`                | Copy objects; a rollback removes the copies | `include/object/nmo_object_edit.h`      |
| `nmo_object_edit_destroy()`             | Destroy objects (and with `NMO_RUNTIME_REQUEST_CASCADE` their dependents) when the edit commits | `include/object/nmo_object_edit.h` |
| `nmo_script_edit_defer_destroy_objects()` | Delete objects when a script edit commits (`nmo_edit` library) | `include/edit/nmo_script_edit.h` |

The `nmo_object_edit_*` functions take a `nmo_document_edit_t`. Open one with
`nmo_document_edit_begin()` and finish it with `nmo_document_edit_commit()`
(`include/document/nmo_document_edit.h`); `nmo_document_edit_rollback()` discards it. The
repository a document gives out is const: objects change only through an edit, never by writing
to the repository directly (a running engine keeps and mutates its runtime objects in
`nmo_world_t` instead).

## Behavior and Script Layer

The read-side functions (graph, index, walk, query, parameter decoding, registry) are in the core
library. Edit plans, script edits, behavior execution and the probe analyzer are in the `nmo_edit`
library (CMake `nmo::edit`, pkg-config `libnmo-edit`); include `nmo_edit.h` and link it in
addition to `nmo`.

| Function                            | Purpose                                    | Header                                     |
|-------------------------------------|--------------------------------------------|--------------------------------------------|
| `nmo_behavior_graph_build()`        | Build a behavior graph (free with `nmo_behavior_graph_free()`) | `include/behavior/nmo_behavior_analyze.h` |
| `nmo_behavior_walk()`               | Depth-first walk of a behavior tree        | `include/behavior/nmo_behavior_analyze.h`  |
| `nmo_behavior_index_create()`       | Build parameter and link index             | `include/behavior/nmo_behavior_analyze.h`  |
| `nmo_behavior_analyze_dump_text()`  | Text dump of a full behavior tree          | `include/behavior/nmo_behavior_analyze.h`  |
| `nmo_behavior_query_collect_scripts()` | Discover all scripts in a document      | `include/behavior/nmo_behavior_query.h`    |
| `nmo_behavior_param_value_to_string()` | Decode a parameter value to text        | `include/behavior/nmo_behavior_view.h`     |
| `nmo_behavior_registry_find()`      | Look up Building Block prototype by GUID   | `include/extension/nmo_behavior_registry.h` |
| `nmo_edit_plan_create()`            | Create a new behavior edit plan            | `include/edit/nmo_edit_plan.h`         |
| `nmo_edit_plan_json_write()` / `nmo_edit_plan_json_read()` | Serialize / parse an edit plan as JSON | `include/edit/nmo_edit_plan_json.h` |
| `nmo_edit_plan_manifest_json_write()` | Write a plan with its input and output paths | `include/edit/nmo_edit_plan_json.h` |
| `nmo_behavior_execute()`            | Load a file, run an action, validate, save (or dry-run) | `include/edit/nmo_behavior_execute.h` |
| `nmo_script_edit_begin()`           | Start a script edit transaction (finish with `nmo_script_edit_commit()`) | `include/edit/nmo_script_edit.h` |
| `nmo_script_edit_add_node()`        | Add a node to a behavior                   | `include/edit/nmo_script_edit.h`       |
| `nmo_script_edit_add_io()`          | Add an IO to a behavior                    | `include/edit/nmo_script_edit.h`       |
| `nmo_script_edit_add_graph()`       | Add an empty behavior graph to a graph, or a script to an object with scripts | `include/edit/nmo_script_edit.h` |
| `nmo_object_edit_unbind_script()`, `nmo_object_edit_move_script()`, `nmo_object_edit_find_script_owner()` | Take a script off its owner's scripts, move it among them, find its owner | `include/object/nmo_object_edit.h` |
| `nmo_text_dup()` | The whole text a buffer-filling formatter writes, malloc'd (free()) | `include/core/nmo_string.h` |
| `nmo_behavior_param_value_dup()`, `nmo_script_model_param_value_dup()`, `nmo_script_model_param_datum_dup()`, `nmo_type_value_dup()`, `nmo_type_field_dup()`, `nmo_type_get_field_dup()` | Whole-text forms of the value formatters | `include/behavior/nmo_behavior_view.h`, `include/behavior/nmo_script_model.h`, `include/type/nmo_type_string.h` |
| `nmo_script_edit_copy_parameter_value()` | Copy a stored value (bytes, object, manager entry, sub-chunk) | `include/edit/nmo_script_edit.h` |
| `nmo_edit_plan_add_graph()`         | Plan step: an empty graph; later steps name it by its `"node"` handle | `include/edit/nmo_edit_plan.h` |
| `nmo_edit_plan_add_node_in()`, `_add_io_ex()`, `_add_behavior_link_ex()`, `_add_operation_ex()`, `_add_remove_io_ex()`, `_add_remove_parameter_ex()` | Plan steps whose graph, IO or parameter is an earlier step's handle | `include/edit/nmo_edit_plan.h` |
| `nmo_edit_plan_add_copy_parameter_value()` | Plan step: copy a stored value  | `include/edit/nmo_edit_plan.h`         |
| `nmo_edit_plan_add_copy_attributes()` / `nmo_script_edit_copy_attributes()` | Copy a behavior's flags, priority, class and version, or an input's enabled state | `include/edit/nmo_edit_plan.h`, `include/edit/nmo_script_edit.h` |
| `nmo_edit_plan_add_copy_interface()` / `nmo_script_edit_copy_interface()` | Give a copied subtree its original's editor layout | `include/edit/nmo_edit_plan.h`, `include/edit/nmo_script_edit.h` |
| `nmo_edit_plan_add_list_parameter()` / `nmo_script_edit_list_parameter()` | List a parameter among a behavior's own too (one a graph shows of a block's) | `include/edit/nmo_edit_plan.h`, `include/edit/nmo_script_edit.h` |
| `nmo_edit_plan_add_move_node()` / `nmo_script_edit_move_node()` | Put a node before another in its graph's order | `include/edit/nmo_edit_plan.h`, `include/edit/nmo_script_edit.h` |
| `nmo_edit_plan_add_set_parameter_object()` / `nmo_script_edit_set_parameter_object()` | Make a parameter that holds an object hold another, an id or an earlier step's handle | `include/edit/nmo_edit_plan.h`, `include/edit/nmo_script_edit.h` |
| `nmo_chunk_remap_object_ids_or()` | Remap a chunk's object ids, ids the table lacks becoming a given one | `include/format/nmo_chunk_api.h` |
| `nmo_interface_data_map_ids()` | Map every object id an editor layout names | `include/format/nmo_interface_chunk.h` |
| `nmo_probe_analyze_selector()`      | Analyze a behavior graph and select probe candidates | `include/edit/nmo_probe_analyzer.h` |

`nmo_behavior_execute()` executes an edit plan against a document, rather than running a Behavior
graph frame by frame (see [Behavior Engine](#behavior-engine) to run a Behavior graph). Its action
callback receives a `nmo_behavior_execution_t` that exposes the document and the script edit
transaction. Optional components attach their own per-execution state with
`nmo_behavior_execution_set_attachment()` / `_get_attachment()`; the Lua component uses this for
the runtime returned by `nmo_behavior_execution_lua_runtime()`.

## Behavior Engine

The behavior engine runs a file's behavior graphs frame by frame, as CK2's behavior manager does.
It lives in the `nmo_engine` library (CMake `nmo::engine`, pkg-config `libnmo-engine`); the
building block functions are packs of their own (`nmo::bb_virtools`, `nmo::bb_physics`,
`nmo::bb_terratools`), registered on an engine with
`nmo_bb_virtools_register()`, `nmo_bb_physics_register()` and `nmo_bb_terratools_register()`.
`nmo behavior run` is the CLI over it.

```c
nmo_engine_options_t options = nmo_engine_options_default();
nmo_engine_t *engine = NULL;
nmo_engine_create(document, &options, &engine);     // a loaded document, only read
nmo_bb_virtools_register(engine);                   // and the other packs
nmo_engine_start(engine, NMO_ENGINE_START_SCENE_DEFAULT);
for (int frame = 0; frame < 600; frame++) {
    nmo_engine_step(engine, 1000.0f / 60.0f);
}
nmo_engine_destroy(engine);
```

| Function                                   | Purpose                                                |
|--------------------------------------------|--------------------------------------------------------|
| `nmo_engine_create()` / `_destroy()` / `_start()` / `_step()` | Make an engine for a document, start its scripts, run a frame |
| `nmo_engine_set_trace()`                   | Receive every event: blocks executed, links, messages, activations |
| `nmo_engine_failure()`                     | Why a strict run stopped                               |
| `nmo_engine_frame()` / `_time()`           | The frame and the engine time                          |
| `nmo_engine_object_named()` / `_object_name()` | Objects by name, and names by id                   |
| `nmo_engine_array_row_count()` / `_array_get_cell()` and the other `nmo_engine_array_*()` | Data arrays as the run changed them |
| `nmo_engine_entity_world_matrix()`         | Where an entity is                                     |
| `nmo_engine_message_type()` / `_send_message()` | Send a message, as a host does                    |
| `nmo_engine_set_key()`                     | Hold a key down                                        |
| `nmo_engine_activate_script()`             | Switch a script                                        |
| `nmo_engine_param_value()` / `_set_param_value()` | Read or write the value a parameter holds now   |
| `nmo_engine_script_model()` / `_script_node()` | The script model of the files the engine runs      |
| `nmo_engine_behavior_flags()`              | A behavior's `CKBEHAVIOR_*` flags                      |
| `nmo_engine_behavior_path()`               | A behavior's path of names (`"Script/Graph/Get Cell(2)"`), the paths script models and patch anchors use |
| `nmo_engine_behavior_target()` / `_behavior_input_parameter()` | A behavior's target parameter, and its input parameters by position |

All of these functions are exposed through `include/engine/nmo_engine.h`, which re-includes
`include/engine/nmo_engine_diagnostics.h` (`nmo_engine_set_trace()`, `nmo_engine_failure()`),
`include/engine/nmo_engine_host.h` (`nmo_engine_set_key()` and host callbacks), and
`include/engine/nmo_engine_checkpoint.h`; direct runtime entity-component storage is declared in
`include/engine/nmo_world.h`.

## Project and Authoring

These functions live in the `nmo_project` library (CMake `nmo::project`, pkg-config
`libnmo-project`); include `nmo_project.h` and link it in addition to `nmo`.

| Function                              | Purpose                                  | Header                                        |
|---------------------------------------|------------------------------------------|-----------------------------------------------|
| `nmo_project_plan_create()`           | Create a new project plan                | `include/project/nmo_project_plan.h`          |
| `nmo_project_validate_plan()`         | Validate project plan                    | `include/project/nmo_project_validator.h`     |
| `nmo_project_report_init()` / `_init_with_allocator()` / `_dispose()` | Initialize (with optional custom/tracking allocator) and dispose execution reports | `include/project/nmo_project_executor.h` |
| `nmo_project_executor_execute_dry_run()` | Execute a plan without writing a file | `include/project/nmo_project_executor.h`      |
| `nmo_project_executor_execute_to_file()` | Execute a plan and save the result    | `include/project/nmo_project_executor.h`      |
| `nmo_project_manifest_json_read()`    | Parse a project manifest JSON into a plan | `include/project/nmo_project_manifest_json.h` |
| `nmo_project_plan_add_scene()`        | Add a scene to a plan                    | `include/project/nmo_scene_authoring.h`       |
| `nmo_project_plan_add_object_script()` | Add a script to an object in a plan     | `include/project/nmo_script_authoring.h`      |

## Lua Scripting

A standalone runtime, with the binding groups you choose registered into it:

These functions live in the `nmo_lua` library (CMake `nmo::lua`, pkg-config `libnmo-lua`);
include `nmo_lua.h` and link it in addition to `nmo`. It builds on `nmo_edit`, which comes with it.

```c
#include <nmo_lua.h>

nmo_lua_runtime_t *rt = nmo_lua_runtime_create();
nmo_lua_register_core_bindings(rt);
nmo_lua_register_type_bindings(rt);
// ... and any other nmo_lua_register_*_bindings() groups you need
nmo_lua_runtime_execute_string(rt, script_text);   // script_text: Lua source
nmo_lua_runtime_destroy(rt);
```

To run a script against a document with load, validate and save handled for you (this is what
`nmo script run` does), use `nmo_behavior_execute()` and fetch the runtime inside the action
callback with `nmo_behavior_execution_lua_runtime()` (declared in `lua/nmo_lua_behavior.h`; the
runtime is created on first use).

To analyze scripts, `nmo_lua_push_script_model()` pushes the script model of a document as Lua
tables, and `nmo_lua_runtime_execute_file()` runs a script file with arguments; see
[Analyzing Behavior Scripts with Lua](lua-script-analysis.md). The model's `edit()` collects an
edit of the file in an `nmo.plan` plan; to give a script a plan the caller owns and runs (as
`nmo script run` gives its own), push it with `nmo_lua_push_edit_plan_borrowed()` and invalidate
the scope before running the plan. See [Editing Behavior Scripts with Lua](lua-script-editing.md).

| Function                                  | Header                           |
|-------------------------------------------|----------------------------------|
| `nmo_lua_runtime_create()`                | `include/lua/nmo_lua_runtime.h`  |
| `nmo_lua_runtime_destroy()`               | `include/lua/nmo_lua_runtime.h`  |
| `nmo_lua_runtime_execute_string()`        | `include/lua/nmo_lua_runtime.h`  |
| `nmo_lua_runtime_execute_file()` / `_execute_buffer()` | `include/lua/nmo_lua_runtime.h`  |
| `nmo_lua_runtime_state()`                 | `include/lua/nmo_lua_runtime.h`  |
| `nmo_lua_runtime_register_module()`       | `include/lua/nmo_lua_runtime.h`  |
| `nmo_behavior_execution_lua_runtime()`    | `include/lua/nmo_lua_behavior.h` |
| `nmo_lua_register_core_bindings()` and the other `nmo_lua_register_*_bindings()` (context, document, runtime, object, type, behavior, plan, format, script, platform) | `include/lua/nmo_lua_bindings.h` |
| `nmo_lua_handle_scope_create()` / `_retain()` / `_release()` / `_invalidate()` | `include/lua/nmo_lua_handles.h`  |
| `nmo_lua_push_script_model()`             | `include/lua/nmo_lua_script.h`   |
| `nmo_lua_push_edit_plan_borrowed()`       | `include/lua/nmo_lua_script.h`   |

## Extension System

| Function                          | Purpose                               | Header                                       |
|-----------------------------------|---------------------------------------|----------------------------------------------|
| `nmo_extension_registry_register_static()` | Register static plugins          | `include/extension/nmo_extension_registry.h` |
| `nmo_extension_registry_load_library()` | Load a DLL/shared library plugin    | `include/extension/nmo_extension_registry.h` |
| `nmo_extension_registry_unload_by_guid()` | Unload a plugin by GUID           | `include/extension/nmo_extension_registry.h` |
| `nmo_extension_host_get_api()`    | Get host ABI for plugin integration   | `include/extension/nmo_extension_host.h`     |
| `nmo_virtools_load_data_dir()` / `_strict()` / `nmo_virtools_validate_data_dir()` | Load partial Virtools JSON catalogs (compat), or strictly validate catalog completeness and cross-references with `nmo_virtools_catalog_report_t` | `include/extension/nmo_virtools_loader.h` |

## CMake Package Components and Targets

`find_package(libnmo 0.3 CONFIG ...)` checks `TARGET nmo::<component>` for every component listed in `COMPONENTS` / `OPTIONAL_COMPONENTS` and sets `libnmo_<component>_FOUND` before `check_required_components(libnmo)`. Unsupported component names leave `libnmo_<component>_FOUND` false and fail `REQUIRED` discovery.

| Component name | Imported target | Availability condition |
|----------------|-----------------|------------------------|
| `nmo`          | `nmo::nmo`      | Always installed |
| `edit`         | `nmo::edit`     | Always installed |
| `lua`          | `nmo::lua`      | Always installed (links `nmo::edit`) |
| `project`      | `nmo::project`  | Always installed (links `nmo::edit`) |

The behavior engine (`nmo::engine`, `nmo::ck2_bridge`, ...) and building block packs (`nmo::bb_virtools`, `nmo::bb_physics`, `nmo::bb_terratools`) live in the sibling `nmo-engine` and `nmo-bb` packages. When requested through `find_package(libnmo ... COMPONENTS ...)` or `OPTIONAL_COMPONENTS`, `libnmoConfig.cmake` forwards to `find_package(nmo-engine CONFIG QUIET ...)` or `find_package(nmo-bb CONFIG QUIET ...)` and sets `libnmo_<component>_FOUND` accordingly.

