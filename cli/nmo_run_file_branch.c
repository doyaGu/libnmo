#include "nmo_run_file_branch.h"
#include "../src/platform/platform.h"
#include "core/nmo_error.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* A directory is keyed by its physical identity so a second search root or a
 * differently spelled path to it sees the same edits. New directories have a
 * private identity, including a directory recreated after removal. */
typedef struct run_file_edit {
    struct run_file_edit *next;
    char *parent, *name;
    char *slot, *payload;
    bool directory, removed, superseded, owns_payload, fold_case;
} run_file_edit_t;

struct nmo_run_file_branch {
    nmo_run_file_branch_t *parent;
    size_t references;
    run_file_edit_t *edits;
    char *temporary;
    size_t sequence;
};

static size_t string_bytes(const char *value) {
    return value ? nmo_platform_heap_bytes(value, strlen(value) + 1) : 0;
}

/* Charge only this layer. Its parent can be shared by sibling branches. */
size_t nmo_run_file_branch_bytes(const nmo_run_file_branch_t *branch) {
    if (!branch)
        return 0;
    size_t total =
        nmo_platform_heap_bytes(branch, sizeof(*branch)) + string_bytes(branch->temporary);
    for (run_file_edit_t *e = branch->edits; e; e = e->next)
        total += nmo_platform_heap_bytes(e, sizeof(*e)) + string_bytes(e->parent) +
                 string_bytes(e->name) + string_bytes(e->slot) + string_bytes(e->payload);
    return total;
}

static char *join_path(const char *folder, const char *name, size_t length, bool game_name) {
    size_t n = folder ? strlen(folder) : 0;
    if (n > SIZE_MAX - 2 || length > SIZE_MAX - n - 2)
        return NULL;
    char *path = malloc(n + length + 2);
    if (!path)
        return NULL;
    if (n) {
        memcpy(path, folder, n);
        if (nmo_platform_is_windows()) {
            for (size_t i = 0; i < n; ++i)
                if (path[i] == '\\')
                    path[i] = '/';
        }
        if (path[n - 1] != '/')
            path[n++] = '/';
    }
    bool translate = game_name || nmo_platform_is_windows();
    for (size_t i = 0; i < length; ++i) {
        path[n++] = translate && name[i] == '\\' ? '/' : name[i];
    }
    path[n] = 0;
    return path;
}

char *nmo_run_join(const char *folder, const char *name, size_t length) {
    return join_path(folder, name, length, true);
}

static char *native_path(const char *folder, const char *name, size_t length) {
    return join_path(folder, name, length, false);
}

static const char *dir_name(const char *s) { return *s ? s : "."; }

static bool same_directory(const char *a, const char *b) {
    return !strcmp(a, b) || nmo_platform_same_file(dir_name(a), dir_name(b));
}

/* A private slot has one entry, so native aliases of its spelling can be
 * distinguished from other names (including hard links) in the lower tree. */
static bool matches(const run_file_edit_t *edit, const char *parent, const char *name) {
    if (edit->superseded || !same_directory(edit->parent, parent))
        return false;
    if (strcmp(edit->name, name) == 0)
        return true;
    return nmo_platform_private_leaf_matches(edit->payload, edit->name, name, edit->fold_case);
}

static run_file_edit_t *find_edit(const nmo_run_file_branch_t *branch, const char *parent,
                                  const char *name) {
    for (; branch; branch = branch->parent)
        for (run_file_edit_t *e = branch->edits; e; e = e->next)
            if (matches(e, parent, name))
                return e;
    return NULL;
}

/* Recover the logical parent of a directory projected into a private slot. */
static const run_file_edit_t *directory_edit(const nmo_run_file_branch_t *branch, const char *dir) {
    for (; branch; branch = branch->parent) {
        for (run_file_edit_t *e = branch->edits; e; e = e->next) {
            if (e->directory && !e->superseded && same_directory(dir, e->payload))
                return e;
        }
    }
    return NULL;
}

