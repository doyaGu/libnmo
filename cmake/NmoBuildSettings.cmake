# How libnmo and the projects built on it (the engine, the block packs) compile:
# the C standard, warnings, sanitizers, fuzzing, profiles and ccache. Each
# project's top-level CMakeLists.txt includes it. The options of a directory
# reach its subdirectories, so a project inside another keeps the outer one's.
if(NMO_BUILD_SETTINGS_APPLIED)
    return()
endif()
set(NMO_BUILD_SETTINGS_APPLIED ON)

# Set C standard to C17
set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

option(NMO_BUILD_SHARED "Build shared library" OFF)
option(NMO_USE_CCACHE "Use ccache as compiler launcher when available" ON)
option(NMO_MINGW_STATIC_RUNTIME "Link MinGW CLI executables with the static runtime" OFF)

# Sanitizers are great for catching memory issues, but aren't available on all
# toolchains (notably some MinGW distributions on Windows). Keep them opt-in on
# Windows and on by default on non-Windows GCC/Clang Debug builds.
set(_nmo_enable_sanitizers_default OFF)
if(NOT MSVC AND NOT WIN32 AND NOT EMSCRIPTEN)
    set(_nmo_enable_sanitizers_default ON)
endif()
option(NMO_ENABLE_SANITIZERS "Enable ASan/UBSan in Debug builds when supported" ${_nmo_enable_sanitizers_default})

# Set default build type to Release
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

include("${CMAKE_CURRENT_LIST_DIR}/NmoProfile.cmake")

# WebAssembly (Emscripten): every program grows its memory as it needs
# (Ballance's files take a few hundred megabytes) and gets a stack as large as
# a desktop main thread's instead of Emscripten's 64 KiB.
if(EMSCRIPTEN)
    add_link_options(-sALLOW_MEMORY_GROWTH=1 -sMAXIMUM_MEMORY=4GB -sSTACK_SIZE=8MB)
endif()

set(NMO_SANITIZERS_ACTIVE OFF)

# Compiler flags
if(MSVC)
    # MSVC diagnoses standard C flexible array members as zero-sized arrays.
    add_compile_options(/W4 /WX /utf-8 $<$<COMPILE_LANGUAGE:C>:/wd4200>)
    # Replace conflicting flags on bundled dependencies instead of passing
    # both to cl.exe, which reports D9025 for each translation unit.
    function(nmo_msvc_dependency_warnings target level)
        get_property(options TARGET ${target} PROPERTY COMPILE_OPTIONS)
        if(level STREQUAL "/w")
            list(REMOVE_ITEM options /W4)
        else()
            list(REMOVE_ITEM options /WX)
        endif()
        set_property(TARGET ${target} PROPERTY COMPILE_OPTIONS ${options} ${level})
    endfunction()
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
    if(CMAKE_BUILD_TYPE STREQUAL "Release")
        add_compile_options(/O2)
    endif()
else()
    add_compile_options(-Wall -Wextra -Wpedantic -Wshadow -Werror)
    # A fused multiply-add rounds once where VxMath rounds twice. Clang fuses
    # by default on ARM64, so transforms would differ from every other target.
    add_compile_options(-ffp-contract=off)
    if(CMAKE_BUILD_TYPE STREQUAL "Release")
        add_compile_options(-O3)
    endif()
    if(CMAKE_BUILD_TYPE STREQUAL "Debug")
        add_compile_options(-g -O0)

        if(NMO_ENABLE_SANITIZERS)
            include(CheckCSourceCompiles)

            set(CMAKE_REQUIRED_FLAGS "-fsanitize=address -fsanitize=undefined")
            set(CMAKE_REQUIRED_LINK_OPTIONS -fsanitize=address -fsanitize=undefined)
            check_c_source_compiles("int main(void) { return 0; }" NMO_SANITIZERS_AVAILABLE)
            unset(CMAKE_REQUIRED_FLAGS)
            unset(CMAKE_REQUIRED_LINK_OPTIONS)

            if(NMO_SANITIZERS_AVAILABLE)
                set(NMO_SANITIZERS_ACTIVE ON)
                add_compile_options(-fsanitize=address -fsanitize=undefined)
                add_link_options(-fsanitize=address -fsanitize=undefined)
            else()
                message(WARNING "NMO_ENABLE_SANITIZERS is ON, but ASan/UBSan are not available; disabling.")
            endif()
        endif()
    endif()
endif()

# The optional components are static libraries that depend on the core, so a
# link line names libnmo.a more than once to satisfy the order. Apple's linker
# warns about that; the warning carries no information here.
if(APPLE)
    include(CheckCSourceCompiles)
    set(CMAKE_REQUIRED_LINK_OPTIONS -Wl,-no_warn_duplicate_libraries)
    check_c_source_compiles("int main(void) { return 0; }" NMO_LINKER_HAS_NO_WARN_DUPLICATE_LIBRARIES)
    unset(CMAKE_REQUIRED_LINK_OPTIONS)
    if(NMO_LINKER_HAS_NO_WARN_DUPLICATE_LIBRARIES)
        add_link_options(-Wl,-no_warn_duplicate_libraries)
    endif()
endif()

