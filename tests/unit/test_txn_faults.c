/**
 * @file test_txn_faults.c
 * @brief Fault-injection regression tests for transactional file replacement.
 *
 * Exercises write, sync, close, and replace failures after pre-populating an
 * existing target file to prove byte-identical preservation and temporary-file
 * cleanup across all durability and rollback paths.
 */

#ifndef _WIN32
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#endif

#include "../test_framework.h"
#include "io/nmo_txn.h"
#include "core/nmo_allocator.h"
#include "core/nmo_error.h"
#include "../../src/platform/platform.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#include <io.h>
#include <windows.h>
#else
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

struct nmo_platform_file {
#ifdef _WIN32
    HANDLE handle;
#else
    int fd;
#endif
};

typedef enum fault_stage {
    FAULT_NONE = 0,
    FAULT_CREATE,
    FAULT_WRITE,
    FAULT_SYNC,
    FAULT_CLOSE,
    FAULT_REPLACE,
    FAULT_SYNC_DIR,
} fault_stage_t;

static struct {
    fault_stage_t stage;
    int countdown; /* Trigger fault when countdown reaches 1, then decrement */
    int create_calls;
    int write_calls;
    int sync_calls;
    int close_calls;
    int replace_calls;
    int sync_dir_calls;
    int remove_calls;
} g_faults;

static void reset_faults(fault_stage_t stage, int countdown)
{
    memset(&g_faults, 0, sizeof(g_faults));
    g_faults.stage = stage;
    g_faults.countdown = countdown;
}

static bool consume_fault(fault_stage_t stage)
{
    if (g_faults.stage != stage || g_faults.countdown <= 0) {
        return false;
    }
    g_faults.countdown--;
    return g_faults.countdown == 0;
}

/* ---- Minimal core allocator and TLS error stubs (avoiding duplicate symbols with txn.c) ---- */

static void *stub_alloc_fn(void *user_data, size_t size, size_t alignment)
{
    (void)user_data;
    (void)alignment;
    return malloc(size > 0u ? size : 1u);
}

static void stub_free_fn(void *user_data, void *ptr)
{
    (void)user_data;
    free(ptr);
}

nmo_allocator_t nmo_allocator_default(void)
{
    nmo_allocator_t alloc = {
        .alloc = stub_alloc_fn,
        .free = stub_free_fn,
        .user_data = NULL,
    };
    return alloc;
}

void *nmo_alloc(nmo_allocator_t *allocator, size_t size, size_t alignment)
{
    if (allocator != NULL && allocator->alloc != NULL) {
        return allocator->alloc(allocator->user_data, size, alignment);
    }
    return stub_alloc_fn(NULL, size, alignment);
}

void nmo_free(nmo_allocator_t *allocator, void *ptr)
{
    if (ptr == NULL) {
        return;
    }
    if (allocator != NULL && allocator->free != NULL) {
        allocator->free(allocator->user_data, ptr);
    } else {
        free(ptr);
    }
}

void nmo_last_error_clear(void)
{
}

void nmo_last_error_setf(nmo_error_code_t code,
                         nmo_severity_t severity,
                         const char *file,
                         int line,
                         const char *fmt, ...)
{
    (void)code;
    (void)severity;
    (void)file;
    (void)line;
    (void)fmt;
}

/* ---- Fault-injectable platform layer subset used by src/io/txn.c ---- */

char nmo_platform_separator(void)
{
#ifdef _WIN32
    return '\\';
#else
    return '/';
#endif
}

bool nmo_platform_is_separator(char c)
{
#ifdef _WIN32
    return c == '/' || c == '\\';
#else
    return c == '/';
#endif
}

unsigned long nmo_platform_process_id(void)
{
#ifdef _WIN32
    return (unsigned long)GetCurrentProcessId();
#else
    return (unsigned long)getpid();
#endif
}

uint64_t nmo_platform_ticks(void)
{
    static uint64_t tick = 100u;
    tick += 17u;
    return tick;
}

