# Audits hand-written C/C++ source and test files against line-count limits.
# Default caps:
#   src/   <= 1600 lines
#   cli/   <= 1600 lines
#   tests/ <= 1500 lines
# Existing oversized files listed in tests/file_size_ratchet.txt are capped at
# their recorded baseline so they cannot grow silently.

if(NOT DEFINED SOURCE_DIR)
    message(FATAL_ERROR "SOURCE_DIR is required")
endif()

set(_ratchet_file "${SOURCE_DIR}/tests/file_size_ratchet.txt")
if(NOT EXISTS "${_ratchet_file}")
    message(FATAL_ERROR "Missing ratchet baseline: ${_ratchet_file}")
endif()

set(_ratchet_paths "")
file(STRINGS "${_ratchet_file}" _ratchet_lines ENCODING UTF-8)
foreach(_raw IN LISTS _ratchet_lines)
    string(STRIP "${_raw}" _line)
    if(_line STREQUAL "" OR _line MATCHES "^#")
        continue()
    endif()
    string(REGEX MATCH "^([^ \t]+)[ \t]+([0-9]+)$" _matched "${_line}")
    if(NOT _matched)
        message(FATAL_ERROR "Malformed ratchet entry in ${_ratchet_file}: '${_line}'")
    endif()
    set(_rpath "${CMAKE_MATCH_1}")
    set(_rcap "${CMAKE_MATCH_2}")
    set("_cap_${_rpath}" "${_rcap}")
    list(APPEND _ratchet_paths "${_rpath}")
endforeach()

function(_nmo_count_lines file_path out_var)
    file(READ "${file_path}" _content)
    string(LENGTH "${_content}" _len_all)
    if(_len_all EQUAL 0)
        set(${out_var} 0 PARENT_SCOPE)
        return()
    endif()
    string(REPLACE "\n" "" _no_nl "${_content}")
    string(LENGTH "${_no_nl}" _len_no_nl)
    math(EXPR _nl_count "${_len_all} - ${_len_no_nl}")
    if(NOT _content MATCHES "\n$")
        math(EXPR _nl_count "${_nl_count} + 1")
    endif()
    set(${out_var} "${_nl_count}" PARENT_SCOPE)
endfunction()

set(_violations "")

foreach(_pair IN ITEMS "src:1600" "cli:1600" "tests:1500")
    string(REPLACE ":" ";" _parts "${_pair}")
    list(GET _parts 0 _dir)
    list(GET _parts 1 _default_limit)

    file(GLOB_RECURSE _files RELATIVE "${SOURCE_DIR}"
        "${SOURCE_DIR}/${_dir}/*.c"
        "${SOURCE_DIR}/${_dir}/*.h"
        "${SOURCE_DIR}/${_dir}/*.cpp"
        "${SOURCE_DIR}/${_dir}/*.hpp"
    )
    list(SORT _files)

    foreach(_rel IN LISTS _files)
        if(_rel MATCHES "\\.generated\\." OR
           _rel MATCHES "^cli/generated/" OR
           _rel MATCHES "^src/render/[^/]+/shaders/fixed_[^/]+\\.h$")
            continue()
        endif()

        set("_seen_${_rel}" TRUE)
        _nmo_count_lines("${SOURCE_DIR}/${_rel}" _line_count)

        if(DEFINED "_cap_${_rel}")
            set(_limit "${_cap_${_rel}}")
            set(_kind "ratchet cap")
        else()
            set(_limit "${_default_limit}")
            set(_kind "default cap")
        endif()

        if(_line_count GREATER _limit)
            list(APPEND _violations
                "  ${_rel}: ${_line_count} lines > ${_limit} (${_kind})")
        endif()
    endforeach()
endforeach()

foreach(_rpath IN LISTS _ratchet_paths)
    if(NOT EXISTS "${SOURCE_DIR}/${_rpath}")
        list(APPEND _violations
            "  ${_rpath}: listed in tests/file_size_ratchet.txt but file does not exist (prune entry)")
    endif()
endforeach()

if(_violations)
    list(JOIN _violations "\n" _report)
    message(FATAL_ERROR
        "File size audit failed (split/extract helpers or tighten code):\n${_report}")
endif()

list(LENGTH _ratchet_paths _ratchet_count)
message(STATUS "File size audit passed (ratcheted legacy files: ${_ratchet_count}).")