char *nmo_run_visible_path(const nmo_run_file_branch_t *branch, const char *logical) {
    if (!logical)
        return NULL;
    while (branch && !branch->edits)
        branch = branch->parent;
    char *path = native_path(NULL, logical, strlen(logical));
    if (!path || !branch)
        return path;
    /* Keep POSIX, drive and UNC roots intact. All components below the root
     * must be walked, since an ancestor may have been removed or recreated. */
    char *part = path;
    if (nmo_platform_is_windows() && part[0] && part[1] == ':')
        part += 2;
    else if (nmo_platform_is_windows() && !strncmp(part, "//", 2)) {
        part += 2;
        part += strcspn(part, "/");
        if (*part)
            ++part;
        part += strcspn(part, "/");
    }
    while (*part == '/')
        ++part;
    char *dir = native_path(NULL, path, (size_t)(part - path));
    while (dir && *part) {
        size_t n = strcspn(part, "/");
        char *next = part + n;
        bool more = *next != 0;
        *next = 0;
        char *child = NULL;
        if (!strcmp(part, "..")) {
            if (nmo_platform_is_directory(dir_name(dir))) {
                const run_file_edit_t *e = directory_edit(branch, dir);
                child =
                    e ? native_path(NULL, e->parent, strlen(e->parent)) : native_path(dir, part, n);
            }
        } else {
            run_file_edit_t *e = find_edit(branch, dir, part);
            if (!e)
                child = native_path(dir, part, n);
            else if (!e->removed)
                child = native_path(NULL, e->payload, strlen(e->payload));
        }
        free(dir);
        dir = child;
        part = more ? next + 1 : next;
        while (*part == '/')
            ++part;
    }
    free(path);
    return dir;
}

typedef struct run_branch_listing {
    const nmo_run_file_branch_t *branch;
    const char *dir;
    bool (*visit)(void *, const char *);
    void *context;
    bool stopped;
} run_branch_listing_t;

static bool visit_lower(void *user, const char *name) {
    run_branch_listing_t *list = user;
    if (find_edit(list->branch, list->dir, name))
        return true;
    list->stopped = !list->visit(list->context, name);
    return !list->stopped;
}

int nmo_run_list_visible(const nmo_run_file_branch_t *branch, const char *dir,
                         bool (*visit)(void *, const char *), void *context) {
    if (!branch)
        return nmo_platform_list_directory(dir, visit, context);
    run_branch_listing_t list = {branch, dir, visit, context, false};
    if (nmo_platform_list_directory(dir, visit_lower, &list) != 0)
        return -1;
    for (const nmo_run_file_branch_t *layer = branch; layer && !list.stopped;
         layer = layer->parent) {
        for (run_file_edit_t *e = layer->edits; e; e = e->next) {
            if (!e->removed && !e->superseded && same_directory(e->parent, dir) &&
                e == find_edit(branch, dir, e->name) && !visit(context, e->name)) {
                list.stopped = true;
                break;
            }
        }
    }
    return 0;
}

bool nmo_run_same_edits(const nmo_run_file_branch_t *a, const nmo_run_file_branch_t *b) {
    while (a && !a->edits) a = a->parent;
    while (b && !b->edits) b = b->parent;
    return a == b;
}

nmo_run_file_branch_t *nmo_run_file_branch_create(nmo_run_file_branch_t *parent) {
    nmo_run_file_branch_t *branch = calloc(1, sizeof(*branch));
    if (branch) {
        /* Empty frozen layers have no effect on file lookup. */
        while (parent && !parent->edits)
            parent = parent->parent;
        if (parent && parent->references == SIZE_MAX) {
            free(branch);
            return NULL;
        }
        if (parent)
            ++parent->references;
        branch->parent = parent;
        branch->references = 1;
    }
    return branch;
}

