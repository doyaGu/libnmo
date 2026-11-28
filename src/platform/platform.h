/**
 * @file platform.h
 * @brief What libnmo takes from the operating system, in one place.
 *
 * The platform layer is the lowest: it uses only the C library and the
 * operating system, and every other layer reaches the operating system
 * through it. platform_posix.c implements it for POSIX systems (macOS,
 * Linux, the BSDs), platform_windows.c for Windows (MSVC and MinGW). Paths
 * are UTF-8 on every system. A port to another system implements this
 * header and nothing else.
 *
 * Functions that can fail return 0 on success and -1 on failure, unless
 * they say otherwise; nmo_platform_error_message() then tells why.
 */

#ifndef NMO_PLATFORM_H
#define NMO_PLATFORM_H

/* MSVC's C17 front end uses the Windows storage-class spelling. */
#if defined(_MSC_VER)
#define NMO_THREAD_LOCAL __declspec(thread)
#elif defined(__cplusplus)
#define NMO_THREAD_LOCAL thread_local
#else
#define NMO_THREAD_LOCAL _Thread_local
#endif

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "../../include/io/nmo_artifact_fs.h"

bool nmo_platform_is_windows(void);

/* ---- Memory ---- */

/* `size` bytes aligned to `alignment`, a power of two; NULL when out of memory */
void *nmo_platform_aligned_alloc(size_t size, size_t alignment);
/* Usable allocation sizes for checkpoint accounting. Use the matching allocator family. */
size_t nmo_platform_aligned_heap_bytes(const void *ptr, size_t requested, size_t alignment);
size_t nmo_platform_heap_bytes(const void *ptr, size_t requested);
/* Free what nmo_platform_aligned_alloc() gave; NULL does nothing */
void nmo_platform_aligned_free(void *ptr);

#ifdef NMO_HAS_CHECKPOINTS
#ifdef __APPLE__
/* Darwin dispatch may only be used in the original process. */
bool nmo_platform_can_dispatch_page_work(void);
#endif
/* Page-aligned address reservation; committed pages keep their addresses until release. */
size_t nmo_platform_page_size(void);
void *nmo_platform_reserve_pages(size_t size);
bool nmo_platform_commit_pages(void *address, size_t size);
/* Disjoint page-aligned mappings, byte length may end within a page. */
void nmo_platform_copy_pages(void *to, const void *from, size_t size, size_t page);
typedef struct nmo_page_overlay nmo_page_overlay_t;
/* Same destination for the lifetime of the overlay. Forget it before releasing
 * its immutable source or destination. A NULL root forgets any source. */
void nmo_platform_restore_pages(nmo_page_overlay_t **state, void *to, const void *from, size_t size, size_t page);
/* Install tracking while the newly published sector root still equals the live region. */
void nmo_platform_track_root_pages(nmo_page_overlay_t **state, void *live, const void *root, size_t size, size_t page);
void nmo_platform_forget_overlay(nmo_page_overlay_t **state, const void *root);
/* Owner-thread view valid until the next capture or restore. NULL selects the full-scan path. */
const size_t *nmo_platform_capture_page_set(nmo_page_overlay_t **state, void *live, const void *root, size_t *length);
size_t nmo_platform_overlay_bytes(const nmo_page_overlay_t *state);
void nmo_platform_release_pages(void *address, size_t size);
#endif

/* ---- Time and processes ---- */

/* Monotonic elapsed time in nanoseconds from an arbitrary epoch. */
bool nmo_platform_monotonic_ns(uint64_t *out);
void nmo_platform_sleep_ms(unsigned milliseconds);
/* A count of ticks in milliseconds */
double nmo_platform_ticks_to_ms(uint64_t ticks);
/* The path of the running executable, malloc'ed; NULL when it is not known */
char *nmo_platform_executable_path(void);
/* The user's home directory, malloc'ed; NULL when it is not known */
char *nmo_platform_home_directory(void);

