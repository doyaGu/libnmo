cmake_minimum_required(VERSION 3.15)

project(libnmo
    VERSION 0.3.0
    DESCRIPTION "C library for reading and writing Virtools file formats (.nmo/.cmo/.vmo)"
    LANGUAGES C
)

set(NMO_PUBLIC_VERSION_HEADER "${PROJECT_SOURCE_DIR}/include/nmo_types.h")
foreach(_nmo_version_part MAJOR MINOR PATCH)
    file(STRINGS "${NMO_PUBLIC_VERSION_HEADER}" _nmo_version_line
        REGEX "^#define NMO_VERSION_${_nmo_version_part} [0-9]+$")
    if(NOT _nmo_version_line)
        message(FATAL_ERROR
            "Failed to parse NMO_VERSION_${_nmo_version_part} from ${NMO_PUBLIC_VERSION_HEADER}")
    endif()
    string(REGEX REPLACE "^#define NMO_VERSION_${_nmo_version_part} ([0-9]+)$" "\\1"
        NMO_PUBLIC_VERSION_${_nmo_version_part} "${_nmo_version_line}")
endforeach()

set(NMO_PUBLIC_VERSION
    "${NMO_PUBLIC_VERSION_MAJOR}.${NMO_PUBLIC_VERSION_MINOR}.${NMO_PUBLIC_VERSION_PATCH}")
if(NOT NMO_PUBLIC_VERSION STREQUAL PROJECT_VERSION)
    message(FATAL_ERROR
        "Public version macros in ${NMO_PUBLIC_VERSION_HEADER} (${NMO_PUBLIC_VERSION}) do not match "
        "project() VERSION (${PROJECT_VERSION}).")
endif()

# libnmo inside another project gives it the libraries, the CLI as a library and
# the test framework, and leaves its own programs and tests out.
set(NMO_IS_TOP_LEVEL OFF)
if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
    set(NMO_IS_TOP_LEVEL ON)
endif()
set(NMO_CORE_SOURCE_DIR "${PROJECT_SOURCE_DIR}" CACHE INTERNAL "libnmo's source tree")

include(cmake/NmoBuildSettings.cmake)

# Build options
# Re-enable tests to verify identifier implementation
option(NMO_BUILD_TESTS "Build unit tests" ON)
option(NMO_BUILD_TOOLS "Build CLI tools" ON)
option(NMO_BUILD_EXAMPLES "Build examples" OFF)
option(NMO_ENABLE_CHECKPOINTS "Build native same-world runtime checkpoint support" OFF)
if(NMO_ENABLE_CHECKPOINTS AND EMSCRIPTEN)
    message(FATAL_ERROR "NMO_ENABLE_CHECKPOINTS requires a native build")
endif()
option(NMO_BUILD_ENGINE "Build the Behavior engine and its dependent modules" ON)
option(NMO_ENGINE_GUARD_DOCUMENTS "Abort in nmo_engine_destroy when a document an engine read changed (test builds)" OFF)
if(NMO_ENABLE_CHECKPOINTS AND NOT NMO_BUILD_ENGINE)
    message(FATAL_ERROR "NMO_ENABLE_CHECKPOINTS requires NMO_BUILD_ENGINE: the checkpoint region compiles into nmo_engine")
endif()
option(NMO_ENABLE_X87_EMULATION "Match historical CK2 parameter floating-point results" OFF)
option(NMO_ENABLE_SIMD "Enable SIMD optimizations" OFF)
option(NMO_USE_SYSTEM_ZLIB "Use system zlib when available (falls back to bundled miniz)" ON)

# Find bundled third-party dependencies through one shared entrypoint.
add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/deps" "${CMAKE_CURRENT_BINARY_DIR}/deps" EXCLUDE_FROM_ALL)

set(NMO_HAS_SYSTEM_ZLIB FALSE)
if(NMO_USE_SYSTEM_ZLIB AND NOT EMSCRIPTEN)
    find_package(ZLIB QUIET)
    if(ZLIB_FOUND AND TARGET ZLIB::ZLIB)
        set(NMO_HAS_SYSTEM_ZLIB TRUE)
        message(STATUS "Using system zlib: ${ZLIB_LIBRARIES} (version ${ZLIB_VERSION_STRING})")
    endif()
endif()
if(NOT NMO_HAS_SYSTEM_ZLIB)
    set(ZLIB_FOUND TRUE)
