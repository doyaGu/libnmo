# ---------------------------------------------------------------------------
# Standalone tests with custom main(), sanitizer env, special source sets,
# static link gates, plugin fixtures, or optional third-party backends.
# ---------------------------------------------------------------------------

# Platform layer tests; a shared libnmo does not export the platform layer
add_unit_test(test_platform_console)
target_link_libraries(test_platform_console PRIVATE nmo_tool_platform)

add_unit_test(test_allocator)
# The test asks for SIZE_MAX bytes and expects NULL; a sanitizer would abort instead.
set_tests_properties(test_allocator PROPERTIES ENVIRONMENT "ASAN_OPTIONS=allocator_may_return_null=1;MSAN_OPTIONS=allocator_may_return_null=1")


add_executable(test_txn_faults test_txn_faults.c "${PROJECT_SOURCE_DIR}/src/io/txn.c")
target_link_libraries(test_txn_faults PRIVATE test_framework)
target_include_directories(test_txn_faults PRIVATE
    "${PROJECT_SOURCE_DIR}/include"
    "${PROJECT_SOURCE_DIR}/src"
    "${PROJECT_SOURCE_DIR}/tests")
add_test(NAME test_txn_faults COMMAND test_txn_faults)

# Schema v2 layer tests (Phase 5.5)
add_test(NAME test_type_registry COMMAND test_type_registry_exe)
add_executable(test_type_registry_exe type/test_type_registry.c)
target_link_libraries(test_type_registry_exe PRIVATE nmo test_framework)
target_include_directories(test_type_registry_exe PRIVATE
    ${PROJECT_SOURCE_DIR}/tests
    ${PROJECT_SOURCE_DIR}/include
)

add_executable(python_abi_observer python_abi_observer.c)
target_include_directories(python_abi_observer PRIVATE "${PROJECT_SOURCE_DIR}/include")

# Batch rename helpers (wildcard capture + template substitution)
# Compiles tool common sources directly; needs CLI support files for linkage.
add_executable(test_batch_rename test_batch_rename.c
    ../../cli/nmo_tool_common.c
    ../../cli/nmo_cli_common.c
    ../../cli/nmo_opt.c
    ../../cli/nmo_cli_output.c
    ../../cli/nmo_cli_json.c
    ../../cli/nmo_cli_record.c
)
target_link_libraries(test_batch_rename PRIVATE nmo test_framework yyjson)
target_include_directories(test_batch_rename PRIVATE ../../cli)
add_test(NAME test_batch_rename COMMAND test_batch_rename)

# CLI output records (nested objects, JSON splices, bare arrays)
add_executable(test_cli_record test_cli_record.c
    ../../cli/nmo_tool_common.c
    ../../cli/nmo_cli_common.c
    ../../cli/nmo_opt.c
    ../../cli/nmo_cli_output.c
    ../../cli/nmo_cli_json.c
    ../../cli/nmo_cli_record.c
)
target_link_libraries(test_cli_record PRIVATE nmo test_framework yyjson)
target_include_directories(test_cli_record PRIVATE ../../cli)
add_test(NAME test_cli_record COMMAND test_cli_record)

# ---------------------------------------------------------------------------
# Layer suites (keep tests of optional components in their own suite so core
# suites stay decoupled from edit, Lua, project, and engine libraries).
# ---------------------------------------------------------------------------

nmo_add_unit_suite(test_suite_core_format
    UNITS
        # Core & IO layer
        test_arena
        test_error
        test_logger
        test_guid
        test_array
        test_arena_array
        test_bit_array
        test_string
        test_hash_table
        test_indexed_map
        test_hex
        test_parse
        test_io_memory
        test_io_file
        test_txn
        test_txn_windows
        test_txn_utf8
        test_io_mmap
        # Format & interface layer
        test_header
        test_header1
        test_object
        test_object_ids
        test_chunk
        test_chunk_serialize
        test_data_section_plan
        test_chunk_api
        test_chunk_helpers
        test_chunk_serialization
        test_chunk_truncation
        test_chunk_raw_bitmap
        test_chunk_encoded_bitmap
        test_chunk_residue
        test_fidelity_small_items
        test_place_grid_behavior_gaps
        test_animation_fidelity_gaps
        test_texture_mesh_header_gaps
        test_old_chunk_and_data_layouts
        test_legacy_file_load
        test_chunk_legacy_bitmap
        test_interface_chunk
        test_interface_edit
        test_interface_view
        test_obj_parser
        test_image_utils
        test_image_decode
        test_stb_adapter
        test_mesh_normals
)
# UBSan can recover from a bad JPEG shift and still return a valid image.
set_tests_properties(test_stb_adapter test_chunk_encoded_bitmap PROPERTIES
    FAIL_REGULAR_EXPRESSION "runtime error:")
if(NMO_HAS_SYSTEM_ZLIB)
    target_sources(test_suite_core_format PRIVATE $<TARGET_OBJECTS:nmo_miniz_objects>)
endif()

