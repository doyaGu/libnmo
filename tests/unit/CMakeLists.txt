# Unit test macro
macro(add_unit_test name)
    add_executable(${name} ${name}.c)
    target_link_libraries(${name} PRIVATE nmo test_framework)
    target_compile_definitions(${name} PRIVATE NMO_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES SKIP_RETURN_CODE 77)
endmacro()

# Platform layer tests; a shared libnmo does not export the platform layer
add_unit_test(test_platform_console)
if(NMO_BUILD_SHARED)
    target_sources(test_platform_console PRIVATE "${PROJECT_SOURCE_DIR}/${NMO_PLATFORM_SOURCES}")
endif()

# Core layer tests
add_unit_test(test_allocator)
# The test asks for SIZE_MAX bytes and expects NULL; a sanitizer would abort instead.
set_tests_properties(test_allocator PROPERTIES ENVIRONMENT "ASAN_OPTIONS=allocator_may_return_null=1;MSAN_OPTIONS=allocator_may_return_null=1")
if(NMO_ENABLE_CHECKPOINTS)
    # Region layer: compiled into nmo_engine
    add_unit_test(test_memory_region)
    target_link_libraries(test_memory_region PRIVATE nmo_engine)
    if(TARGET yyjson AND NMO_BUILD_TOOLS)
        add_executable(test_run_pool_local test_run_pool_local.c
                       "${PROJECT_SOURCE_DIR}/cli/commands/nmo_run_pool_local.c")
        target_include_directories(test_run_pool_local PRIVATE "${PROJECT_SOURCE_DIR}/include")
        target_compile_definitions(test_run_pool_local PRIVATE NMO_HAS_CHECKPOINTS=1 NMO_HAS_CHECKPOINT_PROBE=1)
        target_link_libraries(test_run_pool_local PRIVATE test_framework yyjson nmo_lz4_objects)
        add_test(NAME test_run_pool_local COMMAND test_run_pool_local)

        add_executable(test_run_scheduler test_run_scheduler.c
                       "${PROJECT_SOURCE_DIR}/cli/commands/nmo_run_scheduler.c"
                       "${PROJECT_SOURCE_DIR}/cli/commands/nmo_run_pool_local.c"
                       "${PROJECT_SOURCE_DIR}/src/platform/threads.c")
        target_include_directories(test_run_scheduler PRIVATE
                                   "${PROJECT_SOURCE_DIR}/include"
                                   "${PROJECT_SOURCE_DIR}/src/platform")
        target_compile_definitions(test_run_scheduler PRIVATE NMO_HAS_CHECKPOINTS=1 NMO_HAS_CHECKPOINT_PROBE=1)
        target_link_libraries(test_run_scheduler PRIVATE test_framework yyjson nmo_lz4_objects Threads::Threads)
        add_test(NAME test_run_scheduler COMMAND test_run_scheduler)
    endif()
endif()
add_unit_test(test_arena)
add_unit_test(test_error)
add_unit_test(test_logger)
add_unit_test(test_guid)
add_unit_test(test_array)
add_unit_test(test_arena_array)
add_unit_test(test_bit_array)
add_unit_test(test_string)
add_unit_test(test_hash_table)
add_unit_test(test_indexed_map)
add_unit_test(test_hex)
add_unit_test(test_parse)

# IO layer tests
# IO interface and adapter tests
add_unit_test(test_io_memory)
add_unit_test(test_io_file)
add_unit_test(test_txn)
add_unit_test(test_txn_windows)
add_unit_test(test_txn_utf8)
add_executable(test_txn_faults test_txn_faults.c "${PROJECT_SOURCE_DIR}/src/io/txn.c")
target_link_libraries(test_txn_faults PRIVATE test_framework)
target_include_directories(test_txn_faults PRIVATE
    "${PROJECT_SOURCE_DIR}/include"
    "${PROJECT_SOURCE_DIR}/src"
    "${PROJECT_SOURCE_DIR}/tests")
add_test(NAME test_txn_faults COMMAND test_txn_faults)