endif()
set(NMO_MINIZ_INCLUDE_DIRS "${NMO_MINIZ_DIR}" "${NMO_MINIZ_EXPORT_DIR}")

set(YYJSON_FOUND TRUE)
set(YYJSON_INCLUDE_DIRS "${NMO_YYJSON_DIR}/src")
set(YYJSON_LIBRARIES yyjson)

# Include directories
include_directories(${PROJECT_SOURCE_DIR}/include)
if(NMO_MINIZ_INCLUDE_DIRS)
    include_directories(SYSTEM ${NMO_MINIZ_INCLUDE_DIRS})
endif()
# yyjson include dirs are provided to targets that include yyjson directly (e.g. nmo_cli).

# Platform layer: what the library takes from the operating system
if(WIN32)
    set(NMO_PLATFORM_SOURCES "${PROJECT_SOURCE_DIR}/src/platform/platform_windows.c")
else()
    set(NMO_PLATFORM_SOURCES "${PROJECT_SOURCE_DIR}/src/platform/platform_posix.c")
endif()

# Core library sources
set(NMO_CORE_SOURCES
    src/platform/font_file.c
    src/core/allocator.c
    src/core/arena.c
    src/core/color.c
    src/core/error.c
    src/core/logger.c
    src/core/math.c
    src/core/version.c
    src/core/guid.c
    src/core/array.c
    src/core/arena_array.c
    src/core/bit_array.c
    src/core/string.c
    src/core/hash.c
    src/core/hash_table.c
    src/core/indexed_map.c
    src/core/hex.c
    src/core/parse.c
    src/core/utils.c
    src/core/path.c
    src/core/ownership.c
    src/core/refcount.c
    src/core/shared_library.c
)

if(NOT EMSCRIPTEN)
    list(APPEND NMO_CORE_SOURCES src/platform/threads.c)
endif()

if(NMO_ENABLE_CHECKPOINTS)
    add_library(nmo_lz4_objects OBJECT deps/lz4/lz4.c)
    set_target_properties(nmo_lz4_objects PROPERTIES POSITION_INDEPENDENT_CODE ON)
    if(MSVC)
        nmo_msvc_dependency_warnings(nmo_lz4_objects /WX-)
    else()
        target_compile_options(nmo_lz4_objects PRIVATE -Wno-error)
    endif()
endif()

# IO layer sources
set(NMO_IO_SOURCES
    src/io/io.c
    src/io/io_file.c
    src/io/io_memory.c
    src/io/io_mmap.c
    src/io/txn.c
)

# Format layer sources
set(NMO_FORMAT_SOURCES
    src/format/perf_stats.c
    src/format/zlib_codec.c
    src/format/header.c
    src/format/header1.c
    src/format/nmo_data.c
    src/format/object.c
    src/format/manager.c
    src/format/chunk.c
    src/format/chunk_serialize.c
    src/format/chunk_deserialize.c
    src/format/chunk_stream.c
    src/format/chunk_primitives.c
    src/format/chunk_arrays.c
    src/format/chunk_subchunks.c
    src/format/chunk_compression.c
    src/format/chunk_remap.c
    src/format/chunk_residue.c
    src/format/chunk_bitmap.c
    src/format/chunk_pool.c
    src/format/manager_registry.c
    src/format/nmo_id_remap.c
    src/format/nmo_image.c
    src/format/nmo_image_codec.c
    src/format/nmo_plane_codec.c
    src/format/nmo_stb_adapter.c
    src/format/audio_decode.c
    src/format/audio_midi.c
    src/format/interface_chunk.c
    src/format/interface_chunk_write.c
    src/format/interface_copy.c
    src/format/interface_edit.c
    src/format/obj_parser.c
)