int nmo_platform_file_create_new(const char *path, const char *like, nmo_platform_file_t **out_file)
{
    (void)like;
    g_faults.create_calls++;
    if (out_file == NULL || path == NULL) {
        return -1;
    }
    *out_file = NULL;
    if (consume_fault(FAULT_CREATE)) {
        return -1;
    }

    nmo_platform_file_t *file = (nmo_platform_file_t *)malloc(sizeof(*file));
    if (file == NULL) {
        return -1;
    }

#ifdef _WIN32
    HANDLE handle = CreateFileA(
        path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (handle == INVALID_HANDLE_VALUE) {
        DWORD err = GetLastError();
        free(file);
        return (err == ERROR_FILE_EXISTS || err == ERROR_ALREADY_EXISTS) ? 1 : -1;
    }
    file->handle = handle;
#else
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0644);
    if (fd < 0) {
        int err = errno;
        free(file);
        return err == EEXIST ? 1 : -1;
    }
    file->fd = fd;
#endif
    *out_file = file;
    return 0;
}

int nmo_platform_file_write(nmo_platform_file_t *file, const void *data, size_t size)
{
    g_faults.write_calls++;
    if (consume_fault(FAULT_WRITE)) {
        return -1;
    }
    if (file == NULL) {
        return -1;
    }
#ifdef _WIN32
    const char *bytes = (const char *)data;
    size_t written = 0u;
    while (written < size) {
        DWORD chunk = (size - written) > 0x7FFFFFFFu ? 0x7FFFFFFFu : (DWORD)(size - written);
        DWORD actual = 0u;
        if (!WriteFile(file->handle, bytes + written, chunk, &actual, NULL) || actual == 0u) {
            return -1;
        }
        written += (size_t)actual;
    }
    return 0;
#else
    const char *bytes = (const char *)data;
    size_t written = 0u;
    while (written < size) {
        ssize_t n = write(file->fd, bytes + written, size - written);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            return -1;
        }
        written += (size_t)n;
    }
    return 0;
#endif
}

int nmo_platform_file_sync(nmo_platform_file_t *file, bool data_only)
{
    (void)data_only;
    g_faults.sync_calls++;
    if (consume_fault(FAULT_SYNC)) {
        return -1;
    }
    if (file == NULL) {
        return -1;
    }
#ifdef _WIN32
    return FlushFileBuffers(file->handle) ? 0 : -1;
#else
    return fsync(file->fd) == 0 ? 0 : -1;
#endif
}

int nmo_platform_file_close(nmo_platform_file_t *file)
{
    g_faults.close_calls++;
    if (file == NULL) {
        return -1;
    }
#ifdef _WIN32
    int rc = CloseHandle(file->handle) ? 0 : -1;
#else
    int rc = close(file->fd) == 0 ? 0 : -1;
#endif
    free(file);
    if (consume_fault(FAULT_CLOSE)) {
        return -1;
    }
    return rc;
}

int nmo_platform_replace(const char *from, const char *to, bool write_through)
{
    (void)write_through;
    g_faults.replace_calls++;
    if (consume_fault(FAULT_REPLACE)) {
        return -1;
    }
#ifdef _WIN32
    return MoveFileExA(from, to, MOVEFILE_REPLACE_EXISTING) ? 0 : -1;
#else
    return rename(from, to) == 0 ? 0 : -1;
#endif
}

int nmo_platform_sync_directory(const char *path)
{
    (void)path;
    g_faults.sync_dir_calls++;
    if (consume_fault(FAULT_SYNC_DIR)) {
        return -1;
    }
    return 0;
}

int nmo_platform_remove(const char *path)
{
    g_faults.remove_calls++;
#ifdef _WIN32
    return DeleteFileA(path) ? 0 : -1;
#else
    return unlink(path) == 0 ? 0 : -1;
#endif
}

/* ---- Local directory/file helpers ---- */

static int make_dir_if_needed(const char *path)
{
#ifdef _WIN32
    if (_mkdir(path) == 0 || errno == EEXIST) {
        return 0;
    }
    return -1;
#else
    if (mkdir(path, 0755) == 0 || errno == EEXIST) {
        return 0;
    }
    return -1;
#endif
}

static void clean_directory(const char *dir)
{
#ifdef _WIN32
    char pattern[512];
    snprintf(pattern, sizeof(pattern), "%s\\*", dir);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (strcmp(fd.cFileName, ".") == 0 || strcmp(fd.cFileName, "..") == 0) {
                continue;
            }
            char *p = test_join_path(dir, fd.cFileName);
            if (p != NULL) {
                DeleteFileA(p);
                free(p);
            }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    _rmdir(dir);
#else
    DIR *d = opendir(dir);
    if (d != NULL) {
        struct dirent *entry;
        while ((entry = readdir(d)) != NULL) {
            if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
                continue;
            }
            char *p = test_join_path(dir, entry->d_name);
            if (p != NULL) {
                unlink(p);
                free(p);
            }
        }
        closedir(d);
    }
    rmdir(dir);
