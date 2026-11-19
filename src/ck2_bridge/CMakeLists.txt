enable_language(CXX)

find_path(NMO_CK2_INCLUDE_DIR CKAll.h PATHS "${NMO_CK2_SOURCE_DIR}/Source/CK2/include" NO_DEFAULT_PATH)
find_path(NMO_VXMATH_INCLUDE_DIR VxMath.h PATHS "${NMO_CK2_SOURCE_DIR}/Source/VxMath/include" NO_DEFAULT_PATH)
find_library(NMO_CK2_LIBRARY NAMES CK2 PATHS "${NMO_CK2_LIBRARY_DIR}" NO_DEFAULT_PATH)
find_library(NMO_VXMATH_LIBRARY NAMES VxMath PATHS "${NMO_CK2_LIBRARY_DIR}" NO_DEFAULT_PATH)
if(NOT NMO_CK2_INCLUDE_DIR OR NOT NMO_VXMATH_INCLUDE_DIR OR NOT NMO_CK2_LIBRARY OR NOT NMO_VXMATH_LIBRARY)
    message(FATAL_ERROR "Set NMO_CK2_SOURCE_DIR and NMO_CK2_LIBRARY_DIR to NeMo2 headers and shared runtime libraries")
endif()

add_library(nmo_ck2_bridge SHARED bridge.cpp)
add_library(nmo::ck2_bridge ALIAS nmo_ck2_bridge)
set_target_properties(nmo_ck2_bridge PROPERTIES EXPORT_NAME ck2_bridge WINDOWS_EXPORT_ALL_SYMBOLS ON)
target_compile_features(nmo_ck2_bridge PRIVATE cxx_std_17)
target_include_directories(nmo_ck2_bridge SYSTEM PRIVATE "${NMO_CK2_INCLUDE_DIR}" "${NMO_VXMATH_INCLUDE_DIR}")
target_include_directories(nmo_ck2_bridge PUBLIC
    "$<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>"
    "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")
target_link_libraries(nmo_ck2_bridge PRIVATE "${NMO_CK2_LIBRARY}" "${NMO_VXMATH_LIBRARY}" Threads::Threads)
install(TARGETS nmo_ck2_bridge EXPORT libnmoTargets
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
