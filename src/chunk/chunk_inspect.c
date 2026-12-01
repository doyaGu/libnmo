/**
 * @file inspector.c
 * @brief Implementation of chunk inspection and debugging utilities
 *
 * Reference: CKStateChunk debugging helpers in reference implementation
 */

#include "chunk/nmo_chunk_inspect.h"
#include "export/nmo_ansi.h"
#include "export/nmo_hexdump.h"
#include "export/nmo_export_json.h"
#include "export/nmo_export_text.h"
#include "core/nmo_error.h"
#include "core/nmo_hex.h"
#include "format/nmo_chunk.h"
#include "format/nmo_chunk_api.h"
#include "yyjson.h"
#include <string.h>
#include <ctype.h>
#include <inttypes.h>
#include <stdarg.h>

void nmo_inspector_init_options(nmo_inspector_options_t *options) {
    if (options == NULL) return;
    
    memset(options, 0, sizeof(nmo_inspector_options_t));
    options->level = NMO_DUMP_NORMAL;
    options->show_hex = false;
    options->show_sub_chunks = true;
    options->validate = false;
    options->colorize = false;
    options->max_depth = 0;  /* Unlimited */
    options->hex_bytes = 16;
}

/**
 * @brief Helper to print with optional color
 */
static void print_colored(
    FILE *stream,
    bool colorize,
    const char *color,
    const char *format,
    ...
) {
    va_list args;
    va_start(args, format);
    
    if (colorize) {
        fprintf(stream, "%s", color);
    }
    vfprintf(stream, format, args);
    if (colorize) {
        fprintf(stream, "%s", NMO_ANSI_RESET);
    }
    
    va_end(args);
}

/**
 * @brief Print indentation
 */
static void print_indent(FILE *stream, size_t depth) {
    for (size_t i = 0; i < depth; i++) {
        fprintf(stream, "  ");
    }
}


/**
 * @brief Dump chunk recursively
 */
