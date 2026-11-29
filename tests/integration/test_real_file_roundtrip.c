/**
 * @file test_real_file_roundtrip.c
 * @brief Test loading a real NMO/CMO file, saving it, and loading it again
 */

#include "nmo.h"
#include "document/nmo_document_load.h"
#include "document/nmo_document_compare.h"
#include "../../src/document/nmo_runtime_kernel.h"
#include "test_framework.h"  // For NMO_TEST_DATA_FILE macro
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#ifdef _WIN32
#define TEMP_FILE "test_roundtrip_temp.cmo"
#else
#define TEMP_FILE "/tmp/test_roundtrip_temp.cmo"
#endif

static int file_exists(const char *path) {
    FILE *f = fopen(path, "rb");
    if (f == NULL) return 0;
    fclose(f);
    return 1;
}

static int collect_runtime_load_stats(const nmo_document_t *session,
                                      const char *path,
                                      nmo_runtime_load_stats_t *out_stats) {
    if (session == NULL || out_stats == NULL) {
        return 1;
    }

    memset(out_stats, 0, sizeof(*out_stats));
    int stats_result = nmo_document_get_runtime_load_stats(session, out_stats);
    if (stats_result != NMO_OK) {
        printf("  FAILED: runtime load stats unavailable for %s (error %d)\n",
               path, stats_result);
        return 1;
    }

    return 0;
}

static int validate_runtime_load_no_regression(
    const nmo_runtime_load_stats_t *baseline,
    const nmo_runtime_load_stats_t *current,
    const char *baseline_path,
    const char *current_path) {
    if (baseline == NULL || current == NULL) {
        return 1;
    }

    int failed = 0;
    if (current->references.unresolved > baseline->references.unresolved) {
        failed = 1;
    }
    if (current->object_postload.errors > baseline->object_postload.errors) {
        failed = 1;
    }
    if (current->manager_errors > baseline->manager_errors) {
        failed = 1;
    }

    if (failed) {
        printf("  FAILED: runtime load regression after round-trip\n");
        printf("    baseline=%s\n", baseline_path);
        printf("      unresolved_refs=%u object_errors=%u manager_errors=%u\n",
               baseline->references.unresolved,
               baseline->object_postload.errors,
               baseline->manager_errors);
        printf("    current=%s\n", current_path);
        printf("      unresolved_refs=%u object_errors=%u manager_errors=%u\n",
               current->references.unresolved,
               current->object_postload.errors,
               current->manager_errors);
        return 1;
    }

    return 0;
}

static int validate_ballance_base_parameter_none_marker(nmo_document_t *session,
                                                        const char *path) {
    nmo_object_repository_t *repo = nmo_document_internal_repository(session);
    if (repo == NULL) {
        printf("  FAILED: repository unavailable for %s\n", path);
        return 1;
    }

    nmo_object_t *obj = nmo_object_repository_find_by_id(repo, 152);
    if (obj == NULL || obj->chunk == NULL) {
        printf("  FAILED: Ballance base CKParameterOut #152 missing in %s\n", path);
        return 1;
    }

    size_t data_size = 0;
    const uint32_t *data = (const uint32_t *)nmo_chunk_get_data(obj->chunk, &data_size);
    if (data == NULL || data_size != 20u) {
        printf("  FAILED: Ballance base CKParameterOut #152 chunk size %zu, expected 20 in %s\n",
               data_size, path);
        return 1;
    }

    if (data[4] != 3u) {
        printf("  FAILED: Ballance base CKParameterOut #152 missing CKParameter state marker 3 in %s\n",
               path);
        return 1;
    }

    return 0;
}

/**
 * Test round-trip for a real file
 */
