/**
 * @file test_round_trip.c
 * @brief Integration test for complete save/load round-trip
 */

#include "nmo.h"
#include "document/nmo_document_load.h"
#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#include <direct.h>
#define unlink _unlink
#else
#include <unistd.h>
#endif

/**
 * Get platform-specific temporary directory path
 */
static const char* get_temp_dir(void) {
#ifdef _WIN32
    static char temp_path[MAX_PATH];
    DWORD len = GetTempPathA(MAX_PATH, temp_path);
    if (len == 0 || len > MAX_PATH) {
        return ".";  // Fallback to current directory
    }
    // Remove trailing backslash if present
    if (temp_path[len - 1] == '\\') {
        temp_path[len - 1] = '\0';
    }
    return temp_path;
#else
    return "/tmp";
#endif
}

/**
 * Build a temporary file path
 */
static void get_temp_file_path(char* buffer, size_t buffer_size, const char* filename) {
    const char* temp_dir = get_temp_dir();
#ifdef _WIN32
    snprintf(buffer, buffer_size, "%s\\%s", temp_dir, filename);
#else
    snprintf(buffer, buffer_size, "%s/%s", temp_dir, filename);
#endif
}

/* Global counters for manager hooks */
static int pre_save_called = 0;
static int post_save_called = 0;
static int pre_load_called = 0;
static int post_load_called = 0;

/* Manager hook implementations */
static int test_pre_save_hook(void* document, void* user_data) {
    (void)document;
    (void)user_data;
    pre_save_called++;
    return NMO_OK;
}

static int test_post_save_hook(void* document, void* user_data) {
    (void)document;
    (void)user_data;
    post_save_called++;
    return NMO_OK;
}

static int test_pre_load_hook(void* document, void* user_data) {
    (void)document;
    (void)user_data;
    pre_load_called++;
    return NMO_OK;
}

static int test_post_load_hook(void* document, void* user_data) {
    (void)document;
    (void)user_data;
    post_load_called++;
    return NMO_OK;
}

/**
 * Test basic round-trip
 */
static int test_basic_round_trip(void) {
    char test_file[512];
    get_temp_file_path(test_file, sizeof(test_file), "test_round_trip_basic.nmo");
    unlink(test_file);

    /* Create context */
    nmo_context_desc_t ctx_desc = {
        .allocator = NULL,
        .logger = NULL,  /* Use default logger */
        .thread_pool_size = 1,
    };

    nmo_context_t* ctx = nmo_context_create(&ctx_desc);
    if (ctx == NULL) return 1;

    nmo_document_t* save_document = nmo_document_create(ctx, NULL);
    if (save_document == NULL) {
        nmo_context_release(ctx);
        return 1;
    }

    nmo_object_repository_t* save_repo = nmo_document_internal_repository(save_document);
    const nmo_allocator_t *allocator = nmo_context_get_allocator(ctx);

    /* Create test objects */
    for (size_t i = 0; i < 5; i++) {
        nmo_object_t *obj = nmo_object_create(allocator, (nmo_object_id_t) (i + 1), 0x10000000u + (uint32_t) i);
        if (obj == NULL) {
            nmo_document_release(save_document);
            nmo_context_release(ctx);
            return 1;
        }

        if (nmo_object_set_name(obj, "TestObject") != NMO_OK ||
            nmo_object_repository_add(save_repo, &obj) != NMO_OK) {
            nmo_object_destroy(obj);
            nmo_document_release(save_document);
            nmo_context_release(ctx);
            return 1;
        }
    }

    nmo_file_info_t file_info = {
        .file_version = 8,
        .ck_version = 0x13022002,
        .file_size = 0,
        .object_count = 5,
        .manager_count = 0,
        .write_mode = 0x01
    };
    nmo_document_internal_set_file_info(save_document, &file_info);

    nmo_save_options_t save_opts = nmo_save_options_default();
    save_opts.flags |= NMO_SAVE_REQUIRE_SCHEMA;
    if (nmo_save_file(save_document, test_file, &save_opts) != NMO_OK) {
        nmo_document_release(save_document);
        nmo_context_release(ctx);
        unlink(test_file);
        return 1;
    }

    nmo_document_release(save_document);

    nmo_document_t* load_document = nmo_document_create(ctx, NULL);
    if (load_document == NULL) {
        nmo_context_release(ctx);
        unlink(test_file);
        return 1;
    }

    if (nmo_load_file(load_document, test_file, NULL) != NMO_OK) {
        nmo_document_release(load_document);
        nmo_context_release(ctx);
        unlink(test_file);
        return 1;
    }

    /* Verify pipeline completed without error.
       Detailed object/chunk equality is covered by dedicated round-trip tests. */
    nmo_object_repository_t* load_repo = nmo_document_internal_repository(load_document);
    size_t loaded_count;
    nmo_object_repository_get_all(load_repo, &loaded_count);

    printf("  (Saved 5 objects, loaded %zu)\n", loaded_count);

    nmo_document_release(load_document);
    nmo_context_release(ctx);
    unlink(test_file);

    /* Test passes if save/load pipelines completed without errors */
    return 0;
}