# Object layer sources
set(NMO_OBJECT_SOURCES
    src/object/context.c
    src/object/object_type_common.c
    src/object/object_enums.c
    src/object/object_structs.c
    src/object/bitmap_slots.c
    src/object/parameter_subchunks.c
    src/object/object_types.c
    src/object/object_repository.c
    src/object/ref.c
    src/object/object_query_index.c
    src/object/object_index.c
    src/object/object_system.c
    src/object/mutable_refs.c
    src/object/shadow_storage.c
    src/object/builtin/object_vtables.c
    src/object/builtin/ckobject_schemas.c
    src/object/builtin/ckbeobject_schemas.c
    src/object/builtin/cksceneobject_schemas.c
    src/object/builtin/ckrenderobject_schemas.c
    src/object/builtin/ckparameter_schemas.c
    src/object/builtin/ckparameterin_schemas.c
    src/object/builtin/ckparameterout_schemas.c
    src/object/builtin/ckparameterlocal_schemas.c
    src/object/builtin/ckparameteroperation_schemas.c
    src/object/builtin/ckgroup_schemas.c
    src/object/builtin/cklevel_schemas.c
    src/object/builtin/ckscene_schemas.c
    src/object/builtin/ckbehavior_schemas.c
    src/object/builtin/ckbehaviorio_schemas.c
    src/object/builtin/ckbehaviorlink_schemas.c
    src/object/builtin/ckinterfaceobjectmanager_schemas.c
    src/object/builtin/ckdataarray_schemas.c
    src/object/builtin/ckmessagemanager_schemas.c
    src/object/builtin/ckattributemanager_schemas.c
    src/object/builtin/cktimemanager_schemas.c
    src/object/builtin/ckbehaviormanager_schemas.c
    src/object/builtin/cksynchro_schemas.c
    src/object/builtin/cksound_schemas.c
    src/object/builtin/ckgrid_schemas.c
    src/object/builtin/cklayer_schemas.c
    src/object/builtin/ckplace_schemas.c
    src/object/builtin/ck3dentity_schemas.c
    src/object/builtin/ckcamera_schemas.c
    src/object/builtin/cktargetcamera_schemas.c
    src/object/builtin/ck3dobject_schemas.c
    src/object/builtin/ck2dentity_schemas.c
    src/object/builtin/cksprite_schemas.c
    src/object/builtin/cksprite3d_schemas.c
    src/object/builtin/ckspritetext_schemas.c
    src/object/builtin/cktexture_schemas.c
    src/object/builtin/ckmaterial_schemas.c
    src/object/builtin/cklight_schemas.c
    src/object/builtin/cktargetlight_schemas.c
    src/object/builtin/ckmesh_schemas.c
    src/object/builtin/ckmesh_geometry.c
    src/object/builtin/ckpatchmesh_schemas.c
    src/object/builtin/ckcurve_schemas.c
    src/object/builtin/ckcharacter_schemas.c
    src/object/builtin/ckanimation_schemas.c
    src/object/builtin/ckkinematicchain_schemas.c
    src/object/builtin/ckrendercontext_schemas.c
    src/object/nmo_ref_graph.c
    src/object/nmo_ref_enumerate.c
)

if(NMO_ENABLE_X87_EMULATION)
    set(NMO_PARAMETER_MATH_SOURCE src/type/parameter_math_x87.c)
else()
    set(NMO_PARAMETER_MATH_SOURCE src/type/parameter_math_native.c)
endif()

# Type System sources
set(NMO_TYPE_SOURCES
    ${NMO_PARAMETER_MATH_SOURCE}
    src/type/object_ancestor_state.c
    src/type/interface_chunk_types.c
    src/type/type_registry.c
    src/type/type_registry_vtable.c
    src/type/type_registry_register.c
    src/type/type_registry_hierarchy.c
    src/type/type_registry_metadata.c
    src/type/type_runtime.c
    src/type/plugin_support.c
    src/type/operation_registry.c
    src/type/type_parser.c
    src/type/type_registry_enum.c
    src/type/type_registry_struct.c
    src/type/type_registry_struct_values.c
    src/type/type_string.c
    src/type/type_keyboard.c
    src/type/builtin_type_values.c
    src/type/builtin_type_format.c
    src/type/builtin_type_parse.c
    src/type/builtin_types.c
    src/type/builtin_operations.c
    src/type/builtin_arithmetic.c
    src/type/builtin_logic.c
    src/type/builtin_bitwise.c
    src/type/builtin_trigonometry.c
    src/type/builtin_vector.c
    src/type/builtin_math.c
    src/type/nmo_reflection.c
    src/type/type_view.c
    src/type/type_query.c
)

# Extension layer sources
set(NMO_EXTENSION_SOURCES
    src/extension/bb_registry.c
    src/extension/extension_registry.c
    src/extension/extension_loader.c
    src/extension/extension_host.c
    src/extension/virtools_data_plugin.c
    src/extension/virtools_loader.c
)