# Format layer tests
add_unit_test(test_header)
add_unit_test(test_header1)
add_unit_test(test_object)
# Legacy hook-based manager API removed in runtime clean-break.
# add_unit_test(test_manager)
add_unit_test(test_object_ids)
add_unit_test(test_chunk)
add_unit_test(test_chunk_serialize)
add_unit_test(test_data_section_plan)
# Add new chunk API test
add_unit_test(test_chunk_api)
add_unit_test(test_chunk_helpers)
add_unit_test(test_chunk_id_remap)
add_unit_test(test_chunk_serialization)
add_unit_test(test_chunk_truncation)  # Phase 3: Truncated chunk safety tests
add_unit_test(test_chunk_raw_bitmap)
add_unit_test(test_chunk_encoded_bitmap)
add_unit_test(test_chunk_residue)
add_unit_test(test_fidelity_small_items)
add_unit_test(test_place_grid_behavior_gaps)
add_unit_test(test_animation_fidelity_gaps)
add_unit_test(test_texture_mesh_header_gaps)
add_unit_test(test_old_chunk_and_data_layouts)
add_unit_test(test_legacy_file_load)
add_unit_test(test_chunk_legacy_bitmap)
add_unit_test(test_interface_chunk)
add_unit_test(test_interface_edit)
add_unit_test(test_interface_view)
add_unit_test(test_obj_parser)
add_unit_test(test_image_utils)
add_unit_test(test_image_decode)
add_unit_test(test_stb_adapter)
add_unit_test(test_mesh_normals)

# Legacy schema layer tests (REMOVED)
# The legacy schema_v1 test sources have been deleted as part of the migration.
# New Phase 6 / type system suites replace their coverage.

# Schema v2 layer tests (Phase 5.5)
add_test(NAME test_type_registry COMMAND test_type_registry_exe)
add_executable(test_type_registry_exe type/test_type_registry.c)
target_link_libraries(test_type_registry_exe PRIVATE nmo test_framework)
target_include_directories(test_type_registry_exe PRIVATE 
    ${CMAKE_SOURCE_DIR}/tests
    ${CMAKE_SOURCE_DIR}/include
)

# Phase 6.1: Operation system tests
add_unit_test(test_operation_registry)
add_unit_test(test_builtin_operations)

# Phase 6.2: Dynamic type registration tests
add_unit_test(test_type_parser)
add_unit_test(test_string_registration)
add_unit_test(test_enum_flags)
add_unit_test(test_struct)
add_unit_test(test_dynamic_types_integration)
add_unit_test(test_advanced_struct)
add_unit_test(test_union_reflection)

# Phase 6.3: Type compatibility and conversion tests
add_unit_test(test_type_compatibility)

# Phase 6.4: String conversion and serialization tests
add_unit_test(test_type_string)
add_unit_test(test_type_view)

# Phase 6.6: Custom manager support tests
add_unit_test(test_custom_managers)

# Phase 6.7: Object types system tests
add_unit_test(test_object_types)
add_unit_test(test_object_types_conformance)
add_unit_test(test_object_serialization)
add_unit_test(test_objanim_controllers)

# Extension layer tests
add_unit_test(test_extension_registry)
add_unit_test(test_plugin_diagnostics)