nmo_add_unit_suite(test_suite_type_object
    LIBRARIES yyjson
    UNITS
        test_chunk_id_remap
        schemas/test_schema_behavior
        schemas/test_schema_managers
        schemas/test_schema_material
        schemas/test_schema_parameters
        schemas/test_schema_parameter_ops
        schemas/test_schema_camera_light
        schemas/test_schema_grid_layer
        schemas/test_schema_sprites
        schemas/test_schema_textures
        schemas/test_schema_curve
        schemas/test_schema_sound
        schemas/test_schema_entity3d
        schemas/test_schema_entity2d
        schemas/test_schema_beobject
        schemas/test_schema_place_group
        schemas/test_schema_level_scene
        schemas/test_schema_synchro
        schemas/test_schema_character
        schemas/test_schema_mesh_legacy
        schemas/test_schema_mesh_sections
        schemas/test_schema_patchmesh
        schemas/test_schema_animation
        test_operation_registry
        test_builtin_operations
        test_type_parser
        test_string_registration
        test_enum_flags
        test_struct
        test_dynamic_types_integration
        test_advanced_struct
        test_union_reflection
        test_type_compatibility
        test_type_string
        test_type_view
        test_custom_managers
        test_object_types
        test_object_types_conformance
        test_object_serialization
        test_objanim_controllers
        test_extension_registry
        test_plugin_diagnostics
        test_bb_registry
        test_virtools_types
        test_virtools_data_files
        test_count_field_metadata
        test_type_runtime_hook_coverage
        test_object_state_layout
        test_object_state_create
        test_section_schemas
)
foreach(_nmo_test IN ITEMS test_bb_registry test_virtools_types test_virtools_data_files)
    set_tests_properties(${_nmo_test} PROPERTIES WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
endforeach()

nmo_add_unit_suite(test_suite_document
    LIBRARIES yyjson
    UNITS
        test_id_sanitizer
        test_shadow_storage
        test_object_repository
        test_object_query
        test_ref_query
        test_object_index
        test_manager_registry
        test_nmo_baseline
        test_deserializer_id_remap
        test_document_basics
        test_document_edit
        test_object_edit_create
        test_scene_edit
        test_entity_edit
        test_asset_edit_obj_mesh
        test_mesh_optimize
        test_asset_edit_texture
        test_animation_edit
        test_sound_edit
        test_app_util
        test_chunk_inspect_api
        test_document_stats_api
        test_object_edit_api
        test_object_summary_api
        test_object_import_api
        test_report_result
        test_context_document
        test_context_threadsafe
        test_load_options
        test_document_clone
        test_document_build
        test_collection_load
        test_document_objects
        test_scene_query_raster
        test_export_gltf
        test_runtime_kernel
        test_runtime_copy_delete
        test_behavior_delete
        test_bulk_destroy
        test_delete_rollback
        test_safe_detach_validation
        test_document_ref_graph_cache
        test_strict_load
        test_strip_preview
        test_manager_event_bus
        test_comparison
        test_object_diff
        test_orphan_reachability
)
# With local fixtures, a path regression must not silently skip a subtest.
if(EXISTS "${PROJECT_SOURCE_DIR}/data/Ballance/base.cmo")
    set_tests_properties(test_orphan_reachability PROPERTIES FAIL_REGULAR_EXPRESSION "[[]SKIP[]]")
endif()
if(EXISTS "${PROJECT_SOURCE_DIR}/data/Ballance/P_Box.nmo")
    set_tests_properties(test_scene_query_raster PROPERTIES FAIL_REGULAR_EXPRESSION "[[]SKIP[]]")
endif()
if(NMO_HAS_SYSTEM_ZLIB)
    target_sources(test_suite_document PRIVATE $<TARGET_OBJECTS:nmo_miniz_objects>)
endif()
foreach(_nmo_test IN ITEMS
        test_nmo_baseline test_load_options test_document_clone test_document_build
        test_document_objects test_export_gltf)
    set_tests_properties(${_nmo_test} PROPERTIES WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
endforeach()

nmo_add_unit_suite(test_suite_edit
    LIBRARIES nmo_edit yyjson
    UNITS
        test_param_value
        test_script_walker
        test_script_edit_graph
        test_edit_plan
        test_edit_plan_report
        test_edit_plan_carry
        test_edit_plan_json
        test_semantic_validator
        test_probe_analyzer
        test_script_edit_transaction
        test_script_edit_interface
        test_behavior_execute
        test_behavior_index
        test_behavior_view
        test_behavior_query
        test_script_model
        test_behavior_graph_recursive
        test_behavior_rewrite
        test_param_chain
)
foreach(_nmo_test IN ITEMS
        test_script_edit_graph test_semantic_validator test_probe_analyzer
        test_behavior_execute test_behavior_index test_script_model
        test_behavior_graph_recursive test_behavior_rewrite test_param_chain)
    set_tests_properties(${_nmo_test} PROPERTIES WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
endforeach()

nmo_add_unit_suite(test_suite_lua
    LIBRARIES nmo_lua
    UNITS
        test_lua_runtime
        test_lua_bindings
        test_lua_bindings_document
        test_lua_bindings_runtime
        test_lua_bindings_object
        test_lua_bindings_type
        test_lua_bindings_behavior
        test_lua_bindings_plan
        test_lua_bindings_format
        test_lua_bindings_script
)

nmo_add_unit_suite(test_suite_project
    LIBRARIES nmo_project
    UNITS
        test_public_api_smoke
        test_project_plan
        test_project_validator
        test_project_manifest_json
        test_project_manifest_materials
        test_generated_project_validation
        test_project_report_diff
        test_scene_authoring
        test_asset_authoring
)

# NeMoFlow middleware tests (optional)
if(TARGET nmo::flow)
    add_unit_test(test_flow)
    target_link_libraries(test_flow PRIVATE nmo::flow)
    if(TARGET nmo::bb_virtools)
        target_link_libraries(test_flow PRIVATE nmo::bb_virtools)
    endif()
    target_compile_definitions(test_flow PRIVATE
        NMO_FLOW_LIBRARY_DIR="${NMO_NEMOFLOW_SOURCE_DIR}/library")
endif()
