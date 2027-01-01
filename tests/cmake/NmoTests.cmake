# Unit test macro (for standalone binaries with custom link/build/runtime constraints)
macro(add_unit_test name)
    add_executable(${name} ${name}.c)
    target_link_libraries(${name} PRIVATE nmo test_framework)
    target_compile_definitions(${name} PRIVATE NMO_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES SKIP_RETURN_CODE 77)
endmacro()

# Grouped unit suite helper: compiles many TEST_MAIN_BEGIN/END unit test files
# into one binary while preserving every individual CTest name via --unit <name>.
function(nmo_add_unit_suite suite_target)
    cmake_parse_arguments(ARG "" "" "UNITS;LIBRARIES" ${ARGN})
    set(_sources "")
    set(_decls "")
    set(_entries "")
    foreach(_unit IN LISTS ARG_UNITS)
        set(_src "${CMAKE_CURRENT_SOURCE_DIR}/${_unit}.c")
        string(MAKE_C_IDENTIFIER "${_unit}" _unit_id)
        get_filename_component(_test_name "${_unit}" NAME)
        list(APPEND _sources "${_src}")
        set_source_files_properties("${_src}" PROPERTIES
            COMPILE_DEFINITIONS "NMO_UNIT_SUITE_ENTRY=nmo_unit_entry_${_unit_id}")
        string(APPEND _decls "extern void nmo_unit_entry_${_unit_id}(void);\n")
        string(APPEND _entries "    { \"${_test_name}\", nmo_unit_entry_${_unit_id} },\n")
    endforeach()

    set(_main_c "${CMAKE_CURRENT_BINARY_DIR}/generated/${suite_target}_main.c")
    file(GENERATE OUTPUT "${_main_c}" CONTENT
"#include \"test_framework.h\"
#include <stddef.h>
#include <stdio.h>
#include <string.h>

${_decls}
typedef struct {
    const char *name;
    void (*entry)(void);
} nmo_unit_suite_entry_t;

static const nmo_unit_suite_entry_t k_suite_entries[] = {
${_entries}};

int main(int argc, char **argv) {
    const char *selected = NULL;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], \"--list\") == 0) {
            size_t count = sizeof(k_suite_entries) / sizeof(k_suite_entries[0]);
            for (size_t j = 0; j < count; ++j) {
                printf(\"%s\\n\", k_suite_entries[j].name);
            }
            return 0;
        }
        if (strcmp(argv[i], \"--unit\") == 0 && i + 1 < argc) {
            selected = argv[++i];
        } else {
            fprintf(stderr, \"Usage: %s [--unit <name> | --list]\\n\", argv[0]);
            return 2;
        }
    }
    size_t count = sizeof(k_suite_entries) / sizeof(k_suite_entries[0]);
    if (selected != NULL) {
        for (size_t j = 0; j < count; ++j) {
            if (strcmp(k_suite_entries[j].name, selected) == 0) {
                k_suite_entries[j].entry();
                return test_framework_run();
            }
        }
        fprintf(stderr, \"Unknown unit '%s' in %s\\n\", selected, argv[0]);
        return 2;
    }
    int overall = 0;
    for (size_t j = 0; j < count; ++j) {
        k_suite_entries[j].entry();
        int rc = test_framework_run();
        if (rc != 0 && rc != TEST_EXIT_CODE_SKIPPED) {
            overall = rc;
        }
    }
    return overall;
}
")

    add_executable(${suite_target} ${_sources} "${_main_c}")
    target_link_libraries(${suite_target} PRIVATE nmo test_framework ${ARG_LIBRARIES})
    target_compile_definitions(${suite_target} PRIVATE NMO_SOURCE_DIR="${PROJECT_SOURCE_DIR}")

    foreach(_unit IN LISTS ARG_UNITS)
        get_filename_component(_test_name "${_unit}" NAME)
        add_test(NAME ${_test_name} COMMAND ${suite_target} --unit ${_test_name})
        set_tests_properties(${_test_name} PROPERTIES SKIP_RETURN_CODE 77)
    endforeach()
endfunction()