# Session layer tests
add_unit_test(test_id_sanitizer)  # nmo_id_sanitize
add_unit_test(test_shadow_storage)  # Phase 1.2: Shadow blob preservation
add_unit_test(test_repository)
add_unit_test(test_object_repository)
add_unit_test(test_object_query)
add_unit_test(test_ref_query)
add_unit_test(test_object_index)  # Phase 5: Object indexing tests
add_unit_test(test_manager_registry)
add_unit_test(test_nmo_baseline)
# Set working directory to project root so data/ can be found
set_tests_properties(test_nmo_baseline PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
# Reference-resolver is internal in runtime clean-break.
# add_unit_test(test_reference_resolver)
# add_unit_test(test_document_reference_resolver)
# add_unit_test(test_save_pipeline)  # Uses old schema system - DISABLED
add_unit_test(test_deserializer_id_remap)
add_unit_test(test_document_basics)
add_unit_test(test_document_edit)
add_unit_test(test_object_edit_create)
add_unit_test(test_scene_edit)
add_unit_test(test_entity_edit)

# App layer tests (Phase 7)
# Public API / umbrella header smoke test
add_unit_test(test_public_api_smoke)
add_executable(python_abi_observer python_abi_observer.c)
target_include_directories(python_abi_observer PRIVATE "${PROJECT_SOURCE_DIR}/include")
add_unit_test(test_project_plan)
add_unit_test(test_project_validator)
add_unit_test(test_project_manifest_json)
add_unit_test(test_generated_project_validation)
add_unit_test(test_project_report_diff)
add_unit_test(test_scene_authoring)
add_unit_test(test_asset_authoring)
add_unit_test(test_asset_edit_obj_mesh)
add_unit_test(test_asset_edit_texture)
add_unit_test(test_animation_edit)
add_unit_test(test_sound_edit)
add_unit_test(test_lua_runtime)
add_unit_test(test_lua_bindings)
add_unit_test(test_lua_bindings_document)
add_unit_test(test_lua_bindings_runtime)
add_unit_test(test_lua_bindings_object)
add_unit_test(test_lua_bindings_type)
add_unit_test(test_lua_bindings_behavior)
add_unit_test(test_lua_bindings_plan)
add_unit_test(test_lua_bindings_format)
add_unit_test(test_lua_bindings_script)
add_unit_test(test_app_util)
target_link_libraries(test_app_util PRIVATE yyjson)
add_unit_test(test_chunk_inspect_api)
add_unit_test(test_document_stats_api)
add_unit_test(test_behavior_query)
add_unit_test(test_object_edit_api)
add_unit_test(test_object_summary_api)
target_link_libraries(test_object_summary_api PRIVATE yyjson)
add_unit_test(test_object_import_api)
add_unit_test(test_report_result)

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

if(TARGET nmo_engine)
    # What a run's host gives the engine (shared by the CLI and the web player)
    add_executable(test_run_host test_run_host.c ../../cli/nmo_run_host.c ../../cli/nmo_run_file_branch.c)
    target_link_libraries(test_run_host PRIVATE nmo_engine nmo test_framework)
    target_include_directories(test_run_host PRIVATE ../../cli)
    if(NMO_BUILD_SHARED)
        target_sources(test_run_host PRIVATE "${PROJECT_SOURCE_DIR}/${NMO_PLATFORM_SOURCES}")
    endif()
    add_test(NAME test_run_host COMMAND test_run_host)
endif()

# Parameter value decoding
add_unit_test(test_param_value)

# Script walker
add_unit_test(test_script_walker)

# Script edit graph
add_unit_test(test_script_edit_graph)
set_tests_properties(test_script_edit_graph PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
add_unit_test(test_edit_plan)
add_unit_test(test_edit_plan_carry)
add_unit_test(test_edit_plan_json)
target_link_libraries(test_edit_plan_json PRIVATE yyjson)
add_unit_test(test_semantic_validator)
set_tests_properties(test_semantic_validator PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
add_unit_test(test_probe_analyzer)
set_tests_properties(test_probe_analyzer PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
add_unit_test(test_script_edit_transaction)
add_unit_test(test_script_edit_interface)
add_unit_test(test_behavior_execute)
set_tests_properties(test_behavior_execute PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")

if(TARGET nmo_engine)
    # Behavior engine (nmo_engine) with the block packs; the graphs are built with script edits
    set(NMO_TEST_BB_PACKS nmo_bb_virtools nmo_bb_physics nmo_bb_terratools)
    add_unit_test(test_engine)
    target_link_libraries(test_engine PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_messages)
    target_link_libraries(test_engine_messages PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_arrays)
    target_link_libraries(test_engine_arrays PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_input)
    target_link_libraries(test_engine_input PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_media)
    target_sources(test_engine_media PRIVATE voice_abi3_consumer.c)
    target_link_libraries(test_engine_media PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_animation)
    target_link_libraries(test_engine_animation PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_animation_step)
    target_link_libraries(test_engine_animation_step PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_bezier)
    target_link_libraries(test_engine_bezier PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_scaleaxis)
    target_link_libraries(test_engine_scaleaxis PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_morph)
    target_link_libraries(test_engine_morph PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_composition)
    target_link_libraries(test_engine_composition PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_blend)
    target_link_libraries(test_engine_blend PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_keyed)
    target_link_libraries(test_engine_keyed PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_animation_lod)
    target_link_libraries(test_engine_animation_lod PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_character)
    target_link_libraries(test_engine_character PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_character_controller)
    target_link_libraries(test_engine_character_controller PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_kinematic)
    target_link_libraries(test_engine_kinematic PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_ik_position)
    target_link_libraries(test_engine_ik_position PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_character_goto)
    target_link_libraries(test_engine_character_goto PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_character_curve)
    target_link_libraries(test_engine_character_curve PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_enhanced_character_curve)
    target_link_libraries(test_engine_enhanced_character_curve PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_animation_binding)
    target_link_libraries(test_engine_animation_binding PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_animation_sync)
    target_link_libraries(test_engine_animation_sync PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_transition)
    target_link_libraries(test_engine_transition PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_curve)
    target_link_libraries(test_engine_curve PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_position_on_curve)
    target_link_libraries(test_engine_position_on_curve PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_curve_follow)
    target_link_libraries(test_engine_curve_follow PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_keep_distance)
    target_link_libraries(test_engine_keep_distance PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_rotate_around)
    target_link_libraries(test_engine_rotate_around PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_set_orientation)
    target_link_libraries(test_engine_set_orientation PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_camera_target)
    target_link_libraries(test_engine_camera_target PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_subsystems)
    target_link_libraries(test_engine_subsystems PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_dolly)
    target_link_libraries(test_engine_dolly PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_fov)
    target_link_libraries(test_engine_fov PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_billboard)
    target_link_libraries(test_engine_billboard PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_set_portal)
    target_link_libraries(test_engine_set_portal PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_portal_management)
    target_link_libraries(test_engine_portal_management PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_share_animation)
    target_link_libraries(test_engine_share_animation PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_local_matrix)
    target_link_libraries(test_engine_local_matrix PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_add_child)
    target_link_libraries(test_engine_add_child PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_translate)
    target_link_libraries(test_engine_translate PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_quaternion_orientation)
    target_link_libraries(test_engine_quaternion_orientation PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_get_euler)
    target_link_libraries(test_engine_get_euler PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_look_at_pos)
    target_link_libraries(test_engine_look_at_pos PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_set_scale)
    target_link_libraries(test_engine_set_scale PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_curve_properties)
    target_link_libraries(test_engine_curve_properties PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_control_point_properties)
    target_link_libraries(test_engine_control_point_properties PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_remove_control_point)
    target_link_libraries(test_engine_remove_control_point PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_add_control_point)
    target_link_libraries(test_engine_add_control_point PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_interface)
    target_link_libraries(test_engine_interface PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_strings)
    target_link_libraries(test_engine_strings PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_operations)
    target_link_libraries(test_engine_operations PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    if(NMO_ENABLE_X87_EMULATION)
        target_compile_definitions(test_engine_operations PRIVATE NMO_TEST_X87_EMULATION)
    endif()
    add_unit_test(test_engine_operation_functions)
    target_link_libraries(test_engine_operation_functions PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit yyjson)
    add_unit_test(test_engine_logics)
    target_link_libraries(test_engine_logics PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)

    add_unit_test(test_engine_lights)
    target_link_libraries(test_engine_lights PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)

    add_unit_test(test_engine_materials)
    target_link_libraries(test_engine_materials PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)

    add_unit_test(test_engine_camera_orbit)
    target_link_libraries(test_engine_camera_orbit PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)

    add_unit_test(test_engine_world_environments)
    target_link_libraries(test_engine_world_environments PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)

    add_unit_test(test_engine_narratives)
    target_link_libraries(test_engine_narratives PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)

    if(TARGET nmo_render_soft)
        add_unit_test(test_render_soft)
        target_link_libraries(test_render_soft PRIVATE nmo_render_soft)
    endif()
    # The same tests on the SDL_GPU backend; they skip where there is no GPU device.
    if(TARGET nmo_render_gpu)
        add_executable(test_render_gpu test_render_soft.c)
        target_link_libraries(test_render_gpu PRIVATE nmo test_framework nmo_render_gpu)
        target_compile_definitions(test_render_gpu PRIVATE NMO_SOURCE_DIR="${CMAKE_SOURCE_DIR}" RENDER_TEST_GPU=1)
        add_test(NAME test_render_gpu COMMAND test_render_gpu)
        set_tests_properties(test_render_gpu PROPERTIES SKIP_RETURN_CODE 77)
    endif()
    # The same tests on the GL3 backend; they skip where there is no GL context.
    # Under Emscripten SDL's video backend needs a browser's `window`/canvas, which
    # Node.js (ctest's emulator there) has neither: the offscreen context this test
    # opens crashes outright rather than failing gracefully, so build the library
    # (the web player's view uses it) but leave this unit test to a real browser.
    if(TARGET nmo_render_gl3 AND NOT EMSCRIPTEN)
        add_executable(test_render_gl3 test_render_soft.c)
        target_link_libraries(test_render_gl3 PRIVATE nmo test_framework nmo_render_gl3)
        target_compile_definitions(test_render_gl3 PRIVATE NMO_SOURCE_DIR="${CMAKE_SOURCE_DIR}" RENDER_TEST_GL3=1)
        add_test(NAME test_render_gl3 COMMAND test_render_gl3)
        set_tests_properties(test_render_gl3 PROPERTIES SKIP_RETURN_CODE 77)
    endif()

    add_unit_test(test_engine_sprites)
    target_link_libraries(test_engine_sprites PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)

    add_unit_test(test_engine_visuals)
    target_link_libraries(test_engine_visuals PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_calculator)
    target_link_libraries(test_engine_calculator PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_attributes)
    target_link_libraries(test_engine_attributes PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_tt)
    target_link_libraries(test_engine_tt PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_world_storage)
    target_link_libraries(test_world_storage PRIVATE nmo_engine)
    add_unit_test(test_engine_world)
    target_link_libraries(test_engine_world PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_toolbox)
    target_link_libraries(test_engine_toolbox PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_grids)
    target_link_libraries(test_engine_grids PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_mesh_modifiers)
    target_link_libraries(test_engine_mesh_modifiers PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_addons)
    target_link_libraries(test_engine_addons PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    if(NMO_ENABLE_CHECKPOINTS AND TARGET nmo_physics_ivp)
        target_link_libraries(test_engine_addons PRIVATE nmo_physics_ivp)
    endif()
    add_unit_test(test_engine_loading)
    target_link_libraries(test_engine_loading PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_transform)
    target_link_libraries(test_engine_transform PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_move_to)
    target_link_libraries(test_engine_move_to PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_mimic)
    target_link_libraries(test_engine_mimic PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_affine)
    target_link_libraries(test_engine_affine PRIVATE nmo_engine)
    add_unit_test(test_engine_static_core_only)
    target_link_libraries(test_engine_static_core_only PRIVATE nmo_engine)
    add_unit_test(test_engine_headers_standalone)
    target_link_libraries(test_engine_headers_standalone PRIVATE nmo_engine)
    if(TARGET nmo_bb_terratools)
        add_unit_test(test_engine_static_terratools)
        target_link_libraries(test_engine_static_terratools PRIVATE nmo_bb_terratools nmo_engine)
    endif()
    add_unit_test(test_engine_quaternion)
    target_link_libraries(test_engine_quaternion PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    add_unit_test(test_engine_copy)
    target_link_libraries(test_engine_copy PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    if(NOT EMSCRIPTEN AND NOT IOS)
        add_library(test_behavior_parameter_plugin MODULE ../fixtures/behavior_parameter_plugin.c)
        target_include_directories(test_behavior_parameter_plugin PRIVATE ${PROJECT_SOURCE_DIR}/include)
        target_compile_definitions(test_engine_copy PRIVATE
            NMO_TEST_PARAM_PLUGIN="$<TARGET_FILE:test_behavior_parameter_plugin>")
        add_dependencies(test_engine_copy test_behavior_parameter_plugin)
    endif()
    add_unit_test(test_engine_scene)
    target_link_libraries(test_engine_scene PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    if(TARGET nmo_view AND NOT EMSCRIPTEN)
        nmo_find_sdl3()
        add_unit_test(test_view_gamepads)
        target_link_libraries(test_view_gamepads PRIVATE nmo_view SDL3::SDL3 ${NMO_TEST_BB_PACKS} nmo_edit)
    endif()
    add_unit_test(test_engine_physics)
    target_link_libraries(test_engine_physics PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    if(NOT EMSCRIPTEN)
        add_unit_test(test_engine_physics_threads)
        target_link_libraries(test_engine_physics_threads PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    endif()
    if(NOT EMSCRIPTEN AND NOT IOS)
        add_library(test_physics_provider_plugin MODULE ../fixtures/physics_provider_plugin.c)
        target_include_directories(test_physics_provider_plugin PRIVATE ${PROJECT_SOURCE_DIR}/include)
        add_library(test_physics_provider_legacy MODULE ../fixtures/physics_provider_legacy.c)
        target_include_directories(test_physics_provider_legacy PRIVATE ${PROJECT_SOURCE_DIR}/include)
        add_unit_test(test_engine_physics_provider)
        target_link_libraries(test_engine_physics_provider PRIVATE
            ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit ${CMAKE_DL_LIBS})
        if(NMO_BUILD_SHARED)
            target_sources(test_engine_physics_provider PRIVATE "${PROJECT_SOURCE_DIR}/${NMO_PLATFORM_SOURCES}")
        endif()
        target_compile_definitions(test_engine_physics_provider PRIVATE
            NMO_TEST_PHYSICS_PROVIDER="$<TARGET_FILE:test_physics_provider_plugin>"
            NMO_TEST_PHYSICS_PROVIDER_LEGACY="$<TARGET_FILE:test_physics_provider_legacy>")
        add_dependencies(test_engine_physics_provider test_physics_provider_plugin test_physics_provider_legacy)
    endif()
    if(TARGET nmo_physics_ivp)
        add_unit_test(test_physics_ivp)
        target_link_libraries(test_physics_ivp PRIVATE nmo_physics_ivp ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
        # Compiles the provider in itself (its body records from a pool), so links libivp directly
        add_unit_test(test_physics_ivp_order)
        target_link_libraries(test_physics_ivp_order PRIVATE ivp ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
        if(NMO_ENABLE_CHECKPOINTS)
            target_sources(test_physics_ivp_order PRIVATE
                "${PROJECT_SOURCE_DIR}/src/physics_ivp/checkpoint.c"
                "${PROJECT_SOURCE_DIR}/src/physics_ivp/geometry_cache.c")
        endif()
        if(NMO_IVP_HAS_PHANTOM_ROLLBACK)
            target_compile_definitions(test_physics_ivp_order PRIVATE NMO_IVP_HAS_PHANTOM_ROLLBACK=1)
            add_executable(test_physics_ivp_buoyancy_fallback test_physics_ivp_order.c)
            target_link_libraries(test_physics_ivp_buoyancy_fallback PRIVATE
                ivp ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit nmo test_framework)
            if(NMO_ENABLE_CHECKPOINTS)
                target_sources(test_physics_ivp_buoyancy_fallback PRIVATE
                    "${PROJECT_SOURCE_DIR}/src/physics_ivp/checkpoint.c"
                    "${PROJECT_SOURCE_DIR}/src/physics_ivp/geometry_cache.c")
            endif()
            target_compile_definitions(test_physics_ivp_buoyancy_fallback PRIVATE
                NMO_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
                NMO_TEST_BUOYANCY_FALLBACK_ONLY=1)
            add_test(NAME test_physics_ivp_buoyancy_fallback COMMAND test_physics_ivp_buoyancy_fallback)
            set_tests_properties(test_physics_ivp_buoyancy_fallback PROPERTIES SKIP_RETURN_CODE 77)
        endif()
    endif()
endif()

# BB prototype registry (JSON loader now in nmo core)
add_unit_test(test_bb_registry)
set_tests_properties(test_bb_registry PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")

# Virtools data loading (param types + operations from JSON)
add_unit_test(test_virtools_types)
set_tests_properties(test_virtools_types PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
add_unit_test(test_virtools_data_files)
target_link_libraries(test_virtools_data_files PRIVATE yyjson)
set_tests_properties(test_virtools_data_files PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")

# Behavior ownership index
add_unit_test(test_behavior_index)
set_tests_properties(test_behavior_index PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")

# Stable behavior view facade
add_unit_test(test_behavior_view)

# Script model
add_unit_test(test_script_model)
set_tests_properties(test_script_model PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")

# Recursive behavior graph
add_unit_test(test_behavior_graph_recursive)
set_tests_properties(test_behavior_graph_recursive PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")

# Behavior rewrite planning
add_unit_test(test_behavior_rewrite)
set_tests_properties(test_behavior_rewrite PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")

# Typed parameter chain tracing
add_unit_test(test_param_chain)
set_tests_properties(test_param_chain PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")

# Context and document integration
add_unit_test(test_context_document)
add_unit_test(test_context_threadsafe)  # Thread-safety tests

# Phase 2.1: Dual-Track IO API tests
# Partial load profiles
add_unit_test(test_load_options)
set_tests_properties(test_load_options PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
add_unit_test(test_document_clone)
set_tests_properties(test_document_clone PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
add_unit_test(test_document_objects)
target_link_libraries(test_document_objects PRIVATE yyjson)
set_tests_properties(test_document_objects PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
add_unit_test(test_export_gltf)
target_link_libraries(test_export_gltf PRIVATE yyjson)
set_tests_properties(test_export_gltf PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")

# Runtime clean-break tests
add_unit_test(test_runtime_kernel)
add_unit_test(test_runtime_copy_delete)
add_unit_test(test_behavior_delete)
add_unit_test(test_bulk_destroy)
add_unit_test(test_delete_rollback)
add_unit_test(test_safe_detach_validation)
add_unit_test(test_document_ref_graph_cache)
add_unit_test(test_strict_load)
add_unit_test(test_count_field_metadata)
add_unit_test(test_strip_preview)
add_unit_test(test_manager_event_bus)
add_unit_test(test_type_runtime_hook_coverage)

# Phase 2.1: Memory-mapped IO tests
add_unit_test(test_io_mmap)

# Phase 2.4: DOM Comparison API tests
add_unit_test(test_comparison)
add_unit_test(test_object_diff)
add_unit_test(test_object_state_layout)
add_unit_test(test_object_state_create)
add_unit_test(test_section_schemas)

# Orphan reachability (mark-sweep via ref graph)
add_unit_test(test_orphan_reachability)
set_tests_properties(test_orphan_reachability PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")

# Tests of the optional components link them explicitly. Every other test links
# only the core library, which keeps the core free of edit, Lua and project
# code. The Lua and project components bring nmo_edit with them.
foreach(_nmo_test IN ITEMS
        test_behavior_execute test_behavior_rewrite test_edit_plan test_edit_plan_carry
        test_edit_plan_json test_probe_analyzer test_script_edit_interface
        test_script_edit_transaction test_semantic_validator)
    target_link_libraries(${_nmo_test} PRIVATE nmo_edit)
endforeach()
foreach(_nmo_test IN ITEMS
        test_lua_runtime test_lua_bindings test_lua_bindings_document
        test_lua_bindings_runtime test_lua_bindings_object
        test_lua_bindings_type test_lua_bindings_behavior
        test_lua_bindings_plan test_lua_bindings_format test_lua_bindings_script)
    target_link_libraries(${_nmo_test} PRIVATE nmo_lua)
endforeach()
foreach(_nmo_test IN ITEMS
        test_public_api_smoke test_project_plan test_project_validator
        test_project_manifest_json test_generated_project_validation
        test_project_report_diff test_scene_authoring test_asset_authoring)
    target_link_libraries(${_nmo_test} PRIVATE nmo_project)
endforeach()

if(TARGET nmo::flow)
    add_unit_test(test_flow)
    target_link_libraries(test_flow PRIVATE nmo::flow)
    if(TARGET nmo::bb_virtools)
        target_link_libraries(test_flow PRIVATE nmo::bb_virtools)
    endif()
    target_compile_definitions(test_flow PRIVATE
        NMO_FLOW_LIBRARY_DIR="${NMO_NEMOFLOW_SOURCE_DIR}/library")
endif()
