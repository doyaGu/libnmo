# The block packs' tests. bb_fixture.h is the engine's test fixture with every pack
# registered; the tests read the engine's state through its private headers (src/).
include_directories("${PROJECT_SOURCE_DIR}/src" "${NMO_ENGINE_SOURCE_DIR}/src" "${NMO_CORE_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/../support" "${NMO_ENGINE_SOURCE_DIR}/tests/engine/support"
    "${PROJECT_SOURCE_DIR}/tests" "${NMO_ENGINE_SOURCE_DIR}/tests")
set(NMO_TEST_BB_PACKS nmo_bb_virtools nmo_bb_physics nmo_bb_terratools)

set(_bb_suite_units
        test_bb
        test_bb_add_child
        test_bb_add_control_point
        test_bb_animation
        test_bb_animation_binding
        test_bb_animation_lod
        test_bb_animation_step
        test_bb_animation_sync
        test_bb_array_columns
        test_bb_arrays
        test_bb_attributes
        test_bb_bezier
        test_bb_billboard
        test_bb_blend
        test_bb_block_edits
        test_bb_calculator
        test_bb_camera_orbit
        test_bb_camera_target
        test_bb_character
        test_bb_character_controller
        test_bb_character_curve
        test_bb_character_goto
        test_bb_composition
        test_bb_control_point_properties
        test_bb_curve
        test_bb_curve_follow
        test_bb_curve_properties
        test_bb_dolly
        test_bb_enhanced_character_curve
        test_bb_export
        test_bb_export_graph
        test_bb_export_scene
        test_bb_export_sidecars
        test_bb_export_subset
        test_bb_fov
        test_bb_get_euler
        test_bb_grids
        test_bb_ik_position
        test_bb_input
        test_bb_interface
        test_bb_keep_distance
        test_bb_keyed
        test_bb_lights
        test_bb_loading
        test_bb_local_matrix
        test_bb_logics
        test_bb_look_at_pos
        test_bb_materials
        test_bb_mesh_modifiers
        test_bb_messages
        test_bb_mimic
        test_bb_morph
        test_bb_move_to
        test_bb_narratives
        test_bb_physics
        test_bb_portal_management
        test_bb_position_on_curve
        test_bb_quaternion_orientation
        test_bb_remove_control_point
        test_bb_rotate_around
        test_bb_runtime_opt
        test_bb_scaleaxis
        test_bb_scene
        test_bb_set_orientation
        test_bb_set_portal
        test_bb_set_scale
        test_bb_share_animation
        test_bb_sound_replay
        test_bb_sprites
        test_bb_strings
        test_bb_toolbox
        test_bb_transform
        test_bb_transition
        test_bb_translate
        test_bb_tt
        test_bb_tt_database
        test_bb_tt_geometry
        test_bb_tt_interface
        test_bb_tt_render
        test_bb_visuals
        test_bb_vm
        test_bb_vm_runtime
        test_bb_world_environments
)
if(NOT EMSCRIPTEN)
    list(APPEND _bb_suite_units test_bb_physics_threads)
