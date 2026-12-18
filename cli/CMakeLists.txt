# CLI tools

if(NOT YYJSON_FOUND)
    message(FATAL_ERROR "nmo requires yyjson. Ensure deps/yyjson is synced or provide a system installation.")
endif()

# The CLI and REPL test executables use the same behavior run implementation.
add_library(nmo_cli_behavior_run INTERFACE)
if(TARGET nmo_engine)
    target_sources(nmo_cli_behavior_run INTERFACE
        "${CMAKE_CURRENT_SOURCE_DIR}/nmo_run_host.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/nmo_run_file_branch.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/commands/nmo_cmd_behavior_run.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/commands/nmo_cmd_behavior_run_report.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/commands/nmo_run_checkpoint.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/commands/nmo_run_pool.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/commands/nmo_cmd_behavior_run_lua.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/commands/nmo_cmd_behavior_run_save.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/commands/nmo_cmd_behavior_run_uses.c"
    )
    if(NMO_ENABLE_CHECKPOINTS AND TARGET nmo_physics_ivp)
        target_sources(nmo_cli_behavior_run INTERFACE
            "${CMAKE_CURRENT_SOURCE_DIR}/commands/nmo_run_observation.c"
            "${CMAKE_CURRENT_SOURCE_DIR}/commands/nmo_run_pool_local.c"
            "${CMAKE_CURRENT_SOURCE_DIR}/commands/nmo_run_scheduler.c"
            "${CMAKE_CURRENT_SOURCE_DIR}/commands/nmo_run_scheduler_cost.c"
        )
        target_link_libraries(nmo_cli_behavior_run INTERFACE Threads::Threads nmo_sim_pool)
    endif()
    target_link_libraries(nmo_cli_behavior_run INTERFACE
        nmo_bb_virtools nmo_bb_physics nmo_bb_terratools nmo_engine
    )
    target_compile_definitions(nmo_cli_behavior_run INTERFACE NMO_CLI_HAS_ENGINE)
else()
    target_sources(nmo_cli_behavior_run INTERFACE
        "${CMAKE_CURRENT_SOURCE_DIR}/commands/nmo_cmd_behavior_run_disabled.c"
    )
endif()

