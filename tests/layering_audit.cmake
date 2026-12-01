# Layering audit
#
# The library is organised as a stack (see README, "Layer Stack"). A source
# file in one layer may include public headers from layers at or below its
# own. Every upward include that exists today is listed in
# tests/layering_allowlist.txt so the debt is visible and can be paid down;
# this audit fails only when a new upward include is introduced.
# tests/layering_calls_audit.py checks the functions a file uses, which an
# include check cannot see when a header pulls in another layer transitively.
#
# Usage: cmake -DSOURCE_DIR=<repo root> -P layering_audit.cmake

if(NOT SOURCE_DIR)
    message(FATAL_ERROR "SOURCE_DIR is required")
endif()

# Lowest layer first. Must match the README layer table.
set(layers platform core io format type extension object export document chunk behavior region engine bb physics_ivp render view edit lua project)

file(STRINGS "${SOURCE_DIR}/tests/layering_allowlist.txt" allowlist_lines)
set(allowlist "")
foreach(line IN LISTS allowlist_lines)
    string(STRIP "${line}" line)
    if(line STREQUAL "" OR line MATCHES "^#")
        continue()
    endif()
    list(APPEND allowlist "${line}")
endforeach()

file(GLOB_RECURSE source_files "${SOURCE_DIR}/src/*.c" "${SOURCE_DIR}/src/*.h")

set(violations "")
set(seen "")
foreach(source_file IN LISTS source_files)
    file(RELATIVE_PATH relative_path "${SOURCE_DIR}" "${source_file}")
    if(NOT relative_path MATCHES "^src/([a-z_]+)/")
        continue()
    endif()
    set(file_layer "${CMAKE_MATCH_1}")
    list(FIND layers "${file_layer}" file_rank)
    if(file_rank EQUAL -1)
        continue()
    endif()

    # A relative include of another layer's private header ("../document/x.h")
    # is a dependency on that layer too.
    file(STRINGS "${source_file}" include_lines
        REGEX "^[ \t]*#[ \t]*include[ \t]*\"(\\.\\./)*[a-z_]+/")
    foreach(include_line IN LISTS include_lines)
        if(NOT include_line MATCHES "\"((\\.\\./)*)([a-z_]+)/([^\"]+)\"")
            continue()
        endif()
        set(include_layer "${CMAKE_MATCH_3}")
        set(include_path "${CMAKE_MATCH_1}${include_layer}/${CMAKE_MATCH_4}")
        # An include that resolves beside the including file names the layer it
        # lands in, which its first component need not be (the engine's render/
        # group is not src/render/); any other names a public header.
        get_filename_component(source_dir "${source_file}" DIRECTORY)
        get_filename_component(target "${source_dir}/${include_path}" ABSOLUTE)
        if(EXISTS "${target}")
            file(RELATIVE_PATH target_path "${SOURCE_DIR}/src" "${target}")
            if(NOT target_path MATCHES "^([a-z_]+)/")
                continue()
            endif()
            set(include_layer "${CMAKE_MATCH_1}")
        endif()
        list(FIND layers "${include_layer}" include_rank)
        if(include_rank EQUAL -1 OR NOT include_rank GREATER file_rank)
            continue()
        endif()
        set(entry "${relative_path} ${include_path}")
        list(APPEND seen "${entry}")
        list(FIND allowlist "${entry}" allowed)
        if(allowed EQUAL -1)
            string(APPEND violations
                "${relative_path} (${file_layer}) includes ${include_path} (${include_layer}, higher layer)\n")
        endif()
    endforeach()
endforeach()

# The core's public headers must not pull in the optional components: region/,
# engine/, bb/, render/, edit/, lua/ and project/ headers (and Lua's own lua.h)
# belong to nmo_engine (region/ included), the block packs (nmo_bb_*),
# nmo_render, nmo_edit, nmo_lua and nmo_project only. The components may include
# each other's headers downward: engine and edit, the packs on top of engine,
# then lua and project on top of edit.
file(GLOB_RECURSE public_headers "${SOURCE_DIR}/include/*.h")
set(component_violations "")
foreach(header IN LISTS public_headers)
    file(RELATIVE_PATH relative_path "${SOURCE_DIR}" "${header}")
    if(relative_path MATCHES "^include/(region|engine|bb|render|edit|lua|project)/"
       OR relative_path STREQUAL "include/nmo_engine.h"
       OR relative_path STREQUAL "include/nmo_edit.h"
       OR relative_path STREQUAL "include/nmo_lua.h"
       OR relative_path STREQUAL "include/nmo_project.h")
        continue()
    endif()
    file(STRINGS "${header}" include_lines
        REGEX "^[ \t]*#[ \t]*include[ \t]*\"(region|engine|bb|render|edit|lua|project)/")
    foreach(include_line IN LISTS include_lines)
        string(APPEND component_violations "${relative_path}: ${include_line}\n")
    endforeach()
