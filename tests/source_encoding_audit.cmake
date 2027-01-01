# Source encoding audit
#
# Fails when a C source or header under src/, include/, tools/, tests/ or
# examples/, or under cli/, run/ or player/ of a tree composed with the programs, starts with a UTF-8 byte order mark or contains a Chinese or
# Japanese character. Comments are in English, and tests write such text as \x
# escapes. A stray character is usually a dash, an arrow or a box-drawing
# character that was decoded as GBK. Other non-ASCII text is allowed.
#
# Usage: cmake -DSOURCE_DIR=<repo root> -P source_encoding_audit.cmake

if(NOT SOURCE_DIR)
    message(FATAL_ERROR "SOURCE_DIR is required")
endif()

file(GLOB_RECURSE source_files
    "${SOURCE_DIR}/src/*.c" "${SOURCE_DIR}/src/*.h"
    "${SOURCE_DIR}/include/*.h"
    "${SOURCE_DIR}/cli/*.c" "${SOURCE_DIR}/cli/*.h"
    "${SOURCE_DIR}/run/*.c" "${SOURCE_DIR}/run/*.h"
    "${SOURCE_DIR}/player/*.c" "${SOURCE_DIR}/player/*.h"
    "${SOURCE_DIR}/tools/*.c" "${SOURCE_DIR}/tools/*.h"
    "${SOURCE_DIR}/tests/*.c" "${SOURCE_DIR}/tests/*.h"
    "${SOURCE_DIR}/examples/*.c" "${SOURCE_DIR}/examples/*.h")

string(ASCII 239 187 191 utf8_bom)

# The first bytes, in UTF-8, of U+3000-U+9FFF and of U+FF00-U+FFFF: the full-width
# forms and the replacement character, which marks text already lost
set(cjk_leads "")
foreach(byte RANGE 227 233)
    string(ASCII ${byte} lead)
    list(APPEND cjk_leads "${lead}")
endforeach()
foreach(byte RANGE 188 191)
    string(ASCII 239 ${byte} lead)
    list(APPEND cjk_leads "${lead}")
endforeach()

set(failures "")
foreach(source_file IN LISTS source_files)
    file(READ "${source_file}" contents)
    file(RELATIVE_PATH relative_path "${SOURCE_DIR}" "${source_file}")

    string(FIND "${contents}" "${utf8_bom}" bom_index)
    if(bom_index EQUAL 0)
        string(APPEND failures "${relative_path}: starts with a UTF-8 byte order mark\n")
    endif()

    foreach(lead IN LISTS cjk_leads)
        string(FIND "${contents}" "${lead}" lead_index)
        if(NOT lead_index EQUAL -1)
            string(APPEND failures "${relative_path}: contains a Chinese, Japanese or replacement character\n")
            break()
        endif()
    endforeach()
endforeach()

if(failures)
    message(FATAL_ERROR "Source encoding audit failed:\n${failures}")
endif()

list(LENGTH source_files source_file_count)
message(STATUS "Source encoding audit passed for ${source_file_count} files")
