# Runs of a document in the engine with the block packs: what a run's host gives
# the engine (nmo_run_host, which nmo's player shares), the command
# `nmo behavior run` (nmo_run_command) and the program nmo that has it.

add_library(nmo_run_host STATIC nmo_run_host.c nmo_run_file_branch.c)
target_include_directories(nmo_run_host PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(nmo_run_host PUBLIC nmo_engine nmo PRIVATE nmo_tool_platform)

if(NOT NMO_BUILD_TOOLS)
    return()
endif()

add_library(nmo_run_command STATIC
    nmo_cmd_behavior_run.c
    nmo_cmd_behavior_run_report.c
    nmo_cmd_behavior_run_lua.c
    nmo_cmd_behavior_run_save.c
    nmo_cmd_behavior_run_uses.c
    nmo_run_checkpoint.c
    nmo_run_pool.c
)
target_link_libraries(nmo_run_command
    PUBLIC nmo_cli_core nmo_run_host
    PRIVATE nmo_bb_virtools nmo_bb_physics nmo_bb_terratools nmo_engine nmo_tool_platform)
if(TARGET nmo_physics_ivp)
    target_link_libraries(nmo_run_command PRIVATE nmo_physics_ivp)
    if(NMO_ENABLE_CHECKPOINTS)
        target_sources(nmo_run_command PRIVATE
            nmo_run_observation.c
            nmo_run_pool_local.c
            nmo_run_scheduler.c
            nmo_run_scheduler_cost.c)
        target_compile_definitions(nmo_run_command PRIVATE NMO_HAS_CHECKPOINT_PROBE=1)
        target_link_libraries(nmo_run_command PRIVATE Threads::Threads nmo_sim_pool)
    endif()
endif()
foreach(_nmo_part IN ITEMS nmo_view nmo_render_soft nmo_render_gpu)
    if(TARGET ${_nmo_part})
        target_link_libraries(nmo_run_command PRIVATE ${_nmo_part})
    endif()
endforeach()

nmo_add_cli(main.c)
target_link_libraries(nmo_cli PRIVATE nmo_run_command)
if(TARGET nmo_physics_ivp AND EXISTS "${NMO_IVP_SOURCE_DIR}/include/ivp/base/ivp_message.h")
    target_link_libraries(nmo_cli PRIVATE ivp)
    target_compile_definitions(nmo_cli PRIVATE NMO_RUN_IVP_MESSAGES=1)
endif()
