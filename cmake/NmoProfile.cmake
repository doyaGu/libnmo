# Optional native Release IR profiling. Train with representative applications,
# merge the raw files with llvm-profdata, then configure a separate use build.
# CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE is independent of this choice.
set(NMO_PGO_GENERATE_DIR "" CACHE PATH "Collect Clang raw profiles in this directory (Release)")
set(NMO_PGO_PROFILE "" CACHE FILEPATH "Use a merged Clang .profdata file (Release)")
mark_as_advanced(NMO_PGO_GENERATE_DIR NMO_PGO_PROFILE)
if(NOT NMO_PGO_GENERATE_DIR AND NOT NMO_PGO_PROFILE)
    return()
endif()
if(NMO_PGO_GENERATE_DIR AND NMO_PGO_PROFILE)
    message(FATAL_ERROR "Choose either NMO_PGO_GENERATE_DIR or NMO_PGO_PROFILE")
endif()
if(NOT CMAKE_C_COMPILER_ID MATCHES "^(Apple)?Clang$" OR MSVC OR EMSCRIPTEN)
    message(FATAL_ERROR "NMO_PGO requires a native Clang driver")
endif()

# Apply flags to compilation and linking, including the embedded provider
# (which resets directory compile options). Never rewrite the user's cache.
if(NMO_PGO_GENERATE_DIR)
    file(MAKE_DIRECTORY "${NMO_PGO_GENERATE_DIR}")
    string(APPEND CMAKE_C_FLAGS_RELEASE
        " \"-fprofile-generate=${NMO_PGO_GENERATE_DIR}\" -fprofile-update=atomic")
else()
    if(NOT EXISTS "${NMO_PGO_PROFILE}" OR IS_DIRECTORY "${NMO_PGO_PROFILE}")
        message(FATAL_ERROR "Missing merged profile: ${NMO_PGO_PROFILE}")
    endif()
    # Replacing a profile at the same path must invalidate Ninja commands
    # and compiler cache entries. Keep a stable input for the whole build.
    file(SHA256 "${NMO_PGO_PROFILE}" _nmo_profile_hash)
    set(_nmo_profile "${CMAKE_CURRENT_BINARY_DIR}/nmo-${_nmo_profile_hash}.profdata")
    configure_file("${NMO_PGO_PROFILE}" "${_nmo_profile}" COPYONLY)
    # Tools and tests may contain functions absent from the training build.
    string(APPEND CMAKE_C_FLAGS_RELEASE
        " \"-fprofile-use=${_nmo_profile}\" -Wno-error=profile-instr-unprofiled")
    unset(_nmo_profile)
    unset(_nmo_profile_hash)
endif()