# Document layer sources
set(NMO_RUNTIME_SOURCES
    src/document/object_hierarchy.c
    src/document/object_query.c
    src/document/object_import.c
    src/document/object_refs.c
    src/document/object_summary.c
    src/document/document.c
    src/document/document_open.c
    src/document/document_edit_journal.c
    src/document/document_edit.c
    src/document/document_edit_animation.c
    src/document/document_edit_asset.c
    src/document/document_mesh_optimize.c
    src/document/mesh_optimize.c
    src/document/document_edit_behavior.c
    src/document/document_edit_common.c
    src/document/document_edit_entity.c
    src/document/document_edit_file.c
    src/document/document_edit_manager.c
    src/document/document_edit_object.c
    src/document/document_edit_param.c
    src/document/document_edit_scene.c
    src/document/document_edit_sound.c
    src/document/object_system.c
    src/document/serializer.c
    src/document/serializer_layout.c
    src/document/load_file.c
    src/document/document_state.c
    src/document/deserializer.c
    src/document/id_mapping.c
    src/document/save_id_remap.c
    src/document/reference_resolver.c
    src/document/runtime_kernel.c
    src/document/runtime_ref_remap.c
    src/document/runtime_ref_redirect.c
    src/document/object_state_copy.c
    src/document/document_build.c
    src/document/object_source.c
    src/document/runtime_delete.c
)

# Document layer sources
set(NMO_DOCUMENT_SOURCES
    src/document/object_diff.c
    src/document/object_diff_match.c
    src/document/object_diff_solve.c
    src/document/document_file_state.c
    src/document/document_export.c
    src/document/document_load.c
    src/document/document_objects.c
    src/document/document_save.c
    src/document/document_compare.c
    src/document/document_compare_result.c
    src/document/document_stats.c
    src/document/scene_query.c
    src/document/scene_raster.c
)

# Chunk layer sources
set(NMO_CHUNK_SOURCES
    src/chunk/chunk_index.c
    src/chunk/chunk_inspect.c
)

# Export layer sources
set(NMO_EXPORT_SOURCES
    src/export/export_dot.c
    src/export/export_gltf.c
    src/export/export_hexdump.c
    src/export/export_json_util.c
)

# Behavior layer sources
set(NMO_BEHAVIOR_SOURCES
    src/behavior/behavior_acceleration.c
    src/behavior/interface_view.c
    src/behavior/behavior_boundary.c
    src/behavior/behavior_graph.c
    src/behavior/behavior_index.c
    src/behavior/behavior_op_block.c
    src/behavior/behavior_query.c
    src/behavior/behavior_view.c
    src/behavior/script_edit_graph.c
    src/behavior/script_index.c
    src/behavior/script_model.c
    src/behavior/script_model_path.c
    src/behavior/script_trace_view.c
    src/behavior/script_walker.c
    src/behavior/param_value.c
)

# Combine all sources (yyjson compiled directly into nmo)
set(NMO_SOURCES
    ${NMO_PLATFORM_SOURCES}
    ${NMO_CORE_SOURCES}
    ${NMO_IO_SOURCES}
    ${NMO_FORMAT_SOURCES}
    ${NMO_TYPE_SOURCES}
    ${NMO_OBJECT_SOURCES}
    ${NMO_RUNTIME_SOURCES}
    ${NMO_DOCUMENT_SOURCES}
    ${NMO_CHUNK_SOURCES}
    ${NMO_EXPORT_SOURCES}
    ${NMO_BEHAVIOR_SOURCES}
    ${NMO_EXTENSION_SOURCES}
    ${NMO_YYJSON_DIR}/src/yyjson.c
)

# Create the core library. The Lua runtime (src/lua, target nmo_lua) and the
# project authoring layer (src/project, target nmo_project) are separate
# components declared below; the core does not depend on either of them.
include(cmake/NmoSharedLibrary.cmake)
if(NMO_BUILD_SHARED)
    add_library(nmo SHARED ${NMO_SOURCES})
    nmo_shared_library(nmo)
    if(WIN32)
        # Data imports require dllimport even with automatic function exports.
        target_compile_definitions(nmo INTERFACE NMO_IMPORT_DATA)
    endif()
else()
    add_library(nmo STATIC ${NMO_SOURCES})
endif()