static nmo_status_t dump_chunk_recursive(
    const nmo_chunk_t *chunk,
    FILE *stream,
    const nmo_inspector_options_t *options,
    size_t depth
) {
    if (chunk == NULL || stream == NULL || options == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    /* Check depth limit */
    const size_t effective_max_depth =
        (options->max_depth > 0) ? options->max_depth : NMO_CHUNK_MAX_SUBCHUNK_DEPTH;
    if (depth >= effective_max_depth) {
        print_indent(stream, depth);
        fprintf(stream, "(max depth reached)\n");
        return NMO_OK;
    }
    
    bool colorize = options->colorize;
    
    print_indent(stream, depth);
    print_colored(stream, colorize, NMO_ANSI_BOLD, "Chunk");
    fprintf(stream, " {\n");
    
    /* Chunk ID */
    uint32_t chunk_id = nmo_chunk_get_class_id(chunk);
    print_indent(stream, depth + 1);
    print_colored(stream, colorize, NMO_ANSI_YELLOW, "ID: ");
    fprintf(stream, "%u (0x%08x)\n", chunk_id, chunk_id);
    
    /* Data size */
    size_t data_size = 0;
    const uint8_t *data = (const uint8_t *)nmo_chunk_get_data(chunk, &data_size);
    print_indent(stream, depth + 1);
    print_colored(stream, colorize, NMO_ANSI_YELLOW, "Data Size: ");
    fprintf(stream, "%zu bytes\n", data_size);
    
    /* Data preview */
    if (options->level >= NMO_DUMP_DETAILED && data_size > 0) {
        print_indent(stream, depth + 1);
        print_colored(stream, colorize, NMO_ANSI_YELLOW, "Data Preview:\n");
        
        if (data != NULL) {
            size_t preview_size = (options->level >= NMO_DUMP_FULL) 
                                 ? data_size 
                                 : (data_size > 64 ? 64 : data_size);
            
            if (options->show_hex) {
                nmo_hexdump_options_t hd;
                nmo_hexdump_init_options(&hd);
                hd.colorize = colorize;
                hd.bytes_per_line = options->hex_bytes ? options->hex_bytes : 16;
                hd.group_size = hd.bytes_per_line / 2;
                hd.indent_spaces = (depth + 2) * 2;
                hd.ansi.offset = NMO_ANSI_CYAN;
                hd.ansi.hex = "";
                hd.ansi.ascii = "";
                hd.ansi.delim = "";
                hd.ansi.reset = NMO_ANSI_RESET;

                print_indent(stream, depth + 2);
                fprintf(stream, "(hexdump -C, first %zu bytes)\n", preview_size);
                nmo_hexdump_canonical(stream, data, preview_size, &hd);
            } else {
                /* Simple preview */
                print_indent(stream, depth + 2);
                fprintf(stream, "(first %zu bytes): ", preview_size);
                for (size_t i = 0; i < preview_size && i < 32; i++) {
                    fprintf(stream, "%02x ", data[i]);
                }
                if (preview_size > 32) {
                    fprintf(stream, "...");
                }
                fprintf(stream, "\n");
            }
            
            if (preview_size < data_size) {
                print_indent(stream, depth + 2);
                fprintf(stream, "(%zu more bytes not shown)\n", 
                       data_size - preview_size);
            }
        }
    }
    
    /* Sub-chunks */
    if (options->show_sub_chunks) {
        uint32_t sub_count = nmo_chunk_get_sub_chunk_count(chunk);
        if (sub_count > 0) {
            print_indent(stream, depth + 1);
            print_colored(stream, colorize, NMO_ANSI_YELLOW, "Sub-chunks: ");
            fprintf(stream, "%u\n", sub_count);
            
            for (uint32_t i = 0; i < sub_count; i++) {
                nmo_chunk_t *sub = nmo_chunk_get_sub_chunk(chunk, i);
                if (sub != NULL) {
                    print_indent(stream, depth + 1);
                    print_colored(stream, colorize, NMO_ANSI_CYAN, "[%u]\n", i);
                    dump_chunk_recursive(sub, stream, options, depth + 2);
                }
            }
        }
    }
    
    print_indent(stream, depth);
    fprintf(stream, "}\n");

    return NMO_OK;
}

nmo_status_t nmo_inspector_dump_chunk(
    const nmo_chunk_t *chunk,
    FILE *stream,
    const nmo_inspector_options_t *options
) {
    if (chunk == NULL || stream == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_inspector_options_t default_opts;
    if (options == NULL) {
        nmo_inspector_init_options(&default_opts);
        options = &default_opts;
    }

    return dump_chunk_recursive(chunk, stream, options, 0);
}

nmo_status_t nmo_export_text_chunk(
    const nmo_chunk_t *chunk,
    FILE *stream,
    const nmo_export_text_chunk_options_t *options
) {
    return nmo_inspector_dump_chunk(chunk, stream, options);
}

static nmo_status_t validate_chunk_recursive(
    const nmo_chunk_t *chunk,
    nmo_chunk_validation_t *result,
    uint32_t depth
) {
    if (chunk == NULL || result == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    memset(result, 0, sizeof(nmo_chunk_validation_t));
    if (depth >= NMO_CHUNK_MAX_SUBCHUNK_DEPTH) {
        result->is_valid = false;
        result->sub_chunks_valid = false;
        result->error_count++;
        snprintf(result->error_message, sizeof(result->error_message),
                 "Sub-chunk depth exceeds limit");
        return NMO_OK;
    }

    result->is_valid = true;
    result->header_valid = true;
    result->identifiers_valid = true;
    result->data_valid = true;
    result->sub_chunks_valid = true;
    
    /* Check data region */
    size_t data_size = 0;
    const void *data = nmo_chunk_get_data(chunk, &data_size);
    
    if (data_size > 0 && data == NULL) {
        result->is_valid = false;
        result->data_valid = false;
        result->error_count++;
        snprintf(result->error_message, sizeof(result->error_message),
                "Data size is %zu but data pointer is NULL", data_size);
        return NMO_OK;
    }

    /* Validate sub-chunks recursively */
    uint32_t sub_count = nmo_chunk_get_sub_chunk_count(chunk);
    for (uint32_t i = 0; i < sub_count; i++) {
        nmo_chunk_t *sub = nmo_chunk_get_sub_chunk(chunk, i);
        if (sub == NULL) {
            result->is_valid = false;
            result->sub_chunks_valid = false;
            result->error_count++;
            snprintf(result->error_message, sizeof(result->error_message),
                    "Sub-chunk %u is NULL", i);
            return NMO_OK;
        }

        nmo_chunk_validation_t sub_result;
        if (validate_chunk_recursive(sub, &sub_result, depth + 1u) != NMO_OK) {
            result->is_valid = false;
            result->sub_chunks_valid = false;
            result->error_count++;
            return NMO_OK;
        }

        if (!sub_result.is_valid) {
            result->is_valid = false;
            result->sub_chunks_valid = false;
            result->error_count += sub_result.error_count;
            result->warning_count += sub_result.warning_count;
            {
                const int prefix_len = snprintf(NULL, 0, "Sub-chunk %u validation failed: ", i);
                const size_t avail = (prefix_len >= 0 && (size_t)prefix_len < sizeof(result->error_message))
                    ? sizeof(result->error_message) - (size_t)prefix_len - 1u : 0u;
                snprintf(result->error_message, sizeof(result->error_message),
                        "Sub-chunk %u validation failed: %.*s", i, (int)avail,
                        sub_result.error_message);
            }
            return NMO_OK;
        }
    }

    return NMO_OK;
}

nmo_status_t nmo_inspector_validate_chunk(
    const nmo_chunk_t *chunk,
    nmo_chunk_validation_t *result
) {
    return validate_chunk_recursive(chunk, result, 0u);
}

int nmo_inspector_hex_dump(
    const nmo_chunk_t *chunk,
    FILE *stream,
    size_t max_bytes,
    size_t bytes_per_line
) {
    if (chunk == NULL || stream == NULL) {
        return -1;
    }
    
    if (bytes_per_line == 0) {
        bytes_per_line = 16;
    }
    
    size_t data_size = 0;
    const uint8_t *data = (const uint8_t *)nmo_chunk_get_data(chunk, &data_size);
    
    if (data_size == 0 || data == NULL) {
        fprintf(stream, "(no data)\n");
        return 0;
    }
    
    size_t dump_size = (max_bytes > 0 && max_bytes < data_size) 
                      ? max_bytes 
                      : data_size;

    nmo_hexdump_options_t hd;
    nmo_hexdump_init_options(&hd);
    hd.colorize = false;
    hd.bytes_per_line = bytes_per_line;
    hd.group_size = bytes_per_line / 2;
    hd.indent_spaces = 0;
    nmo_hexdump_canonical(stream, data, dump_size, &hd);
    
    return (int)dump_size;
}

nmo_status_t nmo_inspector_print_summary(
    const nmo_chunk_t *chunk,
    FILE *stream
) {
    if (chunk == NULL || stream == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    nmo_class_id_t class_id = nmo_chunk_get_class_id(chunk);
    size_t data_size = 0;
    nmo_chunk_get_data(chunk, &data_size);
    size_t id_count = nmo_chunk_get_id_count(chunk);
    uint32_t sub_count = nmo_chunk_get_sub_chunk_count(chunk);

    fprintf(stream, "Class=%" PRIu32 " IDs=[%zu] Data=%zu bytes Sub=[%u]",
           (uint32_t)class_id, id_count, data_size, sub_count);

    if (nmo_chunk_is_compressed(chunk)) {
        fprintf(stream, " [COMPRESSED]");
    }

    fprintf(stream, "\n");
    return NMO_OK;
}

int nmo_inspector_compare_chunks(
    const nmo_chunk_t *chunk1,
    const nmo_chunk_t *chunk2,
    FILE *stream
) {
    if (chunk1 == NULL || chunk2 == NULL || stream == NULL) {
        return -1;
    }
    
    int differences = 0;
    
    /* Compare chunk IDs */
    uint32_t id1 = nmo_chunk_get_class_id(chunk1);
    uint32_t id2 = nmo_chunk_get_class_id(chunk2);
    if (id1 != id2) {
        fprintf(stream, "Chunk ID differs: %u vs %u\n", id1, id2);
        differences++;
    }
    
    /* Compare data sizes */
    size_t size1 = 0;
    size_t size2 = 0;
    nmo_chunk_get_data(chunk1, &size1);
    nmo_chunk_get_data(chunk2, &size2);
    if (size1 != size2) {
        fprintf(stream, "Data size differs: %zu vs %zu\n", size1, size2);
        differences++;
    }
    
    /* Compare data content */
    if (size1 == size2 && size1 > 0) {
        size_t temp_size1 = 0, temp_size2 = 0;
        const uint8_t *data1 = (const uint8_t *)nmo_chunk_get_data(chunk1, &temp_size1);
        const uint8_t *data2 = (const uint8_t *)nmo_chunk_get_data(chunk2, &temp_size2);
        
        if (data1 != NULL && data2 != NULL) {
            if (memcmp(data1, data2, size1) != 0) {
                fprintf(stream, "Data content differs\n");
                differences++;
                
                /* Find first difference */
                for (size_t i = 0; i < size1; i++) {
                    if (data1[i] != data2[i]) {
                        fprintf(stream, "  First difference at offset %zu: 0x%02x vs 0x%02x\n",
                               i, data1[i], data2[i]);
                        break;
                    }
                }
            }
        }
    }
    
    /* Compare ID counts */
    size_t id_count1 = nmo_chunk_get_id_count(chunk1);
    size_t id_count2 = nmo_chunk_get_id_count(chunk2);
    if (id_count1 != id_count2) {
        fprintf(stream, "ID count differs: %zu vs %zu\n", id_count1, id_count2);
        differences++;
    }
    
    /* Compare sub-chunk counts */
    uint32_t sub_count1 = nmo_chunk_get_sub_chunk_count(chunk1);
    uint32_t sub_count2 = nmo_chunk_get_sub_chunk_count(chunk2);
    if (sub_count1 != sub_count2) {
        fprintf(stream, "Sub-chunk count differs: %u vs %u\n", sub_count1, sub_count2);
        differences++;
    }
    
    if (differences == 0) {
        fprintf(stream, "Chunks are identical\n");
        return 0;
    }
    
    return 1;
}

static yyjson_mut_val *json_build_chunk_recursive(yyjson_mut_doc *doc,
                                                  const nmo_chunk_t *chunk,
                                                  bool include_data,
                                                  uint32_t depth) {
    yyjson_mut_val *obj = NULL;
    size_t data_size = 0;
    const uint8_t *data = NULL;
    uint32_t sub_count = 0;

    if (!doc || !chunk || depth >= NMO_CHUNK_MAX_SUBCHUNK_DEPTH) {
        return NULL;
    }

    obj = yyjson_mut_obj(doc);
    if (!obj) {
        return NULL;
    }

    data = (const uint8_t *)nmo_chunk_get_data(chunk, &data_size);
    yyjson_mut_obj_add_uint(doc, obj, "class_id",
                            (uint64_t)nmo_chunk_get_class_id(chunk));
    yyjson_mut_obj_add_uint(doc, obj, "data_size", (uint64_t)data_size);
    yyjson_mut_obj_add_uint(doc, obj, "id_count",
                            (uint64_t)nmo_chunk_get_id_count(chunk));

    if (nmo_chunk_is_compressed(chunk)) {
        yyjson_mut_obj_add_bool(doc, obj, "compressed", true);
    }

    if (include_data && data && data_size > 0) {
        char *hex = nmo_hex_bytes_to_string(data, data_size, false);
        if (!hex) {
            return NULL;
        }
        yyjson_mut_obj_add_strcpy(doc, obj, "data_hex", hex);
        free(hex);
    }

    sub_count = nmo_chunk_get_sub_chunk_count(chunk);
    if (sub_count > 0) {
        yyjson_mut_val *sub_arr = yyjson_mut_arr(doc);
        if (!sub_arr) {
            return NULL;
        }

        for (uint32_t i = 0; i < sub_count; ++i) {
            nmo_chunk_t *sub = nmo_chunk_get_sub_chunk(chunk, i);
            yyjson_mut_val *sub_obj = NULL;
            if (!sub) {
                continue;
            }
            sub_obj = json_build_chunk_recursive(doc, sub, include_data, depth + 1u);
            if (!sub_obj) {
                return NULL;
            }
            yyjson_mut_arr_add_val(sub_arr, sub_obj);
        }

        yyjson_mut_obj_add_val(doc, obj, "sub_chunks", sub_arr);
    }

    return obj;
}

static yyjson_mut_val *json_build_chunk(yyjson_mut_doc *doc,
                                        const nmo_chunk_t *chunk,
                                        bool include_data) {
    return json_build_chunk_recursive(doc, chunk, include_data, 0u);
}

nmo_status_t nmo_inspector_export_json(
    const nmo_chunk_t *chunk,
    FILE *stream,
    bool include_data
) {
    yyjson_mut_doc *doc = NULL;
    yyjson_mut_val *root = NULL;
    yyjson_write_flag flags =
        YYJSON_WRITE_PRETTY_TWO_SPACES | YYJSON_WRITE_NEWLINE_AT_END;

    if (chunk == NULL || stream == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    doc = yyjson_mut_doc_new(NULL);
    if (!doc) {
        return NMO_ERR_NOMEM;
    }

    root = json_build_chunk(doc, chunk, include_data);
    if (!root) {
        yyjson_mut_doc_free(doc);
        return NMO_ERR_NOMEM;
    }
    yyjson_mut_doc_set_root(doc, root);

    if (!yyjson_mut_write_fp(stream, doc, flags, NULL, NULL)) {
        yyjson_mut_doc_free(doc);
        return NMO_ERR_CANT_WRITE_FILE;
    }

    yyjson_mut_doc_free(doc);
    return NMO_OK;
}

nmo_status_t nmo_export_json_chunk(
    const nmo_chunk_t *chunk,
    FILE *stream,
    bool include_data
) {
    return nmo_inspector_export_json(chunk, stream, include_data);
}
