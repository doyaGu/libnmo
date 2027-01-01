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
add_integration_test(test_manager_lane_runtime_events)

# Tests of the optional components link them explicitly. Every other test links
# only the core library, which keeps the core free of edit, Lua and project
# code. The Lua and project components bring nmo_edit with them.
foreach(_nmo_test IN ITEMS
        test_project_skeleton_acceptance test_generated_scene_roundtrip
        test_generated_visible_scene test_generated_script_lifecycle
        test_generated_project_rollback test_generated_chunk_roundtrip)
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
