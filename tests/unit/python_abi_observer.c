/**
 * @file python_abi_observer.c
 * @brief Prints C-header sizeof/offsetof layout JSON for Python ctypes verification.
 */

#include "nmo.h"
#include "object/nmo_context.h"
#include "document/nmo_load_options.h"
#include "document/nmo_document.h"
#include "export/nmo_export_gltf.h"

#include <stddef.h>
#include <stdio.h>

#define EMIT_FIELD(type, field, sep) \
    printf("      {\"name\": \"%s\", \"offset\": %zu, \"size\": %zu}%s\n", \
           #field, offsetof(type, field), sizeof(((type *)0)->field), (sep))

int main(void) {
    printf("{\n");

    printf("  \"ContextDesc\": {\n");
    printf("    \"size\": %zu,\n", sizeof(nmo_context_desc_t));
    printf("    \"fields\": [\n");
    EMIT_FIELD(nmo_context_desc_t, allocator, ",");
    EMIT_FIELD(nmo_context_desc_t, logger, ",");
    EMIT_FIELD(nmo_context_desc_t, thread_pool_size, ",");
    EMIT_FIELD(nmo_context_desc_t, data_dir, "");
    printf("    ]\n  },\n");

    printf("  \"LoadOptions\": {\n");
    printf("    \"size\": %zu,\n", sizeof(nmo_load_options_t));
    printf("    \"fields\": [\n");
    EMIT_FIELD(nmo_load_options_t, flags, ",");
    EMIT_FIELD(nmo_load_options_t, profile, ",");
    EMIT_FIELD(nmo_load_options_t, max_included_name_len, ",");
    EMIT_FIELD(nmo_load_options_t, max_included_file_size, ",");
    EMIT_FIELD(nmo_load_options_t, max_unpacked_size, ",");
    EMIT_FIELD(nmo_load_options_t, max_object_count, ",");
    EMIT_FIELD(nmo_load_options_t, collect_perf_stats, ",");
    EMIT_FIELD(nmo_load_options_t, perf_stats, ",");
    EMIT_FIELD(nmo_load_options_t, diagnostics, "");
    printf("    ]\n  },\n");

    printf("  \"FileInfo\": {\n");
    printf("    \"size\": %zu,\n", sizeof(nmo_file_info_t));
    printf("    \"fields\": [\n");
    EMIT_FIELD(nmo_file_info_t, file_version, ",");
    EMIT_FIELD(nmo_file_info_t, file_version2, ",");
    EMIT_FIELD(nmo_file_info_t, ck_version, ",");
    EMIT_FIELD(nmo_file_info_t, product_version, ",");
    EMIT_FIELD(nmo_file_info_t, product_build, ",");
    EMIT_FIELD(nmo_file_info_t, file_size, ",");
    EMIT_FIELD(nmo_file_info_t, object_count, ",");
    EMIT_FIELD(nmo_file_info_t, manager_count, ",");
    EMIT_FIELD(nmo_file_info_t, write_mode, ",");
    EMIT_FIELD(nmo_file_info_t, crc_status, ",");
    EMIT_FIELD(nmo_file_info_t, crc_stored, ",");
    EMIT_FIELD(nmo_file_info_t, crc_computed, "");
    printf("    ]\n  },\n");

    printf("  \"GltfExportOptions\": {\n");
    printf("    \"size\": %zu,\n", sizeof(nmo_gltf_export_options_t));
    printf("    \"fields\": [\n");
    EMIT_FIELD(nmo_gltf_export_options_t, embed_textures, ",");
    EMIT_FIELD(nmo_gltf_export_options_t, apply_color_key, "");
    printf("    ]\n  },\n");

    printf("  \"GltfExportStats\": {\n");
    printf("    \"size\": %zu,\n", sizeof(nmo_gltf_export_stats_t));
    printf("    \"fields\": [\n");
    EMIT_FIELD(nmo_gltf_export_stats_t, nodes, ",");
    EMIT_FIELD(nmo_gltf_export_stats_t, meshes, ",");
    EMIT_FIELD(nmo_gltf_export_stats_t, primitives, ",");
    EMIT_FIELD(nmo_gltf_export_stats_t, materials, ",");
    EMIT_FIELD(nmo_gltf_export_stats_t, textures, ",");
    EMIT_FIELD(nmo_gltf_export_stats_t, images_embedded, ",");
    EMIT_FIELD(nmo_gltf_export_stats_t, images_external, ",");
    EMIT_FIELD(nmo_gltf_export_stats_t, images_missing, ",");
    EMIT_FIELD(nmo_gltf_export_stats_t, vertices, ",");
    EMIT_FIELD(nmo_gltf_export_stats_t, triangles, "");
    printf("    ]\n  }\n");

    printf("}\n");
    return 0;
}
