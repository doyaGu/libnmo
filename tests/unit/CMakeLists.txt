# Unit test macro (for standalone binaries with custom link/build/runtime constraints)
macro(add_unit_test name)
    add_executable(${name} ${name}.c)
    target_link_libraries(${name} PRIVATE nmo test_framework)
    target_compile_definitions(${name} PRIVATE NMO_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES SKIP_RETURN_CODE 77)
endmacro()

# Grouped unit suite helper: compiles many TEST_MAIN_BEGIN/END unit test files
# into one binary while preserving every individual CTest name via --unit <name>.
function(nmo_add_unit_suite suite_target)
    cmake_parse_arguments(ARG "" "" "UNITS;LIBRARIES" ${ARGN})
    set(_sources "")
    set(_decls "")
    set(_entries "")
    foreach(_unit IN LISTS ARG_UNITS)
        set(_src "${CMAKE_CURRENT_SOURCE_DIR}/${_unit}.c")
        string(MAKE_C_IDENTIFIER "${_unit}" _unit_id)
        get_filename_component(_test_name "${_unit}" NAME)
        list(APPEND _sources "${_src}")
        set_source_files_properties("${_src}" PROPERTIES
            COMPILE_DEFINITIONS "NMO_UNIT_SUITE_ENTRY=nmo_unit_entry_${_unit_id}")
        string(APPEND _decls "extern void nmo_unit_entry_${_unit_id}(void);\n")
        string(APPEND _entries "    { \"${_test_name}\", nmo_unit_entry_${_unit_id} },\n")
    endforeach()

    set(_main_c "${CMAKE_CURRENT_BINARY_DIR}/generated/${suite_target}_main.c")
    file(GENERATE OUTPUT "${_main_c}" CONTENT
"#include \"test_framework.h\"
#include <stddef.h>
#include <stdio.h>
#include <string.h>

${_decls}
typedef struct {
    const char *name;
    void (*entry)(void);
} nmo_unit_suite_entry_t;

static const nmo_unit_suite_entry_t k_suite_entries[] = {
${_entries}};

int main(int argc, char **argv) {
    const char *selected = NULL;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], \"--list\") == 0) {
            size_t count = sizeof(k_suite_entries) / sizeof(k_suite_entries[0]);
            for (size_t j = 0; j < count; ++j) {
                printf(\"%s\\n\", k_suite_entries[j].name);
            }
            return 0;
        }
        if (strcmp(argv[i], \"--unit\") == 0 && i + 1 < argc) {
            selected = argv[++i];
        } else {
            fprintf(stderr, \"Usage: %s [--unit <name> | --list]\\n\", argv[0]);
            return 2;
        }
    }
    size_t count = sizeof(k_suite_entries) / sizeof(k_suite_entries[0]);
    if (selected != NULL) {
        for (size_t j = 0; j < count; ++j) {
            if (strcmp(k_suite_entries[j].name, selected) == 0) {
                k_suite_entries[j].entry();
                return test_framework_run();
            }
        }
        fprintf(stderr, \"Unknown unit '%s' in %s\\n\", selected, argv[0]);
        return 2;
    }
    int overall = 0;
    for (size_t j = 0; j < count; ++j) {
        k_suite_entries[j].entry();
        int rc = test_framework_run();
        if (rc != 0 && rc != TEST_EXIT_CODE_SKIPPED) {
            overall = rc;
        }
    }
    return overall;
}
")

    add_executable(${suite_target} ${_sources} "${_main_c}")
    target_link_libraries(${suite_target} PRIVATE nmo test_framework ${ARG_LIBRARIES})
    target_compile_definitions(${suite_target} PRIVATE NMO_SOURCE_DIR="${CMAKE_SOURCE_DIR}")

    foreach(_unit IN LISTS ARG_UNITS)
        get_filename_component(_test_name "${_unit}" NAME)
        add_test(NAME ${_test_name} COMMAND ${suite_target} --unit ${_test_name})
        set_tests_properties(${_test_name} PROPERTIES SKIP_RETURN_CODE 77)
    endforeach()
endfunction()

# ---------------------------------------------------------------------------
# Standalone tests with custom main(), sanitizer env, special source sets,
# static link gates, plugin fixtures, or optional third-party backends.
# ---------------------------------------------------------------------------

# Platform layer tests; a shared libnmo does not export the platform layer
add_unit_test(test_platform_console)
if(NMO_BUILD_SHARED)
    target_sources(test_platform_console PRIVATE "${PROJECT_SOURCE_DIR}/${NMO_PLATFORM_SOURCES}")
endif()

add_unit_test(test_allocator)
# The test asks for SIZE_MAX bytes and expects NULL; a sanitizer would abort instead.
set_tests_properties(test_allocator PROPERTIES ENVIRONMENT "ASAN_OPTIONS=allocator_may_return_null=1;MSAN_OPTIONS=allocator_may_return_null=1")

if(NMO_ENABLE_CHECKPOINTS)
    add_executable(test_sim_pool test_sim_pool.c)
    target_link_libraries(test_sim_pool PRIVATE nmo_sim_pool test_framework nmo)
    add_test(NAME test_sim_pool COMMAND test_sim_pool)
    set_tests_properties(test_sim_pool PROPERTIES LABELS "simulation_pool")
    # Region layer: compiled into nmo_engine
    if(NMO_COW_ENABLED)
        add_unit_test(test_engine_graph_snapshot)
        target_link_libraries(test_engine_graph_snapshot PRIVATE nmo_engine)
    endif()
    add_unit_test(test_memory_region)
    target_link_libraries(test_memory_region PRIVATE nmo_engine)
    if(TARGET yyjson AND NMO_BUILD_TOOLS)
        add_executable(test_run_pool_local test_run_pool_local.c
                       "${PROJECT_SOURCE_DIR}/cli/commands/nmo_run_pool_local.c")
        target_include_directories(test_run_pool_local PRIVATE "${PROJECT_SOURCE_DIR}/include")
        target_compile_definitions(test_run_pool_local PRIVATE NMO_HAS_CHECKPOINTS=1 NMO_HAS_CHECKPOINT_PROBE=1)
        if(NMO_COW_ENABLED)
            target_compile_definitions(test_run_pool_local PRIVATE NMO_COW_ENABLED=1)
        endif()
        target_link_libraries(test_run_pool_local PRIVATE nmo_sim_pool test_framework yyjson)
        add_test(NAME test_run_pool_local COMMAND test_run_pool_local)

        add_executable(test_run_scheduler test_run_scheduler.c
                       "${PROJECT_SOURCE_DIR}/cli/commands/nmo_run_scheduler.c"
                       "${PROJECT_SOURCE_DIR}/cli/commands/nmo_run_scheduler_cost.c"
                       "${PROJECT_SOURCE_DIR}/cli/commands/nmo_run_pool_local.c"
                       "${PROJECT_SOURCE_DIR}/src/platform/threads.c")
        target_include_directories(test_run_scheduler PRIVATE
                                   "${PROJECT_SOURCE_DIR}/include"
                                   "${PROJECT_SOURCE_DIR}/src/platform")
        target_compile_definitions(test_run_scheduler PRIVATE NMO_HAS_CHECKPOINTS=1 NMO_HAS_CHECKPOINT_PROBE=1)
        if(NMO_COW_ENABLED)
            target_compile_definitions(test_run_scheduler PRIVATE NMO_COW_ENABLED=1)
        endif()
        target_link_libraries(test_run_scheduler PRIVATE nmo_sim_pool test_framework yyjson Threads::Threads)
        add_test(NAME test_run_scheduler COMMAND test_run_scheduler)
        set_tests_properties(test_run_pool_local test_run_scheduler PROPERTIES LABELS "simulation_pool")
    endif()
endif()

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
    ${CMAKE_SOURCE_DIR}/tests
    ${CMAKE_SOURCE_DIR}/include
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
    set_tests_properties(${_nmo_test} PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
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
    set_tests_properties(${_nmo_test} PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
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
    set_tests_properties(${_nmo_test} PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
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

# ---------------------------------------------------------------------------
# Engine, physics, render, view, and flow tests (optional)
# ---------------------------------------------------------------------------

if(TARGET nmo_engine)
    add_executable(test_engine_contract ../package_consumer/engine_contract.c)
    target_link_libraries(test_engine_contract PRIVATE nmo_engine)
    target_compile_definitions(test_engine_contract PRIVATE LIBNMO_DATA_DIR="${PROJECT_SOURCE_DIR}/data")
    add_test(NAME test_engine_contract COMMAND test_engine_contract
        "${CMAKE_CURRENT_BINARY_DIR}/engine-contract.nmo")

    # What a run's host gives the engine (shared by the CLI and the web player)
    add_executable(test_run_host test_run_host.c ../../cli/nmo_run_host.c ../../cli/nmo_run_file_branch.c)
    target_link_libraries(test_run_host PRIVATE nmo_engine nmo test_framework)
    target_include_directories(test_run_host PRIVATE ../../cli)
    if(NMO_BUILD_SHARED)
        target_sources(test_run_host PRIVATE "${PROJECT_SOURCE_DIR}/${NMO_PLATFORM_SOURCES}")
    endif()
    add_test(NAME test_run_host COMMAND test_run_host)

    # Behavior engine (nmo_engine) with the block packs; the graphs are built with script edits
    set(NMO_TEST_BB_PACKS nmo_bb_virtools nmo_bb_physics nmo_bb_terratools)

    set(_engine_suite_units
        test_engine
        test_engine_messages
        test_engine_arrays
        test_engine_array_columns
        test_engine_input
        test_engine_animation
        test_engine_animation_step
        test_engine_bezier
        test_engine_scaleaxis
        test_engine_morph
        test_engine_composition
        test_engine_blend
        test_engine_keyed
        test_engine_animation_lod
        test_engine_character
        test_engine_character_controller
        test_engine_kinematic
        test_engine_ik_position
        test_engine_character_goto
        test_engine_character_curve
        test_engine_enhanced_character_curve
        test_engine_animation_binding
        test_engine_animation_sync
        test_engine_transition
        test_engine_curve
        test_engine_position_on_curve
        test_engine_curve_follow
        test_engine_keep_distance
        test_engine_rotate_around
        test_engine_set_orientation
        test_engine_camera_target
        test_engine_subsystems
        test_engine_io_pulses
        test_engine_dolly
        test_engine_fov
        test_engine_billboard
        test_engine_set_portal
        test_engine_portal_management
        test_engine_share_animation
        test_engine_local_matrix
        test_engine_add_child
        test_engine_translate
        test_engine_quaternion_orientation
        test_engine_get_euler
        test_engine_look_at_pos
        test_engine_set_scale
        test_engine_curve_properties
        test_engine_control_point_properties
        test_engine_remove_control_point
        test_engine_add_control_point
        test_engine_interface
        test_engine_strings
        test_engine_logics
        test_engine_block_edits
        test_engine_lights
        test_engine_materials
        test_engine_camera_orbit
        test_engine_world_environments
        test_engine_narratives
        test_engine_sprites
        test_engine_visuals
        test_engine_calculator
        test_engine_attributes
        test_engine_tt
        test_engine_tt_database
        test_engine_tt_geometry
        test_engine_tt_render
        test_engine_tt_interface
        test_engine_world
        test_engine_toolbox
        test_engine_grids
        test_engine_mesh_modifiers
        test_engine_loading
        test_engine_transform
        test_engine_entity_pose
        test_engine_sound_replay
        test_tt_extra_motion
        test_engine_move_to
        test_engine_mimic
        test_engine_quaternion
        test_engine_scene
        test_engine_lifecycle
        test_engine_runtime_opt
        test_engine_vm_runtime
        test_engine_particle_evolution
        test_engine_vm
        test_engine_export
        test_engine_export_graph
        test_engine_export_manager
        test_engine_export_scene
        test_engine_export_sidecars
        test_engine_export_subset
        test_engine_physics
    )
    if(NOT EMSCRIPTEN)
        list(APPEND _engine_suite_units test_engine_physics_threads)
    endif()

    nmo_add_unit_suite(test_suite_engine
        LIBRARIES ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit
        UNITS ${_engine_suite_units}
    )
    set_tests_properties(test_engine_export test_engine_export_graph test_engine_export_manager test_engine_export_scene
        test_engine_export_sidecars test_engine_export_subset
        PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")

    # Standalone engine tests (custom sources, defs, static link gates, plugins, render, physics)
    add_unit_test(test_engine_media)
    target_sources(test_engine_media PRIVATE voice_abi3_consumer.c)
    target_link_libraries(test_engine_media PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)

    add_unit_test(test_engine_operations)
    target_link_libraries(test_engine_operations PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    if(NMO_ENABLE_X87_EMULATION)
        target_compile_definitions(test_engine_operations PRIVATE NMO_TEST_X87_EMULATION)
    endif()

    add_unit_test(test_engine_operation_functions)
    target_link_libraries(test_engine_operation_functions PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit yyjson)

    if(TARGET nmo_render)
        add_unit_test(test_render_math)
        target_link_libraries(test_render_math PRIVATE nmo_render)
    endif()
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

    add_unit_test(test_world_storage)
    target_link_libraries(test_world_storage PRIVATE nmo_engine)

    add_unit_test(test_engine_addons)
    target_link_libraries(test_engine_addons PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    if(NMO_ENABLE_CHECKPOINTS AND TARGET nmo_physics_ivp)
        target_link_libraries(test_engine_addons PRIVATE nmo_physics_ivp)
    endif()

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

    add_unit_test(test_engine_copy_delays)
    target_link_libraries(test_engine_copy_delays PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)

    add_unit_test(test_engine_param_trace)
    target_link_libraries(test_engine_param_trace PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)

    add_unit_test(test_engine_copy)
    target_link_libraries(test_engine_copy PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
    if(NOT EMSCRIPTEN AND NOT IOS)
        add_library(test_behavior_parameter_plugin MODULE ../fixtures/behavior_parameter_plugin.c)
        target_include_directories(test_behavior_parameter_plugin PRIVATE ${PROJECT_SOURCE_DIR}/include)
        target_compile_definitions(test_engine_copy PRIVATE
            NMO_TEST_PARAM_PLUGIN="$<TARGET_FILE:test_behavior_parameter_plugin>")
        add_dependencies(test_engine_copy test_behavior_parameter_plugin)
    endif()

    if(TARGET nmo_view AND NOT EMSCRIPTEN)
        nmo_find_sdl3()
        add_unit_test(test_view_gamepads)
        target_link_libraries(test_view_gamepads PRIVATE nmo_view SDL3::SDL3 ${NMO_TEST_BB_PACKS} nmo_edit)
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
        if(NMO_ENABLE_CHECKPOINTS AND NMO_IVP_HANDLE_WORLD AND NOT EMSCRIPTEN)
            add_unit_test(test_physics_ivp_world)
            target_link_libraries(test_physics_ivp_world PRIVATE nmo_physics_ivp ivp)
            target_compile_definitions(test_physics_ivp_world PRIVATE NMO_IVP_HANDLE_WORLD=1)
        endif()
        target_link_libraries(test_physics_ivp PRIVATE nmo_physics_ivp ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
        # Compiles the provider in itself (its body records from a pool), so links libivp directly
        add_unit_test(test_physics_ivp_order)
        target_link_libraries(test_physics_ivp_order PRIVATE ivp ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
        if(NMO_IVP_HAS_OPTIONAL_COUNTER)
            target_compile_definitions(test_physics_ivp_order PRIVATE NMO_IVP_HAS_OPTIONAL_COUNTER=1)
        endif()
        if(NMO_ENABLE_CHECKPOINTS)
            target_compile_definitions(test_physics_ivp_order PRIVATE
                $<$<BOOL:${NMO_IVP_QBVH}>:NMO_IVP_QBVH=1>)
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
                target_compile_definitions(test_physics_ivp_buoyancy_fallback PRIVATE
                    $<$<BOOL:${NMO_IVP_QBVH}>:NMO_IVP_QBVH=1>)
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

if(TARGET nmo::flow)
    add_unit_test(test_flow)
    target_link_libraries(test_flow PRIVATE nmo::flow)
    if(TARGET nmo::bb_virtools)
        target_link_libraries(test_flow PRIVATE nmo::bb_virtools)
    endif()
    target_compile_definitions(test_flow PRIVATE
        NMO_FLOW_LIBRARY_DIR="${NMO_NEMOFLOW_SOURCE_DIR}/library")
endif()