#endif
}

static int count_tmp_files(const char *dir)
{
    int count = 0;
#ifdef _WIN32
    char pattern[512];
    snprintf(pattern, sizeof(pattern), "%s\\*", dir);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            size_t len = strlen(fd.cFileName);
            if (len >= 4u && strcmp(fd.cFileName + len - 4u, ".tmp") == 0) {
                count++;
            }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
#else
    DIR *d = opendir(dir);
    if (d != NULL) {
        struct dirent *entry;
        while ((entry = readdir(d)) != NULL) {
            size_t len = strlen(entry->d_name);
            if (len >= 4u && strcmp(entry->d_name + len - 4u, ".tmp") == 0) {
                count++;
            }
        }
        closedir(d);
    }
#endif
    return count;
}

static void write_exact_file(const char *path, const char *bytes, size_t len)
{
    FILE *fp = fopen(path, "wb");
    ASSERT_NOT_NULL(fp);
    ASSERT_EQ(len, fwrite(bytes, 1u, len, fp));
    ASSERT_EQ(0, fclose(fp));
}

static void assert_file_bytes_equal(const char *path, const char *expected, size_t expected_len)
{
    FILE *fp = fopen(path, "rb");
    ASSERT_NOT_NULL(fp);
    char buf[512];
    ASSERT_TRUE(expected_len < sizeof(buf));
    size_t n = fread(buf, 1u, sizeof(buf), fp);
    ASSERT_EQ(0, fclose(fp));
    ASSERT_EQ(expected_len, n);
    ASSERT_TRUE(memcmp(buf, expected, expected_len) == 0);
}

static const char *const kSentinel = "{\"version\":1,\"sentinel\":\"keep-exact-bytes\"}\n";
static const char *const kPart1 = "{\"version\":2,";
static const char *const kPart2 = "\"sentinel\":\"replaced-bytes\"}\n";

static void setup_case_dir(const char *case_name, char **out_dir, char **out_target_path)
{
    ASSERT_EQ(0, make_dir_if_needed(NMO_TEST_SCRATCH_DIR));
    char *dir = test_join_path(NMO_TEST_SCRATCH_DIR, case_name);
    ASSERT_NOT_NULL(dir);
    clean_directory(dir);
    ASSERT_EQ(0, make_dir_if_needed(dir));

    char *target = test_join_path(dir, "patch.json");
    ASSERT_NOT_NULL(target);
    write_exact_file(target, kSentinel, strlen(kSentinel));
    *out_dir = dir;
    *out_target_path = target;
}

TEST(txn_faults, write_fault_first_chunk_preserves_existing_and_cleans_temp)
{
    char *target = NULL;
    char *dir = NULL;
    setup_case_dir("txn_fault_write1", &dir, &target);
    ASSERT_NOT_NULL(dir);
    reset_faults(FAULT_WRITE, 1);

    nmo_txn_desc_t desc = {.path = target, .durability = NMO_TXN_NONE, .staging_dir = NULL};
    nmo_txn_handle_t *txn = nmo_txn_open(&desc);
    ASSERT_NOT_NULL(txn);
    ASSERT_NE(NMO_OK, nmo_txn_write(txn, kPart1, strlen(kPart1)));
    ASSERT_EQ(NMO_OK, nmo_txn_rollback(txn));
    nmo_txn_close(txn);

    ASSERT_EQ(0, g_faults.replace_calls);
    ASSERT_EQ(0, count_tmp_files(dir));
    assert_file_bytes_equal(target, kSentinel, strlen(kSentinel));

    free(target);
    clean_directory(dir);
    free(dir);
}

