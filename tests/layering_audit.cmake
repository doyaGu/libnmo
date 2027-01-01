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
set(layers platform core io format type extension object export document chunk behavior region engine bb physics_ivp sim_pool render view edit lua project)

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
file(GLOB_RECURSE engine_headers "${SOURCE_DIR}/include/engine/*.h" "${SOURCE_DIR}/include/nmo_engine.h")
foreach(header IN LISTS engine_headers)
    file(RELATIVE_PATH relative_path "${SOURCE_DIR}" "${header}")
    file(STRINGS "${header}" include_lines REGEX "^[ \t]*#[ \t]*include[ \t]*\"bb/")
    foreach(include_line IN LISTS include_lines)
        string(APPEND pack_violations "${relative_path}: ${include_line}\n")
    endforeach()
endforeach()
# Block-pack extension headers under include/engine/sdk/ are reserved for the engine,
# block packs, and optional block/graph bridges (src/ck2_bridge, src/flow).
file(GLOB_RECURSE sdk_consumer_candidates
    "${SOURCE_DIR}/include/*.h"
    "${SOURCE_DIR}/src/*.c" "${SOURCE_DIR}/src/*.h" "${SOURCE_DIR}/src/*.cpp" "${SOURCE_DIR}/src/*.m"
    "${SOURCE_DIR}/cli/*.c" "${SOURCE_DIR}/cli/*.h"
    "${SOURCE_DIR}/run/*.c" "${SOURCE_DIR}/run/*.h"
    "${SOURCE_DIR}/apps/*.c" "${SOURCE_DIR}/apps/*.h")
set(sdk_boundary_violations "")
foreach(candidate IN LISTS sdk_consumer_candidates)
    file(RELATIVE_PATH relative_path "${SOURCE_DIR}" "${candidate}")
    if(relative_path MATCHES "^(include/engine/sdk|src/(engine|bb|ck2_bridge|flow))/")
        continue()
    endif()
    file(STRINGS "${candidate}" sdk_includes
        REGEX "^[ \t]*#[ \t]*include[ \t]*\"([^\"]*/)?engine/sdk/")
    foreach(line IN LISTS sdk_includes)
        string(APPEND sdk_boundary_violations "  ${relative_path}: ${line}\n")
    endforeach()
endforeach()
if(sdk_boundary_violations)
    message(FATAL_ERROR
        "Engine SDK header boundary regression:\n${sdk_boundary_violations}"
        "Only include/engine/sdk/, src/engine/, src/bb/, src/ck2_bridge/, and src/flow/ may include engine/sdk/ headers.\n")
endif()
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

# The engine component is optional (NMO_BUILD_ENGINE) and builds on libnmo as
# any other program does. The layer order cannot say either: it lets edit, lua
# and project use the engine, and the engine use libnmo's private headers.
# - Nothing outside the component includes its headers or names its macros, so
#   libnmo builds, installs and links without it.
# - The component reaches the rest of libnmo through include/ only.
# Includes are resolved to the file they name, so their spelling does not
# matter. layering_calls_audit.py checks the same for functions.
set(engine_component region engine bb physics_ivp sim_pool render view ck2_bridge flow)
# Platform code that compiles into nmo_engine
set(engine_platform_files src/platform/checkpoint_pages.c src/platform/checkpoint_pages.h)
# The programs that run documents in the engine: run/ (`nmo behavior run`) and
# nmo's player (apps/web). As the CLI, they reach the operating system through
# src/platform/platform.h.
set(engine_host_regex "^(apps/|run/)")

string(REPLACE ";" "|" engine_component_regex "${engine_component}")
set(engine_header_regex "^include/((region|engine|bb|render)/|nmo_engine[.]h$)")
file(GLOB source_dirs RELATIVE "${SOURCE_DIR}/src" LIST_DIRECTORIES true "${SOURCE_DIR}/src/*")
foreach(source_subdir IN LISTS source_dirs)
    if(IS_DIRECTORY "${SOURCE_DIR}/src/${source_subdir}" AND
       NOT source_subdir IN_LIST layers AND NOT source_subdir IN_LIST engine_component)
        message(FATAL_ERROR
            "src/${source_subdir} is in neither layers nor engine_component (tests/layering_audit.cmake), "
            "so no audit covers it.\n")
    endif()
endforeach()

set(component_sources "")
foreach(tree IN ITEMS src include cli run apps)
    foreach(extension IN ITEMS c h cpp m)
        list(APPEND component_globs "${SOURCE_DIR}/${tree}/*.${extension}")
    endforeach()
