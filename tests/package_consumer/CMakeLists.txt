# Builds against an installed libnmo to check the exported package.
#   cmake -S tests/package_consumer -B <dir> -DCMAKE_PREFIX_PATH=<install prefix>
cmake_minimum_required(VERSION 3.15...3.31)
project(libnmo_package_consumer LANGUAGES C)

find_package(libnmo 0.3 CONFIG REQUIRED COMPONENTS edit engine)
if(NOT EXISTS "${libnmo_DATA_DIR}/virtools_building_blocks.json")
    message(FATAL_ERROR "Installed building-block catalog is missing from ${libnmo_DATA_DIR}")
endif()

add_executable(package_consumer main.c)
target_link_libraries(package_consumer PRIVATE nmo::project nmo::lua nmo::edit)
target_compile_definitions(package_consumer PRIVATE LIBNMO_DATA_DIR="${libnmo_DATA_DIR}")
set_target_properties(package_consumer PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED ON)

add_executable(world_limits_consumer world_limits_consumer.c)
target_link_libraries(world_limits_consumer PRIVATE nmo::engine)
target_compile_definitions(world_limits_consumer PRIVATE LIBNMO_DATA_DIR="${libnmo_DATA_DIR}")
set_target_properties(world_limits_consumer PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED ON)