option(NMO_USE_MPG123 "Decode MP3 with system mpg123 when available" ON)
if(NMO_USE_MPG123 AND NOT EMSCRIPTEN)
    find_path(NMO_MPG123_INCLUDE_DIR mpg123.h)
    find_library(NMO_MPG123_LIBRARY mpg123)
    if(NMO_MPG123_INCLUDE_DIR AND NMO_MPG123_LIBRARY)
        target_include_directories(nmo PRIVATE ${NMO_MPG123_INCLUDE_DIR})
        target_link_libraries(nmo PRIVATE ${NMO_MPG123_LIBRARY})
        target_compile_definitions(nmo PRIVATE NMO_HAS_MPG123=1)
    endif()
endif()

target_compile_definitions(nmo PRIVATE NMO_BUILDING_CORE=1)
if(NOT EMSCRIPTEN)
    target_compile_definitions(nmo PRIVATE NMO_HAS_THREADS=1)
endif()

target_compile_definitions(nmo PUBLIC $<$<CONFIG:Debug>:NMO_ENABLE_DEBUG_ASSERTS>)

# Link dependencies: use system zlib when enabled and found, else compile bundled miniz.
if(NMO_HAS_SYSTEM_ZLIB)
    target_compile_definitions(nmo PRIVATE NMO_HAS_SYSTEM_ZLIB=1)
    target_link_libraries(nmo PRIVATE ZLIB::ZLIB)
    set(NMO_CONFIG_FIND_ZLIB "find_dependency(ZLIB)")
else()
    target_sources(nmo PRIVATE $<TARGET_OBJECTS:nmo_miniz_objects>)
    set(NMO_CONFIG_FIND_ZLIB "")
endif()

target_include_directories(nmo
    PUBLIC
        "$<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>"
    PRIVATE
        ${PROJECT_SOURCE_DIR}/deps
        ${NMO_YYJSON_DIR}/src
)

# Enable threads support
find_package(Threads REQUIRED)
target_link_libraries(nmo PUBLIC Threads::Threads)
if(APPLE)
    target_link_libraries(nmo PUBLIC "-framework CoreFoundation")
endif()

# Link against math library on Unix-like platforms for pow()/friends
if(UNIX)
    target_link_libraries(nmo PUBLIC m)
endif()

# Set library properties
set_target_properties(nmo PROPERTIES
    PUBLIC_HEADER "include/nmo.h"
)

# Installation rules
include(GNUInstallDirs)

install(TARGETS nmo EXPORT libnmoTargets
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    PUBLIC_HEADER DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
    INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
)

set(_nmo_engine_header_exclusions)
if(NOT NMO_BUILD_ENGINE)
    set(_nmo_engine_header_exclusions
        PATTERN "nmo_engine.h" EXCLUDE
        PATTERN "engine" EXCLUDE
        PATTERN "bb" EXCLUDE
        PATTERN "render" EXCLUDE
        PATTERN "region" EXCLUDE
    )
endif()
install(DIRECTORY include/
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
    FILES_MATCHING
    PATTERN "*.h"
    PATTERN "app/*" EXCLUDE
    PATTERN "schema" EXCLUDE
    ${_nmo_engine_header_exclusions}
)

# The platform layer for the programs of this project. A static libnmo brings it;
# a shared one does not export it, so they get a copy of their own.
if(NMO_BUILD_SHARED)
    add_library(nmo_tool_platform STATIC ${NMO_PLATFORM_SOURCES})
    target_link_libraries(nmo_tool_platform PUBLIC nmo)
else()
    add_library(nmo_tool_platform INTERFACE)
    target_link_libraries(nmo_tool_platform INTERFACE nmo)
endif()
target_include_directories(nmo_tool_platform INTERFACE "${PROJECT_SOURCE_DIR}/src")

# Optional components built on the core library, each with its own library. In a
# shared build edit, Lua and project compile into nmo, and the engine and the
# block packs are libraries of their own (nmo_engine, nmo_bb). The Lua and
# project components build on the edit component.
set(NMO_THIRD_PARTY_DOCDIR "${CMAKE_INSTALL_DOCDIR}/third-party")
include(cmake/NmoEmbedText.cmake)
include(cmake/NmoUtf8CodePage.cmake)
include(cmake/NmoSDL3.cmake)
set(NMO_CK2_SOURCE_DIR "" CACHE PATH "NeMo2 source tree for the optional CK2 plugin bridge")
set(NMO_CK2_LIBRARY_DIR "" CACHE PATH "Directory containing the NeMo2 CK2 and VxMath shared libraries")
set(NMO_IVP_SOURCE_DIR "" CACHE PATH "libivp source tree: builds the libivp physics provider (nmo_physics_ivp)")
set(NMO_NEMOFLOW_SOURCE_DIR "" CACHE PATH "NeMoFlow source tree: builds the optional NeMoFlow middleware component (nmo_flow)")
option(NMO_RENDER "Build the renderer of the engine's frames and its software backend (nmo_render, nmo_render_soft; no graphics API, no window)" ON)
option(NMO_RENDER_GL "Build the renderer's OpenGL backend (nmo_render_gl); implies NMO_RENDER" OFF)
option(NMO_RENDER_GPU "Build the renderer's SDL_GPU backend (nmo_render_gpu: Metal or Vulkan; needs SDL3); implies NMO_RENDER" OFF)
option(NMO_RENDER_GL3
       "Build the renderer's GL3 backend (nmo_render_gl3: OpenGL 3.3 core, OpenGL ES 3.0 or WebGL 2; needs SDL3); implies NMO_RENDER"
       OFF)