endforeach()
file(GLOB_RECURSE component_sources RELATIVE "${SOURCE_DIR}" ${component_globs})
set(engine_dependents "")
set(engine_macro_users "")
set(private_header_users "")
foreach(source IN LISTS component_sources)
    set(in_engine FALSE)
    set(engine_host FALSE)
    if(source MATCHES "${engine_host_regex}")
        set(engine_host TRUE)
    elseif(source MATCHES "^src/(${engine_component_regex})/" OR source MATCHES "${engine_header_regex}" OR
           source IN_LIST engine_platform_files)
        set(in_engine TRUE)
    endif()
    get_filename_component(source_dir "${SOURCE_DIR}/${source}" DIRECTORY)
    file(STRINGS "${SOURCE_DIR}/${source}" include_lines REGEX "^[ \t]*#[ \t]*include[ \t]*[\"<]")
    foreach(line IN LISTS include_lines)
        string(REGEX REPLACE "^[^\"<]*[\"<]([^\">]+)[\">].*$" "\\1" include_path "${line}")
        set(target "")
        foreach(base IN ITEMS "${source_dir}" "${SOURCE_DIR}/include" "${SOURCE_DIR}/src")
            if(EXISTS "${base}/${include_path}")
                get_filename_component(target "${base}/${include_path}" ABSOLUTE)
                file(RELATIVE_PATH target "${SOURCE_DIR}" "${target}")
                break()
            endif()
        endforeach()
        if(target MATCHES "^src/(${engine_component_regex})/" OR target MATCHES "${engine_header_regex}" OR
           target IN_LIST engine_platform_files)
            if(NOT in_engine AND NOT engine_host)
                string(APPEND engine_dependents "  ${source}: ${line}\n")
            endif()
        elseif(target MATCHES "^src/" AND (in_engine OR engine_host))
            if(engine_host AND target STREQUAL "src/platform/platform.h")
                continue()
            endif()
            string(APPEND private_header_users "  ${source}: ${line}\n")
        endif()
    endforeach()
    if(NOT in_engine AND source MATCHES "^(src|include)/")
        file(STRINGS "${SOURCE_DIR}/${source}" macro_lines
            REGEX "(^|[^A-Za-z0-9_])NMO_(HAS_CHECKPOINTS|COW_ENABLED|BUILD_ENGINE|ENGINE_GUARD_DOCUMENTS|HAS_PHYSICS_IVP|HAS_VIEW|HAS_RENDER_[A-Z0-9]+)([^A-Za-z0-9_]|$)")
        foreach(line IN LISTS macro_lines)
            string(APPEND engine_macro_users "  ${source}: ${line}\n")
        endforeach()
    endif()
endforeach()
if(engine_dependents OR engine_macro_users)
    message(FATAL_ERROR
        "Engine component audit failed: the engine is optional, but code outside it depends on it\n"
        "${engine_dependents}${engine_macro_users}"
        "Move the code into the engine component, or let the engine pass in what it needs.\n")
endif()
if(private_header_users)
    message(FATAL_ERROR
        "Engine/libnmo internal header regression:\n${private_header_users}"
        "Use a public libnmo header (include/), or publish what the engine needs in one.\n")
endif()

