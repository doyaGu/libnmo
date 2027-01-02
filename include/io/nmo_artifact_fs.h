/** UTF-8 filesystem primitives for adapters publishing atomic artifact groups. */
#ifndef NMO_ARTIFACT_FS_H
#define NMO_ARTIFACT_FS_H

#include "../nmo_types.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define NMO_ARTIFACT_FS_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_EXCLUDED

#ifdef __cplusplus
extern "C" {
#endif

/* A monotonic clock, in ticks of its own */
NMO_API uint64_t nmo_platform_ticks(void);

/* This process's id */
NMO_API unsigned long nmo_platform_process_id(void);

/* Whether `a` and `b` are the same existing file, whatever names they have */
NMO_API bool nmo_platform_same_file(const char *a, const char *b);

/* Make the directory at `path`: 0, 1 when something is there already, -1 when it cannot be made */
NMO_API int nmo_platform_make_directory(const char *path);
/* Remove the empty directory at `path` */
NMO_API int nmo_platform_remove_directory(const char *path);

/* Whether there is a directory at `path` */
NMO_API bool nmo_platform_is_directory(const char *path);
/*
 * Call `visit` with the name of each entry of the directory at `path`, in
 * the system's order ("." and ".." too where the system lists them), until
 * it returns false. -1 when the directory cannot be read.
 */
NMO_API int nmo_platform_list_directory(const char *path,
                                        bool (*visit)(void *context, const char *name),
                                        void *context);
/* Whether new entries in an existing logical parent accept case aliases. */
NMO_API bool nmo_platform_directory_folds_case(const char *parent);
/* In an exclusively owned empty slot, provide a physical path for one logical
 * filename, and compare another spelling against it using native name rules.
 * The caller owns the returned UTF-8 path and keeps the entry alive for lookup. */
NMO_API char *nmo_platform_private_leaf_path(const char *slot, const char *name);
NMO_API bool nmo_platform_private_leaf_matches(const char *path, const char *name,
                                               const char *candidate, bool fold_case);

/* A new empty directory in the system's temporary one, named `prefix` and more; malloc'ed, NULL when none could be made */
NMO_API char *nmo_platform_make_temporary_directory(const char *prefix);

typedef struct nmo_platform_file nmo_platform_file_t;

/*
 * Create the file at `path` for writing, only if there is none: 0 and the
 * file, 1 when one is there already, -1 when it cannot be made. From the
 * file at `like`, when there is one, it takes what replacing that file would
 * otherwise lose: its permissions (POSIX), or its hidden, system and
 * not-indexed attributes (Windows).
 */
NMO_API int nmo_platform_file_create_new(const char *path, const char *like, nmo_platform_file_t **out_file);
/* Like nmo_platform_file_create_new(), wrapping the exclusively created descriptor as a stdio stream. */
NMO_API int nmo_platform_stream_create_new(const char *path, const char *like, bool binary, FILE **out_stream);
/* Write all of `size` bytes */
NMO_API int nmo_platform_file_write(nmo_platform_file_t *file, const void *data, size_t size);
/* Make what was written durable: data and metadata, or the data alone when `data_only` */
NMO_API int nmo_platform_file_sync(nmo_platform_file_t *file, bool data_only);
/* Close the file; it is freed even when closing fails */
NMO_API int nmo_platform_file_close(nmo_platform_file_t *file);
/*
 * Put the file at `from` in place of the one at `to`, at once; with
 * `write_through` the move itself reaches the disk before this returns
 * (where the system says so; POSIX needs nmo_platform_sync_directory()).
 */
NMO_API int nmo_platform_replace(const char *from, const char *to, bool write_through);
/* Make the entries of the directory at `path` durable (a rename into it, say); 0 where there is no need */
NMO_API int nmo_platform_sync_directory(const char *path);
NMO_API int nmo_platform_remove(const char *path);

/* ---- Durable artifact groups ---- */
/* This adapter currently certifies directory fsync + atomic rename on POSIX. */
NMO_API bool nmo_platform_durable_groups_supported(void);
/* 0 missing, 1 regular, 2 directory, 3 symlink, 4 other, -1 error; no leaf following. */
NMO_API int nmo_platform_path_kind(const char *path);
/* Existing path, or missing leaf under an existing parent; malloc'ed absolute path. */
NMO_API char *nmo_platform_canonical_path(const char *path);
typedef struct nmo_platform_lock nmo_platform_lock_t;
/* Persistent lock inode; 0 acquired, 1 busy, -1 error. Released on process exit. */
NMO_API int nmo_platform_lock_file(const char *path, nmo_platform_lock_t **out_lock);
NMO_API void nmo_platform_unlock_file(nmo_platform_lock_t *lock);

#ifdef __cplusplus
}
#endif

#endif