static int test_file_roundtrip(const char* input_file) {
    printf("Testing round-trip for: %s\n", input_file);

    if (!file_exists(input_file)) {
        printf("  SKIPPED: File not found\n");
        return 0;
    }

    /* Generate unique temp file name based on input filename */
    static char temp_file[512];
    const char *basename = strrchr(input_file, '/');
    if (basename == NULL) basename = strrchr(input_file, '\\');
    if (basename == NULL) basename = input_file; else basename++;
    
    snprintf(temp_file, sizeof(temp_file), "test_roundtrip_%s", basename);
    printf("  Using temp file: %s\n", temp_file);

    /* Create context */
    nmo_context_desc_t ctx_desc = {
        .allocator = NULL,
        .logger = NULL,  /* Use default logger */
        .thread_pool_size = 1,
    };

    nmo_context_t* ctx = nmo_context_create(&ctx_desc);
    if (ctx == NULL) {
        printf("  FAILED: Could not create context\n");
        return 1;
    }

    /* === FIRST LOAD: Load original file === */
    nmo_document_t* load1_session = nmo_document_create(ctx, NULL);
    if (load1_session == NULL) {
        printf("  FAILED: Could not create load1 session\n");
        nmo_context_release(ctx);
        return 1;
    }

    int result = nmo_document_internal_load_file(load1_session, input_file, NULL, NULL);
    if (result != NMO_OK) {
        printf("  FAILED: Could not load original file (error %d)\n", result);
        nmo_document_release(load1_session);
        nmo_context_release(ctx);
        return 1;
    }
    nmo_runtime_load_stats_t baseline_stats;
    if (collect_runtime_load_stats(load1_session, input_file, &baseline_stats) != 0) {
        nmo_document_release(load1_session);
        nmo_context_release(ctx);
        return 1;
    }

    int is_ballance_base = strcmp(basename, "base.cmo") == 0;
    if (is_ballance_base &&
        validate_ballance_base_parameter_none_marker(load1_session, input_file) != 0) {
        nmo_document_release(load1_session);
        nmo_context_release(ctx);
        return 1;
    }

    /* === SAVE: Save to temporary file (schema required) === */
    nmo_save_options_t save_opts = nmo_save_options_default();
    save_opts.flags |= NMO_SAVE_REQUIRE_SCHEMA;
    result = nmo_document_internal_save_file(load1_session, temp_file, &save_opts, NULL);
    if (result != NMO_OK) {
        printf("  FAILED: Could not save file (error %d)\n", result);
        nmo_document_release(load1_session);
        nmo_context_release(ctx);
        remove(temp_file);
        return 1;
    }
    printf("  Saved to temporary file: %s\n", temp_file);

    /* DO NOT clean up first session yet - we need it for comparison */
    /* nmo_document_release(load1_session); */

    /* === SECOND LOAD: Load saved file === */
    nmo_document_t* load2_session = nmo_document_create(ctx, NULL);
    if (load2_session == NULL) {
        printf("  FAILED: Could not create load2 session\n");
        nmo_context_release(ctx);
        remove(temp_file);
        return 1;
    }

    result = nmo_document_internal_load_file(load2_session, temp_file, NULL, NULL);
    if (result != NMO_OK) {
        printf("  FAILED: Could not load saved file (error %d)\n", result);
        nmo_document_release(load2_session);
        nmo_context_release(ctx);
        remove(temp_file);
        return 1;
    }
    nmo_runtime_load_stats_t roundtrip_stats;
    if (collect_runtime_load_stats(load2_session, temp_file, &roundtrip_stats) != 0) {
        nmo_document_release(load2_session);
        nmo_document_release(load1_session);
        nmo_context_release(ctx);
        remove(temp_file);
        return 1;
    }
    if (validate_runtime_load_no_regression(
            &baseline_stats, &roundtrip_stats, input_file, temp_file) != 0) {
        nmo_document_release(load2_session);
        nmo_document_release(load1_session);
        nmo_context_release(ctx);
        remove(temp_file);
        return 1;
    }
    if (is_ballance_base &&
        validate_ballance_base_parameter_none_marker(load2_session, temp_file) != 0) {
        nmo_document_release(load2_session);
        nmo_document_release(load1_session);
        nmo_context_release(ctx);
        return 1;
    }

    /* === VERIFICATION === */
    nmo_comparison_result_t compare_result;
    nmo_comparison_result_init(&compare_result);
    nmo_document_t *doc1 = NULL;
    nmo_document_t *doc2 = NULL;
    doc1 = nmo_document_retain(load1_session);
    int compare_err = doc1 != NULL ? NMO_OK : NMO_ERR_INVALID_ARGUMENT;
    if (compare_err == NMO_OK) {
        doc2 = nmo_document_retain(load2_session);
        compare_err = doc2 != NULL ? NMO_OK : NMO_ERR_INVALID_ARGUMENT;
    }
    if (compare_err == NMO_OK) {
        compare_err = nmo_document_compare(
            doc1,
            doc2,
            NMO_COMPARE_STRICT | NMO_COMPARE_VERBOSE,
            &compare_result);
    }
    if (doc1 != NULL) {
        nmo_document_release(doc1);
    }
    if (doc2 != NULL) {
        nmo_document_release(doc2);
    }

    int passed = (compare_err == NMO_OK) && compare_result.match;

    if (!passed) {
        if (compare_err != NMO_OK) {
            printf("  FAILED: Comparison error %d\n", compare_err);
        } else {
            printf("  FAILED: Comparison mismatch\n");
            printf("%s", compare_result.report);
        }
    }

    /* Clean up */
    nmo_document_release(load2_session);
    nmo_document_release(load1_session); /* Now clean up load1_session */
    nmo_context_release(ctx);
    if (passed) {
        remove(temp_file);
    } else {
        printf("  (Temp file preserved at: %s)\n", temp_file);
    }

    if (passed) {
        printf("  PASSED: Round-trip successful, data matches\n");
    }

    return passed ? 0 : 1;
}

int main(void) {
    int failed = 0;

    printf("=== Real File Round-Trip Tests ===\n\n");

    /* Test with 2D Text.nmo */
    printf("Test 1/3: 2D Text.nmo\n");
    if (test_file_roundtrip(NMO_TEST_DATA_FILE("Ballance/2D Text.nmo")) != 0) {
        failed++;
    }
    printf("\n");

    /* Test with Nop.cmo */
    printf("Test 2/3: Nop.cmo\n");
    if (test_file_roundtrip(NMO_TEST_DATA_FILE("Nop.cmo")) != 0) {
        failed++;
    }
    printf("\n");

    /* Test with base.cmo */
    printf("Test 3/3: base.cmo\n");
    if (test_file_roundtrip(NMO_TEST_DATA_FILE("Ballance/base.cmo")) != 0) {
        failed++;
    }
    printf("\n");

    /* base.cmo is included for strict reference-only round-trip validation. */

    printf("=== Summary ===\n");
    if (failed == 0) {
        printf("All round-trip tests PASSED!\n");
        printf("Schema-based serialization verified with %d test files.\n", 3);
        return 0;
    } else {
        printf("%d test(s) FAILED!\n", failed);
        return 1;
    }
}
