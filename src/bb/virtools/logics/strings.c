/**
 * @file strings.c
 * @brief Ports of the Logics/Strings building blocks.
 *
 * Each function does what the block's function in Logics.dll does (the
 * reference is the Ballanced source of the blocks, or the DLL where they
 * differ).
 */

#include "../../block_util.h"
#include "logics.h"
#include "core/nmo_allocator_util.h"
#include "engine/sdk/nmo_engine_files.h"
#include "engine/sdk/nmo_engine_manager_sdk.h"

#include "type/nmo_type_guids.h"

#include <string.h>

/* ============================================================================
 * Logics/Strings
 * ============================================================================ */

static void set_out_string(nmo_engine_block_t *b, int pos, const char *text)
{
    nmo_engine_block_set_output_value(b, pos, text, strlen(text) + 1u);
}

static int cb_create_string(nmo_engine_block_t *b, uint32_t message)
{
    if (message == NMO_ENGINE_MSG_LOAD) {
        int locals = nmo_engine_block_local_parameter_count(b);
        for (int i = 0; i < locals; i++) nmo_engine_block_set_local_setting(b, i, true);
        return NMO_ENGINE_BR_OK;
    }
    if (message != NMO_ENGINE_MSG_EDITED) return NMO_ENGINE_BR_OK;
    uint32_t inputs = (uint32_t)nmo_engine_block_input_parameter_count(b);
    for (uint32_t i = 1; i < inputs; i++) {
        if (!nmo_engine_block_has_parameter(b, NMO_ENGINE_PARAMETER_INPUT, i)) continue;
        nmo_guid_t input_type = nmo_engine_block_input_parameter_type(b, (int)i);
        nmo_guid_t local_type = NMO_GUID_NULL;
        nmo_engine_block_local_data(b, (int)i - 1, NULL, &local_type);
        const char *name = nmo_engine_block_parameter_name(b, NMO_ENGINE_PARAMETER_INPUT, i);
        if (nmo_engine_block_has_parameter(b, NMO_ENGINE_PARAMETER_LOCAL, i - 1)) {
            if (nmo_guid_equals(local_type, input_type)) continue;
            if (!nmo_engine_block_retype_parameter(b, NMO_ENGINE_PARAMETER_LOCAL, i - 1, local_type, name)) {
                return NMO_ENGINE_BR_GENERICERROR;
            }
            continue;
        }
        const char *format = "%s";
        if (nmo_guid_equals(input_type, CKPGUID_INT)) format = "%d";
        if (nmo_guid_equals(input_type, CKPGUID_FLOAT)) format = "%g";
        if (!nmo_engine_block_insert_parameter(b, NMO_ENGINE_PARAMETER_LOCAL, UINT32_MAX, CKPGUID_STRING, name, true)) {
            return NMO_ENGINE_BR_GENERICERROR;
        }
        if (nmo_engine_block_set_local_value(b, (int)i - 1, format, 3) != NMO_OK) {
            nmo_engine_block_remove_parameter(b, NMO_ENGINE_PARAMETER_LOCAL, i - 1);
            return NMO_ENGINE_BR_GENERICERROR;
        }
    }
    int formats = inputs > 0 ? (int)inputs - 1 : 0;
    while (nmo_engine_block_local_parameter_count(b) > formats) {
        nmo_engine_block_remove_parameter(b, NMO_ENGINE_PARAMETER_LOCAL, (uint32_t)formats);
    }
    return NMO_ENGINE_BR_OK;
}

