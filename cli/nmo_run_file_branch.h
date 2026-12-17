#ifndef NMO_RUN_FILE_BRANCH_H
#define NMO_RUN_FILE_BRANCH_H

#include "nmo_types.h"

/* A read-through layer over a quiescent parent. A resolved path names a real
 * file for the engine's existing loaders. Each child retains the file versions it reads. */
typedef struct nmo_run_file_branch nmo_run_file_branch_t;
nmo_run_file_branch_t *nmo_run_file_branch_create(nmo_run_file_branch_t *parent);
bool nmo_run_same_edits(const nmo_run_file_branch_t *a, const nmo_run_file_branch_t *b);
size_t nmo_run_file_branch_bytes(const nmo_run_file_branch_t *branch);
bool nmo_run_file_branch_close(nmo_run_file_branch_t *branch);

/* Logical path to owned physical path, NULL for a removed entry. */
char *nmo_run_visible_path(const nmo_run_file_branch_t *branch, const char *logical);
/* List an already resolved physical directory, applying branch additions and removals. */
int nmo_run_list_visible(const nmo_run_file_branch_t *branch, const char *directory,
                         bool (*visit)(void *, const char *), void *context);

nmo_status_t nmo_run_branch_write(nmo_run_file_branch_t *branch, const char *logical,
                                  const void *bytes, size_t size);
bool nmo_run_branch_copy(nmo_run_file_branch_t *branch, const char *source, const char *logical,
                         bool overwrite);
bool nmo_run_branch_mkdir(nmo_run_file_branch_t *branch, const char *logical);
bool nmo_run_branch_remove(nmo_run_file_branch_t *branch, const char *logical, bool directory);

/* Join a folder and a length-delimited game path, translating Windows separators. */
char *nmo_run_join(const char *folder, const char *name, size_t length);
#endif