endforeach()
if(component_violations)
    message(FATAL_ERROR
        "Layering audit failed: core public header includes an optional component\n"
        "${component_violations}"
        "Move the declaration into include/region, include/engine, include/bb, include/render, include/edit, include/lua or include/project, or forward-declare the type.\n")
endif()

# The engine knows no block pack: its public headers include no bb/ header
# (the src/ check above covers its sources). Each pack builds on the engine
# through public headers and knows no other pack: a file of src/bb/<pack>/
# includes neither another pack's files nor its public header.
set(pack_violations "")
file(GLOB engine_headers "${SOURCE_DIR}/include/engine/*.h" "${SOURCE_DIR}/include/nmo_engine.h")
foreach(header IN LISTS engine_headers)
    file(RELATIVE_PATH relative_path "${SOURCE_DIR}" "${header}")
    file(STRINGS "${header}" include_lines REGEX "^[ \t]*#[ \t]*include[ \t]*\"bb/")
    foreach(include_line IN LISTS include_lines)
        string(APPEND pack_violations "${relative_path}: ${include_line}\n")
    endforeach()
endforeach()
file(GLOB pack_dirs LIST_DIRECTORIES true "${SOURCE_DIR}/src/bb/*")
set(packs "")
foreach(pack_dir IN LISTS pack_dirs)
    if(IS_DIRECTORY "${pack_dir}")
        get_filename_component(pack "${pack_dir}" NAME)
        list(APPEND packs "${pack}")
    endif()
endforeach()
foreach(pack IN LISTS packs)
    file(GLOB_RECURSE pack_files "${SOURCE_DIR}/src/bb/${pack}/*.c" "${SOURCE_DIR}/src/bb/${pack}/*.h")
    foreach(pack_file IN LISTS pack_files)
        file(RELATIVE_PATH relative_path "${SOURCE_DIR}" "${pack_file}")
        file(STRINGS "${pack_file}" include_lines REGEX "^[ \t]*#[ \t]*include[ \t]*\"")
        foreach(include_line IN LISTS include_lines)
            foreach(other IN LISTS packs)
                if(NOT other STREQUAL pack AND
                   (include_line MATCHES "\"bb/nmo_bb_${other}\\.h\"" OR
                    include_line MATCHES "\"(\\.\\./)+${other}/"))
                    string(APPEND pack_violations "${relative_path} (${pack}): ${include_line}\n")
                endif()
            endforeach()
        endforeach()
    endforeach()
endforeach()
if(pack_violations)
    message(FATAL_ERROR
        "Layering audit failed: the engine includes a block pack, or a pack another pack\n"
        "${pack_violations}"
        "Keep the engine free of packs; share what packs need through the engine (src/engine).\n")
endif()

# Block packs and their shared helpers use the public engine interfaces.
file(GLOB_RECURSE block_sources RELATIVE "${SOURCE_DIR}"
    "${SOURCE_DIR}/src/bb/*.c" "${SOURCE_DIR}/src/bb/*.h")
foreach(source IN LISTS block_sources)
    file(STRINGS "${SOURCE_DIR}/${source}" block_boundary_violations
        REGEX "(^|[^A-Za-z0-9_])eng_[A-Za-z0-9_]+|->[ \t]*(engine|node)([^A-Za-z0-9_]|$)|[.][.]/engine/|engine_internal|engine_block_util|bb_sdk[.]h")
    if(block_boundary_violations)
        message(FATAL_ERROR
            "Engine/BB boundary regression in ${source}:\n"
            "${block_boundary_violations}\n"
            "Use the public nmo_engine_* block API instead of engine representation details.\n")
    endif()
endforeach()