static bool remove_edit_files(run_file_edit_t *edit) {
    if (edit->owns_payload) {
        int status = edit->directory ? nmo_platform_remove_directory(edit->payload)
                                     : nmo_platform_remove(edit->payload);
        if (status != 0)
            return false;
        edit->owns_payload = false;
    }
    if (edit->slot && nmo_platform_remove_directory(edit->slot) != 0)
        return false;
    return true;
}

static void free_edit(run_file_edit_t *edit) {
    free(edit->payload);
    free(edit->slot);
    free(edit->name);
    free(edit->parent);
    free(edit);
}

static bool discard_edit(run_file_edit_t *edit) {
    bool ok = remove_edit_files(edit);
    free_edit(edit);
    return ok;
}

bool nmo_run_file_branch_close(nmo_run_file_branch_t *branch) {
    bool ok = true;
    while (branch && --branch->references == 0) {
        nmo_run_file_branch_t *parent = branch->parent;
        while (branch->edits) {
            run_file_edit_t *edit = branch->edits;
            branch->edits = edit->next;
            if (!discard_edit(edit))
                ok = false;
        }
        if (branch->temporary && nmo_platform_remove_directory(branch->temporary) != 0)
            ok = false;
        free(branch->temporary);
        free(branch);
        branch = parent;
    }
    return ok;
}

static run_file_edit_t *prepare_edit(nmo_run_file_branch_t *branch, const char *path,
                                     bool directory) {
    char *normalized = native_path(NULL, path, strlen(path));
    if (!normalized)
        return NULL;
    size_t length = strlen(normalized);
    while (length && normalized[length - 1] == '/')
        normalized[--length] = 0;
    char *slash = strrchr(normalized, '/');
    const char *name = slash ? slash + 1 : normalized;
    if (!*name || !strcmp(name, ".") || !strcmp(name, "..") || branch->sequence == SIZE_MAX) {
        free(normalized);
        return NULL;
    }
    /* Keep the trailing separator for drive and POSIX roots. */
    char *leaf = native_path(NULL, name, strlen(name));
    normalized[name - normalized] = 0;
    char *parent = nmo_run_visible_path(branch, normalized);
    free(normalized);
    if (!parent || !leaf || !nmo_platform_is_directory(dir_name(parent))) {
        free(leaf);
        free(parent);
        return NULL;
    }
    if (!branch->temporary) {
        branch->temporary = nmo_platform_make_temporary_directory("nmo-probe-");
    }
    run_file_edit_t *e = branch->temporary ? calloc(1, sizeof(*e)) : NULL;
    if (!e) {
        free(parent);
        free(leaf);
        return NULL;
    }
    e->parent = parent;
    e->directory = directory;
    e->name = leaf;
    char serial[32];
    snprintf(serial, sizeof(serial), "entry-%zu", branch->sequence++);
    char *slot = native_path(branch->temporary, serial, strlen(serial));
    if (!slot || nmo_platform_make_directory(slot) != 0) {
        free(slot);
        discard_edit(e);
        return NULL;
    }
    e->slot = slot;
    const run_file_edit_t *parent_edit = directory_edit(branch, parent);
    e->fold_case =
        parent_edit ? parent_edit->fold_case : nmo_platform_directory_folds_case(dir_name(parent));
    e->payload = nmo_platform_private_leaf_path(slot, e->name);
    if (!e->payload) {
        discard_edit(e);
        return NULL;
    }
    return e;
}

static void publish(nmo_run_file_branch_t *branch, run_file_edit_t *e) {
    for (run_file_edit_t **slot = &branch->edits; *slot; slot = &(*slot)->next) {
        run_file_edit_t *old = *slot;
        if (matches(old, e->parent, e->name)) {
            old->superseded = true;
            if (remove_edit_files(old)) {
                *slot = old->next;
                free_edit(old);
            }
            break;
        }
    }
    e->next = branch->edits;
    branch->edits = e;
}

