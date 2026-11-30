# Optional NeMoFlow middleware component (nmo::flow).
# Built when NMO_NEMOFLOW_SOURCE_DIR names a NeMoFlow source tree; NeMoFlow
# stays an independent repository outside libnmo.

# NeMoFlow builds with its own warning policy rather than libnmo's -Werror,
# while retaining optimization, debug and sanitizer flags from this build.
get_directory_property(_nmo_flow_options COMPILE_OPTIONS)
set(_nmo_flow_sub_options ${_nmo_flow_options})
list(FILTER _nmo_flow_sub_options EXCLUDE REGEX "^(-Wall|-Wextra|-Wpedantic|-Wshadow|-Werror|/W4|/WX)$")
set_directory_properties(PROPERTIES COMPILE_OPTIONS "${_nmo_flow_sub_options}")

set(NMF_WITH_LIBNMO ON CACHE BOOL "" FORCE)
set(NMF_BUILD_CLI OFF CACHE BOOL "" FORCE)
set(NMF_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(NMF_INSTALL OFF CACHE BOOL "" FORCE)
add_subdirectory("${NMO_NEMOFLOW_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/nemoflow" EXCLUDE_FROM_ALL)

set_directory_properties(PROPERTIES COMPILE_OPTIONS "${_nmo_flow_options}")

add_library(nmo_flow INTERFACE)
add_library(nmo::flow ALIAS nmo_flow)
target_link_libraries(nmo_flow INTERFACE nmf::libnmo)
target_compile_definitions(nmo_flow INTERFACE NMO_HAS_FLOW=1)
if(TARGET nmf::libnmo_engine)
    target_link_libraries(nmo_flow INTERFACE nmf::libnmo_engine)
    target_compile_definitions(nmo_flow INTERFACE NMO_HAS_FLOW_ENGINE=1)
endif()