# libFuzzer builds of the harnesses in tests/fuzz. Everything is compiled with
# coverage instrumentation, ASan and UBSan, and undefined behavior aborts so the
# fuzzer counts it as a crash. Needs a Clang that ships libFuzzer (Apple's does
# not; Homebrew's llvm does).
option(NMO_BUILD_FUZZERS "Build the libFuzzer harnesses in tests/fuzz (Clang with libFuzzer)" OFF)
if(NMO_BUILD_FUZZERS)
    include(CheckCSourceCompiles)
    set(CMAKE_REQUIRED_FLAGS "-fsanitize=fuzzer")
    set(CMAKE_REQUIRED_LINK_OPTIONS -fsanitize=fuzzer)
    check_c_source_compiles(
        "#include <stddef.h>
        #include <stdint.h>
        int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) { (void)data; (void)size; return 0; }"
        NMO_LIBFUZZER_AVAILABLE)
    unset(CMAKE_REQUIRED_FLAGS)
    unset(CMAKE_REQUIRED_LINK_OPTIONS)
    if(NOT NMO_LIBFUZZER_AVAILABLE)
        message(FATAL_ERROR "NMO_BUILD_FUZZERS is ON, but ${CMAKE_C_COMPILER} cannot link with -fsanitize=fuzzer")
    endif()
    set(NMO_SANITIZERS_ACTIVE ON)
    add_compile_options(-fsanitize=fuzzer-no-link,address,undefined -fno-sanitize-recover=undefined -g)
    add_link_options(-fsanitize=address,undefined)
endif()

# Automatically enable ccache when installed, unless the caller already set a
# compiler launcher or opted out with -DNMO_USE_CCACHE=OFF. In sandboxes where
# ccache's default cache directory is not writable, fall back to a shared temp
# cache directory so builds stay cached without failing on permissions.
if(NMO_USE_CCACHE AND NOT EMSCRIPTEN
        AND NOT CMAKE_C_COMPILER_LAUNCHER AND NOT CMAKE_CXX_COMPILER_LAUNCHER)
    find_program(NMO_CCACHE_PROGRAM ccache)
    if(NMO_CCACHE_PROGRAM)
        set(_nmo_ccache_launcher "")
        string(MD5 _nmo_ccache_probe_id "${CMAKE_BINARY_DIR}")
        execute_process(
            COMMAND "${NMO_CCACHE_PROGRAM}" --get-config cache_dir
            OUTPUT_VARIABLE _nmo_ccache_dir
            OUTPUT_STRIP_TRAILING_WHITESPACE
            ERROR_QUIET
            RESULT_VARIABLE _nmo_ccache_cfg_rc
        )
        if(_nmo_ccache_cfg_rc EQUAL 0 AND _nmo_ccache_dir)
            execute_process(
                COMMAND "${CMAKE_COMMAND}" -E make_directory "${_nmo_ccache_dir}"
                RESULT_VARIABLE _nmo_ccache_mkdir_rc
                ERROR_QUIET
            )
            if(_nmo_ccache_mkdir_rc EQUAL 0)
                set(_nmo_ccache_probe "${_nmo_ccache_dir}/.nmo_ccache_probe_${_nmo_ccache_probe_id}")
                execute_process(
                    COMMAND "${CMAKE_COMMAND}" -E touch "${_nmo_ccache_probe}"
                    RESULT_VARIABLE _nmo_ccache_touch_rc
                    ERROR_QUIET
                )
                if(_nmo_ccache_touch_rc EQUAL 0)
                    file(REMOVE "${_nmo_ccache_probe}")
                    set(_nmo_ccache_launcher "${NMO_CCACHE_PROGRAM}")
                endif()
            endif()
        endif()
        if(NOT _nmo_ccache_launcher AND UNIX)
            set(_nmo_ccache_fallback "/tmp/libnmo-ccache")
            execute_process(
                COMMAND "${CMAKE_COMMAND}" -E make_directory "${_nmo_ccache_fallback}"
                RESULT_VARIABLE _nmo_ccache_fb_mkdir_rc
                ERROR_QUIET
            )
            if(_nmo_ccache_fb_mkdir_rc EQUAL 0)
                set(_nmo_ccache_fb_probe "${_nmo_ccache_fallback}/.nmo_ccache_probe_${_nmo_ccache_probe_id}")
                execute_process(
                    COMMAND "${CMAKE_COMMAND}" -E touch "${_nmo_ccache_fb_probe}"
                    RESULT_VARIABLE _nmo_ccache_fb_touch_rc
                    ERROR_QUIET
                )
                if(_nmo_ccache_fb_touch_rc EQUAL 0)
                    file(REMOVE "${_nmo_ccache_fb_probe}")
                    find_program(_nmo_env_program env)
                    if(_nmo_env_program)
                        set(_nmo_ccache_launcher "${_nmo_env_program};CCACHE_DIR=${_nmo_ccache_fallback};${NMO_CCACHE_PROGRAM}")
                    else()
                        set(_nmo_ccache_launcher "${CMAKE_COMMAND};-E;env;CCACHE_DIR=${_nmo_ccache_fallback};${NMO_CCACHE_PROGRAM}")
                    endif()
                endif()
            endif()
        endif()
        if(_nmo_ccache_launcher)
            set(CMAKE_C_COMPILER_LAUNCHER "${_nmo_ccache_launcher}")
            set(CMAKE_CXX_COMPILER_LAUNCHER "${_nmo_ccache_launcher}")
            message(STATUS "Using ccache compiler launcher: ${_nmo_ccache_launcher}")
        else()
            message(STATUS "ccache found at ${NMO_CCACHE_PROGRAM}, but cache directory is not writable; skipping")
        endif()
    endif()
endif()