static bool copy_contents(FILE *out, FILE *in) {
    unsigned char buffer[16384];
    size_t n;
    while ((n = fread(buffer, 1, sizeof(buffer), in)) != 0)
        if (fwrite(buffer, 1, n, out) != n)
            return false;
    return !ferror(in);
}

static nmo_status_t stage_file(nmo_run_file_branch_t *branch, const char *logical, FILE *source,
                               const void *bytes, size_t size) {
    run_file_edit_t *e = prepare_edit(branch, logical, false);
    if (!e)
        return NMO_ERR_CANT_OPEN_FILE;
    FILE *out = nmo_platform_fopen(e->payload, "wb");
    e->owns_payload = out != NULL;
    bool ok =
        out && (source ? copy_contents(out, source) : !size || fwrite(bytes, 1, size, out) == size);
    if (out && fclose(out) != 0)
        ok = false;
    if (!ok) {
        discard_edit(e);
        return NMO_ERR_CANT_WRITE_FILE;
    }
    publish(branch, e);
    return NMO_OK;
}

nmo_status_t nmo_run_branch_write(nmo_run_file_branch_t *branch, const char *path,
                                  const void *bytes, size_t size) {
    char *previous = nmo_run_visible_path(branch, path);
    bool dir = previous && nmo_platform_is_directory(previous);
    free(previous);
    return dir ? NMO_ERR_CANT_OPEN_FILE : stage_file(branch, path, NULL, bytes, size);
}

bool nmo_run_branch_copy(nmo_run_file_branch_t *branch, const char *source, const char *path,
                         bool overwrite) {
    char *dest = nmo_run_visible_path(branch, path);
    bool available =
        !dest || nmo_platform_path_kind(dest) == 0 ||
        (overwrite && !nmo_platform_is_directory(dest) && !nmo_platform_same_file(source, dest));
    free(dest);
    if (!available || nmo_platform_is_directory(source))
        return false;
    FILE *in = nmo_platform_fopen(source, "rb");
    if (!in)
        return false;
    bool ok = stage_file(branch, path, in, NULL, 0) == NMO_OK;
    fclose(in);
    return ok;
}

bool nmo_run_branch_mkdir(nmo_run_file_branch_t *branch, const char *path) {
    char *previous = nmo_run_visible_path(branch, path);
    bool exists = previous && nmo_platform_path_kind(previous) != 0;
    free(previous);
    if (exists)
        return false;
    run_file_edit_t *e = prepare_edit(branch, path, true);
    if (!e)
        return false;
    if (nmo_platform_make_directory(e->payload) != 0) {
        discard_edit(e);
        return false;
    }
    e->owns_payload = true;
    publish(branch, e);
    return true;
}

static bool check_empty(void *empty, const char *name) {
    if (!strcmp(name, ".") || !strcmp(name, ".."))
        return true;
    *(bool *)empty = false;
    return false;
}

bool nmo_run_branch_remove(nmo_run_file_branch_t *branch, const char *path, bool directory) {
    char *previous = nmo_run_visible_path(branch, path);
    int kind = previous ? nmo_platform_path_kind(previous) : 0;
    bool is_directory = kind == 2 || (kind == 3 && nmo_platform_is_windows() &&
                                      nmo_platform_is_directory(previous));
    bool ok = kind > 0 && is_directory == directory;
    if (ok && directory) {
        bool empty = true;
        ok = nmo_run_list_visible(branch, previous, check_empty, &empty) == 0 && empty;
    }
    free(previous);
    if (!ok)
        return false;
    run_file_edit_t *e = prepare_edit(branch, path, false);
    if (!e)
        return false;
    /* The marker lets a deletion hide every native spelling of this leaf. */
    FILE *marker = nmo_platform_fopen(e->payload, "wb");
    e->owns_payload = marker != NULL;
    if (!marker || fclose(marker) != 0) {
        discard_edit(e);
        return false;
    }
    e->removed = true;
    publish(branch, e);
    return true;
}
