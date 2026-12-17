add_library(nmo_sim_pool STATIC rollout.c)
target_compile_features(nmo_sim_pool PRIVATE c_std_17)
set_target_properties(nmo_sim_pool PROPERTIES C_EXTENSIONS OFF)
