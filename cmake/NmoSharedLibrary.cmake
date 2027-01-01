# nmo_shared_library(<target>): what each shared library of libnmo has in common.
#
# A shared build makes one library per layer: nmo (the core with edit, Lua and
# project), nmo_engine and nmo_bb (every block pack).
function(nmo_shared_library target)
    # A DLL exports what a shared object does on other systems: every
    # function that is not static, NMO_API or not.
    set_target_properties(${target} PROPERTIES
        VERSION ${PROJECT_VERSION}
        SOVERSION 3
        WINDOWS_EXPORT_ALL_SYMBOLS ON
        # Side by side in the build tree too: Windows looks for a DLL beside
        # the one that needs it, and the Python binding beside libnmo.
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
    if(MINGW)
        # Explicit data exports disable MinGW's implicit function exports.
        target_link_options(${target} PRIVATE "LINKER:--export-all-symbols")
    endif()
    # The libraries are installed side by side and find each other there.
    if(NOT DEFINED CMAKE_INSTALL_RPATH)
        if(APPLE)
            set_target_properties(${target} PROPERTIES INSTALL_RPATH "@loader_path")
        elseif(CMAKE_EXECUTABLE_FORMAT STREQUAL "ELF")
            set_target_properties(${target} PROPERTIES INSTALL_RPATH "$ORIGIN")
        endif()
    endif()
endfunction()