/* Create String: the inputs after Delimiter as text, joined by it; Add Line appends a line. */
static int bb_create_string(nmo_engine_block_t *b)
{
    if (nmo_engine_block_version(b) < 0x00020000u) {
        bb_activate_output(b, 0);
    }
    const char *delimiter = bb_input_c_string(b, 0);
    if (delimiter == NULL) {
        delimiter = "";
    }
    if (bb_input_active(b, 2)) {
        bb_deactivate_input(b, 2);
        bb_activate_output(b, 2);
        set_out_string(b, 0, "");
        if (!bb_input_active(b, 0) && !bb_input_active(b, 1)) {
            return NMO_ENGINE_BR_OK;
        }
    }

    nmo_allocator_t *host = nmo_engine_host_allocator(nmo_engine_block_engine(b));
    size_t length = 0, capacity = 1;
    char *joined = (char *)nmo_alloc_zeroed_array(host, 1u, capacity, 0u);
    int count = nmo_engine_block_input_parameter_count(b);
    for (int i = 1; joined != NULL && i < count; i++) {
        if (nmo_engine_block_input_source(b, i) == 0) {
            continue;
        }
        char *element = nmo_engine_block_format_input_local(b, i, i - 1);
        size_t add = (i != 1 ? strlen(delimiter) : 0u) + (element != NULL ? strlen(element) : 0u);
        if (length + add + 1u > capacity) {
            size_t old_capacity = capacity;
            capacity = (length + add + 1u) * 2u;
            char *grown = (char *)nmo_realloc_copy(host, joined, old_capacity, capacity, 0u);
            if (grown == NULL) {
                nmo_free(host, joined);
                joined = NULL;
                nmo_free(host, element);
                break;
            }
            joined = grown;
        }
        if (i != 1) {
            strcpy(joined + length, delimiter);
            length += strlen(delimiter);
        }
        if (element != NULL) {
            strcpy(joined + length, element);
            length += strlen(element);
        }
        nmo_free(host, element);
    }
    if (joined == NULL) {
        return NMO_ENGINE_BR_GENERICERROR;
    }

    if (bb_input_active(b, 0)) {
        bb_deactivate_input(b, 0);
        bb_activate_output(b, 0);
        set_out_string(b, 0, joined);
    } else if (bb_input_active(b, 1)) {
        bb_deactivate_input(b, 1);
        bb_activate_output(b, 1);
        size_t size = 0;
        const char *current = nmo_engine_block_output_data(b, 0, &size);
        if (current == NULL || memchr(current, '\0', size) == NULL) current = "";
        /* Without format locals (the old version), or after text, a new line first. */
        bool newline = nmo_engine_block_local_parameter_count(b) == 0 || current[0] != '\0';
        size_t prefix = newline ? strlen(current) : 0;
        char *text = (char *)nmo_alloc(host, prefix + (newline ? 1u : 0u) + strlen(joined) + 1u, 0u);
        if (text != NULL) {
            memcpy(text, current, prefix);
            if (newline) text[prefix++] = '\n';
            memcpy(text + prefix, joined, strlen(joined) + 1u);
            set_out_string(b, 0, text);
            nmo_free(host, text);
        }
    }
    nmo_free(host, joined);
    return NMO_ENGINE_BR_OK;
}

/* Get SubString (CutString): Length characters from Start; Length 0 to the end. */
static int bb_get_substring(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    const char *string = bb_input_c_string(b, 0);
    if (string == NULL) {
        return NMO_ENGINE_BR_OK;
    }
    int64_t len = (int64_t)strlen(string);
    int32_t start = 1, requested = 0;
    nmo_engine_block_get_input_value(b, 1, &start, sizeof(start));
    nmo_engine_block_get_input_value(b, 2, &requested, sizeof(requested));
    int64_t cut = requested;
    if (cut == 0 || (int64_t)start + cut > len) {
        cut = len - start;
    }
    if (start < 0) {
        cut += start;
        start = 0;
    }
    size_t length = cut <= 0 || start >= len ? 0 : (size_t)cut;
    nmo_status_t status = nmo_engine_block_write_string_slice(b, 0, length != 0 ? string + start : string, length);
    if (status == NMO_ERR_NOMEM) return NMO_ENGINE_BR_GENERICERROR;
    return NMO_ENGINE_BR_OK;
}