# The engine's Parameter Operations (src/engine/operations/) meet the rest
# of the engine at one seam: the parameter code (src/engine/kernel/object/param.c) finds
# and runs them through src/engine/services/operations/operations.h, whose table the
# engine's composition (src/engine/modules.c) hands it. Nothing else in src/
# includes that header, and only the operations files include their own.
file(GLOB_RECURSE engine_sources RELATIVE "${SOURCE_DIR}"
    "${SOURCE_DIR}/src/*.c" "${SOURCE_DIR}/src/*.h" "${SOURCE_DIR}/src/*.cpp")
set(operation_boundary_violations "")
foreach(source IN LISTS engine_sources)
    if(source MATCHES "^src/engine/services/operations/")
        continue()
    endif()
    file(STRINGS "${SOURCE_DIR}/${source}" operation_includes
        REGEX "^[ \t]*#[ \t]*include[ \t]*\"[^\"]*(services/operations/operations|operations_internal)[.]h\"")
    if(source STREQUAL "src/engine/kernel/object/param.c")
        list(FILTER operation_includes EXCLUDE REGEX "\"([.][.]/)+services/operations/operations[.]h\"")
    elseif(source STREQUAL "src/engine/modules.c")
        list(FILTER operation_includes EXCLUDE REGEX "\"services/operations/operations[.]h\"")
    endif()
    foreach(line IN LISTS operation_includes)
        string(APPEND operation_boundary_violations "  ${source}: ${line}\n")
    endforeach()
endforeach()
if(operation_boundary_violations)
    message(FATAL_ERROR
        "Engine/Parameter Operations boundary regression:\n${operation_boundary_violations}"
        "Run operations through eng_operation_run() or eng_operation_execute(); only the parameter code "
        "(src/engine/kernel/object/param.c) uses services/operations/operations.h.\n")
endif()

# libnmo is the database the engine runs on. The engine uses its public
# document and behavior headers (documents, live access, clones), never
# their *_internal.h headers.
set(internal_header_violations "")
foreach(source IN LISTS engine_sources)
    if(NOT source MATCHES "^src/engine/")
        continue()
    endif()
    file(STRINGS "${SOURCE_DIR}/${source}" internal_header_lines
        REGEX "^[ \t]*#[ \t]*include[ \t]*\"([.][.]/)+(document|behavior)/[A-Za-z0-9_]*[.]h\"")
    foreach(line IN LISTS internal_header_lines)
        string(APPEND internal_header_violations "  ${source}: ${line}\n")
    endforeach()
endforeach()
if(internal_header_violations)
    message(FATAL_ERROR
        "Engine/libnmo internal header regression:\n${internal_header_violations}"
        "Publish what the engine needs in a public libnmo header instead.\n")
endif()

# Each engine module owns its state: only its own directory touches the
# engine's member that holds it (engine-><member>); the rest of src/ goes
# through the module's functions (engine_<module>*.h) and its managers.
# The render context's state is render/'s and frame/'s, which assembles the
# frame from it (frame/ was split from render/ for the module order only):
# owners are separated by "|".
set(engine_state_owners
    audio:io/audio midi:io/audio input:io/input textures:objects/texture materials:objects/material
    meshes:objects/mesh entities2d:objects/entity2d lights:render/lighting
    portals:render/visibility render:render/context|render/frame
    animations:motion/animation characters:motion/animation
    floors:motion/floor grids:motion/grid
    curves:kernel/entity3d synchros:kernel/graph saved_states:kernel/lifecycle
    host:kernel dynamic:kernel messages:kernel)
set(state_boundary_violations "")
foreach(entry IN LISTS engine_state_owners)
    string(REPLACE ":" ";" pair "${entry}")
    list(GET pair 0 member)
    list(GET pair 1 owner)
    foreach(source IN LISTS engine_sources)
        if(source MATCHES "^src/engine/(${owner})/")
            continue()
        endif()
        file(STRINGS "${SOURCE_DIR}/${source}" state_lines REGEX "engine->${member}([^A-Za-z0-9_]|$)")
        foreach(line IN LISTS state_lines)
            string(APPEND state_boundary_violations "  ${source}: ${line} (engine->${member} is src/engine/${owner}/'s)\n")
        endforeach()
    endforeach()
endforeach()
foreach(source IN LISTS engine_sources)
    if(NOT source MATCHES "^src/engine/io/audio/")
        file(STRINGS "${SOURCE_DIR}/${source}" audio_lines
            REGEX "^[ \t]*#[ \t]*include[ \t]*\"[^\"]*audio_internal[.]h\"")
        foreach(line IN LISTS audio_lines)
            string(APPEND state_boundary_violations "  ${source}: ${line} (audio_internal.h is src/engine/io/audio/'s)\n")
        endforeach()
    endif()