# Under Emscripten the view and the player are what a build is for: the web player.
set(_nmo_web_default OFF)
if(EMSCRIPTEN)
    set(_nmo_web_default ON)
endif()
option(NMO_VIEWER "Build the SDL3 view of the engine (nmo_view, nmo behavior run --window); implies NMO_RENDER_GL3 everywhere, and also NMO_RENDER_GL and NMO_RENDER_GPU except under Emscripten" ${_nmo_web_default})
option(NMO_PLAYER "Build nmo's player (apps/web: the web player under Emscripten; a window or headless elsewhere)" ${_nmo_web_default})

if(NMO_BUILD_ENGINE)
    set(NMO_ENGINE_SOURCE_DIR "${PROJECT_SOURCE_DIR}" CACHE INTERNAL "The engine's source tree")
    add_subdirectory(src/engine)
    add_subdirectory(src/bb)
    if(NMO_ENABLE_CHECKPOINTS)
        add_subdirectory(src/sim_pool)
    endif()
    if(NMO_CK2_SOURCE_DIR OR NMO_CK2_LIBRARY_DIR)
        add_subdirectory(src/ck2_bridge)
    endif()
    if(NMO_IVP_SOURCE_DIR)
        add_subdirectory(src/physics_ivp)
    endif()
    if(NMO_RENDER OR NMO_RENDER_GL OR NMO_RENDER_GPU OR NMO_RENDER_GL3 OR NMO_VIEWER)
        add_subdirectory(src/render)
    endif()
    if(NMO_VIEWER)
        add_subdirectory(src/view)
    endif()
endif()
add_subdirectory(src/edit)
if(NMO_NEMOFLOW_SOURCE_DIR)
    add_subdirectory(src/flow)
endif()
add_subdirectory(src/lua)
add_subdirectory(src/project)

# CMake package: find_package(libnmo) provides the nmo::nmo target.
include(CMakePackageConfigHelpers)
set(NMO_CMAKE_INSTALL_DIR "${CMAKE_INSTALL_LIBDIR}/cmake/libnmo")
install(EXPORT libnmoTargets
    NAMESPACE nmo::
    DESTINATION ${NMO_CMAKE_INSTALL_DIR}
)
configure_package_config_file(
    "${PROJECT_SOURCE_DIR}/cmake/libnmoConfig.cmake.in"
    "${PROJECT_BINARY_DIR}/libnmoConfig.cmake"
    INSTALL_DESTINATION ${NMO_CMAKE_INSTALL_DIR}
    PATH_VARS CMAKE_INSTALL_DATADIR
)
# Minor releases may break the API before 1.0 (see docs/api-tiers.md).
write_basic_package_version_file(
    "${PROJECT_BINARY_DIR}/libnmoConfigVersion.cmake"
    COMPATIBILITY SameMinorVersion
)
install(FILES
    "${PROJECT_BINARY_DIR}/libnmoConfig.cmake"
    "${PROJECT_BINARY_DIR}/libnmoConfigVersion.cmake"
    DESTINATION ${NMO_CMAKE_INSTALL_DIR}
)

# pkg-config: the prefix is derived from the .pc location, so an unpacked
# release archive works wherever it is extracted.
set(_nmo_pc_system_libs ${CMAKE_THREAD_LIBS_INIT})
if(NMO_USE_MPG123 AND NOT EMSCRIPTEN AND NMO_MPG123_INCLUDE_DIR AND NMO_MPG123_LIBRARY)
    list(APPEND _nmo_pc_system_libs -lmpg123)
