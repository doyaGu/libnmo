/**
 * @file test_error.c
 * @brief Unit tests for error handling
 */

#include "../test_framework.h"
#include "nmo.h"
#if !defined(__EMSCRIPTEN__)
#include "platform/nmo_threads.h"
#endif

/**
 * Test error code OK
 */
TEST(error, code_ok) {
    ASSERT_EQ(NMO_OK, 0);
}

/**
 * Test nmo_status_t return codes
 */
TEST(error, status_codes) {
    nmo_last_error_clear();
    nmo_status_t result = NMO_OK;
    ASSERT_EQ(result, NMO_OK);
    ASSERT_TRUE(result == NMO_OK);
    ASSERT_FALSE(result != NMO_OK);
}

/**
 * Test TLS last-error API
 */
TEST(error, last_error_api) {
    /* Clear any previous errors */
    nmo_last_error_clear();
    ASSERT_EQ(nmo_last_error_code(), NMO_OK);
    
    /* Set an error using the TLS API */
    nmo_last_error_setf(NMO_ERR_INVALID_ARGUMENT, NMO_SEVERITY_ERROR, __FILE__, __LINE__, "Test error %d", 42);
    ASSERT_EQ(nmo_last_error_code(), NMO_ERR_INVALID_ARGUMENT);
    ASSERT_EQ(nmo_last_error_severity(), NMO_SEVERITY_ERROR);
    
    char msg[256];
    nmo_last_error_message_copy(msg, sizeof(msg));
    ASSERT_TRUE(strstr(msg, "Test error 42") != NULL);
    
    /* Clear and verify */
    nmo_last_error_clear();
    ASSERT_EQ(nmo_last_error_code(), NMO_OK);
}

TEST(error, last_error_save_restore_and_dirty_tracking) {
    nmo_last_error_clear();
    ASSERT_NULL(nmo_last_error_save());
    ASSERT_EQ(NMO_OK, nmo_last_error_code());
    ASSERT_EQ(NMO_SEVERITY_DEBUG, nmo_last_error_severity());
    ASSERT_NULL(nmo_last_error_file());
    ASSERT_EQ(0, nmo_last_error_line());
    ASSERT_STR_EQ("", nmo_last_error_message());

    nmo_last_error_setf(NMO_ERR_CORRUPT, NMO_SEVERITY_WARNING, __FILE__, 123, "corrupt block");
    nmo_last_error_saved_t *saved = nmo_last_error_save();
    ASSERT_NOT_NULL(saved);

    nmo_last_error_clear();
    ASSERT_EQ(NMO_OK, nmo_last_error_code());
    ASSERT_STR_EQ("", nmo_last_error_message());

    nmo_last_error_restore(saved);
    ASSERT_EQ(NMO_ERR_CORRUPT, nmo_last_error_code());
    ASSERT_EQ(NMO_SEVERITY_WARNING, nmo_last_error_severity());
    ASSERT_EQ(123, nmo_last_error_line());
    ASSERT_STR_EQ("corrupt block", nmo_last_error_message());

    nmo_last_error_clear();
    ASSERT_EQ(NMO_OK, nmo_last_error_code());
    ASSERT_NULL(nmo_last_error_save());
}

#if !defined(__EMSCRIPTEN__)
typedef struct error_thread_ctx {
    int ok;
} error_thread_ctx_t;

static void error_worker_fn(void *arg) {
    error_thread_ctx_t *ctx = (error_thread_ctx_t *)arg;
    ctx->ok = 0;
    if (nmo_last_error_code() != NMO_OK) {
        return;
    }
    for (int i = 0; i < 64; ++i) {
        nmo_last_error_setf(NMO_ERR_NOT_FOUND, NMO_SEVERITY_INFO, __FILE__, i + 1, "worker %d", i);
        if (nmo_last_error_code() != NMO_ERR_NOT_FOUND || nmo_last_error_line() != i + 1) {
            nmo_last_error_clear();
            return;
        }
        nmo_last_error_clear();
        if (nmo_last_error_code() != NMO_OK) {
            return;
        }
    }
    /* Exit with a pending error. The next worker must start clean. */
    nmo_last_error_setf(NMO_ERR_NOT_FOUND, NMO_SEVERITY_INFO, __FILE__, 1, "worker exit");
    ctx->ok = 1;
}

TEST(error, last_error_multithread_isolation) {
    nmo_last_error_clear();
    nmo_last_error_setf(NMO_ERR_INVALID_FORMAT, NMO_SEVERITY_ERROR, __FILE__, 77, "main thread error");

    error_thread_ctx_t ctx = {0};
    nmo_platform_thread_t thread;
    for (int i = 0; i < 2; ++i) {
        ASSERT_TRUE(nmo_platform_thread_start(&thread, error_worker_fn, &ctx));
        nmo_platform_thread_join(&thread);
        ASSERT_EQ(1, ctx.ok);
    }
    ASSERT_EQ(NMO_ERR_INVALID_FORMAT, nmo_last_error_code());
    ASSERT_EQ(77, nmo_last_error_line());
    ASSERT_STR_EQ("main thread error", nmo_last_error_message());

    nmo_last_error_clear();
    ASSERT_EQ(NMO_OK, nmo_last_error_code());
}
#endif

TEST_MAIN_BEGIN()
    REGISTER_TEST(error, code_ok);
    REGISTER_TEST(error, status_codes);
    REGISTER_TEST(error, last_error_api);
    REGISTER_TEST(error, last_error_save_restore_and_dirty_tracking);
#if !defined(__EMSCRIPTEN__)
    REGISTER_TEST(error, last_error_multithread_isolation);
#endif
TEST_MAIN_END()