TEST(txn_faults, write_fault_second_chunk_after_partial_write_preserves_existing)
{
    char *target = NULL;
    char *dir = NULL;
    setup_case_dir("txn_fault_write2", &dir, &target);
    ASSERT_NOT_NULL(dir);
    reset_faults(FAULT_WRITE, 2);

    nmo_txn_desc_t desc = {.path = target, .durability = NMO_TXN_FSYNC, .staging_dir = NULL};
    nmo_txn_handle_t *txn = nmo_txn_open(&desc);
    ASSERT_NOT_NULL(txn);
    ASSERT_EQ(NMO_OK, nmo_txn_write(txn, kPart1, strlen(kPart1)));
    ASSERT_NE(NMO_OK, nmo_txn_write(txn, kPart2, strlen(kPart2)));
    /* Verify implicit rollback on close without calling rollback/commit. */
    nmo_txn_close(txn);

    ASSERT_EQ(0, g_faults.replace_calls);
    ASSERT_EQ(0, count_tmp_files(dir));
    assert_file_bytes_equal(target, kSentinel, strlen(kSentinel));

    free(target);
    clean_directory(dir);
    free(dir);
}

TEST(txn_faults, sync_fault_preserves_existing_and_cleans_temp)
{
    const nmo_txn_durability_t modes[2] = {NMO_TXN_FSYNC, NMO_TXN_FDATASYNC};
    for (int i = 0; i < 2; i++) {
        char *target = NULL;
        char *dir = NULL;
        setup_case_dir(i == 0 ? "txn_fault_fsync" : "txn_fault_fdatasync", &dir, &target);
        ASSERT_NOT_NULL(dir);
        reset_faults(FAULT_SYNC, 1);

        nmo_txn_desc_t desc = {.path = target, .durability = modes[i], .staging_dir = NULL};
        nmo_txn_handle_t *txn = nmo_txn_open(&desc);
        ASSERT_NOT_NULL(txn);
        ASSERT_EQ(NMO_OK, nmo_txn_write(txn, kPart1, strlen(kPart1)));
        ASSERT_EQ(NMO_OK, nmo_txn_write(txn, kPart2, strlen(kPart2)));
        ASSERT_NE(NMO_OK, nmo_txn_commit(txn));
        ASSERT_EQ(NMO_OK, nmo_txn_rollback(txn));
        nmo_txn_close(txn);

        ASSERT_EQ(0, g_faults.replace_calls);
        ASSERT_EQ(0, count_tmp_files(dir));
        assert_file_bytes_equal(target, kSentinel, strlen(kSentinel));

        free(target);
        clean_directory(dir);
        free(dir);
    }
}

TEST(txn_faults, close_fault_preserves_existing_and_cleans_temp)
{
    for (int implicit = 0; implicit < 2; implicit++) {
        char *target = NULL;
        char *dir = NULL;
        setup_case_dir(implicit ? "txn_fault_close_implicit" : "txn_fault_close_explicit", &dir, &target);
        ASSERT_NOT_NULL(dir);
        reset_faults(FAULT_CLOSE, 1);

        nmo_txn_desc_t desc = {.path = target, .durability = NMO_TXN_NONE, .staging_dir = NULL};
        nmo_txn_handle_t *txn = nmo_txn_open(&desc);
        ASSERT_NOT_NULL(txn);
        ASSERT_EQ(NMO_OK, nmo_txn_write(txn, kPart1, strlen(kPart1)));
        ASSERT_EQ(NMO_OK, nmo_txn_write(txn, kPart2, strlen(kPart2)));
        ASSERT_NE(NMO_OK, nmo_txn_commit(txn));
        if (!implicit) {
            ASSERT_EQ(NMO_OK, nmo_txn_rollback(txn));
        }
        nmo_txn_close(txn);

        ASSERT_EQ(0, g_faults.replace_calls);
        ASSERT_EQ(1, g_faults.close_calls);
        ASSERT_EQ(1, g_faults.remove_calls);
        ASSERT_EQ(0, count_tmp_files(dir));
        assert_file_bytes_equal(target, kSentinel, strlen(kSentinel));

        free(target);
        clean_directory(dir);
        free(dir);
    }
}

TEST(txn_faults, replace_fault_preserves_existing_and_cleans_temp)
{
    char *target = NULL;
    char *dir = NULL;
    setup_case_dir("txn_fault_replace", &dir, &target);
    ASSERT_NOT_NULL(dir);
    reset_faults(FAULT_REPLACE, 1);

    nmo_txn_desc_t desc = {.path = target, .durability = NMO_TXN_FSYNC, .staging_dir = NULL};
    nmo_txn_handle_t *txn = nmo_txn_open(&desc);
    ASSERT_NOT_NULL(txn);
    ASSERT_EQ(NMO_OK, nmo_txn_write(txn, kPart1, strlen(kPart1)));
    ASSERT_EQ(NMO_OK, nmo_txn_write(txn, kPart2, strlen(kPart2)));
    ASSERT_NE(NMO_OK, nmo_txn_commit(txn));
    ASSERT_EQ(NMO_OK, nmo_txn_rollback(txn));
    nmo_txn_close(txn);

    ASSERT_EQ(1, g_faults.replace_calls);
    ASSERT_EQ(1, g_faults.remove_calls);
    ASSERT_EQ(0, count_tmp_files(dir));
    assert_file_bytes_equal(target, kSentinel, strlen(kSentinel));

    free(target);
    clean_directory(dir);
    free(dir);
}