endforeach()
if(state_boundary_violations)
    message(FATAL_ERROR
        "Engine module state boundary regression:\n${state_boundary_violations}"
        "Use the owning module's functions (its <module>*.h) or add a manager hook.\n")
endif()

# The engine's parts: the kernel (src/engine/kernel/) and its modules, each in
# a directory of its domain's group (src/engine/<group>/<module>/). A part
# reaches another only through that part's public headers, <module>.h and
# <module>_<x>.h (any kernel header), never a *_internal.h, and through the
# managers and object kinds.
set(engine_groups objects render motion io services)
set(engine_parts kernel)
file(GLOB engine_entries RELATIVE "${SOURCE_DIR}/src/engine" "${SOURCE_DIR}/src/engine/*")
foreach(entry IN LISTS engine_entries)
    if(IS_DIRECTORY "${SOURCE_DIR}/src/engine/${entry}" AND NOT entry STREQUAL "kernel")
        list(FIND engine_groups "${entry}" group_index)
        if(group_index EQUAL -1)
            message(FATAL_ERROR "src/engine/${entry} is neither the kernel nor a group in engine_groups (tests/layering_audit.cmake)\n")
        endif()
        file(GLOB group_entries RELATIVE "${SOURCE_DIR}/src/engine/${entry}" "${SOURCE_DIR}/src/engine/${entry}/*")
        foreach(module IN LISTS group_entries)
            if(IS_DIRECTORY "${SOURCE_DIR}/src/engine/${entry}/${module}")
                list(APPEND engine_parts "${entry}/${module}")
            endif()
        endforeach()
    endif()
endforeach()

# The engine's modules, lowest first. A module uses functions of the modules
# before it, never of those after it (layering_calls_audit.py checks the
# calls). The kernel is outside the order: it and the modules call each other.
# The kernel's own layers, lowest first (src/engine/kernel/<layer>/): base
# (object ID maps, trace, owner thread and core container aliases), world (nmo_world: the objects' records and
# state components, answered by a backend; for now object's, over the
# documents), object (modules, objects and their classes, kinds, visibility,
# attributes, arrays, parameters and 2D curve values, managers, host), entity3d (3D entities: matrices, hierarchy, curves,
# geometry and frustum queries), graph (the behavior graph machine: blocks,
# messages, scheduling, time) and lifecycle (the engine, its frames, scenes,
# copies and checkpoints). layering_calls_audit.py keeps a layer from calling
# a later one; the lifecycle layer hands the layers below it
# eng_lifecycle_services_t.
set(kernel_layers base world object entity3d graph lifecycle)
set(engine_modules texture material mesh context sprite3d entity2d audio animation floor view lighting mesh_edit visibility media kinematic collision physics grid input database interface particles environment frame effects operations)
set(unlisted_engine_parts "")
foreach(part IN LISTS engine_parts)
    get_filename_component(module "${part}" NAME)
    list(FIND engine_modules "${module}" module_index)
    if(module_index EQUAL -1 AND NOT part STREQUAL "kernel")
        string(APPEND unlisted_engine_parts "  src/engine/${part}\n")
    endif()
endforeach()
if(unlisted_engine_parts)
    message(FATAL_ERROR
        "Engine module(s) missing from engine_modules in tests/layering_audit.cmake:\n${unlisted_engine_parts}"
        "Add each to the order, after the modules it calls.\n")
endif()
set(engine_part_violations "")
foreach(source IN LISTS engine_sources)
    if(source MATCHES "^src/engine/kernel/")
        set(part "kernel")
    elseif(source MATCHES "^src/engine/([^/]+/[^/]+)/")
        set(part "${CMAKE_MATCH_1}")
    else()
        continue()
    endif()
    get_filename_component(source_dir "${source}" DIRECTORY)
    file(STRINGS "${SOURCE_DIR}/${source}" relative_includes
        REGEX "^[ \t]*#[ \t]*include[ \t]*\"[.][.]/")
    foreach(line IN LISTS relative_includes)
        string(REGEX REPLACE "^[^\"]*\"([^\"]+)\".*$" "\\1" include_path "${line}")
        get_filename_component(target "${SOURCE_DIR}/${source_dir}/${include_path}" ABSOLUTE)
        file(RELATIVE_PATH target_path "${SOURCE_DIR}/src/engine" "${target}")
        if(target_path MATCHES "^kernel/")
            set(target_part "kernel")
        elseif(target_path MATCHES "^([^/.][^/]*/[^/]+)/")
            set(target_part "${CMAKE_MATCH_1}")
        else()
            continue()
        endif()
        list(FIND engine_parts "${target_part}" target_index)
        if(target_part STREQUAL part OR target_index EQUAL -1)
            continue()
        endif()
        get_filename_component(header "${target_path}" NAME)
        get_filename_component(module "${target_part}" NAME)
        if(header MATCHES "_internal[.]h$" OR
           (NOT target_part STREQUAL "kernel" AND NOT header MATCHES "^${module}(_[a-z0-9_]+)?[.]h$"))
            string(APPEND engine_part_violations "  ${source}: ${line}\n")
        endif()
    endforeach()
