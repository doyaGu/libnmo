# Tests of run/: the host of a run, the worker pool and `nmo behavior run` itself.

add_executable(test_run_host test_run_host.c)
target_link_libraries(test_run_host PRIVATE nmo_run_host nmo_tool_platform test_framework)
target_include_directories(test_run_host PRIVATE "${NMO_ENGINE_SOURCE_DIR}/src")
add_test(NAME test_run_host COMMAND test_run_host)

if(NOT TARGET nmo_run_command)
    return()
endif()

if(NMO_ENABLE_CHECKPOINTS)
    # The pool's parts alone, with the workers the tests play themselves
    add_executable(test_run_pool_local test_run_pool_local.c "${PROJECT_SOURCE_DIR}/run/nmo_run_pool_local.c")
    add_executable(test_run_scheduler test_run_scheduler.c
                   "${PROJECT_SOURCE_DIR}/run/nmo_run_scheduler.c"
                   "${PROJECT_SOURCE_DIR}/run/nmo_run_scheduler_cost.c"
                   "${PROJECT_SOURCE_DIR}/run/nmo_run_pool_local.c"
                   "${NMO_CORE_SOURCE_DIR}/src/platform/threads.c")
    foreach(_nmo_test IN ITEMS test_run_pool_local test_run_scheduler)
        target_include_directories(${_nmo_test} PRIVATE "${NMO_CORE_SOURCE_DIR}/src"
            "${NMO_CORE_SOURCE_DIR}/src/platform" "${PROJECT_SOURCE_DIR}/run")
        target_compile_definitions(${_nmo_test} PRIVATE NMO_HAS_CHECKPOINTS=1 NMO_HAS_CHECKPOINT_PROBE=1)
        if(NMO_COW_ENABLED)
            target_compile_definitions(${_nmo_test} PRIVATE NMO_COW_ENABLED=1)
        endif()
        target_link_libraries(${_nmo_test} PRIVATE nmo_sim_pool test_framework yyjson Threads::Threads)
        add_test(NAME ${_nmo_test} COMMAND ${_nmo_test})
        set_tests_properties(${_nmo_test} PROPERTIES LABELS "simulation_pool")
    endforeach()
endif()

foreach(_nmo_test IN ITEMS test_cli_behavior_run test_cli_mesh_optimize)
    add_executable(${_nmo_test} ${_nmo_test}.c)
    target_include_directories(${_nmo_test} PRIVATE "${NMO_ENGINE_SOURCE_DIR}/src" "${NMO_CORE_SOURCE_DIR}/src"
        "${NMO_CORE_SOURCE_DIR}/cli" "${NMO_ENGINE_SOURCE_DIR}/tests/engine/support" "${PROJECT_SOURCE_DIR}/tests/bb/support")
    target_link_libraries(${_nmo_test} PRIVATE nmo_bb_virtools nmo_bb_physics nmo_bb_terratools
                          nmo_engine nmo_edit test_framework yyjson)
    add_dependencies(${_nmo_test} nmo_cli)
    target_compile_definitions(${_nmo_test} PRIVATE
        NMO_CLI_PATH="$<TARGET_FILE:nmo_cli>"
        NMO_MESH_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures/mesh-optimize"
        NMO_STEER_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures/mesh-optimize/normal-exact.nmo"
        NMO_MATERIAL_SLOT_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/../fixtures/mesh-material-slots.nmo")
    add_test(NAME ${_nmo_test} COMMAND ${_nmo_test})
endforeach()
if(NMO_ENABLE_CHECKPOINTS AND TARGET nmo_physics_ivp)
    target_sources(test_cli_behavior_run PRIVATE cli_behavior_checkpoints.c)
    target_compile_definitions(test_cli_behavior_run PRIVATE NMO_HAS_CHECKPOINT_PROBE=1)
    if(NMO_COW_ENABLED AND NMO_IVP_HANDLE_WORLD)
        target_compile_definitions(test_cli_behavior_run PRIVATE NMO_TEST_WORLD_TRANSFER=1)
    endif()
endif()
