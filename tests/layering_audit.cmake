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
set(layers platform core io format type extension object export document chunk behavior edit lua project)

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

# The core's public headers must not pull in the optional components: edit/,
# lua/ and project/ headers (and Lua's own lua.h) belong to nmo_edit, nmo_lua
# and nmo_project only. The components may include each other's headers
# downward: lua and project on top of edit.
file(GLOB_RECURSE public_headers "${SOURCE_DIR}/include/*.h")
set(component_violations "")
foreach(header IN LISTS public_headers)
    file(RELATIVE_PATH relative_path "${SOURCE_DIR}" "${header}")
    if(relative_path MATCHES "^include/(edit|lua|project)/"
       OR relative_path STREQUAL "include/nmo_edit.h"
       OR relative_path STREQUAL "include/nmo_lua.h"
       OR relative_path STREQUAL "include/nmo_project.h")
        continue()
    endif()
    file(STRINGS "${header}" include_lines
        REGEX "^[ \t]*#[ \t]*include[ \t]*\"(edit|lua|project)/")
    foreach(include_line IN LISTS include_lines)
        string(APPEND component_violations "${relative_path}: ${include_line}\n")
    endforeach()
endforeach()
if(component_violations)
    message(FATAL_ERROR
        "Layering audit failed: core public header includes an optional component\n"
        "${component_violations}"
        "Move the declaration into include/edit, include/lua or include/project, or forward-declare the type.\n")
endif()

# libnmo knows neither the engine nor the block packs, which are projects built
# on it (libnmo-engine, libnmo-bb): nothing here includes their headers.
set(engine_dependents "")
file(GLOB_RECURSE engine_candidates
    "${SOURCE_DIR}/src/*.c" "${SOURCE_DIR}/src/*.h" "${SOURCE_DIR}/include/*.h"
    "${SOURCE_DIR}/cli/*.c" "${SOURCE_DIR}/cli/*.h")
foreach(candidate IN LISTS engine_candidates)
    file(STRINGS "${candidate}" include_lines
        REGEX "^[ \t]*#[ \t]*include[ \t]*[\"<]((region|engine|bb|render)/|nmo_engine[.]h)")
    foreach(line IN LISTS include_lines)
        file(RELATIVE_PATH relative_path "${SOURCE_DIR}" "${candidate}")
        string(APPEND engine_dependents "  ${relative_path}: ${line}\n")
    endforeach()
endforeach()
if(engine_dependents)
    message(FATAL_ERROR
        "Layering audit failed: libnmo depends on the engine or a block pack\n${engine_dependents}"
        "Let the engine pass in what the code needs.\n")
endif()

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

# Forbid duplicate ENG_VEC / NMO_VEC container macros across src/ and include/.
file(GLOB_RECURSE vec_check_sources
    "${SOURCE_DIR}/src/*.c" "${SOURCE_DIR}/src/*.h"
    "${SOURCE_DIR}/include/*.h")
set(vec_macro_violations "")
foreach(source_file IN LISTS vec_check_sources)
    file(STRINGS "${source_file}" vec_lines
        REGEX "(^|[^A-Za-z0-9_])(ENG_VEC|ENG_VEC_PUSH|eng_vec_reserve|NMO_VEC|NMO_VEC_PUSH|NMO_STORAGE_PUSH)([^A-Za-z0-9_]|$)")
    if(vec_lines)
        file(RELATIVE_PATH rel_path "${SOURCE_DIR}" "${source_file}")
        string(APPEND vec_macro_violations "  ${rel_path}\n")
    endif()
endforeach()
if(vec_macro_violations)
    message(FATAL_ERROR
        "Container audit failed: duplicate ENG_VEC/NMO_VEC container macro(s) found:\n"
        "${vec_macro_violations}"
        "Use nmo_array_t / NMO_ARRAY_* from include/core/nmo_array.h instead.\n")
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