typedef enum nmo_platform_fork_result {
    NMO_PLATFORM_FORK_UNSUPPORTED = -2,
    NMO_PLATFORM_FORK_ERROR = -1,
    NMO_PLATFORM_FORK_PARENT = 0,
    NMO_PLATFORM_FORK_CHILD = 1,
} nmo_platform_fork_result_t;

/* Flush stdout before cloning. The platform reaps exited children. */
nmo_platform_fork_result_t nmo_platform_fork(void);
/* Clone count children and return their zero-based index in each child.
 * The parent waits for this batch, including on partial failure. */
nmo_platform_fork_result_t nmo_platform_fork_batch(size_t count, size_t *child_index);

/* ---- Terminals ---- */

/* Whether `stream` is an interactive terminal */
bool nmo_platform_is_terminal(FILE *stream);
/* Clear the terminal's screen with the system's command for it */
int nmo_platform_clear_terminal(void);
/*
 * Have the console show what this process writes as UTF-8 until the
 * process ends, when the console gets back the code page it had. A Windows
 * console has a code page of its own, the system's by default, whatever the
 * process's; other systems' terminals take the bytes as they come, and
 * there this does nothing.
 */
void nmo_platform_use_utf8_console(void);
/*
 * A line read from `stream`, without its \n or \r\n, malloc'ed; NULL at the
 * end of the stream with nothing read, or when out of memory. A line typed
 * at a Windows console comes as UTF-8, whatever the console's code page.
 */
char *nmo_platform_read_line(FILE *stream);

/* ---- Errors ---- */

/* The system's message for the last failure, malloc'ed to its size; NULL when there is none */
char *nmo_platform_error_message(void);

/* ---- Paths ---- */

/* The separator between a path's parts, and whether a character is one */
char nmo_platform_separator(void);
bool nmo_platform_is_separator(char c);

/* ---- Files read whole ---- */

/* fopen with a UTF-8 path */
FILE *nmo_platform_fopen(const char *path, const char *mode);
/* fseek and ftell with 64-bit offsets */
int nmo_platform_seek(FILE *file, int64_t offset, int whence);
int64_t nmo_platform_tell(FILE *file);

/* A file mapped into memory, read only */
typedef struct nmo_platform_mapping nmo_platform_mapping_t;

/* Map the file at `path`: its bytes (NULL for an empty file) and size; NULL when it cannot be */
nmo_platform_mapping_t *nmo_platform_map(const char *path, const void **out_data, size_t *out_size);
void nmo_platform_unmap(nmo_platform_mapping_t *mapping);

/* ---- Directories ---- */

/* In an exclusively owned empty slot, provide a physical path for one logical
 * filename, and compare another spelling against it using native name rules.
 * The caller owns the returned UTF-8 path and keeps the entry alive for lookup. */
/* Whether new entries in an existing logical parent accept case aliases. */
bool nmo_platform_directory_folds_case(const char *parent);
char *nmo_platform_private_leaf_path(const char *slot, const char *name);
bool nmo_platform_private_leaf_matches(const char *path, const char *name,
                                       const char *candidate, bool fold_case);

/* Whether there is a directory at `path` */
bool nmo_platform_is_directory(const char *path);
/*
 * Call `visit` with the name of each entry of the directory at `path`, in
 * the system's order ("." and ".." too where the system lists them), until
 * it returns false. -1 when the directory cannot be read.
 */
int nmo_platform_list_directory(const char *path, bool (*visit)(void *context, const char *name),
                                void *context);
/* ---- Shared libraries ---- */

/* The library at `path`, loaded with its symbols bound; NULL when it cannot be (the message in *out_error, malloc'ed) */
void *nmo_platform_library_open(const char *path, char **out_error);
/* A symbol of a library (its value may be NULL); -1 when it has none (the message in *out_error, malloc'ed) */
int nmo_platform_library_symbol(void *library, const char *name, void **out_symbol, char **out_error);
void nmo_platform_library_close(void *library);

#endif /* NMO_PLATFORM_H */