endif()
nmo_add_unit_suite(test_suite_bb
    LIBRARIES ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit
    UNITS ${_bb_suite_units}
)
set_tests_properties(test_bb_export test_bb_export_graph test_bb_export_scene test_bb_export_sidecars test_bb_export_subset
    PROPERTIES WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")

# Tests with sources, definitions or libraries of their own
add_unit_test(test_bb_media)
target_sources(test_bb_media PRIVATE "${NMO_ENGINE_SOURCE_DIR}/tests/engine/unit/voice_abi3_consumer.c")
target_link_libraries(test_bb_media PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)

add_unit_test(test_bb_operations)
target_link_libraries(test_bb_operations PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
if(NMO_ENABLE_X87_EMULATION)
    target_compile_definitions(test_bb_operations PRIVATE NMO_TEST_X87_EMULATION)
endif()

add_unit_test(test_bb_operation_functions)
target_link_libraries(test_bb_operation_functions PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit yyjson)

add_unit_test(test_bb_copy)
target_link_libraries(test_bb_copy PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)

add_unit_test(test_bb_addons)
target_link_libraries(test_bb_addons PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
if(NMO_ENABLE_CHECKPOINTS AND TARGET nmo_physics_ivp)
    target_link_libraries(test_bb_addons PRIVATE nmo_physics_ivp)
endif()

add_unit_test(test_engine_static_terratools)
target_link_libraries(test_engine_static_terratools PRIVATE nmo_bb_terratools nmo_engine)

if(NOT EMSCRIPTEN AND NOT IOS)
    add_library(test_physics_provider_plugin MODULE ${PROJECT_SOURCE_DIR}/tests/fixtures/physics_provider_plugin.c)
    target_include_directories(test_physics_provider_plugin PRIVATE "${PROJECT_SOURCE_DIR}/include"
        "${NMO_ENGINE_SOURCE_DIR}/include" "${NMO_CORE_SOURCE_DIR}/include")
    add_library(test_physics_provider_legacy MODULE ${PROJECT_SOURCE_DIR}/tests/fixtures/physics_provider_legacy.c)
    target_include_directories(test_physics_provider_legacy PRIVATE "${PROJECT_SOURCE_DIR}/include"
        "${NMO_ENGINE_SOURCE_DIR}/include" "${NMO_CORE_SOURCE_DIR}/include")
    add_unit_test(test_bb_physics_provider)
    target_link_libraries(test_bb_physics_provider PRIVATE
        ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit ${CMAKE_DL_LIBS})
    target_link_libraries(test_bb_physics_provider PRIVATE nmo_tool_platform)
    target_compile_definitions(test_bb_physics_provider PRIVATE
        NMO_TEST_PHYSICS_PROVIDER="$<TARGET_FILE:test_physics_provider_plugin>"
        NMO_TEST_PHYSICS_PROVIDER_LEGACY="$<TARGET_FILE:test_physics_provider_legacy>")
    add_dependencies(test_bb_physics_provider test_physics_provider_plugin test_physics_provider_legacy)
endif()

if(NMO_COW_ENABLED)
    add_unit_test(test_bb_physics_surfaces)
    target_link_libraries(test_bb_physics_surfaces PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
endif()

if(TARGET nmo_physics_ivp)
    add_unit_test(test_physics_ivp)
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
            "${NMO_ENGINE_SOURCE_DIR}/src/physics_ivp/checkpoint.c"
            "${NMO_ENGINE_SOURCE_DIR}/src/physics_ivp/geometry_cache.c")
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
                "${NMO_ENGINE_SOURCE_DIR}/src/physics_ivp/checkpoint.c"
                "${NMO_ENGINE_SOURCE_DIR}/src/physics_ivp/geometry_cache.c")
        endif()
        target_compile_definitions(test_physics_ivp_buoyancy_fallback PRIVATE
            NMO_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
            NMO_TEST_BUOYANCY_FALLBACK_ONLY=1)
        add_test(NAME test_physics_ivp_buoyancy_fallback COMMAND test_physics_ivp_buoyancy_fallback)
        set_tests_properties(test_physics_ivp_buoyancy_fallback PROPERTIES SKIP_RETURN_CODE 77)
    endif()
endif()

# A saved graph replayed with fixed inputs across the packs
add_unit_test(test_engine_replay)
target_link_libraries(test_engine_replay PRIVATE ${NMO_TEST_BB_PACKS} nmo_engine nmo_edit)
if(UNIX)
    target_compile_definitions(test_engine_replay PRIVATE _POSIX_C_SOURCE=200809L)
endif()

# Observe copies in param.c before the next destination is published. The
# static link lets the probe supply its instrumented copy of this one object.
if(Python3_Interpreter_FOUND AND
   NOT NMO_BUILD_SHARED AND NOT CMAKE_CROSSCOMPILING)
    add_executable(behavior_kernel_libnmo_probe
        "${PROJECT_SOURCE_DIR}/tools/probes/behavior_kernel_libnmo_probe.c"
        "${NMO_ENGINE_SOURCE_DIR}/src/engine/kernel/object/param.c")
    target_compile_definitions(behavior_kernel_libnmo_probe PRIVATE NMO_KERNEL_PROBE_COPIES)
    target_include_directories(behavior_kernel_libnmo_probe PRIVATE "${NMO_ENGINE_SOURCE_DIR}/src")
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