/* Scan String (SplitString): the elements between delimiters into the outputs after the count. */
static int bb_scan_string(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    bb_activate_output(b, 0);
    const char *input = bb_input_c_string(b, 0);
    if (input == NULL) {
        return NMO_ENGINE_BR_OK;
    }
    nmo_allocator_t *host = nmo_engine_host_allocator(nmo_engine_block_engine(b));
    size_t size = strlen(input) + 1u;
    char *string = (char *)nmo_alloc(host, size, 0u); /* an output may be the input */
    if (string != NULL) memcpy(string, input, size);
    const char *delimiter = bb_input_c_string(b, 1);
    if (delimiter == NULL || delimiter[0] == '\0') {
        delimiter = " ";
    }
    size_t delimiter_size = strlen(delimiter);
    if (string == NULL) {
        return NMO_ENGINE_BR_GENERICERROR;
    }

    int32_t elements = 0;
    char *str = string;
    for (char *del; (del = strstr(str, delimiter)) != NULL; str = del + delimiter_size) {
        if (del == str) {
            continue; /* a delimiter at the start: skipped */
        }
        elements++;
        if (!nmo_engine_block_has_parameter(b, NMO_ENGINE_PARAMETER_OUTPUT, (uint32_t)elements)) {
            break;
        }
        *del = '\0';
        nmo_engine_block_set_output_text(b, elements, str);
        *del = delimiter[0];
    }
    if (str[0] != '\0') {
        elements++;
        if (!nmo_engine_block_has_parameter(b, NMO_ENGINE_PARAMETER_OUTPUT, (uint32_t)elements)) {
            nmo_free(host, string);
            return NMO_ENGINE_BR_OK;
        }
        nmo_engine_block_set_output_text(b, elements, str);
    }
    nmo_engine_block_set_output_value(b, 0, &elements, sizeof(elements));
    nmo_free(host, string);
    return NMO_ENGINE_BR_OK;
}

/* Reverse String: reverses the string its input reads, where it is. */
static int bb_reverse_string(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    nmo_engine_block_reverse_input_string(b, 0);
    bb_activate_output(b, 0);
    return NMO_ENGINE_BR_OK;
}

/*
 * Load String: the text of a file, as read in text mode on Windows (CR LF
 * becomes LF), or File Error.
 */
static int bb_load_string(nmo_engine_block_t *b)
{
    bb_deactivate_input(b, 0);
    nmo_engine_t *engine = nmo_engine_block_engine(b);
    const char *name = bb_input_c_string(b, 0);
    char *text = NULL;
    bool opened = nmo_engine_load_text_file(engine, name, &text);
    bb_activate_output(b, opened ? 0 : 1);
    if (text != NULL) {
        nmo_engine_block_set_output_text(b, 0, text);
        nmo_free(nmo_engine_host_allocator(engine), text);
    }
    return NMO_ENGINE_BR_OK;
}

static const nmo_engine_block_desc_t logics_strings_blocks[] = {
    {NMO_GUID_INIT(0x4bcd2f9d, 0x382652e2), "Create String", bb_create_string, cb_create_string, NULL},
    {NMO_GUID_INIT(0x10b16051, 0x26173b39), "Get SubString", bb_get_substring, NULL, NULL},
    {NMO_GUID_INIT(0x4afa2f11, 0x034872e2), "Scan String", bb_scan_string, NULL, NULL},
    {NMO_GUID_INIT(0x72b17c2e, 0x644e2563), "Reverse String", bb_reverse_string, NULL, NULL},
    {NMO_GUID_INIT(0x391555d6, 0x42f2500e), "Load String", bb_load_string, NULL, NULL},
};

nmo_status_t bb_virtools_register_logics_strings(nmo_engine_t *engine)
{
    return bb_register_blocks(engine, logics_strings_blocks, sizeof(logics_strings_blocks) / sizeof(logics_strings_blocks[0]));
}
