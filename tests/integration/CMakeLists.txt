if(UNIX)
    add_compile_definitions(_POSIX_C_SOURCE=200809L)
endif()

# Integration test macro
macro(add_integration_test name)
    add_executable(${name} ${name}.c)
    target_link_libraries(${name} PRIVATE nmo test_framework)
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES SKIP_RETURN_CODE 77)
endmacro()

# Integration tests
# Phase 2: File I/O round-trip test (NEW - verifies complete load/save pipeline)
add_integration_test(test_file_roundtrip)

# Phase 2.1: MMAP load strategy integration test
add_integration_test(test_mmap_load)

# Existing tests
add_integration_test(test_data_roundtrip)
add_integration_test(test_file_io)

# Phase 3A: Reference file compatibility test (ALL real Virtools files)
add_integration_test(test_all_reference_files)

# Phase 5+: Real file roundtrip with schema-based serialization
add_integration_test(test_real_file_roundtrip)

# Byte-level check: every object chunk of the corpus survives save and reload
add_integration_test(test_corpus_chunk_roundtrip)
add_integration_test(test_corpus_state_copy)
add_integration_test(test_fidelity_save)
add_integration_test(test_file_checksum)

# Decoded corpus values satisfy what the engine guarantees
add_integration_test(test_corpus_invariants)
add_integration_test(test_corpus_semantics_media)
add_integration_test(test_corpus_semantics_geometry)
add_integration_test(test_corpus_semantics_scene)
add_integration_test(test_corpus_semantics_behavior)

# Phase 4: CKBehavior historical regression fixtures (Nop1/Nop2)
add_integration_test(test_behavior_roundtrip_regression)

# Phase 3: Declarative registration system integration test (OLD SCHEMA - DISABLED)
# This test uses the old schema system which has been removed
# add_integration_test(test_macro_integration)

# Phase 5.6: Schema v2 plugin and metadata integration tests
add_integration_test(test_cascade_deletion)
add_integration_test(test_specialized_metadata)
add_integration_test(test_type_invalidation)

# Phase 6.7: Complete Type System Integration Test
add_integration_test(test_type_system_complete)

# Phase 3: Object type coverage verification
add_integration_test(test_object_type_coverage)
add_integration_test(test_plugin_dependency_corpus)

# Object layer acceptance test - comprehensive round-trip validation
add_integration_test(test_object_layer_acceptance)
add_integration_test(test_project_skeleton_acceptance)
add_integration_test(test_generated_scene_roundtrip)
add_integration_test(test_generated_visible_scene)
add_integration_test(test_generated_script_lifecycle)
add_integration_test(test_generated_project_rollback)
add_integration_test(test_generated_chunk_roundtrip)
set_tests_properties(test_generated_script_lifecycle PROPERTIES
    ENVIRONMENT "NMO_DATA_DIR=${PROJECT_SOURCE_DIR}/data"
)
set_tests_properties(test_generated_chunk_roundtrip PROPERTIES
    ENVIRONMENT "NMO_DATA_DIR=${PROJECT_SOURCE_DIR}/data"
)

# Runtime clean-break integration tests
add_integration_test(test_runtime_load_pipeline)
add_integration_test(test_runtime_copy_behavior_graph)
add_integration_test(test_runtime_delete_scene_group_consistency)
add_integration_test(test_extension_abi)
add_integration_test(test_reference_alignment_matrix)
target_compile_definitions(test_reference_alignment_matrix PRIVATE
    NMO_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
)
add_integration_test(test_manager_lane_runtime_events)

if(TARGET nmo_engine)
    add_integration_test(test_engine_replay)
    target_link_libraries(test_engine_replay PRIVATE nmo_bb_virtools nmo_bb_physics
                          nmo_bb_terratools nmo_engine nmo_edit)
endif()