endforeach()
if(engine_part_violations)
    message(FATAL_ERROR
        "Engine part boundary regression:\n${engine_part_violations}"
        "Declare what other parts need in the part's public header (<module>.h, <module>_<x>.h).\n")
endif()

# The CLI and optional IVP adapter consume the engine and block packs through
# their supported interfaces. Check relative paths of any depth.
file(GLOB_RECURSE consumers "${SOURCE_DIR}/cli/*.c" "${SOURCE_DIR}/cli/*.h"
                            "${SOURCE_DIR}/src/physics_ivp/*.c" "${SOURCE_DIR}/src/physics_ivp/*.h")
foreach(consumer IN LISTS consumers)
    file(STRINGS "${consumer}" private_includes
        REGEX "^[ \t]*#[ \t]*include[ \t]*\"(\\.\\./)+(src/)?(engine|bb)/")
    if(consumer MATCHES "/src/physics_ivp/")
        file(STRINGS "${consumer}" block_pack_includes REGEX "^[ \t]*#[ \t]*include[ \t]*\"bb/")
        list(APPEND private_includes ${block_pack_includes})
    endif()
    if(private_includes)
        message(FATAL_ERROR "Unsupported engine or block-pack include in ${consumer}: ${private_includes}")
    endif()
endforeach()

# Graphics APIs and window systems stay at the edges, so that a backend or a
# host can be replaced alone: a graphics API's headers (OpenGL, OpenGL ES,
# Vulkan, Metal, Direct3D) only in a backend of the renderer,
# src/render/<backend>/, and SDL's only in the view, src/view, and in the
# renderer's SDL_GPU and GL3 backends (src/render/gpu, src/render/gl3), which
# use it for a device and (GL3's tests) an offscreen context.
set(platform_violations "")
file(GLOB_RECURSE platform_files "${SOURCE_DIR}/src/*.c" "${SOURCE_DIR}/src/*.h" "${SOURCE_DIR}/src/*.m")
foreach(platform_file IN LISTS platform_files)
    file(RELATIVE_PATH relative_path "${SOURCE_DIR}" "${platform_file}")
    file(STRINGS "${platform_file}" include_lines
        REGEX "^[ \t]*#[ \t]*(include|import)[ \t]*<(GL|GLES[0-9]*|OpenGL|OpenGLES|vulkan|Metal|SDL[0-9]*)/|^[ \t]*#[ \t]*include[ \t]*<d3d[0-9a-z_]*\\.h>")
    foreach(include_line IN LISTS include_lines)
        if(include_line MATCHES "<SDL")
            if(NOT relative_path MATCHES "^src/(view|render/(gpu|gl3))/")
                string(APPEND platform_violations "${relative_path}: ${include_line} (SDL outside src/view, src/render/gpu and src/render/gl3)\n")
            endif()
        elseif(NOT relative_path MATCHES "^src/render/[a-z0-9_]+/")
            string(APPEND platform_violations "${relative_path}: ${include_line} (a graphics API outside a renderer backend)\n")
        endif()
    endforeach()
endforeach()
if(platform_violations)
    message(FATAL_ERROR
        "Layering audit failed: a graphics API or window system outside its edge\n"
        "${platform_violations}"
        "Draw through nmo_render's backend interface (src/render/render_internal.h); open windows in src/view.\n")
endif()