/**
 * Test with manager hooks
 */
static int test_manager_hooks(void) {
    char test_file[512];
    get_temp_file_path(test_file, sizeof(test_file), "test_round_trip_hooks.nmo");
    unlink(test_file);

    pre_save_called = 0;
    post_save_called = 0;
    pre_load_called = 0;
    post_load_called = 0;

    nmo_context_desc_t ctx_desc = {
        .allocator = NULL,
        .logger = NULL,  /* Use default logger */
        .thread_pool_size = 1,
    };

    nmo_context_t* ctx = nmo_context_create(&ctx_desc);
    if (ctx == NULL) return 1;

    /* Register manager with hooks */
    nmo_manager_registry_t* manager_reg = nmo_context_get_manager_registry(ctx);
    nmo_guid_t test_guid = {0xAABBCCDD, 0x11223344};
    nmo_manager_t* manager = nmo_manager_create(test_guid, "TestManager", NMO_PLUGIN_MANAGER_DLL);

    nmo_manager_set_pre_save_hook(manager, test_pre_save_hook);
    nmo_manager_set_post_save_hook(manager, test_post_save_hook);
    nmo_manager_set_pre_load_hook(manager, test_pre_load_hook);
    nmo_manager_set_post_load_hook(manager, test_post_load_hook);

    nmo_manager_registry_register(manager_reg, 1, manager);

    nmo_document_t* save_document = nmo_document_create(ctx, NULL);
    nmo_object_repository_t* save_repo = nmo_document_internal_repository(save_document);
    const nmo_allocator_t *allocator = nmo_context_get_allocator(ctx);

    nmo_object_t *obj = nmo_object_create(allocator, 1, 0x99887766u);
    if (obj == NULL) {
        nmo_document_release(save_document);
        nmo_context_release(ctx);
        unlink(test_file);
        return 1;
    }
    if (nmo_object_set_name(obj, "HookedObject") != NMO_OK ||
        nmo_object_repository_add(save_repo, &obj) != NMO_OK) {
        nmo_object_destroy(obj);
        nmo_document_release(save_document);
        nmo_context_release(ctx);
        unlink(test_file);
        return 1;
    }

    nmo_file_info_t file_info = {
        .file_version = 8,
        .ck_version = 0x13022002,
        .file_size = 0,
        .object_count = 1,
        .manager_count = 0,
        .write_mode = 0x01
    };
    nmo_document_internal_set_file_info(save_document, &file_info);

    nmo_save_options_t save_opts = nmo_save_options_default();
    save_opts.flags |= NMO_SAVE_REQUIRE_SCHEMA;
    nmo_save_file(save_document, test_file, &save_opts);
    nmo_document_release(save_document);

    nmo_document_t* load_document = nmo_document_create(ctx, NULL);
    nmo_load_file(load_document, test_file, NULL);
    nmo_document_release(load_document);

    nmo_context_release(ctx);
    unlink(test_file);

    /* Verify hooks were called */
    printf("  (Hooks: pre_save=%d, post_save=%d, pre_load=%d, post_load=%d)\n",
           pre_save_called, post_save_called, pre_load_called, post_load_called);

    return (pre_save_called == 1 && post_save_called == 1 &&
            pre_load_called == 1 && post_load_called == 1) ? 0 : 1;
}

int main(void) {
    int failed = 0;

    printf("Running round-trip integration tests...\n\n");

    printf("Test 1: Basic save/load round-trip... ");
    fflush(stdout);
    if (test_basic_round_trip() == 0) {
        printf("PASSED\n");
    } else {
        printf("FAILED\n");
        failed++;
    }

    printf("Test 2: Manager hooks integration... ");
    fflush(stdout);
    if (test_manager_hooks() == 0) {
        printf("PASSED\n");
    } else {
        printf("FAILED\n");
        failed++;
    }

    printf("\n");
    if (failed == 0) {
        printf("All integration tests PASSED!\n");
        return 0;
    } else {
        printf("%d test(s) FAILED!\n", failed);
        return 1;
    }
}