endif()
if(APPLE)
    list(APPEND _nmo_pc_system_libs "-framework CoreFoundation")
endif()
if(UNIX)
    list(APPEND _nmo_pc_system_libs -lm)
endif()
if(NMO_HAS_SYSTEM_ZLIB)
    list(APPEND _nmo_pc_system_libs -lz)
endif()
string(REPLACE ";" " " _nmo_pc_system_libs "${_nmo_pc_system_libs}")
if(NMO_BUILD_SHARED)
    set(NMO_PC_LIBS "")
    set(NMO_PC_LIBS_PRIVATE "${_nmo_pc_system_libs}")
else()
    set(NMO_PC_LIBS "${_nmo_pc_system_libs}")
    set(NMO_PC_LIBS_PRIVATE "")
endif()
configure_file("${PROJECT_SOURCE_DIR}/cmake/libnmo.pc.in" "${PROJECT_BINARY_DIR}/libnmo.pc" @ONLY)
install(FILES "${PROJECT_BINARY_DIR}/libnmo.pc"
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig
)

set(NMO_RUNTIME_DATA_FILES
    data/virtools_building_blocks.json
    data/virtools_building_blocks_ext.json
    data/virtools_building_block_layouts.json
    data/virtools_operation_functions.json
    data/virtools_operation_types.json
    data/virtools_parameter_types.json
    data/virtools_plugins.json
)

# Keep the build-tree CLI relocatable in the same way as an installed CLI.
# nmo resolves runtime metadata relative to its executable, so stage the data
# directory beside the build outputs instead of relying on the caller's CWD.
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/data")
foreach(_nmo_data_file IN LISTS NMO_RUNTIME_DATA_FILES)
    get_filename_component(_nmo_data_name "${_nmo_data_file}" NAME)
    configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/${_nmo_data_file}"
        "${CMAKE_BINARY_DIR}/data/${_nmo_data_name}"
        COPYONLY
    )
endforeach()

install(FILES
    ${NMO_RUNTIME_DATA_FILES}
    DESTINATION ${CMAKE_INSTALL_DATADIR}/libnmo/data
)

# Licenses of libnmo and of every third-party project compiled into it.
install(FILES LICENSE README.md CHANGELOG.md
    DESTINATION ${CMAKE_INSTALL_DOCDIR}
)
set(_nmo_packaged_dependencies miniz yyjson stb)
if(NMO_ENABLE_CHECKPOINTS)
    list(APPEND _nmo_packaged_dependencies lz4)
endif()
foreach(_nmo_dep IN LISTS _nmo_packaged_dependencies)
    install(FILES "${PROJECT_SOURCE_DIR}/deps/${_nmo_dep}/LICENSE"
        DESTINATION ${NMO_THIRD_PARTY_DOCDIR}
        RENAME ${_nmo_dep}-LICENSE
    )
endforeach()
# Build the CLI before tests so they can depend on nmo_cli
if(NMO_BUILD_TOOLS)
    add_subdirectory(cli)
endif()
if(NMO_BUILD_ENGINE)
    add_subdirectory(run)
    if(NMO_PLAYER)
        add_subdirectory(apps/web)
    endif()
endif()

# Tests and examples define their own main and may recompile CLI sources
# with different feature flags. Link the profiled library without applying
# its control-flow data to these unrelated translation units.
if(NMO_PGO_PROFILE)
    add_compile_options("$<$<CONFIG:Release>:-fno-profile-instr-use>")
endif()

# Build tests
if(NMO_BUILD_TESTS)
    enable_testing()
    if(NMO_IS_TOP_LEVEL)
        add_subdirectory(tests)
    else()
        add_subdirectory(tests/support)
    endif()
endif()

# Build examples
if(NMO_BUILD_EXAMPLES AND NMO_IS_TOP_LEVEL)
    add_subdirectory(examples)
endif()

