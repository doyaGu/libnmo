# The engine's own tests: they use its private headers (src/) and the fixtures in
# support/, and link no block pack. A test that needs a stock block's behavior is
# in tests/bb; here a graph has the fixture's Nop or functions the test registers.
include_directories("${PROJECT_SOURCE_DIR}/src" "${NMO_CORE_SOURCE_DIR}/src" "${CMAKE_CURRENT_SOURCE_DIR}/../support"
    "${PROJECT_SOURCE_DIR}/tests")

add_executable(test_engine_contract ../../package_consumer/engine_contract.c)
target_link_libraries(test_engine_contract PRIVATE nmo_engine)
target_compile_definitions(test_engine_contract PRIVATE LIBNMO_DATA_DIR="${NMO_CORE_SOURCE_DIR}/data")
add_test(NAME test_engine_contract COMMAND test_engine_contract
    "${CMAKE_CURRENT_BINARY_DIR}/engine-contract.nmo")

nmo_add_unit_suite(test_suite_engine
    LIBRARIES nmo_engine nmo_edit
    UNITS
        test_engine
        test_engine_add_control_point
        test_engine_animation_binding
        test_engine_animation_lod
        test_engine_animation_step
        test_engine_array_columns
        test_engine_arrays
        test_engine_attributes
        test_engine_bezier
        test_engine_billboard
        test_engine_blend
        test_engine_calculator
        test_engine_camera_target
        test_engine_character
        test_engine_character_curve
        test_engine_composition
        test_engine_control_point_properties
        test_engine_copy_delays
        test_engine_curve
        test_engine_curve_properties
        test_engine_entity_pose
        test_engine_export
        test_engine_export_graph
        test_engine_export_manager
        test_engine_export_scene
        test_engine_export_sidecars
        test_engine_export_subset
        test_engine_fov
        test_engine_grids
        test_engine_input
        test_engine_io_pulses
        test_engine_keyed
        test_engine_kinematic
        test_engine_lifecycle
        test_engine_lights
        test_engine_loading
        test_engine_logics
        test_engine_mesh_modifiers
        test_engine_messages
        test_engine_morph
        test_engine_narratives
        test_engine_param_trace
        test_engine_particle_evolution
        test_engine_portal_management
        test_engine_quaternion
        test_engine_remove_control_point
        test_engine_runtime_opt
        test_engine_scaleaxis
        test_engine_scene
        test_engine_set_portal
        test_engine_set_scale
        test_engine_share_animation
        test_engine_subsystems
        test_engine_transform
        test_engine_transition
        test_engine_visuals
        test_engine_vm
        test_engine_vm_runtime
        test_engine_world
)
set_tests_properties(test_engine_export test_engine_export_graph test_engine_export_manager test_engine_export_scene
    test_engine_export_sidecars test_engine_export_subset
    PROPERTIES WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")

# Tests with sources, definitions or libraries of their own
add_unit_test(test_engine_media)
target_sources(test_engine_media PRIVATE voice_abi3_consumer.c)
target_link_libraries(test_engine_media PRIVATE nmo_engine nmo_edit)

add_unit_test(test_engine_operation_functions)
target_link_libraries(test_engine_operation_functions PRIVATE nmo_engine nmo_edit yyjson)

add_unit_test(test_engine_affine)
target_link_libraries(test_engine_affine PRIVATE nmo_engine)
add_unit_test(test_engine_static_core_only)
target_link_libraries(test_engine_static_core_only PRIVATE nmo_engine)
add_unit_test(test_engine_headers_standalone)
target_link_libraries(test_engine_headers_standalone PRIVATE nmo_engine)
add_unit_test(test_world_storage)
target_link_libraries(test_world_storage PRIVATE nmo_engine)

add_unit_test(test_engine_copy)
target_link_libraries(test_engine_copy PRIVATE nmo_engine nmo_edit)
if(NOT EMSCRIPTEN AND NOT IOS)
    add_library(test_behavior_parameter_plugin MODULE ../../fixtures/behavior_parameter_plugin.c)
    target_include_directories(test_behavior_parameter_plugin PRIVATE "${PROJECT_SOURCE_DIR}/include"
        "${NMO_CORE_SOURCE_DIR}/include")
    target_compile_definitions(test_engine_copy PRIVATE
        NMO_TEST_PARAM_PLUGIN="$<TARGET_FILE:test_behavior_parameter_plugin>")
    add_dependencies(test_engine_copy test_behavior_parameter_plugin)
endif()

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
    target_compile_definitions(test_render_gpu PRIVATE NMO_SOURCE_DIR="${PROJECT_SOURCE_DIR}" RENDER_TEST_GPU=1)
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
    target_compile_definitions(test_render_gl3 PRIVATE NMO_SOURCE_DIR="${PROJECT_SOURCE_DIR}" RENDER_TEST_GL3=1)
    add_test(NAME test_render_gl3 COMMAND test_render_gl3)
    set_tests_properties(test_render_gl3 PROPERTIES SKIP_RETURN_CODE 77)
endif()


if(TARGET nmo_view AND NOT EMSCRIPTEN)
    nmo_find_sdl3()
    add_unit_test(test_view_gamepads)
    target_link_libraries(test_view_gamepads PRIVATE nmo_view SDL3::SDL3 nmo_edit)
endif()

if(TARGET nmo_physics_ivp AND NMO_ENABLE_CHECKPOINTS AND NMO_IVP_HANDLE_WORLD AND NOT EMSCRIPTEN)
    add_unit_test(test_physics_ivp_world)
    target_link_libraries(test_physics_ivp_world PRIVATE nmo_physics_ivp ivp)
    target_compile_definitions(test_physics_ivp_world PRIVATE NMO_IVP_HANDLE_WORLD=1)
endif()

if(NMO_ENABLE_CHECKPOINTS)
    add_executable(test_sim_pool test_sim_pool.c)
    target_include_directories(test_sim_pool PRIVATE "${PROJECT_SOURCE_DIR}/src")
    target_link_libraries(test_sim_pool PRIVATE nmo_sim_pool test_framework nmo)
    add_test(NAME test_sim_pool COMMAND test_sim_pool)
    set_tests_properties(test_sim_pool PROPERTIES LABELS "simulation_pool")
    # Region layer: compiled into nmo_engine
    if(NMO_COW_ENABLED)
        add_unit_test(test_engine_graph_snapshot)
        target_link_libraries(test_engine_graph_snapshot PRIVATE nmo_engine nmo_edit)
    endif()
    add_unit_test(test_memory_region)
    target_link_libraries(test_memory_region PRIVATE nmo_engine)
endif()

if(NOT NMO_BUILD_SHARED)
    add_executable(test_player_render_size test_player_render_size.c)
    target_include_directories(test_player_render_size PRIVATE "${PROJECT_SOURCE_DIR}/src")
    target_link_libraries(test_player_render_size PRIVATE nmo_engine)
    set(player_size_graph "${CMAKE_CURRENT_SOURCE_DIR}/../../fixtures/player-render-size.nmo")
    add_test(NAME test_player_render_size COMMAND test_player_render_size "${player_size_graph}")
    if(TARGET nmo_view AND NOT CMAKE_CROSSCOMPILING)
        target_link_libraries(test_player_render_size PRIVATE nmo_view)
        add_test(NAME test_player_render_size_window COMMAND test_player_render_size "${player_size_graph}" --window)
        set_tests_properties(test_player_render_size_window PROPERTIES
            ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
    endif()
endif()