TEST(txn_faults, successful_commit_atomically_replaces_existing_file)
{
    char *target = NULL;
    char *dir = NULL;
    setup_case_dir("txn_fault_success", &dir, &target);
    ASSERT_NOT_NULL(dir);
    reset_faults(FAULT_NONE, 0);

    nmo_txn_desc_t desc = {.path = target, .durability = NMO_TXN_FSYNC, .staging_dir = NULL};
    nmo_txn_handle_t *txn = nmo_txn_open(&desc);
    ASSERT_NOT_NULL(txn);
    ASSERT_EQ(NMO_OK, nmo_txn_write(txn, kPart1, strlen(kPart1)));
    ASSERT_EQ(NMO_OK, nmo_txn_write(txn, kPart2, strlen(kPart2)));
    ASSERT_EQ(NMO_OK, nmo_txn_commit(txn));
    nmo_txn_close(txn);

    char expected[256];
    snprintf(expected, sizeof(expected), "%s%s", kPart1, kPart2);
    ASSERT_EQ(1, g_faults.replace_calls);
    ASSERT_EQ(0, count_tmp_files(dir));
    assert_file_bytes_equal(target, expected, strlen(expected));

    free(target);
    clean_directory(dir);
    free(dir);
}


static nmo_status_t reject_staged_file(void *user, const char *path)
{
    bool *checked = user;
    assert_file_bytes_equal(path, kPart1, strlen(kPart1));
    *checked = true;
    return NMO_ERR_VALIDATION_FAILED;
}

TEST(txn_faults, rejected_check_discards_only_its_own_file)
{
    char *target = NULL, *dir = NULL;
    setup_case_dir("txn_reject", &dir, &target);
    reset_faults(FAULT_NONE, 0);
    nmo_txn_desc_t desc = {.path = target, .durability = NMO_TXN_FSYNC};
    nmo_txn_handle_t *a = nmo_txn_open(&desc), *b = nmo_txn_open(&desc);
    ASSERT_EQ(NMO_OK, nmo_txn_write(a, kPart1, strlen(kPart1)));
    ASSERT_EQ(NMO_OK, nmo_txn_write(b, kPart2, strlen(kPart2)));
    ASSERT_EQ(2, count_tmp_files(dir));
    bool checked = false;
    ASSERT_EQ(NMO_ERR_VALIDATION_FAILED, nmo_txn_commit_checked(a, reject_staged_file, &checked));
    nmo_txn_close(a);
    ASSERT_TRUE(checked);
    ASSERT_EQ(0, g_faults.replace_calls);
    ASSERT_EQ(1, count_tmp_files(dir));
    assert_file_bytes_equal(target, kSentinel, strlen(kSentinel));
    ASSERT_EQ(NMO_OK, nmo_txn_commit(b));
    nmo_txn_close(b);
    ASSERT_EQ(0, count_tmp_files(dir));
    assert_file_bytes_equal(target, kPart2, strlen(kPart2));
    free(target);
    clean_directory(dir);
    free(dir);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(txn_faults, rejected_check_discards_only_its_own_file);
    REGISTER_TEST(txn_faults, write_fault_first_chunk_preserves_existing_and_cleans_temp);
    REGISTER_TEST(txn_faults, write_fault_second_chunk_after_partial_write_preserves_existing);
    REGISTER_TEST(txn_faults, sync_fault_preserves_existing_and_cleans_temp);
    REGISTER_TEST(txn_faults, close_fault_preserves_existing_and_cleans_temp);
    REGISTER_TEST(txn_faults, replace_fault_preserves_existing_and_cleans_temp);
    REGISTER_TEST(txn_faults, successful_commit_atomically_replaces_existing_file);
TEST_MAIN_END()