# Print configuration summary
# API reference: `cmake --build <build> --target nmo_docs` writes <build>/docs/html
# from the public headers and the format and API documents, when Doxygen is found.
find_package(Doxygen QUIET)
if(DOXYGEN_FOUND)
    set(DOXYGEN_PROJECT_NAME "libnmo")
    set(DOXYGEN_PROJECT_NUMBER "${PROJECT_VERSION}")
    set(DOXYGEN_PROJECT_BRIEF "${PROJECT_DESCRIPTION}")
    set(DOXYGEN_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/docs")
    set(DOXYGEN_GENERATE_LATEX NO)
    set(DOXYGEN_OPTIMIZE_OUTPUT_FOR_C YES)
    set(DOXYGEN_EXTRACT_ALL YES)
    set(DOXYGEN_EXTRACT_STATIC NO)
    set(DOXYGEN_RECURSIVE YES)
    set(DOXYGEN_FILE_PATTERNS "*.h" "*.md")
    set(DOXYGEN_STRIP_FROM_PATH "${PROJECT_SOURCE_DIR}/include" "${PROJECT_SOURCE_DIR}")
    set(DOXYGEN_STRIP_FROM_INC_PATH "${PROJECT_SOURCE_DIR}/include")
    set(DOXYGEN_USE_MDFILE_AS_MAINPAGE "${PROJECT_SOURCE_DIR}/README.md")
    set(DOXYGEN_MARKDOWN_SUPPORT YES)
    set(DOXYGEN_ENABLE_PREPROCESSING YES)
    set(DOXYGEN_MACRO_EXPANSION YES)
    set(DOXYGEN_EXPAND_ONLY_PREDEF YES)
    set(DOXYGEN_PREDEFINED "NMO_API=")
    if(NMO_ENABLE_CHECKPOINTS)
        list(APPEND DOXYGEN_PREDEFINED "NMO_HAS_CHECKPOINTS=1")
    endif()
    # Headers mark who owns a returned pointer with @ownership
    set(DOXYGEN_ALIASES "ownership=@par Ownership:^^")
    # Heading anchors as GitHub makes them, which the documents link to
    set(DOXYGEN_MARKDOWN_ID_STYLE GITHUB)
    set(DOXYGEN_EXCLUDE "${PROJECT_SOURCE_DIR}/docs/Virtools")
    set(DOXYGEN_INCLUDED_BY_GRAPH NO)
    set(DOXYGEN_DOT_GRAPH_MAX_NODES 100)
    set(DOXYGEN_WARN_IF_UNDOCUMENTED NO)
    set(DOXYGEN_WARN_IF_INCOMPLETE_DOC NO)
    set(DOXYGEN_QUIET YES)
    doxygen_add_docs(nmo_docs
        "${PROJECT_SOURCE_DIR}/include"
        "${PROJECT_SOURCE_DIR}/README.md"
        "${PROJECT_SOURCE_DIR}/CHANGELOG.md"
        "${PROJECT_SOURCE_DIR}/CONTRIBUTING.md"
        "${PROJECT_SOURCE_DIR}/docs"
        WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
        COMMENT "Generating the libnmo API reference")
endif()

message(STATUS "")
message(STATUS "libnmo configuration summary:")
message(STATUS "  Version:       ${PROJECT_VERSION}")
message(STATUS "  Build type:    ${CMAKE_BUILD_TYPE}")
message(STATUS "  C compiler:    ${CMAKE_C_COMPILER}")
message(STATUS "  C standard:    C${CMAKE_C_STANDARD}")
message(STATUS "  Build tests:   ${NMO_BUILD_TESTS}")
message(STATUS "  Build tools:   ${NMO_BUILD_TOOLS}")
message(STATUS "  Build examples: ${NMO_BUILD_EXAMPLES}")
message(STATUS "  Build engine:  ${NMO_BUILD_ENGINE}")
message(STATUS "  Enable SIMD:   ${NMO_ENABLE_SIMD}")
message(STATUS "  Build shared:  ${NMO_BUILD_SHARED}")
if(CMAKE_C_COMPILER_LAUNCHER)
    message(STATUS "  C launcher:    ${CMAKE_C_COMPILER_LAUNCHER}")
endif()
if(NMO_NEMOFLOW_SOURCE_DIR)
    message(STATUS "  NeMoFlow:      ${NMO_NEMOFLOW_SOURCE_DIR}")
endif()
message(STATUS "  API reference: ${DOXYGEN_FOUND} (target nmo_docs)")
message(STATUS "  MinGW static runtime: ${NMO_MINGW_STATIC_RUNTIME}")
if(NMO_HAS_SYSTEM_ZLIB)
    message(STATUS "  ZLIB backend:  system zlib (${ZLIB_VERSION_STRING})")
else()
    message(STATUS "  ZLIB backend:  bundled miniz")
endif()
message(STATUS "  yyjson found:  ${YYJSON_FOUND}")
message(STATUS "")