# CLI - group/action architecture
add_executable(nmo_cli
    # Entry point
    nmo_cli_main.c
    nmo_command_registry.c
    nmo_cli_dispatch.c
    nmo_cli_common.c
    nmo_cli_output.c
    nmo_cli_json.c
    nmo_cli_record.c
    nmo_edit_report_json.c
    nmo_patch_anchor.c
    nmo_cli_sort.c
    nmo_cli_write.c

    # Session management
    nmo_tool_owner.c
    nmo_tool_session.c
    nmo_tool_common.c

    # Command framework
    nmo_cmd_ctx.c
    nmo_opt.c
    nmo_cmd_core.c

    # REPL support
    nmo_repl_session.c
    nmo_repl_repl.c
    nmo_repl_util.c
    nmo_repl_commands.c
    nmo_repl_input.c

    # Command groups
    commands/nmo_cmd_file.c
    commands/nmo_cmd_chunk.c
    commands/nmo_cmd_object.c
    commands/nmo_cmd_object_refs.c
    commands/nmo_cmd_object_write.c
    commands/nmo_cmd_debug.c
    commands/nmo_cmd_repl.c
    commands/nmo_cmd_type.c
    commands/nmo_cmd_validate.c
    commands/nmo_cmd_resource.c
    commands/nmo_cmd_behavior.c
    commands/nmo_cmd_behavior_show.c
    commands/nmo_cmd_behavior_flow.c
    commands/nmo_cmd_behavior_graph.c
    commands/nmo_cmd_behavior_rewrite.c
    commands/nmo_cmd_behavior_search.c
    commands/nmo_cmd_behavior_interface.c
    commands/nmo_cmd_behavior_interface_comment.c
    commands/nmo_cmd_behavior_interface_layout.c
    commands/nmo_cmd_behavior_interface_link.c
    commands/nmo_cmd_behavior_interface_show.c
    commands/nmo_cmd_behavior_link.c
    commands/nmo_cmd_patch.c
    commands/nmo_cmd_parameter.c
    commands/nmo_cmd_script.c
    commands/nmo_cmd_script_analyze.c
    commands/nmo_cmd_script_edit.c
    commands/nmo_cmd_script_graph.c
    commands/nmo_cmd_script_param.c
    commands/nmo_cmd_script_run.c
    commands/nmo_cmd_script_view.c
    commands/nmo_cmd_convert.c
    commands/nmo_cmd_diff.c
    commands/nmo_cmd_extension.c
    commands/nmo_cmd_texture.c
    commands/nmo_cmd_data.c
    commands/nmo_cmd_group.c
    commands/nmo_cmd_scene.c
    commands/nmo_cmd_entity.c
    commands/nmo_cmd_material.c
    commands/nmo_cmd_mesh.c
    commands/nmo_cmd_animation.c
    commands/nmo_cmd_completion.c
)
set_target_properties(nmo_cli PROPERTIES OUTPUT_NAME nmo)
nmo_use_utf8_code_page(nmo_cli)
target_link_libraries(nmo_cli PRIVATE nmo_project nmo_lua nmo_edit nmo_cli_behavior_run nmo yyjson)
# The tools reach the system through libnmo's platform layer. A static libnmo
# brings it; a shared one does not export it, so the tools build their own.
if(NMO_BUILD_SHARED)
    target_sources(nmo_cli PRIVATE "${PROJECT_SOURCE_DIR}/${NMO_PLATFORM_SOURCES}")
    if(NOT DEFINED CMAKE_INSTALL_RPATH AND (APPLE OR CMAKE_EXECUTABLE_FORMAT STREQUAL "ELF"))
        if(IS_ABSOLUTE "${CMAKE_INSTALL_LIBDIR}")
            # An absolute library destination stays fixed when --prefix moves the CLI.
            set(_nmo_cli_install_rpath "${CMAKE_INSTALL_LIBDIR}")
        else()
            file(RELATIVE_PATH _nmo_cli_libdir "${CMAKE_INSTALL_FULL_BINDIR}" "${CMAKE_INSTALL_FULL_LIBDIR}")
            if(APPLE)
                set(_nmo_cli_origin "@loader_path")
            else()
                set(_nmo_cli_origin "$ORIGIN")
            endif()
            set(_nmo_cli_install_rpath "${_nmo_cli_origin}/${_nmo_cli_libdir}")
        endif()
        set_target_properties(nmo_cli PROPERTIES INSTALL_RPATH "${_nmo_cli_install_rpath}")
    endif()
endif()
if(NMO_ENABLE_CHECKPOINTS AND TARGET nmo_physics_ivp)
    target_compile_definitions(nmo_cli PRIVATE NMO_HAS_CHECKPOINT_PROBE=1)
endif()
if(TARGET nmo_physics_ivp)
    target_link_libraries(nmo_cli PRIVATE nmo_physics_ivp)
    if(EXISTS "${NMO_IVP_SOURCE_DIR}/include/ivp/base/ivp_message.h")
        target_link_libraries(nmo_cli PRIVATE ivp)
        target_compile_definitions(nmo_cli PRIVATE NMO_CLI_IVP_MESSAGES=1)
    endif()
endif()
if(TARGET nmo_view)
    target_link_libraries(nmo_cli PRIVATE nmo_view)
endif()
if(TARGET nmo_render_soft)
    target_link_libraries(nmo_cli PRIVATE nmo_render_soft)
endif()
if(TARGET nmo_render_gpu)
    target_link_libraries(nmo_cli PRIVATE nmo_render_gpu)
endif()