if(TARGET nmo_engine AND NOT NMO_BUILD_SHARED)
    add_executable(test_player_render_size test_player_render_size.c)
    target_include_directories(test_player_render_size PRIVATE "${PROJECT_SOURCE_DIR}/src")
    target_link_libraries(test_player_render_size PRIVATE nmo_engine)
    set(player_size_graph "${CMAKE_CURRENT_SOURCE_DIR}/../fixtures/player-render-size.nmo")
    add_test(NAME test_player_render_size COMMAND test_player_render_size "${player_size_graph}")
    if(TARGET nmo_view AND NOT CMAKE_CROSSCOMPILING)
        target_link_libraries(test_player_render_size PRIVATE nmo_view)
        add_test(NAME test_player_render_size_window COMMAND test_player_render_size "${player_size_graph}" --window)
        set_tests_properties(test_player_render_size_window PROPERTIES
            ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
    endif()
endif()

# Observe copies in param.c before the next destination is published. The
# static link lets the probe supply its instrumented copy of this one object.
if(TARGET nmo_engine AND TARGET nmo_bb_virtools AND Python3_Interpreter_FOUND AND
   NOT NMO_BUILD_SHARED AND NOT CMAKE_CROSSCOMPILING)
    add_executable(behavior_kernel_libnmo_probe
        "${PROJECT_SOURCE_DIR}/tools/probes/behavior_kernel_libnmo_probe.c"
        "${PROJECT_SOURCE_DIR}/src/engine/kernel/object/param.c")
    target_compile_definitions(behavior_kernel_libnmo_probe PRIVATE NMO_KERNEL_PROBE_COPIES)
    target_include_directories(behavior_kernel_libnmo_probe PRIVATE "${PROJECT_SOURCE_DIR}/src")
    target_link_libraries(behavior_kernel_libnmo_probe PRIVATE nmo_bb_virtools nmo_engine)
    if(NMO_ENABLE_X87_EMULATION)
        set(scalar_arithmetic emulated)
    else()
        set(scalar_arithmetic native)
    endif()
    add_test(NAME test_missing_scalar_sources
        COMMAND ${Python3_EXECUTABLE} -B "${CMAKE_CURRENT_SOURCE_DIR}/test_missing_scalar_sources.py"
                "$<TARGET_FILE:behavior_kernel_libnmo_probe>")
    foreach(group IN ITEMS division mixed random sampling subtraction unary)
        add_test(NAME test_scalar_reads_${group}
            COMMAND ${Python3_EXECUTABLE} -B "${CMAKE_CURRENT_SOURCE_DIR}/test_scalar_reads.py"
                    --probe "$<TARGET_FILE:behavior_kernel_libnmo_probe>"
                    --arithmetic ${scalar_arithmetic} --group ${group})
    endforeach()
endif()

# CLI tests
if(TARGET nmo_cli)
    # Paths beyond ASCII. On Windows the test runs with the UTF-8 code page as
    # nmo does, so the command lines it hands nmo are UTF-8.
    add_executable(test_cli_utf8_paths test_cli_utf8_paths.c)
    target_link_libraries(test_cli_utf8_paths PRIVATE nmo test_framework)
    add_dependencies(test_cli_utf8_paths nmo_cli)
    target_compile_definitions(test_cli_utf8_paths PRIVATE NMO_CLI_PATH="$<TARGET_FILE:nmo_cli>")
    nmo_use_utf8_code_page(test_cli_utf8_paths)
    add_test(NAME test_cli_utf8_paths COMMAND test_cli_utf8_paths)

    if(TARGET nmo_engine)
        add_executable(test_cli_behavior_run test_cli_behavior_run.c)
        target_link_libraries(test_cli_behavior_run PRIVATE nmo_bb_virtools nmo_bb_physics
                              nmo_bb_terratools nmo_engine nmo_edit test_framework yyjson)
        if(NMO_ENABLE_CHECKPOINTS AND TARGET nmo_physics_ivp)
            target_sources(test_cli_behavior_run PRIVATE cli_behavior_checkpoints.c)
            target_compile_definitions(test_cli_behavior_run PRIVATE NMO_HAS_CHECKPOINT_PROBE=1)
            if(NMO_COW_ENABLED AND NMO_IVP_HANDLE_WORLD)
                target_compile_definitions(test_cli_behavior_run PRIVATE NMO_TEST_WORLD_TRANSFER=1)
            endif()
        endif()
        add_dependencies(test_cli_behavior_run nmo_cli)
        target_compile_definitions(test_cli_behavior_run PRIVATE
            NMO_CLI_PATH="$<TARGET_FILE:nmo_cli>"
            NMO_STEER_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures/mesh-optimize/normal-exact.nmo"
            NMO_MATERIAL_SLOT_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures/mesh-material-slots.nmo")
        add_test(NAME test_cli_behavior_run COMMAND test_cli_behavior_run)

        add_integration_test(test_cli_mesh_optimize)
        target_link_libraries(test_cli_mesh_optimize PRIVATE nmo_engine nmo_bb_virtools nmo_edit)
        add_dependencies(test_cli_mesh_optimize nmo_cli)
        target_compile_definitions(test_cli_mesh_optimize PRIVATE
            NMO_CLI_PATH="$<TARGET_FILE:nmo_cli>"
            NMO_MESH_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures/mesh-optimize")
    endif()

    add_executable(test_cli_behavior_graph test_cli_behavior_graph.c write_semantic_probe.c)
    target_link_libraries(test_cli_behavior_graph PRIVATE nmo test_framework yyjson)
    add_dependencies(test_cli_behavior_graph nmo_cli)
    target_compile_definitions(test_cli_behavior_graph PRIVATE NMO_CLI_PATH="$<TARGET_FILE:nmo_cli>")
    add_test(NAME test_cli_behavior_graph COMMAND test_cli_behavior_graph)
    set_tests_properties(test_cli_behavior_graph PROPERTIES SKIP_RETURN_CODE 77)

    add_executable(test_cli_behavior_rewrite test_cli_behavior_rewrite.c)
    target_link_libraries(test_cli_behavior_rewrite PRIVATE nmo test_framework yyjson)
    add_dependencies(test_cli_behavior_rewrite nmo_cli)
    target_compile_definitions(test_cli_behavior_rewrite PRIVATE NMO_CLI_PATH="$<TARGET_FILE:nmo_cli>")
    add_test(NAME test_cli_behavior_rewrite COMMAND test_cli_behavior_rewrite)
    set_tests_properties(test_cli_behavior_rewrite PROPERTIES SKIP_RETURN_CODE 77)

    add_executable(test_cli_script_edit test_cli_script_edit.c)
    target_link_libraries(test_cli_script_edit PRIVATE nmo test_framework yyjson)
    add_dependencies(test_cli_script_edit nmo_cli)
    target_compile_definitions(test_cli_script_edit PRIVATE NMO_CLI_PATH="$<TARGET_FILE:nmo_cli>")
    add_test(NAME test_cli_script_edit COMMAND test_cli_script_edit)
    set_tests_properties(test_cli_script_edit PROPERTIES SKIP_RETURN_CODE 77)

    add_executable(test_cli_script_run test_cli_script_run.c)
    target_link_libraries(test_cli_script_run PRIVATE nmo test_framework yyjson)
    add_dependencies(test_cli_script_run nmo_cli)
    target_compile_definitions(test_cli_script_run PRIVATE NMO_CLI_PATH="$<TARGET_FILE:nmo_cli>")
    if(NOT TARGET nmo_engine)
        target_compile_definitions(test_cli_script_run PRIVATE NMO_TEST_ENGINE_DISABLED)
    endif()
    add_test(NAME test_cli_script_run COMMAND test_cli_script_run)
    set_tests_properties(test_cli_script_run PROPERTIES SKIP_RETURN_CODE 77)

    add_executable(test_lua_public_workflow test_lua_public_workflow.c)
    target_link_libraries(test_lua_public_workflow PRIVATE nmo test_framework yyjson)
    add_dependencies(test_lua_public_workflow nmo_cli)
    target_compile_definitions(test_lua_public_workflow PRIVATE NMO_CLI_PATH="$<TARGET_FILE:nmo_cli>")
    add_test(NAME test_lua_public_workflow COMMAND test_lua_public_workflow)
    set_tests_properties(test_lua_public_workflow PROPERTIES SKIP_RETURN_CODE 77)

    add_executable(test_cli_patch_apply test_cli_patch_apply.c)
    target_link_libraries(test_cli_patch_apply PRIVATE nmo test_framework yyjson)
    add_dependencies(test_cli_patch_apply nmo_cli)
    target_compile_definitions(test_cli_patch_apply PRIVATE NMO_CLI_PATH="$<TARGET_FILE:nmo_cli>")
    add_test(NAME test_cli_patch_apply COMMAND test_cli_patch_apply)
    set_tests_properties(test_cli_patch_apply PROPERTIES SKIP_RETURN_CODE 77)

    add_executable(test_generated_project_manifest test_generated_project_manifest.c)
    target_link_libraries(test_generated_project_manifest PRIVATE nmo test_framework yyjson)
    add_dependencies(test_generated_project_manifest nmo_cli)
    target_compile_definitions(test_generated_project_manifest PRIVATE NMO_CLI_PATH="$<TARGET_FILE:nmo_cli>")
    add_test(NAME test_generated_project_manifest COMMAND test_generated_project_manifest)
    set_tests_properties(test_generated_project_manifest PROPERTIES SKIP_RETURN_CODE 77)

    add_executable(test_generated_project_acceptance test_generated_project_acceptance.c)
    target_link_libraries(test_generated_project_acceptance PRIVATE nmo test_framework)
    add_dependencies(test_generated_project_acceptance nmo_cli)
    target_compile_definitions(test_generated_project_acceptance PRIVATE NMO_CLI_PATH="$<TARGET_FILE:nmo_cli>")
    add_test(NAME test_generated_project_acceptance COMMAND test_generated_project_acceptance)
    set_tests_properties(test_generated_project_acceptance PROPERTIES SKIP_RETURN_CODE 77)
    set_tests_properties(test_generated_project_acceptance PROPERTIES
        ENVIRONMENT "NMO_DATA_DIR=${PROJECT_SOURCE_DIR}/data"
    )

    add_executable(test_generated_ref_array_export test_generated_ref_array_export.c)
    target_link_libraries(test_generated_ref_array_export PRIVATE nmo test_framework yyjson)
    add_dependencies(test_generated_ref_array_export nmo_cli)
    target_compile_definitions(test_generated_ref_array_export PRIVATE NMO_CLI_PATH="$<TARGET_FILE:nmo_cli>")
    add_test(NAME test_generated_ref_array_export COMMAND test_generated_ref_array_export)
    set_tests_properties(test_generated_ref_array_export PROPERTIES SKIP_RETURN_CODE 77)

    add_executable(test_generated_advanced_subsystem_probes test_generated_advanced_subsystem_probes.c)
    target_link_libraries(test_generated_advanced_subsystem_probes PRIVATE nmo test_framework)
    add_dependencies(test_generated_advanced_subsystem_probes nmo_cli)
    target_compile_definitions(test_generated_advanced_subsystem_probes PRIVATE NMO_CLI_PATH="$<TARGET_FILE:nmo_cli>")
    add_test(NAME test_generated_advanced_subsystem_probes COMMAND test_generated_advanced_subsystem_probes)
    set_tests_properties(test_generated_advanced_subsystem_probes PROPERTIES SKIP_RETURN_CODE 77)

    add_executable(test_ballance_script_edit_acceptance test_ballance_script_edit_acceptance.c)
    target_link_libraries(test_ballance_script_edit_acceptance PRIVATE nmo test_framework yyjson)
    add_dependencies(test_ballance_script_edit_acceptance nmo_cli)
    target_compile_definitions(test_ballance_script_edit_acceptance PRIVATE NMO_CLI_PATH="$<TARGET_FILE:nmo_cli>")
    add_test(NAME test_ballance_script_edit_acceptance COMMAND test_ballance_script_edit_acceptance)
    set_tests_properties(test_ballance_script_edit_acceptance PROPERTIES SKIP_RETURN_CODE 77)

    add_executable(test_cli_commands test_cli_commands.c)
    target_link_libraries(test_cli_commands PRIVATE nmo test_framework yyjson)
    add_dependencies(test_cli_commands nmo_cli)
    target_compile_definitions(test_cli_commands PRIVATE
        NMO_CLI_PATH="$<TARGET_FILE:nmo_cli>"
        NMO_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
    )
    if(NOT TARGET nmo_engine)
        target_compile_definitions(test_cli_commands PRIVATE NMO_TEST_ENGINE_DISABLED)
    endif()
    add_test(NAME test_cli_commands COMMAND test_cli_commands)
    set_tests_properties(test_cli_commands PROPERTIES SKIP_RETURN_CODE 77)
    set_tests_properties(test_cli_commands PROPERTIES
        ENVIRONMENT "NMO_DATA_DIR=${PROJECT_SOURCE_DIR}/data"
    )

    add_executable(test_cli_diff_objects test_cli_diff_objects.c)
    target_link_libraries(test_cli_diff_objects PRIVATE nmo test_framework yyjson)
    add_dependencies(test_cli_diff_objects nmo_cli)
    target_compile_definitions(test_cli_diff_objects PRIVATE
        NMO_CLI_PATH="$<TARGET_FILE:nmo_cli>"
        NMO_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
    )
    add_test(NAME test_cli_diff_objects COMMAND test_cli_diff_objects)
    set_tests_properties(test_cli_diff_objects PROPERTIES SKIP_RETURN_CODE 77)

    add_executable(test_cli_write_commands test_cli_write_commands.c write_semantic_probe.c)
    target_link_libraries(test_cli_write_commands PRIVATE nmo test_framework)
    add_dependencies(test_cli_write_commands nmo_cli)
    target_compile_definitions(test_cli_write_commands PRIVATE NMO_CLI_PATH="$<TARGET_FILE:nmo_cli>")
    add_test(NAME test_cli_write_commands COMMAND test_cli_write_commands)
    set_tests_properties(test_cli_write_commands PROPERTIES SKIP_RETURN_CODE 77)
    set_tests_properties(test_cli_write_commands PROPERTIES
        ENVIRONMENT "NMO_DATA_DIR=${PROJECT_SOURCE_DIR}/data"
    )

    set(REPL_COMMAND_MIRROR_SOURCES
        ${PROJECT_SOURCE_DIR}/cli/nmo_repl_commands.c
        ${PROJECT_SOURCE_DIR}/cli/nmo_repl_session.c
        ${PROJECT_SOURCE_DIR}/cli/nmo_repl_util.c
        ${PROJECT_SOURCE_DIR}/cli/nmo_repl_input.c
        ${PROJECT_SOURCE_DIR}/cli/nmo_command_registry.c
        ${PROJECT_SOURCE_DIR}/cli/nmo_cmd_ctx.c
        ${PROJECT_SOURCE_DIR}/cli/nmo_cmd_core.c
        ${PROJECT_SOURCE_DIR}/cli/nmo_opt.c
        ${PROJECT_SOURCE_DIR}/cli/nmo_cli_common.c
        ${PROJECT_SOURCE_DIR}/cli/nmo_cli_json.c
        ${PROJECT_SOURCE_DIR}/cli/nmo_cli_record.c
        ${PROJECT_SOURCE_DIR}/cli/nmo_edit_report_json.c
        ${PROJECT_SOURCE_DIR}/cli/nmo_patch_anchor.c
        ${PROJECT_SOURCE_DIR}/cli/nmo_cli_output.c
        ${PROJECT_SOURCE_DIR}/cli/nmo_cli_sort.c
        ${PROJECT_SOURCE_DIR}/cli/nmo_cli_write.c
        ${PROJECT_SOURCE_DIR}/cli/nmo_tool_owner.c
        ${PROJECT_SOURCE_DIR}/cli/nmo_tool_common.c
        ${PROJECT_SOURCE_DIR}/cli/nmo_tool_session.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_file.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_chunk.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_object.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_object_refs.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_object_write.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_debug.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_type.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_validate.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_resource.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_behavior.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_behavior_show.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_behavior_flow.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_behavior_graph.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_behavior_rewrite.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_behavior_search.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_behavior_interface.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_behavior_interface_comment.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_behavior_interface_layout.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_behavior_interface_link.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_behavior_interface_show.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_behavior_link.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_patch.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_parameter.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_script.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_script_analyze.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_script_edit.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_script_graph.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_script_param.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_script_run.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_script_view.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_convert.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_diff.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_extension.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_texture.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_data.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_scene.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_entity.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_group.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_material.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_mesh.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_animation.c
        ${PROJECT_SOURCE_DIR}/cli/commands/nmo_cmd_completion.c
    )

    # Compile the mirrored CLI/REPL sources once and share across both REPL tests.
    add_library(nmo_cli_repl_lib STATIC ${REPL_COMMAND_MIRROR_SOURCES})
    # nmo_cli generates the analyses nmo_cmd_script_analyze.c includes.
    add_dependencies(nmo_cli_repl_lib nmo_cli)
    target_include_directories(nmo_cli_repl_lib PUBLIC ${PROJECT_SOURCE_DIR}/cli
                               ${PROJECT_BINARY_DIR}/cli)
    target_link_libraries(nmo_cli_repl_lib PUBLIC nmo_project nmo_lua nmo yyjson
                          PRIVATE nmo_cli_behavior_run)

    add_executable(test_repl_write_commands
        test_repl_write_commands.c
        write_semantic_probe.c
    )
    target_link_libraries(test_repl_write_commands PRIVATE nmo_cli_repl_lib test_framework)
    add_test(NAME test_repl_write_commands COMMAND test_repl_write_commands)
    set_tests_properties(test_repl_write_commands PROPERTIES SKIP_RETURN_CODE 77)
    set_tests_properties(test_repl_write_commands PROPERTIES
        ENVIRONMENT "NMO_DATA_DIR=${PROJECT_SOURCE_DIR}/data"
    )

    add_executable(test_repl_read_commands
        test_repl_read_commands.c
    )
    target_compile_definitions(test_repl_read_commands PRIVATE
        NMO_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
    )
    target_link_libraries(test_repl_read_commands PRIVATE nmo_cli_repl_lib test_framework)
    add_test(NAME test_repl_read_commands COMMAND test_repl_read_commands)
    set_tests_properties(test_repl_read_commands PROPERTIES SKIP_RETURN_CODE 77)
    set_tests_properties(test_repl_read_commands PROPERTIES
        ENVIRONMENT "NMO_DATA_DIR=${PROJECT_SOURCE_DIR}/data"
    )
endif()

# Temporarily disabled - test_phase6_integration uses deprecated API
# add_integration_test(test_phase6_integration)

# Tests of the optional components link them explicitly. Every other test links
# only the core library, which keeps the core free of edit, Lua and project
# code. The Lua and project components bring nmo_edit with them.
foreach(_nmo_test IN ITEMS
        test_project_skeleton_acceptance test_generated_scene_roundtrip
        test_generated_visible_scene test_generated_script_lifecycle
        test_generated_project_rollback test_generated_project_acceptance
        test_generated_advanced_subsystem_probes test_generated_chunk_roundtrip)
    if(TARGET ${_nmo_test})
        target_link_libraries(${_nmo_test} PRIVATE nmo_project)
    endif()
endforeach()
# chunk_roundtrip_check.h and test_all_reference_files inflate sections via miniz.
foreach(_nmo_test IN ITEMS test_all_reference_files test_corpus_chunk_roundtrip test_generated_chunk_roundtrip)
    if(TARGET ${_nmo_test})
        target_sources(${_nmo_test} PRIVATE $<TARGET_OBJECTS:nmo_miniz_objects>)
        target_include_directories(${_nmo_test} PRIVATE
            $<TARGET_PROPERTY:nmo_miniz_objects,INTERFACE_INCLUDE_DIRECTORIES>)
    endif()
endforeach()
if(TARGET test_lua_public_workflow)
    target_link_libraries(test_lua_public_workflow PRIVATE nmo_lua)
endif()