# The operating system stays behind the platform layer: no source outside
# src/platform, the library's or the command line tools', includes an
# operating system's headers (POSIX's, Windows'), asks for its extensions,
# or branches on which system it is built for. A renderer backend may pick
# where its graphics API's headers are, and nothing else.
set(os_violations "")
file(GLOB_RECURSE os_files "${SOURCE_DIR}/src/*.c" "${SOURCE_DIR}/src/*.h"
                           "${SOURCE_DIR}/cli/*.c" "${SOURCE_DIR}/cli/*.h"
                           "${SOURCE_DIR}/tools/*.c" "${SOURCE_DIR}/tools/*.h")
foreach(os_file IN LISTS os_files)
    file(RELATIVE_PATH relative_path "${SOURCE_DIR}" "${os_file}")
    if(relative_path MATCHES "^src/platform/")
        continue()
    endif()
    file(STRINGS "${os_file}" os_lines
        REGEX "^[ \t]*#[ \t]*include[ \t]*<(windows|unistd|dlfcn|fcntl|libgen|strings|dirent|pthread|io|direct|malloc)\\.h>|^[ \t]*#[ \t]*include[ \t]*<(sys|mach|mach-o)/|^[ \t]*#[ \t]*define[ \t]+_(POSIX_C|XOPEN|DARWIN_C|GNU|DEFAULT|BSD)_SOURCE|^[ \t]*#[ \t]*(if|ifdef|ifndef|elif).*(_WIN32|_WIN64|__APPLE__|__linux__|__unix__|__ANDROID__|__EMSCRIPTEN__|__FreeBSD__|__MINGW32__|_POSIX_C_SOURCE)")
    foreach(os_line IN LISTS os_lines)
        if(relative_path MATCHES "^src/render/[a-z0-9_]+/" AND os_line MATCHES "^[ \t]*#[ \t]*(if|ifdef|ifndef|elif)")
            continue()
        endif()
        string(APPEND os_violations "${relative_path}: ${os_line}\n")
    endforeach()
endforeach()
if(os_violations)
    message(FATAL_ERROR
        "Layering audit failed: the operating system outside the platform layer\n"
        "${os_violations}"
        "Add what is needed to src/platform/platform.h and implement it there.\n")
endif()

# Paths are UTF-8 on every system, and the C library's file calls take the
# ANSI code page on Windows: the library opens, removes and renames files by
# path only through the platform layer, and hands its libraries open files
# rather than paths. (The command line tools run with the UTF-8 code page.)
set(path_violations "")
file(GLOB_RECURSE path_files "${SOURCE_DIR}/src/*.c" "${SOURCE_DIR}/src/*.h")
foreach(path_file IN LISTS path_files)
    file(RELATIVE_PATH relative_path "${SOURCE_DIR}" "${path_file}")
    if(relative_path MATCHES "^src/platform/")
        continue()
    endif()
    file(STRINGS "${path_file}" path_lines
        REGEX "(^|[^A-Za-z0-9_.>])(fopen|freopen|remove|rename|tmpfile|yyjson_read_file|yyjson_write_file|yyjson_mut_write_file|luaL_loadfilex?|luaL_dofile|mz_zip_reader_init_file|mz_zip_writer_init_file|stbi_load|stbi_write_[a-z]+)[ \t]*\\(")
    foreach(path_line IN LISTS path_lines)
        string(STRIP "${path_line}" path_line)
        string(APPEND path_violations "${relative_path}: ${path_line}\n")
    endforeach()
endforeach()
if(path_violations)
    message(FATAL_ERROR
        "Layering audit failed: a file opened by path outside the platform layer\n"
        "${path_violations}"
        "Use nmo_platform_fopen, nmo_platform_remove or nmo_platform_replace (src/platform/platform.h).\n")
endif()

# Report allowlist entries that no longer exist so the list stays honest.
set(stale "")
foreach(entry IN LISTS allowlist)
    list(FIND seen "${entry}" present)
    if(present EQUAL -1)
        string(APPEND stale "  ${entry}\n")
    endif()
endforeach()

if(violations)
    message(FATAL_ERROR
        "Layering audit failed: new upward include(s)\n${violations}"
        "Move the dependency down the stack, or add the line to tests/layering_allowlist.txt with a justification commit.\n")
endif()
if(stale)
    message(FATAL_ERROR
        "Layering audit: allowlist entries no longer needed, remove them from tests/layering_allowlist.txt:\n${stale}")
endif()

list(LENGTH allowlist allowlist_count)
message(STATUS "Layering audit passed (${allowlist_count} allowlisted upward includes)")
