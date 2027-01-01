add_library(nmo_sim_pool STATIC rollout.c scheduler.c placement.c)
target_include_directories(nmo_sim_pool
    PUBLIC "$<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>"
    # The pool's header (sim_pool/sim_pool.h) serves the programs of libnmo-bb
    INTERFACE "$<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/src>"
    PRIVATE "$<TARGET_PROPERTY:nmo,INTERFACE_INCLUDE_DIRECTORIES>")
target_compile_definitions(nmo_sim_pool PUBLIC NMO_HAS_CHECKPOINTS=1)
if(NMO_COW_ENABLED)
    target_compile_definitions(nmo_sim_pool PUBLIC NMO_COW_ENABLED=1)
endif()
target_compile_features(nmo_sim_pool PRIVATE c_std_17)
set_target_properties(nmo_sim_pool PROPERTIES C_EXTENSIONS OFF)