# The analyses `nmo script analyze` bundles, compiled into nmo_cmd_script_analyze.c.
foreach(_nmo_analysis IN ITEMS summary messages arrays interactions diff unresolved lint gate)
    set(_nmo_analysis_inc "${CMAKE_CURRENT_BINARY_DIR}/analyze/${_nmo_analysis}.lua.inc")
    nmo_embed_text("${CMAKE_CURRENT_SOURCE_DIR}/lua/analyze/${_nmo_analysis}.lua"
                   "${_nmo_analysis_inc}")
    target_sources(nmo_cli PRIVATE "${_nmo_analysis_inc}")
endforeach()
target_include_directories(nmo_cli PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")

if(MINGW AND NMO_MINGW_STATIC_RUNTIME)
    target_link_options(nmo_cli PRIVATE -static)
endif()

# Include commands subdirectory
target_include_directories(nmo_cli PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

# isocline (REPL line editing). Resolution order:
#   1. deps/isocline/CMakeLists.txt   locally checked-out copy
#   2. FetchContent                    pinned upstream archive (default)
option(NMO_USE_ISOCLINE "Use isocline for REPL line editing" ON)
set(NMO_ISOCLINE_COMMIT "8d6dc1ef95b1b46711e66eb23d39d4467a0fcdac")
set(NMO_ISOCLINE_URL "https://github.com/daanx/isocline/archive/${NMO_ISOCLINE_COMMIT}.tar.gz")
set(NMO_ISOCLINE_SHA256 "0a2149aa99bdffc0c430aa4ecfcdc378bd5f98565eef10991475db52b33f607b")
if(NMO_USE_ISOCLINE)
    # Only the sources are used. isocline's own CMake project adds -Werror,
    # a shared variant, and install rules that would put isocline into the
    # libnmo install tree, so the static library is built here instead.
    if(EXISTS "${CMAKE_SOURCE_DIR}/deps/isocline/src/isocline.c")
        set(NMO_ISOCLINE_DIR "${CMAKE_SOURCE_DIR}/deps/isocline")
        message(STATUS "isocline enabled for REPL line editing (deps/isocline)")
    else()
        include(FetchContent)
        set(_nmo_isocline_fetch_args
            URL "${NMO_ISOCLINE_URL}"
            URL_HASH "SHA256=${NMO_ISOCLINE_SHA256}"
        )
        if(CMAKE_VERSION VERSION_GREATER_EQUAL "3.24")
            list(APPEND _nmo_isocline_fetch_args DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
        endif()
        FetchContent_Declare(isocline_upstream ${_nmo_isocline_fetch_args})
        FetchContent_GetProperties(isocline_upstream)
        if(NOT isocline_upstream_POPULATED)
            if(POLICY CMP0169)
                cmake_policy(PUSH)
                cmake_policy(SET CMP0169 OLD)
            endif()
            FetchContent_Populate(isocline_upstream)
            if(POLICY CMP0169)
                cmake_policy(POP)
            endif()
        endif()
        set(NMO_ISOCLINE_DIR "${isocline_upstream_SOURCE_DIR}")
        message(STATUS "isocline enabled for REPL line editing (fetched ${NMO_ISOCLINE_COMMIT})")
    endif()
    # isocline.c includes the rest of its sources as one translation unit.
    add_library(isocline STATIC "${NMO_ISOCLINE_DIR}/src/isocline.c")
    target_include_directories(isocline PUBLIC "${NMO_ISOCLINE_DIR}/include")
    if(MSVC)
        target_compile_options(isocline PRIVATE /w)
    else()
        target_compile_options(isocline PRIVATE -w)
    endif()
    target_link_libraries(nmo_cli PRIVATE isocline)
    install(FILES "${NMO_ISOCLINE_DIR}/LICENSE"
        DESTINATION ${NMO_THIRD_PARTY_DOCDIR}
        RENAME isocline-LICENSE
    )
    target_compile_definitions(nmo_cli PRIVATE NMO_HAVE_ISOCLINE)
else()
    message(STATUS "isocline disabled, REPL will use basic fgets input")
endif()

# Installation
install(TARGETS nmo_cli
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/completions/"
    DESTINATION ${CMAKE_INSTALL_DATADIR}/completions
)
