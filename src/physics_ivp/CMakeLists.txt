# Optional physics provider on libivp (the C17 port of Ipion's IVP): the
# simulation behind the engine's physics blocks. Built when NMO_IVP_SOURCE_DIR
# names a libivp source tree; libivp itself stays outside libnmo.

# libivp builds with its own flags, not the core's warnings-as-errors
get_directory_property(_nmo_ivp_options COMPILE_OPTIONS)
set_directory_properties(PROPERTIES COMPILE_OPTIONS "")
if(NOT DEFINED IVP_BUILD_TESTS)
    set(IVP_BUILD_TESTS OFF CACHE BOOL "")
endif()
if(NOT DEFINED IVP_BUILD_BENCHMARKS)
    set(IVP_BUILD_BENCHMARKS OFF CACHE BOOL "")
endif()
if(NMO_ENABLE_CHECKPOINTS)
    include(CheckCSourceCompiles)
    function(nmo_check_ivp_images)
        set(CMAKE_REQUIRED_INCLUDES "${NMO_IVP_SOURCE_DIR}/include")
        set(CMAKE_REQUIRED_DEFINITIONS "-DIVP_ENABLE_CHECKPOINTS=1")
        set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
        unset(NMO_IVP_HAS_CHECKPOINT_IMAGES CACHE)
        check_c_source_compiles("
            #include <ivp/base/ivp_memory_region.h>
            int main(void) {
                (void)&ivp_memory_region_export;
                (void)&ivp_memory_region_validate_image;
                (void)&ivp_memory_region_import;
                return 0;
            }" NMO_IVP_HAS_CHECKPOINT_IMAGES)
    endfunction()
    nmo_check_ivp_images()
    if(NOT NMO_IVP_HAS_CHECKPOINT_IMAGES)
        message(FATAL_ERROR "NMO_ENABLE_CHECKPOINTS requires libivp with checked region image export, validation and import")
    endif()
endif()
# libnmo owns this option when it embeds libivp, including reconfigured build trees.
set(IVP_ENABLE_CHECKPOINTS ${NMO_ENABLE_CHECKPOINTS})
if(NMO_ENABLE_CHECKPOINTS)
    # Share the existing checkpoint codec with optional libivp compact pages.
    set(IVP_WORLD_LZ4_TARGET nmo_lz4_objects)
    target_include_directories(nmo_lz4_objects INTERFACE "${PROJECT_SOURCE_DIR}/deps/lz4")
endif()
add_subdirectory("${NMO_IVP_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/libivp" EXCLUDE_FROM_ALL)
# libnmo consumers treat the libivp headers as external.
set_property(TARGET ivp APPEND PROPERTY INTERFACE_SYSTEM_INCLUDE_DIRECTORIES
    "$<BUILD_INTERFACE:${NMO_IVP_SOURCE_DIR}/include>")
# ...and its warnings stay warnings: a newer compiler than libivp's own CI
# (Emscripten's) must not stop libnmo's build
foreach(_nmo_ivp_target IN ITEMS ivp ivp_qhull)
    if(TARGET ${_nmo_ivp_target})
        if(MSVC)
            nmo_msvc_dependency_warnings(${_nmo_ivp_target} /WX-)
        else()
            target_compile_options(${_nmo_ivp_target} PRIVATE -Wno-error)
        endif()
    endif()
endforeach()

# Report the selected libivp policy, including values migrated from old caches.
if(DEFINED IVP_STABLE_INTERNAL_STATE)
    message(STATUS "  libivp stable internal state: ${IVP_STABLE_INTERNAL_STATE}")
endif()

include(CheckCSourceCompiles)
function(nmo_check_ivp_phantom_rollback)
    set(CMAKE_REQUIRED_INCLUDES "${NMO_IVP_SOURCE_DIR}/include")
    set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
    unset(NMO_IVP_HAS_PHANTOM_ROLLBACK CACHE)
    check_c_source_compiles("
        #include <ivp/dynamics/ivp_phantom.h>
        int main(void) {
            void (*rollback)(struct ivp_object *) = ivp_object_rollback_phantom_conversion;
            (void)rollback;
            return 0;
        }" NMO_IVP_HAS_PHANTOM_ROLLBACK)
endfunction()
nmo_check_ivp_phantom_rollback()

function(nmo_check_ivp_optional_counter)
    set(CMAKE_REQUIRED_INCLUDES "${NMO_IVP_SOURCE_DIR}/include")
    set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
    unset(NMO_IVP_HAS_OPTIONAL_COUNTER CACHE)
    check_c_source_compiles("
        #include <ivp/dynamics/ivp_environment.h>
        int main(void) {
            ivp_environment_config_t config = {0};
            config.disable_performance_counter = true;
            return !config.disable_performance_counter;
        }" NMO_IVP_HAS_OPTIONAL_COUNTER)
endfunction()
nmo_check_ivp_optional_counter()

add_library(nmo_physics_ivp STATIC "${CMAKE_CURRENT_SOURCE_DIR}/physics_ivp.c")
if(NMO_ENABLE_CHECKPOINTS)
    target_sources(nmo_physics_ivp PRIVATE checkpoint.c geometry_cache.c)
    option(NMO_IVP_HANDLE_WORLD "Use libivp handle worlds for checkpoint engines (experimental)" OFF)
    if(NMO_IVP_HANDLE_WORLD)
        target_sources(nmo_physics_ivp PRIVATE handle_world.c)
        target_compile_definitions(nmo_physics_ivp PRIVATE NMO_IVP_HANDLE_WORLD=1)
    endif()
    option(NMO_IVP_QBVH "Accelerate multi-ledge surfaces in IVP checkpoint worlds" OFF)
    if(NMO_IVP_QBVH)
        if(NOT EXISTS "${NMO_IVP_SOURCE_DIR}/include/ivp/geometry/ivp_qbvh.h")
            message(FATAL_ERROR "NMO_IVP_QBVH requires libivp with QBVH support")
        endif()
        target_compile_definitions(nmo_physics_ivp PRIVATE NMO_IVP_QBVH=1)
    endif()
endif()
target_compile_options(nmo_physics_ivp PRIVATE ${_nmo_ivp_options})
# The adapter uses Engine directly. Keep the pack on the consumer link
# interface for callers that register the physics blocks through this target.
target_link_libraries(nmo_physics_ivp PUBLIC nmo_engine PRIVATE ivp INTERFACE nmo_bb_physics)
target_compile_definitions(nmo_physics_ivp PUBLIC NMO_HAS_PHYSICS_IVP=1)
if(NMO_IVP_HAS_OPTIONAL_COUNTER)
    target_compile_definitions(nmo_physics_ivp PRIVATE NMO_IVP_HAS_OPTIONAL_COUNTER=1)
endif()
if(NMO_IVP_HAS_PHANTOM_ROLLBACK)
    target_compile_definitions(nmo_physics_ivp PRIVATE NMO_IVP_HAS_PHANTOM_ROLLBACK=1)
else()
    message(STATUS "  libivp buoyancy: phantom rollback unavailable; post-conversion failures will retire the body")
endif()
add_library(nmo::physics_ivp ALIAS nmo_physics_ivp)