# Each engine module owns its state: only its own directory touches the
# engine's member that holds it (engine-><member>); the rest of src/ goes
# through the module's functions (engine_<module>*.h) and its managers.
# The render context's state is render/'s and frame/'s, which assembles the
# frame from it (frame/ was split from render/ for the module order only):
# owners are separated by "|".
set(engine_state_owners
    saved_states:kernel/lifecycle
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
set(engine_slot_owners
    CAMERAS:render/view CURVES:kernel/entity3d PORTALS:render/visibility
    ENTITIES:kernel/entity3d MATERIALS:objects/material ENTITIES2D:objects/entity2d
    LIGHTS:render/lighting SYNCHROS:kernel/graph INPUT:io/input
    SOUNDS:io/audio MIDI:io/audio STOCK_SOUND:io/audio
    TEXTURES:objects/texture MESHES:objects/mesh
    ANIMATIONS:motion/animation CHARACTERS:motion/animation
    FLOORS:motion/floor GRIDS:motion/grid GRID_PATH:motion/grid
    HOST:kernel/object RENDER:render/context|render/frame VIEW_TINT:render/context
    ENVIRONMENT:render/environment SCENE_EFFECTS:render/environment SKY:render/environment
    FONT:io/media COLLISION:motion/collision PHYSICS:motion/physics
    STENCIL_SHADOWS:render/effects
    PARTICLES:services/particles VISUALS:render/effects SCENE_DRAW_QUEUE:render/effects
    LIGHTMAP:render/lighting PORTAL_VISIBILITY:render/visibility LOD:render/visibility)
foreach(entry IN LISTS engine_slot_owners)
    string(REPLACE ":" ";" pair "${entry}")
    list(GET pair 0 slot_name)
    list(GET pair 1 owner)
    foreach(source IN LISTS engine_sources)
        if(source STREQUAL "src/engine/kernel/object/manager.h" OR source MATCHES "^src/engine/(${owner})/")
            continue()
        endif()
        file(STRINGS "${SOURCE_DIR}/${source}" slot_lines REGEX "ENG_MANAGER_SLOT_${slot_name}([^A-Za-z0-9_]|$)")
        foreach(line IN LISTS slot_lines)
            string(APPEND state_boundary_violations "  ${source}: ${line} (ENG_MANAGER_SLOT_${slot_name} is src/engine/${owner}/'s)\n")
        endforeach()
    endforeach()
endforeach()
file(STRINGS "${SOURCE_DIR}/src/engine/engine_internal.h" engine_internal_domain_includes
    REGEX "^[ \t]*#[ \t]*include[ \t]*\"[^\"]*(objects|render|motion|io|services)/|^[ \t]*#[ \t]*include[ \t]*\"[^\"]*kernel/(entity3d/curve|graph/synchro)[.]h\"")
foreach(line IN LISTS engine_internal_domain_includes)
    string(APPEND state_boundary_violations "  src/engine/engine_internal.h: ${line} (domain module header belongs in consumers, not engine_internal.h)\n")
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
set(engine_modules texture material mesh context sprite3d entity2d audio animation floor view lighting mesh_edit visibility media kinematic collision physics grid input particles environment frame effects operations)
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
    "${SOURCE_DIR}/run/*.c" "${SOURCE_DIR}/run/*.h"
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
    "${SOURCE_DIR}/run/*.c" "${SOURCE_DIR}/run/*.h"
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

# Engine and building-block sources must allocate through world_allocator or
# host_allocator rather than raw C heap functions.
set(raw_heap_violations "")
foreach(source IN LISTS engine_sources)
    if(NOT source MATCHES "^src/(engine|bb)/" OR source STREQUAL "src/engine/kernel/base/base.h")
        continue()
    endif()
    file(STRINGS "${SOURCE_DIR}/${source}" heap_lines
        REGEX "(^|[^A-Za-z0-9_.>])(malloc|calloc|realloc|free)[ \t]*\\(")
    foreach(line IN LISTS heap_lines)
        if(line MATCHES "^[ \t]*(/[/*]|\\*|#)")
            continue()
        endif()
        string(STRIP "${line}" clean_line)
        string(APPEND raw_heap_violations "  ${source}: ${clean_line}\n")
    endforeach()
endforeach()
if(raw_heap_violations)
    message(FATAL_ERROR
        "Engine allocator audit failed: raw C heap usage in engine/bb files:\n"
        "${raw_heap_violations}"
        "Use engine->world_allocator or nmo_engine_host_allocator instead.\n")
endif()

# Only kernel/graph/ owns block_util.h and inline block port helpers.
file(GLOB_RECURSE engine_only_sources RELATIVE "${SOURCE_DIR}"
    "${SOURCE_DIR}/src/engine/*.c" "${SOURCE_DIR}/src/engine/*.h")
set(block_util_violations "")
foreach(source IN LISTS engine_only_sources)
    if(source MATCHES "^src/engine/kernel/graph/")
        continue()
    endif()
    file(STRINGS "${SOURCE_DIR}/${source}" bu_includes
        REGEX "^[ \t]*#[ \t]*include[ \t]*\"[^\"]*block_util[.]h\"")
    foreach(line IN LISTS bu_includes)
        string(APPEND block_util_violations "  ${source}: ${line}\n")
    endforeach()
endforeach()
if(block_util_violations)
    message(FATAL_ERROR
        "Engine block-port audit failed: block_util.h included outside src/engine/kernel/graph/:\n"
        "${block_util_violations}")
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

# Neither src/engine/ nor src/bb/ may include private src/ headers from another layer.
file(GLOB_RECURSE engine_bb_sources "${SOURCE_DIR}/src/engine/*.c" "${SOURCE_DIR}/src/engine/*.h"
                                    "${SOURCE_DIR}/src/bb/*.c" "${SOURCE_DIR}/src/bb/*.h")
set(cross_layer_src_violations "")
foreach(source_file IN LISTS engine_bb_sources)
    file(RELATIVE_PATH relative_path "${SOURCE_DIR}" "${source_file}")
    if(relative_path MATCHES "^src/engine/")
        set(own_root "src/engine/")
    else()
        set(own_root "src/bb/")
    endif()
    file(STRINGS "${source_file}" rel_includes REGEX "^[ \t]*#[ \t]*include[ \t]*\"[.].*\"")
    foreach(inc_line IN LISTS rel_includes)
        if(NOT inc_line MATCHES "\"([^\"]+)\"")
            continue()
        endif()
        set(inc_path "${CMAKE_MATCH_1}")
        get_filename_component(source_dir "${source_file}" DIRECTORY)
        get_filename_component(resolved "${source_dir}/${inc_path}" ABSOLUTE)
        file(RELATIVE_PATH rel_resolved "${SOURCE_DIR}" "${resolved}")
        if(rel_resolved MATCHES "^src/" AND NOT rel_resolved MATCHES "^${own_root}")
            string(APPEND cross_layer_src_violations "  ${relative_path}: #include \"${inc_path}\" -> ${rel_resolved}\n")
        endif()
    endforeach()
endforeach()
if(cross_layer_src_violations)
    message(FATAL_ERROR
        "Layering audit failed: cross-layer private src/ include(s) in engine or bb:\n"
        "${cross_layer_src_violations}"
        "Promote the needed interface under include/<layer>/ instead.\n")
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
